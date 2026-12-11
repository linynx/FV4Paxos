/*
 * H5 (Q2a, Q2b, Q4): same mechanism as H4, in phase 1. A duplicated
 * Promise is counted twice after another explored branch zeroed the
 * proposer's shared response bits (paxos.c:394, 439 via the shallow copy at
 * 95-105). The proposer thereby skips the promise carrying (1, v1) and
 * proposes its own value at a higher ballot: two different values chosen.
 *
 * Scenario (s1 = v1, s2 = v2, s3 = nil), copies made with paxos_server_copy:
 *   Ballot 1 (ordinary): timer s1; Prepare to s1,s2; both promises to s1;
 *     Accept(1,v1) accepted by s1 and s2  => v1 CHOSEN; s1 decides, learns v1.
 *   Ballot 2: timer s2 (n = 2); Prepare(2) delivered to s3 and s1;
 *     PrepareResp(s3->s2, n_a=0) delivered to s2 WITH duplication -> stored G.
 *   Branch A (from G): PrepareResp(s1->s2, n_a=1, v1) -> s2 adopts v1 (correct).
 *   Branch B (from G): duplicate PrepareResp(s3->s2) counted again ->
 *     Accept(2, v2); accepted by s3 and s2 => v2 CHOSEN as well.
 *     s2 decides v2; s3 learns v2 while s1 holds v1; s1 then flips to v2.
 */
#include "harness.h"

static void world_fork(World *dst, const World *src)
{
    memcpy(dst, src, sizeof *dst);
    for (int i = 0; i < 3; i++) {
        if (paxos_server_copy(&src->node[i], &dst->node[i]) != PAXOS_OK) {
            exit(2);
        }
    }
}

int main(void)
{
    const char *init[3] = {"v1", "v2", NULL};
    const char *vals[2] = {"v1", "v2"};
    World *G = calloc(1, sizeof *G);
    World *A = calloc(1, sizeof *A);
    world_init(G, init);
    G->verbose = 1;

    printf("--- ballot 1 by s1\n");
    timer(G, 0);
    deliver(G, MUST(find(G, PAXOS_PROPOSE_REQUEST, 0, 0)));
    deliver(G, MUST(find(G, PAXOS_PROPOSE_REQUEST, 0, 1)));
    deliver(G, MUST(find(G, PAXOS_PROPOSE_RESPONSE, 0, 0)));
    deliver(G, MUST(find(G, PAXOS_PROPOSE_RESPONSE, 1, 0)));
    deliver(G, MUST(find(G, PAXOS_ACCEPT_REQUEST, 0, 0)));
    deliver(G, MUST(find(G, PAXOS_ACCEPT_REQUEST, 0, 1)));
    printf("v1 chosen after ballot 1: %d\n", is_chosen(G, V("v1")));
    deliver(G, MUST(find(G, PAXOS_ACCEPT_RESPONSE, 0, 0)));
    deliver(G, MUST(find(G, PAXOS_ACCEPT_RESPONSE, 1, 0)));
    deliver(G, MUST(find(G, PAXOS_DECIDE_REQUEST, 0, 0)));

    printf("--- ballot 2 by s2\n");
    timer(G, 1);
    deliver(G, MUST(find(G, PAXOS_PROPOSE_REQUEST, 1, 2)));
    deliver(G, MUST(find(G, PAXOS_PROPOSE_REQUEST, 1, 0)));
    deliver_pick(G, MUST(find(G, PAXOS_PROPOSE_RESPONSE, 2, 1)), true, 0); /* dup kept */

    printf("--- branch A (explored first, then abandoned)\n");
    world_fork(A, G);
    A->verbose = 1;
    deliver(A, MUST(find(A, PAXOS_PROPOSE_RESPONSE, 0, 1)));
    printf("branch A: s2 proposes value %s in ballot 2 (adopted from s1)\n",
           vstr(A->node[1].attribute.proposer.value));

    printf("--- branch B (from the same stored G)\n");
    int before = G->violations;
    deliver(G, MUST(find(G, PAXOS_PROPOSE_RESPONSE, 2, 1))); /* the duplicate */
    printf("branch B: s2 proposes value %s in ballot %lld\n", vstr(G->node[1].attribute.proposer.value),
           (long long)G->node[1].attribute.proposer.n);
    deliver(G, MUST(find(G, PAXOS_ACCEPT_REQUEST, 1, 2)));
    deliver(G, MUST(find(G, PAXOS_ACCEPT_REQUEST, 1, 1)));
    int chosen = count_chosen(G, vals, 2);
    printf("[Q2a] chosen values now: v1=%d v2=%d\n", is_chosen(G, V("v1")), is_chosen(G, V("v2")));
    if (chosen > 1) {
        violation(G, "Q2a: two different values chosen");
    }
    deliver(G, MUST(find(G, PAXOS_ACCEPT_RESPONSE, 2, 1)));
    deliver(G, MUST(find(G, PAXOS_ACCEPT_RESPONSE, 1, 1)));
    deliver(G, MUST(find(G, PAXOS_DECIDE_REQUEST, 1, 2))); /* s3 learns v2 */
    deliver(G, MUST(find(G, PAXOS_DECIDE_REQUEST, 1, 0))); /* s1 v1 -> v2 */
    world_print(G);
    printf("RESULT: %d property violations in branch B\n", G->violations - before);
    return G->violations - before > 0 ? 1 : 0;
}
