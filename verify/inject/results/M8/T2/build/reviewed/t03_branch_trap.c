/*
 * H3 (Q7): the "wait for more responses" successor of handle_reply is a trap
 * when the remaining acceptor is unreachable.
 *
 * When a proposer reaches a majority before every peer answered,
 * handle_reply (lines 459-471) returns two successors: nodes[0] advances,
 * nodes[1] stays in the same phase and waits.  Here s3 is outside the
 * majority {s1, s2}: messages to and from s3 are dropped (allowed: they are
 * between different nodes), every message among {s1, s2} is delivered, and
 * s1 is the only node whose timer fires -- and only when the pool is empty.
 * If the scheduler picks nodes[1] every time, s1 never leaves the propose
 * phase and no node ever learns.
 */
#include "harness.h"

int main(int argc, char **argv)
{
    int rounds = argc > 1 ? atoi(argv[1]) : 100;
    int init[NN] = {1, 0, 0};
    Sys s;
    sys_init(&s, init);
    long two_successor_points = 0;

    for (int r = 0; r < rounds; ++r) {
        CHECK(s.pool.n == 0, "timer fired with pending messages");
        ev_timer(&s, 0);
        must_deliver(&s, PAXOS_PROPOSE_REQUEST, 0, 0, 0); /* self */
        must_deliver(&s, PAXOS_PROPOSE_REQUEST, 0, 1, 0); /* s1 -> s2 */
        must_drop(&s, PAXOS_PROPOSE_REQUEST, 0, 2);       /* s1 -> s3 lost */
        int c1 = must_deliver(&s, PAXOS_PROPOSE_RESPONSE, 0, 0, 1);
        CHECK(c1 == 1, "first response gave %d successors", c1);

        if (r == 0) {
            /* show that the other branch would have made progress */
            Sys alt;
            int ai[NN] = {1, 0, 0};
            sys_init(&alt, ai);
            ev_timer(&alt, 0);
            must_deliver(&alt, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
            must_deliver(&alt, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
            must_drop(&alt, PAXOS_PROPOSE_REQUEST, 0, 2);
            must_deliver(&alt, PAXOS_PROPOSE_RESPONSE, 0, 0, 0);
            must_deliver(&alt, PAXOS_PROPOSE_RESPONSE, 1, 0, 0); /* take nodes[0] */
            CHECK(phase_is(&alt, 0, PAXOS_PHASE_ACCEPT), "advancing branch did not advance");
            printf("  (alternative branch nodes[0]: s1 enters phase %s with %ld AcceptRequests)\n",
                   paxos_phase_name(alt.node[0].attribute.proposer.phase), count_kind(&alt, PAXOS_ACCEPT_REQUEST));
            sys_free(&alt);
        }

        int c2 = must_deliver(&s, PAXOS_PROPOSE_RESPONSE, 1, 0, 1); /* take nodes[1]: wait */
        CHECK(c2 == 2, "majority response gave %d successors", c2);
        two_successor_points++;
        CHECK(phase_is(&s, 0, PAXOS_PHASE_PROPOSE), "s1 left the propose phase");
        CHECK(s.node[0].attribute.proposer.success_count == 2, "success_count");
        CHECK(s.pool.n == 0, "pool not empty: nothing else can arrive, only the timer is left");
        CHECK(!any_learned(&s), "someone learned");
        if (r == 0 || r == rounds - 1) {
            char title[80];
            snprintf(title, sizeof(title), "round %d after choosing the waiting successor", r);
            print_sys(&s, title);
        }
    }
    printf("rounds=%d, two-successor choice points=%ld (nodes[1] taken each time), "
           "only s1->s3 ProposeRequests dropped, only s1 timed out, timer fired only with an empty pool\n",
           rounds, two_successor_points);
    printf("VERDICT H3: confirmed - no node learns although every message among the majority {s1,s2} "
           "is delivered\n");
    sys_free(&s);
    return 0;
}
