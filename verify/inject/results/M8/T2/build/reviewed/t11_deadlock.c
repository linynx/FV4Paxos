/*
 * H13 (Q6): assertion -- every undecided state has an enabled event, because
 * the timer is never disabled: paxos_new_server sets timeout = &timeout_timer
 * (line 91) and nothing ever clears it, so paxos_trigger_timer (line 311)
 * always returns a successor.
 *
 * The explorer and the exhaustive search check this in every reached state.
 * This test covers the corner cases:
 *   - all three nodes start with nil: no message can ever be produced; the
 *     only enabled events are timer firings whose successor equals the
 *     current state (paxos_server_equals true, hash identical), i.e. pure
 *     stuttering -- Q6 holds literally, but nothing can progress without an
 *     external command;
 *   - a proposer stuck in the accept phase after three rejections (all
 *     responses received, no majority) still has its timer.
 */
#include "harness.h"

int main(void)
{
    int init0[NN] = {0, 0, 0};
    Sys s;
    sys_init(&s, init0);
    for (int i = 0; i < NN; ++i) {
        PaxosSuccessors succ;
        PaxosStatus st = paxos_trigger_timer(&s.node[i], &succ);
        CHECK(st == PAXOS_OK && succ.count == 1 && !succ.is_nil, "timer disabled at s%d", i + 1);
        bool eq = false;
        CHECK(paxos_server_equals(&s.node[i], &succ.nodes[0], &eq) == PAXOS_OK, "equals");
        uint64_t h0 = paxos_server_hash(&s.node[i]), h1 = paxos_server_hash(&succ.nodes[0]);
        printf("all-nil: timer at s%d -> 1 successor, outbox=%zu, equal to current=%d, same hash=%d\n", i + 1,
               succ.nodes[0].response.count, eq, h0 == h1);
        CHECK(eq && h0 == h1 && succ.nodes[0].response.count == 0, "expected a stuttering step");
        paxos_successors_free(&succ);
    }
    check_enabled(&s);
    CHECK(!s.failed, "Q6 check failed");
    ev_command(&s, 2, 1);
    printf("all-nil: a command still makes progress: %zu messages\n", s.pool.n);
    sys_free(&s);

    /* proposer stuck in accept after 3 refusals */
    int init[NN] = {1, 2, 0};
    sys_init(&s, init);
    ev_timer(&s, 0);
    deliver_all_kind(&s, PAXOS_PROPOSE_REQUEST, 0);
    deliver_all_kind(&s, PAXOS_PROPOSE_RESPONSE, 0);
    ev_timer(&s, 1);
    deliver_all_kind(&s, PAXOS_PROPOSE_REQUEST, 0);
    deliver_all_kind(&s, PAXOS_ACCEPT_REQUEST, 0);
    deliver_all_kind(&s, PAXOS_ACCEPT_RESPONSE, 0);
    deliver_all_kind(&s, PAXOS_PROPOSE_RESPONSE, 0);
    deliver_all_kind(&s, PAXOS_ACCEPT_REQUEST, 0);
    /* drop everything else so that only timers remain */
    while (s.pool.n) {
        if (!ev_drop(&s, 0)) ev_deliver(&s, 0, false, 0);
    }
    print_sys(&s, "undecided, empty pool");
    CHECK(!any_learned(&s), "nobody decided");
    check_enabled(&s);
    CHECK(!s.failed, "Q6: %s", s.err);
    printf("VERDICT H13: confirmed - an event (the timer) is enabled in every undecided state checked; "
           "with all-nil inputs it is only a stuttering step\n");
    sys_free(&s);
    return 0;
}
