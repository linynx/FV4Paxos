/* H14 (Q8): two proposers that keep timing out pre-empt each other forever.
 * Half-round k (k = 1, 2, ...), leader L = s1 for odd k and s2 for even k:
 *   timer(L) -> PREPARE(k) (L's own n_p is k-1); deliver all PREPAREs (n_p = k
 *   everywhere); deliver the other proposer's ACCEPT(k-1) (all rejected, since
 *   k-1 < k) and the rejections; deliver L's PROMISEs (L advances, ACCEPT(k)
 *   is now pending).
 * After every half-round the global state has the same shape (n_p = k at all
 * nodes, n_a = 0, nothing learned, exactly L's three ACCEPT(k) pending), so the
 * schedule can be repeated forever. No message is dropped or duplicated. */
#include "harness.h"

enum { S1 = 0, S2 = 1, S3 = 2 };

int main(int argc, char **argv)
{
    h_init_globals();
    int halfrounds = argc > 1 ? atoi(argv[1]) : 1000;
    World *w = world_new(V1, V2, VNIL, 0);
    printf("H14: dueling proposers, %d half-rounds\n", halfrounds);
    int shape_ok = 1;
    for (int k = 1; k <= halfrounds; k++) {
        int L = (k % 2) ? S1 : S2, O = (k % 2) ? S2 : S1;
        fire_timer(w, L);
        if (w->node[L].attribute.proposer.n != k) { shape_ok = 0; printf("  k=%d: leader n=%" PRId64 "\n", k, w->node[L].attribute.proposer.n); }
        for (int t = 0; t < NN; t++) deliver(w, PAXOS_PROPOSE_REQUEST, L, t, 0);
        if (k > 1) {
            for (int t = 0; t < NN; t++) deliver(w, PAXOS_ACCEPT_REQUEST, O, t, 0);
            for (int t = 0; t < NN; t++) deliver(w, PAXOS_ACCEPT_RESPONSE, t, O, 0);
        }
        for (int t = 0; t < NN; t++) deliver(w, PAXOS_PROPOSE_RESPONSE, t, L, 0);
        /* shape check */
        int ok = w->pool_count == 3;
        for (size_t m = 0; m < w->pool_count; m++)
            ok &= w->pool[m].kind == PAXOS_ACCEPT_REQUEST && w->pool[m].data.accept_request.n == k &&
                  addr_idx(w->pool[m].from) == L;
        for (int i = 0; i < NN; i++)
            ok &= w->node[i].attribute.n_p == k && w->node[i].attribute.n_a == 0 &&
                  w->node[i].attribute.agreed_value.kind == PAXOS_VALUE_NIL;
        if (!ok) { shape_ok = 0; printf("  shape differs at half-round %d\n", k); print_state(w, "unexpected"); break; }
    }
    print_state(w, "after the last half-round");
    printf("  accepted values ever: %zu, learned: %d, repeating shape held for all half-rounds: %s\n",
           w->hist_count, learned_count(w), shape_ok ? "yes" : "no");
    int rc = (shape_ok && learned_count(w) == 0 && w->hist_count == 0) ? 1 : 0;
    print_violations(w);
    printf("RESULT H14: Q8 livelock %s\n", rc ? "DEMONSTRATED (competing proposers can retry forever, nobody learns)" : "not demonstrated");
    world_free(w);
    return rc;
}
