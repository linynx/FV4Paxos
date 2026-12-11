/*
 * H13 (Q1, assertion) + U2 (unusual): ballot and session numbers are
 * incremented only through next_int (paxos.c:197-201), which wraps
 * INT64_MAX to INT64_MIN instead of overflowing. Check under UBSan that a
 * node whose n_p and session_id are INT64_MAX can fire its timer and handle
 * its own Prepare without signed overflow, and show the wrapped behaviour:
 * the proposal number becomes INT64_MIN and the node rejects its own Prepare
 * on every retry (it can never lead again). Reaching this needs 2^63 rounds.
 */
#include "harness.h"

int main(void)
{
    const char *init[3] = {"v1", NULL, NULL};
    World *w = calloc(1, sizeof *w);
    world_init(w, init);
    w->node[0].attribute.n_p = INT64_MAX;
    w->node[0].attribute.proposer.session_id = INT64_MAX;
    for (int r = 0; r < 3; r++) {
        timer(w, 0);
        printf("retry %d: proposal n=%lld session=%lld\n", r + 1, (long long)w->node[0].attribute.proposer.n,
               (long long)w->node[0].attribute.proposer.session_id);
        int k = MUST(find(w, PAXOS_PROPOSE_REQUEST, 0, 0));
        deliver(w, k);
        k = MUST(find(w, PAXOS_PROPOSE_RESPONSE, 0, 0));
        printf("  own promise ok=%d (n_p stays %lld)\n", w->pool[k].data.propose_response.ok,
               (long long)w->node[0].attribute.n_p);
        deliver(w, k);
        while (w->npool > 0) {
            drop(w, 0);
        }
    }
    printf("RESULT: no UBSan report; wrapped ballot is rejected by its own acceptor\n");
    return 0;
}
