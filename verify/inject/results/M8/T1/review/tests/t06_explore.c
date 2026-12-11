/*
 * H6 / H7: exploration of the protocol LOGIC with the shared-buffer defect
 * (H1-H5) neutralised.
 *
 * Every library call receives a private, freshly allocated node state; after
 * the call the explorer stores the response bits a deep copy would have had
 * (unchanged / plus the sender's bit / all zero after an advance), and never
 * dereferences a buffer the library may have freed. The paxos sources are
 * used unmodified.
 *
 * Model (review brief): 3 nodes, values v1/v2, pool of pending messages.
 * A message between different nodes stays in the pool after delivery
 * (unbounded duplication; dropping or single delivery only removes
 * behaviours, so this is complete for the safety properties); a message a
 * node sends to itself is delivered exactly once. Timers fire at any time,
 * bounded by a per-node budget; commands (v1 or v2 to any node) bounded by a
 * global budget. Both successors of a handler are explored.
 *
 * The n_p field of PrepareResp/AcceptResp is stored as 0: handle_reply
 * (paxos.c:412-464) never reads it, so this merges messages that no handler
 * can tell apart.
 *
 * Checked on every transition: Q2a, Q2b, Q3, Q4, Q5a, Q5b; on every visited
 * state: Q6 (paxos_trigger_timer offers a successor on every node).
 *
 * usage: bin_t06_explore bfs    INIT TIMERS CMDS MAXSTATES
 *        bin_t06_explore random INIT TIMERS CMDS RUNS SEED MAXSTEPS
 *   INIT   = three chars from {1,2,-}: initial value of s1 s2 s3 (- = none)
 *   TIMERS = three digits: timer budget of s1 s2 s3
 *   CMDS   = global command budget
 * bfs: breadth-first, exhaustive up to MAXSTATES; reports the depth up to
 *      which the reachable state space is complete.
 * random: RUNS uniformly random schedules of at most MAXSTEPS events.
 */
#include "../../input/paxos.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXMSG 512
#define POOLW (MAXMSG / 64)

static PaxosAddress ADDR[3];
static PaxosString VTXT[3];
static PaxosServer TEMPLATE[3];

typedef struct {
    int8_t n_p, n_a, v_a, agreed;
    int8_t p_n, phase, n_a_max, value, succ, resp, bits, sess, init, timers;
} NodeEnc;

typedef struct {
    NodeEnc node[3];
    uint8_t cmds;
    uint8_t proposed; /* bit v-1: value v proposed by some node so far */
    uint32_t acc[3];  /* ghost: bit (n-1)*2 + (v-1) = acceptor accepted (n, v) */
    uint64_t pool[POOLW];
} State;

typedef struct {
    int8_t kind, from, to, ok;
    int8_t n, n_p, n_a, v;
    int64_t sess;
} MsgEnc;

static MsgEnc MSG[MAXMSG];
static int nmsg;
static int overflow;

typedef struct {
    State t;
    uint32_t ev;
} Succ;
static Succ *succbuf;
static size_t nsucc, capsucc;

/* BFS storage */
static State *states;
static uint32_t *parent;
static uint32_t *event;
static size_t nstates, maxstates;
static uint32_t *table;
static size_t tablesize;

/* random-walk path */
static int random_mode;
static uint32_t path[4096];
static int pathlen;

/* Harness sanity check only: MUTANT=1 forgets the response bits (as if the
 * proposer had no duplicate filter). Used to show the checker detects the
 * double-counting class of bug; it does not model the library. */
static int mutant;

static long viol[8];
static const char *VNAME[8] = {"Q2a", "Q2b", "Q3", "Q4", "Q5a", "Q5b", "Q6", "range"};
static int printed[8];
static long transitions;

static int8_t i8(int64_t x)
{
    if (x < -128 || x > 127) {
        fprintf(stderr, "value out of encodable range: %lld\n", (long long)x);
        exit(3);
    }
    return (int8_t)x;
}

