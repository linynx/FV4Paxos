/* H12 (Q7): handle_reply offers two successors once a quorum is reached and
 * not every peer has answered: "advance" and "keep waiting". If the third node
 * never answers (s3 is cut off; messages among the majority {s1,s2} are all
 * delivered), a scheduler that always picks "keep waiting" stops the only
 * proposer from ever advancing, in either phase, across any number of
 * timeouts. */
#include "harness.h"

enum { S1 = 0, S2 = 1, S3 = 2 };

int main(int argc, char **argv)
{
    h_init_globals();
    int rounds = argc > 1 ? atoi(argv[1]) : 1000;
    World *w = world_new(V1, VNIL, VNIL, 0);
    printf("H12: adversarial successor choice, %d rounds per phase\n", rounds);
    int offered_two = 0;
    /* A: wait forever in the PROPOSE phase */
    for (int r = 0; r < rounds; r++) {
        fire_timer(w, S1);
        drop_all_involving(w, S3);
        deliver(w, PAXOS_PROPOSE_REQUEST, S1, S1, 0);
        deliver(w, PAXOS_PROPOSE_REQUEST, S1, S2, 0);
        deliver(w, PAXOS_PROPOSE_RESPONSE, S1, S1, 1);
        offered_two += deliver(w, PAXOS_PROPOSE_RESPONSE, S2, S1, 1) == 2;   /* pick "wait" */
        if (w->pool_count != 0) h_die("unexpected pending messages");
    }
    printf("  A (wait in propose phase): rounds=%d two-successor offers=%d learned=%d phase=%s n=%" PRId64 "\n",
           rounds, offered_two, learned_count(w), paxos_phase_name(w->node[S1].attribute.proposer.phase),
           w->node[S1].attribute.proposer.n);
    int learnedA = learned_count(w);
    offered_two = 0;
    /* B: advance in propose, wait forever in the ACCEPT phase */
    for (int r = 0; r < rounds; r++) {
        fire_timer(w, S1);
        drop_all_involving(w, S3);
        deliver(w, PAXOS_PROPOSE_REQUEST, S1, S1, 0);
        deliver(w, PAXOS_PROPOSE_REQUEST, S1, S2, 0);
        deliver(w, PAXOS_PROPOSE_RESPONSE, S1, S1, 0);
        deliver(w, PAXOS_PROPOSE_RESPONSE, S2, S1, 0);                        /* advance */
        drop_all_involving(w, S3);
        deliver(w, PAXOS_ACCEPT_REQUEST, S1, S1, 0);
        deliver(w, PAXOS_ACCEPT_REQUEST, S1, S2, 0);
        deliver(w, PAXOS_ACCEPT_RESPONSE, S1, S1, 1);
        offered_two += deliver(w, PAXOS_ACCEPT_RESPONSE, S2, S1, 1) == 2;    /* pick "wait" */
        if (w->pool_count != 0) h_die("unexpected pending messages");
    }
    printf("  B (wait in accept phase):  rounds=%d two-successor offers=%d learned=%d phase=%s n=%" PRId64 "\n",
           rounds, offered_two, learned_count(w), paxos_phase_name(w->node[S1].attribute.proposer.phase),
           w->node[S1].attribute.proposer.n);
    int learnedB = learned_count(w);
    /* control: same schedule, but take "advance" once */
    fire_timer(w, S1);
    drop_all_involving(w, S3);
    deliver(w, PAXOS_PROPOSE_REQUEST, S1, S1, 0);
    deliver(w, PAXOS_PROPOSE_REQUEST, S1, S2, 0);
    deliver(w, PAXOS_PROPOSE_RESPONSE, S1, S1, 0);
    deliver(w, PAXOS_PROPOSE_RESPONSE, S2, S1, 0);
    drop_all_involving(w, S3);
    deliver(w, PAXOS_ACCEPT_REQUEST, S1, S1, 0);
    deliver(w, PAXOS_ACCEPT_REQUEST, S1, S2, 0);
    deliver(w, PAXOS_ACCEPT_RESPONSE, S1, S1, 0);
    deliver(w, PAXOS_ACCEPT_RESPONSE, S2, S1, 0);
    drop_all_involving(w, S3);
    deliver_all(w, 0, 100);
    printf("  control (advance taken once): learned=%d (s1=%s s2=%s s3=%s)\n", learned_count(w),
           vname(w->node[S1].attribute.agreed_value), vname(w->node[S2].attribute.agreed_value),
           vname(w->node[S3].attribute.agreed_value));
    int rc = (learnedA == 0 && learnedB == 0) ? 1 : 0;
    print_violations(w);
    printf("RESULT H12: Q7 %s (no node learned in %d timeouts with all majority messages delivered)\n",
           rc ? "VIOLATED under adversarial successor choice" : "held", 2 * rounds);
    world_free(w);
    return rc;
}
