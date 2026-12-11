/*
 * Small scheduler harness shared by the directed tests.
 *
 * It plays the role of the external scheduler from the review brief:
 * three nodes s1, s2, s3, one pool of pending messages (a multiset), and
 * explicit steps: fire a timer, deliver a pending message (optionally
 * keeping a copy = duplication), drop a message, pick one successor.
 *
 * It also keeps a ghost history of every (n, v) each acceptor accepted in
 * response to an AcceptRequest, so that "chosen" (Q2a) and the certificates
 * Q5a/Q5b can be checked.
 *
 * Old node states are deliberately never freed here: freeing them is unsafe
 * with this implementation (see tests t01..t03), and the directed tests must
 * not crash for that reason when they are about something else.
 */
#ifndef HARNESS_H
#define HARNESS_H

#include "../../input/paxos.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXPOOL 4096
#define MAXACC 256

static PaxosAddress ADDR[3];
static const char *NAME[3] = {"s1", "s2", "s3"};

typedef struct {
    PaxosInt n;
    PaxosValue v;
} Accepted;

typedef struct {
    PaxosServer node[3];
    PaxosMessage pool[MAXPOOL];
    int npool;
    Accepted acc[3][MAXACC];
    int nacc[3];
    int violations;
    int verbose;
} World;

static void h_init_addrs(void)
{
    ADDR[0] = paxos_text("s1");
    ADDR[1] = paxos_text("s2");
    ADDR[2] = paxos_text("s3");
}

static PaxosValue V(const char *s)
{
    if (s == NULL) {
        return paxos_nil();
    }
    return paxos_string(paxos_text(s));
}

static const char *vstr(PaxosValue v)
{
    static char buf[8][32];
    static int k = 0;
    k = (k + 1) % 8;
    if (v.kind == PAXOS_VALUE_NIL) {
        return "nil";
    }
    if (v.kind == PAXOS_VALUE_STRING) {
        snprintf(buf[k], sizeof buf[k], "%.*s", (int)v.data.text.length, v.data.text.data);
        return buf[k];
    }
    return "?";
}

static int addr_idx(PaxosAddress a)
{
    for (int i = 0; i < 3; i++) {
        if (a.length == ADDR[i].length && memcmp(a.data, ADDR[i].data, a.length) == 0) {
            return i;
        }
    }
    return -1;
}

static const char *kind_name(PaxosMessageKind k)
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

static void msg_print(const PaxosMessage *m)
{
    int f = addr_idx(m->from), t = addr_idx(m->to);
    printf("%s(%s->%s sess=%lld", kind_name(m->kind), f >= 0 ? NAME[f] : "?",
           t >= 0 ? NAME[t] : "?", (long long)m->session_id);
    switch (m->kind) {
    case PAXOS_PROPOSE_REQUEST:
        printf(" n=%lld", (long long)m->data.propose_request.n);
        break;
    case PAXOS_PROPOSE_RESPONSE:
        printf(" ok=%d n_p=%lld n_a=%lld v_a=%s", m->data.propose_response.ok,
               (long long)m->data.propose_response.n_p, (long long)m->data.propose_response.n_a,
               vstr(m->data.propose_response.v_a));
        break;
    case PAXOS_ACCEPT_REQUEST:
        printf(" n=%lld v=%s", (long long)m->data.accept_request.n,
               vstr(m->data.accept_request.value));
        break;
    case PAXOS_ACCEPT_RESPONSE:
        printf(" ok=%d n_p=%lld", m->data.accept_response.ok,
               (long long)m->data.accept_response.n_p);
        break;
    case PAXOS_DECIDE_REQUEST:
        printf(" v=%s", vstr(m->data.decide_request.value));
        break;
    default:
        break;
    }
    printf(")");
}

static void node_print(const World *w, int i)
{
    const PaxosServerAttribute *a = &w->node[i].attribute;
    const PaxosProposer *p = &a->proposer;
    printf("  %s: n_p=%lld n_a=%lld v_a=%s agreed=%s | prop n=%lld phase=%s val=%s succ=%lld resp=%lld sess=%lld init=%s\n",
           NAME[i], (long long)a->n_p, (long long)a->n_a, vstr(a->v_a), vstr(a->agreed_value),
           (long long)p->n, paxos_phase_name(p->phase), vstr(p->value),
           (long long)p->success_count, (long long)p->response_count, (long long)p->session_id,
           vstr(p->initial_value));
}

