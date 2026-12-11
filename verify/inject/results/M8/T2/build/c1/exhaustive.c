/*
 * Bounded exhaustive search (explicit-state DFS with hash compaction) over
 * every interleaving the scheduler of the brief can produce, under budgets
 * for timer firings, duplications, drops and commands.  Checks the same
 * properties as explore.c in every reached state.
 *
 * usage: exhaustive I1 I2 I3 TIMERS DUPS DROPS CMDS [MAXSTATES] [DEPTH]
 *   I1..I3 : initial values (0 nil, 1 v1, 2 v2)
 *   TIMERS : total timer firings allowed (any node)
 *   DUPS   : total duplicating deliveries allowed
 *   DROPS  : total drops allowed
 *   CMDS   : total commands allowed (each command may propose v1 or v2)
 *   DEPTH  : optional bound on the number of scheduler steps; the search is
 *            complete for all executions of at most DEPTH steps
 * exit 0 = no violation in the explored space, 1 = violation, 4 = state cap hit
 */
#include "harness.h"

typedef struct {
    Sys sys;
    int timers, dups, drops, cmds;
} St;

/* ---------------- canonical key ---------------- */

typedef struct { unsigned char b[2048]; size_t n; } Buf;
static void put(Buf *b, const void *p, size_t n)
{
    if (b->n + n > sizeof(b->b)) { fprintf(stderr, "key overflow\n"); exit(2); }
    memcpy(b->b + b->n, p, n);
    b->n += n;
}
static void put64(Buf *b, int64_t v) { put(b, &v, sizeof(v)); }
static void put8(Buf *b, int v) { unsigned char c = (unsigned char)v; put(b, &c, 1); }

typedef struct { unsigned char e[40]; } MsgKey;
static void msg_key(const PaxosMessage *m, MsgKey *k)
{
    memset(k, 0, sizeof(*k));
    unsigned char *p = k->e;
    p[0] = (unsigned char)m->kind;
    p[1] = (unsigned char)node_of(m->from);
    p[2] = (unsigned char)node_of(m->to);
    int64_t a = m->session_id, b = 0, c = 0;
    int ok = 0, v = 0;
    switch (m->kind) {
    case PAXOS_PROPOSE_REQUEST: b = m->data.propose_request.n; break;
    case PAXOS_PROPOSE_RESPONSE:
        ok = m->data.propose_response.ok; b = m->data.propose_response.n_p;
        c = m->data.propose_response.n_a; v = vid_of(m->data.propose_response.v_a); break;
    case PAXOS_ACCEPT_REQUEST: b = m->data.accept_request.n; v = vid_of(m->data.accept_request.value); break;
    case PAXOS_ACCEPT_RESPONSE: ok = m->data.accept_response.ok; b = m->data.accept_response.n_p; break;
    case PAXOS_DECIDE_REQUEST: v = vid_of(m->data.decide_request.value); break;
    default: break;
    }
    p[3] = (unsigned char)ok;
    p[4] = (unsigned char)v;
    memcpy(p + 8, &a, 8);
    memcpy(p + 16, &b, 8);
    memcpy(p + 24, &c, 8);
}
static int cmp_msgkey(const void *x, const void *y) { return memcmp(x, y, sizeof(MsgKey)); }
static int cmp_acc(const void *x, const void *y)
{
    const AccRec *a = x, *b = y;
    if (a->node != b->node) return a->node - b->node;
    if (a->n != b->n) return a->n < b->n ? -1 : 1;
    return a->v - b->v;
}

static uint64_t state_key(const St *st)
{
    Buf b = {.n = 0};
    const Sys *s = &st->sys;
    for (int i = 0; i < NN; ++i) {
        const PaxosServerAttribute *a = &s->node[i].attribute;
        const PaxosProposer *p = &a->proposer;
        put64(&b, a->n_p); put64(&b, a->n_a); put8(&b, vid_of(a->v_a)); put8(&b, vid_of(a->agreed_value));
        put64(&b, p->n); put8(&b, (int)p->phase); put64(&b, p->n_a_max); put8(&b, vid_of(p->value));
        put64(&b, p->success_count); put64(&b, p->response_count);
        for (size_t k = 0; k < p->responses_count; ++k) put8(&b, p->responses[k]);
        put64(&b, p->session_id); put8(&b, vid_of(p->initial_value));
        put8(&b, s->learned[i]);
    }
    /* pool as a sorted multiset */
    MsgKey mk[256];
    if (s->pool.n > 256) { fprintf(stderr, "pool too large\n"); exit(2); }
    for (size_t i = 0; i < s->pool.n; ++i) msg_key(&s->pool.m[i], &mk[i]);
    qsort(mk, s->pool.n, sizeof(MsgKey), cmp_msgkey);
    put64(&b, (int64_t)s->pool.n);
    for (size_t i = 0; i < s->pool.n; ++i) put(&b, &mk[i], sizeof(MsgKey));
    /* ghost: accepted set (dedup) */
    AccRec acc[512];
    size_t na = s->nacc < 512 ? s->nacc : 512;
    memcpy(acc, s->acc, na * sizeof(AccRec));
    qsort(acc, na, sizeof(AccRec), cmp_acc);
    for (size_t i = 0; i < na; ++i) {
        if (i && cmp_acc(&acc[i], &acc[i - 1]) == 0) continue;
        put8(&b, acc[i].node); put64(&b, acc[i].n); put8(&b, acc[i].v);
    }
    put8(&b, (int)s->proposed_mask);
    put8(&b, st->timers); put8(&b, st->dups); put8(&b, st->drops); put8(&b, st->cmds);
    /* FNV-1a 64 */
    uint64_t h = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < b.n; ++i) { h ^= b.b[i]; h *= UINT64_C(1099511628211); }
    return h ? h : 1;
}

