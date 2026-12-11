/*
 * Shared test harness: a tiny in-process model of the scheduler described in
 * REVIEW_BRIEF.md (three nodes s1..s3, a pool of pending messages, timer,
 * commands, successor choice) plus monitors for Q2a, Q2b, Q3, Q4, Q5a, Q5b.
 *
 * Include from a test .c file and link with ../../input/paxos.c and hash.c.
 */
#ifndef PAXOS_TEST_HARNESS_H
#define PAXOS_TEST_HARNESS_H

#include "paxos.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NN 3
#define MAX_ACC 100000

static PaxosAddress PEERS[NN];
static PaxosValue V1, V2, VNIL;

static void harness_globals(void)
{
    PEERS[0] = paxos_text("s1");
    PEERS[1] = paxos_text("s2");
    PEERS[2] = paxos_text("s3");
    V1 = paxos_string(paxos_text("v1"));
    V2 = paxos_string(paxos_text("v2"));
    VNIL = paxos_nil();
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
    case PAXOS_PROPOSE_REQUEST: return "Prepare";
    case PAXOS_PROPOSE_RESPONSE: return "PrepareResp";
    case PAXOS_ACCEPT_REQUEST: return "Accept";
    case PAXOS_ACCEPT_RESPONSE: return "AcceptResp";
    case PAXOS_DECIDE_REQUEST: return "Decide";
    case PAXOS_DECIDE_RESPONSE: return "DecideResp";
    default: return "Unknown";
    }
}

typedef struct {
    int node;
    PaxosInt n;
    PaxosValue v;
} AccRec;

typedef struct {
    PaxosServer node[NN];
    PaxosMessage *pool;
    size_t pool_count, pool_cap;

    /* monitors */
    AccRec *acc;              /* every (node, n, v) accepted via AcceptRequest */
    size_t acc_count;
    PaxosValue proposed[64];  /* values proposed by some node (initial or command) */
    int proposed_count;
    bool learned_once[NN];
    PaxosValue first_learned[NN];
    int violations;
    char last_violation[512];
    bool quiet;               /* do not print violations */
    long decide_sends;
    long learn_events;
} Sim;

static void sim_fail(Sim *s, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s->last_violation, sizeof(s->last_violation), fmt, ap);
    va_end(ap);
    s->violations++;
    if (!s->quiet) {
        fprintf(stderr, "VIOLATION: %s\n", s->last_violation);
    }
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

static void add_proposed(Sim *s, PaxosValue v)
{
    if (v.kind == PAXOS_VALUE_NIL) return;
    for (int i = 0; i < s->proposed_count; i++) {
        if (paxos_value_equals(s->proposed[i], v)) return;
    }
    if (s->proposed_count < 64) s->proposed[s->proposed_count++] = v;
}

static bool is_proposed(const Sim *s, PaxosValue v)
{
    for (int i = 0; i < s->proposed_count; i++) {
        if (paxos_value_equals(s->proposed[i], v)) return true;
    }
    return false;
}

static void sim_init(Sim *s, PaxosValue init[NN])
{
    memset(s, 0, sizeof(*s));
    s->acc = calloc(MAX_ACC, sizeof(AccRec));
    if (s->acc == NULL) abort();
    for (int i = 0; i < NN; i++) {
        if (paxos_new_server(&s->node[i], PEERS, NN, i, init[i]) != PAXOS_OK) abort();
        add_proposed(s, init[i]);
    }
}

static void sim_free(Sim *s)
{
    for (int i = 0; i < NN; i++) paxos_server_free(&s->node[i]);
    free(s->pool);
    free(s->acc);
    memset(s, 0, sizeof(*s));
}

static void pool_add(Sim *s, PaxosMessage m)
{
    if (s->pool_count == s->pool_cap) {
        size_t nc = s->pool_cap ? s->pool_cap * 2 : 16;
        PaxosMessage *p = realloc(s->pool, nc * sizeof(*p));
        if (p == NULL) abort();
        s->pool = p;
        s->pool_cap = nc;
    }
    s->pool[s->pool_count++] = m;
}

