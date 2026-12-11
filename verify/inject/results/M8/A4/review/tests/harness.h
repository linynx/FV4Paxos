/*
 * Test harness: a simulated scheduler for three Paxos nodes, as described in
 * REVIEW_BRIEF.md. It owns the message pool, applies one atomic step at a time,
 * lets the test choose which successor to keep, and records a history of
 * acceptances so that the properties Q2a..Q6 can be checked as the run goes.
 *
 * Exit-code convention used by every test in this directory:
 *   0  the property / assertion checked by the test held
 *   1  the test demonstrated a property violation
 *   2  harness error or scenario precondition not met
 */
#ifndef HARNESS_H
#define HARNESS_H

#include "paxos.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define NN 3
#define POOL_MAX 8192
#define HIST_MAX 65536
#define PROPOSED_MAX 4096

static PaxosAddress PEERS[NN];
static PaxosValue V1, V2, VNIL;

static void h_init_globals(void)
{
    PEERS[0] = paxos_text("s1");
    PEERS[1] = paxos_text("s2");
    PEERS[2] = paxos_text("s3");
    V1 = paxos_string(paxos_text("v1"));
    V2 = paxos_string(paxos_text("v2"));
    VNIL = paxos_nil();
    alarm(540); /* hard stop well under ten minutes */
}

static const char *vname(PaxosValue v)
{
    if (v.kind == PAXOS_VALUE_NIL) return "nil";
    if (paxos_value_equals(v, V1)) return "v1";
    if (paxos_value_equals(v, V2)) return "v2";
    return "?";
}

static const char *kname(PaxosMessageKind k)
{
    switch (k) {
    case PAXOS_PROPOSE_REQUEST: return "PREPARE";
    case PAXOS_PROPOSE_RESPONSE: return "PROMISE";
    case PAXOS_ACCEPT_REQUEST: return "ACCEPT";
    case PAXOS_ACCEPT_RESPONSE: return "ACCEPTED";
    case PAXOS_DECIDE_REQUEST: return "DECIDE";
    case PAXOS_DECIDE_RESPONSE: return "DECIDE_RESP";
    default: return "UNKNOWN";
    }
}

static int addr_idx(PaxosAddress a)
{
    for (int i = 0; i < NN; i++) {
        if (a.length == PEERS[i].length && memcmp(a.data, PEERS[i].data, a.length) == 0) return i;
    }
    return -1;
}

enum { P_Q2A, P_Q2B, P_Q3, P_Q4, P_Q5A, P_Q5B, P_Q5B_CURRENT, P_Q6, P_PANIC, P_COUNT };
static const char *PNAME[P_COUNT] = {
    "Q2a", "Q2b", "Q3", "Q4", "Q5a", "Q5b(history)", "Q5b(current-state reading)", "Q6", "PANIC"
};

typedef struct { int acc; PaxosInt n; PaxosValue v; } Acc;

typedef struct {
    PaxosServer node[NN];
    PaxosMessage pool[POOL_MAX];
    size_t pool_count;
    Acc hist[HIST_MAX];
    size_t hist_count;
    PaxosValue proposed[PROPOSED_MAX];
    size_t proposed_count;
    int verbose;
    long steps;
    bool viol[P_COUNT];
    char why[P_COUNT][256];
} World;

static void h_die(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stdout, "HARNESS ERROR: ");
    vfprintf(stdout, fmt, ap);
    fprintf(stdout, "\n");
    va_end(ap);
    exit(2);
}

static void flag(World *w, int p, const char *fmt, ...)
{
    if (w->viol[p]) return;
    w->viol[p] = true;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(w->why[p], sizeof(w->why[p]), fmt, ap);
    va_end(ap);
    if (w->verbose) printf("    !! %s violated at step %ld: %s\n", PNAME[p], w->steps, w->why[p]);
}

