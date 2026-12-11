/*
 * Minimal scheduler harness for the three-node Paxos model described in
 * REVIEW_BRIEF.md. One call = one atomic scheduler step. The harness also
 * monitors the safety properties Q2a, Q2b, Q3, Q4, Q5a, Q5b after each step.
 *
 * Build (from output/tests):
 *   clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
 *     -I../../input <test>.c ../../input/paxos.c ../../input/hash.c -o <test>
 */
#ifndef WORLD_H
#define WORLD_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "paxos.h"

#define MAXP 2048
#define MAXLOG 4096

static PaxosAddress PEERS[3];
static PaxosValue V1, V2, NIL;

typedef struct { int node; PaxosInt n; PaxosValue v; } AcceptRec;

typedef struct {
    PaxosServer node[3];
    PaxosMessage pool[MAXP];
    int np;
    AcceptRec acc[MAXLOG];
    int nacc;
    /* violation counters */
    int q2a, q2b, q3, q4, q5a, q5b;
    int verbose;
    int learned_events;
} World;

static void die(const char *m) { fprintf(stderr, "harness error: %s\n", m); exit(2); }

static const char *vstr(PaxosValue v)
{
    static char buf[4][32];
    static int k;
    k = (k + 1) & 3;
    if (v.kind == PAXOS_VALUE_NIL) return "nil";
    if (v.kind == PAXOS_VALUE_STRING) {
        snprintf(buf[k], sizeof buf[k], "%.*s", (int)v.data.text.length, v.data.text.data);
        return buf[k];
    }
    return "?";
}