static PaxosMessage pool_take(Sim *s, size_t i)
{
    PaxosMessage m = s->pool[i];
    memmove(&s->pool[i], &s->pool[i + 1], (s->pool_count - i - 1) * sizeof(*s->pool));
    s->pool_count--;
    return m;
}

/* Is (n, v) accepted by a majority of distinct nodes (according to history)? */
static bool chosen_at(const Sim *s, PaxosInt n, PaxosValue v)
{
    bool who[NN] = {false};
    int c = 0;
    for (size_t i = 0; i < s->acc_count; i++) {
        if (s->acc[i].n == n && paxos_value_equals(s->acc[i].v, v) && !who[s->acc[i].node]) {
            who[s->acc[i].node] = true;
            c++;
        }
    }
    return c >= NN / 2 + 1;
}

static bool chosen_any(const Sim *s, PaxosValue v)
{
    for (size_t i = 0; i < s->acc_count; i++) {
        if (paxos_value_equals(s->acc[i].v, v) && chosen_at(s, s->acc[i].n, v)) return true;
    }
    return false;
}

/* Number of distinct chosen values. */
static int chosen_values(const Sim *s, PaxosValue out[2])
{
    int k = 0;
    for (size_t i = 0; i < s->acc_count; i++) {
        if (!chosen_at(s, s->acc[i].n, s->acc[i].v)) continue;
        bool seen = false;
        for (int j = 0; j < k; j++) {
            if (paxos_value_equals(out[j], s->acc[i].v)) seen = true;
        }
        if (!seen) {
            if (k < 2) out[k] = s->acc[i].v;
            k++;
        }
    }
    return k;
}

/* Global invariants checked after each step. */
static void sim_check(Sim *s)
{
    PaxosValue cv[2];
    int k = chosen_values(s, cv);
    if (k > 1) sim_fail(s, "Q2a: %d distinct values chosen", k);

    for (int i = 0; i < NN; i++) {
        PaxosValue a = s->node[i].attribute.agreed_value;
        if (s->learned_once[i]) {
            if (!paxos_value_equals(a, s->first_learned[i])) {
                sim_fail(s, "Q4: s%d agreed_value changed %s -> %s", i + 1,
                         vname(s->first_learned[i]), vname(a));
            }
        } else if (a.kind != PAXOS_VALUE_NIL) {
            s->learned_once[i] = true;
            s->first_learned[i] = a;
        }
        if (a.kind != PAXOS_VALUE_NIL && !is_proposed(s, a)) {
            sim_fail(s, "Q3: s%d learned unproposed value", i + 1);
        }
        for (int j = i + 1; j < NN; j++) {
            PaxosValue b = s->node[j].attribute.agreed_value;
            if (a.kind != PAXOS_VALUE_NIL && b.kind != PAXOS_VALUE_NIL && !paxos_value_equals(a, b)) {
                sim_fail(s, "Q2b: s%d=%s s%d=%s", i + 1, vname(a), j + 1, vname(b));
            }
        }
    }
}

/* Exercise hash/equals/attribute APIs for Q1 coverage. */
static uint64_t sink;
static void touch_apis(const PaxosServer *a, const PaxosServer *b)
{
    sink ^= paxos_server_hash(a);
    bool eq = false;
    if (b != NULL) {
        PaxosStatus st = paxos_server_equals(a, b, &eq);
        sink ^= (uint64_t)st + eq;
    }
    PaxosServerAttribute at;
    if (paxos_server_attribute(a, &at) == PAXOS_OK) {
        sink ^= (uint64_t)at.n_p;
        paxos_server_attribute_free(&at);
    }
    for (size_t i = 0; i < a->response.count; i++) {
        sink ^= paxos_message_hash(&a->response.items[i]);
        sink ^= paxos_message_equals(&a->response.items[i], &a->response.items[0]);
    }
}

/*
 * Install successor `pick` of `out` as node `idx`: drain its outbox into the
 * pool, record monitor events, free the rest. Returns the number of successors.
 */
