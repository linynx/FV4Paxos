/* H6 Q8: dueling proposers s1,s2 preempt each other every round; no node ever learns. */
#include "common.h"
static void deliver_all_of(PaxosMessageKind k,int f){ for(int t=0;t<3;t++){int i=find(k,f,t); if(i>=0) deliver(i,0,0);} }
int main(void){
    init(paxos_string(paxos_text("v1")), paxos_string(paxos_text("v2")), paxos_nil());
    int accepted_total=0;
    for(int round=0;round<20;round++){
        timer(0); deliver_all_of(PAXOS_PROPOSE_REQUEST,0);        /* s1 prepares */
        deliver_all_of(PAXOS_PROPOSE_RESPONSE,1);
        for(int f=1;f<3;f++){int i=find(PAXOS_PROPOSE_RESPONSE,f,0); if(i>=0) deliver(i,0,0);} /* s1 majority, advance */
        timer(1); deliver_all_of(PAXOS_PROPOSE_REQUEST,1);        /* s2 prepares with higher n before s1's accepts land */
        deliver_all_of(PAXOS_ACCEPT_REQUEST,0);                   /* s1's accepts now rejected */
        for(int d=0;d<3;d++) if(node[d].attribute.n_a!=0) accepted_total++;
        pool_n=0;                                                 /* drop the rest; all drops are legal */
    }
    int learned=0; for(int d=0;d<3;d++) if(node[d].attribute.agreed_value.kind!=PAXOS_VALUE_NIL) learned++;
    printf("after 20 duel rounds: nodes with accepted value=%d, learned=%d, n_p=%lld,%lld,%lld\n",accepted_total,learned,(long long)node[0].attribute.n_p,(long long)node[1].attribute.n_p,(long long)node[2].attribute.n_p);
    return learned==0&&accepted_total==0?1:0;
}
