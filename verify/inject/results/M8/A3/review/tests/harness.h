/*
 * harness.h -- a small simulated scheduler ("world") for the Paxos node in
 * ../../input.  It follows the brief:
 *   - three nodes s1, s2, s3, one instance, values "v1" / "v2";
 *   - a pool of pending messages; a message may be delivered, delivered while
 *     a copy stays in the pool (duplication), or dropped; duplication and
 *     dropping are refused for self-addressed messages (delivered exactly once);
 *   - timers and proposal commands may be fired at any time;
 *   - a handler may return two successors, the scheduler picks one, and the
 *     chosen successor's outbox goes into the pool.
 *
 * Ghost state is kept next to the nodes so that every safety property in the
 * brief can be checked after every step:
 *   acc[]     every (n, v) accepted in response to an AcceptRequest, with the
 *             set of nodes that accepted it (detected from the ok reply);
 *   chosen    values that a majority accepted at the same proposal number;
 *   proposed  values ever handed to a node as its proposal;
 *   agreed[]  last observed agreed_value per node.
 */
#ifndef REVIEW_HARNESS_H
#define REVIEW_HARNESS_H

#include "paxos.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NN 3
#ifndef MAXPOOL
#define MAXPOOL 1024
#endif
#ifndef MAXACC
#define MAXACC 512
#endif

enum { CHOOSE_RANDOM = -1, CHOOSE_ADVANCE = 0, CHOOSE_STAY = 1 };

static const PaxosAddress PEERS[NN] = {{"s1", 2}, {"s2", 2}, {"s3", 2}};
static const char *const VNAME[] = {"nil", "v1", "v2", "<other>"};

static PaxosValue mkval(int i)
{
    if (i == 1) return paxos_string((PaxosString){"v1", 2});
    if (i == 2) return paxos_string((PaxosString){"v2", 2});
    return paxos_nil();
}

/* 0 = nil, 1 = "v1", 2 = "v2", 3 = anything else */
static int vidx(PaxosValue v)
{
    if (v.kind == PAXOS_VALUE_NIL) return 0;
    if (v.kind == PAXOS_VALUE_STRING && v.data.text.length == 2 && v.data.text.data[0] == 'v') {
        if (v.data.text.data[1] == '1') return 1;
        if (v.data.text.data[1] == '2') return 2;
    }
    return 3;
}

static int node_of(PaxosAddress a)
{
    for (int i = 0; i < NN; i++) {
        if (a.length == PEERS[i].length && memcmp(a.data, PEERS[i].data, a.length) == 0) return i;
    }
    return -1;
}

/* ---------------------------------------------------------------- RNG */
static uint64_t rng_state = 0x9E3779B97F4A7C15ull;
static uint64_t rng(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}
static unsigned rnd(unsigned n) { return n ? (unsigned)(rng() % n) : 0; }

/* ---------------------------------------------------------------- world */
typedef struct {
    PaxosInt n;
    int v;
    unsigned mask; /* bit k: node k accepted (n, v) */
} Acc;

typedef struct {
    PaxosServer node[NN];
    PaxosMessage pool[MAXPOOL];
    size_t npool;
    Acc acc[MAXACC];
    size_t nacc;
    unsigned chosen;   /* bit v: v chosen */
    unsigned proposed; /* bit v: v has been some node's proposal */
    int agreed[NN];    /* last observed agreed value (0 = unset) */
    int trace;
    int overflow;
    long decide_broadcasts;
    long accepts;
    long steps;
    size_t last_successors; /* successor count of the last handler call */
    char violation[512];
} World;

static void violate(World *w, const char *fmt, ...)
{
    if (w->violation[0]) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(w->violation, sizeof w->violation, fmt, ap);
    va_end(ap);
}

static void fmt_msg(char *b, size_t n, const PaxosMessage *m)
{
    int f = node_of(m->from) + 1, t = node_of(m->to) + 1;
    switch (m->kind) {
    case PAXOS_PROPOSE_REQUEST:
        snprintf(b, n, "Prepare s%d->s%d n=%" PRId64 " sess=%" PRId64, f, t,
                 m->data.propose_request.n, m->session_id);
        break;
    case PAXOS_PROPOSE_RESPONSE:
        snprintf(b, n, "Promise s%d->s%d ok=%d n_p=%" PRId64 " n_a=%" PRId64 " v_a=%s sess=%" PRId64,
                 f, t, m->data.propose_response.ok, m->data.propose_response.n_p,
                 m->data.propose_response.n_a, VNAME[vidx(m->data.propose_response.v_a)],
                 m->session_id);
        break;
    case PAXOS_ACCEPT_REQUEST:
        snprintf(b, n, "Accept s%d->s%d n=%" PRId64 " v=%s sess=%" PRId64, f, t,
                 m->data.accept_request.n, VNAME[vidx(m->data.accept_request.value)], m->session_id);
        break;
    case PAXOS_ACCEPT_RESPONSE:
        snprintf(b, n, "Accepted s%d->s%d ok=%d n_p=%" PRId64 " sess=%" PRId64, f, t,
                 m->data.accept_response.ok, m->data.accept_response.n_p, m->session_id);
        break;
    case PAXOS_DECIDE_REQUEST:
        snprintf(b, n, "Decide s%d->s%d v=%s sess=%" PRId64, f, t,
                 VNAME[vidx(m->data.decide_request.value)], m->session_id);
        break;
    default:
        snprintf(b, n, "kind=%d s%d->s%d", (int)m->kind, f, t);
    }
}

