/* Minimal scheduler/network model for the three-node Paxos code under review.
 * One call = one atomic scheduler step, as described in REVIEW_BRIEF.md.
 * The harness also keeps a ghost history of accept events so that the
 * "chosen" predicate (Q2a, Q5a, Q5b) can be evaluated. */
#ifndef REVIEW_HARNESS_H
#define REVIEW_HARNESS_H

#include "paxos.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NNODES 3
#define POOL_CAP 4096
#define HIST_CAP 4096

static PaxosAddress PEERS[NNODES];
static const char *NAMES[NNODES] = {"s1", "s2", "s3"};

static PaxosValue NIL_V, V1, V2;

static void harness_globals(void)
{
    for (int i = 0; i < NNODES; i++) PEERS[i] = paxos_text(NAMES[i]);
    NIL_V = paxos_nil();
    V1 = paxos_string(paxos_text("v1"));
    V2 = paxos_string(paxos_text("v2"));
}

/* 0 = nil, 1 = v1, 2 = v2, 3 = anything else */
static int vid(PaxosValue v)
{
    if (v.kind == PAXOS_VALUE_NIL) return 0;
    if (paxos_value_equals(v, V1)) return 1;
    if (paxos_value_equals(v, V2)) return 2;
    return 3;
}
static const char *vname(PaxosValue v)
{
    static const char *n[] = {"nil", "v1", "v2", "?"};
    return n[vid(v)];
}

typedef struct { int node; PaxosInt n; int v; } AcceptRec;

typedef struct {
    PaxosServer node[NNODES];
    PaxosMessage pool[POOL_CAP];
    size_t npool;
    AcceptRec hist[HIST_CAP];
    size_t nhist;
    int proposed[4];        /* values ever proposed by some node */
    /* violation counters */
    long q2a, q2b, q3, q4, q5a, q5b, q6, same_n, learn_events, decide_bcasts;
    int verbose;
} Sys;

static void die_status(const char *what, PaxosStatus st)
{
    if (st != PAXOS_OK) {
        fprintf(stderr, "FATAL: %s returned status %d\n", what, (int)st);
        exit(2);
    }
}

static int idx_of(PaxosAddress a)
{
    for (int i = 0; i < NNODES; i++)
        if (a.length == PEERS[i].length && memcmp(a.data, PEERS[i].data, a.length) == 0) return i;
    return -1;
}

static void sys_init(Sys *s, PaxosValue init[NNODES])
{
    harness_globals();
    memset(s, 0, sizeof(*s));
    for (int i = 0; i < NNODES; i++) {
        die_status("paxos_new_server", paxos_new_server(&s->node[i], PEERS, NNODES, i, init[i]));
        s->proposed[vid(init[i])] = 1;
    }
}

static void sys_free(Sys *s)
{
    for (int i = 0; i < NNODES; i++) paxos_server_free(&s->node[i]);
}

static void pool_add(Sys *s, const PaxosMessage *m)
{
    if (s->npool >= POOL_CAP) { fprintf(stderr, "pool overflow\n"); exit(3); }
    s->pool[s->npool++] = *m;
}

static void pool_remove(Sys *s, size_t k)
{
    s->pool[k] = s->pool[--s->npool];
}

static int chosen(const Sys *s, PaxosInt n, int v)
{
    int seen[NNODES] = {0}, c = 0;
    for (size_t k = 0; k < s->nhist; k++)
        if (s->hist[k].n == n && s->hist[k].v == v && !seen[s->hist[k].node]) {
            seen[s->hist[k].node] = 1;
            c++;
        }
    return c * 2 > NNODES;
}

static int value_ever_chosen(const Sys *s, int v)
{
    for (size_t k = 0; k < s->nhist; k++)
        if (s->hist[k].v == v && chosen(s, s->hist[k].n, v)) return 1;
    return 0;
}