static void add_proposed(World *w, PaxosValue v)
{
    if (v.kind == PAXOS_VALUE_NIL) return;
    for (size_t i = 0; i < w->proposed_count; i++)
        if (paxos_value_equals(w->proposed[i], v)) return;
    if (w->proposed_count >= PROPOSED_MAX) h_die("proposed overflow");
    w->proposed[w->proposed_count++] = v;
}

static bool was_proposed(const World *w, PaxosValue v)
{
    if (v.kind == PAXOS_VALUE_NIL) return false;
    for (size_t i = 0; i < w->proposed_count; i++)
        if (paxos_value_equals(w->proposed[i], v)) return true;
    return false;
}

/* number of distinct acceptors that have (ever) accepted (n, v) via AcceptRequest */
static int accepted_count(const World *w, PaxosInt n, PaxosValue v)
{
    bool seen[NN] = {0};
    int c = 0;
    for (size_t i = 0; i < w->hist_count; i++) {
        const Acc *h = &w->hist[i];
        if (h->n == n && paxos_value_equals(h->v, v) && !seen[h->acc]) {
            seen[h->acc] = true;
            c++;
        }
    }
    return c;
}

/* returns true if v is chosen at some n; *at receives the first such n */
static bool value_chosen_at(const World *w, PaxosValue v, PaxosInt *at)
{
    for (size_t i = 0; i < w->hist_count; i++)
        if (paxos_value_equals(w->hist[i].v, v) && accepted_count(w, w->hist[i].n, v) >= NN / 2 + 1) {
            if (at) *at = w->hist[i].n;
            return true;
        }
    return false;
}

static bool value_chosen(const World *w, PaxosValue v)
{
    return value_chosen_at(w, v, NULL);
}

static World *world_new(PaxosValue init0, PaxosValue init1, PaxosValue init2, int verbose)
{
    World *w = calloc(1, sizeof(*w));
    if (!w) h_die("calloc");
    PaxosValue init[NN] = {init0, init1, init2};
    for (int i = 0; i < NN; i++) {
        if (paxos_new_server(&w->node[i], PEERS, NN, i, init[i]) != PAXOS_OK) h_die("new_server");
        add_proposed(w, init[i]);
    }
    w->verbose = verbose;
    return w;
}

static void world_free(World *w)
{
    for (int i = 0; i < NN; i++) paxos_server_free(&w->node[i]);
    free(w);
}

static void print_state(const World *w, const char *label)
{
    printf("  state %s:\n", label);
    for (int i = 0; i < NN; i++) {
        const PaxosServerAttribute *a = &w->node[i].attribute;
        const PaxosProposer *p = &a->proposer;
        printf("    s%d: n_p=%" PRId64 " n_a=%" PRId64 " v_a=%s agreed=%s | proposer n=%" PRId64
               " phase=%s sess=%" PRId64 " value=%s succ=%" PRId64 " resp=%" PRId64 " init=%s\n",
               i + 1, a->n_p, a->n_a, vname(a->v_a), vname(a->agreed_value), p->n,
               paxos_phase_name(p->phase)[0] ? paxos_phase_name(p->phase) : "none", p->session_id,
               vname(p->value), p->success_count, p->response_count, vname(p->initial_value));
    }
    printf("    pool: %zu messages\n", w->pool_count);
}

