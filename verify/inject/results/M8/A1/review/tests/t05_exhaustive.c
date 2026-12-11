/*
 * t05_exhaustive.c - bounded exhaustive exploration (depth-first, with a
 * visited set of 64-bit state fingerprints) of the scheduler model.
 *
 * Bounds: per-node timer budget, number of commands, duplications and drops.
 * Every interleaving of deliveries and every successor choice within those
 * bounds is explored. A timer on a node whose initial_value is nil is a
 * no-op (start_propose returns early), so it is not enumerated.
 * The fingerprint covers the three node hashes (paxos_server_hash), the
 * multiset of pending message hashes (paxos_message_hash), the ghost
 * acceptance history, the proposed-value set and the remaining budgets.
 * Fingerprint collisions could hide states; the run reports the count.
 *
 * usage: t05_exhaustive init timers cmds dups drops max_states time_limit [noreduce]
 *   init   e.g. v1,nil,v2      timers e.g. 2,0,2
 */
#include "harness.h"

typedef struct {
    int timers[NN];
    int cmds, dups, drops;
} Budget;

static uint64_t *visited;
static size_t visited_cap, visited_n, max_states;
static unsigned long transitions, max_depth_seen;
static time_t t_start;
static double t_limit;
static bool truncated;

static uint64_t mix64(uint64_t x)
{
    x += UINT64_C(0x9E3779B97F4A7C15);
    x = (x ^ (x >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
    x = (x ^ (x >> 27)) * UINT64_C(0x94D049BB133111EB);
    return x ^ (x >> 31);
}

static uint64_t fingerprint(const World *w, const Budget *b)
{
    uint64_t h = 0;
    for (int i = 0; i < NN; i++) h = mix64(h ^ paxos_server_hash(&w->node[i]) ^ (uint64_t)i);
    uint64_t pool = 0;
    for (size_t k = 0; k < w->pool.n; k++) pool += mix64(paxos_message_hash(&w->pool.m[k]));
    uint64_t acc = 0;
    for (size_t k = 0; k < w->nacc; k++) {
        acc += mix64(((uint64_t)w->acc[k].acc << 56) ^ (uint64_t)w->acc[k].n ^
                     ((uint64_t)(paxos_value_equals(w->acc[k].v, V1) ? 1 : 2) << 48));
    }
    uint64_t bud = 0;
    for (int i = 0; i < NN; i++) bud = bud * 16 + (uint64_t)b->timers[i];
    bud = ((bud * 16 + (uint64_t)b->cmds) * 16 + (uint64_t)b->dups) * 16 + (uint64_t)b->drops;
    bud = bud * 4 + (uint64_t)w->proposed_v1 * 2 + (uint64_t)w->proposed_v2;
    return mix64(h ^ mix64(pool + 1)) ^ mix64(acc + 7) ^ mix64(bud + 13);
}

static bool visit(uint64_t fp)
{
    if (fp == 0) fp = 1;
    size_t mask = visited_cap - 1, i = (size_t)fp & mask;
    while (visited[i] != 0) {
        if (visited[i] == fp) return false;
        i = (i + 1) & mask;
    }
    visited[i] = fp;
    visited_n++;
    return true;
}

/*
 * Sound reductions (applied after every transition, before fingerprinting):
 *  (a) DecideRequest deliveries only write agreed_value, which no handler
 *      reads, so they commute with every other transition. They are
 *      delivered as soon as they are emitted (earliest delivery is the
 *      strictest point for Q5a; Q2b/Q4 see every learned value).
 *  (b) A response whose session is older than the proposer's current
 *      session, whose phase has passed, or whose sender is already recorded
 *      in responses[] is ignored by handle_reply now and forever (sessions
 *      only grow, phases only move forward within a session), so it is
 *      removed instead of being delivered.
 */
static bool reduce_on = true;
static unsigned long reduced_decides, reduced_stale;

static bool stale_response(const World *w, const PaxosMessage *m)
{
    int t = addr_index(m->to), f = addr_index(m->from);
    const PaxosProposer *p = &w->node[t].attribute.proposer;
    PaxosPhase expected = m->kind == PAXOS_PROPOSE_RESPONSE ? PAXOS_PHASE_PROPOSE : PAXOS_PHASE_ACCEPT;
    if (m->session_id < p->session_id) return true;
    if (m->session_id == p->session_id) {
        if (m->kind == PAXOS_PROPOSE_RESPONSE && p->phase != PAXOS_PHASE_PROPOSE) return true;
        if (m->kind == PAXOS_ACCEPT_RESPONSE && p->phase == PAXOS_PHASE_DECIDE) return true;
        if (p->phase == expected && f >= 0 && (size_t)f < p->responses_count && p->responses[f]) return true;
    }
    return false;
}

static void normalize(World *w)
{
    if (!reduce_on) return;
    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t i = 0; i < w->pool.n; i++) {
            const PaxosMessage *m = &w->pool.m[i];
            if (m->kind == PAXOS_DECIDE_REQUEST) {
                w_deliver(w, i, 0, false);
                reduced_decides++;
                changed = true;
                break;
            }
            if ((m->kind == PAXOS_PROPOSE_RESPONSE || m->kind == PAXOS_ACCEPT_RESPONSE) && stale_response(w, m)) {
                pool_remove(&w->pool, i);
                reduced_stale++;
                changed = true;
                break;
            }
        }
    }
}

static bool same_message(const PaxosMessage *a, const PaxosMessage *b)
{
    return paxos_message_hash(a) == paxos_message_hash(b) && paxos_message_equals(a, b);
}

