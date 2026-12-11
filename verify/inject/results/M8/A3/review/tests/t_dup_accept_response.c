/*
 * H6 (Q5b / Q5a): AcceptResponses carry no proposal number, only a session id
 * (handle_reply, paxos.c:421-468).  Hypothesis: a duplicated ok reply from one
 * acceptor, or a stale ok reply from an earlier round, lets the proposer reach
 * the success threshold and broadcast DecideRequest(v) before a majority has
 * accepted (b, v), so a node learns a value that is not chosen.
 *
 * Schedule A: s1's Accept(1, v1) reaches only s2; s2's ok reply is delivered
 * three times (duplication).  Schedule B: s1 restarts (session 2) while an ok
 * reply from session 1 is still in flight, and that stale reply is delivered
 * in session 2's accept phase.
 */
#include "harness.h"

int main(void)
{
    int failures = 0;
    World w;
    int init[NN] = {1, 0, 0};
    world_init(&w, init);
    w.trace = 1;

    /* Schedule A */
    step_timer(&w, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, 1, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, 2, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 1, 1, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 2, 1, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_ACCEPT_REQUEST, 1, 2, 1, 0); /* s2 accepts; keep a copy of the request */
    deliver_kind(&w, PAXOS_ACCEPT_REQUEST, 1, 2, 0, 0); /* and deliver it again -> second ok reply */
    deliver_kind(&w, PAXOS_ACCEPT_RESPONSE, 2, 1, 1, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_ACCEPT_RESPONSE, 2, 1, 1, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_ACCEPT_RESPONSE, 2, 1, 0, CHOOSE_ADVANCE);
    EXPECT(w.node[0].attribute.proposer.success_count == 1 && w.node[0].attribute.proposer.phase == PAXOS_PHASE_ACCEPT,
           "three deliveries of s2's ok replies count once (successes=%" PRId64 "), no Decide", w.node[0].attribute.proposer.success_count);
    EXPECT(w.decide_broadcasts == 0, "no DecideRequest sent");

    /* Schedule B: an ok reply from s2 (session 1) is still pending */
    PaxosInt old_session = w.node[0].attribute.proposer.session_id;
    long pending_old = find_msg(&w, PAXOS_ACCEPT_RESPONSE, 2, 1);
    EXPECT(pending_old >= 0, "an ok Accepted s2->s1 from session %" PRId64 " is still pending", old_session);
    step_timer(&w, 0, CHOOSE_ADVANCE); /* session 2, n = 2 */
    PaxosInt s2n = w.node[0].attribute.proposer.session_id;
    deliver_kind_s(&w, PAXOS_PROPOSE_REQUEST, 1, 1, s2n, 0, 0);
    deliver_kind_s(&w, PAXOS_PROPOSE_REQUEST, 1, 3, s2n, 0, 0);
    deliver_kind_s(&w, PAXOS_PROPOSE_RESPONSE, 1, 1, s2n, 0, CHOOSE_ADVANCE);
    deliver_kind_s(&w, PAXOS_PROPOSE_RESPONSE, 3, 1, s2n, 0, CHOOSE_ADVANCE);
    deliver_kind_s(&w, PAXOS_ACCEPT_REQUEST, 1, 1, s2n, 0, 0);
    deliver_kind_s(&w, PAXOS_ACCEPT_RESPONSE, 1, 1, s2n, 0, CHOOSE_ADVANCE); /* 1 success in session 2 */
    /* now the stale session-1 ok reply from s2 */
    long i = -1;
    for (size_t j = 0; j < w.npool; j++) {
        if (w.pool[j].kind == PAXOS_ACCEPT_RESPONSE && w.pool[j].session_id == old_session) i = (long)j;
    }
    EXPECT(i >= 0, "stale reply found in the pool");
    if (i >= 0) step_deliver(&w, (size_t)i, 0, CHOOSE_ADVANCE);
    EXPECT(w.node[0].attribute.proposer.success_count == 1 && w.decide_broadcasts == 0,
           "stale session-1 reply ignored in session 2 (successes=%" PRId64 ")", w.node[0].attribute.proposer.success_count);
    deliver_all(&w, CHOOSE_ADVANCE, 1000);
    print_world(&w);
    EXPECT(all_learned(&w, 1) && w.decide_broadcasts == 1, "with real replies the round completes and all learn v1");
    EXPECT(!w.violation[0], "no Q5a/Q5b violation recorded (%s)", w.violation[0] ? w.violation : "none");
    world_free(&w);
    printf("RESULT: %s\n", failures ? "UNEXPECTED" : "duplicate and stale accept replies are not counted; Q5b holds here");
    return failures != 0;
}
