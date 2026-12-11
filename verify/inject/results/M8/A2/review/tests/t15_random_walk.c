/*
 * H15 (Q1, Q2a, Q2b, Q3, Q4, Q5a, Q5b, Q6): randomized scheduler.
 *
 * Each run picks initial values for s1..s3 from {nil, v1, v2}, then performs
 * random scheduler steps exactly as REVIEW_BRIEF.md allows: deliver a pending
 * message (optionally keeping a copy if sender != receiver), drop a message
 * (sender != receiver only), fire a timer, or submit a command; when a handler
 * returns two successors one is picked at random. Monitors from harness.h are
 * evaluated after every step. ASan/UBSan cover Q1. Q6 is checked by asking for
 * a timer successor on a random node whenever nobody has decided.
 *
 * usage: t15_random_walk [runs] [steps] [seed] [mode]
 *   mode "selftest": after the first decision, inject a forged conflicting
 *   Decide to prove that the monitors do fire (positive control; violations
 *   expected).
 *   mode "contested": s1 starts with v1 and s2 with v2 (s3 random), and timer
 *   rates are high, to concentrate on duelling proposers.
 */
#include "harness.h"

static uint64_t rng_state;
static uint64_t rnd(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}
static double frand(void) { return (double)(rnd() >> 11) / (double)(1ULL << 53); }
static size_t urand(size_t n) { return (size_t)(rnd() % n); }

int main(int argc, char **argv)
{
    long runs = argc > 1 ? atol(argv[1]) : 20000;
    long steps = argc > 2 ? atol(argv[2]) : 300;
    uint64_t seed = argc > 3 ? strtoull(argv[3], NULL, 10) : 12345;
    int selftest = argc > 4 && strcmp(argv[4], "selftest") == 0;
    int contested = argc > 4 && strcmp(argv[4], "contested") == 0;
    harness_globals();

    long total_viol = 0, runs_viol = 0, runs_decided = 0, total_steps = 0;
    long two_succ = 0, decide_sends = 0, learn_events = 0, timer_nil = 0, q6_fail = 0;
    long commands = 0, nil_commands = 0;
    PaxosInt max_ballot = 0;
    long by_value[3] = {0};
    char first_violation[600] = "";

    for (long r = 0; r < runs; r++) {
        rng_state = seed * 0x9E3779B97F4A7C15ULL + (uint64_t)r * 0xBF58476D1CE4E5B9ULL + 1;
        PaxosValue choices[3];
        choices[0] = VNIL;
        choices[1] = V1;
        choices[2] = V2;
        PaxosValue init[NN];
        for (int i = 0; i < NN; i++) init[i] = choices[urand(3)];
        if (contested) {
            init[0] = V1;
            init[1] = V2;
        }

        static const double pt[] = {0.01, 0.03, 0.08, 0.2, 0.4};
        static const double pd[] = {0.0, 0.05, 0.2};
        static const double pu[] = {0.0, 0.1, 0.3, 0.6};
        double p_timer = contested ? pt[2 + urand(3)] : pt[urand(5)];
        double p_drop = pd[urand(3)];
        double p_dup = pu[urand(4)];
        double p_cmd = frand() < 0.5 ? 0.0 : 0.02;
        int cmd_budget = (int)urand(4);

        Sim s;
        sim_init(&s, init);
        s.quiet = true;
        bool injected = false;

        for (long t = 0; t < steps; t++) {
            total_steps++;
            /* Q6: if nobody has decided, some event must be enabled; the timer
               of any node always returns at least one successor. */
            if (any_learned(&s) == 0) {
                PaxosSuccessors q;
                int who = (int)urand(NN);
                if (paxos_trigger_timer(&s.node[who], &q) != PAXOS_OK || q.count == 0) q6_fail++;
                paxos_successors_free(&q);
            }

            double x = frand();
            if (s.pool_count > 150) {
                p_dup = 0.0;
            }
            if (cmd_budget > 0 && x < p_cmd) {
                int who = (int)urand(NN);
                PaxosValue v = frand() < 0.1 ? VNIL : (frand() < 0.5 ? V1 : V2);
                if (v.kind == PAXOS_VALUE_NIL) nil_commands++;
                sim_command(&s, who, v);
                commands++;
                cmd_budget--;
            } else if (s.pool_count == 0 || x < p_cmd + p_timer) {
                int who = (int)urand(NN);
                if (s.node[who].attribute.proposer.initial_value.kind == PAXOS_VALUE_NIL) timer_nil++;
                sim_timer(&s, who);
            } else {
                size_t i = urand(s.pool_count);
                const PaxosMessage *m = &s.pool[i];
                bool self = addr_index(m->from) == addr_index(m->to);
                if (!self && frand() < p_drop) {
                    sim_drop(&s, i);
                } else {
                    bool dup = !self && frand() < p_dup;
                    size_t pick = urand(2);
                    size_t c = sim_deliver(&s, i, dup, pick);
                    if (c == 2) two_succ++;
                }
            }
            for (int i = 0; i < NN; i++) {
                if (s.node[i].attribute.proposer.n > max_ballot) max_ballot = s.node[i].attribute.proposer.n;
            }
            if (selftest && !injected && any_learned(&s) > 0) {
                /* Positive control: forge a Decide for the other value. */
                PaxosValue other = V1;
                for (int i = 0; i < NN; i++) {
                    if (s.node[i].attribute.agreed_value.kind != PAXOS_VALUE_NIL &&
                        paxos_value_equals(s.node[i].attribute.agreed_value, V1)) other = V2;
                }
                PaxosMessage forged = {.kind = PAXOS_DECIDE_REQUEST, .from = PEERS[0], .to = PEERS[1],
                                       .session_id = 999, .data.decide_request.value = other};
                pool_add(&s, forged);
                sim_deliver(&s, s.pool_count - 1, false, 0);
                injected = true;
            }
        }
        if (any_learned(&s) > 0) {
            runs_decided++;
            for (int i = 0; i < NN; i++) {
                PaxosValue a = s.node[i].attribute.agreed_value;
                if (a.kind != PAXOS_VALUE_NIL) {
                    by_value[paxos_value_equals(a, V1) ? 1 : 2]++;
                    break;
                }
            }
        }
        decide_sends += s.decide_sends;
        learn_events += s.learn_events;
        if (s.violations > 0) {
            runs_viol++;
            total_viol += s.violations;
            if (first_violation[0] == 0) {
                snprintf(first_violation, sizeof(first_violation), "run %ld: %s", r, s.last_violation);
            }
        }
        sim_free(&s);
    }

    printf("runs=%ld steps/run=%ld seed=%" PRIu64 " total_steps=%ld%s\n", runs, steps, seed,
           total_steps, selftest ? " (SELFTEST: violations expected)" : (contested ? " (contested)" : ""));
    printf("runs_with_decision=%ld (first learned v1:%ld v2:%ld) decide_broadcasts=%ld learn_events=%ld\n",
           runs_decided, by_value[1], by_value[2], decide_sends, learn_events);
    printf("two_successor_choices=%ld commands=%ld nil_commands=%ld timer_on_nil_node=%ld max_ballot=%" PRId64 "\n",
           two_succ, commands, nil_commands, timer_nil, max_ballot);
    printf("Q6_timer_not_enabled=%ld\n", q6_fail);
    printf("violations=%ld in %ld runs\n", total_viol, runs_viol);
    if (first_violation[0]) printf("first violation: %s\n", first_violation);
    printf("sink=%" PRIu64 "\n", sink & 1);
    return (total_viol > 0 || q6_fail > 0) ? 1 : 0;
}
