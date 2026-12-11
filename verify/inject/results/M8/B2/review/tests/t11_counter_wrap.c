/* H14 (Q1) boundary check: next_int wraps INT64_MAX to INT64_MIN instead of overflowing.
 * The starting state is CONSTRUCTED (n_p = INT64_MAX at every node, session_id = INT64_MAX at
 * s1); the scheduler cannot reach it in any practical run. Checks that UBSan stays silent and
 * shows what the wrap does to progress. */
#include "harness.h"
#include <stdint.h>

int main(void)
{
    Sys s;
    harness_globals();
    PaxosValue init[NNODES] = {V1, NIL_V, NIL_V};
    sys_init(&s, init);
    for (int i = 0; i < NNODES; i++) s.node[i].attribute.n_p = INT64_MAX;
    s.node[0].attribute.proposer.session_id = INT64_MAX;
    for (int t = 0; t < 3; t++) {
        fire_timer(&s, 0);
        printf("round %d: proposal n=%lld session=%lld\n", t + 1, (long long)s.node[0].attribute.proposer.n,
               (long long)s.node[0].attribute.proposer.session_id);
        drain(&s);
    }
    dump(&s, "after 3 rounds");
    print_counters(&s);
    return sys_free(&s), 0;
}
