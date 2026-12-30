// Semi-Markov search over variable hold lengths. The score up to a given
// tick includes every emitted sample, even on ticks with no register writes.
typedef struct {
  double loss;
  float e,lp;
  int m1,m2,code,last,parent;
} Hold;
typedef struct {Hold node[4]; int count,worst;} Horizon;

EXPORT int segments(int start,int n,const int *init,const float *x,const float *penalty,
                    int span,int width,float tilt,float pole,unsigned char *out){
  if(span<1||span>16||width<1||width>4||n<=start)return 0;
  Horizon *h=calloc(n+1,sizeof(Horizon));
  if(!h)return 0;
  h[start].count=1;
  h[start].node[0]=(Hold){0,0,0,init[6],init[7],0x8f,init[8],-1};
  for(int t=start;t<n;t++){
    Tick w[16];
    int length=min(n-t,span);
    for(int k=0;k<length;k++)w[k]=weights(t+k,t+k+1);
    for(int i=0;i<h[t].count;i++){
      const Hold *s=h[t].node+i;
      for(int j=1;j<=15;j++)if(w[0].allowed&(1<<j)){
        float score[16],err[16],lp[16];
        for(int v=0;v<16;v++){
          score[v]=s->code==j*16+v?0:penalty[t];err[v]=s->e;lp[v]=s->lp;
        }
        int a=s->m1,b=s->m2;
        const int16_t *old=NULL;
        for(int k=0;k<length && (w[k].allowed&(1<<j));k++){
          int m=nextMod(j,a+b);b=a;a=m;
          const int16_t *p=levels(j,m);
          if(w[k].two){m=nextMod(j,a+b);b=a;a=m;}
          const int16_t *q=levels(j,m);
          for(int v=0;v<16;v++){
            lp[v]=(1-pole)*err[v]+pole*lp[v];
            err[v]=x[t+k]-w[k].prev*(old?old[v]:s->last)-level(p,q,v,w[k]);
            score[v]+=sq(err[v])+tilt*sq(err[v]-lp[v]);
          }
          old=q;
          int best=0;
          for(int v=1;v<16;v++)if(score[v]<score[best])best=v;
          double loss=s->loss+score[best];
          Horizon *dst=h+t+k+1;
          if(dst->count==width && loss>=dst->node[dst->worst].loss)continue;
          int code=j*16+best,at=0;
          for(;at<dst->count;at++){
            const Hold *r=dst->node+at;
            if(r->code==code && r->m1==a && r->m2==b)break;
          }
          if(at<dst->count && loss>=dst->node[at].loss)continue;
          if(at==dst->count){
            if(at==width)at=dst->worst;
            else dst->count++;
          }
          dst->node[at]=(Hold){loss,err[best],lp[best],a,b,code,q[best],4*t+i};
          dst->worst=0;
          for(int v=1;v<dst->count;v++)
            if(dst->node[v].loss>dst->node[dst->worst].loss)dst->worst=v;
        }
      }
    }
  }
  int slot=0;
  for(int v=1;v<h[n].count;v++)if(h[n].node[v].loss<h[n].node[slot].loss)slot=v;
  for(int t=n;t>start;){
    const Hold *s=h[t].node+slot;
    int prev=s->parent/4;
    memset(out+prev,s->code,t-prev);
    t=prev;slot=s->parent%4;
  }
  free(h);
  return 1;
}