static int vcode(PaxosValue v)
{
    if (v.kind == PAXOS_VALUE_NIL) {
        return 0;
    }
    for (int k = 1; k <= 2; k++) {
        if (paxos_value_equals(v, paxos_string(VTXT[k]))) {
            return k;
        }
    }
    fprintf(stderr, "unexpected value\n");
    exit(3);
}

static PaxosValue vdec(int c)
{
    return c == 0 ? paxos_nil() : paxos_string(VTXT[c]);
}

static int aidx(PaxosAddress a)
{
    for (int i = 0; i < 3; i++) {
        if (a.length == ADDR[i].length && memcmp(a.data, ADDR[i].data, a.length) == 0) {
            return i;
        }
    }
    fprintf(stderr, "unknown address\n");
    exit(3);
}

static int intern(const PaxosMessage *m)
{
    MsgEnc e;
    memset(&e, 0, sizeof e);
    e.kind = (int8_t)m->kind;
    e.from = (int8_t)aidx(m->from);
    e.to = (int8_t)aidx(m->to);
    e.sess = m->session_id;
    switch (m->kind) {
    case PAXOS_PROPOSE_REQUEST: e.n = i8(m->data.propose_request.n); break;
    case PAXOS_PROPOSE_RESPONSE:
        e.ok = m->data.propose_response.ok;
        e.n_p = 0; /* abstracted: handle_reply never reads propose_response.n_p */
        e.n_a = i8(m->data.propose_response.n_a);
        e.v = (int8_t)vcode(m->data.propose_response.v_a);
        break;
    case PAXOS_ACCEPT_REQUEST:
        e.n = i8(m->data.accept_request.n);
        e.v = (int8_t)vcode(m->data.accept_request.value);
        break;
    case PAXOS_ACCEPT_RESPONSE:
        e.ok = m->data.accept_response.ok;
        e.n_p = 0; /* abstracted: handle_reply never reads accept_response.n_p */
        break;
    case PAXOS_DECIDE_REQUEST: e.v = (int8_t)vcode(m->data.decide_request.value); break;
    default: fprintf(stderr, "unexpected message kind %d\n", m->kind); exit(3);
    }
    for (int k = 0; k < nmsg; k++) {
        if (memcmp(&MSG[k], &e, sizeof e) == 0) {
            return k;
        }
    }
    if (nmsg >= MAXMSG) {
        overflow = 1;
        return 0;
    }
    MSG[nmsg] = e;
    return nmsg++;
}

static PaxosMessage mdec(int id)
{
    const MsgEnc *e = &MSG[id];
    PaxosMessage m;
    memset(&m, 0, sizeof m);
    m.kind = (PaxosMessageKind)e->kind;
    m.from = ADDR[(int)e->from];
    m.to = ADDR[(int)e->to];
    m.session_id = e->sess;
    switch (m.kind) {
    case PAXOS_PROPOSE_REQUEST: m.data.propose_request.n = e->n; break;
    case PAXOS_PROPOSE_RESPONSE:
        m.data.propose_response.ok = e->ok;
        m.data.propose_response.n_p = e->n_p;
        m.data.propose_response.n_a = e->n_a;
        m.data.propose_response.v_a = vdec(e->v);
        break;
    case PAXOS_ACCEPT_REQUEST:
        m.data.accept_request.n = e->n;
        m.data.accept_request.value = vdec(e->v);
        break;
    case PAXOS_ACCEPT_RESPONSE:
        m.data.accept_response.ok = e->ok;
        m.data.accept_response.n_p = e->n_p;
        break;
    case PAXOS_DECIDE_REQUEST: m.data.decide_request.value = vdec(e->v); break;
    default: break;
    }
    return m;
}

