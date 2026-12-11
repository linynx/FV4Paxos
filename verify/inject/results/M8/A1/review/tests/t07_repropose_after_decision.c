/*
 * t07_repropose_after_decision.c - H7 (Q4, Q2b): paxos_trigger_timer
 * (paxos.c:319-320) restarts a round even when agreed_value is set, and
 * paxos_send_command (paxos.c:280-282) can give a decided node a new initial
 * value. Claim checked: such rounds can only re-decide the chosen value, even
 * when the promise quorum contains exactly one acceptor that accepted it.
 *
 * v1 is chosen by s1+s2 at n=1 and learned by s1 and s2; s1's AcceptReq and
 * DecideReq to s3 are dropped. s3 (initial v2) times out and advances on the
 * promises of s3 (n_a=0) and s2 (n_a=1, v1). Then s1 gets command(v2) and
 * runs another round.
 */
#include "harness.h"

int main(void)
{
    h_init();
    h_verbose = 1;
    World w;
    PaxosValue init[NN] = {V1, VNIL, V2};
    w_init(&w, init);

    w_timer(&w, 0, 0);
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
    must_drop(&w, PAXOS_PROPOSE_REQUEST, 0, 2);
    must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 0, 0, 0);
    must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 1, 0, 0);
    must_deliver(&w, PAXOS_ACCEPT_REQUEST, 0, 0, 0);
    must_deliver(&w, PAXOS_ACCEPT_REQUEST, 0, 1, 0);
    must_drop(&w, PAXOS_ACCEPT_REQUEST, 0, 2);
    must_deliver(&w, PAXOS_ACCEPT_RESPONSE, 0, 0, 0);
    must_deliver(&w, PAXOS_ACCEPT_RESPONSE, 1, 0, 0);
    must_deliver(&w, PAXOS_DECIDE_REQUEST, 0, 0, 0);
    must_deliver(&w, PAXOS_DECIDE_REQUEST, 0, 1, 0);
    must_drop(&w, PAXOS_DECIDE_REQUEST, 0, 2);
    w_print(&w, "v1 chosen and learned by s1, s2; s3 knows nothing");

    w_timer(&w, 2, 0);                                 /* s3: n = 0 + 1 = 1 */
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 2, 2, 0);
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 2, 1, 0);  /* s2 n_p=1: rejects n=1 */
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 2, 0, 0);
    deliver_all_kind_to(&w, PAXOS_PROPOSE_RESPONSE, 2, 0);
    CHECK(w.node[2].attribute.proposer.phase == PAXOS_PHASE_PROPOSE, "s3's first retry (n=1) is rejected");
    w_timer(&w, 2, 0);                                 /* s3: n = 1 + 1 = 2 */
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 2, 2, 0);
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 2, 1, 0);
    must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 2, 2, 0);
    must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 1, 2, 0); /* quorum {s3: n_a=0, s2: n_a=1 v1}, advance */
    CHECK(paxos_value_equals(w.node[2].attribute.proposer.value, V1),
          "s3 proposes v1 (adopted from s2), not its own v2");
    drain_fifo(&w, 0, 100);
    w_print(&w, "after s3's round");
    CHECK(paxos_value_equals(w.node[2].attribute.agreed_value, V1), "s3 learns v1");

    w_command(&w, 0, V2);                               /* decided s1 is told to propose v2 */
    drain_fifo(&w, 0, 100);
    w_print(&w, "after s1's command(v2) round");
    for (int i = 0; i < NN; i++) {
        CHECK(paxos_value_equals(w.node[i].attribute.agreed_value, V1), "s%d still agreed on v1", i + 1);
    }
    CHECK(ST.q4 == 0 && ST.q2b == 0 && ST.q2a == 0, "no Q2a/Q2b/Q4 violation");
    w_free(&w);
    return finish("t07_repropose_after_decision");
}
