// Offline search only. The delivered audio is always rendered from the VGM file.
// Use the exact same exponential and sine tables as the local emu2413 core.
#include <stdio.h>
#include <math.h>
#include "emu/cores/emu2413.c"
#define EXPORT __declspec(dllexport)
#define SR 44100
#define CLOCK 3579545
#define FRAC 2048
#define BEAM 12
#define HISTORY 32
static int phaseM,phaseC;
static int16_t mod[16][1024], car[16][1024][16];
static int shifts[16],period[16];
static inline int fixedpos(int t){return (int)((int64_t)t*(CLOCK/72)*FRAC/SR);}
static inline int edge(int t){return (fixedpos(t)+FRAC-1)/FRAC;}
static inline float sq(float a){return a*a;}

EXPORT int prepare(int t1,int t2,int start,int x,int y,int *report){
  EOPLL *p=EOPLL_new(CLOCK,CLOCK/72);
  EOPLL_setChipType(p,0);
  EOPLL_reset(p);
  // Start on organ at zero frequency. Use opposite multiplier ratios to
  // position the two phases independently, then stop both accumulators.
  for(int t=0;t<start;t++){
    if(t==0){EOPLL_writeReg(p,0x30,0x8f); EOPLL_writeReg(p,0x20,16);}
    if(t==t1 || t==t2) {
      int f=t==t1?x:y;
      EOPLL_writeReg(p,0x30,t==t1?0x5f:0x6f);
      EOPLL_writeReg(p,0x10,f&255); EOPLL_writeReg(p,0x20,30+(f>>8));
    }
    if(t==t2+7){
      EOPLL_writeReg(p,0x30,0x8f);
      EOPLL_writeReg(p,0x10,0); EOPLL_writeReg(p,0x20,16);
    }
    for(int k=edge(t);k<edge(t+1);k++) EOPLL_calc(p);
  }
  EOPLL_SLOT *m=p->slot,*c=m+1;
  phaseM=report[0]=m->pg_out; phaseC=report[1]=c->pg_out;
  report[2]=m->eg_state; report[3]=c->eg_state;
  report[4]=m->eg_out; report[5]=c->eg_out;
  report[6]=m->output[0];report[7]=m->output[1];report[8]=p->ch_out[0];
  int ok=(m->eg_state==SUSTAIN && c->eg_state==SUSTAIN && !m->eg_out && !c->eg_out);
  for(int j=1;j<=15;j++){
    EOPLL_writeReg(p,0x30,j*16);
    commit_slot_update(m);commit_slot_update(c);
    int rr=max(get_parameter_rate(m),get_parameter_rate(c));
    period[j]=rr ? 1<<(13-rr) : 1<<28;
    shifts[j]=m->patch->FB ? 9-m->patch->FB : 30;
    for(int k=0;k<1024;k++){
      mod[j][k]=to_linear(m->wave_table[k],m,0);
      for(int v=0;v<16;v++){
        c->tll=v*8;
        car[j][k][v]=(-to_linear(c->wave_table[k],c,0))>>1;
      }
    }
  }
  EOPLL_delete(p);
  return ok;
}

typedef struct {float cost,err; int m1,m2,last,code; unsigned char hist[HISTORY];} State;
static inline int nextMod(int j,int sum){
  return mod[j][(phaseM+(shifts[j]==30?0:sum>>shifts[j]))&1023];
}
static inline int16_t *levels(int j,int m){return car[j][(phaseC+m)&1023];}

// Score many phase pairs for coverage, including changes of feedback history.
EXPORT float coverage(int m,int c) {
  phaseM=m;phaseC=c;
  int a=0,b=0;
  float s=0;
  unsigned seed=41;
  for(int i=0;i<128;i++){
    seed=seed*1664525u+1013904223u;
    int h=(seed>>16)%14+1;
    if(h>=12)h++;
    int r=nextMod(h,a+b);
    b=a;a=r;
    float best[16];
    for(int k=0;k<16;k++)best[k]=.1f;
    for(int j=1;j<=15;j++)if(j!=12){
      int16_t *p=levels(j,nextMod(j,a+b));
      for(int k=0;k<16;k++){
        float z=(k%2?1:-1)*(1400.f/(1+(k>>1)*.42f));
        if(z*p[0]<=0) continue;
        for(int v=0;v<6;v++){
          float e=sq(1-p[v]/z);
          if(e<best[k])best[k]=e;
        }
      }
    }
    for(int k=0;k<16;k++)s+=best[k];
  }
  return s;
}

// A VGM tick covers one or two native samples, often plus a fraction of
// the preceding one. The sum below matches Resmpl_Exec_LinearDown.
typedef struct {float prev,first,last; int two,allowed;} Tick;
static Tick weights(int t,int end) {
  int l=fixedpos(t),r=fixedpos(t+1),a=edge(t),b=edge(t+1);
  float old=(a*FRAC-l)/(float)(r-l);
  int two=b-a==2, allowed=0;
  // A percussive preset is safe only between its envelope clocks.
  // Restrict a whole hold interval, not just the write tick.
  for(int j=1;j<=15;j++) if(j!=12 && a/period[j]==edge(end)/period[j]) allowed|=1<<j;
  float first=two?FRAC/(float)(r-l):1-old;
  return (Tick){old,first,1-old-first,two,allowed};
}
static inline float level(const int16_t *p,const int16_t *q,int v,Tick w){
  return w.first*p[v]+w.last*q[v];
}

