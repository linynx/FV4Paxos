/*
 * t13_catchup.c - H13 (Q7): a lone proposer with fair delivery does decide,
 * but it learns nothing from rejections. handle_reply ignores the n_p carried
 * by ProposeResponse/AcceptResponse (paxos.c:448-456) and paxos_start_propose
 * takes n = own n_p + 1 (paxos.c:243), and the own n_p rises by one per round
 * (through the self-delivered ProposeReq). A proposer that is G numbers behind
 * needs G + 1 rounds.
 *
 * Setup: s3 runs G rounds that reach only s2 and s3 (messages to s1 are
 * dropped) and always waits (picks the "wait" successor), so nothing is ever
 * accepted. Then only s1 times out and every message is delivered before the
 * next timeout.
 */
#include "harness.h"

#define GAP 25

int main(void)
{
    h_init();
    World w;
    PaxosValue init[NN] = {V1, VNIL, V2};
    w_init(&w, init);
    h_verbose = 0;
    for (int g = 0; g < GAP; g++) {
        w_timer(&w, 2, 0);
        must_drop(&w, PAXOS_PROPOSE_REQUEST, 2, 0);
        must_deliver(&w, PAXOS_PROPOSE_REQUEST, 2, 1, 0);
        must_deliver(&w, PAXOS_PROPOSE_REQUEST, 2, 2, 0);
        must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 1, 2, 0);
        must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 2, 2, 1); /* majority reached: pick "wait" */
    }
    w_print(&w, "after the gap is built");
    CHECK(w.node[1].attribute.n_p == GAP && w.node[2].attribute.n_p == GAP && w.node[0].attribute.n_p == 0,
          "s2, s3 at n_p=%d, s1 at n_p=0, nothing accepted (accept_events=%lu)", GAP, ST.accept_events);

    int rounds = 0;
    PaxosInt max_np_seen = 0;
    while (any_agreed(&w) < NN && rounds < 1000) {
        w_timer(&w, 0, 0);
        rounds++;
        /* Deliver FIFO; record the largest n_p that s1 is told in a rejection. */
        while (w.pool.n > 0) {
            const PaxosMessage *m = &w.pool.m[0];
            if (m->kind == PAXOS_PROPOSE_RESPONSE && !m->data.propose_response.ok &&
                m->data.propose_response.n_p > max_np_seen) {
                max_np_seen = m->data.propose_response.n_p;
            }
            w_deliver(&w, 0, 0, false);
        }
        if (rounds == 1) {
            printf("  after round 1: s1 proposer n=%" PRId64 ", rejections reported n_p=%" PRId64 "\n",
                   w.node[0].attribute.proposer.n, max_np_seen);
        }
    }
    w_print(&w, "end");
    CHECK(any_agreed(&w) == NN, "all three nodes learned %s", vname(w.node[0].attribute.agreed_value));
    CHECK(rounds == GAP + 1, "it took %d rounds although the first rejection already reported n_p=%" PRId64,
          rounds, max_np_seen);
    w_free(&w);
    return finish("t13_catchup");
}
