/*
 * H2: randomized scheduler.  Every run starts from one of the 27 initial
 * configurations (each node nil / v1 / v2) and performs random scheduler
 * steps: deliver, deliver-with-duplicate, drop, timer, proposal command, with a
 * random pick among two successors.  After every step the ghost checks of
 * harness.h evaluate Q2a, Q2b, Q3, Q4, Q5a (check_state) and Q5b (absorb);
 * Q1 is covered by ASan/UBSan.  On a violation the failing run is replayed
 * with a trace and the program exits 1.
 *
 * usage: t_random_safety [runs] [max_steps] [seed]
 */
#include "harness.h"

static uint64_t run_seed(uint64_t seed, long r) { return (seed ^ ((uint64_t)r * 0x9E3779B97F4A7C15ull)) | 1; }

typedef struct {
    long learned_any, learned_all, chosen, contended, retry_after_decide, two_successor_forks;
    PaxosInt max_n;
} Stats;

static int run_one(uint64_t seed, const int init[NN], int maxsteps, int trace, Stats *st)
{
    rng_state = seed;
    World *w = malloc(sizeof *w);
    if (!w || world_init(w, init) != 0) {
        printf("allocation failure\n");
        exit(2);
    }
    w->trace = trace;
    int decided_seen = 0, retried = 0;
    /* per-run action weights, so that runs range from calm to very contended */
    unsigned w_timer = 4 + rnd(30), w_cmd = w_timer + rnd(5), w_drop = w_cmd + rnd(12), w_dup = w_drop + rnd(12);
    int fork_policy = (int)rnd(3) - 1; /* random / always advance / always stay */
    for (int s = 0; s < maxsteps && !w->violation[0] && !w->overflow; s++) {
        unsigned a = rnd(100);
        if (w->npool == 0 || a < w_timer) {
            int k = (int)rnd(NN);
            if (decided_seen && w->node[k].attribute.proposer.initial_value.kind != PAXOS_VALUE_NIL) retried = 1;
            step_timer(w, k, CHOOSE_RANDOM);
        } else if (a < w_cmd) {
            step_command(w, (int)rnd(NN), 1 + (int)rnd(2));
        } else if (a < w_drop) {
            size_t i = rnd((unsigned)w->npool);
            if (is_self(&w->pool[i])) step_deliver(w, i, 0, CHOOSE_RANDOM);
            else step_drop(w, i);
        } else if (a < w_dup) {
            step_deliver(w, rnd((unsigned)w->npool), 1, fork_policy == CHOOSE_STAY && rnd(4) == 0 ? CHOOSE_ADVANCE : fork_policy);
        } else {
            step_deliver(w, rnd((unsigned)w->npool), 0, fork_policy == CHOOSE_STAY && rnd(4) == 0 ? CHOOSE_ADVANCE : fork_policy);
        }
        if (w->last_successors > 1 && st) st->two_successor_forks++;
        if (any_learned(w)) decided_seen = 1;
        if (trace) print_world(w);
    }
    int bad = w->violation[0] != 0;
    if (bad) printf("VIOLATION: %s\n", w->violation);
    if (st) {
        if (any_learned(w)) st->learned_any++;
        if (all_learned(w, 1) || all_learned(w, 2)) st->learned_all++;
        if (w->chosen) st->chosen++;
        int has1 = 0, has2 = 0;
        for (size_t i = 0; i < w->nacc; i++) {
            if (w->acc[i].v == 1) has1 = 1;
            if (w->acc[i].v == 2) has2 = 1;
            if (w->acc[i].n > st->max_n) st->max_n = w->acc[i].n;
        }
        if (has1 && has2) st->contended++;
        if (retried) st->retry_after_decide++;
    }
    world_free(w);
    free(w);
    return bad;
}

int main(int argc, char **argv)
{
    long runs = argc > 1 ? atol(argv[1]) : 30000;
    int maxsteps = argc > 2 ? atoi(argv[2]) : 150;
    uint64_t seed = argc > 3 ? strtoull(argv[3], NULL, 0) : 20261210;
    Stats st = {0};
    for (long r = 0; r < runs; r++) {
        int init[NN] = {(int)(r % 3), (int)((r / 3) % 3), (int)((r / 9) % 3)};
        if (run_one(run_seed(seed, r), init, maxsteps, 0, &st)) {
            printf("run %ld (init s1=%s s2=%s s3=%s) violated a property; replay with trace:\n", r,
                   VNAME[init[0]], VNAME[init[1]], VNAME[init[2]]);
            run_one(run_seed(seed, r), init, maxsteps, 1, NULL);
            return 1;
        }
    }
    printf("runs=%ld max_steps=%d seed=%llu\n", runs, maxsteps, (unsigned long long)seed);
    printf("runs where a value was chosen            : %ld\n", st.chosen);
    printf("runs where some node learned             : %ld\n", st.learned_any);
    printf("runs where all three nodes learned       : %ld\n", st.learned_all);
    printf("runs where both v1 and v2 were accepted  : %ld\n", st.contended);
    printf("runs with a value retry after a decision : %ld\n", st.retry_after_decide);
    printf("two-successor forks taken                : %ld\n", st.two_successor_forks);
    printf("largest accepted proposal number         : %" PRId64 "\n", st.max_n);
    printf("RESULT: no violation of Q1 (sanitizers), Q2a, Q2b, Q3, Q4, Q5a, Q5b\n");
    return 0;
}