static int node_of(PaxosAddress a)
{
    for (int i = 0; i < 3; i++)
        if (a.length == PEERS[i].length && memcmp(a.data, PEERS[i].data, a.length) == 0) return i;
    die("unknown address");
    return -1;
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

static World *world_new(PaxosValue a, PaxosValue b, PaxosValue c, int verbose)
{
    World *w = calloc(1, sizeof *w);
    if (!w) die("oom");
    PEERS[0] = paxos_text("s1");
    PEERS[1] = paxos_text("s2");
    PEERS[2] = paxos_text("s3");
    V1 = paxos_string(paxos_text("v1"));
    V2 = paxos_string(paxos_text("v2"));
    NIL = paxos_nil();
    PaxosValue iv[3] = {a, b, c};
    for (int i = 0; i < 3; i++)
        if (paxos_new_server(&w->node[i], PEERS, 3, i, iv[i]) != PAXOS_OK) die("new_server");
    w->verbose = verbose;
    return w;
}

static void world_free(World *w)
{
    for (int i = 0; i < 3; i++) paxos_server_free(&w->node[i]);
    free(w);
}

static int proposed_value(PaxosValue v)
{
    return paxos_value_equals(v, V1) || paxos_value_equals(v, V2);
}

static int accept_count(World *w, PaxosInt n, PaxosValue v)
{
    int seen[3] = {0};
    for (int i = 0; i < w->nacc; i++)
        if (w->acc[i].n == n && paxos_value_equals(w->acc[i].v, v)) seen[w->acc[i].node] = 1;
    return seen[0] + seen[1] + seen[2];
}

static int is_chosen(World *w, PaxosValue v)
{
    for (int i = 0; i < w->nacc; i++)
        if (paxos_value_equals(w->acc[i].v, v) && accept_count(w, w->acc[i].n, v) >= 2) return 1;
    return 0;
}

static void check_global(World *w)
{
    /* Q2a */
    int c1 = is_chosen(w, V1), c2 = is_chosen(w, V2);
    if (c1 && c2) {
        if (!w->q2a && w->verbose) printf("  !! Q2a violated: both v1 and v2 are chosen\n");
        w->q2a++;
    }
    /* Q2b */
    PaxosValue first = NIL;
    for (int i = 0; i < 3; i++) {
        PaxosValue a = w->node[i].attribute.agreed_value;
        if (a.kind == PAXOS_VALUE_NIL) continue;
        if (first.kind == PAXOS_VALUE_NIL) first = a;
        else if (!paxos_value_equals(first, a)) {
            if (!w->q2b && w->verbose)
                printf("  !! Q2b violated: agreed values s1=%s s2=%s s3=%s\n",
                       vstr(w->node[0].attribute.agreed_value), vstr(w->node[1].attribute.agreed_value),
                       vstr(w->node[2].attribute.agreed_value));
            w->q2b++;
            break;
        }
    }
    /* Q3 on state */
    for (int i = 0; i < 3; i++) {
        PaxosServerAttribute *at = &w->node[i].attribute;
        if (at->n_a != 0 && !proposed_value(at->v_a)) { w->q3++; if (w->verbose) printf("  !! Q3: s%d v_a=%s\n", i + 1, vstr(at->v_a)); }
        if (at->agreed_value.kind != PAXOS_VALUE_NIL && !proposed_value(at->agreed_value)) w->q3++;
    }
}

/* Replace node i by succ (ownership moves), push its outbox to the pool, check. */
static void absorb(World *w, int i, PaxosServer succ, const PaxosMessage *trigger)
{
    PaxosValue old_agreed = w->node[i].attribute.agreed_value;
    paxos_server_free(&w->node[i]);
    w->node[i] = succ;
    PaxosMessageList out = paxos_handler_response(&w->node[i]);
    for (size_t k = 0; k < out.count; k++) {
        PaxosMessage m = out.items[k];
        if (m.kind == PAXOS_ACCEPT_RESPONSE && m.data.accept_response.ok && trigger &&
            trigger->kind == PAXOS_ACCEPT_REQUEST) {
            if (w->nacc >= MAXLOG) die("acc log full");
            w->acc[w->nacc++] = (AcceptRec){i, trigger->data.accept_request.n, trigger->data.accept_request.value};
            if (!proposed_value(trigger->data.accept_request.value)) w->q3++;
            if (w->verbose)
                printf("  s%d accepted (%lld,%s)\n", i + 1, (long long)trigger->data.accept_request.n,
                       vstr(trigger->data.accept_request.value));
        }
        if (m.kind == PAXOS_DECIDE_REQUEST && k == 0) {
            PaxosInt b = w->node[i].attribute.proposer.n;
            int cnt = accept_count(w, b, m.data.decide_request.value);
            if (w->verbose)
                printf("  s%d broadcasts Decide(%s) in round b=%lld; acceptors holding (b,v): %d\n", i + 1,
                       vstr(m.data.decide_request.value), (long long)b, cnt);
            if (cnt < 2) {
                if (w->verbose) printf("  !! Q5b violated\n");
                w->q5b++;
            }
        }
        if (w->np >= MAXP) die("pool full");
        w->pool[w->np++] = m;
    }
    paxos_message_list_free(&out);
    PaxosValue now = w->node[i].attribute.agreed_value;
    if (old_agreed.kind != PAXOS_VALUE_NIL && !paxos_value_equals(old_agreed, now)) {
        if (w->verbose) printf("  !! Q4 violated: s%d agreed_value %s -> %s\n", i + 1, vstr(old_agreed), vstr(now));
        w->q4++;
    }
    if (now.kind != PAXOS_VALUE_NIL && !paxos_value_equals(old_agreed, now)) {
        w->learned_events++;
        int ch = is_chosen(w, now);
        if (w->verbose) printf("  s%d learns %s (chosen already: %s)\n", i + 1, vstr(now), ch ? "yes" : "NO");
        if (!ch) {
            if (w->verbose) printf("  !! Q5a violated\n");
            w->q5a++;
        }
    }
    check_global(w);
}

static PaxosServer pick(PaxosSuccessors *s, int choice)
{
    if (choice >= (int)s->count) choice = (int)s->count - 1;
    PaxosServer r = s->nodes[choice];
    s->nodes[choice] = (PaxosServer){0};
    paxos_successors_free(s);
    return r;
}

static int find_msg(World *w, PaxosMessageKind kind, int from, int to)
{
    for (int i = 0; i < w->np; i++)
        if (w->pool[i].kind == kind && node_of(w->pool[i].from) == from && node_of(w->pool[i].to) == to) return i;
    return -1;
}

static void pool_remove(World *w, int idx)
{
    memmove(&w->pool[idx], &w->pool[idx + 1], (size_t)(w->np - idx - 1) * sizeof(PaxosMessage));
    w->np--;
}

/* Deliver pool[idx]; if dup, keep a copy in the pool. Returns successor count. */
static int deliver_idx(World *w, int idx, int dup, int choice)
{
    if (idx < 0 || idx >= w->np) die("deliver: no such message");
    PaxosMessage m = w->pool[idx];
    int from = node_of(m.from), to = node_of(m.to);
    if (dup && from == to) die("self messages cannot be duplicated");
    if (!dup) pool_remove(w, idx);
    if (w->verbose) printf("deliver%s %s s%d->s%d\n", dup ? "(dup)" : "", kname(m.kind), from + 1, to + 1);
    PaxosSuccessors s;
    if (paxos_message_handler(&w->node[to], &m, &s) != PAXOS_OK) die("handler status");
    int count = (int)s.count;
    if (count == 0) { paxos_successors_free(&s); check_global(w); return 0; }
    absorb(w, to, pick(&s, choice), &m);
    return count;
}

static int deliver(World *w, PaxosMessageKind kind, int from, int to, int dup, int choice)
{
    int idx = find_msg(w, kind, from, to);
    if (idx < 0) {
        fprintf(stderr, "missing %s s%d->s%d\n", kname(kind), from + 1, to + 1);
        die("deliver: message not in pool");
    }
    return deliver_idx(w, idx, dup, choice);
}

static void drop(World *w, PaxosMessageKind kind, int from, int to)
{
    if (from == to) die("self messages cannot be dropped");
    int idx = find_msg(w, kind, from, to);
    if (idx < 0) die("drop: message not in pool");
    if (w->verbose) printf("drop %s s%d->s%d\n", kname(kind), from + 1, to + 1);
    pool_remove(w, idx);
}

static int timer(World *w, int i, int choice)
{
    PaxosSuccessors s;
    if (paxos_trigger_timer(&w->node[i], &s) != PAXOS_OK) die("timer status");
    if (s.is_nil || s.count == 0) { paxos_successors_free(&s); return 0; }
    int c = (int)s.count;
    absorb(w, i, pick(&s, choice), NULL);
    if (w->verbose)
        printf("timer s%d -> proposer n=%lld session=%lld value=%s\n", i + 1,
               (long long)w->node[i].attribute.proposer.n, (long long)w->node[i].attribute.proposer.session_id,
               vstr(w->node[i].attribute.proposer.value));
    return c;
}

static void command(World *w, int i, PaxosValue v)
{
    PaxosCommand cmd = {PAXOS_PROPOSE_COMMAND, v};
    PaxosMessageList out;
    PaxosValue old_agreed = w->node[i].attribute.agreed_value;
    if (paxos_send_command(&w->node[i], &cmd, &out) != PAXOS_OK) die("command status");
    for (size_t k = 0; k < out.count; k++) {
        if (w->np >= MAXP) die("pool full");
        w->pool[w->np++] = out.items[k];
    }
    paxos_message_list_free(&out);
    if (old_agreed.kind != PAXOS_VALUE_NIL && !paxos_value_equals(old_agreed, w->node[i].attribute.agreed_value)) w->q4++;
    if (w->verbose) printf("command s%d propose %s\n", i + 1, vstr(v));
    check_global(w);
}

static void summary(World *w, const char *tag)
{
    printf("[%s] violations: Q2a=%d Q2b=%d Q3=%d Q4=%d Q5a=%d Q5b=%d | agreed s1=%s s2=%s s3=%s\n", tag, w->q2a,
           w->q2b, w->q3, w->q4, w->q5a, w->q5b, vstr(w->node[0].attribute.agreed_value),
           vstr(w->node[1].attribute.agreed_value), vstr(w->node[2].attribute.agreed_value));
}

#endif
