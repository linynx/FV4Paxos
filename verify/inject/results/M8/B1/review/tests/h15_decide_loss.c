/* H15 (Q7): Decide is sent once and never acknowledged (no DecideResponse
   is ever produced). A node whose Decide was dropped learns only if the
   proposer times out again and runs a full new round that reaches it.
   Part A: s3 cut off (all traffic to/from s3 dropped) while s1,s2 run
   repeated rounds: s3 never learns. Part B: reconnect s3, one more s1 timeout:
   s3 learns the same value. */
#include "world.h"
static void run_round(World *w, int isolate_s3)
{
    timer(w, 0, 0);
    while (w->np > 0) {
        int f = node_of(w->pool[0].from), t = node_of(w->pool[0].to);
        if (isolate_s3 && f != t && (f == 2 || t == 2)) pool_remove(w, 0);
        else deliver_idx(w, 0, 0, 0);
    }
}
int main(void)
{
    World *w = world_new(paxos_string(paxos_text("v1")), paxos_nil(), paxos_string(paxos_text("v2")), 0);
    for (int r = 0; r < 20; r++) run_round(w, 1);
    printf("  A: after 20 s1 rounds with s3 isolated: agreed s1=%s s2=%s s3=%s, DecideResp ever handled: no\n",
           vstr(w->node[0].attribute.agreed_value), vstr(w->node[1].attribute.agreed_value),
           vstr(w->node[2].attribute.agreed_value));
    int a = w->node[2].attribute.agreed_value.kind == PAXOS_VALUE_NIL;
    run_round(w, 0);
    printf("  B: after one more s1 round with s3 reconnected: s3=%s\n", vstr(w->node[2].attribute.agreed_value));
    int b = paxos_value_equals(w->node[2].attribute.agreed_value, w->node[0].attribute.agreed_value);
    summary(w, "H15");
    printf("RESULT: %s\n", (a && b) ? "confirmed (minority node does not learn until it is reachable again; recovers by retry)" : "refuted");
    world_free(w);
    return 0;
}
