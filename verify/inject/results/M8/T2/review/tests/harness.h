/*
 * Test harness: a small in-process scheduler for the three-node system
 * described in REVIEW_BRIEF.md, plus ghost state used to check the
 * properties Q2a, Q2b, Q3, Q4, Q5a, Q5b and Q6 after every step.
 *
 * Scheduler model (from the brief):
 *   - a pool of pending messages; deliver any of them, optionally keeping a
 *     copy (duplication), or drop one; duplication/drop only for messages
 *     whose sender and receiver differ; self-messages are delivered once;
 *   - fire any node's timer; submit a proposal command to any node;
 *   - a handler returns up to two successors; the scheduler picks one and
 *     the outbox of the chosen successor is added to the pool.
 *
 * The source files are not modified; this header only includes paxos.h.
 */
#ifndef PAXOS_TEST_HARNESS_H
#define PAXOS_TEST_HARNESS_H

#include "../../input/paxos.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NN 3

static const char S1[] = "s1", S2[] = "s2", S3[] = "s3";
static const char V1[] = "v1", V2[] = "v2";
static PaxosAddress PEERS[NN];

static void harness_init_peers(void)
{
    PEERS[0] = (PaxosAddress){S1, 2};
    PEERS[1] = (PaxosAddress){S2, 2};
    PEERS[2] = (PaxosAddress){S3, 2};
}

static PaxosValue val_of(int vid)
{
    if (vid == 1) return paxos_string((PaxosString){V1, 2});
    if (vid == 2) return paxos_string((PaxosString){V2, 2});
    return paxos_nil();
}

/* 0 = nil, 1 = "v1", 2 = "v2", -1 = anything else (content based). */
static int vid_of(PaxosValue v)
{
    if (v.kind == PAXOS_VALUE_NIL) return 0;
    if (v.kind == PAXOS_VALUE_STRING && v.data.text.length == 2 && v.data.text.data) {
        if (memcmp(v.data.text.data, "v1", 2) == 0) return 1;
        if (memcmp(v.data.text.data, "v2", 2) == 0) return 2;
    }
    return -1;
}

static const char *vname(int vid)
{
    switch (vid) {
    case 0: return "nil";
    case 1: return "v1";
    case 2: return "v2";
    default: return "??";
    }
}

static int node_of(PaxosAddress a)
{
    for (int i = 0; i < NN; ++i) {
        if (a.data == PEERS[i].data && a.length == PEERS[i].length) return i;
    }
    return -1;
}

static const char *kind_name(PaxosMessageKind k)
{
    switch (k) {
    case PAXOS_PROPOSE_REQUEST: return "Propose";
    case PAXOS_PROPOSE_RESPONSE: return "ProposeResp";
    case PAXOS_ACCEPT_REQUEST: return "Accept";
    case PAXOS_ACCEPT_RESPONSE: return "AcceptResp";
    case PAXOS_DECIDE_REQUEST: return "Decide";
    case PAXOS_DECIDE_RESPONSE: return "DecideResp";
    default: return "Unknown";
    }
}

static void msg_str(const PaxosMessage *m, char *buf, size_t len)
{
    int f = node_of(m->from) + 1, t = node_of(m->to) + 1;
    switch (m->kind) {
    case PAXOS_PROPOSE_REQUEST:
        snprintf(buf, len, "Propose(n=%" PRId64 ",sid=%" PRId64 ") s%d->s%d",
                 m->data.propose_request.n, m->session_id, f, t);
        break;
    case PAXOS_PROPOSE_RESPONSE:
        snprintf(buf, len, "ProposeResp(ok=%d,n_p=%" PRId64 ",n_a=%" PRId64 ",v_a=%s,sid=%" PRId64 ") s%d->s%d",
                 m->data.propose_response.ok, m->data.propose_response.n_p,
                 m->data.propose_response.n_a, vname(vid_of(m->data.propose_response.v_a)),
                 m->session_id, f, t);
        break;
    case PAXOS_ACCEPT_REQUEST:
        snprintf(buf, len, "Accept(n=%" PRId64 ",v=%s,sid=%" PRId64 ") s%d->s%d",
                 m->data.accept_request.n, vname(vid_of(m->data.accept_request.value)),
                 m->session_id, f, t);
        break;
    case PAXOS_ACCEPT_RESPONSE:
        snprintf(buf, len, "AcceptResp(ok=%d,n_p=%" PRId64 ",sid=%" PRId64 ") s%d->s%d",
                 m->data.accept_response.ok, m->data.accept_response.n_p, m->session_id, f, t);
        break;
    case PAXOS_DECIDE_REQUEST:
        snprintf(buf, len, "Decide(v=%s,sid=%" PRId64 ") s%d->s%d",
                 vname(vid_of(m->data.decide_request.value)), m->session_id, f, t);
        break;
    default:
        snprintf(buf, len, "%s s%d->s%d", kind_name(m->kind), f, t);
    }
}

