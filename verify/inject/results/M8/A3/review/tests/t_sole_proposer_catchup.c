/*
 * H12 (Q7): a rejected Promise/Accepted carries the acceptor's n_p, but the
 * proposer never reads it (handle_reply, paxos.c:447-457); the next ballot is
 * always the node's own n_p + 1 (paxos.c:243).  Hypothesis: a node whose own
 * acceptor fell behind can never catch up, which would violate Q7 even with a
 * single proposer and reliable delivery.
 *
 * Setup: s2(v2) runs K prepare-only rounds while its Prepares to s1 are lost,
 * so s2 and s3 reach n_p = K and s1 stays at n_p = 0.  Stable period: only s1
 * times out, all messages delivered in FIFO order, advancing pick on forks.
 * The test counts the timeouts until every node learns.
 *
 * usage: t_sole_proposer_catchup [K]
 */
#include "harness.h"

int main(int argc, char **argv)
{
    int failures = 0;
    long K = argc > 1 ? atol(argv[1]) : 20;
    World w;
    int init[NN] = {1, 2, 0};
    world_init(&w, init);
    for (long r = 0; r < K; r++) {
        step_timer(&w, 1, CHOOSE_ADVANCE);
        drop_kind(&w, PAXOS_PROPOSE_REQUEST, 2, 1);
        deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 2, 2, 0, 0);
        deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 2, 3, 0, 0);
        deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 2, 2, 0, CHOOSE_ADVANCE);
        drop_kind(&w, PAXOS_PROPOSE_RESPONSE, 3, 2);
    }
    print_world(&w);
    EXPECT(w.node[0].attribute.n_p == 0 && w.node[2].attribute.n_p == K && w.npool == 0,
           "before the stable period: s1.n_p=0, s2.n_p=s3.n_p=%ld, nothing pending", K);

    long t = 0;
    PaxosInt prev = 0;
    int unit_steps = 1, saw_hint = 0;
    while (!all_learned(&w, 1) && t < 10 * K + 10) {
        step_timer(&w, 0, CHOOSE_ADVANCE);
        t++;
        PaxosInt n = w.node[0].attribute.proposer.n;
        unit_steps &= n == prev + 1;
        prev = n;
        PaxosInt sess = w.node[0].attribute.proposer.session_id;
        for (int a = 1; a <= NN; a++) deliver_kind_s(&w, PAXOS_PROPOSE_REQUEST, 1, a, sess, 0, 0);
        for (size_t i = 0; i < w.npool; i++) { /* rejections advertise the higher n_p */
            const PaxosMessage *m = &w.pool[i];
            if (m->kind == PAXOS_PROPOSE_RESPONSE && !m->data.propose_response.ok && m->data.propose_response.n_p >= K)
                saw_hint = 1;
        }
        deliver_all(&w, CHOOSE_ADVANCE, 1000);
        if (t <= 2 || all_learned(&w, 1)) {
            printf("  timeout %ld: s1 used ballot %" PRId64 ", learned=%s\n", t, n, all_learned(&w, 1) ? "all" : "none");
        }
    }
    print_world(&w);
    EXPECT(all_learned(&w, 1), "Q7 holds here: all nodes learn v1 after %ld timeouts of s1", t);
    EXPECT(t == K + 1 && unit_steps, "ballots grew by exactly 1 per timeout (%ld timeouts for a gap of %ld)", t, K);
    printf("  note : rejections carried n_p>=%ld, which was never used to skip ahead (%s)\n", K,
           saw_hint ? "observed" : "not observed");
    EXPECT(!w.violation[0], "no safety violation recorded (%s)", w.violation[0] ? w.violation : "none");
    world_free(&w);
    printf("RESULT: %s\n", failures ? "UNEXPECTED" : "catch-up is linear in the ballot gap but terminates; Q7 not violated");
    return failures != 0;
}
