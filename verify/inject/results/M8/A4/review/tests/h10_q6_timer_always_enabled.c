/* H10 (Q6): deadlock freedom. paxos_new_server always installs a timer and no
 * code path clears attribute.timeout, so paxos_trigger_timer always returns one
 * successor. Checked here for the configuration with the least activity (all
 * nodes start with nil) and after a decision; `explore` checks it in every
 * reached state. */
#include "harness.h"

static int timer_enabled_everywhere(World *w)
{
    for (int i = 0; i < NN; i++) {
        PaxosSuccessors s;
        PaxosStatus st = paxos_trigger_timer(&w->node[i], &s);
        int ok = st == PAXOS_OK && s.count == 1 && !s.is_nil;
        paxos_successors_free(&s);
        if (!ok) return 0;
    }
    return 1;
}

int main(void)
{
    h_init_globals();
    int rc = 0;
    World *w = world_new(VNIL, VNIL, VNIL, 0);
    printf("H10: all-nil start: timers enabled=%d, pool=%zu\n", timer_enabled_everywhere(w), w->pool_count);
    for (int k = 0; k < 10; k++) fire_timer(w, k % NN);
    printf("  after 10 timer firings: pool=%zu (timer steps are enabled but stutter), timers enabled=%d\n",
           w->pool_count, timer_enabled_everywhere(w));
    if (!timer_enabled_everywhere(w) || w->viol[P_Q6]) rc = 1;
    send_command(w, 0, V1);
    printf("  a command is also always accepted: pool=%zu\n", w->pool_count);
    deliver_all(w, 0, 1000);
    printf("  after delivering everything: learned=%d, timers enabled=%d\n", learned_count(w), timer_enabled_everywhere(w));
    if (!timer_enabled_everywhere(w) || w->viol[P_Q6]) rc = 1;
    world_free(w);
    printf("RESULT H10: Q6 %s\n", rc ? "VIOLATED" : "held");
    return rc;
}