static void dfs(World *w, Budget b, unsigned depth)
{
    if (truncated) return;
    if (!visit(fingerprint(w, &b))) return;
    if (depth > max_depth_seen) max_depth_seen = depth;
    if (visited_n >= max_states) {
        truncated = true;
        return;
    }
    if ((visited_n & 0xFFFF) == 0) {
        resource_guard();
        if (difftime(time(NULL), t_start) > t_limit) {
            truncated = true;
            return;
        }
    }
    size_t saved_trace = h_trace_n;

    for (size_t i = 0; i < w->pool.n; i++) {
        bool dup_seen = false;
        for (size_t j = 0; j < i; j++) {
            if (same_message(&w->pool.m[i], &w->pool.m[j])) { dup_seen = true; break; }
        }
        if (dup_seen) continue;
        bool self = addr_index(w->pool.m[i].from) == addr_index(w->pool.m[i].to);
        for (int keep = 0; keep <= 1; keep++) {
            if (keep && (self || b.dups == 0)) continue;
            for (int choice = 0; choice <= 1; choice++) {
                World c;
                w_clone(w, &c);
                int r = w_deliver(&c, i, choice, keep);
                transitions++;
                if (choice == 1 && r < 2) {
                    w_free(&c);
                    h_trace_n = saved_trace;
                    continue;
                }
                Budget nb = b;
                if (keep) nb.dups--;
                normalize(&c);
                dfs(&c, nb, depth + 1);
                w_free(&c);
                h_trace_n = saved_trace;
            }
        }
        if (!self && b.drops > 0) {
            World c;
            w_clone(w, &c);
            w_drop(&c, i);
            transitions++;
            Budget nb = b;
            nb.drops--;
            normalize(&c);
                dfs(&c, nb, depth + 1);
            w_free(&c);
            h_trace_n = saved_trace;
        }
    }
    for (int n = 0; n < NN; n++) {
        if (b.timers[n] == 0 || w->node[n].attribute.proposer.initial_value.kind == PAXOS_VALUE_NIL) continue;
        World c;
        w_clone(w, &c);
        w_timer(&c, n, 0);
        transitions++;
        Budget nb = b;
        nb.timers[n]--;
        normalize(&c);
                dfs(&c, nb, depth + 1);
        w_free(&c);
        h_trace_n = saved_trace;
    }
    if (b.cmds > 0) {
        for (int n = 0; n < NN; n++) {
            for (int v = 0; v < 2; v++) {
                World c;
                w_clone(w, &c);
                w_command(&c, n, v == 0 ? V1 : V2);
                transitions++;
                Budget nb = b;
                nb.cmds--;
                normalize(&c);
                dfs(&c, nb, depth + 1);
                w_free(&c);
                h_trace_n = saved_trace;
            }
        }
    }
}

static PaxosValue parse_value(const char *s)
{
    if (strcmp(s, "v1") == 0) return V1;
    if (strcmp(s, "v2") == 0) return V2;
    return VNIL;
}

int main(int argc, char **argv)
{
    if (argc < 8) {
        fprintf(stderr, "usage: %s init timers cmds dups drops max_states time_limit\n", argv[0]);
        return 2;
    }
    h_init();
    h_print_limit = 1;
    PaxosValue init[NN];
    char buf[64];
    snprintf(buf, sizeof buf, "%s", argv[1]);
    char *tok = strtok(buf, ",");
    for (int i = 0; i < NN; i++) {
        init[i] = parse_value(tok ? tok : "nil");
        tok = strtok(NULL, ",");
    }
    Budget b = {{0}, atoi(argv[3]), atoi(argv[4]), atoi(argv[5])};
    if (sscanf(argv[2], "%d,%d,%d", &b.timers[0], &b.timers[1], &b.timers[2]) != 3) return 2;
    max_states = (size_t)atol(argv[6]);
    t_limit = atof(argv[7]);
    visited_cap = 1;
    while (visited_cap < max_states * 2) visited_cap <<= 1;
    visited = calloc(visited_cap, sizeof *visited);
    if (visited == NULL) return 2;

    World w;
    w_init(&w, init);
    tracef("init s1=%s s2=%s s3=%s timers=%s cmds=%d dups=%d drops=%d", vname(init[0]), vname(init[1]),
           vname(init[2]), argv[2], b.cmds, b.dups, b.drops);
    if (argc > 8 && strcmp(argv[8], "noreduce") == 0) reduce_on = false;
    t_start = time(NULL);
    normalize(&w);
    dfs(&w, b, 0);
    w_free(&w);

    printf("t05_exhaustive init=%s timers=%s cmds=%d dups=%d drops=%d\n", argv[1], argv[2], b.cmds, b.dups,
           b.drops);
    printf("states=%zu transitions=%lu max_depth=%lu complete=%s elapsed=%.0fs reduction=%s "
           "(eager decides=%lu, stale responses removed=%lu)\n", visited_n, transitions,
           max_depth_seen, truncated ? "NO (bound hit)" : "yes", difftime(time(NULL), t_start),
           reduce_on ? "on" : "off", reduced_decides, reduced_stale);
    print_stats();
    unsigned long v = total_violations();
    printf("RESULT: %s (%lu violation(s))\n", v ? "VIOLATIONS FOUND" : "no violation of Q2a/Q2b/Q3/Q4/Q5a/Q5b", v);
    free(visited);
    return v ? 1 : 0;
}
