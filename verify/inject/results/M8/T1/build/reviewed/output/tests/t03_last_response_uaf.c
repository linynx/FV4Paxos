/*
 * H3 (Q1): heap-use-after-free inside the library on a plain linear run in
 * which the scheduler frees nothing and every handler call has exactly one
 * successor.
 *
 * handle_reply: when the majority is reached by the last outstanding
 * response (response_count == total), advance_proposer builds out->nodes[0]
 * as a shallow copy of `current` and then paxos_server_free(&current)
 * (paxos.c:457-459) frees the responses buffer the returned successor still
 * points at. The next reply handled by that successor reads/writes freed
 * memory (paxos.c:434/439).
 *
 * Scenario (single-successor steps only):
 *   timer s2 (v2) -> Prepare n=1; deliver Prepare(s2->s2)      (s2.n_p = 1)
 *   timer s1 (v1) -> Prepare n=1 to s1,s2,s3
 *   deliver Prepare(s1->s2)  -> rejected (1 > 1 is false)
 *   deliver Prepare(s1->s1), Prepare(s1->s3) -> ok
 *   deliver to s1: PrepareResp(s2, ok=0), PrepareResp(s1, ok=1), PrepareResp(s3, ok=1)
 *       -> majority reached at the 3rd response -> 1 successor, dangling buffer
 *   deliver Accept(s1->s1); deliver AcceptResp(s1->s1) -> UAF
 * mode "timer": instead fire s1's timer in that state -> double free at
 * paxos.c:251 (the always-enabled timer event of s1 aborts, cf. Q6).
 */
#include "harness.h"

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "reply";
    const char *init[3] = {"v1", "v2", NULL};
    World *w = calloc(1, sizeof *w);
    world_init(w, init);
    w->verbose = 1;
    timer(w, 1);
    deliver(w, MUST(find(w, PAXOS_PROPOSE_REQUEST, 1, 1)));
    timer(w, 0);
    deliver(w, MUST(find(w, PAXOS_PROPOSE_REQUEST, 0, 1)));
    deliver(w, MUST(find(w, PAXOS_PROPOSE_REQUEST, 0, 0)));
    deliver(w, MUST(find(w, PAXOS_PROPOSE_REQUEST, 0, 2)));
    size_t c;
    c = deliver(w, MUST(find(w, PAXOS_PROPOSE_RESPONSE, 1, 0)));
    printf("  successors offered: %zu\n", c);
    c = deliver(w, MUST(find(w, PAXOS_PROPOSE_RESPONSE, 0, 0)));
    printf("  successors offered: %zu\n", c);
    c = deliver(w, MUST(find(w, PAXOS_PROPOSE_RESPONSE, 2, 0)));
    printf("  successors offered: %zu\n", c);
    world_print(w);
    printf("s1 now in phase %s, responses=%p\n", paxos_phase_name(w->node[0].attribute.proposer.phase),
           (void *)w->node[0].attribute.proposer.responses);
    if (strcmp(mode, "timer") == 0) {
        printf("firing s1's timer instead...\n");
        fflush(stdout);
        timer(w, 0); /* paxos_start_propose frees the dangling buffer again */
        printf("not reached under ASan\n");
        return 0;
    }
    deliver(w, MUST(find(w, PAXOS_ACCEPT_REQUEST, 0, 0)));
    printf("delivering AcceptResp(s1->s1) to s1...\n");
    fflush(stdout);
    deliver(w, MUST(find(w, PAXOS_ACCEPT_RESPONSE, 0, 0)));
    printf("not reached under ASan\n");
    return 0;
}