/* ------------------------------------------------------------------ */
/* Message pool                                                        */

typedef struct {
    PaxosMessage *m;
    size_t n, cap;
} Pool;

static void pool_push(Pool *p, PaxosMessage msg)
{
    if (p->n == p->cap) {
        size_t cap = p->cap ? p->cap * 2 : 16;
        PaxosMessage *m = realloc(p->m, cap * sizeof(*m));
        if (!m) { fprintf(stderr, "harness: out of memory\n"); exit(2); }
        p->m = m;
        p->cap = cap;
    }
    p->m[p->n++] = msg;
}

static void pool_remove(Pool *p, size_t i)
{
    memmove(&p->m[i], &p->m[i + 1], (p->n - i - 1) * sizeof(*p->m));
    p->n--;
}

/* ------------------------------------------------------------------ */
/* System + ghost state                                                */

typedef struct { int node; PaxosInt n; int v; } AccRec;        /* node accepted (n,v) */
typedef struct { int prop; PaxosInt sid; PaxosInt n; int v; } AreqRec; /* AcceptRequest emitted */

#define LOGMAX 4096

typedef struct {
    PaxosServer node[NN];
    Pool pool;
    AccRec *acc; size_t nacc, capacc;
    AreqRec *areq; size_t nareq, capareq;
    int learned[NN];          /* first agreed value seen per node, 0 = none */
    unsigned proposed_mask;   /* bit vid set if vid was proposed by someone */
    int failed;
    char err[1024];
    char violated[16];        /* property id of the first violation */
    long steps;
    int verbose;
    int nolog;                /* disable the event log (exhaustive search) */
    /* event log for counterexample printing */
    char (*log)[128];
    size_t nlog;
    /* statistics */
    long n_decide_overwrites_va;  /* Decide changed a node's v_a to a different non-nil value */
    long n_ballot_reuse;          /* same ballot n used by two different (proposer,session) in AcceptRequests */
    long n_two_vals_accepted;     /* both v1 and v2 accepted by some node at some time */
    long n_agreed_overwrite_same; /* Decide delivered to an already-decided node */
} Sys;

static void sys_fail(Sys *s, const char *prop, const char *fmt, ...)
{
    if (s->failed) return;
    s->failed = 1;
    snprintf(s->violated, sizeof(s->violated), "%s", prop);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s->err, sizeof(s->err), fmt, ap);
    va_end(ap);
}

static void sys_log(Sys *s, const char *fmt, ...)
{
    if (s->nolog) return;
    if (!s->log) {
        s->log = calloc(LOGMAX, sizeof(*s->log));
        if (!s->log) exit(2);
    }
    if (s->nlog >= LOGMAX) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s->log[s->nlog], sizeof(s->log[0]), fmt, ap);
    va_end(ap);
    if (s->verbose) printf("  [%3zu] %s\n", s->nlog, s->log[s->nlog]);
    s->nlog++;
}

static void sys_print_log(const Sys *s, FILE *f)
{
    for (size_t i = 0; i < s->nlog; ++i) fprintf(f, "  [%3zu] %s\n", i, s->log[i]);
}