static void world_print(const World *w)
{
    for (int i = 0; i < 3; i++) {
        node_print(w, i);
    }
}

static void world_init(World *w, const char *init[3])
{
    memset(w, 0, sizeof *w);
    h_init_addrs();
    for (int i = 0; i < 3; i++) {
        PaxosStatus st = paxos_new_server(&w->node[i], ADDR, 3, i, V(init[i]));
        if (st != PAXOS_OK) {
            printf("paxos_new_server failed\n");
            exit(2);
        }
    }
}

/* Number of acceptors whose history contains (n, v). */
static int acc_count(const World *w, PaxosInt n, PaxosValue v)
{
    int c = 0;
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < w->nacc[i]; k++) {
            if (w->acc[i][k].n == n && paxos_value_equals(w->acc[i][k].v, v)) {
                c++;
                break;
            }
        }
    }
    return c;
}

/* Q2a: v is chosen when some (n, v) was accepted by a majority (>= 2). */
static bool is_chosen(const World *w, PaxosValue v)
{
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < w->nacc[i]; k++) {
            if (paxos_value_equals(w->acc[i][k].v, v) && acc_count(w, w->acc[i][k].n, v) >= 2) {
                return true;
            }
        }
    }
    return false;
}

static void violation(World *w, const char *what)
{
    w->violations++;
    printf("  VIOLATION %s\n", what);
}

/* Append the outbox of node i to the pool; check Q5b on DecideRequests. */
static void take_outbox(World *w, int i)
{
    PaxosMessageList l = paxos_handler_response(&w->node[i]);
    bool decide_checked = false;
    for (size_t k = 0; k < l.count; k++) {
        if (w->npool >= MAXPOOL) {
            printf("pool overflow\n");
            exit(2);
        }
        w->pool[w->npool++] = l.items[k];
        if (w->verbose) {
            printf("    + ");
            msg_print(&l.items[k]);
            printf("\n");
        }
        if (l.items[k].kind == PAXOS_DECIDE_REQUEST && !decide_checked) {
            decide_checked = true;
            PaxosInt b = w->node[i].attribute.proposer.n;
            PaxosValue v = l.items[k].data.decide_request.value;
            int c = acc_count(w, b, v);
            printf("  [Q5b] %s broadcasts Decide(%s) in round n=%lld; acceptors that accepted (%lld,%s): %d of 3\n",
                   NAME[i], vstr(v), (long long)b, (long long)b, vstr(v), c);
            if (c < 2) {
                violation(w, "Q5b: DecideRequest sent without a majority having accepted (b, v)");
            }
        }
    }
    paxos_message_list_free(&l);
}

static void check_agreement(World *w)
{
    for (int i = 0; i < 3; i++) {
        for (int j = i + 1; j < 3; j++) {
            PaxosValue a = w->node[i].attribute.agreed_value;
            PaxosValue b = w->node[j].attribute.agreed_value;
            if (a.kind != PAXOS_VALUE_NIL && b.kind != PAXOS_VALUE_NIL && !paxos_value_equals(a, b)) {
                printf("  [Q2b] %s agreed %s but %s agreed %s\n", NAME[i], vstr(a), NAME[j], vstr(b));
                violation(w, "Q2b: nodes hold different agreed_value");
            }
        }
    }
}

static int count_chosen(const World *w, const char **vals, int nvals)
{
    int c = 0;
    for (int k = 0; k < nvals; k++) {
        if (is_chosen(w, V(vals[k]))) {
            c++;
        }
    }
    return c;
}

static void timer(World *w, int i)
{
    PaxosSuccessors out;
    PaxosStatus st = paxos_trigger_timer(&w->node[i], &out);
    if (st != PAXOS_OK || out.count != 1) {
        printf("timer on %s: status %d count %zu\n", NAME[i], st, out.count);
        exit(2);
    }
    if (w->verbose) {
        printf("  step: timer %s\n", NAME[i]);
    }
    w->node[i] = out.nodes[0]; /* old state intentionally not freed */
    take_outbox(w, i);
}