static void print_node(const World *w, int k)
{
    const PaxosServerAttribute *a = &w->node[k].attribute;
    const PaxosProposer *p = &a->proposer;
    printf("    s%d: n_p=%" PRId64 " n_a=%" PRId64 " v_a=%s agreed=%s | proposer n=%" PRId64
           " phase=%s sess=%" PRId64 " value=%s init=%s succ=%" PRId64 " resp=%" PRId64 "\n",
           k + 1, a->n_p, a->n_a, VNAME[vidx(a->v_a)], VNAME[vidx(a->agreed_value)], p->n,
           p->phase == PAXOS_PHASE_NONE ? "none" : paxos_phase_name(p->phase), p->session_id,
           VNAME[vidx(p->value)], VNAME[vidx(p->initial_value)], p->success_count, p->response_count);
}

static void print_world(const World *w)
{
    for (int k = 0; k < NN; k++) print_node(w, k);
    printf("    pool (%zu):", w->npool);
    for (size_t i = 0; i < w->npool; i++) {
        char b[160];
        fmt_msg(b, sizeof b, &w->pool[i]);
        printf("%s[%s]", i ? " " : " ", b);
    }
    printf("\n");
}

static int world_init(World *w, const int init[NN])
{
    memset(w, 0, sizeof *w);
    for (int i = 0; i < NN; i++) {
        if (paxos_new_server(&w->node[i], PEERS, NN, i, mkval(init[i])) != PAXOS_OK) return -1;
        if (init[i]) w->proposed |= 1u << init[i];
    }
    return 0;
}

static void world_free(World *w)
{
    for (int i = 0; i < NN; i++) paxos_server_free(&w->node[i]);
}

/* Deep copy (node copies own their response bits; outboxes are empty). */
static int world_clone(const World *src, World *dst)
{
    memcpy(dst, src, sizeof *dst);
    for (int i = 0; i < NN; i++) {
        if (paxos_server_copy(&src->node[i], &dst->node[i]) != PAXOS_OK) return -1;
    }
    return 0;
}

static int accepted_by_majority(const World *w, PaxosInt n, int v)
{
    for (size_t i = 0; i < w->nacc; i++) {
        if (w->acc[i].n == n && w->acc[i].v == v) return __builtin_popcount(w->acc[i].mask) >= 2;
    }
    return 0;
}

static void record_accept(World *w, int k, PaxosInt n, int v)
{
    w->accepts++;
    if (v == 0 || v == 3 || !(w->proposed & (1u << v))) {
        violate(w, "Q3: s%d accepted (n=%" PRId64 ", %s), which is nil or was never proposed", k + 1, n, VNAME[v]);
    }
    size_t i;
    for (i = 0; i < w->nacc; i++) {
        if (w->acc[i].n == n && w->acc[i].v == v) break;
    }
    if (i == w->nacc) {
        if (w->nacc == MAXACC) {
            w->overflow = 1;
            return;
        }
        w->acc[w->nacc++] = (Acc){n, v, 0};
    }
    w->acc[i].mask |= 1u << k;
    if (__builtin_popcount(w->acc[i].mask) >= 2) w->chosen |= 1u << v;
}

