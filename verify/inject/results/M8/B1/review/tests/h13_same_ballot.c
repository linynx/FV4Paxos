/* H13 (Q2a): ballots are n_p + 1 with no node id, so two proposers can use
   the same n. Check whether both can reach phase 2 with the same n and
   different values. Promise requires n > n_p (strict), so each acceptor
   promises a given n once and two majorities cannot both promise n. */
#include "world.h"
#define PREP PAXOS_PROPOSE_REQUEST
#define PREPR PAXOS_PROPOSE_RESPONSE
#define ACC PAXOS_ACCEPT_REQUEST
int main(void)
{
    World *w = world_new(paxos_string(paxos_text("v1")), paxos_nil(), paxos_string(paxos_text("v2")), 1);
    timer(w, 0, 0);
    timer(w, 2, 0);                       /* both use n = 1 */
    deliver(w, PREP, 0, 0, 0, 0);
    deliver(w, PREP, 2, 2, 0, 0);
    deliver(w, PREP, 0, 1, 0, 0);         /* s2 promises s1's 1 */
    deliver(w, PREP, 2, 1, 0, 0);         /* s2 rejects s3's 1 */
    deliver(w, PREP, 0, 2, 0, 0);
    deliver(w, PREP, 2, 0, 0, 0);
    while (find_msg(w, PREPR, 0, 0) >= 0 || find_msg(w, PREPR, 1, 0) >= 0 || find_msg(w, PREPR, 2, 0) >= 0 ||
           find_msg(w, PREPR, 0, 2) >= 0 || find_msg(w, PREPR, 1, 2) >= 0 || find_msg(w, PREPR, 2, 2) >= 0) {
        for (int i = 0; i < w->np; i++) if (w->pool[i].kind == PREPR) { deliver_idx(w, i, 0, 0); break; }
    }
    int a1 = 0, a3 = 0;
    for (int i = 0; i < w->np; i++) if (w->pool[i].kind == ACC) {
        if (node_of(w->pool[i].from) == 0) a1++; else a3++;
    }
    printf("  s1 phase=%s n=%lld; s3 phase=%s n=%lld; AcceptRequests from s1=%d s3=%d\n",
           paxos_phase_name(w->node[0].attribute.proposer.phase), (long long)w->node[0].attribute.proposer.n,
           paxos_phase_name(w->node[2].attribute.proposer.phase), (long long)w->node[2].attribute.proposer.n, a1, a3);
    printf("RESULT: %s\n", (a1 && a3) ? "confirmed (two values in phase 2 with the same ballot)" : "refuted (only one proposer reaches phase 2 for n=1)");
    world_free(w);
    return 0;
}
