// Predict the two operators on the emu2413 native clock, then score at VGM rate.
// Reuse the existing lab's chip tables, phase primer, inverse and downsampler.
#include "../encode.c"

typedef struct {
  int pm,pc,mm,mc,fb,guard[2];
  int16_t lut[16][1024];
} Patch;
static Patch rom[16];

// At block 7 one unit here is 1/16 of a sine-table entry.
EXPORT int init_pitch(int x,int y,int *st){
  if(!prepare(4000,4007,4410,x,y,st))return 0;
  EOPLL *p=EOPLL_new(CLOCK,CLOCK/72);
  EOPLL_setChipType(p,0);EOPLL_reset(p);
  EOPLL_SLOT *m=p->slot,*c=m+1;
  m->eg_state=c->eg_state=SUSTAIN;
  m->key_flag=c->key_flag=1;
  m->eg_out=c->eg_out=0;
  for(int j=1;j<=15;j++){
    if(j==12)continue; // AM carrier
    Patch *q=rom+j;
    EOPLL_writeReg(p,0x30,j*16);
    q->pm=m->patch->PM;q->pc=c->patch->PM;
    q->mm=ml_table[m->patch->ML];q->mc=ml_table[c->patch->ML];
    q->fb=m->patch->FB?9-m->patch->FB:0;
    for(int f=0;f<512;f+=32){
      set_block(p,0,7);set_fnumber(p,0,f);
      commit_slot_update(m);commit_slot_update(c);
      if(c->patch->KL || c->patch->AM || m->patch->AM)return 0;
      int a=m->eg_rate_h?m->eg_shift:28,b=c->eg_rate_h?c->eg_shift:28;
      q->guard[f>>8]=min(a,b);
      for(int k=0;k<1024;k++)q->lut[f>>5][k]=to_linear(m->wave_table[k],m,0);
    }
  }
  EOPLL_delete(p);
  return 1;
}

typedef struct {
  int m,c,a,b,prev,word;
  float err,loss;
  int path[HISTORY];
} Node;
typedef struct {
  int filled,worst,width;
  float score[24],limit;
  Node nodes[24];
} Queue;

static inline void push(Queue *q,Node *parent,int t,int m,int c,int a,int b,int last,
                        int word,float err,float loss,float score){
  if(score>=q->limit)return;
  // Limit near-duplicate branches. Keep a range of phase / feedback histories.
  int dst=-1;
  for(int k=0;k<q->filled;k++){
    Node *n=q->nodes+k;
    if(abs(n->a-a)<10 && abs(n->b-b)<10 && abs(n->c-c)<96 && abs(n->m-m)<96){
      if(score>=q->score[k])return;
      dst=k;break;
    }
  }
  if(dst<0)dst=q->filled<q->width?q->filled++:q->worst;
  Node *n=q->nodes+dst;
  *n=*parent;n->m=m;n->c=c;n->a=a;n->b=b;n->prev=last;n->word=word;
  n->err=err;n->loss=loss;n->path[t%HISTORY]=word;
  q->score[dst]=score;
  if(q->filled==q->width){
    q->limit=-1;
    for(int k=0;k<q->filled;k++)if(q->score[k]>q->limit){
      q->limit=q->score[k];q->worst=k;
    }
  }
}

// Return the pitch that centers the carrier in the silent half of ROM 08
// after a final eight-tick burst. These writes are outside the note.
EXPORT int park(int c,int start,int *words,int n){
  c*=16;
  for(int i=0;i<n;i++){
    int f=words[i]&511;
    Patch *r=rom+(words[i]>>13);
    for(int k=edge(start+i)+1;k<=edge(start+i+1);k++){
      int pm=pm_table[f>>6][(k>>10)&7];
      c=(c+(2*f+r->pc*pm)*r->mc)&16383;
    }
  }
  int slots=edge(start+n+8)-edge(start+n);
  return (((768*16-c)&16383)+2*slots)/(4*slots);
}

