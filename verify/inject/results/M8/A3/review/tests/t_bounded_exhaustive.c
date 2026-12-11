/*
 * H3: bounded exhaustive enumeration of scheduler interleavings.
 *
 * Starting from a given initial configuration, the test enumerates every
 * schedule that uses at most T timer firings (on nodes that hold a value;
 * a timer on a valueless node returns an identical state), at most D
 * duplications, at most X drops and at most C proposal commands, with every
 * possible delivery order and both choices whenever a handler returns two
 * successors.  Self-addressed messages are never duplicated or dropped.
 * With these budgets the set of schedules is finite (each step consumes a
 * message or budget).  Already-visited global states (node hashes + multiset
 * of pending messages + ghost history + remaining budget) are pruned via a
 * 64-bit fingerprint table.  All safety checks of harness.h run on every
 * transition (Q2a, Q2b, Q3, Q4, Q5a, Q5b; Q1 through ASan/UBSan).
 *
 *        INIT is three digits, e.g. 120 = s1:v1 s2:v2 s3:nil
 * usage: t_bounded_exhaustive INIT T D X C [log2_table] [cpu_seconds] [reduce=1|0]
 */
#define MAXPOOL 64
#define MAXACC 64
#include "harness.h"

#include <time.h>

static clock_t deadline;

typedef struct {
    int timers, dups, drops, cmds;
} Budget;

static uint64_t *table;
static size_t table_mask, table_used, table_limit;
static long states, transitions, overflows;
static int incomplete, max_depth;
static char path[1024][180];

static uint64_t mix(uint64_t h, uint64_t x)
{
    h ^= x + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    h *= 0xff51afd7ed558ccdull;
    return h ^ (h >> 33);
}

static int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

/* Field-wise hashes (cheaper than paxos_server_hash, which formats integers). */
static uint64_t val_h(PaxosValue v) { return (uint64_t)vidx(v); }

static uint64_t server_h(const PaxosServer *s)
{
    const PaxosServerAttribute *a = &s->attribute;
    const PaxosProposer *p = &a->proposer;
    uint64_t h = mix(0x1234, (uint64_t)a->me);
    h = mix(h, (uint64_t)a->n_p);
    h = mix(h, (uint64_t)a->n_a);
    h = mix(h, val_h(a->v_a) | val_h(a->agreed_value) << 4 | val_h(p->value) << 8 | val_h(p->initial_value) << 12 |
                   (uint64_t)p->phase << 16 | (uint64_t)(a->timeout != NULL) << 20);
    h = mix(h, (uint64_t)p->n);
    h = mix(h, (uint64_t)p->n_a_max);
    h = mix(h, (uint64_t)p->success_count);
    h = mix(h, (uint64_t)p->response_count);
    h = mix(h, (uint64_t)p->session_id);
    uint64_t bits = p->responses_count;
    for (size_t i = 0; i < p->responses_count; i++) bits = bits << 1 | p->responses[i];
    return mix(h, bits);
}

static uint64_t msg_h(const PaxosMessage *m)
{
    uint64_t h = mix(0x4321, (uint64_t)m->kind | (uint64_t)node_of(m->from) << 8 | (uint64_t)node_of(m->to) << 16);
    h = mix(h, (uint64_t)m->session_id);
    switch (m->kind) {
    case PAXOS_PROPOSE_REQUEST: h = mix(h, (uint64_t)m->data.propose_request.n); break;
    case PAXOS_PROPOSE_RESPONSE:
        h = mix(h, (uint64_t)m->data.propose_response.ok | val_h(m->data.propose_response.v_a) << 4);
        h = mix(h, (uint64_t)m->data.propose_response.n_p);
        h = mix(h, (uint64_t)m->data.propose_response.n_a);
        break;
    case PAXOS_ACCEPT_REQUEST:
        h = mix(h, (uint64_t)m->data.accept_request.n);
        h = mix(h, val_h(m->data.accept_request.value));
        break;
    case PAXOS_ACCEPT_RESPONSE:
        h = mix(h, (uint64_t)m->data.accept_response.ok);
        h = mix(h, (uint64_t)m->data.accept_response.n_p);
        break;
    case PAXOS_DECIDE_REQUEST: h = mix(h, val_h(m->data.decide_request.value)); break;
    default: break;
    }
    return h;
}

