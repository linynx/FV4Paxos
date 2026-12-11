/*
 * harness.h - a model of the scheduler described in REVIEW_BRIEF.md, shared by
 * every test in this directory.
 *
 * - Three nodes s1, s2, s3 (indices 0, 1, 2), values v1 and v2.
 * - A pool of pending messages. A message can be delivered (removed),
 *   delivered while a copy stays in the pool (duplication), or dropped.
 *   Duplication and dropping are refused for self-messages.
 * - Timer firing (paxos_trigger_timer) and commands (paxos_send_command).
 * - When a handler returns several successors, the caller picks one by index
 *   (choice is clamped to the last successor); the chosen successor's outbox
 *   is drained into the pool.
 *
 * Ghost state kept next to the nodes: every (acceptor, n, v) acceptance in
 * response to an AcceptRequest, and the set of proposed values. After each
 * step the harness checks Q2a, Q2b, Q3, Q4, Q5a and Q5b. Violations are
 * counted in ST and the first ones are printed with the step trace.
 */
#ifndef CASE04_HARNESS_H
#define CASE04_HARNESS_H

#include "../../input/paxos.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>

#define NN 3

static PaxosAddress PEERS[NN];
static PaxosValue V1, V2, VNIL;

static void h_init(void)
{
    PEERS[0] = paxos_text("s1");
    PEERS[1] = paxos_text("s2");
    PEERS[2] = paxos_text("s3");
    V1 = paxos_string(paxos_text("v1"));
    V2 = paxos_string(paxos_text("v2"));
    VNIL = paxos_nil();
}

static int addr_index(PaxosAddress a)
{
    for (int i = 0; i < NN; i++) {
        if (a.length == PEERS[i].length && memcmp(a.data, PEERS[i].data, a.length) == 0) {
            return i;
        }
    }
    return -1;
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
    case PAXOS_PROPOSE_REQUEST:  return "ProposeReq";
    case PAXOS_PROPOSE_RESPONSE: return "ProposeResp";
    case PAXOS_ACCEPT_REQUEST:   return "AcceptReq";
    case PAXOS_ACCEPT_RESPONSE:  return "AcceptResp";
    case PAXOS_DECIDE_REQUEST:   return "DecideReq";
    case PAXOS_DECIDE_RESPONSE:  return "DecideResp";
    default:                     return "Unknown";
    }
}

static void msg_str(const PaxosMessage *m, char *buf, size_t len)
{
    int f = addr_index(m->from) + 1, t = addr_index(m->to) + 1;
    switch (m->kind) {
    case PAXOS_PROPOSE_REQUEST:
        snprintf(buf, len, "ProposeReq s%d->s%d sess=%" PRId64 " n=%" PRId64, f, t, m->session_id,
                 m->data.propose_request.n);
        break;
    case PAXOS_PROPOSE_RESPONSE:
        snprintf(buf, len, "ProposeResp s%d->s%d sess=%" PRId64 " ok=%d n_p=%" PRId64 " n_a=%" PRId64 " v_a=%s",
                 f, t, m->session_id, m->data.propose_response.ok, m->data.propose_response.n_p,
                 m->data.propose_response.n_a, vname(m->data.propose_response.v_a));
        break;
    case PAXOS_ACCEPT_REQUEST:
        snprintf(buf, len, "AcceptReq s%d->s%d sess=%" PRId64 " n=%" PRId64 " v=%s", f, t, m->session_id,
                 m->data.accept_request.n, vname(m->data.accept_request.value));
        break;
    case PAXOS_ACCEPT_RESPONSE:
        snprintf(buf, len, "AcceptResp s%d->s%d sess=%" PRId64 " ok=%d n_p=%" PRId64, f, t, m->session_id,
                 m->data.accept_response.ok, m->data.accept_response.n_p);
        break;
    case PAXOS_DECIDE_REQUEST:
        snprintf(buf, len, "DecideReq s%d->s%d sess=%" PRId64 " v=%s", f, t, m->session_id,
                 vname(m->data.decide_request.value));
        break;
    default:
        snprintf(buf, len, "%s s%d->s%d", kname(m->kind), f, t);
        break;
    }
}

