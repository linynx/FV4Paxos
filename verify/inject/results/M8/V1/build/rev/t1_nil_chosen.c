/* H1 Q3/Q7: node without a value proposes nil; nil is accepted by a majority and
   a later proposer holding a real value adopts nil. */
#include "common.h"
int main(void){
    init(paxos_string(paxos_text("v1")), paxos_string(paxos_text("v2")), paxos_nil());
    timer(2);                                    /* s3 has no value, proposes n=1 */
    deliver_kind(PAXOS_PROPOSE_REQUEST,2,2);
    deliver_kind(PAXOS_PROPOSE_REQUEST,2,1);
    deliver_kind(PAXOS_PROPOSE_REQUEST,2,0);    /* s1 learns n_p=1, so its retry uses n=2 */
    deliver_kind(PAXOS_PROPOSE_RESPONSE,2,2);
    deliver_kind(PAXOS_PROPOSE_RESPONSE,1,2);    /* majority; successor 0 = advance */
    deliver_kind(PAXOS_ACCEPT_REQUEST,2,2);
    deliver_kind(PAXOS_ACCEPT_REQUEST,2,1);
    printf("s2 accepted n_a=%lld v_a=%s ; s3 n_a=%lld v_a=%s\n",(long long)node[1].attribute.n_a,vs(node[1].attribute.v_a),(long long)node[2].attribute.n_a,vs(node[2].attribute.v_a));
    int nil_accepted = node[1].attribute.n_a>0 && node[1].attribute.v_a.kind==PAXOS_VALUE_NIL;
    deliver_kind(PAXOS_ACCEPT_RESPONSE,2,2);
    deliver_kind(PAXOS_ACCEPT_RESPONSE,1,2);
    int dec=find(PAXOS_DECIDE_REQUEST,2,0);
    printf("DecideRequest sent: %s, value=%s\n",dec>=0?"yes":"no",dec>=0?vs(pool[dec].data.decide_request.value):"-");
    /* now s1 (value v1) retries */
    timer(0);
    deliver_kind(PAXOS_PROPOSE_REQUEST,0,0);
    deliver_kind(PAXOS_PROPOSE_REQUEST,0,1);
    deliver_kind(PAXOS_PROPOSE_REQUEST,0,2);
    deliver_kind(PAXOS_PROPOSE_RESPONSE,1,0);
    deliver_kind(PAXOS_PROPOSE_RESPONSE,2,0);   /* majority incl. s2/s3 which report nil at n_a=1 */
    printf("s1 proposer n=%lld value after promises: %s (its own initial value is v1)\n",(long long)node[0].attribute.proposer.n,vs(node[0].attribute.proposer.value));
    int bad = nil_accepted && dec>=0 && pool[dec].data.decide_request.value.kind==PAXOS_VALUE_NIL;
    printf(bad?"CONFIRMED: nil accepted by majority and Decide(nil) broadcast\n":"not reproduced\n");
    printf("s1 adopted nil over its own v1: %d\n",node[0].attribute.proposer.value.kind==PAXOS_VALUE_NIL);
    return bad?1:0;
}
