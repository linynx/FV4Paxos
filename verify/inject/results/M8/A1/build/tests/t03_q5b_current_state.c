/*
 * t03_q5b_current_state.c - H5 (Q5b): handle_reply/advance_proposer,
 * paxos.c:454-459 and 409-413. The proposer sends DecideRequest(v) for round
 * b once a majority of AcceptResponses with ok=true for b arrived. The check
 * distinguishes two readings of "a majority has accepted (b, v)":
 *   history: a majority of acceptors accepted (b, v) at some point;
 *   current: at the moment of sending, a majority still holds n_a=b, v_a=v.
 * Scenario: s1 gets (1, v1) accepted by s1 and s2, but s1's AcceptResponses
 * are delivered only after s3 ran round 2, adopted v1, and moved s2 and s3
 * to (2, v1).
 */
#include "harness.h"

int main(void)
{
    h_init();
    h_verbose = 1;
    World w;
    PaxosValue init[NN] = {V1, VNIL, V2};
    w_init(&w, init);

    w_timer(&w, 0, 0);                                  /* s1 round n=1, v1 */
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
    must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 0, 0, 0);
    must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 1, 0, 0);  /* advance: AcceptReq(1, v1) */
    must_deliver(&w, PAXOS_ACCEPT_REQUEST, 0, 0, 0);    /* s1 accepts (1, v1) */
    must_deliver(&w, PAXOS_ACCEPT_REQUEST, 0, 1, 0);    /* s2 accepts (1, v1): v1 is chosen */
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 0, 2, 0);   /* s3 promises 1 */

    w_timer(&w, 2, 0);                                  /* s3 round n=2, initial v2 */
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 2, 2, 0);
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 2, 1, 0);
    must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 2, 2, 0);
    must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 1, 2, 0);  /* adopts v1 from s2, advance */
    must_deliver(&w, PAXOS_ACCEPT_REQUEST, 2, 1, 0);    /* s2 now (2, v1) */
    must_deliver(&w, PAXOS_ACCEPT_REQUEST, 2, 2, 0);    /* s3 now (2, v1) */

    unsigned long before = ST.q5b_current_short;
    must_deliver(&w, PAXOS_ACCEPT_RESPONSE, 0, 0, 0);
    must_deliver(&w, PAXOS_ACCEPT_RESPONSE, 1, 0, 0);   /* s1 decides v1 for round 1 */
    w_print(&w, "when s1 sends DecideReq(v1) for round 1");
    int holding = 0;
    for (int i = 0; i < NN; i++) {
        holding += w.node[i].attribute.n_a == 1 && paxos_value_equals(w.node[i].attribute.v_a, V1);
    }
    CHECK(w.node[0].attribute.proposer.phase == PAXOS_PHASE_DECIDE && w_find(&w, PAXOS_DECIDE_REQUEST, 0, 1) >= 0,
          "s1 broadcast DecideReq(v1) for round b=1");
    CHECK(holding == 1, "only %d node currently holds (n_a, v_a) = (1, v1): the current-state reading fails",
          holding);
    CHECK(ST.q5b_current_short == before + 1, "harness recorded one current-state shortfall");
    CHECK(ST.q5b_hist == 0, "history reading holds: s1 and s2 did accept (1, v1) (mask=%u)", acc_mask(&w, 1, V1));
    drain_fifo(&w, 0, 100);
    CHECK(ST.q2a == 0 && ST.q2b == 0 && ST.q4 == 0, "no agreement violation; all learn v1");
    w_free(&w);
    return finish("t03_q5b_current_state");
}
