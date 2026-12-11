/*
 * H14 (Q3): paxos_send_command stores the command value as initial_value
 * before calling paxos_start_propose and does not restore it when the value is
 * nil (paxos.c:280-288).  Hypothesis: a command carrying nil lets nil be
 * proposed or accepted, violating Q3.
 *
 * (a) s1(v1) starts a round, then receives a nil command mid-round;
 *     everything is delivered afterwards.
 * (b) s1(v1) receives a nil command before proposing, then times out
 *     repeatedly; s2(v2) later proposes.
 */
#include "harness.h"

int main(void)
{
    int failures = 0;
    World w;
    int init[NN] = {1, 2, 0};

    /* (a) */
    world_init(&w, init);
    w.trace = 1;
    step_timer(&w, 0, CHOOSE_ADVANCE);
    step_command(&w, 0, 0);
    EXPECT(w.node[0].attribute.proposer.initial_value.kind == PAXOS_VALUE_NIL &&
               w.node[0].attribute.proposer.phase == PAXOS_PHASE_PROPOSE && vidx(w.node[0].attribute.proposer.value) == 1,
           "(a) nil command returns OK, clears initial_value, but the running round keeps v1");
    deliver_all(&w, CHOOSE_ADVANCE, 1000);
    EXPECT(all_learned(&w, 1), "(a) the running round still decides v1");
    EXPECT(!w.violation[0], "(a) no violation (%s)", w.violation[0] ? w.violation : "none");
    world_free(&w);

    /* (b) */
    world_init(&w, init);
    step_command(&w, 0, 0);
    w.trace = 0;
    for (int t = 0; t < 50; t++) step_timer(&w, 0, CHOOSE_ADVANCE);
    EXPECT(w.npool == 0 && w.node[0].attribute.proposer.phase == PAXOS_PHASE_NONE,
           "(b) after a nil command s1's timer never proposes again (its v1 is gone)");
    w.trace = 1;
    step_timer(&w, 1, CHOOSE_ADVANCE);
    deliver_all(&w, CHOOSE_ADVANCE, 1000);
    EXPECT(all_learned(&w, 2), "(b) s2's v2 is decided; nil never appears in an Accept");
    EXPECT(!w.violation[0], "(b) no violation (%s)", w.violation[0] ? w.violation : "none");
    world_free(&w);
    printf("RESULT: %s\n", failures ? "UNEXPECTED" : "nil command erases the node's proposal; nil is never accepted (Q3 holds)");
    return failures != 0;
}
