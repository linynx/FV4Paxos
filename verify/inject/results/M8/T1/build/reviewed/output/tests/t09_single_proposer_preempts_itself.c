/*
 * H9 (Q8, and Q7 when timeouts may come at any time): a single proposer can
 * retry forever without anyone learning, with every message delivered.
 *
 * paxos_trigger_timer (paxos.c:299-318) always restarts the round with a new
 * session (paxos.c:235, 258); replies of the previous session are then
 * ignored (paxos.c:423). The timer has no notion of elapsed time
 * (paxos_timer_remaining_time returns 0, paxos_timer_wait ignores its
 * argument, paxos.c:287-297), so nothing prevents it from firing before the
 * replies of the current round are processed.
 *
 * Scenario (s1 = v1, s2 = s3 = nil), repeated 50 times:
 *   timer s1; deliver every message that is currently pending.
 * Each message is delivered exactly one iteration after it was sent, only s1
 * ever times out, all channels are reliable. No node ever learns.
 */
#include "harness.h"

int main(void)
{
    const char *init[3] = {"v1", NULL, NULL};
    World *w = calloc(1, sizeof *w);
    world_init(w, init);
    long delivered = 0;
    for (int r = 0; r < 50; r++) {
        timer(w, 0);
        int batch = w->npool;
        /* deliver exactly the messages pending now; replies they create wait */
        PaxosMessage now[MAXPOOL];
        memcpy(now, w->pool, sizeof(PaxosMessage) * (size_t)batch);
        w->npool = 0;
        for (int k = 0; k < batch; k++) {
            w->pool[w->npool++] = now[k];
            deliver(w, w->npool - 1);
            delivered++;
        }
        if (r < 3 || r == 49) {
            printf("after round %d:\n", r + 1);
            world_print(w);
        }
    }
    int learned = 0, acc = 0;
    for (int i = 0; i < 3; i++) {
        learned += w->node[i].attribute.agreed_value.kind != PAXOS_VALUE_NIL;
        acc += w->nacc[i];
    }
    printf("RESULT: 50 timeouts of s1, %ld deliveries, pending now=%d, acceptances=%d, nodes that learned=%d\n",
           delivered, w->npool, acc, learned);
    return learned == 0 ? 1 : 0;
}
