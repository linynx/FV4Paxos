/*
 * H10 (Q8): two competing proposers can pre-empt each other forever.
 *
 * Proposal numbers are n_p + 1 of the proposer's own acceptor (paxos.c:234);
 * a newer Prepare raises every acceptor's n_p, so the older proposer's
 * Accept is rejected (paxos.c:348). Nothing (no backoff, no leader) breaks
 * the symmetry.
 *
 * One cycle (s1 = v1, s3 = v2, s2 = nil); all Prepare messages delivered to
 * all three nodes, every message eventually delivered:
 *   s1: promises from s1,s2 -> Accept(n)          (n = m+1)
 *   timer s3 -> Prepare(m+2) delivered to all
 *   Accept(m+1) delivered to all -> rejected
 *   s3: promises from s3,s2 -> Accept(m+2)
 *   timer s1 -> Prepare(m+3) delivered to all
 *   Accept(m+2) delivered to all -> rejected; all stale replies delivered
 * 25 cycles: nothing is ever accepted, nobody learns.
 */
#include "harness.h"

static PaxosInt sess(const World *w, int i)
{
    return w->node[i].attribute.proposer.session_id;
}

static int find_resp(const World *w, PaxosMessageKind kind, int from, int to, PaxosInt session)
{
    for (int k = 0; k < w->npool; k++) {
        const PaxosMessage *m = &w->pool[k];
        if (m->kind == kind && addr_idx(m->from) == from && addr_idx(m->to) == to && m->session_id == session) {
            return k;
        }
    }
    return -1;
}

static void deliver_kind_from(World *w, PaxosMessageKind kind, int from)
{
    int k;
    while ((k = find(w, kind, from, -1)) >= 0) {
        deliver(w, k);
    }
}

/* deliver every pending message except replies to s1's current session */
static void flush_stale(World *w)
{
    for (int guard = 0; guard < 100000; guard++) {
        int k = -1;
        for (int j = 0; j < w->npool; j++) {
            const PaxosMessage *m = &w->pool[j];
            if (m->kind == PAXOS_PROPOSE_RESPONSE && addr_idx(m->to) == 0 && m->session_id == sess(w, 0)) {
                continue;
            }
            k = j;
            break;
        }
        if (k < 0) {
            return;
        }
        deliver(w, k);
    }
}

int main(void)
{
    const char *init[3] = {"v1", NULL, "v2"};
    World *w = calloc(1, sizeof *w);
    world_init(w, init);
    timer(w, 0);
    deliver_kind_from(w, PAXOS_PROPOSE_REQUEST, 0);
    for (int c = 0; c < 25; c++) {
        deliver(w, MUST(find_resp(w, PAXOS_PROPOSE_RESPONSE, 0, 0, sess(w, 0))));
        deliver_pick(w, MUST(find_resp(w, PAXOS_PROPOSE_RESPONSE, 1, 0, sess(w, 0))), false, 0);
        if (w->node[0].attribute.proposer.phase != PAXOS_PHASE_ACCEPT) {
            printf("s1 did not reach accept phase\n");
            return 2;
        }
        timer(w, 2);
        deliver_kind_from(w, PAXOS_PROPOSE_REQUEST, 2);
        deliver_kind_from(w, PAXOS_ACCEPT_REQUEST, 0);
        deliver(w, MUST(find_resp(w, PAXOS_PROPOSE_RESPONSE, 2, 2, sess(w, 2))));
        deliver_pick(w, MUST(find_resp(w, PAXOS_PROPOSE_RESPONSE, 1, 2, sess(w, 2))), false, 0);
        if (w->node[2].attribute.proposer.phase != PAXOS_PHASE_ACCEPT) {
            printf("s3 did not reach accept phase\n");
            return 2;
        }
        timer(w, 0);
        deliver_kind_from(w, PAXOS_PROPOSE_REQUEST, 0);
        deliver_kind_from(w, PAXOS_ACCEPT_REQUEST, 2);
        flush_stale(w);
        if (c < 2 || c == 24) {
            printf("after cycle %d:\n", c + 1);
            world_print(w);
        }
    }
    int learned = 0, acc = 0;
    for (int i = 0; i < 3; i++) {
        learned += w->node[i].attribute.agreed_value.kind != PAXOS_VALUE_NIL;
        acc += w->nacc[i];
    }
    printf("RESULT: 25 duel cycles, ballots reached n=%lld, acceptances=%d, nodes that learned=%d, pending=%d\n",
           (long long)w->node[1].attribute.n_p, acc, learned, w->npool);
    return learned == 0 ? 1 : 0;
}