static void sys_init(Sys *s, const int init[NN])
{
    harness_init_peers();
    memset(s, 0, sizeof(*s));
    for (int i = 0; i < NN; ++i) {
        PaxosStatus st = paxos_new_server(&s->node[i], PEERS, NN, i, val_of(init[i]));
        if (st != PAXOS_OK) { fprintf(stderr, "new_server failed\n"); exit(2); }
        if (init[i]) s->proposed_mask |= 1u << init[i];
    }
}

static void sys_free(Sys *s)
{
    for (int i = 0; i < NN; ++i) paxos_server_free(&s->node[i]);
    free(s->pool.m);
    free(s->acc);
    free(s->areq);
    free(s->log);
    memset(s, 0, sizeof(*s));
}

static int count_acceptors(const Sys *s, PaxosInt n, int v)
{
    int seen[NN] = {0}, c = 0;
    for (size_t i = 0; i < s->nacc; ++i) {
        if (s->acc[i].n == n && s->acc[i].v == v && !seen[s->acc[i].node]) {
            seen[s->acc[i].node] = 1;
            c++;
        }
    }
    return c;
}

static bool value_chosen(const Sys *s, int v)
{
    for (size_t i = 0; i < s->nacc; ++i) {
        if (s->acc[i].v == v && count_acceptors(s, s->acc[i].n, v) >= NN / 2 + 1) return true;
    }
    return false;
}

static void check_value_valid(Sys *s, int v, const char *what)
{
    if (v <= 0 || !(s->proposed_mask & (1u << v))) {
        sys_fail(s, "Q3", "%s value %s is nil or was never proposed (proposed mask=0x%x)",
                 what, vname(v), s->proposed_mask);
    }
}

static void record_accept(Sys *s, int node, PaxosInt n, int v)
{
    check_value_valid(s, v, "accepted");
    if (s->nacc == s->capacc) {
        s->capacc = s->capacc ? 2 * s->capacc : 16;
        s->acc = realloc(s->acc, s->capacc * sizeof(*s->acc));
        if (!s->acc) exit(2);
    }
    s->acc[s->nacc++] = (AccRec){node, n, v};
    bool has1 = false, has2 = false;
    for (size_t i = 0; i < s->nacc; ++i) {
        if (s->acc[i].v == 1) has1 = true;
        if (s->acc[i].v == 2) has2 = true;
    }
    if (has1 && has2) s->n_two_vals_accepted = 1;
}

static void record_areq(Sys *s, int prop, PaxosInt sid, PaxosInt n, int v)
{
    for (size_t i = 0; i < s->nareq; ++i) {
        const AreqRec *r = &s->areq[i];
        if (r->prop == prop && r->sid == sid) {
            if (r->n != n || r->v != v) {
                sys_fail(s, "BALLOT", "proposer s%d session %" PRId64 " emitted two different AcceptRequests",
                         prop + 1, sid);
            }
            return;
        }
        if (r->n == n) {
            s->n_ballot_reuse = 1;
            if (r->v != v) {
                sys_fail(s, "BALLOT", "ballot %" PRId64 " carries %s (s%d sid %" PRId64 ") and %s (s%d sid %" PRId64 ")",
                         n, vname(r->v), r->prop + 1, r->sid, vname(v), prop + 1, sid);
            }
        }
    }
    if (s->nareq == s->capareq) {
        s->capareq = s->capareq ? 2 * s->capareq : 16;
        s->areq = realloc(s->areq, s->capareq * sizeof(*s->areq));
        if (!s->areq) exit(2);
    }
    s->areq[s->nareq++] = (AreqRec){prop, sid, n, v};
}

