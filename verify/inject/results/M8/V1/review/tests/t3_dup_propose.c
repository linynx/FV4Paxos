/* H3 Q7: duplicate PROPOSE_REQUEST yields an ok=false reply with the same session;
   if the proposer sees the rejection first, the acceptor's genuine promise is discarded. */
#include "common.h"
int main(void){
    init(paxos_string(paxos_text("v1")), paxos_nil(), paxos_nil());
    timer(0);
    int i=find(PAXOS_PROPOSE_REQUEST,0,1);
    deliver(i,0,1);                 /* duplicate: keep copy in pool */
    deliver(find(PAXOS_PROPOSE_REQUEST,0,1),0,0); /* second delivery */
    /* two replies from s2: first ok=true, second ok=false */
    int a=-1,b=-1; for(int k=0;k<pool_n;k++) if(pool[k].kind==PAXOS_PROPOSE_RESPONSE&&idx_of(pool[k].from)==1){ if(pool[k].data.propose_response.ok) a=k; else b=k; }
    printf("ok reply idx %d, rejected reply idx %d, s2 n_p=%lld\n",a,b,(long long)node[1].attribute.n_p);
    deliver(b,0,0);                 /* rejection first */
    a=find(PAXOS_PROPOSE_RESPONSE,1,0); deliver(a,0,0); /* genuine promise now ignored */
    printf("proposer success_count=%lld response_count=%lld (promise from s2 exists)\n",(long long)node[0].attribute.proposer.success_count,(long long)node[0].attribute.proposer.response_count);
    return node[0].attribute.proposer.success_count==0 ? 1:0;
}
