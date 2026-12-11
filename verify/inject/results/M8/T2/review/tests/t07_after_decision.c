/*
 * H8 (Q4, Q2b): after a decision, the timer still restarts proposals
 * (paxos_trigger_timer line 319-320) and a command can install a new value
 * (paxos_send_command line 281), and handle_request overwrites agreed_value
 * on every DecideRequest without checking (line 365).  Suspected
 * consequence: a decided node's agreed_value changes.
 *
 * Steps: s1 decides v1 at every node.  Then (a) s2 gets command(v2) and runs
 * a full round, (b) s3 gets command(v2), (c) s1 keeps timing out for 20 more
 * full rounds.  All with every message delivered.  Q4/Q2b are checked after
 * every step by the harness, and the test counts the traffic generated after
 * the decision (the system never becomes quiescent).
 */
#include "harness.h"

int main(void)
{
    int init[NN] = {1, 0, 0};
    Sys s;
    sys_init(&s, init);
    ev_timer(&s, 0);
    deliver_everything(&s, 0);
    CHECK(all_learned(&s), "first round should decide");
    print_sys(&s, "after the first round");

    ev_command(&s, 1, 2);
    printf("  command(v2) at decided s2: ballot %" PRId64 ", value %s\n", s.node[1].attribute.proposer.n,
           vname(vid_of(s.node[1].attribute.proposer.value)));
    deliver_everything(&s, 0);
    print_sys(&s, "after s2's round with command(v2)");
    CHECK(vid_of(s.node[1].attribute.proposer.value) == 1, "s2 should adopt v1");

    ev_command(&s, 2, 2);
    deliver_everything(&s, 0);
    print_sys(&s, "after s3's round with command(v2)");

    long msgs = 0;
    for (int r = 0; r < 20; ++r) {
        ev_timer(&s, 0);
        msgs += deliver_everything(&s, 0);
        CHECK(!s.failed, "%s: %s", s.violated, s.err);
    }
    print_sys(&s, "after 20 more timeouts of s1");
    CHECK(!s.failed, "%s: %s", s.violated, s.err);
    for (int i = 0; i < NN; ++i) CHECK(vid_of(s.node[i].attribute.agreed_value) == 1, "agreed changed");
    printf("  DecideRequests delivered to already-decided nodes: %ld; messages delivered during the 20 "
           "post-decision timeouts: %ld (%ld per timeout)\n", s.n_agreed_overwrite_same, msgs, msgs / 20);
    printf("VERDICT H8: refuted - agreed_value never changed (Q4, Q2b held); confirmed side observation: the "
           "decided system is never quiescent, each timeout replays a full 15-message round\n");
    sys_free(&s);
    return 0;
}