static void check_global(Sys *s)
{
    /* Q2a: at most one value chosen */
    int c1 = value_ever_chosen(s, 1), c2 = value_ever_chosen(s, 2);
    if (c1 && c2) s->q2a++;
    /* Q2b: all set agreed values equal */
    int first = -1;
    for (int i = 0; i < NNODES; i++) {
        int a = vid(s->node[i].attribute.agreed_value);
        if (a == 0) continue;
        if (first < 0) first = a;
        else if (a != first) { s->q2b++; break; }
    }
}

/* Replace node i by successor k of succ, moving its outbox into the pool.
 * `delivered` is the message that caused the step (or NULL). */
static void adopt(Sys *s, int i, PaxosSuccessors *succ, size_t k, const PaxosMessage *delivered)
{
    PaxosServer *nw = &succ->nodes[k];
    PaxosValue old_agreed = s->node[i].attribute.agreed_value;
    PaxosValue new_agreed = nw->attribute.agreed_value;
    PaxosMessageList out = paxos_handler_response(nw);

    for (size_t m = 0; m < out.count; m++) {
        const PaxosMessage *msg = &out.items[m];
        if (msg->kind == PAXOS_ACCEPT_RESPONSE && msg->data.accept_response.ok && delivered &&
            delivered->kind == PAXOS_ACCEPT_REQUEST) {
            AcceptRec r = {i, delivered->data.accept_request.n, vid(delivered->data.accept_request.value)};
            /* Q3: accepted value non-nil and proposed */
            if (r.v == 0 || r.v == 3 || !s->proposed[r.v]) s->q3++;
            for (size_t h = 0; h < s->nhist; h++)
                if (s->hist[h].n == r.n && s->hist[h].v != r.v) s->same_n++;
            if (s->nhist < HIST_CAP) s->hist[s->nhist++] = r;
        }
    }
    /* Q5b: a DecideRequest broadcast in round b with value v needs a majority on (b, v) */
    for (size_t m = 0; m < out.count; m++) {
        if (out.items[m].kind == PAXOS_DECIDE_REQUEST) {
            PaxosInt b = nw->attribute.proposer.n;
            int v = vid(out.items[m].data.decide_request.value);
            s->decide_bcasts++;
            if (!chosen(s, b, v)) s->q5b++;
            break;
        }
    }
    for (size_t m = 0; m < out.count; m++) pool_add(s, &out.items[m]);
    paxos_message_list_free(&out);

    /* Q4: once set, never changes, never cleared */
    if (vid(old_agreed) != 0 && !paxos_value_equals(old_agreed, new_agreed)) {
        s->q4++;
        if (s->verbose)
            printf("  Q4 VIOLATION at %s: agreed_value %s -> %s\n", NAMES[i], vname(old_agreed),
                   vname(new_agreed));
    }
    /* Q5a + Q3 on learning */
    if (vid(new_agreed) != 0 && !paxos_value_equals(old_agreed, new_agreed)) {
        s->learn_events++;
        int v = vid(new_agreed);
        if (v == 3 || !s->proposed[v]) s->q3++;
        if (!value_ever_chosen(s, v)) s->q5a++;
    }

    paxos_server_free(&s->node[i]);
    s->node[i] = *nw;
    *nw = (PaxosServer){0};
    paxos_successors_free(succ);
    check_global(s);
}

/* Deliver pool[k]. choice selects among successors (clamped). keep = duplicate. Returns
 * number of successors the handler produced. */
static size_t deliver_at(Sys *s, size_t k, size_t choice, int keep)
{
    PaxosMessage msg = s->pool[k];
    int to = idx_of(msg.to);
    if (!keep) pool_remove(s, k);
    PaxosSuccessors succ;
    die_status("paxos_message_handler", paxos_message_handler(&s->node[to], &msg, &succ));
    size_t cnt = succ.count;
    if (cnt == 0) { paxos_successors_free(&succ); return 0; }
    if (choice >= cnt) choice = cnt - 1;
    adopt(s, to, &succ, choice, &msg);
    return cnt;
}

static int find_msg(const Sys *s, PaxosMessageKind kind, int from, int to)
{
    for (size_t k = 0; k < s->npool; k++) {
        const PaxosMessage *m = &s->pool[k];
        if (m->kind == kind && idx_of(m->from) == from && idx_of(m->to) == to) return (int)k;
    }
    return -1;
}

