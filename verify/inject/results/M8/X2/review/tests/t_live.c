#include "net.h"
int main(void){
  PaxosValue v1=paxos_string(paxos_text("v1")), nil=paxos_nil();
  setup(v1,nil,nil);
  timer(0);
  while(nq){ if(!drain(M(PAXOS_PROPOSE_REQUEST)|M(PAXOS_PROPOSE_RESPONSE)|M(PAXOS_ACCEPT_REQUEST)|M(PAXOS_ACCEPT_RESPONSE)|M(PAXOS_DECIDE_REQUEST)|M(PAXOS_DECIDE_RESPONSE),-1)) break; }
  for(int i=0;i<3;i++) printf("s%d agreed=%s n_p=%lld n_a=%lld\n",i+1,vs(N[i].attribute.agreed_value),(long long)N[i].attribute.n_p,(long long)N[i].attribute.n_a);
  /* Q7 single proposer, others silent: the proposer restarts BEFORE replies arrive each time (timer fires repeatedly) */
  freeall(); setup(v1,nil,nil);
  for(int r=0;r<5;r++){ timer(0); drain(M(PAXOS_PROPOSE_REQUEST),-1); /* acceptors reply but replies not yet delivered */ }
  int dec=0; drain(M(PAXOS_PROPOSE_RESPONSE)|M(PAXOS_ACCEPT_REQUEST)|M(PAXOS_ACCEPT_RESPONSE)|M(PAXOS_DECIDE_REQUEST),-1);
  for(int i=0;i<3;i++) dec+=N[i].attribute.agreed_value.kind!=PAXOS_VALUE_NIL;
  printf("timer fired 5x before any reply delivered: learned nodes=%d phase=%s session=%lld\n",dec,paxos_phase_name(N[0].attribute.proposer.phase),(long long)N[0].attribute.proposer.session_id);
  freeall();
  return 0; }