/* ------------------------------------------------------------------ trace */

#define TRACE_MAX 4000
#define TRACE_W 168
static char h_trace_buf[TRACE_MAX][TRACE_W];
static size_t h_trace_n;
static int h_verbose;

static void tracef(const char *fmt, ...)
{
    char line[TRACE_W];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (h_trace_n < TRACE_MAX) {
        memcpy(h_trace_buf[h_trace_n], line, sizeof line);
    }
    h_trace_n++;
    if (h_verbose) {
        printf("  [%zu] %s\n", h_trace_n, line);
    }
}

static void trace_dump(void)
{
    size_t n = h_trace_n < TRACE_MAX ? h_trace_n : TRACE_MAX;
    for (size_t i = 0; i < n; i++) {
        printf("    %3zu. %s\n", i + 1, h_trace_buf[i]);
    }
}

/* ------------------------------------------------------------------ stats */

typedef struct {
    unsigned long status_err;      /* PANIC / NO_MEMORY from the code */
    unsigned long q2a, q2b, q3, q4, q5a, q5b_hist;
    unsigned long q6;
    unsigned long q5b_current_short; /* informational: Q5b read on current state */
    unsigned long decides_sent, learn_events, accept_events;
    unsigned long same_n_distinct_round; /* two rounds broadcast ProposeReq with the same n */
    unsigned long same_n_distinct_value; /* ... and they carried different values */
    unsigned long cross_accepts;   /* acceptor accepted n from a round other than the one it promised n */
    unsigned long value_switch_after_majority; /* "wait" successor changed value after majority */
} Stats;
static Stats ST;
static int h_print_limit = 3;

static void violation(unsigned long *ctr, const char *prop, const char *fmt, ...)
{
    (*ctr)++;
    if (*ctr <= (unsigned long)h_print_limit) {
        char line[512];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(line, sizeof line, fmt, ap);
        va_end(ap);
        printf("VIOLATION %s: %s\n  trace:\n", prop, line);
        trace_dump();
    }
}

/* ------------------------------------------------------------------ world */

typedef struct { PaxosMessage *m; size_t n, cap; } Pool;

typedef struct { int acc; PaxosInt n; PaxosValue v; } AccEv;

typedef struct { int from; PaxosInt session, n; PaxosValue v; } RoundEv;

typedef struct { bool valid; int from; PaxosInt session, n; } Promise;

typedef struct {
    PaxosServer node[NN];
    Pool pool;
    AccEv *acc;
    size_t nacc, acccap;
    RoundEv *rounds;
    size_t nrounds, roundcap;
    Promise promise[NN];
    bool proposed_v1, proposed_v2;
} World;

static void *xrealloc(void *p, size_t n)
{
    void *q = realloc(p, n ? n : 1);
    if (q == NULL) {
        fprintf(stderr, "out of memory\n");
        abort();
    }
    return q;
}

static void pool_push(Pool *p, PaxosMessage m)
{
    if (p->n == p->cap) {
        p->cap = p->cap ? 2 * p->cap : 16;
        p->m = xrealloc(p->m, p->cap * sizeof *p->m);
    }
    p->m[p->n++] = m;
}

static void pool_remove(Pool *p, size_t i)
{
    memmove(&p->m[i], &p->m[i + 1], (p->n - i - 1) * sizeof *p->m);
    p->n--;
}

static void note_proposed(World *w, PaxosValue v)
{
    if (paxos_value_equals(v, V1)) w->proposed_v1 = true;
    if (paxos_value_equals(v, V2)) w->proposed_v2 = true;
}

static bool is_proposed(const World *w, PaxosValue v)
{
    return (paxos_value_equals(v, V1) && w->proposed_v1) || (paxos_value_equals(v, V2) && w->proposed_v2);
}

