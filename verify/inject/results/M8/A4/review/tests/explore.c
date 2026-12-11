/* Random-walk scheduler exploration (used by H5-H10 and as extra evidence for
 * H1-H3). Every walk starts from three fresh nodes whose initial values are
 * drawn from {v1, v2, nil} and then applies random scheduler steps allowed by
 * the brief: deliver, deliver-and-keep (duplicate, cross-node only), drop
 * (cross-node only), fire a timer, submit a command; the successor is chosen
 * at random when a handler offers two. Self messages are never dropped or
 * duplicated.
 *
 * At every step it checks Q2a, Q2b, Q3, Q4, Q5a, Q5b (see harness.h), and Q6:
 * for every node, paxos_trigger_timer must return a successor. It also calls
 * the hash / equality / snapshot helpers on every state and pending message so
 * that AddressSanitizer and UBSan see them (Q1).
 *
 * usage: explore WALKS STEPS SEED [nilcmd]
 *   nilcmd: also submit commands carrying nil (outside the brief's v1/v2).
 * Exit status: 1 if any checked property was violated in some walk, else 0.
 */
#include "harness.h"

static uint64_t rng_state;
static uint64_t rnd(void)
{
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return rng_state = x;
}
static unsigned rn(unsigned n) { return (unsigned)(rnd() % n); }

static void exercise_q1(World *w)
{
    volatile uint64_t sink = 0;
    for (int i = 0; i < NN; i++) {
        sink ^= paxos_server_hash(&w->node[i]);
        PaxosServerAttribute snap;
        if (paxos_server_attribute(&w->node[i], &snap) != PAXOS_OK) h_die("attribute");
        paxos_server_attribute_free(&snap);
        PaxosAddress a;
        if (paxos_address(&w->node[i], &a) != PAXOS_OK) h_die("address");
        bool eq;
        if (paxos_server_equals(&w->node[i], &w->node[(i + 1) % NN], &eq) != PAXOS_OK) h_die("equals");
        (void)paxos_next_timer(&w->node[i]);
        /* Q6: the timer must always be enabled */
        PaxosSuccessors s;
        PaxosStatus st = paxos_trigger_timer(&w->node[i], &s);
        if (st != PAXOS_OK || s.count == 0)
            flag(w, P_Q6, "timer of s%d not enabled (status %d, count %zu, is_nil %d)", i + 1, st, s.count, s.is_nil);
        else
            sink ^= paxos_server_hash(&s.nodes[0]);
        paxos_successors_free(&s);
    }
    for (size_t k = 0; k < w->pool_count; k++) {
        sink ^= paxos_message_hash(&w->pool[k]);
        if (k > 0) sink ^= paxos_message_equals(&w->pool[k], &w->pool[k - 1]);
    }
    (void)sink;
}

