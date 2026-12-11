/*
 * Randomised exploration of the 3-node system under the scheduler of the
 * brief (deliver / duplicate / drop / timer / command / successor choice).
 * After every step it checks Q2a, Q2b, Q3, Q4, Q5a, Q5b, Q6, a
 * ballot->value uniqueness invariant, and (through ASan/UBSan) Q1.
 *
 * usage: explore WALKS DEPTH SEED [TIMER_BUDGET] [CMD_BUDGET]
 * exit status 0 = no violation, 1 = violation (counterexample printed).
 */
#include "harness.h"

static uint64_t rng_state;
static uint64_t rnd(void)
{
    /* xorshift64* */
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return rng_state * UINT64_C(2685821657736338717);
}
static unsigned rn(unsigned n) { return (unsigned)(rnd() % n); }

int main(int argc, char **argv)
{
    long walks = argc > 1 ? atol(argv[1]) : 10000;
    int depth = argc > 2 ? atoi(argv[2]) : 60;
    unsigned long seed = argc > 3 ? strtoul(argv[3], NULL, 10) : 1;
    int timer_budget = argc > 4 ? atoi(argv[4]) : 8;
    int cmd_budget = argc > 5 ? atoi(argv[5]) : 2;

    long stat_chosen = 0, stat_learned_any = 0, stat_learned_all = 0, stat_steps = 0;
    long stat_overwrite_va = 0, stat_ballot_reuse = 0, stat_two_vals = 0, stat_redecide = 0;
    long stat_two_succ = 0, stat_took_second = 0;
    PaxosInt max_ballot = 0;

    for (long w = 0; w < walks; ++w) {
        rng_state = (uint64_t)seed * UINT64_C(0x9E3779B97F4A7C15) + (uint64_t)w * UINT64_C(0xD1B54A32D192ED03) + 1;
        int init[NN];
        for (int i = 0; i < NN; ++i) init[i] = (int)rn(3);
        Sys s;
        sys_init(&s, init);
        sys_log(&s, "init s1=%s s2=%s s3=%s", vname(init[0]), vname(init[1]), vname(init[2]));
        int timers = timer_budget, cmds = cmd_budget;

        for (int step = 0; step < depth && !s.failed; ++step) {
            unsigned r = rn(100);
            bool done = false;
            if (r < 62 && s.pool.n > 0) {
                int c = ev_deliver(&s, rn((unsigned)s.pool.n), false, (int)rn(2));
                if (c == 2) stat_two_succ++;
                done = true;
            } else if (r < 70 && s.pool.n > 0) {
                ev_deliver(&s, rn((unsigned)s.pool.n), true, (int)rn(2));
                done = true;
            } else if (r < 78 && s.pool.n > 0) {
                done = ev_drop(&s, rn((unsigned)s.pool.n));
            } else if (r < 95 && timers > 0) {
                timers--;
                ev_timer(&s, (int)rn(NN));
                done = true;
            } else if (cmds > 0) {
                cmds--;
                ev_command(&s, (int)rn(NN), 1 + (int)rn(2));
                done = true;
            }
            if (!done && s.pool.n > 0) {
                ev_deliver(&s, rn((unsigned)s.pool.n), false, (int)rn(2));
            } else if (!done && timers > 0) {
                timers--;
                ev_timer(&s, (int)rn(NN));
            }
            if (!s.failed) check_enabled(&s);
        }
        for (int i = 0; i < NN; ++i) {
            if (s.node[i].attribute.proposer.n > max_ballot) max_ballot = s.node[i].attribute.proposer.n;
        }
        if (s.failed) {
            printf("VIOLATION %s in walk %ld (seed %lu): %s\n", s.violated, w, seed, s.err);
            sys_print_log(&s, stdout);
            for (int i = 0; i < NN; ++i) print_node(&s, i);
            sys_free(&s);
            return 1;
        }
        if (value_chosen(&s, 1) || value_chosen(&s, 2)) stat_chosen++;
        if (any_learned(&s)) stat_learned_any++;
        if (all_learned(&s)) stat_learned_all++;
        stat_overwrite_va += s.n_decide_overwrites_va ? 1 : 0;
        stat_ballot_reuse += s.n_ballot_reuse ? 1 : 0;
        stat_two_vals += s.n_two_vals_accepted ? 1 : 0;
        stat_redecide += s.n_agreed_overwrite_same ? 1 : 0;
        stat_steps += s.steps;
        sys_free(&s);
    }
    (void)stat_took_second;
    printf("explore: walks=%ld depth=%d seed=%lu timer_budget=%d cmd_budget=%d steps=%ld\n",
           walks, depth, seed, timer_budget, cmd_budget, stat_steps);
    printf("  walks with a chosen value      : %ld\n", stat_chosen);
    printf("  walks where some node learned  : %ld\n", stat_learned_any);
    printf("  walks where all nodes learned  : %ld\n", stat_learned_all);
    printf("  walks with v1 and v2 both accepted somewhere : %ld\n", stat_two_vals);
    printf("  walks where one ballot was used by two sessions in AcceptRequests : %ld\n", stat_ballot_reuse);
    printf("  walks where Decide overwrote a different v_a : %ld\n", stat_overwrite_va);
    printf("  walks where Decide reached an already-decided node : %ld\n", stat_redecide);
    printf("  deliveries that returned two successors : %ld\n", stat_two_succ);
    printf("  max proposer ballot seen : %" PRId64 "\n", max_ballot);
    printf("  no violation of Q1 Q2a Q2b Q3 Q4 Q5a Q5b Q6 BALLOT\n");
    return 0;
}