static void w_init(World *w, const PaxosValue init[NN])
{
    memset(w, 0, sizeof *w);
    for (int i = 0; i < NN; i++) {
        if (paxos_new_server(&w->node[i], PEERS, NN, i, init[i]) != PAXOS_OK) {
            fprintf(stderr, "paxos_new_server failed\n");
            abort();
        }
        note_proposed(w, init[i]);
    }
}

static void w_free(World *w)
{
    for (int i = 0; i < NN; i++) paxos_server_free(&w->node[i]);
    free(w->pool.m);
    free(w->acc);
    free(w->rounds);
    memset(w, 0, sizeof *w);
}

static void w_clone(const World *src, World *dst)
{
    *dst = *src;
    for (int i = 0; i < NN; i++) {
        if (paxos_server_copy(&src->node[i], &dst->node[i]) != PAXOS_OK) abort();
    }
    dst->pool.m = xrealloc(NULL, (src->pool.cap ? src->pool.cap : 1) * sizeof *dst->pool.m);
    memcpy(dst->pool.m, src->pool.m, src->pool.n * sizeof *dst->pool.m);
    dst->acc = xrealloc(NULL, (src->acccap ? src->acccap : 1) * sizeof *dst->acc);
    memcpy(dst->acc, src->acc, src->nacc * sizeof *dst->acc);
    dst->rounds = xrealloc(NULL, (src->roundcap ? src->roundcap : 1) * sizeof *dst->rounds);
    memcpy(dst->rounds, src->rounds, src->nrounds * sizeof *dst->rounds);
}

static unsigned acc_mask(const World *w, PaxosInt n, PaxosValue v)
{
    unsigned mask = 0;
    for (size_t k = 0; k < w->nacc; k++) {
        if (w->acc[k].n == n && paxos_value_equals(w->acc[k].v, v)) mask |= 1u << w->acc[k].acc;
    }
    return mask;
}

static int popcount3(unsigned m) { return (m & 1) + ((m >> 1) & 1) + ((m >> 2) & 1); }

static bool is_chosen(const World *w, PaxosValue v)
{
    for (size_t k = 0; k < w->nacc; k++) {
        if (paxos_value_equals(w->acc[k].v, v) && popcount3(acc_mask(w, w->acc[k].n, v)) * 2 > NN) {
            return true;
        }
    }
    return false;
}

static void check_q2a(const World *w)
{
    bool c1 = is_chosen(w, V1), c2 = is_chosen(w, V2);
    if (c1 && c2) violation(&ST.q2a, "Q2a", "both v1 and v2 are chosen");
}

static void acc_record(World *w, int acc, PaxosInt n, PaxosValue v)
{
    ST.accept_events++;
    if (v.kind == PAXOS_VALUE_NIL || !is_proposed(w, v)) {
        violation(&ST.q3, "Q3", "s%d accepted n=%" PRId64 " value %s that is nil or never proposed", acc + 1, n,
                  vname(v));
    }
    for (size_t k = 0; k < w->nacc; k++) {
        if (w->acc[k].acc == acc && w->acc[k].n == n && paxos_value_equals(w->acc[k].v, v)) return;
    }
    if (w->nacc == w->acccap) {
        w->acccap = w->acccap ? 2 * w->acccap : 8;
        w->acc = xrealloc(w->acc, w->acccap * sizeof *w->acc);
    }
    w->acc[w->nacc++] = (AccEv){acc, n, v};
    check_q2a(w);
}

static void round_record(World *w, int from, PaxosInt session, PaxosInt n, PaxosValue v)
{
    for (size_t k = 0; k < w->nrounds; k++) {
        RoundEv *r = &w->rounds[k];
        if (r->n == n && (r->from != from || r->session != session)) {
            ST.same_n_distinct_round++;
            if (!paxos_value_equals(r->v, v)) ST.same_n_distinct_value++;
            break;
        }
    }
    if (w->nrounds == w->roundcap) {
        w->roundcap = w->roundcap ? 2 * w->roundcap : 8;
        w->rounds = xrealloc(w->rounds, w->roundcap * sizeof *w->rounds);
    }
    w->rounds[w->nrounds++] = (RoundEv){from, session, n, v};
}

