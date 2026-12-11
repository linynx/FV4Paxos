/*
 * H11 (Q7): paxos_start_propose returns immediately when the node has no
 * initial value (paxos.c:240-242), even if the node has accepted a value or a
 * value is already chosen.  Hypothesis: if, after some point, the only node
 * that keeps timing out is a node that started without a value, nothing is
 * ever learned, even though a value is already chosen and every later message
 * is delivered.
 *
 * Schedule: s1(v1) gets (1, v1) accepted by s1 and s2 (v1 is chosen), but s2's
 * Accepted reply and the Accept to s3 are lost before the stable period.  From
 * then on s1 never times out again; s3 (and s2, which holds v_a = v1) time out
 * 1000 times each.  The pool is empty, so every message is delivered.
 *
 * usage: t_nil_sole_proposer [timeouts]
 */
#include "harness.h"

int main(int argc, char **argv)
{
    int failures = 0;
    long timeouts = argc > 1 ? atol(argv[1]) : 1000;
    World w;
    int init[NN] = {1, 0, 0};
    world_init(&w, init);
    w.trace = 1;

    step_timer(&w, 0, CHOOSE_ADVANCE);
    for (int a = 1; a <= NN; a++) deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, a, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 1, 1, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 2, 1, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 3, 1, 0, CHOOSE_ADVANCE); /* ignored: already in accept phase */
    deliver_kind(&w, PAXOS_ACCEPT_REQUEST, 1, 1, 0, 0);
    deliver_kind(&w, PAXOS_ACCEPT_REQUEST, 1, 2, 0, 0);
    drop_kind(&w, PAXOS_ACCEPT_REQUEST, 1, 3);
    deliver_kind(&w, PAXOS_ACCEPT_RESPONSE, 1, 1, 0, CHOOSE_ADVANCE);
    drop_kind(&w, PAXOS_ACCEPT_RESPONSE, 2, 1);
    print_world(&w);
    EXPECT(w.chosen == (1u << 1) && !any_learned(&w) && w.npool == 0,
           "v1 is chosen (accepted by s1 and s2), nobody has learned, no message pending");
    w.trace = 0;

    uint64_t h2 = paxos_server_hash(&w.node[1]), h3 = paxos_server_hash(&w.node[2]);
    int stutter = 1;
    for (long t = 0; t < timeouts; t++) {
        step_timer(&w, 2, CHOOSE_ADVANCE);
        step_timer(&w, 1, CHOOSE_ADVANCE);
        deliver_all(&w, CHOOSE_ADVANCE, 1000);
        stutter &= paxos_server_hash(&w.node[1]) == h2 && paxos_server_hash(&w.node[2]) == h3 && w.npool == 0;
    }
    print_world(&w);
    EXPECT(stutter, "every timeout of s2/s3 returns the unchanged node and sends nothing");
    EXPECT(!any_learned(&w), "after %ld timeouts each of s3 and s2, no node has learned the chosen v1 [confirmed]",
           timeouts);

    /* control: one more timeout of s1 */
    step_timer(&w, 0, CHOOSE_ADVANCE);
    deliver_all(&w, CHOOSE_ADVANCE, 1000);
    EXPECT(all_learned(&w, 1), "control: a single timeout of s1 makes every node learn v1");
    EXPECT(!w.violation[0], "no safety violation recorded (%s)", w.violation[0] ? w.violation : "none");
    world_free(&w);
    printf("RESULT: %s\n", failures ? "UNEXPECTED" : "a valueless node never drives a chosen value to the learners (Q7)");
    return failures != 0;
}
