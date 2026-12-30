// Offline OPLL search. Keep the full 19-bit phase so block 0 can make tiny moves.
#include "phase.c"

typedef struct {
  int word,guard,fb,dm[8],dc[8];
  int16_t mod[1024];
} Choice;
static Choice options[15*16];
static int16_t vibraphone[14][1024][16];

// The first nine choices need only register 0x20 after a zero low byte.
// Seven longer moves can also change the low byte in the extended search.
static void setup_blocks(void){
  EOPLL *p=EOPLL_new(CLOCK,CLOCK/72);
  EOPLL_setChipType(p,0);
  EOPLL_reset(p);
  EOPLL_SLOT *m=p->slot,*c=m+1;
  m->eg_state=c->eg_state=SUSTAIN;
  m->key_flag=c->key_flag=1;
  m->eg_out=c->eg_out=0;
  for(int j=1;j<=15;j++){
    EOPLL_writeReg(p,0x30,j<<4);
    for(int h=0;h<16;h++){
      int block=h==0||h>=9?7:h-1;
      int f=h==0?0:h<=8?256:73*(h-8);
      Choice *r=&options[h*15+j-1];
      r->word=(block<<17)|(j<<13)|f;
      set_block(p,0,block);set_fnumber(p,0,f);
      commit_slot_update(m);commit_slot_update(c);
      r->guard=min(m->eg_rate_h?m->eg_shift:28,c->eg_rate_h?c->eg_shift:28);
      r->fb=m->patch->FB?9-m->patch->FB:0;
      for(int k=0;k<8;k++){
        int pm=pm_table[f>>6][k];
        r->dm[k]=(((2*f+m->patch->PM*pm)*ml_table[m->patch->ML])<<block)>>2;
        r->dc[k]=(((2*f+c->patch->PM*pm)*ml_table[c->patch->ML])<<block)>>2;
      }
      for(int i=0;i<1024;i++)r->mod[i]=to_linear(m->wave_table[i],m,0);
      if(j==12 && h==0){
        for(int a=0;a<14;a++)for(int k=0;k<1024;k++)for(int v=0;v<16;v++){
          c->tll=v*8;
          vibraphone[a][k][v]=(-to_linear(c->wave_table[k],c,a))>>1;
        }
      }
    }
  }
  EOPLL_delete(p);
}

EXPORT int park_blocks(int c,int start,int *words,int n){
  c<<=DP_BASE_BITS;
  for(int t=start;t<start+n;t++){
    int w=words[t-start],f=w&511,h=!f?0:f==256?(w>>17)+1:8+f/73;
    Choice *r=&options[h*15+((w>>13)&15)-1];
    for(int k=edge(t)+1;k<=edge(t+1);k++)c=(c+r->dc[(k>>10)&7])&(DP_WIDTH-1);
  }
  int len=edge(start+n+8)-edge(start+n);
  return (((768*16-(c>>5))&16383)+2*len)/(4*len);
}

// Zeros in the penalty curve are allowed. Keep charge on the number of
// distinct register changes, not on physical distance between two pitches.
EXPORT void blocks(int start,int end,int *st,float *x,int width,int extended,
                  float *prices,float slope,int *out){
  setup_blocks();
  Node cur[24]={0};
  cur[0]=(Node){st[0]<<DP_BASE_BITS,st[1]<<DP_BASE_BITS,st[6],st[7],st[8],0};
  int count=1;
  float *u=inverse(end,x);
  for(int t=start;t<end;t++){
    int e=edge(t),last=edge(t+1),p1=((e+1)>>10)&7,p2=((e+2)>>10)&7;
    int a1=am_table[((e+1)>>6)%sizeof(am_table)],a2=am_table[((e+2)>>6)%sizeof(am_table)];
    float price=sq(prices[t]);
    Tick w=weights(t,t+1);
    float look=weights(t+1,t+2).prev;
    float goal=t+1<end?x[t+1]-(1-look)*u[t+1]:0;
    Queue q;q.limit=1.e30f;q.filled=q.worst=0;q.width=width;
    for(int id=0;id<15*(extended?16:9);id++){
      Choice *r=options+id;
      if((e>>r->guard)!=(last>>r->guard))continue;
      int base=r->word,j=(base>>13)&15;
      int16_t (*table1)[16]=j==12?vibraphone[a1]:car[j];
      int16_t (*table2)[16]=j==12?vibraphone[a2]:car[j];
      for(int i=0;i<count;i++){
        Node *s=cur+i;
        int delta=base^s->word;
        int writes=!!(delta&255)+!!(delta&((7<<17)|256));
        float floor=s->loss+price*writes;
        if(floor>=q.limit)continue;
        int fb=r->fb?(s->a+s->b)>>r->fb:0;
        int m=(s->m+r->dm[p1])&(DP_WIDTH-1),c=(s->c+r->dc[p1])&(DP_WIDTH-1);
        int b=s->a,a=r->mod[((m>>DP_BASE_BITS)+fb)&1023];
        int16_t *v1=table1[((c>>DP_BASE_BITS)+a)&1023],*v2=v1;
        if(w.two){
          m=(m+r->dm[p2])&(DP_WIDTH-1);c=(c+r->dc[p2])&(DP_WIDTH-1);
          fb=r->fb?(a+b)>>r->fb:0;
          b=a;a=r->mod[((m>>DP_BASE_BITS)+fb)&1023];
          v2=table2[((c>>DP_BASE_BITS)+a)&1023];
        }
        float need=x[t]-w.prev*s->prev;
        // A derivative term penalizes rapid error changes at low input rates.
        float y=(need+slope*(need-s->err))/(1+slope);
        float now=level(v1,v2,0,w),later=look*v2[0];
        float num=y*now+.63f*goal*later;
        int lo=0,hi=15,old=(s->word>>9)&15;
        if(num>0){
          while(hi-lo>1){
            int k=(lo+hi)/2;
            if(now*level(v1,v2,k,w)+.63f*later*look*v2[k]>num)lo=k;else hi=k;
          }
        }else lo=15;
        for(int z=0;z<3;z++){
          int v=z==0?lo:z==1?hi:old;
          if((z==1&&lo==hi)||(z==2&&((delta&(15<<13))||old==lo||old==hi)))continue;
          int word=base|(v<<9);
          float err=need-level(v1,v2,v,w);
          float cost=floor+sq(err)+slope*sq(err-s->err)+price*!!((word^s->word)&(255<<9));
          float rank=cost+.63f*sq(goal-look*v2[v]);
          if(rank<q.limit)push(&q,s,t,m,c,a,b,v2[v],word,err,cost,rank);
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
