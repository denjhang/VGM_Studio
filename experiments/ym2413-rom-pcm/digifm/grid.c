// Search one held command at a time. The native OPLL clock keeps running
// between grid edges, including feedback and both phase accumulators.
#include "phase.c"

EXPORT void grid(int start,int end,int *initial,float *x,int hz,int *out){
  if(hz<6000 || hz>SR || start>=end)return;
  if(hz==SR){
    pitch(start,end,initial,x,0xfffe,-1,4,1,6,0,1.5f,.12f,out);
    return;
  }
  static const int moves[]={0,1,2,3,4,6,9,13,20};
  static const float gain[]={1,.707107f,.5f,.353553f,.25f,.176777f,.125f,.088388f,
                              .0625f,.044194f,.03125f,.022097f,.015625f,.011049f,.0078125f,.005524f};
  Node cur[4]={0};int count=1;
  cur[0]=(Node){initial[0]*16,initial[1]*16,initial[6],initial[7],initial[8],0};
  float *u=inverse(end,x);
  for(int pos=0,t=start;t<end;pos++){
    int next=min(end,start+gridEdge(pos+1,hz)),len=next-t;
    int e=edge(t),last=edge(next);
    Tick w[8];
    for(int h=0;h<len;h++)w[h]=weights(t+h,next);
    float look=next<end?weights(next,next+1).prev:0;
    float goal=next<end?x[next]-(1-look)*u[next]:0;
    Queue q;q.limit=1.e30f;q.filled=q.worst=0;q.width=4;
    for(int j=1;j<=15;j++){
      if(j==12)continue;
      Patch *r=rom+j;
      if((e>>r->guard[0])!=(last>>r->guard[0]))continue;
      for(int i=0;i<count;i++){
        Node *s=cur+i;
        int old=s->word>>9;
        for(int fi=0;fi<(int)(sizeof moves/sizeof *moves);fi++){
          int f=moves[fi],m=s->m,c=s->c,a=s->a,b=s->b;
          // All small moves use PM row zero, which is zero at every LFO step.
          int dm=2*f*r->mm,dc=2*f*r->mc;
          const int16_t *v1[8],*v2[8];
          float num=0,den=0;
          for(int h=0;h<len;h++){
            for(int k=0;k<=w[h].two;k++){
              m=(m+dm)&16383;c=(c+dc)&16383;
              int fb=r->fb?(a+b)>>r->fb:0;
              b=a;a=r->lut[0][((m>>4)+fb)&1023];
              v2[h]=car[j][((c>>4)+a)&1023];
              if(!k)v1[h]=v2[h];
            }
            float y=level(v1[h],v2[h],0,w[h])+(h?w[h].prev*v2[h-1][0]:0);
            num+=y*(x[t+h]-(h?0:w[h].prev*s->prev));
            den+=y*y;
          }
          float later=look*v2[len-1][0];
          num+=.63f*goal*later;den+=.63f*later*later;
          // Bracket the least-squares gain, then evaluate actual ROM table
          // samples at both adjacent attenuations and the held attenuation.
          int lo=0,hi=15;
          if(num>0 && den>0){
            while(hi-lo>1){
              int k=(lo+hi)/2;
              if(den*gain[k]>num)lo=k;else hi=k;
            }
          }else lo=15;
          for(int z=0;z<3;z++){
            int v=z==0?lo:z==1?hi:old&15;
            if((z==1&&lo==hi)||(z==2&&((old>>4)!=j||v==lo||v==hi)))continue;
            int byte=(j<<4)|v,prev=s->prev;
            float cost=s->loss+2.25f*((f!=(s->word&511))+(byte!=old));
            float err=0;
            for(int h=0;h<len;h++){
              err=x[t+h]-w[h].prev*prev-level(v1[h],v2[h],v,w[h]);
              cost+=sq(err);prev=v2[h][v];
            }
            float rank=cost+.63f*sq(goal-look*prev);
            if(rank<q.limit)push(&q,s,pos,m,c,a,b,prev,(byte<<9)|f,err,cost,rank);
          }
        }
      }
    }
    if(!q.filled)abort();
    int best=0;
    for(int i=1;i<q.filled;i++)if(q.nodes[i].loss<q.nodes[best].loss)best=i;
    Node *fav=q.nodes+best;
    int first=pos-HISTORY+1;
    for(int k=max(0,first);k<=(next==end?pos:first);k++){
      int stop=min(end,start+gridEdge(k+1,hz));
      for(int h=start+gridEdge(k,hz);h<stop;h++)out[h]=fav->path[k%HISTORY];
    }
    count=0;
    for(int i=0;i<q.filled;i++){
      if(first>=0 && q.nodes[i].path[first%HISTORY]!=fav->path[first%HISTORY])continue;
      cur[count]=q.nodes[i];cur[count++].loss-=fav->loss;
    }
    t=next;
  }
  free(u);
}