// Inverse of the short resampler kernel, regularized near Nyquist. Used
// for lookahead only. The cost itself uses the forward chip prediction.
static float *inverse(int n,const float *x) {
  float *u=calloc(n+1,sizeof(float)), *d=calloc(n+1,sizeof(float));
  for(int i=0;i<n;i++){
    Tick w=weights(i,i+1), v=weights(i+1,i+2);
    float a=w.prev,b=1-a,c=i+1<n?v.prev:0;
    float den=b*b+c*c+.012f-(i?a*b*d[i-1]:0);
    d[i]=c*(1-c)/den;
    u[i]=(b*x[i]+(i+1<n?c*x[i+1]:0)+.012f*x[i]-(i?a*b*u[i-1]:0))/den;
  }
  for(int i=n-2;i>=0;i--)u[i]-=d[i]*u[i+1];
  free(d);return u;
}

// At reduced update rates, simulate the entire held interval. A candidate
// which is quiet on the first clock can grow loud on the very next one.
static void held(int start,int n,const int *init,const float *x,int stride,unsigned char *out) {
  int a=init[6],b=init[7],prev=init[8];
  for(int t=start;t<n;t+=stride) {
    int end=min(t+stride,n),allowed=weights(t,end).allowed;
    float best=1e30f;
    int ca=0,cb=0,cp=0,cc=0;
    Tick ws[16];
    for(int k=t;k<end;k++)ws[k-t]=weights(k,k+1);
    for(int j=1;j<=15;j++)if(allowed&(1<<j)){
      int r=a,s=b;
      float score[16]={0};
      const int16_t *last=NULL;
      for(int k=t;k<end;k++){
        Tick w=ws[k-t];
        int m=nextMod(j,r+s);s=r;r=m;
        const int16_t *p=levels(j,m);
        if(w.two){m=nextMod(j,r+s);s=r;r=m;}
        const int16_t *q=levels(j,m);
        for(int v=0;v<16;v++)
          score[v]+=sq(x[k]-w.prev*(last?last[v]:prev)-level(p,q,v,w));
        last=q;
      }
      float part=weights(end,end+1).prev;
      for(int v=0;v<16;v++){
        float loss=score[v]+.7f*sq(part*(last[v]-x[min(n-1,end)]));
        if(loss<best){best=loss;ca=r;cb=s;cp=last[v];cc=j*16+v;}
      }
    }
    memset(out+t,cc,end-t);
    a=ca;b=cb;prev=cp;
  }
}

EXPORT void encode(int start,int n,const int *init,const float *x,const float *cost,
                   int stride,int width,float shape,unsigned char *out) {
  if(stride>1){held(start,n,init,x,stride,out);return;}
  State cur[BEAM]={0}, next[BEAM]={0};
  cur[0].m1=init[6];cur[0].m2=init[7];cur[0].last=init[8];cur[0].code=0x8f;
  int count=1;
  float *u=inverse(n,x);
  for(int t=start;t<n;t++){
    Tick w=weights(t,t+1), v=weights(t+1,t+2);
    int used=0,worst=0,best=0;
    float limit=1e30f;
    for(int i=0;i<count;i++){
      State *s=cur+i;
      float need=x[t]+shape*s->err-w.prev*s->last;
      float look=v.prev;
      float target=(x[t+1<n?t+1:t]-(1-look)*u[t+1]);
      int hold=s->code>>4;
      for(int j=1;j<=15;j++){
        if(!(w.allowed&(1<<j)))continue;
        int fm=nextMod(j,s->m1+s->m2), lastfm=w.two?nextMod(j,fm+s->m1):fm;
        int16_t *p=levels(j,fm), *q=levels(j,lastfm);
        // Weighted best continuous attenuation, then bracket it on the 3 dB ladder.
        float first=level(p,q,0,w), later=look*q[0];
        float num=need*first+.66f*target*later, den=first*first+.66f*later*later;
        int lo=0,hi=15;
        if(num>0 && den>0){
          while(hi-lo>1){
            int k=(lo+hi)/2;
            if(first*level(p,q,k,w)+.66f*later*look*q[k]>num)lo=k;else hi=k;
          }
        }else lo=hi=15;
        int opt[3]={lo,hi,s->code&15};
        for(int z=0;z<(j==hold?3:2);z++){
          int k=opt[z];
          if((z==1 && k==lo)||(z==2 && (k==lo||k==hi)))continue;
          int code=j*16+k;
          float err=need-level(p,q,k,w);
          float score=s->cost+sq(err)+(code!=s->code?cost[t]:0);
          float rank=score+.66f*sq(target-look*q[k]);
          if(rank>=limit)continue;
          int ix=used<width?used++:worst;
          State *d=next+ix;
          *d=*s;d->m1=lastfm;d->m2=w.two?fm:s->m1;d->last=q[k];
          d->code=code;d->err=err;d->cost=score;
          d->hist[t%HISTORY]=code;
          // Recompute only the small frontier, ranking by projected error.
          if(used==width){
            limit=-1;
            for(int k2=0;k2<used;k2++){
              float r=next[k2].cost+.66f*sq(target-look*next[k2].last);
              if(r>limit){limit=r;worst=k2;}
            }
          }
        }
      }
    }
    if(!used)abort();
    count=used;
    for(int i=0;i<used;i++)if(next[i].cost<next[best].cost)best=i;
    float base=next[best].cost;
    if(t-start>=HISTORY-1)out[t-HISTORY+1]=next[best].hist[(t+1)%HISTORY];
    if(t==n-1)for(int k=max(start,t-HISTORY+2);k<=t;k++)out[k]=next[best].hist[k%HISTORY];
    // Commit the oldest symbol only when every survivor shares it.
    int keep=0;
    for(int i=0;i<used;i++){
      if(t-start>=HISTORY-1 && next[i].hist[(t+1)%HISTORY]!=out[t-HISTORY+1])continue;
      cur[keep]=next[i];cur[keep++].cost-=base;
    }
    count=keep;
  }
  free(u);
}

#include "smooth.h"
#include "holds.h"
