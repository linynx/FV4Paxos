/*
 * t08_int_wrap.c - H8 (Q1, and Q7 as a side effect): next_int
 * (paxos.c:206-210) wraps INT64_MAX to INT64_MIN instead of overflowing.
 * Claim checked: no signed overflow (UBSan is fatal in this build) at the
 * boundary for n, session_id, success_count and response_count, and the
 * hash functions handle INT64_MIN. Side effect shown: after the wrap the node
 * proposes n = INT64_MIN, which its own acceptor (n_p = INT64_MAX) rejects, so
 * the node can never again get a promise. The state is built by writing the
 * public struct fields; from the initial state it would take 2^63 rounds.
 */
#include "harness.h"

int main(void)
{
    h_init();
    h_verbose = 1;
    World w;
    PaxosValue init[NN] = {V1, VNIL, VNIL};
    w_init(&w, init);
    w.node[0].attribute.n_p = INT64_MAX;
    w.node[0].attribute.proposer.session_id = INT64_MAX;

    w_timer(&w, 0, 0);
    const PaxosProposer *p = &w.node[0].attribute.proposer;
    CHECK(p->n == INT64_MIN && p->session_id == INT64_MIN, "n and session wrap to INT64_MIN without UB");
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    long r = w_find(&w, PAXOS_PROPOSE_RESPONSE, 0, 0);
    CHECK(r >= 0 && !w.pool.m[r].data.propose_response.ok,
          "own acceptor rejects n=INT64_MIN because INT64_MIN > INT64_MAX is false");
    uint64_t h1 = paxos_server_hash(&w.node[0]);
    uint64_t h2 = paxos_message_hash(&w.pool.m[r]);
    printf("  hashes with INT64_MIN fields: server=%016" PRIx64 " message=%016" PRIx64 "\n", h1, h2);

    /* Counters at INT64_MAX: handle_reply calls next_int on them (paxos.c:446, 449). */
    w.node[0].attribute.proposer.response_count = INT64_MAX;
    w.node[0].attribute.proposer.success_count = INT64_MAX;
    w.pool.m[r].data.propose_response.ok = true; /* hand-made: exercise the success path */
    int n = w_deliver(&w, (size_t)r, 0, false);
    CHECK(n >= 1, "handle_reply with counters at INT64_MAX returns without UB (successors=%d)", n);
    CHECK(w.node[0].attribute.proposer.success_count == INT64_MIN ||
              w.node[0].attribute.proposer.phase == PAXOS_PHASE_ACCEPT,
          "success_count wrapped (value %" PRId64 ", phase %s)", w.node[0].attribute.proposer.success_count,
          paxos_phase_name(w.node[0].attribute.proposer.phase));
    w_free(&w);

    /* Stall: from n_p = INT64_MAX the node can never be promised again. */
    w_init(&w, init);
    w.node[0].attribute.n_p = INT64_MAX;
    w.node[1].attribute.n_p = INT64_MAX;
    w.node[2].attribute.n_p = INT64_MAX;
    for (int round = 0; round < 5; round++) {
        w_timer(&w, 0, 0);
        drain_fifo(&w, 0, 100);
    }
    w_print(&w, "after 5 rounds from n_p=INT64_MAX everywhere");
    CHECK(any_agreed(&w) == 0, "no node can decide once n_p reached INT64_MAX (liveness, not Q1)");
    w_free(&w);
    return finish("t08_int_wrap");
}
