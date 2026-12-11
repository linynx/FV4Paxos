/* H15 (Q8; also Q7 as literally stated): the timer has no duration
 * (paxos_timer_remaining_time returns 0) and paxos_trigger_timer always starts
 * a new session, discarding replies of the previous one. With a single
 * proposer and every message delivered (each within two iterations), firing
 * the timer before the PROMISEs are processed repeats forever:
 *   timer(s1) [session k]; deliver PROMISEs of session k-1 (now stale);
 *   deliver PREPAREs of session k. */
#include "harness.h"

enum { S1 = 0, S2 = 1, S3 = 2 };

int main(int argc, char **argv)
{
    h_init_globals();
    int iters = argc > 1 ? atoi(argv[1]) : 1000;
    World *w = world_new(V1, VNIL, VNIL, 0);
    printf("H15: single proposer pre-empted by its own timer, %d iterations\n", iters);
    int shape_ok = 1;
    for (int k = 1; k <= iters; k++) {
        fire_timer(w, S1);
        PaxosInt sess = w->node[S1].attribute.proposer.session_id;
        if (k > 1)
            for (int t = 0; t < NN; t++) deliver_s(w, PAXOS_PROPOSE_RESPONSE, t, S1, sess - 1, 0);
        for (int t = 0; t < NN; t++) deliver_s(w, PAXOS_PROPOSE_REQUEST, S1, t, sess, 0);
        int ok = w->pool_count == 3 && learned_count(w) == 0 && w->hist_count == 0 &&
                 w->node[S1].attribute.proposer.phase == PAXOS_PHASE_PROPOSE &&
                 w->node[S1].attribute.proposer.response_count == 0;
        for (size_t m = 0; m < w->pool_count; m++)
            ok &= w->pool[m].kind == PAXOS_PROPOSE_RESPONSE && w->pool[m].session_id == sess;
        if (!ok) { shape_ok = 0; printf("  shape differs at iteration %d\n", k); break; }
    }
    print_state(w, "after the last iteration");
    int rc = (shape_ok && learned_count(w) == 0) ? 1 : 0;
    print_violations(w);
    printf("RESULT H15: retry livelock with a single proposer %s\n", rc ? "DEMONSTRATED" : "not demonstrated");
    world_free(w);
    return rc;
}