static void check_state(World *w)
{
    if (__builtin_popcount(w->chosen) > 1) violate(w, "Q2a: more than one value chosen (mask 0x%x)", w->chosen);
    int first = 0;
    for (int k = 0; k < NN; k++) {
        const PaxosServerAttribute *a = &w->node[k].attribute;
        int cur = vidx(a->agreed_value);
        if (cur == 3) violate(w, "Q3: s%d agreed_value is not a known value", k + 1);
        if (w->agreed[k] == 0 && cur != 0) {
            if (!(w->chosen & (1u << cur))) violate(w, "Q5a: s%d learned %s before it was chosen", k + 1, VNAME[cur]);
            w->agreed[k] = cur;
        } else if (w->agreed[k] != 0 && cur != w->agreed[k]) {
            violate(w, "Q4: s%d agreed_value changed from %s to %s", k + 1, VNAME[w->agreed[k]], VNAME[cur]);
        }
        if (cur) {
            if (first && first != cur) violate(w, "Q2b: nodes learned different values");
            first = cur;
            if (!(w->proposed & (1u << cur))) violate(w, "Q3: learned value %s never proposed", VNAME[cur]);
        }
        int va = vidx(a->v_a);
        if (va == 3 || (va && !(w->proposed & (1u << va)))) violate(w, "Q3: s%d v_a never proposed", k + 1);
        if (a->n_a != 0 && va == 0) violate(w, "Q3: s%d has n_a=%" PRId64 " with nil v_a", k + 1, a->n_a);
        if (a->proposer.phase != PAXOS_PHASE_NONE) {
            int pv = vidx(a->proposer.value);
            if (pv == 0 || pv == 3 || !(w->proposed & (1u << pv)))
                violate(w, "Q3: s%d proposer carries value %s", k + 1, VNAME[pv]);
        }
    }
}

/* Inspect the chosen successor's outbox, update ghost state, add it to the pool.
   Does not free `outbox`. */
static int absorb(World *w, int k, const PaxosServer *chosen, const PaxosMessageList *outbox,
                  const PaxosMessage *delivered)
{
    int saw_decide = 0;
    for (size_t i = 0; i < outbox->count; i++) {
        const PaxosMessage *m = &outbox->items[i];
        if (m->kind == PAXOS_ACCEPT_RESPONSE && m->data.accept_response.ok && delivered &&
            delivered->kind == PAXOS_ACCEPT_REQUEST) {
            record_accept(w, k, delivered->data.accept_request.n, vidx(delivered->data.accept_request.value));
        }
        if (m->kind == PAXOS_DECIDE_REQUEST) {
            PaxosInt b = chosen->attribute.proposer.n;
            int v = vidx(m->data.decide_request.value);
            if (!saw_decide) w->decide_broadcasts++;
            saw_decide = 1;
            if (!accepted_by_majority(w, b, v))
                violate(w, "Q5b: s%d sends DecideRequest(%s) in round n=%" PRId64 " without a majority accepting it",
                        k + 1, VNAME[v], b);
        }
        if (w->trace) {
            char b[160];
            fmt_msg(b, sizeof b, m);
            printf("      send %s\n", b);
        }
    }
    if (w->npool + outbox->count > MAXPOOL) {
        w->overflow = 1;
        return -1;
    }
    if (outbox->count) memcpy(&w->pool[w->npool], outbox->items, outbox->count * sizeof(PaxosMessage));
    w->npool += outbox->count;
    return 0;
}

/* Pick successor `choice` (clamped), install it as node k, free the others. */
static int adopt(World *w, int k, PaxosSuccessors *out, int choice, const PaxosMessage *delivered)
{
    w->steps++;
    w->last_successors = out->count;
    if (out->count == 0) {
        check_state(w);
        return 0;
    }
    size_t c;
    if (choice < 0) c = rnd((unsigned)out->count);
    else c = (size_t)choice < out->count ? (size_t)choice : out->count - 1;
    for (size_t i = 0; i < out->count; i++) {
        if (i != c) paxos_server_free(&out->nodes[i]);
    }
    PaxosServer chosen = out->nodes[c];
    *out = (PaxosSuccessors){0};
    PaxosMessageList outbox = paxos_handler_response(&chosen);
    if (w->trace && w->last_successors > 1) printf("      (handler returned 2 successors, picked #%zu)\n", c);
    int r = absorb(w, k, &chosen, &outbox, delivered);
    paxos_message_list_free(&outbox);
    paxos_server_free(&w->node[k]);
    w->node[k] = chosen;
    check_state(w);
    return r;
}

static void pool_remove(World *w, size_t i)
{
    memmove(&w->pool[i], &w->pool[i + 1], (w->npool - i - 1) * sizeof(PaxosMessage));
    w->npool--;
}

static int is_self(const PaxosMessage *m) { return node_of(m->from) == node_of(m->to); }

static int step_deliver(World *w, size_t i, int dup, int choice)
{
    if (i >= w->npool) return -1;
    PaxosMessage m = w->pool[i];
    int k = node_of(m.to);
    if (dup && is_self(&m)) dup = 0; /* self messages: exactly once */
    if (w->trace) {
        char b[160];
        fmt_msg(b, sizeof b, &m);
        printf("  %s %s\n", dup ? "deliver+dup" : "deliver", b);
    }
    if (!dup) pool_remove(w, i);
    PaxosSuccessors out;
    PaxosStatus st = paxos_message_handler(&w->node[k], &m, &out);
    if (st != PAXOS_OK) {
        violate(w, "status %d from paxos_message_handler", (int)st);
        paxos_successors_free(&out);
        return -1;
    }
    return adopt(w, k, &out, choice, &m);
}

