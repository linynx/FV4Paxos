/*
 * H4 (Q3 / Q2a): on DecideRequest the acceptor overwrites v_a but keeps n_a
 * (handle_request, paxos.c:364-366).  Hypothesis: this produces an acceptor
 * state (n_a, v_a) that no AcceptRequest ever carried, and a later proposer
 * that trusts the promise could pick a value that is not the chosen one.
 *
 * Schedule: s1 gets (1, v1) accepted by s3 only; s2 gets (2, v2) chosen by
 * {s1, s2}; Decide(v2) reaches s3, whose state becomes (n_a=1, v_a=v2).
 * Then s1 retries with ballot 3 and hears promises from s3 and s1.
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
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, 1, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, 3, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, 2, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 1, 1, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 3, 1, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_ACCEPT_REQUEST, 1, 3, 0, 0); /* s3 accepts (1, v1) */
    drop_kind(&w, PAXOS_ACCEPT_REQUEST, 1, 2);
    /* Accept s1->s1 stays pending for now (self messages are delayed, not lost) */

    step_timer(&w, 1, CHOOSE_ADVANCE); /* s2: n = n_p + 1 = 2 */
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 2, 2, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 2, 1, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 2, 2, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 1, 2, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_ACCEPT_REQUEST, 2, 1, 0, 0);
    deliver_kind(&w, PAXOS_ACCEPT_REQUEST, 2, 2, 0, 0);
    deliver_kind(&w, PAXOS_ACCEPT_RESPONSE, 1, 2, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_ACCEPT_RESPONSE, 2, 2, 0, CHOOSE_ADVANCE); /* s2 broadcasts Decide(v2) */
    deliver_kind(&w, PAXOS_ACCEPT_REQUEST, 1, 1, 0, 0);               /* late self Accept(1,v1): rejected */
    EXPECT(w.chosen == (1u << 2), "v2 is chosen at ballot 2 by {s1,s2}");

    printf("  before Decide at s3: n_a=%" PRId64 " v_a=%s\n", w.node[2].attribute.n_a,
           VNAME[vidx(w.node[2].attribute.v_a)]);
    deliver_kind(&w, PAXOS_DECIDE_REQUEST, 2, 3, 0, 0);
    printf("  after  Decide at s3: n_a=%" PRId64 " v_a=%s\n", w.node[2].attribute.n_a,
           VNAME[vidx(w.node[2].attribute.v_a)]);
    int carried = 0;
    for (size_t i = 0; i < w.nacc; i++) carried |= w.acc[i].n == 1 && w.acc[i].v == 2;
    EXPECT(w.node[2].attribute.n_a == 1 && vidx(w.node[2].attribute.v_a) == 2 && !carried,
           "s3 now reports (n_a=1, v_a=v2), a pair no AcceptRequest ever carried [behaviour confirmed]");

    /* s1 retries; only s3 and s1 answer */
    step_timer(&w, 0, CHOOSE_ADVANCE);
    PaxosInt b = w.node[0].attribute.proposer.n;
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, 3, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, 1, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 3, 1, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 1, 1, 0, CHOOSE_ADVANCE);
    EXPECT(vidx(w.node[0].attribute.proposer.value) == 2,
           "s1 (ballot %" PRId64 ") adopts v2, the chosen value, not its own v1", b);
    deliver_all(&w, CHOOSE_ADVANCE, 1000);
    print_world(&w);
    EXPECT(all_learned(&w, 2), "every node ends with v2");
    EXPECT(!w.violation[0], "no safety violation recorded (%s)", w.violation[0] ? w.violation : "none");
    world_free(&w);
    printf("RESULT: %s\n", failures ? "UNEXPECTED" : "v_a relabelled without n_a; no property violated");
    return failures != 0;
}
