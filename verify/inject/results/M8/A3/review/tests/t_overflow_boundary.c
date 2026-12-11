/*
 * H7 (Q1): proposal numbers and session ids are incremented on every retry
 * (paxos_start_propose, paxos.c:243-244) and counters on every reply
 * (handle_reply, paxos.c:447-456).  Hypothesis: with enough retries these
 * PaxosInt (int64_t) increments overflow, which is undefined behaviour in C.
 *
 * The boundary state is planted directly (n_p and session_id = INT64_MAX);
 * the scheduler cannot reach it in practice because each proposal raises the
 * largest ballot by at most one.  The test then runs timer, Prepare, Accept,
 * replies, hashing and equality at the boundary under UBSan.
 */
#include "harness.h"

int main(void)
{
    int failures = 0;
    World w;
    int init[NN] = {1, 2, 0};
    world_init(&w, init);
    for (int k = 0; k < NN; k++) w.node[k].attribute.n_p = INT64_MAX - 1;
    w.node[0].attribute.proposer.session_id = INT64_MAX;
    w.trace = 1;

    step_timer(&w, 0, CHOOSE_ADVANCE); /* n = INT64_MAX, session wraps to INT64_MIN */
    EXPECT(w.node[0].attribute.proposer.n == INT64_MAX && w.node[0].attribute.proposer.session_id == INT64_MIN,
           "ballot INT64_MAX, session id wrapped to INT64_MIN without UB");
    deliver_all(&w, CHOOSE_ADVANCE, 1000);
    EXPECT(all_learned(&w, 1), "a round at ballot INT64_MAX still completes");

    /* next retry: n_p = INT64_MAX -> ballot wraps to INT64_MIN */
    step_timer(&w, 1, CHOOSE_ADVANCE);
    EXPECT(w.node[1].attribute.proposer.n == INT64_MIN, "next ballot wraps to INT64_MIN (defined, via next_int)");
    deliver_all(&w, CHOOSE_ADVANCE, 1000);
    EXPECT(w.node[1].attribute.proposer.phase == PAXOS_PHASE_PROPOSE,
           "the wrapped ballot is rejected everywhere: that proposer can never win again");
    uint64_t h = paxos_server_hash(&w.node[1]);
    bool eq;
    paxos_server_equals(&w.node[1], &w.node[1], &eq);
    printf("  hash at boundary = %016llx, self-equal=%d\n", (unsigned long long)h, eq);
    EXPECT(!w.violation[0], "no safety violation recorded (%s)", w.violation[0] ? w.violation : "none");
    world_free(&w);
    printf("RESULT: %s\n", failures ? "UNEXPECTED" : "no signed overflow at INT64_MAX (UBSan clean)");
    return failures != 0;
}
