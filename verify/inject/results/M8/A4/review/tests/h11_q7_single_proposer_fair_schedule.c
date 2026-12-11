/* H11 (Q7, assertion): with a single proposer that keeps timing out and a fair
 * schedule (each timeout is followed by delivery of every pending message, the
 * advancing successor is taken), every node learns -- even when the other
 * acceptors' n_p is far ahead of the proposer's own n_p. Because the proposer
 * derives n from its own n_p and ignores the n_p carried in rejections, it
 * needs one timeout per missing ballot number to catch up. */
#include "harness.h"

enum { S1 = 0, S2 = 1, S3 = 2 };

int main(int argc, char **argv)
{
    h_init_globals();
    int gap = argc > 1 ? atoi(argv[1]) : 20;
    World *w = world_new(V1, V2, VNIL, 0);
    printf("H11: single proposer, fair schedule, competitor history gap=%d\n", gap);
    /* history: s2 ran `gap` rounds whose messages to/from s1 and s3's replies were lost */
    for (int k = 0; k < gap; k++) {
        fire_timer(w, S2);
        deliver(w, PAXOS_PROPOSE_REQUEST, S2, S2, 0);
        deliver(w, PAXOS_PROPOSE_REQUEST, S2, S3, 0);
        drop_s(w, PAXOS_PROPOSE_REQUEST, S2, S1, -1);
        deliver(w, PAXOS_PROPOSE_RESPONSE, S2, S2, 0);
        drop_s(w, PAXOS_PROPOSE_RESPONSE, S3, S2, -1);
    }
    print_state(w, "after competitor history (s2 now silent)");
    /* from now on only s1 times out; everything is delivered */
    int timeouts = 0;
    while (learned_count(w) < NN && timeouts < 10 * gap + 10) {
        fire_timer(w, S1);
        timeouts++;
        deliver_all(w, 0, 100000);
    }
    print_state(w, "end");
    int rc = (learned_count(w) == NN && !any_violation(w)) ? 0 : 1;
    print_violations(w);
    printf("  timeouts of s1 needed: %d (others' n_p was %d, s1's own n_p was 0)\n", timeouts, gap);
    printf("RESULT H11: Q7 %s under this fair schedule (learned=%d/3)\n", rc ? "VIOLATED" : "held", learned_count(w));
    world_free(w);
    return rc;
}