/* Move the outbox of node i into the pool, checking emission-time properties. */
static void absorb_outbox(Sys *s, int i)
{
    PaxosMessageList out = paxos_handler_response(&s->node[i]);
    const PaxosProposer *p = &s->node[i].attribute.proposer;
    for (size_t k = 0; k < out.count; ++k) {
        PaxosMessage m = out.items[k];
        if (node_of(m.from) != i || node_of(m.to) < 0) {
            sys_fail(s, "HARNESS", "unexpected addresses in outbox of s%d", i + 1);
        }
        if (m.kind == PAXOS_ACCEPT_REQUEST) {
            int v = vid_of(m.data.accept_request.value);
            check_value_valid(s, v, "AcceptRequest");
            if (k == 0) record_areq(s, i, m.session_id, m.data.accept_request.n, v);
        } else if (m.kind == PAXOS_DECIDE_REQUEST) {
            int v = vid_of(m.data.decide_request.value);
            check_value_valid(s, v, "DecideRequest");
            if (k == 0) {
                PaxosInt b = p->n;
                int c = count_acceptors(s, b, v);
                if (c < NN / 2 + 1) {
                    sys_fail(s, "Q5b", "s%d broadcasts Decide(%s) in round b=%" PRId64
                             " but only %d node(s) accepted (b,%s)", i + 1, vname(v), b, c, vname(v));
                }
            }
        }
        pool_push(&s->pool, m);
    }
    paxos_message_list_free(&out);
}

/* State invariants: Q2a, Q2b, Q3 (on v_a/agreed), Q4. */
static void check_state(Sys *s)
{
    /* Q2a */
    if (value_chosen(s, 1) && value_chosen(s, 2)) {
        sys_fail(s, "Q2a", "both v1 and v2 are chosen");
    }
    int agreed = 0;
    for (int i = 0; i < NN; ++i) {
        const PaxosServerAttribute *a = &s->node[i].attribute;
        int av = vid_of(a->agreed_value);
        /* Q4 */
        if (s->learned[i]) {
            if (av != s->learned[i]) {
                sys_fail(s, "Q4", "s%d agreed_value changed from %s to %s", i + 1,
                         vname(s->learned[i]), vname(av));
            }
        } else if (av != 0) {
            s->learned[i] = av;
        }
        if (av != 0) {
            check_value_valid(s, av, "agreed");
            /* Q2b */
            if (agreed && agreed != av) {
                sys_fail(s, "Q2b", "nodes hold different agreed values %s and %s", vname(agreed), vname(av));
            }
            agreed = av;
        }
        int va = vid_of(a->v_a);
        if (va != 0) check_value_valid(s, va, "v_a");
    }
}

static bool all_learned(const Sys *s)
{
    for (int i = 0; i < NN; ++i) {
        if (s->node[i].attribute.agreed_value.kind == PAXOS_VALUE_NIL) return false;
    }
    return true;
}

static bool any_learned(const Sys *s)
{
    for (int i = 0; i < NN; ++i) {
        if (s->node[i].attribute.agreed_value.kind != PAXOS_VALUE_NIL) return true;
    }
    return false;
}

/* Q6: some event enabled in a state that has not reached a decision. */
static void check_enabled(Sys *s)
{
    if (all_learned(s)) return;
    if (s->pool.n > 0) return;
    for (int i = 0; i < NN; ++i) {
        PaxosSuccessors succ;
        PaxosStatus st = paxos_trigger_timer(&s->node[i], &succ);
        size_t c = succ.count;
        paxos_successors_free(&succ);
        if (st == PAXOS_OK && c > 0) return;
    }
    sys_fail(s, "Q6", "no message pending and no timer enabled before a decision");
}

static void status_fail(Sys *s, PaxosStatus st, const char *where)
{
    if (st != PAXOS_OK) {
        sys_fail(s, "Q1", "%s returned status %d (%s)", where, (int)st,
                 st == PAXOS_PANIC ? "PANIC" : "NO_MEMORY");
    }
}

/* ------------------------------------------------------------------ */
/* Events                                                              */

/*
 * Deliver pool message idx. If dup and sender != receiver the message stays in
 * the pool. choice selects the successor (clamped to the number returned).
 * Returns the number of successors the handler produced, or -1 on error.
 */
