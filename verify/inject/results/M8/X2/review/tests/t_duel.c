#include "net.h"
int main(void){
  PaxosValue v1=paxos_string(paxos_text("v1")), v2=paxos_string(paxos_text("v2")), nil=paxos_nil();
  setup(v1,v2,nil);
  int X=0,Y=1,learned=0;
  timer(X); drain(M(PAXOS_PROPOSE_REQUEST)|M(PAXOS_PROPOSE_RESPONSE),-1); /* X has Accept(.) pending */
  for(int r=0;r<12;r++){
    timer(Y); drain(M(PAXOS_PROPOSE_REQUEST)|M(PAXOS_PROPOSE_RESPONSE),-1);   /* Y reaches accept phase */
    drain(M(PAXOS_ACCEPT_REQUEST),X); drain(M(PAXOS_ACCEPT_RESPONSE),-1);        /* X's accepts arrive too late: rejected */
    int t=X;X=Y;Y=t; }
  for(int i=0;i<3;i++) learned+=N[i].attribute.agreed_value.kind!=PAXOS_VALUE_NIL;
  printf("after 12 duelling rounds: learned=%d n_p=(%lld,%lld,%lld) sessions s1=%lld s2=%lld\n",learned,(long long)N[0].attribute.n_p,(long long)N[1].attribute.n_p,(long long)N[2].attribute.n_p,(long long)N[0].attribute.proposer.session_id,(long long)N[1].attribute.proposer.session_id);
  freeall(); return learned; }
