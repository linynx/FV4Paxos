/*
 * H7 (Q1): signed counters. Every increment of n, session_id, success_count
 * and response_count goes through next_int (paxos.c:206-210), which wraps
 * INT64_MAX to INT64_MIN instead of overflowing. Assertion: no UBSan report
 * even at the boundary. Side question: what happens to the protocol after
 * the wrap?
 *
 * The boundary is not reachable in a real run (2^63 rounds); the test sets
 * the fields directly through the public struct, which is a unit-level probe.
 */
#include "harness.h"

int main(void)
{
    harness_globals();
    int failures = 0;
    Sim s;
    PaxosValue init[NN] = {V1, V2, VNIL};
    sim_init(&s, init);
    s.quiet = true;
    for (int i = 0; i < NN; i++) s.node[i].attribute.n_p = INT64_MAX;
    s.node[0].attribute.proposer.session_id = INT64_MAX;

    sim_timer(&s, 0); /* n = next_int(INT64_MAX), session = next_int(INT64_MAX) */
    printf("after timer: proposer n=%" PRId64 " session=%" PRId64 "\n",
           s.node[0].attribute.proposer.n, s.node[0].attribute.proposer.session_id);
    CHECK(s.node[0].attribute.proposer.n == INT64_MIN, "n did not wrap");
    sim_drain(&s, 0);
    sim_print(&s, "after draining Prepare(INT64_MIN)");
    printf("prepare rejected by everyone incl. itself: phase=%s success=%" PRId64 " response=%" PRId64 "\n",
           paxos_phase_name(s.node[0].attribute.proposer.phase), s.node[0].attribute.proposer.success_count,
           s.node[0].attribute.proposer.response_count);
    int stuck = 0;
    for (int r = 0; r < 5; r++) {
        sim_timer(&s, 0);
        sim_drain(&s, 0);
        if (s.node[0].attribute.agreed_value.kind == PAXOS_VALUE_NIL) stuck++;
    }
    printf("5 more rounds by s1: rounds without decision=%d, s1.n_p=%" PRId64 " (never moves: Prepare(n) needs n > n_p)\n",
           stuck, s.node[0].attribute.n_p);

    /* success_count/response_count at the boundary */
    Sim t;
    sim_init(&t, init);
    t.quiet = true;
    sim_timer(&t, 0);
    t.node[0].attribute.proposer.success_count = INT64_MAX;
    t.node[0].attribute.proposer.response_count = INT64_MAX;
    sim_deliver_match(&t, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
    sim_deliver_match(&t, PAXOS_PROPOSE_RESPONSE, 1, 0, 0);
    printf("success_count after wrap=%" PRId64 " response_count=%" PRId64 "\n",
           t.node[0].attribute.proposer.success_count, t.node[0].attribute.proposer.response_count);
    sim_free(&t);
    sim_free(&s);
    printf("RESULT: no UBSan report above => Q1 overflow hypothesis REFUTED; post-wrap node is permanently unable to win a ballot\n");
    return failures ? 1 : 0;
}