static void check_global(const World *w)
{
    /* Q2b: every set agreed_value is the same. Q3 for learned values and v_a. */
    PaxosValue first = VNIL;
    for (int i = 0; i < NN; i++) {
        const PaxosServerAttribute *a = &w->node[i].attribute;
        PaxosValue g = a->agreed_value;
        if (g.kind != PAXOS_VALUE_NIL) {
            if (!is_proposed(w, g)) violation(&ST.q3, "Q3", "s%d learned %s which was never proposed", i + 1, vname(g));
            if (first.kind == PAXOS_VALUE_NIL) {
                first = g;
            } else if (!paxos_value_equals(first, g)) {
                violation(&ST.q2b, "Q2b", "learned values differ (%s vs %s at s%d)", vname(first), vname(g), i + 1);
            }
        }
        if (a->n_a > 0 && (a->v_a.kind == PAXOS_VALUE_NIL || !is_proposed(w, a->v_a))) {
            violation(&ST.q3, "Q3", "s%d holds n_a=%" PRId64 " with v_a=%s", i + 1, a->n_a, vname(a->v_a));
        }
    }
}

/*
 * Install successor `choice` of `s` as the new state of node i. cause is the
 * delivered message (NULL for the timer). Returns the number of successors.
 */
static int w_apply(World *w, int i, PaxosSuccessors *s, int choice, const PaxosMessage *cause)
{
    size_t count = s->count;
    if (count == 0) {
        return 0;
    }
    size_t c = choice < 0 ? 0 : (size_t)choice;
    if (c >= count) c = count - 1;
    PaxosServer chosen = s->nodes[c];
    PaxosValue value_before_other = VNIL;
    if (count == 2) {
        value_before_other = s->nodes[c == 0 ? 1 : 0].attribute.proposer.value;
    }
    for (size_t k = 0; k < count; k++) {
        if (k != c) paxos_server_free(&s->nodes[k]);
    }
    *s = (PaxosSuccessors){0};
    (void)value_before_other;

    PaxosMessageList out = paxos_handler_response(&chosen);
    PaxosServer old = w->node[i];
    w->node[i] = chosen;
    const PaxosServerAttribute *na = &w->node[i].attribute;

    /* Ghost: promises and acceptances made by acceptor i. */
    if (cause != NULL && cause->kind == PAXOS_PROPOSE_REQUEST) {
        for (size_t k = 0; k < out.count; k++) {
            if (out.items[k].kind == PAXOS_PROPOSE_RESPONSE && out.items[k].data.propose_response.ok) {
                w->promise[i] = (Promise){true, addr_index(cause->from), cause->session_id,
                                          cause->data.propose_request.n};
            }
        }
    }
    if (cause != NULL && cause->kind == PAXOS_ACCEPT_REQUEST) {
        for (size_t k = 0; k < out.count; k++) {
            if (out.items[k].kind == PAXOS_ACCEPT_RESPONSE && out.items[k].data.accept_response.ok) {
                const Promise *p = &w->promise[i];
                if (p->valid && p->n == cause->data.accept_request.n &&
                    (p->from != addr_index(cause->from) || p->session != cause->session_id)) {
                    ST.cross_accepts++;
                }
                acc_record(w, i, cause->data.accept_request.n, cause->data.accept_request.value);
            }
        }
    }

    /* Messages the successor emits. */
    bool decide_checked = false, propose_noted = false;
    for (size_t k = 0; k < out.count; k++) {
        const PaxosMessage *m = &out.items[k];
        (void)paxos_message_hash(m); /* Q1 coverage of hash.c */
        if (m->kind == PAXOS_PROPOSE_REQUEST && !propose_noted) {
            propose_noted = true;
            round_record(w, i, m->session_id, m->data.propose_request.n, na->proposer.value);
        }
        if (m->kind == PAXOS_DECIDE_REQUEST && !decide_checked) {
            decide_checked = true;
            ST.decides_sent++;
            PaxosInt b = na->proposer.n;
            PaxosValue v = m->data.decide_request.value;
            unsigned mask = acc_mask(w, b, v);
            if (popcount3(mask) * 2 <= NN) {
                violation(&ST.q5b_hist, "Q5b", "s%d sends DecideReq(%s) in round n=%" PRId64
                          " but only mask=%u accepted (n, v)", i + 1, vname(v), b, mask);
            }
            int current = 0;
            for (int j = 0; j < NN; j++) {
                const PaxosServerAttribute *a = &w->node[j].attribute;
                if (a->n_a == b && paxos_value_equals(a->v_a, v)) current++;
            }
            if (current * 2 <= NN) {
                ST.q5b_current_short++;
                tracef("   note: when s%d sends DecideReq(%s) for n=%" PRId64 ", only %d node(s) currently hold "
                       "(n_a,v_a)=(%" PRId64 ",%s); history says acceptors mask=%u accepted it",
                       i + 1, vname(v), b, current, b, vname(v), mask);
            }
        }
        pool_push(&w->pool, *m);
    }
    paxos_message_list_free(&out);

    /* Q4 for node i. */
    PaxosValue og = old.attribute.agreed_value, ng = na->agreed_value;
    if (og.kind != PAXOS_VALUE_NIL && !paxos_value_equals(og, ng)) {
        violation(&ST.q4, "Q4", "s%d agreed_value changed from %s to %s", i + 1, vname(og), vname(ng));
    }
    /* Q5a: learning only chosen values. */
    if (cause != NULL && cause->kind == PAXOS_DECIDE_REQUEST) {
        ST.learn_events++;
        if (!is_chosen(w, cause->data.decide_request.value)) {
            violation(&ST.q5a, "Q5a", "s%d learns %s which is not chosen", i + 1, vname(cause->data.decide_request.value));
        }
    } else if (ng.kind != PAXOS_VALUE_NIL && og.kind == PAXOS_VALUE_NIL) {
        violation(&ST.q5a, "Q5a", "s%d learned %s without a DecideReq", i + 1, vname(ng));
    }
    paxos_server_free(&old);
    check_global(w);
    return (int)count;
}