/* Find the first pending message matching kind/from/to (from/to = -1: any). */
static int find(const World *w, PaxosMessageKind kind, int from, int to)
{
    for (int k = 0; k < w->npool; k++) {
        const PaxosMessage *m = &w->pool[k];
        if (m->kind == kind && (from < 0 || addr_idx(m->from) == from) &&
            (to < 0 || addr_idx(m->to) == to)) {
            return k;
        }
    }
    return -1;
}

static void pool_remove(World *w, int k)
{
    w->pool[k] = w->pool[--w->npool];
}

static void drop(World *w, int k)
{
    if (addr_idx(w->pool[k].from) == addr_idx(w->pool[k].to)) {
        printf("drop: a message a node sends to itself cannot be dropped\n");
        exit(2);
    }
    if (w->verbose) {
        printf("  step: drop ");
        msg_print(&w->pool[k]);
        printf("\n");
    }
    pool_remove(w, k);
}

/*
 * Deliver pool[k]. keep = duplication (copy stays in the pool, only allowed
 * when sender != receiver). pick selects the successor (clamped).
 * Returns the number of successors the handler offered.
 */
static size_t deliver_pick(World *w, int k, bool keep, int pick)
{
    if (k < 0 || k >= w->npool) {
        printf("deliver: no such message\n");
        exit(2);
    }
    PaxosMessage m = w->pool[k];
    int to = addr_idx(m.to), from = addr_idx(m.from);
    if (keep && to == from) {
        printf("deliver: self messages cannot be duplicated\n");
        exit(2);
    }
    if (!keep) {
        pool_remove(w, k);
    }
    if (w->verbose) {
        printf("  step: deliver%s ", keep ? "(dup)" : "");
        msg_print(&m);
        printf("\n");
    }
    PaxosValue before = w->node[to].attribute.agreed_value;
    PaxosSuccessors out;
    PaxosStatus st = paxos_message_handler(&w->node[to], &m, &out);
    if (st != PAXOS_OK) {
        printf("handler status %d\n", st);
        exit(2);
    }
    size_t n = out.count;
    if (n == 0) {
        return 0;
    }
    if (pick >= (int)n) {
        pick = (int)n - 1;
    }
    w->node[to] = out.nodes[pick]; /* other successor and old state not freed */
    if (m.kind == PAXOS_ACCEPT_REQUEST) {
        /* Ghost: record acceptance if the reply says ok. */
        PaxosMessageList *r = &w->node[to].response;
        if (r->count == 1 && r->items[0].kind == PAXOS_ACCEPT_RESPONSE && r->items[0].data.accept_response.ok) {
            if (w->nacc[to] < MAXACC) {
                w->acc[to][w->nacc[to]].n = m.data.accept_request.n;
                w->acc[to][w->nacc[to]].v = m.data.accept_request.value;
                w->nacc[to]++;
            }
        }
    }
    if (m.kind == PAXOS_DECIDE_REQUEST) {
        PaxosValue now = w->node[to].attribute.agreed_value;
        bool ch = is_chosen(w, now);
        printf("  [Q5a] %s learns %s; chosen already: %s\n", NAME[to], vstr(now), ch ? "yes" : "NO");
        if (!ch) {
            violation(w, "Q5a: node learned a value that is not chosen");
        }
        if (before.kind != PAXOS_VALUE_NIL && !paxos_value_equals(before, now)) {
            printf("  [Q4] %s agreed_value changed %s -> %s\n", NAME[to], vstr(before), vstr(now));
            violation(w, "Q4: agreed_value changed");
        }
        if (now.kind == PAXOS_VALUE_NIL) {
            violation(w, "Q3: learned nil");
        }
    }
    take_outbox(w, to);
    check_agreement(w);
    return n;
}

static size_t deliver(World *w, int k)
{
    return deliver_pick(w, k, false, 0);
}

#define MUST(k) ((k) >= 0 ? (k) : (printf("missing message at line %d\n", __LINE__), exit(2), 0))

#endif