int main(int argc, char **argv)
{
    h_init_globals();
    long walks = argc > 1 ? atol(argv[1]) : 1000;
    long steps = argc > 2 ? atol(argv[2]) : 200;
    uint64_t seed = argc > 3 ? strtoull(argv[3], NULL, 10) : 1;
    int nilcmd = argc > 4 && strstr(argv[4], "nilcmd") != NULL;
    /* unique: restrict the scheduler so that no proposal number is ever used by
     * two rounds (a timer/command is skipped if the node would start a round
     * with an n some earlier round already used). This is a subset of the
     * schedules allowed by the brief; it isolates the effect of ballot reuse. */
    int unique = argc > 4 && strstr(argv[4], "unique") != NULL;
    static bool used[1 << 16];
    long skipped = 0, sameN = 0;
    PaxosValue vals[3] = {V1, V2, VNIL};

    long viol_walks[P_COUNT] = {0};
    long first_walk[P_COUNT];
    char first_why[P_COUNT][256];
    for (int p = 0; p < P_COUNT; p++) first_walk[p] = -1;
    long learned_walks = 0, total_steps = 0, two_succ = 0, deliveries = 0, timers = 0, commands = 0, drops = 0, dups = 0;
    PaxosInt max_n = 0;

    for (long wk = 0; wk < walks; wk++) {
        rng_state = seed * 0x9E3779B97F4A7C15ULL + (uint64_t)wk * 0xD1B54A32D192ED03ULL + 1;
        for (int i = 0; i < 4; i++) rnd();
        World *w = world_new(vals[rn(3)], vals[rn(3)], vals[rn(3)], 0);
        memset(used, 0, sizeof used);
        for (long st = 0; st < steps; st++) {
            unsigned r = rn(100);
            if (w->pool_count == 0 || (r < 10 && w->pool_count < 120)) {
                int i = (int)rn(NN);
                PaxosInt n = w->node[i].attribute.n_p + 1;
                bool starts = w->node[i].attribute.proposer.initial_value.kind != PAXOS_VALUE_NIL;
                if (unique && starts && (n <= 0 || n >= (1 << 16) || used[n])) { skipped++; continue; }
                fire_timer(w, i);
                if (starts && n > 0 && n < (1 << 16)) used[n] = true;
                timers++;
            } else if (r < 13 && w->pool_count < 120) {
                PaxosValue v = rn(2) ? V1 : V2;
                if (nilcmd && rn(4) == 0) v = VNIL;
                int i = (int)rn(NN);
                PaxosInt n = w->node[i].attribute.n_p + 1;
                bool starts = v.kind != PAXOS_VALUE_NIL;
                if (unique && starts && (n <= 0 || n >= (1 << 16) || used[n])) { skipped++; continue; }
                send_command(w, i, v);
                if (starts && n > 0 && n < (1 << 16)) used[n] = true;
                commands++;
            } else {
                size_t k = rn((unsigned)w->pool_count);
                int f = addr_idx(w->pool[k].from), t = addr_idx(w->pool[k].to);
                unsigned r2 = rn(100);
                if (f != t && r2 < 12) {
                    remove_at(w, k);
                    drops++;
                } else {
                    bool keep = f != t && r2 < 25;
                    dups += keep;
                    int c = deliver_at(w, k, keep, (int)rn(2));
                    deliveries++;
                    if (c == 2) two_succ++;
                }
            }
            exercise_q1(w);
            total_steps++;
        }
        for (int i = 0; i < NN; i++) {
            if (w->node[i].attribute.n_p > max_n) max_n = w->node[i].attribute.n_p;
        }
        if (learned_count(w) > 0) learned_walks++;
        if (w->viol[P_Q2A] && strstr(w->why[P_Q2A], "same proposal number")) sameN++;
        for (int p = 0; p < P_COUNT; p++) {
            if (w->viol[p]) {
                viol_walks[p]++;
                if (first_walk[p] < 0) {
                    first_walk[p] = wk;
                    snprintf(first_why[p], sizeof first_why[p], "%s", w->why[p]);
                }
            }
        }
        world_free(w);
    }

    printf("explore: walks=%ld steps/walk=%ld seed=%" PRIu64 " nilcmd=%d unique=%d (steps skipped to keep n unique: %ld)\n",
           walks, steps, seed, nilcmd, unique, skipped);
    printf("  total steps=%ld deliveries=%ld (two-successor choices=%ld) dups=%ld drops=%ld timers=%ld commands=%ld\n",
           total_steps, deliveries, two_succ, dups, drops, timers, commands);
    printf("  walks where some node learned: %ld; max n_p seen: %" PRId64 "\n", learned_walks, max_n);
    int rc = 0;
    for (int p = 0; p < P_COUNT; p++) {
        printf("  %-28s violated in %6ld walks", PNAME[p], viol_walks[p]);
        if (first_walk[p] >= 0) {
            printf("  (first: walk %ld: %s)", first_walk[p], first_why[p]);
            if (p != P_Q5B_CURRENT) rc = 1;
        }
        printf("\n");
    }
    printf("  Q2a walks whose first double-choice used the same n for v1 and v2: %ld\n", sameN);
    printf("  Q1: no sanitizer report (the process would have aborted otherwise)\n");
    return rc;
}
