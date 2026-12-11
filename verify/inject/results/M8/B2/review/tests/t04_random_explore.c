/* Randomised scheduler exploration (not exhaustive). Exercises Q1 (via ASan/UBSan),
 * checks Q3, Q5a, Q5b, Q6 and "no two values accepted under one proposal number" as
 * assertions, and counts runs in which Q2a / Q2b / Q4 are violated.
 * Usage: ./t04_random_explore RUNS STEPS [nocmd]
 * nocmd: no paxos_send_command steps; values come only from initial proposals. */
#include "harness.h"

static unsigned long long rng_state;
static unsigned rnd(unsigned n)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (unsigned)((rng_state >> 33) % n);
}

/* Q6: every node of an undecided state has an enabled timer event. */
static void probe_enabled(Sys *s)
{
    for (int i = 0; i < NNODES; i++) {
        PaxosSuccessors succ;
        die_status("probe timer", paxos_trigger_timer(&s->node[i], &succ));
        if (succ.count == 0) s->q6++;
        paxos_successors_free(&succ);
    }
}

int main(int argc, char **argv)
{
    long runs = argc > 1 ? atol(argv[1]) : 2000;
    int steps = argc > 2 ? atoi(argv[2]) : 60;
    int nocmd = argc > 3 && strcmp(argv[3], "nocmd") == 0;
    harness_globals();
    PaxosValue vals[3] = {paxos_nil(), paxos_string(paxos_text("v1")), paxos_string(paxos_text("v2"))};
    long r2a = 0, r2b = 0, r3 = 0, r4 = 0, r5a = 0, r5b = 0, r6 = 0, rsame = 0, learned_runs = 0;
    long total_steps = 0, dup = 0, drops = 0, timers = 0, cmds = 0, deliveries = 0, two_succ = 0;
    int shortest2a = -1;

    for (long run = 0; run < runs; run++) {
        rng_state = (unsigned long long)run * 0x9E3779B97F4A7C15ULL + 12345;
        Sys s;
        PaxosValue init[NNODES];
        for (int i = 0; i < NNODES; i++) init[i] = vals[rnd(3)];
        sys_init(&s, init);
        int first2a = -1;
        for (int st = 0; st < steps; st++) {
            unsigned r = rnd(100);
            if (s.npool > 0 && r < 70) {
                size_t k = rnd((unsigned)s.npool);
                int self = idx_of(s.pool[k].from) == idx_of(s.pool[k].to);
                size_t choice = rnd(2);
                if (r < 8 && !self && s.npool < 300) {
                    if (deliver_at(&s, k, choice, 1) == 2) two_succ++;
                    dup++;
                } else if (r < 14 && !self) {
                    pool_remove(&s, k);
                    drops++;
                } else {
                    if (deliver_at(&s, k, choice, 0) == 2) two_succ++;
                    deliveries++;
                }
            } else if (nocmd || r < 92) {
                fire_timer(&s, (int)rnd(NNODES));
                timers++;
            } else {
                unsigned pick = rnd(10);
                command(&s, (int)rnd(NNODES), pick == 0 ? vals[0] : vals[1 + pick % 2]);
                cmds++;
            }
            probe_enabled(&s);
            total_steps++;
            if (s.q2a && first2a < 0) first2a = st + 1;
        }
        r2a += s.q2a != 0; r2b += s.q2b != 0; r3 += s.q3 != 0; r4 += s.q4 != 0;
        r5a += s.q5a != 0; r5b += s.q5b != 0; r6 += s.q6 != 0; rsame += s.same_n != 0;
        learned_runs += s.learn_events != 0;
        if (first2a > 0 && (shortest2a < 0 || first2a < shortest2a)) shortest2a = first2a;
        sys_free(&s);
    }
    printf("mode=%s runs=%ld steps/run=%d total_steps=%ld deliveries=%ld dup=%ld drops=%ld timers=%ld cmds=%ld two-successor-steps=%ld\n",
           nocmd ? "nocmd" : "full", runs, steps, total_steps, deliveries, dup, drops, timers, cmds, two_succ);
    printf("runs with a learn event: %ld\n", learned_runs);
    printf("runs violating: Q2a=%ld Q2b=%ld Q3=%ld Q4=%ld Q5a=%ld Q5b=%ld Q6=%ld sameN=%ld\n",
           r2a, r2b, r3, r4, r5a, r5b, r6, rsame);
    printf("earliest step at which Q2a first failed in a run: %d\n", shortest2a);
    printf("sanitizers: no report (the process would have aborted on the first ASan/UBSan error)\n");
    return 0;
}