/* ---------------- visited set ---------------- */
static uint64_t *table;
static unsigned short *table_depth;
static size_t table_cap, table_n, max_states;
static int depth_bound = 1000;
/* Returns true if the state must be (re)explored: unseen, or now reached at a
   smaller depth than before (so that the search is complete up to depth_bound). */
static bool visit_at(uint64_t h, int depth)
{
    size_t i = (size_t)(h & (table_cap - 1));
    while (table[i]) {
        if (table[i] == h) {
            if (depth < table_depth[i]) { table_depth[i] = (unsigned short)depth; return true; }
            return false;
        }
        i = (i + 1) & (table_cap - 1);
    }
    table[i] = h;
    table_depth[i] = (unsigned short)depth;
    table_n++;
    return true;
}

/* ---------------- clone ---------------- */
static void st_clone(St *dst, const St *src)
{
    *dst = *src;
    Sys *d = &dst->sys;
    const Sys *s = &src->sys;
    for (int i = 0; i < NN; ++i) {
        if (paxos_server_copy(&s->node[i], &d->node[i]) != PAXOS_OK) { fprintf(stderr, "copy failed\n"); exit(2); }
    }
    d->pool.m = malloc((s->pool.cap ? s->pool.cap : 1) * sizeof(PaxosMessage));
    memcpy(d->pool.m, s->pool.m, s->pool.n * sizeof(PaxosMessage));
    d->acc = malloc((s->capacc ? s->capacc : 1) * sizeof(AccRec));
    if (s->nacc) memcpy(d->acc, s->acc, s->nacc * sizeof(AccRec));
    d->capacc = s->capacc ? s->capacc : 1;
    d->areq = malloc((s->capareq ? s->capareq : 1) * sizeof(AreqRec));
    if (s->nareq) memcpy(d->areq, s->areq, s->nareq * sizeof(AreqRec));
    d->capareq = s->capareq ? s->capareq : 1;
    d->log = NULL;
    d->pool.cap = s->pool.cap ? s->pool.cap : 1;
}

/* ---------------- search ---------------- */
#define MAXDEPTH 400
static char path[MAXDEPTH][96];
static long transitions, max_depth_seen, dead_states, decided_states, two_values_accepted_states;
static int violation_found, cap_hit;

static void describe(char *out, const char *what, const Sys *s, size_t idx, int choice)
{
    char buf[160];
    msg_str(&s->pool.m[idx], buf, sizeof(buf));
    snprintf(out, 96, "%s %s #%d", what, buf, choice);
}

static void report(const St *st, int depth)
{
    printf("VIOLATION %s: %s\n", st->sys.violated, st->sys.err);
    for (int i = 0; i < depth; ++i) printf("  %2d. %s\n", i + 1, path[i]);
    for (int i = 0; i < NN; ++i) print_node(&st->sys, i);
    violation_found = 1;
}

static void dfs(St *st, int depth);

static void try_child(St *child, int depth)
{
    transitions++;
    if (child->sys.failed) { report(child, depth + 1); return; }
    check_enabled(&child->sys);
    if (child->sys.failed) { report(child, depth + 1); return; }
    if (depth + 1 >= depth_bound) { (void)visit_at(state_key(child), depth + 1); return; }
    if (!visit_at(state_key(child), depth + 1)) return;
    if (table_n >= max_states) { cap_hit = 1; return; }
    dfs(child, depth + 1);
}

static void st_free(St *st) { sys_free(&st->sys); }