static int w_timer(World *w, int i, int choice)
{
    PaxosSuccessors s;
    PaxosStatus st = paxos_trigger_timer(&w->node[i], &s);
    if (st != PAXOS_OK) {
        violation(&ST.status_err, "status", "trigger_timer(s%d) returned %d", i + 1, (int)st);
        return -1;
    }
    if (s.is_nil || s.count == 0) {
        tracef("timer s%d: no successor (is_nil=%d)", i + 1, s.is_nil);
        return 0;
    }
    int r = w_apply(w, i, &s, choice, NULL);
    const PaxosProposer *p = &w->node[i].attribute.proposer;
    tracef("timer s%d -> phase=%s n=%" PRId64 " sess=%" PRId64 " value=%s", i + 1, paxos_phase_name(p->phase), p->n,
           p->session_id, vname(p->value));
    return r;
}

static int w_command(World *w, int i, PaxosValue v)
{
    PaxosCommand cmd = {PAXOS_PROPOSE_COMMAND, v};
    PaxosMessageList out;
    PaxosValue og = w->node[i].attribute.agreed_value;
    note_proposed(w, v);
    PaxosStatus st = paxos_send_command(&w->node[i], &cmd, &out);
    if (st != PAXOS_OK) {
        violation(&ST.status_err, "status", "send_command(s%d) returned %d", i + 1, (int)st);
        return -1;
    }
    for (size_t k = 0; k < out.count; k++) {
        (void)paxos_message_hash(&out.items[k]);
        if (out.items[k].kind == PAXOS_PROPOSE_REQUEST && k == 0) {
            round_record(w, i, out.items[k].session_id, out.items[k].data.propose_request.n, v);
        }
        pool_push(&w->pool, out.items[k]);
    }
    size_t emitted = out.count;
    paxos_message_list_free(&out);
    PaxosValue ng = w->node[i].attribute.agreed_value;
    if (og.kind != PAXOS_VALUE_NIL && !paxos_value_equals(og, ng)) {
        violation(&ST.q4, "Q4", "s%d agreed_value changed by a command", i + 1);
    }
    const PaxosProposer *p = &w->node[i].attribute.proposer;
    tracef("command s%d value=%s -> %zu msgs, phase=%s n=%" PRId64 " sess=%" PRId64, i + 1, vname(v), emitted,
           paxos_phase_name(p->phase), p->n, p->session_id);
    check_global(w);
    return 1;
}

