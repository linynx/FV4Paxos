/*
 * t11_self_preemption.c - H11 (Q7, Q8): a single proposer pre-empts itself.
 * paxos_trigger_timer can fire at any time (paxos_timer_remaining_time,
 * paxos.c:296-300, is always 0) and paxos_start_propose (paxos.c:237-271)
 * abandons the current round and picks n = own n_p + 1.
 *
 * Only s1 has a value and only s1 ever times out. No message is dropped or
 * duplicated. Loop invariant: the pool holds exactly the three
 * ProposeResponses of s1's current round R.
 *   a. deliver R's ProposeResps (advance at the second): AcceptReq(n_R) x3
 *   b. s1 times out: round R' with n_R + 1, ProposeReq x3
 *   c. deliver the ProposeReqs of R': everybody promises n_R + 1
 *   d. deliver AcceptReq(n_R) x3: all rejected (n_R < n_p)
 *   e. deliver the three AcceptResps: ignored (old session)
 * After e the pool holds R''s three ProposeResps: same shape, n one higher.
 */
#include "harness.h"

#define CYCLES 200

int main(void)
{
    h_init();
    World w;
    PaxosValue init[NN] = {V1, VNIL, VNIL};
    w_init(&w, init);
    h_verbose = 1;
    w_timer(&w, 0, 0);
    for (int to = 0; to < NN; to++) must_deliver(&w, PAXOS_PROPOSE_REQUEST, 0, to, 0);
    unsigned long delivered = 3;
    bool shape_ok = true;
    PaxosInt first_n = w.node[0].attribute.proposer.n;
    for (int c = 0; c < CYCLES; c++) {
        h_verbose = c < 2;
        if (h_verbose) printf("-- cycle %d\n", c);
        PaxosInt n_r = w.node[0].attribute.proposer.n;
        shape_ok &= w.pool.n == 3;
        for (int from = 0; from < NN; from++) must_deliver(&w, PAXOS_PROPOSE_RESPONSE, from, 0, 0);
        shape_ok &= w.node[0].attribute.proposer.phase == PAXOS_PHASE_ACCEPT;
        w_timer(&w, 0, 0);
        shape_ok &= w.node[0].attribute.proposer.n == n_r + 1;
        for (int to = 0; to < NN; to++) must_deliver(&w, PAXOS_PROPOSE_REQUEST, 0, to, 0);
        for (int to = 0; to < NN; to++) must_deliver(&w, PAXOS_ACCEPT_REQUEST, 0, to, 0);
        for (int from = 0; from < NN; from++) must_deliver(&w, PAXOS_ACCEPT_RESPONSE, from, 0, 0);
        delivered += 12;
    }
    h_verbose = 0;
    w_print(&w, "after the last cycle");
    printf("  s1 timeouts=%d, messages delivered=%lu, dropped=0, duplicated=0, n went %" PRId64 " -> %" PRId64 "\n",
           CYCLES + 1, delivered, first_n, w.node[0].attribute.proposer.n);
    CHECK(shape_ok, "all %d cycles had the same shape (pool of 3, accept phase reached, n grows by 1)", CYCLES);
    CHECK(any_agreed(&w) == 0, "after %d cycles no node has learned", CYCLES);
    CHECK(ST.accept_events == 0 && ST.decides_sent == 0, "no AcceptReq was ever accepted (accept_events=%lu)",
          ST.accept_events);
    w_free(&w);
    return finish("t11_self_preemption");
}
