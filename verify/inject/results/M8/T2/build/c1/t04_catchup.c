/*
 * H5 (Q7): suspected defect -- a proposer that is behind can never catch up,
 * because handle_reply ignores the n_p carried by rejections
 * (propose_response.n_p, accept_response.n_p; lines 449-457) and
 * paxos_start_propose derives the ballot only from the node's own n_p
 * (line 243).
 *
 * Phase 1: s2 runs GAP rounds that reach s3 but not s1, so s2.n_p = s3.n_p =
 * GAP while s1.n_p = 0; s2 never gets a majority (s3's answers are dropped).
 * Phase 2: only s1 times out; every message is delivered; the timer fires
 * only when the pool is empty; the scheduler always takes the advancing
 * successor.  Count the rounds s1 needs until every node learned.
 */
#include "harness.h"

static int run(int gap, int verbose)
{
    int init[NN] = {1, 2, 0};
    Sys s;
    sys_init(&s, init);
    for (int r = 0; r < gap; ++r) {
        ev_timer(&s, 1);
        must_deliver(&s, PAXOS_PROPOSE_REQUEST, 1, 1, 0);
        must_deliver(&s, PAXOS_PROPOSE_REQUEST, 1, 2, 0);
        must_drop(&s, PAXOS_PROPOSE_REQUEST, 1, 0);
        must_deliver(&s, PAXOS_PROPOSE_RESPONSE, 1, 1, 0);
        must_drop(&s, PAXOS_PROPOSE_RESPONSE, 2, 1);
        CHECK(s.pool.n == 0, "pool");
    }
    if (verbose) print_sys(&s, "after phase 1");
    CHECK(s.node[2].attribute.n_p == gap && s.node[0].attribute.n_p == 0, "phase 1 setup");

    int rounds = 0;
    PaxosInt max_hint = 0;
    while (!all_learned(&s) && rounds < 10 * gap + 10) {
        CHECK(s.pool.n == 0, "pool not empty before timer");
        ev_timer(&s, 0);
        rounds++;
        /* look at rejections: they carry the acceptors' n_p, which s1 ignores */
        while (s.pool.n > 0) {
            const PaxosMessage *m = &s.pool.m[0];
            if (m->kind == PAXOS_PROPOSE_RESPONSE && !m->data.propose_response.ok &&
                m->data.propose_response.n_p > max_hint) {
                max_hint = m->data.propose_response.n_p;
            }
            ev_deliver(&s, 0, false, 0);
        }
        CHECK(!s.failed, "%s: %s", s.violated, s.err);
    }
    if (verbose) {
        print_sys(&s, "after phase 2");
        printf("gap=%d: s1 needed %d timeouts (ballots 1..%" PRId64 "); largest n_p hint in a rejection was %" PRId64
               " and was ignored\n", gap, rounds, s.node[0].attribute.proposer.n, max_hint);
    }
    int ok = all_learned(&s);
    sys_free(&s);
    return ok ? rounds : -1;
}

int main(void)
{
    int r10 = run(10, 1);
    CHECK(r10 > 0, "s1 never caught up with gap 10");
    int gaps[] = {1, 10, 100, 1000};
    for (size_t i = 0; i < sizeof(gaps) / sizeof(gaps[0]); ++i) {
        int r = run(gaps[i], 0);
        printf("gap=%4d -> timeouts until all nodes learned: %d\n", gaps[i], r);
        CHECK(r == gaps[i] + 1, "unexpected round count");
    }
    printf("VERDICT H5: refuted - the lagging proposer always catches up (its own promise raises n_p by one per "
           "round), but it needs gap+1 timeouts because rejection hints are ignored\n");
    return 0;
}