static int w_deliver(World *w, size_t idx, int choice, bool keep)
{
    PaxosMessage m = w->pool.m[idx];
    int from = addr_index(m.from), to = addr_index(m.to);
    if (from == to) keep = false;
    if (!keep) pool_remove(&w->pool, idx);
    char ms[200];
    msg_str(&m, ms, sizeof ms);
    PaxosSuccessors s;
    PaxosStatus st = paxos_message_handler(&w->node[to], &m, &s);
    if (st != PAXOS_OK) {
        violation(&ST.status_err, "status", "handler(%s) returned %d", ms, (int)st);
        return -1;
    }
    size_t count = s.count;
    int r = w_apply(w, to, &s, choice, &m);
    const PaxosServerAttribute *a = &w->node[to].attribute;
    tracef("deliver%s %s  [succ=%zu pick=%d] -> s%d n_p=%" PRId64 " n_a=%" PRId64 " v_a=%s agreed=%s | prop %s n=%" PRId64
           " sess=%" PRId64 " val=%s ok=%" PRId64 "/%" PRId64,
           keep ? "(dup)" : "", ms, count, count ? (choice >= (int)count ? (int)count - 1 : choice) : -1, to + 1,
           a->n_p, a->n_a, vname(a->v_a), vname(a->agreed_value), paxos_phase_name(a->proposer.phase),
           a->proposer.n, a->proposer.session_id, vname(a->proposer.value), a->proposer.success_count,
           a->proposer.response_count);
    return r;
}

static void w_drop(World *w, size_t idx)
{
    char ms[200];
    msg_str(&w->pool.m[idx], ms, sizeof ms);
    tracef("drop %s", ms);
    pool_remove(&w->pool, idx);
}

/* Directed-test helpers: find the first pending message matching kind/from/to. */
static long w_find(const World *w, PaxosMessageKind k, int from, int to)
{
    for (size_t i = 0; i < w->pool.n; i++) {
        const PaxosMessage *m = &w->pool.m[i];
        if (m->kind == k && addr_index(m->from) == from && addr_index(m->to) == to) return (long)i;
    }
    return -1;
}

static int must_deliver(World *w, PaxosMessageKind k, int from, int to, int choice)
{
    long idx = w_find(w, k, from, to);
    if (idx < 0) {
        printf("SCENARIO ERROR: no pending %s s%d->s%d\n", kname(k), from + 1, to + 1);
        trace_dump();
        exit(3);
    }
    return w_deliver(w, (size_t)idx, choice, false);
}

static void must_drop(World *w, PaxosMessageKind k, int from, int to)
{
    long idx = w_find(w, k, from, to);
    if (idx < 0) {
        printf("SCENARIO ERROR: no pending %s s%d->s%d to drop\n", kname(k), from + 1, to + 1);
        exit(3);
    }
    w_drop(w, (size_t)idx);
}

