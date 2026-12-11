#include "sim.h"
/* deliver first pool message matching kind/from/to (-1 any) ; returns 1 if delivered */
static int dl(World*w,PaxosMessageKind k,int from,int to,unsigned*rng,int pickidx){
  for(int i=0;i<w->np;i++){ PaxosMessage*m=&w->pool[i]; if(m->kind!=k) continue; if(from>=0&&idx_of(m->from)!=from) continue; if(to>=0&&idx_of(m->to)!=to) continue;
    deliver(w,i,0,rng); (void)pickidx; return 1; } return 0; }
static void drop_all_to(World*w,int to){ for(int i=0;i<w->np;){ if(idx_of(w->pool[i].to)==to&&idx_of(w->pool[i].from)!=to) w->pool[i]=w->pool[--w->np]; else i++; } }
static void drop_all(World*w){ w->np=0; }
static int learned(World*w){int c=0;for(int i=0;i<NN;i++) if(w->s[i].attribute.agreed_value.kind) c++; return c;}

/* H3 (Q4): DecideRequest unconditionally overwrites agreed_value */
static void t_decide_overwrite(void){ World*w=malloc(sizeof*w); world_init(w,paxos_nil(),paxos_nil(),paxos_nil()); drop_all(w);
  PaxosMessage m={.kind=PAXOS_DECIDE_REQUEST,.from=PEERS[0],.to=PEERS[1]}; m.data.decide_request.value=V1; PaxosSuccessors su;
  paxos_message_handler(&w->s[1],&m,&su); adopt(w,1,&su.nodes[0]); paxos_successors_free(&su); check(w); w->violations=0; w->why[0]=0;
  m.data.decide_request.value=V2; paxos_message_handler(&w->s[1],&m,&su); adopt(w,1,&su.nodes[0]); paxos_successors_free(&su);
  check(w); printf("H3 Q4 overwrite: agreed_value now %.2s, violations=%d (%s)\n",w->s[1].attribute.agreed_value.data.text.data,w->violations,w->why); world_free(w); free(w);}

/* H4: paxos_server_equals ignores agreed_value, hash includes it */
static void t_equals(void){ World*w=malloc(sizeof*w); world_init(w,V1,paxos_nil(),paxos_nil()); drop_all(w);
  PaxosServer a,b; paxos_server_copy(&w->s[1],&a); paxos_server_copy(&w->s[1],&b); b.attribute.agreed_value=V1; bool eq=false; paxos_server_equals(&a,&b,&eq);
  printf("H4 equals(a,b differing only in agreed_value)=%d hash_equal=%d\n",eq,paxos_server_hash(&a)==paxos_server_hash(&b));
  /* also ignores session_id and peers */
  paxos_server_free(&a);paxos_server_free(&b); world_free(w); free(w);}

/* H5: propose_response equality ignores n_p but hash includes it */
static void t_msgeq(void){ PaxosMessage a={.kind=PAXOS_PROPOSE_RESPONSE,.from=PEERS[0],.to=PEERS[1]},b=a; a.data.propose_response.n_p=1; b.data.propose_response.n_p=7;
  printf("H5 message_equals=%d hash_equal=%d\n",paxos_message_equals(&a,&b),paxos_message_hash(&a)==paxos_message_hash(&b)); }

/* H2 (Q2a/Q8): timer fired twice before self-delivery reuses same proposal number */
static void t_samen(void){ World*w=malloc(sizeof*w); world_init(w,V1,paxos_nil(),paxos_nil()); unsigned rng=1; PaxosInt n0=w->s[0].attribute.proposer.n; timer(w,0,&rng);
  printf("H2 n after init=%ld, after 2nd timer before self-delivery=%ld (session %ld)\n",(long)n0,(long)w->s[0].attribute.proposer.n,(long)w->s[0].attribute.proposer.session_id); world_free(w); free(w);}