static uint64_t fingerprint(const World *w, Budget b)
{
    uint64_t h = 1469598103934665603ull;
    for (int k = 0; k < NN; k++) h = mix(h, server_h(&w->node[k]));
    uint64_t mh[MAXPOOL];
    for (size_t i = 0; i < w->npool; i++) mh[i] = msg_h(&w->pool[i]);
    qsort(mh, w->npool, sizeof mh[0], cmp_u64);
    h = mix(h, 0x5000 + w->npool);
    for (size_t i = 0; i < w->npool; i++) h = mix(h, mh[i]);
    uint64_t ah[MAXACC];
    for (size_t i = 0; i < w->nacc; i++)
        ah[i] = mix(mix(0x77, (uint64_t)w->acc[i].n), (uint64_t)(w->acc[i].v * 16 + (int)w->acc[i].mask));
    qsort(ah, w->nacc, sizeof ah[0], cmp_u64);
    h = mix(h, 0x6000 + w->nacc);
    for (size_t i = 0; i < w->nacc; i++) h = mix(h, ah[i]);
    h = mix(h, w->chosen | (w->proposed << 8));
    h = mix(h, (uint64_t)b.timers | (uint64_t)b.dups << 8 | (uint64_t)b.drops << 16 | (uint64_t)b.cmds << 24);
    return h ? h : 1;
}

/*
 * Reduction: a pending Promise/Accepted reply that its proposer ignores now
 * (other session, phase already past, or that acceptor already counted in the
 * current phase) is ignored in every future state too: session ids only grow,
 * phases inside a session only move forward, and the response bits are only
 * reset on a phase change.  Delivering, duplicating or dropping it changes
 * nothing, so it is removed.  Each removal is cross-checked against the real
 * handler (same node fingerprint, no outbox), so a wrong guess aborts the run.
 */
static long gc_removed;
static int ignored_reply(const World *w, const PaxosMessage *m)
{
    if (m->kind != PAXOS_PROPOSE_RESPONSE && m->kind != PAXOS_ACCEPT_RESPONSE) return 0;
    const PaxosProposer *p = &w->node[node_of(m->to)].attribute.proposer;
    PaxosPhase expected = m->kind == PAXOS_PROPOSE_RESPONSE ? PAXOS_PHASE_PROPOSE : PAXOS_PHASE_ACCEPT;
    if (p->phase != expected || p->session_id != m->session_id) return 1;
    int a = node_of(m->from);
    return a >= 0 && (size_t)a < p->responses_count && p->responses[a];
}

static void gc_pool(World *w)
{
    for (size_t i = 0; i < w->npool;) {
        if (!ignored_reply(w, &w->pool[i])) {
            i++;
            continue;
        }
        int k = node_of(w->pool[i].to);
        PaxosSuccessors out;
        if (paxos_message_handler(&w->node[k], &w->pool[i], &out) != PAXOS_OK || out.count != 1 ||
            out.nodes[0].response.count != 0 || server_h(&out.nodes[0]) != server_h(&w->node[k])) {
            printf("internal error: reduction removed a message that is not ignored\n");
            exit(4);
        }
        paxos_successors_free(&out);
        pool_remove(w, i);
        gc_removed++;
    }
}

static int visit(uint64_t fp)
{
    size_t i = fp & table_mask;
    while (table[i]) {
        if (table[i] == fp) return 0;
        i = (i + 1) & table_mask;
    }
    table[i] = fp;
    table_used++;
    return 1;
}

static void dfs(World *w, Budget b, int depth);

static int use_gc = 1;
static void child(World *c, Budget b, int depth)
{
    transitions++;
    if (use_gc && !c->violation[0]) gc_pool(c);
    if (c->violation[0]) {
        printf("VIOLATION: %s\nschedule:\n", c->violation);
        for (int i = 0; i <= depth; i++) printf("  %3d %s\n", i + 1, path[i]);
        printf("state after the last step:\n");
        print_world(c);
        exit(1);
    }
    if (c->overflow) {
        overflows++;
        return;
    }
    dfs(c, b, depth + 1);
}

