/*
 * t02_ballot_collision.c - H2 (Q2a): proposal numbers are not unique.
 * paxos_start_propose (paxos.c:243) uses n = local n_p + 1, with no node id
 * component, and the accept test (paxos.c:357) is n >= n_p.
 *
 * Part A: s1 (v1) and s3 (v2) both start round n=1. s3 promises n=1 to its
 * own round, then accepts s1's AcceptRequest(1, v1) because 1 >= 1.
 * Part B: s1 starts round n=1 with v1, then a command makes s1 start a
 * second round, again with n=1, now with v2.
 * Expected if the code is safe: each n is promised (strict >) by at most one
 * round per acceptor, so at most one round per n reaches a majority and only
 * one value is chosen.
 */
#include "harness.h"

int main(void)
{
    h_init();
    h_verbose = 1;

    printf("== Part A: two proposers, same n\n");
    World w;
    PaxosValue init[NN] = {V1, VNIL, V2};
    w_init(&w, init);
    w_timer(&w, 0, 0); /* s1: ProposeReq n=1 */
    w_timer(&w, 2, 0); /* s3: ProposeReq n=1 */
    CHECK(w.node[0].attribute.proposer.n == 1 && w.node[2].attribute.proposer.n == 1,
          "s1 and s3 both use proposal number n=1 (values v1 and v2)");
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 0, 0, 0); /* s1 promises 1 to s1 */
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 2, 2, 0); /* s3 promises 1 to s3 */
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 0, 1, 0); /* s2 promises 1 to s1 */
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 2, 1, 0); /* s2 rejects s3: 1 > 1 false */
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 2, 0, 0); /* s1 rejects s3 */
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 0, 2, 0); /* s3 rejects s1 */
    must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 0, 0, 0);
    must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 1, 0, 0); /* majority: advance (choice 0) */
    must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 2, 0, 0);
    deliver_all_kind_to(&w, PAXOS_PROPOSE_RESPONSE, 2, 0); /* s3 gets 1 ok of 3 */
    CHECK(w.node[2].attribute.proposer.phase == PAXOS_PHASE_PROPOSE &&
              w.node[2].attribute.proposer.success_count == 1,
          "s3's round n=1 is stuck with 1 promise out of 3");
    must_deliver(&w, PAXOS_ACCEPT_REQUEST, 0, 2, 0); /* s3 accepts (1, v1): 1 >= n_p=1 */
    CHECK(w.node[2].attribute.n_a == 1 && paxos_value_equals(w.node[2].attribute.v_a, V1),
          "s3 accepted s1's (1, v1) although it had promised n=1 to its own round (cross accept)");
    drain_fifo(&w, 0, 100);
    w_print(&w, "end of part A");
    CHECK(ST.cross_accepts >= 1, "cross_accepts=%lu", ST.cross_accepts);
    CHECK(paxos_value_equals(w.node[1].attribute.agreed_value, V1) &&
              paxos_value_equals(w.node[2].attribute.agreed_value, V1),
          "everyone learns v1");
    w_timer(&w, 2, 0); /* s3 retries with n=2 after the decision */
    drain_fifo(&w, 0, 100);
    CHECK(paxos_value_equals(w.node[2].attribute.proposer.value, V1), "s3's retry adopts v1, not v2");
    w_free(&w);

    printf("== Part B: one proposer, two rounds with the same n and different values\n");
    PaxosValue init2[NN] = {V1, VNIL, VNIL};
    unsigned long acc_before = ST.accept_events, samev_before = ST.same_n_distinct_value;
    w_init(&w, init2);
    w_timer(&w, 0, 0);       /* session 1, n=1, v1 */
    w_command(&w, 0, V2);    /* session 2, n=1 again (s1's n_p still 0), v2 */
    CHECK(w.node[0].attribute.proposer.n == 1 && w.node[0].attribute.proposer.session_id == 2,
          "session 2 reuses n=1 with value v2");
    CHECK(ST.same_n_distinct_value > samev_before, "two rounds of the same node used n=1 with different values");
    /* Give session 1 the promises of s2 and s3, session 2 the promise of s1. */
    for (size_t k = 0; k < w.pool.n;) {
        PaxosMessage *m = &w.pool.m[k];
        if (m->kind == PAXOS_PROPOSE_REQUEST && m->session_id == 1 && addr_index(m->to) != 0) {
            w_deliver(&w, k, 0, false);
            continue;
        }
        if (m->kind == PAXOS_PROPOSE_REQUEST && m->session_id == 2 && addr_index(m->to) == 0) {
            w_deliver(&w, k, 0, false);
            continue;
        }
        k++;
    }
    drain_fifo(&w, 0, 100);
    w_print(&w, "end of part B");
    CHECK(w.node[0].attribute.proposer.phase == PAXOS_PHASE_PROPOSE,
          "session 2 never reaches the accept phase (its n=1 was already promised to session 1 by s2,s3)");
    CHECK(ST.accept_events == acc_before, "nothing was accepted, so no second value at n=1");
    w_free(&w);
    return finish("t02_ballot_collision");
}