/* H6 (Q8): two proposers duel, alternating prepare/accept; no learning ever */
static void t_duel(void){ World*w=malloc(sizeof*w); world_init(w,V1,V2,paxos_nil()); unsigned rng=7; drop_all(w); 
  for(int round=0;round<40&&!w->violations;round++){ int a=round%2, b=1-a; /* a prepares, gets promises from a and s3; b then prepares higher and gets promises from b,s3; a's accepts rejected */
    timer(w,a,&rng); 
    dl(w,PAXOS_PROPOSE_REQUEST,a,a,&rng,0); dl(w,PAXOS_PROPOSE_REQUEST,a,2,&rng,0);
    dl(w,PAXOS_PROPOSE_RESPONSE,a,a,&rng,0); dl(w,PAXOS_PROPOSE_RESPONSE,2,a,&rng,0); /* a advances? (branch pick random) */
    /* b preempts with higher n */
    timer(w,b,&rng); /* b.n = b.n_p+1 may be <= a's n_p */
    /* b requests delivered to b, s3, and a */
    dl(w,PAXOS_PROPOSE_REQUEST,b,b,&rng,0); dl(w,PAXOS_PROPOSE_REQUEST,b,2,&rng,0); dl(w,PAXOS_PROPOSE_REQUEST,b,a,&rng,0);
    /* deliver a's accept requests now (after preemption) */
    for(int k=0;k<4;k++){ dl(w,PAXOS_ACCEPT_REQUEST,a,-1,&rng,0);} 
    for(int k=0;k<6;k++){ dl(w,PAXOS_ACCEPT_RESPONSE,-1,a,&rng,0);} drop_all(w); check(w); }
  printf("H6 duel: learned=%d after 40 rounds, violations=%d n_p=[%ld %ld %ld]\n",learned(w),w->violations,(long)w->s[0].attribute.n_p,(long)w->s[1].attribute.n_p,(long)w->s[2].attribute.n_p); world_free(w); free(w);}

/* H7 (Q7): single proposer s1; s3 messages dropped. FIFO delivery among s1,s2 */
static void t_liveness(int dropthird){ World*w=malloc(sizeof*w); world_init(w,V1,paxos_nil(),paxos_nil()); unsigned rng=3;
  /* give s2 a high n_p to force retries */ w->s[1].attribute.n_p=5;
  for(int iter=0;iter<12&&learned(w)<(dropthird?2:3);iter++){ if(dropthird) drop_all_to(w,2);
    for(int k=0;k<30&&w->np;k++){ if(dropthird) drop_all_to(w,2); deliver(w,0,0,&rng); }
    timer(w,0,&rng); }
  /* final drain */
  for(int k=0;k<60&&w->np;k++){ if(dropthird) drop_all_to(w,2); deliver(w,0,0,&rng);} check(w);
  printf("H7 liveness dropthird=%d learned=%d n_p=[%ld %ld %ld] viol=%d\n",dropthird,learned(w),(long)w->s[0].attribute.n_p,(long)w->s[1].attribute.n_p,(long)w->s[2].attribute.n_p,w->violations); world_free(w); free(w);}

/* H8 (Q5/Q4 side): timer after decision restarts a round on a learned node; value must stay */
static void t_retry_after_decide(void){ World*w=malloc(sizeof*w); world_init(w,V1,V2,paxos_nil()); unsigned rng=11; drop_all(w);
  /* s1 round to completion with everyone */
  timer(w,0,&rng); for(int k=0;k<200&&w->np;k++){ deliver(w,0,0,&rng);} 
  int l=learned(w); /* now s2 (v2) retries, s3 via timer */
  timer(w,1,&rng); for(int k=0;k<200&&w->np;k++){ deliver(w,0,0,&rng);} check(w);
  printf("H8 retry after decide: learned_before=%d learned_after=%d agreed=[%s %s %s] viol=%d %s\n",l,learned(w),
    w->s[0].attribute.agreed_value.kind?w->s[0].attribute.agreed_value.data.text.data:"nil",w->s[1].attribute.agreed_value.kind?w->s[1].attribute.agreed_value.data.text.data:"nil",w->s[2].attribute.agreed_value.kind?w->s[2].attribute.agreed_value.data.text.data:"nil",w->violations,w->why); world_free(w); free(w);}

/* H9 (Q3): send_command with nil erases proposer's initial value */
static void t_nilcmd(void){ World*w=malloc(sizeof*w); world_init(w,V1,paxos_nil(),paxos_nil()); drop_all(w); command(w,0,paxos_nil());
  printf("H9 after nil command: initial_value.kind=%d (was STRING), pool=%d msgs\n",w->s[0].attribute.proposer.initial_value.kind,w->np); world_free(w); free(w);}

int main(void){ sim_init(); t_decide_overwrite(); t_equals(); t_msgeq(); t_samen(); t_duel(); t_liveness(1); t_liveness(0); t_retry_after_decide(); t_nilcmd(); return 0; }