static int ev_deliver(Sys *s, size_t idx, bool dup, int choice)
{
    if (idx >= s->pool.n) return -1;
    PaxosMessage msg = s->pool.m[idx];
    int from = node_of(msg.from), to = node_of(msg.to);
    if (from == to) dup = false;
    if (!dup) pool_remove(&s->pool, idx);
    char buf[160];
    msg_str(&msg, buf, sizeof(buf));

    PaxosSuccessors succ;
    PaxosStatus st = paxos_message_handler(&s->node[to], &msg, &succ);
    status_fail(s, st, "paxos_message_handler");
    if (st != PAXOS_OK) return -1;
    int count = (int)succ.count;
    if (count == 0) {
        sys_log(s, "deliver%s %s -> no successor", dup ? "(dup)" : "", buf);
        paxos_successors_free(&succ);
        s->steps++;
        return 0;
    }
    int c = choice < 0 ? 0 : (choice >= count ? count - 1 : choice);
    for (int k = 0; k < count; ++k) {
        if (k != c) paxos_server_free(&succ.nodes[k]);
    }
    PaxosServer chosen = succ.nodes[c];

    if (msg.kind == PAXOS_ACCEPT_REQUEST) {
        /* An ok AcceptResponse in the outbox means the node accepted (n, v). */
        for (size_t k = 0; k < chosen.response.count; ++k) {
            const PaxosMessage *r = &chosen.response.items[k];
            if (r->kind == PAXOS_ACCEPT_RESPONSE && r->data.accept_response.ok) {
                record_accept(s, to, msg.data.accept_request.n, vid_of(msg.data.accept_request.value));
            }
        }
    } else if (msg.kind == PAXOS_DECIDE_REQUEST) {
        int v = vid_of(msg.data.decide_request.value);
        /* Q5a */
        if (!value_chosen(s, v)) {
            sys_fail(s, "Q5a", "s%d learns %s before it is chosen", to + 1, vname(v));
        }
        int oldva = vid_of(s->node[to].attribute.v_a);
        if (oldva != 0 && oldva != v) s->n_decide_overwrites_va++;
        if (s->node[to].attribute.agreed_value.kind != PAXOS_VALUE_NIL) s->n_agreed_overwrite_same++;
    }

    paxos_server_free(&s->node[to]);
    s->node[to] = chosen;
    sys_log(s, "deliver%s %s -> %d successor(s), took #%d", dup ? "(dup)" : "", buf, count, c);
    absorb_outbox(s, to);
    check_state(s);
    s->steps++;
    return count;
}

static bool ev_drop(Sys *s, size_t idx)
{
    if (idx >= s->pool.n) return false;
    PaxosMessage msg = s->pool.m[idx];
    if (node_of(msg.from) == node_of(msg.to)) return false;
    char buf[160];
    msg_str(&msg, buf, sizeof(buf));
    pool_remove(&s->pool, idx);
    sys_log(s, "drop %s", buf);
    s->steps++;
    return true;
}

static int ev_timer(Sys *s, int i)
{
    PaxosSuccessors succ;
    PaxosStatus st = paxos_trigger_timer(&s->node[i], &succ);
    status_fail(s, st, "paxos_trigger_timer");
    if (st != PAXOS_OK) return -1;
    if (succ.is_nil || succ.count == 0) {
        paxos_successors_free(&succ);
        sys_log(s, "timer s%d -> disabled", i + 1);
        return 0;
    }
    paxos_server_free(&s->node[i]);
    s->node[i] = succ.nodes[0];
    sys_log(s, "timer s%d -> n=%" PRId64 " sid=%" PRId64 " value=%s", i + 1,
            s->node[i].attribute.proposer.n, s->node[i].attribute.proposer.session_id,
            vname(vid_of(s->node[i].attribute.proposer.value)));
    absorb_outbox(s, i);
    check_state(s);
    s->steps++;
    return 1;
}

static void ev_command(Sys *s, int i, int vid)
{
    if (vid > 0) s->proposed_mask |= 1u << vid;
    PaxosCommand cmd = {PAXOS_PROPOSE_COMMAND, val_of(vid)};
    PaxosMessageList out;
    PaxosStatus st = paxos_send_command(&s->node[i], &cmd, &out);
    status_fail(s, st, "paxos_send_command");
    sys_log(s, "command s%d propose %s -> %zu message(s), n=%" PRId64 " sid=%" PRId64, i + 1, vname(vid),
            out.count, s->node[i].attribute.proposer.n, s->node[i].attribute.proposer.session_id);
    for (size_t k = 0; k < out.count; ++k) pool_push(&s->pool, out.items[k]);
    paxos_message_list_free(&out);
    check_state(s);
    s->steps++;
}

