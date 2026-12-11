/* H10 (Q7): once only s1 times out and it waits until its own messages have
   been delivered, all nodes learn, even if s2 and s3 have promised a much
   higher ballot that s1 never saw (s1 ignores the n_p in rejections and
   climbs by one per round). */
#include "world.h"
#define PREP PAXOS_PROPOSE_REQUEST
int main(int argc, char **argv)
{
    int gap = argc > 1 ? atoi(argv[1]) : 20;
    World *w = world_new(paxos_string(paxos_text("v1")), paxos_nil(), paxos_string(paxos_text("v2")), 0);
    /* s3 runs `gap` phase-1 attempts; messages to s1 dropped, s3 then stops */
    for (int k = 0; k < gap; k++) {
        timer(w, 2, 0);
        drop(w, PREP, 2, 0);
        while (w->np > 0) {
            int i = 0;
            if (node_of(w->pool[i].from) != node_of(w->pool[i].to) && node_of(w->pool[i].to) == 0) pool_remove(w, i);
            else deliver_idx(w, i, 0, 1); /* choose the non-advancing successor so s3 never reaches accept */
        }
    }
    printf("  before s1 starts: n_p s1=%lld s2=%lld s3=%lld, accepts=%d\n", (long long)w->node[0].attribute.n_p,
           (long long)w->node[1].attribute.n_p, (long long)w->node[2].attribute.n_p, w->nacc);
    int attempts = 0;
    while (attempts < 10 * gap + 10) {
        int all = 1;
        for (int i = 0; i < 3; i++) all &= w->node[i].attribute.agreed_value.kind != PAXOS_VALUE_NIL;
        if (all) break;
        timer(w, 0, 0);
        attempts++;
        while (w->np > 0) deliver_idx(w, 0, 0, 0); /* fair, in-order, reliable */
    }
    summary(w, "H10");
    printf("gap=%d s1 timeouts needed=%d\n", gap, attempts);
    int all = 1;
    for (int i = 0; i < 3; i++) all &= w->node[i].attribute.agreed_value.kind != PAXOS_VALUE_NIL;
    printf("RESULT: %s\n", all ? "refuted (all nodes learn; Q7 holds on this schedule)" : "confirmed (no progress)");
    world_free(w);
    return 0;
}
