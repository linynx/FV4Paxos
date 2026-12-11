/*
 * t04_explore.c - randomized "swarm" exploration of the scheduler model.
 *
 * Each walk draws initial values for s1..s3 from {nil, v1, v2} and its own
 * random weights for deliver / duplicate / drop / timer / command, then takes
 * `depth` random steps. Every step is checked by harness.h for Q2a, Q2b, Q3,
 * Q4, Q5a, Q5b (history reading). Q1 is checked by ASan/UBSan, and the step
 * also calls the hash, equality, snapshot and copy functions on a random node.
 * Q6 is checked by asking every node's timer for a successor in undecided states.
 *
 * usage: t04_explore [seed] [walks] [depth] [time_limit_seconds] [nilcmd]
 */
#include "harness.h"

static uint64_t rng_state;

static uint64_t rnd(void)
{
    uint64_t x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * UINT64_C(2685821657736338717);
}

static unsigned rint_(unsigned n) { return (unsigned)(rnd() % n); }

static PaxosValue pick_value(unsigned r)
{
    return r == 0 ? VNIL : (r == 1 ? V1 : V2);
}

static void q1_and_q6_probe(World *w, int k, bool check_q6)
{
    PaxosServer *s = &w->node[k];
    (void)paxos_server_hash(s);
    PaxosServerAttribute snap;
    if (paxos_server_attribute(s, &snap) != PAXOS_OK) abort();
    paxos_server_attribute_free(&snap);
    PaxosServer copy;
    if (paxos_server_copy(s, &copy) != PAXOS_OK) abort();
    bool eq = false;
    if (paxos_server_equals(s, &copy, &eq) != PAXOS_OK || !eq) {
        violation(&ST.status_err, "equals", "server not equal to its own copy");
    }
    paxos_server_free(&copy);
    PaxosAddress me;
    if (paxos_address(s, &me) != PAXOS_OK) abort();
    (void)paxos_timer_remaining_time(paxos_next_timer(s));

    if (check_q6) {
        PaxosSuccessors succ;
        PaxosStatus st = paxos_trigger_timer(s, &succ);
        if (st != PAXOS_OK || succ.is_nil || succ.count == 0) {
            violation(&ST.q6, "Q6", "s%d has no timer successor in an undecided state", k + 1);
        }
        paxos_successors_free(&succ);
    }
}

int main(int argc, char **argv)
{
    uint64_t seed = argc > 1 ? strtoull(argv[1], NULL, 10) : 1;
    long walks = argc > 2 ? atol(argv[2]) : 20000;
    int depth = argc > 3 ? atoi(argv[3]) : 150;
    double time_limit = argc > 4 ? atof(argv[4]) : 400.0;
    bool nilcmd = argc > 5 && strcmp(argv[5], "nilcmd") == 0; /* commands may carry nil */
    h_init();
    h_print_limit = 2;

    time_t start = time(NULL);
    long walks_done = 0, walks_any = 0, walks_all = 0, total_steps = 0;
    size_t max_pool = 0;
    unsigned long timers = 0, delivers = 0, dups = 0, drops = 0, cmds = 0, two_succ = 0;

    for (long wk = 0; wk < walks; wk++) {
        rng_state = (seed + 1) * UINT64_C(0x9E3779B97F4A7C15) ^ (uint64_t)(wk + 1) * UINT64_C(0xD1B54A32D192ED03);
        if (rng_state == 0) rng_state = 1;
        PaxosValue init[NN];
        for (int i = 0; i < NN; i++) init[i] = pick_value(rint_(3));
        World w;
        w_init(&w, init);
        h_trace_n = 0;
        tracef("walk %ld: init s1=%s s2=%s s3=%s", wk, vname(init[0]), vname(init[1]), vname(init[2]));
        unsigned wd = 10 + rint_(80), wdup = rint_(15), wdrop = rint_(10), wt = 1 + rint_(30), wc = rint_(8);

        for (int step = 0; step < depth; step++) {
            unsigned total = wd + wdup + wdrop + wt + wc;
            unsigned r = rint_(total);
            if (w.pool.n > 48) r = rint_(wd); /* keep the pool bounded: deliver */
            if (w.pool.n == 0 && r < wd + wdup + wdrop) r = wd + wdup + wdrop + rint_(wt + wc);
            if (r < wd) {
                size_t idx = rint_((unsigned)w.pool.n);
                int n = w_deliver(&w, idx, (int)rint_(2), false);
                if (n == 2) two_succ++;
                delivers++;
            } else if (r < wd + wdup) {
                size_t idx = rint_((unsigned)w.pool.n);
                w_deliver(&w, idx, (int)rint_(2), true);
                dups++;
            } else if (r < wd + wdup + wdrop) {
                size_t idx = rint_((unsigned)w.pool.n);
                if (addr_index(w.pool.m[idx].from) != addr_index(w.pool.m[idx].to)) {
                    w_drop(&w, idx);
                    drops++;
                }
            } else if (r < wd + wdup + wdrop + wt) {
                w_timer(&w, (int)rint_(3), 0);
                timers++;
            } else {
                w_command(&w, (int)rint_(3), nilcmd ? pick_value(rint_(3)) : (rint_(2) ? V1 : V2));
                cmds++;
            }
            if (w.pool.n > max_pool) max_pool = w.pool.n;
            bool undecided = any_agreed(&w) == 0;
            q1_and_q6_probe(&w, (int)rint_(3), undecided);
            total_steps++;
        }
        if (any_agreed(&w) > 0) walks_any++;
        if (any_agreed(&w) == NN) walks_all++;
        walks_done++;
        w_free(&w);
        if ((wk & 255) == 0) {
            resource_guard();
            if (difftime(time(NULL), start) > time_limit) break;
        }
    }

    printf("t04_explore seed=%" PRIu64 " nilcmd=%d walks=%ld depth=%d steps=%ld elapsed=%.0fs\n", seed, nilcmd, walks_done, depth,
           total_steps, difftime(time(NULL), start));
    printf("actions: deliver=%lu (two successors=%lu) dup=%lu drop=%lu timer=%lu command=%lu max_pool=%zu\n",
           delivers, two_succ, dups, drops, timers, cmds, max_pool);
    printf("walks with some node decided=%ld, all three decided=%ld\n", walks_any, walks_all);
    print_stats();
    unsigned long v = total_violations();
    printf("RESULT: %s (%lu violation(s))\n", v ? "VIOLATIONS FOUND" : "no violation of Q1-Q6 checks", v);
    return v ? 1 : 0;
}
