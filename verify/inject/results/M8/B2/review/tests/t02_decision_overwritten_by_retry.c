/* H3 (Q4, also Q2a/Q2b): a fully completed decision is overwritten.
 * s1 (v1) runs a round with every message delivered: all three nodes learn v1.
 * Then s3 (initial value v2) times out. paxos_trigger_timer never checks agreed_value,
 * paxos_start_propose uses n = n_p + 1 = 2, the promises carry v_a = v1 but are ignored,
 * and the DecideRequest(v2) handler overwrites agreed_value at every node. */
#include "harness.h"

int main(void)
{
    Sys s;
    harness_globals();
    PaxosValue init[NNODES] = {V1, NIL_V, V2};
    sys_init(&s, init);
    s.verbose = 1;
    fire_timer(&s, 0);
    drain(&s);
    dump(&s, "after s1's round, all messages delivered");
    int all_v1 = 1;
    for (int i = 0; i < NNODES; i++) all_v1 &= vid(s.node[i].attribute.agreed_value) == 1;
    printf("all nodes learned v1: %d\n", all_v1);
    size_t c = fire_timer(&s, 2); /* s3 times out after the decision */
    printf("s3 timer successors: %zu, pending messages: %zu\n", c, s.npool);
    drain(&s);
    dump(&s, "after s3's timer round, all messages delivered");
    print_counters(&s);
    printf("RESULT: Q4 %s, Q2a %s\n", s.q4 ? "VIOLATED" : "held", s.q2a ? "VIOLATED" : "held");
    sys_free(&s);
    return 0;
}
