/*
 * H12 (Q2a, assertion): proposal numbers are not unique across nodes
 * (n = own n_p + 1, paxos.c:234, no node id in the number), so s1 and s3
 * can both run ballot n = 1. Assertion: they can never both collect a
 * majority of promises for the same n, because an acceptor promises only for
 * n strictly greater than its n_p (paxos.c:340) and n_p never decreases.
 *
 * Check: both s1 (v1) and s3 (v2) fire their timer (both use n = 1); all 720
 * orders of the six Prepare deliveries are tried; each is combined with two
 * orders of delivering all the replies (forward and reverse pool order,
 * always taking the advancing successor). Accept requests stay pending.
 * Count runs in which both proposers reach the accept phase with n = 1.
 */
#include "harness.h"

static int perm[720][6];
static int nperm;

static void gen(int *a, int k)
{
    if (k == 6) {
        memcpy(perm[nperm++], a, sizeof(int) * 6);
        return;
    }
    for (int i = k; i < 6; i++) {
        int t = a[k];
        a[k] = a[i];
        a[i] = t;
        gen(a, k + 1);
        t = a[k];
        a[k] = a[i];
        a[i] = t;
    }
}

int main(void)
{
    int a[6] = {0, 1, 2, 3, 4, 5};
    gen(a, 0);
    const char *init[3] = {"v1", NULL, "v2"};
    int both = 0, s1only = 0, s3only = 0, none = 0, runs = 0;
    for (int p = 0; p < nperm; p++) {
        for (int dir = 0; dir < 2; dir++) {
            World *w = calloc(1, sizeof *w);
            world_init(w, init);
            timer(w, 0);
            timer(w, 2);
            /* Prepare messages: proposer 0 or 2, destination 0..2 */
            for (int k = 0; k < 6; k++) {
                int prop = perm[p][k] < 3 ? 0 : 2;
                int dst = perm[p][k] % 3;
                deliver(w, MUST(find(w, PAXOS_PROPOSE_REQUEST, prop, dst)));
            }
            /* replies, forward or reverse pool order, always the advancing successor */
            for (;;) {
                int k = -1;
                for (int j = 0; j < w->npool; j++) {
                    int jj = dir == 0 ? j : w->npool - 1 - j;
                    if (w->pool[jj].kind == PAXOS_PROPOSE_RESPONSE) {
                        k = jj;
                        break;
                    }
                }
                if (k < 0) {
                    break; /* Accept requests stay pending: the run stops after phase 1 */
                }
                deliver_pick(w, k, false, 0);
            }
            bool A = w->node[0].attribute.proposer.phase == PAXOS_PHASE_ACCEPT && w->node[0].attribute.proposer.n == 1;
            bool B = w->node[2].attribute.proposer.phase == PAXOS_PHASE_ACCEPT && w->node[2].attribute.proposer.n == 1;
            both += A && B;
            s1only += A && !B;
            s3only += B && !A;
            none += !A && !B;
            runs++;
            free(w); /* node states are leaked on purpose (see harness.h) */
        }
    }
    printf("RESULT: %d runs; both proposers in accept phase with n=1: %d; only s1: %d; only s3: %d; neither: %d\n",
           runs, both, s1only, s3only, none);
    return both > 0 ? 1 : 0;
}
