/* U3: the DecideRequest handler writes v_a but not n_a, so a node can report a
 * (n_a, v_a) pair it never accepted in response to an AcceptRequest. Harmless today only
 * because proposers ignore v_a (H1). */
#include "harness.h"

int main(void)
{
    Sys s;
    harness_globals();
    PaxosValue init[NNODES] = {V1, NIL_V, NIL_V};
    sys_init(&s, init);
    fire_timer(&s, 0);
    drop(&s, PAXOS_PROPOSE_REQUEST, 0, 2);
    deliver(&s, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    deliver(&s, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
    deliver(&s, PAXOS_PROPOSE_RESPONSE, 0, 0, 0);
    deliver(&s, PAXOS_PROPOSE_RESPONSE, 1, 0, 0);
    drop(&s, PAXOS_ACCEPT_REQUEST, 0, 2);
    deliver(&s, PAXOS_ACCEPT_REQUEST, 0, 0, 0);
    deliver(&s, PAXOS_ACCEPT_REQUEST, 0, 1, 0);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, 0, 0, 0);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, 1, 0, 0);
    deliver(&s, PAXOS_DECIDE_REQUEST, 0, 2, 0);
    dump(&s, "s3 got only the DecideRequest");
    size_t s3_accepts = 0;
    for (size_t k = 0; k < s.nhist; k++) s3_accepts += s.hist[k].node == 2;
    printf("s3 accept events: %zu, s3 reports (n_a=%lld, v_a=%s)\n", s3_accepts,
           (long long)s.node[2].attribute.n_a, vname(s.node[2].attribute.v_a));
    sys_free(&s);
    return 0;
}
