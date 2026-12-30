// Offline search for smooth ROM output, sharing the exact native-clock
// predictor and volume tables in encode.c. No filtering on playback.
typedef struct {
  float cost, prev, low;
  int m1,m2,last,code;
  unsigned char hist[HISTORY];
} Path;

static inline int gridEdge(int step,int hz) {
  return (int)(((int64_t)step*SR+hz/2)/hz);
}

typedef struct {
  Path routes[BEAM];
  float score[BEAM],limit;
  int width,used,worst;
} Beam;

// Hold one path per distinct chip state at the frontier. The best variants
// of a single preset can otherwise crowd out useful future FM states.
static inline void insertPath(Beam *beam, const Path *s, int pos,int code,int m1,int m2,int last,
                              float e,float low,float cost,float rank) {
  if(rank>=beam->limit) return;
  int dst=-1;
  for(int k=0;k<beam->used;k++){
    const Path *p=&beam->routes[k];
    if(p->code==code && p->m1==m1 && p->m2==m2){
      if(rank>=beam->score[k])return;
      dst=k;break;
    }
  }
  if(dst<0)dst=beam->used<beam->width?beam->used++:beam->worst;
  Path *d=beam->routes+dst;
  *d=*s;
  d->cost=cost;d->prev=e;d->low=low;d->code=code;d->m1=m1;d->m2=m2;
  d->last=last;d->hist[pos%HISTORY]=(unsigned char)code;
  beam->score[dst]=rank;
  if(beam->used==beam->width){
    beam->limit=-1;
    for(int k=0;k<beam->width;k++){
      if(beam->score[k]>beam->limit){
        beam->limit=beam->score[k];beam->worst=k;
      }
    }
  }
}

EXPORT void smooth(int start,int n,const int *init,const float *x,const float *penalty,
                   int hz,int width,float tilt,float pole,unsigned char *out) {
  Path cur[BEAM]={0};
  cur[0].m1=init[6];cur[0].m2=init[7];cur[0].last=init[8];cur[0].code=0x8f;
  int count=1;
  float *u=inverse(n,x);
  const float weight=1+tilt;
  for(int pos=0;;pos++){
    int t=start+gridEdge(pos,hz), end=min(n,start+gridEdge(pos+1,hz));
    if(t>=n)break;
    int allowed=weights(t,end).allowed;
    Tick ws[16], next=weights(end,end+1);
    for(int k=t;k<end;k++)ws[k-t]=weights(k,k+1);
    float look=next.prev, goal=end<n?x[end]-(1-look)*u[end]:0;
    Beam beam;
    beam.width=width;beam.used=0;beam.limit=1e30f;beam.worst=0;
    for(int i=0;i<count;i++){
      const Path *s=cur+i;
      float history=(1-pole)*s->prev+pole*s->low;
      float need=x[t]+tilt*history/weight-ws[0].prev*s->last;
      for(int j=1;j<=15;j++)if(allowed&(1<<j)){
        int a=s->m1,b=s->m2;
        int16_t *p[16],*q[16];
        for(int k=0;k<end-t;k++){
          int m=nextMod(j,a+b);b=a;a=m;
          p[k]=levels(j,m);
          if(ws[k].two){m=nextMod(j,a+b);b=a;a=m;}
          q[k]=levels(j,m);
        }
        if(hz==SR){
          // Bracket the continuous optimum on the logarithmic attenuation ladder.
          float now=level(p[0],q[0],0,ws[0]), future=look*q[0][0];
          float num=now*need+.35f*future*goal/weight;
          int lo=0,hi=15;
          if(num>0){
            while(hi-lo>1){
              int k=(lo+hi)/2;
              if(now*level(p[0],q[0],k,ws[0])+.35f*future*look*q[0][k]/weight>num)lo=k;
              else hi=k;
            }
          }else lo=15;
          int opt[3]={lo,hi,s->code&15};
          for(int z=0;z<((s->code>>4)==j?3:2);z++){
            int v=opt[z],code=j*16+v;
            if((z==1&&v==lo)||(z==2&&(v==lo||v==hi)))continue;
            float e=x[t]-ws[0].prev*s->last-level(p[0],q[0],v,ws[0]);
            float cost=s->cost+sq(e)+tilt*sq(e-history)+(code==s->code?0:penalty[t]);
            float rank=cost+.35f*sq(goal-look*q[0][v]);
            if(rank<beam.limit)insertPath(&beam,s,pos,code,a,b,q[0][v],e,history,cost,rank);
          }
        }else{
          // Exact fractional update grid. Simulate all native feedback steps
          // and penalize high-frequency reconstruction error across the hold.
          float loss[16]={0},past[16],low[16];
          for(int v=0;v<16;v++){past[v]=s->prev; low[v]=s->low;}
          for(int k=0;k<end-t;k++){
            for(int v=0;v<16;v++){
              float e=x[t+k]-ws[k].prev*(k?q[k-1][v]:s->last)-level(p[k],q[k],v,ws[k]);
              low[v]=(1-pole)*past[v]+pole*low[v];
              loss[v]+=sq(e)+tilt*sq(e-low[v]);
              past[v]=e;
            }
          }
          for(int v=0;v<16;v++){
            int last=q[end-t-1][v];
            float cost=s->cost+loss[v], rank=cost+.35f*sq(goal-look*last);
            if(rank<beam.limit)insertPath(&beam,s,pos,j*16+v,a,b,last,past[v],low[v],cost,rank);
          }
        }
      }
    }
    if(!beam.used)abort();
    int best=0;
    for(int j=1;j<beam.used;j++)if(beam.routes[j].cost<beam.routes[best].cost)best=j;
    const Path *fav=beam.routes+best;
    // Delay commitment by 31 decisions. Flush the frontier on the last tick.
    int old=pos-HISTORY+1;
    for(int j=max(0,old);j<=(end==n?pos:old);j++){
      int left=start+gridEdge(j,hz),right=min(n,start+gridEdge(j+1,hz));
      memset(out+left,fav->hist[j%HISTORY],right-left);
    }
    count=0;
    for(int i=0;i<beam.used;i++){
      const Path *p=beam.routes+i;
      if(old>=0 && p->hist[old%HISTORY]!=fav->hist[old%HISTORY])continue;
      cur[count]=*p;
      cur[count++].cost-=fav->cost;
    }
  }
  free(u);
}