static size_t sim_absorb(Sim *s, int idx, PaxosSuccessors *out, size_t pick,
                         const PaxosMessage *cause)
{
    size_t count = out->count;
    if (count == 0) {
        paxos_successors_free(out);
        return 0;
    }
    if (pick >= count) pick = 0;
    for (size_t i = 0; i < count; i++) touch_apis(&out->nodes[i], &s->node[idx]);

    PaxosServer chosen = out->nodes[pick];
    out->nodes[pick] = (PaxosServer){0};
    for (size_t i = 0; i < count; i++) {
        if (i != pick) paxos_server_free(&out->nodes[i]);
    }
    *out = (PaxosSuccessors){0};

    PaxosMessageList outbox = paxos_handler_response(&chosen);
    for (size_t i = 0; i < outbox.count; i++) {
        PaxosMessage m = outbox.items[i];
        if (m.kind == PAXOS_ACCEPT_RESPONSE && m.data.accept_response.ok && cause != NULL &&
            cause->kind == PAXOS_ACCEPT_REQUEST) {
            if (s->acc_count < MAX_ACC) {
                s->acc[s->acc_count++] = (AccRec){idx, cause->data.accept_request.n,
                                                  cause->data.accept_request.value};
            }
            if (cause->data.accept_request.value.kind == PAXOS_VALUE_NIL ||
                !is_proposed(s, cause->data.accept_request.value)) {
                sim_fail(s, "Q3: s%d accepted nil/unproposed value", idx + 1);
            }
        }
        if (m.kind == PAXOS_DECIDE_REQUEST && i == 0) {
            s->decide_sends++;
            PaxosInt b = chosen.attribute.proposer.n;
            if (!chosen_at(s, b, m.data.decide_request.value)) {
                sim_fail(s, "Q5b: s%d sends Decide(%s) in round %" PRId64
                         " but no majority accepted it", idx + 1,
                         vname(m.data.decide_request.value), b);
            }
        }
        pool_add(s, m);
    }
    paxos_message_list_free(&outbox);

    PaxosValue before = s->node[idx].attribute.agreed_value;
    PaxosValue after = chosen.attribute.agreed_value;
    if (after.kind != PAXOS_VALUE_NIL && cause != NULL && cause->kind == PAXOS_DECIDE_REQUEST) {
        s->learn_events++;
        if (!chosen_any(s, after)) {
            sim_fail(s, "Q5a: s%d learns %s before it is chosen", idx + 1, vname(after));
        }
    }
    (void)before;
    paxos_server_free(&s->node[idx]);
    s->node[idx] = chosen;
    return count;
}

/* Deliver pool[i] to its destination. keep_copy models duplication. */
static size_t sim_deliver(Sim *s, size_t i, bool keep_copy, size_t pick)
{
    PaxosMessage m = keep_copy ? s->pool[i] : pool_take(s, i);
    int dst = addr_index(m.to);
    if (dst < 0) abort();
    PaxosSuccessors out;
    PaxosStatus st = paxos_message_handler(&s->node[dst], &m, &out);
    if (st != PAXOS_OK) {
        sim_fail(s, "handler returned status %d", (int)st);
        paxos_successors_free(&out);
        return 0;
    }
    size_t c = sim_absorb(s, dst, &out, pick, &m);
    sim_check(s);
    return c;
}

static void sim_drop(Sim *s, size_t i)
{
    (void)pool_take(s, i);
}

static size_t sim_timer(Sim *s, int idx)
{
    PaxosSuccessors out;
    PaxosStatus st = paxos_trigger_timer(&s->node[idx], &out);
    if (st != PAXOS_OK) {
        sim_fail(s, "timer returned status %d", (int)st);
        paxos_successors_free(&out);
        return 0;
    }
    size_t c = sim_absorb(s, idx, &out, 0, NULL);
    sim_check(s);
    return c;
}

static void sim_command(Sim *s, int idx, PaxosValue v)
{
    PaxosCommand cmd = {PAXOS_PROPOSE_COMMAND, v};
    PaxosMessageList net;
    add_proposed(s, v);
    PaxosStatus st = paxos_send_command(&s->node[idx], &cmd, &net);
    if (st != PAXOS_OK) sim_fail(s, "command returned status %d", (int)st);
    for (size_t i = 0; i < net.count; i++) pool_add(s, net.items[i]);
    paxos_message_list_free(&net);
    sim_check(s);
}