// Word format = ROM/attenuation byte shifted left 9, followed by FNUM.
// When vol >= 0 the low nibble never carries PCM. Negative vol permits
// searching the attenuation ladder. mask has one bit per ROM number.
EXPORT void pitch(int start,int end,int *initial,float *x,int mask,int vol,int width,
                  int stride,int highest,int pattern,float price,float shape,int *out){
  Node cur[24]={0};int count=1;
  cur[0]=(Node){initial[0]*16,initial[1]*16,initial[6],initial[7],initial[8],0};
  float *u=inverse(end,x);
  for(int t=start;t<end;t++){
    int e=edge(t),last=edge(t+1);
    Tick w=weights(t,t+1);
    float look=weights(t+1,t+2).prev;
    float goal=t+1<end?x[t+1]-(1-look)*u[t+1]:0;
    Queue q;q.limit=1.e30f;q.filled=q.worst=0;q.width=width;
    for(int j=1;j<=15;j++){
      if(!(mask&(1<<j))||j==12)continue;
      // A nonzero pattern specifies a repeating pitch-independent ROM sequence.
      if(pattern && j!=((pattern>>(((t-start)&3)*4))&15))continue;
      Patch *r=rom+j;
      int limit=highest;
      if((e>>r->guard[0])!=(last>>r->guard[0]))continue;
      if((e>>r->guard[1])!=(last>>r->guard[1]))limit=min(limit,255);
      for(int i=0;i<count;i++){
        Node *s=cur+i;
        float need=x[t]+shape*s->err-w.prev*s->prev;
        int fb=r->fb?(s->a+s->b)>>r->fb:0;
        for(int fi=-1;fi<=limit;fi+=fi<0?1:stride){
          int f=fi<0?(s->word&511):fi;
          if(f>limit)continue;
          int pm=pm_table[f>>6][((e+1)>>10)&7];
          int m=(s->m+(2*f+r->pm*pm)*r->mm)&16383;
          int c=(s->c+(2*f+r->pc*pm)*r->mc)&16383;
          int b=s->a,a=r->lut[f>>5][((m>>4)+fb)&1023];
          int16_t *v1=car[j][((c>>4)+a)&1023],*v2=v1;
          if(w.two){
            pm=pm_table[f>>6][((e+2)>>10)&7];
            m=(m+(2*f+r->pm*pm)*r->mm)&16383;
            c=(c+(2*f+r->pc*pm)*r->mc)&16383;
            int fm=r->fb?(a+b)>>r->fb:0;
            b=a;a=r->lut[f>>5][((m>>4)+fm)&1023];
            v2=car[j][((c>>4)+a)&1023];
          }
          int byte=j<<4,old=s->word>>9;
          float change=(float)(((s->word^f)&255)!=0)+(((s->word^f)&256)!=0);
          int lo=vol,hi=vol;
          if(vol<0){
            float now=level(v1,v2,0,w),later=look*v2[0];
            float num=need*now+.63f*goal*later,den=now*now+.63f*later*later;
            lo=0;hi=15;
            if(num>0&&den>0){
              while(hi-lo>1){
                int k=(lo+hi)/2;
                if(now*level(v1,v2,k,w)+.63f*later*look*v2[k]>num)lo=k;else hi=k;
              }
            }else lo=15;
          }
          for(int z=0;z<(vol<0?3:1);z++){
            int v=z==0?lo:z==1?hi:old&15;
            if((z==1&&lo==hi)||(z==2&&((old>>4)!=j||v==lo||v==hi)))continue;
            float err=need-level(v1,v2,v,w);
            float cost=s->loss+sq(err)+sq(price)*(change+((byte+v)!=old));
            float rank=cost+.63f*sq(goal-look*v2[v]);
            if(rank<q.limit)push(&q,s,t,m,c,a,b,v2[v],((byte+v)<<9)|f,err,cost,rank);
          }
        }
      }
    }
    if(!q.filled)abort();
    int best=0;
    for(int i=1;i<q.filled;i++)if(q.nodes[i].loss<q.nodes[best].loss)best=i;
    Node *fav=q.nodes+best;
    if(t-start>=HISTORY-1)out[t-HISTORY+1]=fav->path[(t+1)%HISTORY];
    if(t==end-1)for(int k=max(start,t-HISTORY+2);k<=t;k++)out[k]=fav->path[k%HISTORY];
    count=0;
    for(int i=0;i<q.filled;i++){
      if(t-start>=HISTORY-1&&q.nodes[i].path[(t+1)%HISTORY]!=out[t-HISTORY+1])continue;
      cur[count]=q.nodes[i];cur[count++].loss-=fav->loss;
    }
  }
  free(u);
}
