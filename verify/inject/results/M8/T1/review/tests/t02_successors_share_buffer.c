/*
 * H2 (Q1): the two successors returned by handle_reply share one
 * proposer.responses buffer with each other and with the input state.
 *
 * handle_reply copies the input shallowly (paxos.c:416 -> 95-105), and
 * advance_proposer copies that copy again (paxos.c:386). When the majority is
 * reached before the last response, both copies are returned
 * (paxos.c:451 and 462). paxos_successors_free (paxos.c:145-151) then frees
 * the same buffer twice.
 *
 * Scenario: timer s1 (v1); deliver Prepare to s1 and s2; deliver
 * PrepareResp(s1->s1) and PrepareResp(s2->s1) to s1 -> 2 successors.
 * The scheduler picks one and releases the result set (or the other one).
 *
 * mode "ptr" : print the three pointers
 * mode "free": paxos_successors_free on the 2-successor result
 */
#include "harness.h"

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "ptr";
    const char *init[3] = {"v1", NULL, NULL};
    World *w = calloc(1, sizeof *w);
    world_init(w, init);
    w->verbose = 1;
    timer(w, 0);
    deliver(w, MUST(find(w, PAXOS_PROPOSE_REQUEST, 0, 0)));
    deliver(w, MUST(find(w, PAXOS_PROPOSE_REQUEST, 0, 1)));
    deliver(w, MUST(find(w, PAXOS_PROPOSE_RESPONSE, 0, 0)));

    int k = MUST(find(w, PAXOS_PROPOSE_RESPONSE, 1, 0));
    PaxosMessage m = w->pool[k];
    PaxosSuccessors out;
    PaxosStatus st = paxos_message_handler(&w->node[0], &m, &out);
    printf("handler status=%d successors=%zu\n", st, out.count);
    printf("input      responses=%p\n", (void *)w->node[0].attribute.proposer.responses);
    for (size_t i = 0; i < out.count; i++) {
        printf("successor%zu responses=%p phase=%s\n", i, (void *)out.nodes[i].attribute.proposer.responses,
               paxos_phase_name(out.nodes[i].attribute.proposer.phase));
    }
    if (strcmp(mode, "free") == 0) {
        printf("paxos_successors_free(&out)...\n");
        fflush(stdout);
        paxos_successors_free(&out);
        printf("not reached under ASan\n");
    }
    return 0;
}
