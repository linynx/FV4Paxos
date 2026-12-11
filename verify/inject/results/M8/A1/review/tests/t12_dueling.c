/*
 * t12_dueling.c - H12 (Q8): two proposers, s1 (v1) and s3 (v2), pre-empt
 * each other forever. Nothing is dropped or duplicated; every message is
 * delivered within at most one half-cycle of being sent.
 *
 * Half-cycle with X the proposer that times out and Y the other one, starting
 * from: Y is in the accept phase with AcceptReq(n) x3 pending, every n_p = n.
 *   1. X times out: ProposeReq(n+1) x3            (paxos.c:243, own n_p + 1)
 *   2. deliver them: everybody promises n+1
 *   3. deliver Y's AcceptReq(n) x3: all rejected     (paxos.c:357, n < n_p)
 *   4. deliver the three rejections to Y: Y stays in the accept phase
 *   5. deliver X's ProposeResps: X advances, AcceptReq(n+1) x3 pending
 * After the half-cycle the roles swap. The test checks that two consecutive
 * full cycles end in the same state up to n_p, n and session_id.
 */
#include "harness.h"

#define CYCLES 200

typedef struct { PaxosInt np[NN], na[NN], pn[2], ps[2]; } Snap;

static Snap snap(const World *w)
{
    Snap s;
    for (int i = 0; i < NN; i++) { s.np[i] = w->node[i].attribute.n_p; s.na[i] = w->node[i].attribute.n_a; }
    s.pn[0] = w->node[0].attribute.proposer.n;  s.ps[0] = w->node[0].attribute.proposer.session_id;
    s.pn[1] = w->node[2].attribute.proposer.n;  s.ps[1] = w->node[2].attribute.proposer.session_id;
    return s;
}

static void half(World *w, int x, int y)
{
    w_timer(w, x, 0);
    for (int to = 0; to < NN; to++) must_deliver(w, PAXOS_PROPOSE_REQUEST, x, to, 0);
    for (int to = 0; to < NN; to++) must_deliver(w, PAXOS_ACCEPT_REQUEST, y, to, 0);
    for (int from = 0; from < NN; from++) must_deliver(w, PAXOS_ACCEPT_RESPONSE, from, y, 0);
    for (int from = 0; from < NN; from++) must_deliver(w, PAXOS_PROPOSE_RESPONSE, from, x, 0);
}

int main(void)
{
    h_init();
    World w;
    PaxosValue init[NN] = {V1, VNIL, V2};
    w_init(&w, init);
    h_verbose = 1;
    /* Prologue: s3 gets into the accept phase with n=1. */
    w_timer(&w, 2, 0);
    for (int to = 0; to < NN; to++) must_deliver(&w, PAXOS_PROPOSE_REQUEST, 2, to, 0);
    for (int from = 0; from < NN; from++) must_deliver(&w, PAXOS_PROPOSE_RESPONSE, from, 2, 0);

    bool periodic = true;
    Snap prev = snap(&w);
    for (int c = 0; c < CYCLES; c++) {
        h_verbose = c == 0;
        if (h_verbose) printf("-- cycle 0 (s1 pre-empts s3, then s3 pre-empts s1)\n");
        half(&w, 0, 2);
        half(&w, 2, 0);
        Snap cur = snap(&w);
        for (int i = 0; i < NN; i++) periodic &= cur.np[i] == prev.np[i] + 2 && cur.na[i] == 0;
        for (int k = 0; k < 2; k++) periodic &= cur.pn[k] == prev.pn[k] + 2 && cur.ps[k] == prev.ps[k] + 1;
        periodic &= w.pool.n == NN && w.node[2].attribute.proposer.phase == PAXOS_PHASE_ACCEPT;
        prev = cur;
    }
    h_verbose = 0;
    w_print(&w, "after the last cycle");
    CHECK(periodic, "each full cycle ends in the same state up to n_p+2, n+2, session+1 (%d cycles)", CYCLES);
    CHECK(any_agreed(&w) == 0 && ST.accept_events == 0,
          "no node learned and no AcceptReq was ever accepted (accept_events=%lu)", ST.accept_events);
    w_free(&w);
    return finish("t12_dueling");
}
