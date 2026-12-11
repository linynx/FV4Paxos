/*
 * H11 (Q7, assertion): once only one proposer keeps timing out and each of
 * its rounds is delivered to completion before the next timeout, every node
 * learns, and it learns the value that was already chosen.
 *
 * Setup: s3 (v2) runs 5 rounds that reach only s2 and s3 (n_p of s2, s3 = 5),
 * and in round 5 gets (5, v2) accepted by s2 and s3 (v2 chosen) but loses
 * the AcceptResp from s2, so it never decides; s3 then stops timing out and
 * all its other pending messages are lost. Only s1 (v1, n_p = 0) times out
 * from now on, with fair delivery (each round run to quiescence).
 *
 * Observation of interest: s1 only advances its ballot by one per round
 * (n = own n_p + 1, paxos.c:234) because the n_p carried by rejections is
 * never used (paxos.c:440-448), so it needs about (max n_p + 1) rounds.
 */
#include "harness.h"

static void run_to_quiescence(World *w)
{
    for (int guard = 0; guard < 100000 && w->npool > 0; guard++) {
        deliver_pick(w, 0, false, 0); /* always take the advancing successor */
    }
}

int main(void)
{
    const char *init[3] = {"v1", NULL, "v2"};
    World *w = calloc(1, sizeof *w);
    world_init(w, init);
    for (int r = 1; r <= 5; r++) {
        timer(w, 2);
        drop(w, MUST(find(w, PAXOS_PROPOSE_REQUEST, 2, 0)));
        deliver(w, MUST(find(w, PAXOS_PROPOSE_REQUEST, 2, 2)));
        deliver(w, MUST(find(w, PAXOS_PROPOSE_REQUEST, 2, 1)));
        if (r < 5) {
            int k;
            while ((k = find(w, PAXOS_PROPOSE_RESPONSE, -1, 2)) >= 0) {
                if (addr_idx(w->pool[k].from) == 2) {
                    deliver(w, k); /* self message: delivered exactly once */
                } else {
                    drop(w, k);
                }
            }
        }
    }
    deliver(w, MUST(find(w, PAXOS_PROPOSE_RESPONSE, 2, 2)));
    deliver_pick(w, MUST(find(w, PAXOS_PROPOSE_RESPONSE, 1, 2)), false, 0);
    drop(w, MUST(find(w, PAXOS_ACCEPT_REQUEST, 2, 0)));
    deliver(w, MUST(find(w, PAXOS_ACCEPT_REQUEST, 2, 2)));
    deliver(w, MUST(find(w, PAXOS_ACCEPT_REQUEST, 2, 1)));
    drop(w, MUST(find(w, PAXOS_ACCEPT_RESPONSE, 1, 2)));
    deliver(w, MUST(find(w, PAXOS_ACCEPT_RESPONSE, 2, 2)));
    printf("v2 chosen: %d; s3 phase=%s (no Decide sent)\n", is_chosen(w, V("v2")),
           paxos_phase_name(w->node[2].attribute.proposer.phase));
    while (w->npool > 0) {
        drop(w, 0); /* everything else from the past is lost */
    }
    world_print(w);

    int rounds = 0;
    bool all = false;
    for (rounds = 1; rounds <= 50 && !all; rounds++) {
        timer(w, 0);
        PaxosInt n = w->node[0].attribute.proposer.n;
        run_to_quiescence(w);
        all = true;
        for (int i = 0; i < 3; i++) {
            all = all && w->node[i].attribute.agreed_value.kind != PAXOS_VALUE_NIL;
        }
        printf("s1 round %d: ballot n=%lld, phase after quiescence=%s, all learned=%d\n", rounds, (long long)n,
               paxos_phase_name(w->node[0].attribute.proposer.phase), all);
    }
    world_print(w);
    const char *vals[2] = {"v1", "v2"};
    printf("RESULT: all nodes learned=%d after %d rounds of s1; values: s1=%s s2=%s s3=%s; chosen values=%d; "
           "violations=%d\n",
           all, rounds - 1, vstr(w->node[0].attribute.agreed_value), vstr(w->node[1].attribute.agreed_value),
           vstr(w->node[2].attribute.agreed_value), count_chosen(w, vals, 2), w->violations);
    return all && w->violations == 0 ? 0 : 1;
}
