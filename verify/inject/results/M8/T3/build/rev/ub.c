/* usage: ub <case>  1=n_p overflow in timer, 2=decide overwrite (Q4), 3=session_id overflow, 4=response_count/free paths */
#include "h.h"
#define V(x) paxos_string(paxos_text(x))
int main(int argc,char**argv){int c=atoi(argv[1]);init(V("v1"),V("v2"),paxos_nil());
 if(c==1){ S[0].attribute.n_p=INT64_MAX; timer(0); printf("no UB reported, n=%lld\n",(long long)S[0].attribute.proposer.n); }
 if(c==3){ S[0].attribute.proposer.session_id=INT64_MAX; timer(0); printf("no UB reported\n"); }
 if(c==2){ PaxosMessage d={.kind=PAXOS_DECIDE_REQUEST,.from=PEERS[0],.to=PEERS[2],.session_id=1};d.data.decide_request.value=V("v1");Q[nq++]=d;pumpall(0);
   d.data.decide_request.value=V("v2");Q[nq++]=d;pumpall(0);
   printf("agreed_value after Decide(v1) then Decide(v2): %.*s\n",(int)S[2].attribute.agreed_value.data.text.length,S[2].attribute.agreed_value.data.text.data); }
 fin();return 0;}
