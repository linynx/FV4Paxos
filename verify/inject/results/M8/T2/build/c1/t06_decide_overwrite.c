/*
 * H7 (Q2a, Q3): the DecideRequest handler (handle_request, lines 364-368)
 * overwrites v_a with the decided value but keeps n_a, so an acceptor can
 * report a pair (n_a, v_a) it never accepted.  Suspected consequence: a later
 * proposer adopts a value on a wrong basis and a second value gets chosen.
 *
 * Steps:
 *   1. s2 (v2) runs ballot 1; only s3 accepts (1, v2); s2's own
 *      AcceptRequest stays in flight; the copy to s1 is dropped.
 *   2. s1 (v1) runs ballot 2 with s1 and s2, v1 is chosen at (2, v1);
 *      s1's Decide(v1) reaches s3: s3 now holds n_a = 1, v_a = v1,
 *      a pair that no AcceptRequest ever carried.
 *   3. s3 is given a command(v2) and keeps timing out until it completes a
 *      round whose quorum contains itself; Q2a/Q2b/Q4/Q5b are checked after
 *      every step by the harness.
 */
#include "harness.h"

int main(void)
{
    int init[NN] = {1, 2, 0};
    Sys s;
    sys_init(&s, init);

    /* 1. s2 ballot 1 */
    ev_timer(&s, 1);
    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 1, 1, 0);
    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 1, 2, 0);
    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 1, 0, 0);
    must_deliver(&s, PAXOS_PROPOSE_RESPONSE, 1, 1, 0);
    must_deliver(&s, PAXOS_PROPOSE_RESPONSE, 2, 1, 0); /* majority -> Accept(1, v2) */
    must_deliver(&s, PAXOS_PROPOSE_RESPONSE, 0, 1, 0); /* ignored: already in accept */
    must_deliver(&s, PAXOS_ACCEPT_REQUEST, 1, 2, 0);   /* s3 accepts (1, v2) */
    must_drop(&s, PAXOS_ACCEPT_REQUEST, 1, 0);
    must_drop(&s, PAXOS_ACCEPT_RESPONSE, 2, 1);
    print_sys(&s, "after s2's partial ballot 1 (s2's own AcceptRequest still pending)");
    CHECK(s.node[2].attribute.n_a == 1 && vid_of(s.node[2].attribute.v_a) == 2, "s3 accepted (1,v2)");

    /* 2. s1 ballot 2 with s1 and s2 */
    ev_timer(&s, 0);
    CHECK(s.node[0].attribute.proposer.n == 2, "s1 ballot 2");
    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
    must_drop(&s, PAXOS_PROPOSE_REQUEST, 0, 2);
    must_deliver(&s, PAXOS_PROPOSE_RESPONSE, 0, 0, 0);
    must_deliver(&s, PAXOS_PROPOSE_RESPONSE, 1, 0, 0); /* majority, no prior accepts -> v1 */
    must_deliver(&s, PAXOS_ACCEPT_REQUEST, 0, 0, 0);
    must_deliver(&s, PAXOS_ACCEPT_REQUEST, 0, 1, 0);
    must_drop(&s, PAXOS_ACCEPT_REQUEST, 0, 2);
    must_deliver(&s, PAXOS_ACCEPT_REQUEST, 1, 1, 0); /* s2's stale self Accept(1,v2): rejected */
    must_deliver(&s, PAXOS_ACCEPT_RESPONSE, 0, 0, 0);
    must_deliver(&s, PAXOS_ACCEPT_RESPONSE, 1, 0, 0); /* majority -> Decide(v1) */
    CHECK(value_chosen(&s, 1) && !value_chosen(&s, 2), "v1 chosen only");
    must_deliver(&s, PAXOS_DECIDE_REQUEST, 0, 2, 0); /* s3 learns v1 */
    print_sys(&s, "after Decide(v1) reached s3");
    CHECK(s.node[2].attribute.n_a == 1 && vid_of(s.node[2].attribute.v_a) == 1,
          "expected s3 to hold the phantom pair (1, v1)");
    int phantom_accepted = 0;
    for (size_t i = 0; i < s.nacc; ++i) {
        if (s.acc[i].node == 2 && s.acc[i].n == 1 && s.acc[i].v == 1) phantom_accepted = 1;
    }
    printf("  s3 reports (n_a=1, v_a=v1); s3 actually accepted (1, %s) and never (1, v1): %s\n",
           phantom_accepted ? "v1" : "v2", phantom_accepted ? "no" : "yes");
    CHECK(!phantom_accepted, "ghost");

    /* 3. s3 runs its own rounds with value v2 until it decides; every quorum contains s3 */
    deliver_everything(&s, 0);
    ev_command(&s, 2, 2);
    int rounds = 0;
    while (s.node[2].attribute.proposer.phase != PAXOS_PHASE_DECIDE && rounds < 10) {
        if (rounds) ev_timer(&s, 2);
        rounds++;
        /* s3 + s2 form the quorum; s1 is cut off */
        while (s.pool.n) {
            const PaxosMessage *m = &s.pool.m[0];
            if ((node_of(m->to) == 0 || node_of(m->from) == 0) && node_of(m->to) != node_of(m->from)) {
                ev_drop(&s, 0);
            } else {
                if (m->kind == PAXOS_PROPOSE_RESPONSE && node_of(m->to) == 2 && m->data.propose_response.ok) {
                    printf("  round %d: promise to s3 from s%d carries (n_a=%" PRId64 ", v_a=%s)\n", rounds,
                           node_of(m->from) + 1, m->data.propose_response.n_a,
                           vname(vid_of(m->data.propose_response.v_a)));
                }
                ev_deliver(&s, 0, false, 0);
            }
        }
    }
    print_sys(&s, "after s3's rounds (quorum {s2, s3})");
    CHECK(!s.failed, "%s: %s", s.violated, s.err);
    CHECK(vid_of(s.node[2].attribute.agreed_value) == 1 && !value_chosen(&s, 2), "v2 must not be chosen");
    printf("  s3 needed %d round(s); its proposer value=%s (s2's pair from the chosen ballot outranks the phantom)\n",
           rounds, vname(vid_of(s.node[2].attribute.proposer.value)));
    printf("VERDICT H7: refuted as a safety defect - the inconsistent (n_a, v_a) pair is real (confirmed), but the "
           "overwrite only ever installs the chosen value, and any quorum also contains a node with n_a >= the "
           "chosen ballot, so no second value was chosen\n");
    sys_free(&s);
    return 0;
}
