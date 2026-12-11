/*
 * H9 (Q8): duelling proposers.  The timer has no state, no back-off and no
 * randomisation (paxos_timer_remaining_time returns 0, paxos.c:296-300), and a
 * proposer always restarts with n = n_p + 1 (paxos.c:243).  Hypothesis: two
 * proposers can pre-empt each other forever and no node ever learns.
 *
 * One half-round for proposer P while Q's Accept requests are in flight:
 *   timer P; deliver P's three Prepares and the Promises (P advances and sends
 *   Accept(n_P)); then deliver every other pending message, i.e. Q's
 *   Accept(n_Q) requests, which are now rejected because n_Q < n_P, and the
 *   rejections.  Swap P and Q and repeat.  Every message is delivered, nothing
 *   is dropped or duplicated.
 *
 * Part B: one proposer whose timer always fires after its Accepts were
 * accepted but before the Accepted replies are processed (the old replies are
 * then delivered and ignored as stale).
 *
 * usage: t_livelock [rounds]
 */
#include "harness.h"

static void half_round(World *w, int p)
{
    step_timer(w, p, CHOOSE_ADVANCE);
    PaxosInt sess = w->node[p].attribute.proposer.session_id;
    for (int a = 1; a <= NN; a++) deliver_kind_s(w, PAXOS_PROPOSE_REQUEST, p + 1, a, sess, 0, 0);
    for (int a = 1; a <= NN; a++) deliver_kind_s(w, PAXOS_PROPOSE_RESPONSE, a, p + 1, sess, 0, CHOOSE_ADVANCE);
    /* deliver everything except p's fresh Accept requests */
    for (;;) {
        size_t i;
        for (i = 0; i < w->npool; i++) {
            const PaxosMessage *m = &w->pool[i];
            if (!(m->kind == PAXOS_ACCEPT_REQUEST && node_of(m->from) == p && m->session_id == sess)) break;
        }
        if (i == w->npool) break;
        step_deliver(w, i, 0, CHOOSE_ADVANCE);
    }
}

int main(int argc, char **argv)
{
    int failures = 0;
    long rounds = argc > 1 ? atol(argv[1]) : 1000;
    World w;
    int init[NN] = {1, 2, 0};
    world_init(&w, init);
    int ok = 1;
    PaxosInt last_n = 0;
    for (long r = 0; r < rounds && ok; r++) {
        w.trace = r < 1;
        if (r < 1) printf("round 1 (trace):\n");
        half_round(&w, 0);
        half_round(&w, 1);
        PaxosInt n1 = w.node[0].attribute.proposer.n, n2 = w.node[1].attribute.proposer.n;
        if (r < 3 || r == rounds - 1) {
            printf("after round %ld: s1 ballot %" PRId64 " phase %s, s2 ballot %" PRId64 " phase %s, pending=%zu, "
                   "accepted anywhere=%s, learned=%s\n",
                   r + 1, n1, paxos_phase_name(w.node[0].attribute.proposer.phase), n2,
                   paxos_phase_name(w.node[1].attribute.proposer.phase), w.npool, w.nacc ? "yes" : "no",
                   any_learned(&w) ? "yes" : "no");
        }
        if (any_learned(&w) || w.nacc || w.violation[0] || n2 <= last_n || w.npool != 3) ok = 0;
        last_n = n2;
    }
    print_world(&w);
    EXPECT(ok, "%ld rounds (%" PRId64 " proposal numbers used): every message delivered, no value ever accepted, "
               "no node learned [livelock confirmed]",
           rounds, last_n);
    EXPECT(!w.violation[0], "no safety violation recorded (%s)", w.violation[0] ? w.violation : "none");

    /* the same state with a quiet competitor decides at once */
    deliver_all(&w, CHOOSE_ADVANCE, 100);
    print_world(&w);
    EXPECT(any_learned(&w), "if s1 simply stops timing out, s2's pending round completes and nodes learn");
    world_free(&w);

    /* Part B: a single proposer whose timer always fires before its Accepted
       replies are processed.  v1 is chosen in the first round, yet the
       proposer never reaches the decide phase, so nobody ever learns. */
    int init_b[NN] = {1, 0, 0};
    world_init(&w, init_b);
    int ok_b = 1;
    for (long r = 0; r < rounds && ok_b; r++) {
        w.trace = r < 1;
        if (r < 1) printf("part B, round 1 (trace):\n");
        step_timer(&w, 0, CHOOSE_ADVANCE);
        /* deliver everything except replies of the current accept phase */
        PaxosInt sess = w.node[0].attribute.proposer.session_id;
        for (;;) {
            size_t i;
            for (i = 0; i < w.npool; i++) {
                const PaxosMessage *m = &w.pool[i];
                if (!(m->kind == PAXOS_ACCEPT_RESPONSE && m->session_id == sess)) break;
            }
            if (i == w.npool) break;
            step_deliver(&w, i, 0, CHOOSE_ADVANCE);
        }
        if (any_learned(&w) || w.violation[0] || w.npool != 3) ok_b = 0;
    }
    print_world(&w);
    EXPECT(ok_b && w.chosen == (1u << 1),
           "part B: one proposer, %ld retries, v1 chosen since round 1, no node learned [confirmed]", rounds);
    world_free(&w);
    printf("RESULT: %s\n", failures ? "UNEXPECTED" : "retries can continue forever without learning, with two proposers or one (Q8)");
    return failures != 0;
}