/* Deliver the first pending message of the given kind/from/to; choice 0 = first successor
 * (the "advanced" one when the handler returns two). Aborts if there is none. */
static size_t deliver(Sys *s, PaxosMessageKind kind, int from, int to, size_t choice)
{
    int k = find_msg(s, kind, from, to);
    if (k < 0) {
        fprintf(stderr, "scenario error: no message kind=%d %s->%s\n", (int)kind, NAMES[from], NAMES[to]);
        exit(4);
    }
    return deliver_at(s, (size_t)k, choice, 0);
}

static void drop(Sys *s, PaxosMessageKind kind, int from, int to)
{
    int k = find_msg(s, kind, from, to);
    if (k < 0) { fprintf(stderr, "scenario error: nothing to drop\n"); exit(4); }
    pool_remove(s, (size_t)k);
}

/* Deliver every pending message of `kind` addressed from `from` (any recipient). */
static void deliver_all_from(Sys *s, PaxosMessageKind kind, int from)
{
    for (int to = 0; to < NNODES; to++)
        while (find_msg(s, kind, from, to) >= 0) deliver(s, kind, from, to, 0);
}
static void deliver_all_to(Sys *s, PaxosMessageKind kind, int to)
{
    for (int from = 0; from < NNODES; from++)
        while (find_msg(s, kind, from, to) >= 0) deliver(s, kind, from, to, 0);
}

static size_t fire_timer(Sys *s, int i)
{
    PaxosSuccessors succ;
    die_status("paxos_trigger_timer", paxos_trigger_timer(&s->node[i], &succ));
    size_t cnt = succ.count;
    if (cnt == 0) { if (!succ.is_nil) s->q6++; paxos_successors_free(&succ); return 0; }
    adopt(s, i, &succ, 0, NULL);
    return cnt;
}

static void command(Sys *s, int i, PaxosValue v)
{
    PaxosCommand c = {PAXOS_PROPOSE_COMMAND, v};
    PaxosMessageList out;
    PaxosValue old_agreed = s->node[i].attribute.agreed_value;
    s->proposed[vid(v)] = 1;
    die_status("paxos_send_command", paxos_send_command(&s->node[i], &c, &out));
    for (size_t m = 0; m < out.count; m++) pool_add(s, &out.items[m]);
    paxos_message_list_free(&out);
    if (vid(old_agreed) != 0 && !paxos_value_equals(old_agreed, s->node[i].attribute.agreed_value)) s->q4++;
    check_global(s);
}

static void dump(const Sys *s, const char *label)
{
    printf("[%s]\n", label);
    for (int i = 0; i < NNODES; i++) {
        const PaxosServerAttribute *a = &s->node[i].attribute;
        printf("  %s: n_p=%lld n_a=%lld v_a=%s agreed=%s | proposer n=%lld phase=%s value=%s session=%lld\n",
               NAMES[i], (long long)a->n_p, (long long)a->n_a, vname(a->v_a), vname(a->agreed_value),
               (long long)a->proposer.n, paxos_phase_name(a->proposer.phase), vname(a->proposer.value),
               (long long)a->proposer.session_id);
    }
}

static void print_counters(const Sys *s)
{
    printf("counters: Q2a=%ld Q2b=%ld Q3=%ld Q4=%ld Q5a=%ld Q5b=%ld Q6=%ld sameN=%ld learns=%ld decides=%ld\n",
           s->q2a, s->q2b, s->q3, s->q4, s->q5a, s->q5b, s->q6, s->same_n, s->learn_events, s->decide_bcasts);
}

/* Deliver every pending message (pool[0] first, first successor) until the pool is empty. */
static void drain(Sys *s)
{
    long guard = 0;
    while (s->npool > 0) {
        deliver_at(s, 0, 0, 0);
        if (++guard > 100000) { fprintf(stderr, "drain did not terminate\n"); exit(5); }
    }
}

#endif