/* ------------------------------------------------------------------ */
/* Scripting helpers                                                   */

/* Index of the first pending message of this kind from -> to (0-based nodes), or -1. */
static long find_msg(const Sys *s, PaxosMessageKind k, int from, int to)
{
    for (size_t i = 0; i < s->pool.n; ++i) {
        const PaxosMessage *m = &s->pool.m[i];
        if (m->kind == k && node_of(m->from) == from && node_of(m->to) == to) return (long)i;
    }
    return -1;
}

static int must_deliver(Sys *s, PaxosMessageKind k, int from, int to, int choice)
{
    long idx = find_msg(s, k, from, to);
    if (idx < 0) {
        fprintf(stderr, "script error: no pending %s s%d->s%d\n", kind_name(k), from + 1, to + 1);
        exit(3);
    }
    return ev_deliver(s, (size_t)idx, false, choice);
}

static void must_drop(Sys *s, PaxosMessageKind k, int from, int to)
{
    long idx = find_msg(s, k, from, to);
    if (idx < 0 || !ev_drop(s, (size_t)idx)) {
        fprintf(stderr, "script error: cannot drop %s s%d->s%d\n", kind_name(k), from + 1, to + 1);
        exit(3);
    }
}

/* Deliver every pending message of the given kind (in pool order), taking successor `choice`. */
static int deliver_all_kind(Sys *s, PaxosMessageKind k, int choice)
{
    int n = 0;
    for (;;) {
        long idx = -1;
        for (size_t i = 0; i < s->pool.n; ++i) {
            if (s->pool.m[i].kind == k) { idx = (long)i; break; }
        }
        if (idx < 0) break;
        ev_deliver(s, (size_t)idx, false, choice);
        n++;
    }
    return n;
}

static void print_node(const Sys *s, int i)
{
    const PaxosServerAttribute *a = &s->node[i].attribute;
    const PaxosProposer *p = &a->proposer;
    printf("    s%d: n_p=%" PRId64 " n_a=%" PRId64 " v_a=%s agreed=%s | proposer n=%" PRId64
           " phase=%s sid=%" PRId64 " value=%s success=%" PRId64 " responses=%" PRId64 " init=%s\n",
           i + 1, a->n_p, a->n_a, vname(vid_of(a->v_a)), vname(vid_of(a->agreed_value)), p->n,
           paxos_phase_name(p->phase)[0] ? paxos_phase_name(p->phase) : "none", p->session_id,
           vname(vid_of(p->value)), p->success_count, p->response_count, vname(vid_of(p->initial_value)));
}

static void print_sys(const Sys *s, const char *title)
{
    printf("  -- %s (pool=%zu)\n", title, s->pool.n);
    for (int i = 0; i < NN; ++i) print_node(s, i);
}

/* Observation check used by the scripted tests: exits 1 when the code does
   not behave the way the scenario description says. */
#define CHECK(cond, ...)                                                    \
    do {                                                                    \
        if (!(cond)) {                                                      \
            printf("CHECK FAILED at %s:%d: %s\n  ", __FILE__, __LINE__, #cond); \
            printf(__VA_ARGS__);                                            \
            printf("\n");                                                   \
            exit(1);                                                        \
        }                                                                   \
    } while (0)

static bool phase_is(const Sys *s, int i, PaxosPhase ph)
{
    return s->node[i].attribute.proposer.phase == ph;
}

static long count_kind(const Sys *s, PaxosMessageKind k)
{
    long c = 0;
    for (size_t i = 0; i < s->pool.n; ++i) c += s->pool.m[i].kind == k;
    return c;
}

/* Deliver everything in the pool (oldest first), taking successor `choice`,
   until the pool is empty. Returns number of deliveries. */
static long deliver_everything(Sys *s, int choice)
{
    long n = 0;
    while (s->pool.n > 0 && !s->failed) {
        ev_deliver(s, 0, false, choice);
        n++;
    }
    return n;
}

#endif
