/*
 * H1 (Q2a): proposal numbers are n_p + 1 (paxos_start_propose, paxos.c:243),
 * so different nodes use the same number, and AcceptRequest uses ">="
 * (handle_request, paxos.c:357).  Hypothesis: two proposers both running
 * ballot 1 can get two different values accepted at ballot 1 by majorities.
 *
 * Schedule: s1(v1) and s2(v2) both fire their timers before receiving
 * anything, so both send Prepare(n=1).  Each acceptor promises ballot 1 once.
 * s1 wins {s1,s3}; s2 holds only its own promise.  s1's Accept(1,v1) is then
 * delivered to s2, which accepts although it promised ballot 1 to s2's own
 * proposer.  s2 is then driven as far as it can go.
 */
#include "harness.h"

int main(void)
{
    int failures = 0;
    World w;
    int init[NN] = {1, 2, 0};
    world_init(&w, init);
    w.trace = 1;

    step_timer(&w, 0, CHOOSE_ADVANCE);
    step_timer(&w, 1, CHOOSE_ADVANCE);
    EXPECT(w.node[0].attribute.proposer.n == 1 && w.node[1].attribute.proposer.n == 1,
           "s1 and s2 both use proposal number 1 (n1=%" PRId64 ", n2=%" PRId64 ")",
           w.node[0].attribute.proposer.n, w.node[1].attribute.proposer.n);

    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, 1, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, 3, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 2, 2, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 2, 3, 0, 0); /* rejected: 1 > 1 is false */
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 2, 1, 0, 0); /* rejected */
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, 2, 0, 0); /* rejected */

    /* s2 collects its replies: one ok (itself), two rejections */
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 2, 2, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 3, 2, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 1, 2, 0, CHOOSE_ADVANCE);
    EXPECT(w.node[1].attribute.proposer.phase == PAXOS_PHASE_PROPOSE &&
               w.node[1].attribute.proposer.success_count == 1,
           "s2 cannot reach a majority of promises for ballot 1 (successes=%" PRId64 ")",
           w.node[1].attribute.proposer.success_count);

    /* s1 collects a majority and advances */
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 1, 1, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 3, 1, 0, CHOOSE_ADVANCE);
    EXPECT(w.node[0].attribute.proposer.phase == PAXOS_PHASE_ACCEPT, "s1 reaches the accept phase with ballot 1");

    deliver_kind(&w, PAXOS_ACCEPT_REQUEST, 1, 2, 0, 0);
    EXPECT(w.node[1].attribute.n_a == 1 && vidx(w.node[1].attribute.v_a) == 1,
           "s2 accepts s1's (1, v1) although it promised ballot 1 to its own proposer");

    /* finish everything in FIFO order */
    deliver_all(&w, CHOOSE_ADVANCE, 1000);
    print_world(&w);
    EXPECT(w.chosen == (1u << 1), "only v1 is chosen (chosen mask 0x%x)", w.chosen);

    /* s2 retries: it must adopt v1 */
    step_timer(&w, 1, CHOOSE_ADVANCE);
    deliver_all(&w, CHOOSE_ADVANCE, 1000);
    print_world(&w);
    EXPECT(all_learned(&w, 1), "after s2 retries, every node holds v1");
    EXPECT(!w.violation[0], "no safety violation recorded (%s)", w.violation[0] ? w.violation : "none");
    world_free(&w);
    printf("RESULT: %s\n", failures ? "UNEXPECTED" : "ballot reuse observed; Q2a not violated");
    return failures != 0;
}
