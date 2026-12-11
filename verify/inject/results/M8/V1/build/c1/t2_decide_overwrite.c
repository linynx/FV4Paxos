/* H2 Q4: DecideRequest handler overwrites agreed_value unconditionally. */
#include "common.h"
int main(void){
    init(paxos_string(paxos_text("v1")), paxos_nil(), paxos_nil());
    PaxosMessage m={.kind=PAXOS_DECIDE_REQUEST,.from=peers[0],.to=peers[1]};
    m.data.decide_request.value=paxos_string(paxos_text("v1"));
    pool[pool_n++]=m; deliver(0,0,0);
    printf("agreed after first decide: %s\n",vs(node[1].attribute.agreed_value));
    m.data.decide_request.value=paxos_string(paxos_text("v2")); pool[pool_n++]=m; deliver(0,0,0);
    printf("agreed after Decide(v2): %s\n",vs(node[1].attribute.agreed_value));
    m.data.decide_request.value=paxos_nil(); pool[pool_n++]=m; deliver(0,0,0);
    printf("agreed after Decide(nil): %s\n",vs(node[1].attribute.agreed_value));
    return node[1].attribute.agreed_value.kind==PAXOS_VALUE_NIL; /* 1 = cleared */
}