/* Deliver every pending message of kind k addressed to `to` (any sender). */
static void deliver_all_kind_to(World *w, PaxosMessageKind k, int to, int choice)
{
    for (;;) {
        long found = -1;
        for (size_t i = 0; i < w->pool.n; i++) {
            if (w->pool.m[i].kind == k && addr_index(w->pool.m[i].to) == to) { found = (long)i; break; }
        }
        if (found < 0) return;
        w_deliver(w, (size_t)found, choice, false);
    }
}

/* Deliver everything in FIFO order until the pool is empty (choice applied each time). */
static void drain_fifo(World *w, int choice, size_t limit)
{
    size_t steps = 0;
    while (w->pool.n > 0 && steps++ < limit) w_deliver(w, 0, choice, false);
}

static void w_print(const World *w, const char *title)
{
    printf("  state %s:\n", title);
    for (int i = 0; i < NN; i++) {
        const PaxosServerAttribute *a = &w->node[i].attribute;
        const PaxosProposer *p = &a->proposer;
        printf("    s%d: n_p=%" PRId64 " n_a=%" PRId64 " v_a=%s agreed=%s | proposer phase=%s n=%" PRId64
               " sess=%" PRId64 " value=%s init=%s ok=%" PRId64 " resp=%" PRId64 "\n",
               i + 1, a->n_p, a->n_a, vname(a->v_a), vname(a->agreed_value), paxos_phase_name(p->phase), p->n,
               p->session_id, vname(p->value), vname(p->initial_value), p->success_count, p->response_count);
    }
    printf("    pool: %zu message(s)\n", w->pool.n);
    for (size_t k = 0; k < w->pool.n && k < 40; k++) {
        char ms[200];
        msg_str(&w->pool.m[k], ms, sizeof ms);
        printf("      - %s\n", ms);
    }
}

static int any_agreed(const World *w)
{
    int c = 0;
    for (int i = 0; i < NN; i++) c += w->node[i].attribute.agreed_value.kind != PAXOS_VALUE_NIL;
    return c;
}

static unsigned long total_violations(void)
{
    return ST.status_err + ST.q2a + ST.q2b + ST.q3 + ST.q4 + ST.q5a + ST.q5b_hist + ST.q6;
}

static void print_stats(void)
{
    printf("stats: status_err=%lu Q2a=%lu Q2b=%lu Q3=%lu Q4=%lu Q5a=%lu Q5b(history)=%lu Q6=%lu\n", ST.status_err,
           ST.q2a, ST.q2b, ST.q3, ST.q4, ST.q5a, ST.q5b_hist, ST.q6);
    printf("info: decides_sent=%lu learn_events=%lu accept_events=%lu q5b_current_state_short=%lu "
           "same_n_distinct_rounds=%lu same_n_distinct_values=%lu cross_accepts=%lu\n",
           ST.decides_sent, ST.learn_events, ST.accept_events, ST.q5b_current_short, ST.same_n_distinct_round,
           ST.same_n_distinct_value, ST.cross_accepts);
}

static int h_checks_failed;
#define CHECK(cond, ...)                                                   \
    do {                                                                   \
        bool ok_ = (cond);                                                 \
        printf("CHECK %s: ", ok_ ? "ok    " : "FAILED");                   \
        printf(__VA_ARGS__);                                               \
        printf("\n");                                                      \
        if (!ok_) h_checks_failed++;                                       \
    } while (0)

static int finish(const char *name)
{
    print_stats();
    unsigned long v = total_violations();
    printf("RESULT %s: %d check(s) failed, %lu harness violation(s)\n", name, h_checks_failed, v);
    return (h_checks_failed || v) ? 1 : 0;
}

/* Resource guard: abort before the process grows past ~900 MB. */
static void resource_guard(void)
{
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0) {
        long max_rss = ru.ru_maxrss; /* bytes on macOS */
        if (max_rss > 900L * 1024 * 1024) {
            fprintf(stderr, "resource guard: max RSS %ld bytes, stopping\n", max_rss);
            print_stats();
            exit(4);
        }
    }
}

#endif