static void dfs(St *st, int depth)
{
    if (violation_found || cap_hit) return;
    if (depth > max_depth_seen) max_depth_seen = depth;
    if (depth >= MAXDEPTH - 1) { fprintf(stderr, "depth limit\n"); exit(2); }
    const Sys *s = &st->sys;
    if (all_learned(s)) decided_states++;
    if (s->n_two_vals_accepted) two_values_accepted_states++;
    bool any = false;

    for (size_t idx = 0; idx < s->pool.n && !violation_found && !cap_hit; ++idx) {
        /* skip identical messages already handled at an earlier index */
        MsgKey a, b2;
        msg_key(&s->pool.m[idx], &a);
        bool seen = false;
        for (size_t j = 0; j < idx; ++j) {
            msg_key(&s->pool.m[j], &b2);
            if (memcmp(&a, &b2, sizeof(a)) == 0) { seen = true; break; }
        }
        if (seen) continue;
        bool self = node_of(s->pool.m[idx].from) == node_of(s->pool.m[idx].to);
        for (int dup = 0; dup <= 1; ++dup) {
            if (dup && (self || st->dups == 0)) continue;
            for (int choice = 0; choice <= 1; ++choice) {
                St child;
                st_clone(&child, st);
                if (dup) child.dups--;
                describe(path[depth], dup ? "deliver+keep" : "deliver", s, idx, choice);
                int c = ev_deliver(&child.sys, idx, dup, choice);
                any = true;
                if (c >= 1 && choice < c) try_child(&child, depth);
                st_free(&child);
                if (c < 2) break; /* choice 1 identical to choice 0 */
            }
        }
        if (!self && st->drops > 0) {
            St child;
            st_clone(&child, st);
            child.drops--;
            describe(path[depth], "drop", s, idx, 0);
            ev_drop(&child.sys, idx);
            try_child(&child, depth);
            st_free(&child);
        }
    }
    if (st->timers > 0) {
        for (int i = 0; i < NN && !violation_found && !cap_hit; ++i) {
            St child;
            st_clone(&child, st);
            child.timers--;
            snprintf(path[depth], 96, "timer s%d", i + 1);
            ev_timer(&child.sys, i);
            any = true;
            try_child(&child, depth);
            st_free(&child);
        }
    }
    if (st->cmds > 0) {
        for (int i = 0; i < NN && !violation_found && !cap_hit; ++i) {
            for (int v = 1; v <= 2; ++v) {
                St child;
                st_clone(&child, st);
                child.cmds--;
                snprintf(path[depth], 96, "command s%d propose %s", i + 1, vname(v));
                ev_command(&child.sys, i, v);
                any = true;
                try_child(&child, depth);
                st_free(&child);
            }
        }
    }
    if (!any) dead_states++;
}

int main(int argc, char **argv)
{
    if (argc < 8) {
        fprintf(stderr, "usage: %s I1 I2 I3 TIMERS DUPS DROPS CMDS [MAXSTATES]\n", argv[0]);
        return 2;
    }
    int init[NN] = {atoi(argv[1]), atoi(argv[2]), atoi(argv[3])};
    St root;
    memset(&root, 0, sizeof(root));
    sys_init(&root.sys, init);
    root.sys.nolog = 1;
    root.timers = atoi(argv[4]);
    root.dups = atoi(argv[5]);
    root.drops = atoi(argv[6]);
    root.cmds = atoi(argv[7]);
    max_states = argc > 8 ? strtoul(argv[8], NULL, 10) : 4000000;
    depth_bound = argc > 9 ? atoi(argv[9]) : 1000;
    table_cap = 1;
    while (table_cap < max_states * 2) table_cap <<= 1;
    table = calloc(table_cap, sizeof(uint64_t));
    table_depth = calloc(table_cap, sizeof(unsigned short));
    if (!table || !table_depth) { fprintf(stderr, "no memory for table\n"); return 2; }
    visit_at(state_key(&root), 0);
    dfs(&root, 0);
    printf("exhaustive: init=(%s,%s,%s) timers=%d dups=%d drops=%d cmds=%d depth_bound=%d\n",
           vname(init[0]), vname(init[1]), vname(init[2]), root.timers, root.dups, root.drops, root.cmds,
           depth_bound);
    printf("  distinct states=%zu transitions=%ld max depth=%ld\n", table_n, transitions, max_depth_seen);
    printf("  states where all nodes decided=%ld, states where v1 and v2 were both accepted=%ld\n",
           decided_states, two_values_accepted_states);
    printf("  states with no enabled event (budget exhausted, pool empty)=%ld\n", dead_states);
    sys_free(&root.sys);
    free(table);
    free(table_depth);
    if (violation_found) return 1;
    if (cap_hit) { printf("  STATE CAP HIT (%zu): search incomplete, no violation so far\n", max_states); return 4; }
    printf("  complete: no violation of Q1 Q2a Q2b Q3 Q4 Q5a Q5b Q6 BALLOT in any execution within these bounds\n");
    return 0;
}
