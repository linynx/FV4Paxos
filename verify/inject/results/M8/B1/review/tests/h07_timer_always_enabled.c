/* H7 (Q6): every state has an enabled event, because the timer is never
   disabled (paxos_new_server sets timeout, nothing clears it) and
   paxos_trigger_timer returns one successor even when the node has no value
   or has already decided. */
#include "world.h"
int main(void)
{
    World *w = world_new(paxos_nil(), paxos_nil(), paxos_nil(), 0);
    int fails = 0;
    for (int i = 0; i < 3; i++) {
        PaxosSuccessors s;
        PaxosStatus st = paxos_trigger_timer(&w->node[i], &s);
        printf("  nil-valued s%d: status=%d is_nil=%d count=%zu outbox=%zu\n", i + 1, st, s.is_nil, s.count,
               s.count ? s.nodes[0].response.count : 0);
        if (st != PAXOS_OK || s.is_nil || s.count != 1) fails++;
        paxos_successors_free(&s);
    }
    world_free(w);
    /* decided node: run a clean round and then fire the timer */
    w = world_new(paxos_string(paxos_text("v1")), paxos_nil(), paxos_nil(), 0);
    timer(w, 0, 0);
    while (w->np > 0) deliver_idx(w, 0, 0, 0);
    printf("  after a clean round: agreed s1=%s s2=%s s3=%s\n", vstr(w->node[0].attribute.agreed_value),
           vstr(w->node[1].attribute.agreed_value), vstr(w->node[2].attribute.agreed_value));
    PaxosSuccessors s;
    PaxosStatus st = paxos_trigger_timer(&w->node[0], &s);
    printf("  decided s1 timer: status=%d is_nil=%d count=%zu, new outbox=%zu messages (retry after decision)\n",
           st, s.is_nil, s.count, s.count ? s.nodes[0].response.count : 0);
    if (st != PAXOS_OK || s.is_nil || s.count != 1) fails++;
    paxos_successors_free(&s);
    world_free(w);
    printf("RESULT: %s\n", fails ? "confirmed (state without enabled event)" : "refuted (timer always enabled)");
    return 0;
}
