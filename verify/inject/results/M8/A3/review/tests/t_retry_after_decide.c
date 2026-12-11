/*
 * H5 (Q4 / Q2b): the learner overwrites agreed_value unconditionally
 * (handle_request, paxos.c:365), and both the timer (paxos_trigger_timer,
 * paxos.c:319-320) and paxos_send_command restart a proposal after the node has
 * decided, starting again from the node's own initial value with n_a_max = 0
 * (paxos_start_propose, paxos.c:268-269).  Hypothesis: a post-decision retry
 * by a node whose own value differs (v2) re-decides v2 and overwrites v1.
 *
 * Schedule: v1 is chosen by {s1, s2}; s3 learns only through Decide (its
 * Accept was dropped, so n_a = 0).  Then s3 is given v2 by a command and runs
 * with promises from {s3, s2}; s1 fires its timer after deciding; s2 fires its
 * timer (own value v2).  Old Decide messages are duplicated at the end.
 */
#include "harness.h"

int main(void)
{
    int failures = 0;
    World w;
    int init[NN] = {1, 2, 0};
    world_init(&w, init);
    w.trace = 1;

    step_timer(&w, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, 1, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, 2, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, 3, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 1, 1, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 2, 1, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_ACCEPT_REQUEST, 1, 1, 0, 0);
    deliver_kind(&w, PAXOS_ACCEPT_REQUEST, 1, 2, 0, 0);
    drop_kind(&w, PAXOS_ACCEPT_REQUEST, 1, 3);
    deliver_kind(&w, PAXOS_ACCEPT_RESPONSE, 1, 1, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_ACCEPT_RESPONSE, 2, 1, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_DECIDE_REQUEST, 1, 1, 1, 0);
    deliver_kind(&w, PAXOS_DECIDE_REQUEST, 1, 2, 1, 0); /* keep a copy for later */
    deliver_kind(&w, PAXOS_DECIDE_REQUEST, 1, 3, 1, 0); /* keep a copy for later */
    print_world(&w);
    EXPECT(all_learned(&w, 1), "all nodes learned v1");
    EXPECT(w.node[2].attribute.n_a == 0 && vidx(w.node[2].attribute.v_a) == 1,
           "s3 learned via Decide only (n_a=0, v_a=v1)");

    /* s3 gets v2 by command, hears only s3 and s2 */
    step_command(&w, 2, 2);
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 3, 3, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 3, 2, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 3, 3, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 2, 3, 0, CHOOSE_ADVANCE);
    EXPECT(vidx(w.node[2].attribute.proposer.value) == 1, "s3's post-decision proposal adopts v1, not v2");

    /* s1 retries after deciding (timer is never disabled) */
    PaxosInt sess = w.node[0].attribute.proposer.session_id;
    step_timer(&w, 0, CHOOSE_ADVANCE);
    EXPECT(w.node[0].attribute.proposer.session_id == sess + 1 &&
               w.node[0].attribute.proposer.phase == PAXOS_PHASE_PROPOSE,
           "s1 starts a new round after it has decided [behaviour confirmed]");
    step_timer(&w, 1, CHOOSE_ADVANCE); /* s2, own value v2 */
    deliver_all(&w, CHOOSE_ADVANCE, 10000);
    print_world(&w);
    EXPECT(all_learned(&w, 1), "after all retries every node still holds v1");
    EXPECT(w.decide_broadcasts >= 2, "Decide was broadcast %ld times, always with v1", w.decide_broadcasts);
    EXPECT(!w.violation[0], "no safety violation recorded (%s)", w.violation[0] ? w.violation : "none");
    world_free(&w);
    printf("RESULT: %s\n", failures ? "UNEXPECTED" : "post-decision retries re-decide the same value; Q4 not violated");
    return failures != 0;
}