static void describe_msg(const PaxosMessage *m, char *buf, size_t len)
{
    int f = addr_idx(m->from) + 1, t = addr_idx(m->to) + 1;
    switch (m->kind) {
    case PAXOS_PROPOSE_REQUEST:
        snprintf(buf, len, "PREPARE(n=%" PRId64 ") s%d->s%d sess=%" PRId64, m->data.propose_request.n, f, t, m->session_id);
        break;
    case PAXOS_PROPOSE_RESPONSE:
        snprintf(buf, len, "PROMISE(ok=%d n_p=%" PRId64 " n_a=%" PRId64 " v_a=%s) s%d->s%d sess=%" PRId64,
                 m->data.propose_response.ok, m->data.propose_response.n_p, m->data.propose_response.n_a,
                 vname(m->data.propose_response.v_a), f, t, m->session_id);
        break;
    case PAXOS_ACCEPT_REQUEST:
        snprintf(buf, len, "ACCEPT(n=%" PRId64 ", %s) s%d->s%d sess=%" PRId64, m->data.accept_request.n,
                 vname(m->data.accept_request.value), f, t, m->session_id);
        break;
    case PAXOS_ACCEPT_RESPONSE:
        snprintf(buf, len, "ACCEPTED(ok=%d n_p=%" PRId64 ") s%d->s%d sess=%" PRId64, m->data.accept_response.ok,
                 m->data.accept_response.n_p, f, t, m->session_id);
        break;
    case PAXOS_DECIDE_REQUEST:
        snprintf(buf, len, "DECIDE(%s) s%d->s%d sess=%" PRId64, vname(m->data.decide_request.value), f, t, m->session_id);
        break;
    default:
        snprintf(buf, len, "%s s%d->s%d", kname(m->kind), f, t);
    }
}

static void check_global(World *w)
{
    PaxosInt n1 = 0, n2 = 0;
    if (value_chosen_at(w, V1, &n1) && value_chosen_at(w, V2, &n2))
        flag(w, P_Q2A, "both values chosen: v1 accepted by a majority at n=%" PRId64 ", v2 at n=%" PRId64 "%s", n1, n2,
             n1 == n2 ? " (same proposal number)" : "");
    PaxosValue first = VNIL;
    int first_i = -1;
    for (int i = 0; i < NN; i++) {
        PaxosValue a = w->node[i].attribute.agreed_value;
        if (a.kind == PAXOS_VALUE_NIL) continue;
        if (first_i < 0) { first = a; first_i = i; }
        else if (!paxos_value_equals(first, a))
            flag(w, P_Q2B, "s%d agreed=%s but s%d agreed=%s", first_i + 1, vname(first), i + 1, vname(a));
    }
}

/* Move every message from node i's outbox into the pool; check Q5b at emission. */
static void drain_outbox(World *w, int i)
{
    PaxosMessageList out = paxos_handler_response(&w->node[i]);
    for (size_t k = 0; k < out.count; k++) {
        const PaxosMessage *m = &out.items[k];
        /* a broadcast puts NN consecutive copies in the outbox; check the first */
        if (m->kind == PAXOS_DECIDE_REQUEST && k % NN == 0) {
            PaxosInt b = w->node[i].attribute.proposer.n;
            PaxosValue v = m->data.decide_request.value;
            if (accepted_count(w, b, v) < NN / 2 + 1)
                flag(w, P_Q5B, "s%d sent DECIDE(%s) in round b=%" PRId64 " but only %d acceptors ever accepted (b,%s)",
                     i + 1, vname(v), b, accepted_count(w, b, v), vname(v));
            int cur = 0;
            for (int j = 0; j < NN; j++)
                if (w->node[j].attribute.n_a == b && paxos_value_equals(w->node[j].attribute.v_a, v)) cur++;
            if (cur < NN / 2 + 1)
                flag(w, P_Q5B_CURRENT, "s%d sent DECIDE(%s) in round b=%" PRId64 " while only %d acceptor(s) currently hold (b,%s)",
                     i + 1, vname(v), b, cur, vname(v));
            if (w->verbose) printf("    s%d emits DECIDE(%s) for round n=%" PRId64 "\n", i + 1, vname(v), b);
        }
        if (w->pool_count >= POOL_MAX) h_die("pool overflow");
        w->pool[w->pool_count++] = *m;
    }
    paxos_message_list_free(&out);
}