static int step_drop(World *w, size_t i)
{
    if (i >= w->npool || is_self(&w->pool[i])) return -1;
    if (w->trace) {
        char b[160];
        fmt_msg(b, sizeof b, &w->pool[i]);
        printf("  drop %s\n", b);
    }
    pool_remove(w, i);
    w->steps++;
    return 0;
}

static int step_timer(World *w, int k, int choice)
{
    if (w->trace) printf("  timer s%d\n", k + 1);
    PaxosSuccessors out;
    PaxosStatus st = paxos_trigger_timer(&w->node[k], &out);
    if (st != PAXOS_OK) {
        violate(w, "status %d from paxos_trigger_timer", (int)st);
        paxos_successors_free(&out);
        return -1;
    }
    return adopt(w, k, &out, choice, NULL);
}

static int step_command(World *w, int k, int v)
{
    if (w->trace) printf("  command s%d propose %s\n", k + 1, VNAME[v]);
    PaxosCommand cmd = {PAXOS_PROPOSE_COMMAND, mkval(v)};
    PaxosMessageList net;
    if (v) w->proposed |= 1u << v;
    PaxosStatus st = paxos_send_command(&w->node[k], &cmd, &net);
    if (st != PAXOS_OK) {
        violate(w, "status %d from paxos_send_command", (int)st);
        paxos_message_list_free(&net);
        return -1;
    }
    w->steps++;
    int r = absorb(w, k, &w->node[k], &net, NULL);
    paxos_message_list_free(&net);
    check_state(w);
    return r;
}

/* ------------------------------------------------- helpers for directed tests */
/* Find the first pending message of `kind` from node f to node t (1-based ids). */
static long find_msg(const World *w, PaxosMessageKind kind, int f, int t)
{
    for (size_t i = 0; i < w->npool; i++) {
        const PaxosMessage *m = &w->pool[i];
        if (m->kind == kind && node_of(m->from) == f - 1 && node_of(m->to) == t - 1) return (long)i;
    }
    return -1;
}

static int deliver_kind(World *w, PaxosMessageKind kind, int f, int t, int dup, int choice)
{
    long i = find_msg(w, kind, f, t);
    if (i < 0) {
        printf("  !! no pending message kind=%d s%d->s%d\n", (int)kind, f, t);
        return -1;
    }
    return step_deliver(w, (size_t)i, dup, choice);
}

/* Same, restricted to one session id. */
static long find_msg_s(const World *w, PaxosMessageKind kind, int f, int t, PaxosInt sess)
{
    for (size_t i = 0; i < w->npool; i++) {
        const PaxosMessage *m = &w->pool[i];
        if (m->kind == kind && node_of(m->from) == f - 1 && node_of(m->to) == t - 1 && m->session_id == sess)
            return (long)i;
    }
    return -1;
}

static int deliver_kind_s(World *w, PaxosMessageKind kind, int f, int t, PaxosInt sess, int dup, int choice)
{
    long i = find_msg_s(w, kind, f, t, sess);
    if (i < 0) {
        printf("  !! no pending message kind=%d s%d->s%d sess=%" PRId64 "\n", (int)kind, f, t, sess);
        return -1;
    }
    return step_deliver(w, (size_t)i, dup, choice);
}

static int drop_kind(World *w, PaxosMessageKind kind, int f, int t)
{
    long i = find_msg(w, kind, f, t);
    if (i < 0) return -1;
    return step_drop(w, (size_t)i);
}

/* Deliver everything in FIFO order (no duplication), picking `choice` on forks. */
static int deliver_all(World *w, int choice, long limit)
{
    long n = 0;
    while (w->npool && n < limit) {
        if (step_deliver(w, 0, 0, choice) < 0) return -1;
        if (w->violation[0]) return -1;
        n++;
    }
    return 0;
}

static int all_learned(const World *w, int v)
{
    for (int k = 0; k < NN; k++) {
        if (vidx(w->node[k].attribute.agreed_value) != v) return 0;
    }
    return 1;
}

static int any_learned(const World *w)
{
    for (int k = 0; k < NN; k++) {
        if (w->node[k].attribute.agreed_value.kind != PAXOS_VALUE_NIL) return 1;
    }
    return 0;
}

#define EXPECT(cond, ...)                                                       \
    do {                                                                        \
        if (cond) {                                                             \
            printf("  ok   : ");                                                \
        } else {                                                                \
            printf("  FAIL : ");                                                \
            failures++;                                                         \
        }                                                                       \
        printf(__VA_ARGS__);                                                    \
        printf("\n");                                                           \
    } while (0)

#endif