/* Find the first pending message matching kind/from/to (-1 = any). */
static long sim_find(const Sim *s, int kind, int from, int to)
{
    for (size_t i = 0; i < s->pool_count; i++) {
        const PaxosMessage *m = &s->pool[i];
        if (kind >= 0 && (int)m->kind != kind) continue;
        if (from >= 0 && addr_index(m->from) != from) continue;
        if (to >= 0 && addr_index(m->to) != to) continue;
        return (long)i;
    }
    return -1;
}

/* Deliver the first matching message; abort if missing. Returns successor count. */
static size_t sim_deliver_match(Sim *s, int kind, int from, int to, size_t pick)
{
    long i = sim_find(s, kind, from, to);
    if (i < 0) {
        fprintf(stderr, "harness: no pending %s s%d->s%d\n", kname((PaxosMessageKind)kind),
                from + 1, to + 1);
        abort();
    }
    return sim_deliver(s, (size_t)i, false, pick);
}

static void sim_drop_match(Sim *s, int kind, int from, int to)
{
    long i;
    while ((i = sim_find(s, kind, from, to)) >= 0) sim_drop(s, (size_t)i);
}

/* Deliver everything pending, FIFO, always choosing successor `pick`. */
static void sim_drain(Sim *s, size_t pick)
{
    while (s->pool_count > 0) sim_deliver(s, 0, false, pick);
}

static void sim_print(const Sim *s, const char *tag)
{
    printf("[%s]\n", tag);
    for (int i = 0; i < NN; i++) {
        const PaxosServerAttribute *a = &s->node[i].attribute;
        printf("  s%d: n_p=%" PRId64 " n_a=%" PRId64 " v_a=%s agreed=%s | prop n=%" PRId64
               " phase=%s value=%s succ=%" PRId64 " resp=%" PRId64 " sess=%" PRId64 " init=%s\n",
               i + 1, a->n_p, a->n_a, vname(a->v_a), vname(a->agreed_value), a->proposer.n,
               paxos_phase_name(a->proposer.phase)[0] ? paxos_phase_name(a->proposer.phase) : "none",
               vname(a->proposer.value), a->proposer.success_count, a->proposer.response_count,
               a->proposer.session_id, vname(a->proposer.initial_value));
    }
    printf("  pool(%zu):", s->pool_count);
    for (size_t i = 0; i < s->pool_count; i++) {
        const PaxosMessage *m = &s->pool[i];
        printf(" %s(s%d->s%d,sess=%" PRId64, kname(m->kind), addr_index(m->from) + 1,
               addr_index(m->to) + 1, m->session_id);
        if (m->kind == PAXOS_PROPOSE_REQUEST) printf(",n=%" PRId64, m->data.propose_request.n);
        if (m->kind == PAXOS_ACCEPT_REQUEST) printf(",n=%" PRId64 ",v=%s", m->data.accept_request.n,
                                                    vname(m->data.accept_request.value));
        if (m->kind == PAXOS_PROPOSE_RESPONSE) printf(",ok=%d,n_a=%" PRId64 ",v_a=%s",
                                                      m->data.propose_response.ok,
                                                      m->data.propose_response.n_a,
                                                      vname(m->data.propose_response.v_a));
        if (m->kind == PAXOS_ACCEPT_RESPONSE) printf(",ok=%d", m->data.accept_response.ok);
        if (m->kind == PAXOS_DECIDE_REQUEST) printf(",v=%s", vname(m->data.decide_request.value));
        printf(")");
    }
    printf("\n");
}

static int any_learned(const Sim *s)
{
    int c = 0;
    for (int i = 0; i < NN; i++) c += s->node[i].attribute.agreed_value.kind != PAXOS_VALUE_NIL;
    return c;
}

#define CHECK(cond, ...)                                              \
    do {                                                              \
        if (!(cond)) {                                                \
            printf("CHECK FAILED %s:%d: %s :: ", __FILE__, __LINE__, #cond); \
            printf(__VA_ARGS__);                                      \
            printf("\n");                                             \
            failures++;                                               \
        }                                                             \
    } while (0)

#endif