/* Private, freshly allocated node state (deep). */
static void ndec(const NodeEnc *e, int i, PaxosServer *s)
{
    memset(s, 0, sizeof *s);
    s->attribute = TEMPLATE[i].attribute; /* peers, me, timeout */
    PaxosServerAttribute *a = &s->attribute;
    a->n_p = e->n_p;
    a->n_a = e->n_a;
    a->v_a = vdec(e->v_a);
    a->agreed_value = vdec(e->agreed);
    PaxosProposer *p = &a->proposer;
    p->n = e->p_n;
    p->phase = (PaxosPhase)e->phase;
    p->n_a_max = e->n_a_max;
    p->value = vdec(e->value);
    p->success_count = e->succ;
    p->response_count = e->resp;
    p->session_id = e->sess;
    p->initial_value = vdec(e->init);
    p->responses = calloc(3, sizeof(bool));
    if (p->responses == NULL) {
        exit(4);
    }
    for (int k = 0; k < 3; k++) {
        p->responses[k] = (e->bits >> k) & 1;
    }
    p->responses_count = 3;
}

static void nenc(const PaxosServer *s, int bits, int8_t timers, NodeEnc *e)
{
    const PaxosServerAttribute *a = &s->attribute;
    const PaxosProposer *p = &a->proposer;
    memset(e, 0, sizeof *e);
    e->n_p = i8(a->n_p);
    e->n_a = i8(a->n_a);
    e->v_a = (int8_t)vcode(a->v_a);
    e->agreed = (int8_t)vcode(a->agreed_value);
    e->p_n = i8(p->n);
    e->phase = (int8_t)p->phase;
    e->n_a_max = i8(p->n_a_max);
    e->value = (int8_t)vcode(p->value);
    e->succ = i8(p->success_count);
    e->resp = i8(p->response_count);
    e->bits = (int8_t)bits;
    e->sess = i8(p->session_id);
    e->init = (int8_t)vcode(p->initial_value);
    e->timers = timers;
}

static uint64_t shash(const State *s)
{
    const unsigned char *b = (const unsigned char *)s;
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < sizeof *s; i++) {
        h ^= b[i];
        h *= 1099511628211ULL;
    }
    return h;
}

/* returns 1 if new, 0 if known, -1 if full */
static int insert(const State *s, uint32_t par, uint32_t ev)
{
    uint64_t h = shash(s);
    size_t mask = tablesize - 1;
    for (size_t k = h & mask;; k = (k + 1) & mask) {
        uint32_t idx = table[k];
        if (idx == 0) {
            if (nstates >= maxstates) {
                return -1;
            }
            states[nstates] = *s;
            parent[nstates] = par;
            event[nstates] = ev;
            nstates++;
            table[k] = (uint32_t)nstates; /* index + 1 */
            return 1;
        }
        if (memcmp(&states[idx - 1], s, sizeof *s) == 0) {
            return 0;
        }
    }
}

static bool accepted(const State *s, int i, int n, int v)
{
    if (n < 1 || n > 16 || v < 1 || v > 2) {
        return false;
    }
    return (s->acc[i] >> ((n - 1) * 2 + (v - 1))) & 1u;
}

static int acc_count(const State *s, int n, int v)
{
    int c = 0;
    for (int i = 0; i < 3; i++) {
        c += accepted(s, i, n, v);
    }
    return c;
}

static bool chosen(const State *s, int v)
{
    for (int n = 1; n <= 16; n++) {
        if (acc_count(s, n, v) >= 2) {
            return true;
        }
    }
    return false;
}

static void print_event(uint32_t ev)
{
    int type = ev >> 28;
    if (type == 1) {
        printf("timer s%d", (int)(ev & 3) + 1);
    } else if (type == 2) {
        printf("command s%d v%d", (int)(ev & 3) + 1, (int)((ev >> 2) & 3));
    } else {
        int id = (int)((ev >> 4) & 0xffff);
        int pick = (int)(ev & 1);
        const MsgEnc *e = &MSG[id];
        static const char *K[] = {"?", "Prepare", "PrepareResp", "Accept", "AcceptResp", "Decide", "DecideResp"};
        printf("deliver %s(s%d->s%d sess=%lld n=%d ok=%d n_a=%d v=%d) pick %d", K[(int)e->kind], e->from + 1,
               e->to + 1, (long long)e->sess, e->n, e->ok, e->n_a, e->v, pick);
    }
}

