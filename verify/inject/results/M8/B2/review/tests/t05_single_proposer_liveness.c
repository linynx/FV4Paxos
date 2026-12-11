/* H10 (Q7): with one remaining proposer and all messages delivered, every node learns,
 * but the proposer only climbs one proposal number per timeout because it ignores the
 * n_p carried by rejections (start_propose uses its own n_p + 1).
 * Setup: s3 (v2) runs GAP rounds that reach only s2 and s3 and never get past phase 1
 * (the scheduler keeps the non-advancing successor), so s2,s3 have n_p = GAP and s1 n_p = 0.
 * Then only s1 (v1) times out, each time followed by full delivery. */
#include "harness.h"

int main(int argc, char **argv)
{
    int gap = argc > 1 ? atoi(argv[1]) : 10;
    Sys s;
    harness_globals();
    PaxosValue init[NNODES] = {V1, NIL_V, V2};
    sys_init(&s, init);
    for (int r = 0; r < gap; r++) {
        fire_timer(&s, 2);
        drop(&s, PAXOS_PROPOSE_REQUEST, 2, 0);
        deliver(&s, PAXOS_PROPOSE_REQUEST, 2, 1, 0);
        deliver(&s, PAXOS_PROPOSE_REQUEST, 2, 2, 0);
        deliver(&s, PAXOS_PROPOSE_RESPONSE, 1, 2, 0);
        size_t c = deliver(&s, PAXOS_PROPOSE_RESPONSE, 2, 2, 1); /* keep the non-advanced successor */
        if (r == 0) printf("handler successors at majority: %zu (picked index 1 = stay in phase 1)\n", c);
    }
    dump(&s, "after s3's preparatory rounds");
    int retries = 0;
    while (vid(s.node[0].attribute.agreed_value) == 0 && retries < 1000) {
        fire_timer(&s, 0);
        retries++;
        drain(&s);
    }
    dump(&s, "after s1 retries");
    int all = 1;
    for (int i = 0; i < NNODES; i++) all &= vid(s.node[i].attribute.agreed_value) != 0;
    printf("gap=%d: s1 needed %d timer rounds; all nodes learned: %d\n", gap, retries, all);
    print_counters(&s);
    sys_free(&s);
    return 0;
}
