/*
 * H8 (Q6): deadlock freedom.  The timer pointer is set in paxos_new_server
 * (paxos.c:91) and never cleared, so paxos_trigger_timer (paxos.c:308-327)
 * should always return one successor.  Hypothesis to check: in every reachable
 * undecided state some event is enabled: a pending message whose delivery
 * returns at least one successor, or a timer that returns one.  The test also
 * counts undecided states in which the only enabled events are stuttering
 * timers (identical node, empty outbox), i.e. states that are not deadlocked
 * but cannot progress without a new proposal command.
 *
 * usage: t_q6_enabled [runs] [max_steps] [seed]
 */
#include "harness.h"

static long checked, undecided, stutter_only, deadlocks;

static void check_enabled(World *w)
{
    checked++;
    if (any_learned(w)) return;
    undecided++;
    int real_event = 0, any_event = 0;
    for (size_t i = 0; i < w->npool; i++) {
        PaxosSuccessors out;
        int k = node_of(w->pool[i].to);
        if (paxos_message_handler(&w->node[k], &w->pool[i], &out) == PAXOS_OK && out.count >= 1) {
            any_event = 1;
            real_event = 1;
        }
        paxos_successors_free(&out);
    }
    for (int k = 0; k < NN; k++) {
        PaxosSuccessors out;
        if (paxos_trigger_timer(&w->node[k], &out) == PAXOS_OK && out.count == 1 && !out.is_nil) {
            any_event = 1;
            if (out.nodes[0].response.count != 0 || paxos_server_hash(&out.nodes[0]) != paxos_server_hash(&w->node[k]))
                real_event = 1;
        }
        paxos_successors_free(&out);
    }
    if (!any_event) deadlocks++;
    else if (!real_event) stutter_only++;
}

int main(int argc, char **argv)
{
    int failures = 0;
    long runs = argc > 1 ? atol(argv[1]) : 5000;
    int maxsteps = argc > 2 ? atoi(argv[2]) : 120;
    rng_state = argc > 3 ? strtoull(argv[3], NULL, 0) : 777;
    for (long r = 0; r < runs; r++) {
        int init[NN] = {(int)(r % 3), (int)((r / 3) % 3), (int)((r / 9) % 3)};
        World *w = malloc(sizeof *w);
        world_init(w, init);
        check_enabled(w);
        for (int s = 0; s < maxsteps && !w->violation[0] && !w->overflow; s++) {
            unsigned a = rnd(100);
            if (w->npool == 0 || a < 15) step_timer(w, (int)rnd(NN), CHOOSE_RANDOM);
            else if (a < 17) step_command(w, (int)rnd(NN), 1 + (int)rnd(2));
            else if (a < 25) {
                size_t i = rnd((unsigned)w->npool);
                if (is_self(&w->pool[i])) step_deliver(w, i, 0, CHOOSE_RANDOM);
                else step_drop(w, i);
            } else step_deliver(w, rnd((unsigned)w->npool), rnd(10) == 0, CHOOSE_RANDOM);
            check_enabled(w);
        }
        if (w->violation[0]) {
            printf("safety violation: %s\n", w->violation);
            failures++;
        }
        world_free(w);
        free(w);
    }
    printf("states checked=%ld undecided=%ld deadlocked=%ld undecided-with-only-stuttering-timers=%ld\n", checked,
           undecided, deadlocks, stutter_only);
    EXPECT(deadlocks == 0, "every undecided state has an enabled event (Q6)");
    EXPECT(stutter_only > 0, "some undecided states can only stutter (all nodes valueless, nothing in flight)");
    printf("RESULT: %s\n", failures ? "UNEXPECTED" : "Q6 holds in all sampled states; progress may need a command");
    return failures != 0;
}