static void trace(uint32_t idx)
{
    if (random_mode) {
        for (int k = 0; k < pathlen; k++) {
            printf("    %d. ", k + 1);
            print_event(path[k]);
            printf("\n");
        }
        return;
    }
    uint32_t chain[512];
    int len = 0;
    while (idx != 0 && len < 512) {
        chain[len++] = idx;
        idx = parent[idx];
    }
    for (int k = len - 1; k >= 0; k--) {
        printf("    %d. ", len - k);
        print_event(event[chain[k]]);
        printf("\n");
    }
}

static void report(int q, uint32_t from_idx, uint32_t ev, const char *msg)
{
    viol[q]++;
    if (printed[q]++ < 1) {
        printf("VIOLATION %s: %s\n  trace:\n", VNAME[q], msg);
        trace(from_idx);
        printf("    last. ");
        print_event(ev);
        printf("\n");
    }
}

/* Properties over a successor state t reached from s by event ev. */
static void check(const State *s, const State *t, uint32_t sidx, uint32_t ev, int node,
                  bool decide_delivered, int decide_sent_v, int decide_sent_n)
{
    if (chosen(t, 1) && chosen(t, 2)) {
        report(0, sidx, ev, "two values chosen");
    }
    for (int i = 0; i < 3; i++) {
        for (int j = i + 1; j < 3; j++) {
            int a = t->node[i].agreed, b = t->node[j].agreed;
            if (a && b && a != b) {
                report(1, sidx, ev, "different agreed values");
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        for (int v = 1; v <= 2; v++) {
            if (!((t->proposed >> (v - 1)) & 1)) {
                for (int n = 1; n <= 16; n++) {
                    if (accepted(t, i, n, v)) {
                        report(2, sidx, ev, "accepted value never proposed");
                    }
                }
            }
        }
        if (t->node[i].agreed && !((t->proposed >> (t->node[i].agreed - 1)) & 1)) {
            report(2, sidx, ev, "learned value never proposed");
        }
    }
    int before = s->node[node].agreed, after = t->node[node].agreed;
    if (before && before != after) {
        report(3, sidx, ev, "agreed_value changed or cleared");
    }
    if (decide_delivered && after && !chosen(s, after)) {
        report(4, sidx, ev, "learned a value that was not chosen");
    }
    if (decide_delivered && !after) {
        report(2, sidx, ev, "learned nil");
    }
    if (decide_sent_v >= 0) {
        if (decide_sent_v == 0) {
            report(2, sidx, ev, "DecideRequest carries nil");
        } else if (acc_count(t, decide_sent_n, decide_sent_v) < 2) {
            report(5, sidx, ev, "DecideRequest without majority acceptance of (b, v)");
        }
    }
}

static void add_outbox(State *t, PaxosMessageList *l, int *decide_v, int *decide_n, const PaxosServer *succ)
{
    for (size_t k = 0; k < l->count; k++) {
        int id = intern(&l->items[k]);
        t->pool[id / 64] |= 1ULL << (id % 64);
        if (l->items[k].kind == PAXOS_DECIDE_REQUEST && decide_v != NULL) {
            *decide_v = vcode(l->items[k].data.decide_request.value);
            *decide_n = (int)succ->attribute.proposer.n;
        }
    }
}

static void push(const State *t, uint32_t ev)
{
    if (nsucc == capsucc) {
        capsucc = capsucc ? capsucc * 2 : 256;
        succbuf = realloc(succbuf, capsucc * sizeof *succbuf);
        if (succbuf == NULL) {
            exit(4);
        }
    }
    succbuf[nsucc].t = *t;
    succbuf[nsucc].ev = ev;
    nsucc++;
}

static bool timer_enabled(const State *s, int i)
{
    PaxosServer P;
    ndec(&s->node[i], i, &P);
    PaxosSuccessors out;
    PaxosStatus st = paxos_trigger_timer(&P, &out);
    bool ok = st == PAXOS_OK && !out.is_nil && out.count >= 1;
    if (st == PAXOS_OK && out.count == 1) {
        PaxosMessageList l = paxos_handler_response(&out.nodes[0]);
        paxos_message_list_free(&l);
        if (out.nodes[0].attribute.proposer.responses != P.attribute.proposer.responses) {
            free(out.nodes[0].attribute.proposer.responses); /* new buffer; P's was freed */
        } else {
            free(P.attribute.proposer.responses);
        }
    }
    return ok;
}

/* Generate all successors of s into succbuf (with property checks). */
static void gen(const State *sp, uint32_t sidx)
{
    State s = *sp;
    nsucc = 0;
    for (int i = 0; i < 3; i++) {
        if (!timer_enabled(&s, i)) {
            report(6, sidx, 1u << 28 | (uint32_t)i, "timer not enabled");
        }
    }

    /* 1. message deliveries */
    for (int id = 0; id < nmsg; id++) {
        if (!((s.pool[id / 64] >> (id % 64)) & 1)) {
            continue;
        }
        const MsgEnc *e = &MSG[id];
        int to = e->to;
        PaxosMessage m = mdec(id);
        PaxosServer P;
        ndec(&s.node[to], to, &P);
        int saved = s.node[to].bits;
        bool reply = m.kind == PAXOS_PROPOSE_RESPONSE || m.kind == PAXOS_ACCEPT_RESPONSE;
        PaxosSuccessors out;
        PaxosStatus st = paxos_message_handler(&P, &m, &out);
        if (st != PAXOS_OK) {
            fprintf(stderr, "handler status %d\n", st);
            exit(3);
        }
        bool freed = reply && out.count == 1 && out.nodes[0].attribute.proposer.phase != P.attribute.proposer.phase;
        for (size_t k = 0; k < out.count; k++) {
            PaxosServer *S = &out.nodes[k];
            int bits = saved;
            if (reply) {
                if (S->attribute.proposer.phase != P.attribute.proposer.phase) {
                    bits = 0;
                } else if (S->attribute.proposer.response_count != P.attribute.proposer.response_count) {
                    bits = saved | (1 << e->from);
                }
            }
            if (mutant) {
                bits = 0;
            }
            State t = s;
            if (e->from == e->to) {
                t.pool[id / 64] &= ~(1ULL << (id % 64));
            }
            nenc(S, bits, s.node[to].timers, &t.node[to]);
            PaxosMessageList l = paxos_handler_response(S);
            if (m.kind == PAXOS_ACCEPT_REQUEST && l.count == 1 && l.items[0].data.accept_response.ok) {
                int n = e->n, v = e->v;
                if (n < 1 || n > 16 || v < 0 || v > 2) {
                    report(7, sidx, 0, "ghost range");
                } else if (v == 0) {
                    report(2, sidx, (uint32_t)id << 4, "accepted nil");
                } else {
                    t.acc[to] |= 1u << ((n - 1) * 2 + (v - 1));
                }
            }
            int dv = -1, dn = 0;
            add_outbox(&t, &l, &dv, &dn, S);
            paxos_message_list_free(&l);
            uint32_t ev = (uint32_t)id << 4 | (uint32_t)k;
            transitions++;
            check(&s, &t, sidx, ev, to, m.kind == PAXOS_DECIDE_REQUEST, dv, dn);
            push(&t, ev);
        }
        if (!freed) {
            free(P.attribute.proposer.responses);
        }
    }

    /* 2. timers */
    for (int i = 0; i < 3; i++) {
        if (s.node[i].timers <= 0) {
            continue;
        }
        PaxosServer P;
        ndec(&s.node[i], i, &P);
        PaxosSuccessors out;
        if (paxos_trigger_timer(&P, &out) != PAXOS_OK || out.count != 1) {
            fprintf(stderr, "timer failed\n");
            exit(3);
        }
        PaxosServer *S = &out.nodes[0];
        bool shared = S->attribute.proposer.responses == P.attribute.proposer.responses;
        int bits = 0;
        if (shared) {
            bits = s.node[i].bits;
        } else {
            for (int k = 0; k < 3; k++) {
                bits |= S->attribute.proposer.responses[k] << k;
            }
        }
        State t = s;
        nenc(S, bits, (int8_t)(s.node[i].timers - 1), &t.node[i]);
        PaxosMessageList l = paxos_handler_response(S);
        add_outbox(&t, &l, NULL, NULL, S);
        paxos_message_list_free(&l);
        if (shared) {
            free(P.attribute.proposer.responses);
        } else {
            free(S->attribute.proposer.responses);
        }
        uint32_t ev = 1u << 28 | (uint32_t)i;
        transitions++;
        check(&s, &t, sidx, ev, i, false, -1, 0);
        push(&t, ev);
    }

    /* 3. commands */
    if (s.cmds > 0) {
        for (int i = 0; i < 3; i++) {
            for (int v = 1; v <= 2; v++) {
                PaxosServer P;
                ndec(&s.node[i], i, &P);
                PaxosCommand c = {PAXOS_PROPOSE_COMMAND, vdec(v)};
                PaxosMessageList l;
                if (paxos_send_command(&P, &c, &l) != PAXOS_OK) {
                    fprintf(stderr, "command failed\n");
                    exit(3);
                }
                int bits = 0;
                for (int k = 0; k < 3; k++) {
                    bits |= P.attribute.proposer.responses[k] << k;
                }
                State t = s;
                t.cmds--;
                t.proposed |= (uint8_t)(1u << (v - 1));
                nenc(&P, bits, s.node[i].timers, &t.node[i]);
                add_outbox(&t, &l, NULL, NULL, &P);
                paxos_message_list_free(&l);
                free(P.attribute.proposer.responses);
                uint32_t ev = 2u << 28 | (uint32_t)(v << 2) | (uint32_t)i;
                transitions++;
                check(&s, &t, sidx, ev, i, false, -1, 0);
                push(&t, ev);
            }
        }
    }
}

static void initial(State *s0, const char *init, const char *timers, int cmds)
{
    memset(s0, 0, sizeof *s0);
    s0->cmds = (uint8_t)cmds;
    for (int i = 0; i < 3; i++) {
        int v = init[i] == '1' ? 1 : init[i] == '2' ? 2 : 0;
        if (paxos_new_server(&TEMPLATE[i], ADDR, 3, i, vdec(v)) != PAXOS_OK) {
            exit(2);
        }
        nenc(&TEMPLATE[i], 0, (int8_t)(timers[i] - '0'), &s0->node[i]);
        if (v) {
            s0->proposed |= (uint8_t)(1u << (v - 1));
        }
    }
}

static uint64_t rng = 88172645463325252ULL;
static uint64_t xr(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return rng;
}

static int summary(void)
{
    long total = 0;
    for (int q = 0; q < 8; q++) {
        printf("  %s violations: %ld\n", VNAME[q], viol[q]);
        total += viol[q];
    }
    printf("RESULT: %s\n", total ? "VIOLATIONS FOUND" : "no violation");
    return total ? 1 : 0;
}

int main(int argc, char **argv)
{
    if (argc < 6) {
        fprintf(stderr, "usage: see header comment\n");
        return 2;
    }
    const char *mode = argv[1], *init = argv[2], *timers = argv[3];
    mutant = getenv("MUTANT") != NULL && strcmp(getenv("MUTANT"), "1") == 0;
    if (mutant) {
        printf("MUTANT harness mode: response bits forgotten (sanity check of the checker)\n");
    }
    int cmds = atoi(argv[4]);
    ADDR[0] = paxos_text("s1");
    ADDR[1] = paxos_text("s2");
    ADDR[2] = paxos_text("s3");
    VTXT[1] = paxos_text("v1");
    VTXT[2] = paxos_text("v2");
    State s0;

    if (strcmp(mode, "random") == 0) {
        random_mode = 1;
        long runs = atol(argv[5]);
        rng ^= (uint64_t)atoll(argc > 6 ? argv[6] : "1") * 0x9E3779B97F4A7C15ULL;
        int maxsteps = argc > 7 ? atoi(argv[7]) : 300;
        if (maxsteps > 4096) {
            maxsteps = 4096;
        }
        long decided_runs = 0, truncated = 0, steps_total = 0;
        for (long r = 0; r < runs; r++) {
            nmsg = 0;
            overflow = 0;
            initial(&s0, init, timers, cmds);
            State cur = s0;
            pathlen = 0;
            for (int step = 0; step < maxsteps; step++) {
                gen(&cur, 0);
                if (overflow) {
                    truncated++;
                    break;
                }
                if (nsucc == 0) {
                    break;
                }
                size_t pick = (size_t)(xr() % nsucc);
                path[pathlen++] = succbuf[pick].ev;
                cur = succbuf[pick].t;
                steps_total++;
            }
            if (cur.node[0].agreed && cur.node[1].agreed && cur.node[2].agreed) {
                decided_runs++;
            }
        }
        printf("random init=%s timers=%s cmds=%d runs=%ld maxsteps=%d: steps=%ld transitions_checked=%ld "
               "runs_ending_all_decided=%ld runs_truncated(msg table)=%ld\n",
               init, timers, cmds, runs, maxsteps, steps_total, transitions, decided_runs, truncated);
        return summary();
    }

    maxstates = (size_t)atol(argv[5]);
    states = malloc(maxstates * sizeof *states);
    parent = malloc(maxstates * sizeof *parent);
    event = malloc(maxstates * sizeof *event);
    tablesize = 1;
    while (tablesize < maxstates * 2) {
        tablesize <<= 1;
    }
    table = calloc(tablesize, sizeof *table);
    if (!states || !parent || !event || !table) {
        fprintf(stderr, "out of memory\n");
        return 4;
    }
    printf("memory reserved: %.1f MB (states %zu x %zu B, table %zu)\n",
           (double)(maxstates * (sizeof(State) + 8) + tablesize * 4) / 1e6, maxstates, sizeof(State), tablesize);
    initial(&s0, init, timers, cmds);
    insert(&s0, 0, 0);
    size_t head = 0, level_end = 1;
    int depth = 0, complete_depth = 0, full = 0;
    long decided = 0;
    while (head < nstates && !full) {
        const State *s = &states[head];
        if (s->node[0].agreed && s->node[1].agreed && s->node[2].agreed) {
            decided++;
        }
        gen(s, (uint32_t)head);
        if (overflow) {
            fprintf(stderr, "message table overflow\n");
            return 3;
        }
        for (size_t k = 0; k < nsucc; k++) {
            if (insert(&succbuf[k].t, (uint32_t)head, succbuf[k].ev) < 0) {
                full = 1;
                break;
            }
        }
        head++;
        if (!full && head == level_end) {
            /* every state of depth <= depth is expanded; depth+1 fully discovered */
            depth++;
            complete_depth = depth;
            level_end = nstates;
        }
    }
    bool complete = head >= nstates && !full;
    printf("bfs init=%s timers=%s cmds=%d: states=%zu expanded=%zu transitions=%ld messages=%d complete=%s\n", init,
           timers, cmds, nstates, head, transitions, nmsg, complete ? "yes" : "no");
    if (!complete) {
        printf("all states reachable in <= %d steps were generated and checked; states at depth < %d fully expanded\n",
               complete_depth, complete_depth);
    }
    printf("states where all 3 nodes decided: %ld\n", decided);
    return summary();
}
