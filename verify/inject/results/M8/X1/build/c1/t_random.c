/* Random scheduler exploration of Q1,Q2a,Q2b,Q3,Q4,Q5a,Q5b. Usage: t_random runs steps */
#include "sim.h"
int main(int argc,char**argv){ sim_init(); long runs=argc>1?atol(argv[1]):20000; int steps=argc>2?atoi(argv[2]):80; long bad=0,chosenruns=0,learnruns=0,alllearn=0; unsigned rng=12345;
 for(long r=0;r<runs;r++){ World*w=malloc(sizeof *w); PaxosValue p[3]; for(int i=0;i<3;i++){ rng=rng*1103515245u+12345u; int c=(rng>>16)%3; p[i]=c==0?paxos_nil():c==1?V1:V2; }
  world_init(w,p[0],p[1],p[2]);
  for(int s=0;s<steps&&!w->violations;s++){ rng=rng*1103515245u+12345u; unsigned x=(rng>>8)%100; rng=rng*1103515245u+12345u; unsigned y=(rng>>8);
    if(x<60&&w->np){ int mi=y%w->np; PaxosMessage*m=&w->pool[mi]; int self=idx_of(m->from)==idx_of(m->to); int op=(y/7)%10; 
       if(!self&&op<2){ w->pool[mi]=w->pool[--w->np]; } else deliver(w,mi,(!self&&op<4),&rng); }
    else if(x<85){ timer(w,y%3,&rng); }
    else if(x<90){ command(w,y%3,(y/3)&1?V1:V2); }
    else if(w->np){ int mi=y%w->np; PaxosMessage*m=&w->pool[mi]; if(idx_of(m->from)!=idx_of(m->to)) w->pool[mi]=w->pool[--w->np]; }
    check(w); }
  if(w->nacc>=2) chosenruns++; { int l=0; for(int i=0;i<3;i++) if(w->s[i].attribute.agreed_value.kind) l++; if(l) learnruns++; if(l==3) alllearn++; }
  if(w->violations){ bad++; if(bad<=5) printf("run %ld: %s\n",r,w->why); }
  world_free(w); free(w);} printf("runs=%ld violating=%ld acc>=2:%ld someone_learned:%ld all_learned:%ld\n",runs,bad,chosenruns,learnruns,alllearn); return bad!=0; }