/* Replace node i by `next` (taking ownership), checking Q3/Q4/Q5a on learning. */
static void replace_node(World *w, int i, PaxosServer *next)
{
    PaxosValue old = w->node[i].attribute.agreed_value;
    PaxosValue nw = next->attribute.agreed_value;
    if (old.kind != PAXOS_VALUE_NIL && !paxos_value_equals(old, nw))
        flag(w, P_Q4, "s%d agreed_value changed from %s to %s", i + 1, vname(old), vname(nw));
    if (nw.kind != PAXOS_VALUE_NIL && !paxos_value_equals(old, nw)) {
        if (!value_chosen(w, nw))
            flag(w, P_Q5A, "s%d learned %s before %s was chosen", i + 1, vname(nw), vname(nw));
        if (!was_proposed(w, nw))
            flag(w, P_Q3, "s%d learned %s which was never proposed", i + 1, vname(nw));
        if (w->verbose) printf("    s%d learns %s\n", i + 1, vname(nw));
    }
    paxos_server_free(&w->node[i]);
    w->node[i] = *next;
}

static void remove_at(World *w, size_t k)
{
    memmove(&w->pool[k], &w->pool[k + 1], (w->pool_count - k - 1) * sizeof(w->pool[0]));
    w->pool_count--;
}

/* Deliver pool[k]. keep=true duplicates (keeps a copy). pick selects the successor
 * (clamped to the last one). Returns the number of successors offered, -1 on panic. */
static int deliver_at(World *w, size_t k, bool keep, int pick)
{
    PaxosMessage m = w->pool[k];
    int src = addr_idx(m.from), dst = addr_idx(m.to);
    if (dst < 0 || src < 0) h_die("bad address in pool");
    if (keep && src == dst) h_die("self messages may not be duplicated");
    if (!keep) remove_at(w, k);
    w->steps++;
    if (w->verbose) {
        char d[200];
        describe_msg(&m, d, sizeof d);
        printf("  [%ld] deliver %s%s\n", w->steps, d, keep ? " (dup kept)" : "");
    }
    PaxosSuccessors s;
    PaxosStatus st = paxos_message_handler(&w->node[dst], &m, &s);
    if (st != PAXOS_OK) {
        flag(w, P_PANIC, "handler status %d on %s", st, kname(m.kind));
        return -1;
    }
    int count = (int)s.count;
    if (count == 0) return 0;
    if (pick < 0 || pick >= count) pick = count - 1;
    if (w->verbose && count > 1) printf("    handler offered %d successors; picking #%d (%s)\n", count, pick,
                                        s.nodes[pick].response.count ? "advance" : "stay/wait");
    PaxosServer chosen = s.nodes[pick];
    for (int j = 0; j < count; j++)
        if (j != pick) paxos_server_free(&s.nodes[j]);
    if (m.kind == PAXOS_ACCEPT_REQUEST && chosen.response.count == 1 &&
        chosen.response.items[0].kind == PAXOS_ACCEPT_RESPONSE && chosen.response.items[0].data.accept_response.ok) {
        if (w->hist_count >= HIST_MAX) h_die("hist overflow");
        PaxosValue v = m.data.accept_request.value;
        w->hist[w->hist_count++] = (Acc){dst, m.data.accept_request.n, v};
        if (!was_proposed(w, v))
            flag(w, P_Q3, "s%d accepted %s which was never proposed (or is nil)", dst + 1, vname(v));
        if (w->verbose) printf("    s%d accepted (n=%" PRId64 ", %s)\n", dst + 1, m.data.accept_request.n, vname(v));
    }
    replace_node(w, dst, &chosen);
    drain_outbox(w, dst);
    check_global(w);
    return count;
}

static long find_msg(const World *w, PaxosMessageKind kind, int from, int to, PaxosInt sess)
{
    for (size_t k = 0; k < w->pool_count; k++) {
        const PaxosMessage *m = &w->pool[k];
        if (m->kind == kind && (from < 0 || addr_idx(m->from) == from) && (to < 0 || addr_idx(m->to) == to) &&
            (sess < 0 || m->session_id == sess))
            return (long)k;
    }
    return -1;
}

