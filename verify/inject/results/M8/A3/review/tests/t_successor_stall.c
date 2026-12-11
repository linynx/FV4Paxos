/*
 * H10 (Q7): when a reply completes a majority, handle_reply returns two
 * successors, the advanced node and the node that stays in the old phase
 * (paxos.c:459-467).  Hypothesis: liveness depends on the scheduler eventually
 * picking the advancing successor.  If it always picks the other one, the round
 * dies once every acceptor's reply has been counted (later copies are ignored
 * because responses[from] is set, paxos.c:443-445), and only a new timer helps.
 * So a single proposer that keeps timing out, with every message delivered
 * (and even duplicated), never makes any node learn.
 *
 * usage: t_successor_stall [rounds]
 */
#include "harness.h"

int main(int argc, char **argv)
{
    int failures = 0;
    long rounds = argc > 1 ? atol(argv[1]) : 1000;
    World w;
    int init[NN] = {1, 0, 0};
    world_init(&w, init);

    /* round 1 in detail: promises are duplicated, every fork picks "stay" */
    w.trace = 1;
    step_timer(&w, 0, CHOOSE_STAY);
    for (int a = 1; a <= NN; a++) deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, a, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 1, 1, 0, CHOOSE_STAY);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 2, 1, 1, CHOOSE_STAY);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 3, 1, 1, CHOOSE_STAY);
    printf("  -> all three promises counted, scheduler kept the non-advancing successor each time\n");
    /* the remaining duplicates are now offered with the advancing choice */
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 2, 1, 0, CHOOSE_ADVANCE);
    size_t forks_after_dup = w.last_successors;
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 3, 1, 0, CHOOSE_ADVANCE);
    forks_after_dup += w.last_successors;
    print_world(&w);
    EXPECT(w.node[0].attribute.proposer.phase == PAXOS_PHASE_PROPOSE && w.npool == 0 && forks_after_dup == 2,
           "round is dead: phase still propose, successes=%" PRId64 ", pool empty, duplicate replies yield a single "
           "unchanged successor",
           w.node[0].attribute.proposer.success_count);
    w.trace = 0;

    /* many more rounds with the same policy */
    for (long r = 1; r < rounds; r++) {
        step_timer(&w, 0, CHOOSE_STAY);
        deliver_all(&w, CHOOSE_STAY, 1000);
    }
    print_world(&w);
    EXPECT(!any_learned(&w) && w.nacc == 0,
           "%ld timeouts of the only proposer, all messages delivered: nobody accepted or learned [confirmed]", rounds);

    /* control: the same schedule with the advancing pick */
    step_timer(&w, 0, CHOOSE_ADVANCE);
    deliver_all(&w, CHOOSE_ADVANCE, 1000);
    print_world(&w);
    EXPECT(all_learned(&w, 1), "one round with the advancing pick: all nodes learn v1");
    EXPECT(!w.violation[0], "no safety violation recorded (%s)", w.violation[0] ? w.violation : "none");
    world_free(&w);
    printf("RESULT: %s\n", failures ? "UNEXPECTED" : "progress requires fairness on the successor choice (Q7)");
    return failures != 0;
}