static void dfs(World *w, Budget b, int depth)
{
    if (incomplete) return;
    if (!visit(fingerprint(w, b))) return;
    states++;
    if (depth > max_depth) max_depth = depth;
    if (table_used > table_limit || depth >= 1000 || ((states & 4095) == 0 && clock() > deadline)) {
        incomplete = 1;
        return;
    }
    World *c = malloc(sizeof *c);
    if (!c) {
        printf("out of memory\n");
        exit(2);
    }
    for (size_t i = 0; i < w->npool; i++) {
        uint64_t hi = msg_h(&w->pool[i]);
        int seen = 0;
        for (size_t j = 0; j < i && !seen; j++) seen = msg_h(&w->pool[j]) == hi;
        if (seen) continue; /* identical copy already explored */
        int self = is_self(&w->pool[i]);
        char desc[160];
        fmt_msg(desc, sizeof desc, &w->pool[i]);
        for (int mode = 0; mode < 3; mode++) {
            Budget nb = b;
            if (mode == 1 && (self || b.dups == 0)) continue;
            if (mode == 2 && (self || b.drops == 0)) continue;
            if (mode == 1) nb.dups--;
            if (mode == 2) nb.drops--;
            if (mode == 2) {
                world_clone(w, c);
                snprintf(path[depth], sizeof path[depth], "drop %s", desc);
                step_drop(c, i);
                child(c, nb, depth);
                world_free(c);
                continue;
            }
            for (int choice = 0; choice < 2; choice++) {
                world_clone(w, c);
                snprintf(path[depth], sizeof path[depth], "%s %s%s", mode ? "deliver+dup" : "deliver", desc,
                         choice ? " (pick non-advancing successor)" : "");
                step_deliver(c, i, mode == 1, choice);
                size_t ns = c->last_successors;
                child(c, nb, depth);
                world_free(c);
                if (ns < 2) break;
            }
        }
    }
    if (b.timers > 0) {
        for (int k = 0; k < NN; k++) {
            if (w->node[k].attribute.proposer.initial_value.kind == PAXOS_VALUE_NIL) continue;
            Budget nb = b;
            nb.timers--;
            world_clone(w, c);
            snprintf(path[depth], sizeof path[depth], "timer s%d", k + 1);
            step_timer(c, k, 0);
            child(c, nb, depth);
            world_free(c);
        }
    }
    if (b.cmds > 0) {
        for (int k = 0; k < NN; k++) {
            for (int v = 1; v <= 2; v++) {
                Budget nb = b;
                nb.cmds--;
                world_clone(w, c);
                snprintf(path[depth], sizeof path[depth], "command s%d propose %s", k + 1, VNAME[v]);
                step_command(c, k, v);
                child(c, nb, depth);
                world_free(c);
            }
        }
    }
    free(c);
}

int main(int argc, char **argv)
{
    if (argc < 6) {
        printf("usage: %s INIT T D X C [log2_table]\n", argv[0]);
        return 2;
    }
    int init[NN];
    for (int k = 0; k < NN; k++) init[k] = argv[1][k] - '0';
    Budget b = {atoi(argv[2]), atoi(argv[3]), atoi(argv[4]), atoi(argv[5])};
    int lg = argc > 6 ? atoi(argv[6]) : 24;
    long secs = argc > 7 ? atol(argv[7]) : 240;
    deadline = clock() + (clock_t)secs * CLOCKS_PER_SEC;
    use_gc = argc > 8 ? atoi(argv[8]) : 1;
    size_t size = (size_t)1 << lg;
    table = calloc(size, sizeof *table);
    if (!table) return 2;
    table_mask = size - 1;
    table_limit = size / 10 * 7;
    World *w = malloc(sizeof *w);
    world_init(w, init);
    dfs(w, b, 0);
    world_free(w);
    free(w);
    free(table);
    printf("init s1=%s s2=%s s3=%s timers<=%d dups<=%d drops<=%d commands<=%d\n", VNAME[init[0]],
           VNAME[init[1]], VNAME[init[2]], b.timers, b.dups, b.drops, b.cmds);
    printf("distinct states=%ld transitions=%ld max depth=%d pool overflows=%ld ignored replies removed=%ld (reduction %s)\n",
           states, transitions, max_depth, overflows, gc_removed, use_gc ? "on" : "off");
    if (incomplete) {
        printf("RESULT: INCOMPLETE (state table or CPU-time limit reached); no violation in the explored part\n");
        return 3;
    }
    printf("RESULT: exhaustive within the bounds; no violation of Q1, Q2a, Q2b, Q3, Q4, Q5a, Q5b\n");
    return 0;
}
