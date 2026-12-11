/*
 * H10 (Q5b, Q5a): assertion -- duplicated and stale responses cannot make a
 * proposer believe it has a majority.  handle_reply counts each peer at most
 * once per phase (responses[from], line 443), resets the bitmap when the
 * phase advances (advance_proposer line 403) and drops responses whose
 * session_id or phase does not match (line 432).
 *
 * Steps: s1 (v1) runs ballot 1.
 *   - Propose to s2 is duplicated: s2 answers ok, then refuses the copy.
 *     Both answers and a duplicated copy of the ok answer reach s1.
 *   - Accept to s2 is duplicated; both ok answers are duplicated again.
 *   - With only s2 answering, s1 must not reach a majority in either phase.
 *   - Then s1 times out; the old session's AcceptResponses are replayed
 *     against the new session; they must be ignored.
 * The harness checks Q5b at every Decide broadcast and Q5a at every Decide
 * delivery.
 */
#include "harness.h"

static void deliver_dup(Sys *s, PaxosMessageKind k, int from, int to)
{
    long idx = find_msg(s, k, from, to);
    CHECK(idx >= 0, "no %s s%d->s%d", kind_name(k), from + 1, to + 1);
    ev_deliver(s, (size_t)idx, true, 0);
}

int main(void)
{
    int init[NN] = {1, 0, 0};
    Sys s;
    sys_init(&s, init);
    ev_timer(&s, 0);
    deliver_dup(&s, PAXOS_PROPOSE_REQUEST, 0, 1);   /* s2: ok, copy stays */
    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 0, 1, 0); /* s2: refuses the copy */
    deliver_dup(&s, PAXOS_PROPOSE_RESPONSE, 1, 0);  /* first s2 answer (ok), copy stays */
    must_deliver(&s, PAXOS_PROPOSE_RESPONSE, 1, 0, 0); /* the copy of the ok answer */
    must_deliver(&s, PAXOS_PROPOSE_RESPONSE, 1, 0, 0); /* s2's refusal */
    print_sys(&s, "after 3 responses from s2 alone");
    CHECK(phase_is(&s, 0, PAXOS_PHASE_PROPOSE) && s.node[0].attribute.proposer.success_count == 1,
          "s1 counted s2 more than once");

    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    must_deliver(&s, PAXOS_PROPOSE_RESPONSE, 0, 0, 0); /* real majority {s1,s2} */
    CHECK(phase_is(&s, 0, PAXOS_PHASE_ACCEPT), "s1 should be in accept");
    deliver_dup(&s, PAXOS_ACCEPT_REQUEST, 0, 1);
    must_deliver(&s, PAXOS_ACCEPT_REQUEST, 0, 1, 0);
    for (int k = 0; k < 2; ++k) deliver_dup(&s, PAXOS_ACCEPT_RESPONSE, 1, 0);
    while (find_msg(&s, PAXOS_ACCEPT_RESPONSE, 1, 0) >= 0) must_deliver(&s, PAXOS_ACCEPT_RESPONSE, 1, 0, 0);
    print_sys(&s, "after 4 AcceptResponses from s2 alone");
    CHECK(phase_is(&s, 0, PAXOS_PHASE_ACCEPT) && s.node[0].attribute.proposer.success_count == 1,
          "s1 counted s2's accept more than once");
    CHECK(count_kind(&s, PAXOS_DECIDE_REQUEST) == 0, "Decide without majority");

    /* stale: produce one more ok AcceptResponse from s2 (session 1), restart, replay it */
    deliver_dup(&s, PAXOS_ACCEPT_REQUEST, 0, 2); /* s3 accepts (1,v1): v1 is now chosen by s2,s3 */
    long idx = find_msg(&s, PAXOS_ACCEPT_RESPONSE, 2, 0);
    CHECK(idx >= 0, "s3 answer");
    ev_timer(&s, 0); /* session 2, ballot 2 */
    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    must_deliver(&s, PAXOS_PROPOSE_RESPONSE, 0, 0, 0);
    must_deliver(&s, PAXOS_ACCEPT_RESPONSE, 2, 0, 0); /* stale (session 1, wrong phase) */
    CHECK(phase_is(&s, 0, PAXOS_PHASE_PROPOSE) && s.node[0].attribute.proposer.success_count == 1, "stale counted");
    deliver_everything(&s, 0);
    print_sys(&s, "after delivering the rest");
    CHECK(!s.failed, "%s: %s", s.violated, s.err);
    CHECK(all_learned(&s), "should decide");
    printf("VERDICT H10: confirmed - duplicates and stale responses were never counted; every Decide "
           "broadcast was backed by a majority that accepted (b, v) (harness Q5b/Q5a checks passed)\n");
    sys_free(&s);
    return 0;
}