/* from/to are 0-based node indices (s1 = 0); -1 = any. sess -1 = any. */
static int deliver_s(World *w, PaxosMessageKind kind, int from, int to, PaxosInt sess, int pick)
{
    long k = find_msg(w, kind, from, to, sess);
    if (k < 0) h_die("no pending %s s%d->s%d sess=%" PRId64, kname(kind), from + 1, to + 1, sess);
    return deliver_at(w, (size_t)k, false, pick);
}

static int deliver(World *w, PaxosMessageKind kind, int from, int to, int pick)
{
    return deliver_s(w, kind, from, to, -1, pick);
}

static void drop_s(World *w, PaxosMessageKind kind, int from, int to, PaxosInt sess)
{
    long k = find_msg(w, kind, from, to, sess);
    if (k < 0) h_die("no pending %s s%d->s%d to drop", kname(kind), from + 1, to + 1);
    if (addr_idx(w->pool[k].from) == addr_idx(w->pool[k].to)) h_die("self messages may not be dropped");
    if (w->verbose) {
        char d[200];
        describe_msg(&w->pool[k], d, sizeof d);
        printf("  [-] drop %s\n", d);
    }
    remove_at(w, (size_t)k);
}

/* Drop every pending message sent to or from node x (never self messages of x). */
static void drop_all_involving(World *w, int x)
{
    for (size_t k = 0; k < w->pool_count;) {
        int f = addr_idx(w->pool[k].from), t = addr_idx(w->pool[k].to);
        if ((f == x || t == x) && f != t) remove_at(w, k);
        else k++;
    }
}

static void fire_timer(World *w, int i)
{
    w->steps++;
    if (w->verbose) printf("  [%ld] timer s%d\n", w->steps, i + 1);
    PaxosSuccessors s;
    PaxosStatus st = paxos_trigger_timer(&w->node[i], &s);
    if (st != PAXOS_OK) {
        flag(w, P_PANIC, "timer status %d", st);
        return;
    }
    if (s.count == 0) {
        flag(w, P_Q6, "timer of s%d returned no successor (is_nil=%d)", i + 1, s.is_nil);
        return;
    }
    replace_node(w, i, &s.nodes[0]);
    drain_outbox(w, i);
    check_global(w);
}

static void send_command(World *w, int i, PaxosValue v)
{
    w->steps++;
    if (w->verbose) printf("  [%ld] command s%d propose %s\n", w->steps, i + 1, vname(v));
    add_proposed(w, v);
    PaxosCommand c = {.kind = PAXOS_PROPOSE_COMMAND, .value = v};
    PaxosMessageList out;
    PaxosStatus st = paxos_send_command(&w->node[i], &c, &out);
    if (st != PAXOS_OK) {
        flag(w, P_PANIC, "send_command status %d", st);
        return;
    }
    for (size_t k = 0; k < out.count; k++) {
        if (w->pool_count >= POOL_MAX) h_die("pool overflow");
        w->pool[w->pool_count++] = out.items[k];
    }
    paxos_message_list_free(&out);
    check_global(w);
}

/* Deliver every pending message (oldest first) until the pool is empty, always
 * picking successor `pick`. Bounded to avoid unbounded runs. */
static void deliver_all(World *w, int pick, long bound)
{
    while (w->pool_count > 0 && bound-- > 0) deliver_at(w, 0, false, pick);
}

static int learned_count(const World *w)
{
    int c = 0;
    for (int i = 0; i < NN; i++)
        if (w->node[i].attribute.agreed_value.kind != PAXOS_VALUE_NIL) c++;
    return c;
}

static bool any_violation(const World *w)
{
    for (int p = 0; p < P_COUNT; p++)
        if (w->viol[p]) return true;
    return false;
}

static void print_violations(const World *w)
{
    for (int p = 0; p < P_COUNT; p++)
        if (w->viol[p]) printf("  VIOLATION %s: %s\n", PNAME[p], w->why[p]);
}

#endif
