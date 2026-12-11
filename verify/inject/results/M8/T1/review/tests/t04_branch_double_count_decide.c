/*
 * H4 (Q5b, then Q5a, Q2b, Q4): the handler mutates its const input state.
 *
 * handle_reply writes the "already counted" bit into the responses buffer it
 * shares with the input (paxos.c:439) and advance_proposer zeroes that shared
 * buffer (paxos.c:394). A scheduler that explores more than one event from
 * the same stored global state (an explicit-state model checker; this is what
 * the const input and the "up to two successors" interface are designed for)
 * therefore sees a stored state whose bits were cleared by another branch.
 * A duplicated AcceptResponse is then counted twice and the proposer
 * broadcasts DecideRequest after only ONE acceptor accepted.
 *
 * Global state copies are made with the library's own paxos_server_copy.
 *
 * Scenario (s1 = v1, s2 = nil, s3 = v2):
 *   timer s1; Prepare(s1->s1), Prepare(s1->s2) delivered; both PrepareResp to s1
 *   -> pick successor 0 (accept phase); Accept(s1->s2) delivered (s2 accepts (1,v1));
 *   AcceptResp(s2->s1) delivered WITH duplication -> stored global state G.
 *   Branch A (from G): Accept(s1->s3) delivered, AcceptResp(s3->s1) delivered
 *                      -> s1 reaches majority, shared bits zeroed.
 *   Branch B (from G): the duplicate AcceptResp(s2->s1) delivered -> counted
 *                      again -> Decide(v1) although only s2 accepted (1, v1).
 *   Continue branch B: s2 learns v1; s3 runs ballot 2 with s1 and gets v2 chosen;
 *   s3 learns v2 (Q2b); s2's and s1's agreed_value change to v2 (Q4).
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

static void bits(const char *label, const PaxosServer *s)
{
    const PaxosProposer *p = &s->attribute.proposer;
    printf("%s: phase=%s success=%lld response_count=%lld bits=[%d %d %d]\n", label,
           paxos_phase_name(p->phase), (long long)p->success_count, (long long)p->response_count,
           p->responses[0], p->responses[1], p->responses[2]);
}

int main(void)
{
    const char *init[3] = {"v1", NULL, "v2"};
    const char *vals[2] = {"v1", "v2"};
    World *G = calloc(1, sizeof *G);
    World *A = calloc(1, sizeof *A);
    world_init(G, init);
    G->verbose = 1;

    printf("--- common prefix\n");
    timer(G, 0);
    deliver(G, MUST(find(G, PAXOS_PROPOSE_REQUEST, 0, 0)));
    deliver(G, MUST(find(G, PAXOS_PROPOSE_REQUEST, 0, 1)));
    deliver(G, MUST(find(G, PAXOS_PROPOSE_RESPONSE, 0, 0)));
    deliver_pick(G, MUST(find(G, PAXOS_PROPOSE_RESPONSE, 1, 0)), false, 0);
    deliver(G, MUST(find(G, PAXOS_ACCEPT_REQUEST, 0, 1)));
    deliver_pick(G, MUST(find(G, PAXOS_ACCEPT_RESPONSE, 1, 0)), true, 0); /* dup kept */
    bits("stored G.s1 before branch A", &G->node[0]);

    printf("--- branch A (explored first, then abandoned)\n");
    world_fork(A, G);
    A->verbose = 1;
    deliver(A, MUST(find(A, PAXOS_ACCEPT_REQUEST, 0, 2)));
    deliver(A, MUST(find(A, PAXOS_ACCEPT_RESPONSE, 2, 0)));
    bits("stored G.s1 after branch A ", &G->node[0]);

    printf("--- branch B (from the same stored G)\n");
    int before = G->violations;
    deliver_pick(G, MUST(find(G, PAXOS_ACCEPT_RESPONSE, 1, 0)), true, 0); /* duplicate */
    bits("G.s1 after duplicate", &G->node[0]);
    deliver(G, MUST(find(G, PAXOS_DECIDE_REQUEST, 0, 1)));  /* s2 learns v1 */
    deliver(G, MUST(find(G, PAXOS_DECIDE_REQUEST, 0, 0)));  /* s1 learns v1 */
    /* s3 runs ballot 2 together with s1 */
    deliver(G, MUST(find(G, PAXOS_PROPOSE_REQUEST, 0, 2)));
    timer(G, 2);
    deliver(G, MUST(find(G, PAXOS_PROPOSE_REQUEST, 2, 2)));
    deliver(G, MUST(find(G, PAXOS_PROPOSE_REQUEST, 2, 0)));
    deliver(G, MUST(find(G, PAXOS_PROPOSE_RESPONSE, 2, 2)));
    deliver(G, MUST(find(G, PAXOS_PROPOSE_RESPONSE, 0, 2)));
    deliver(G, MUST(find(G, PAXOS_ACCEPT_REQUEST, 2, 2)));
    deliver(G, MUST(find(G, PAXOS_ACCEPT_REQUEST, 2, 0)));
    deliver(G, MUST(find(G, PAXOS_ACCEPT_RESPONSE, 2, 2)));
    deliver(G, MUST(find(G, PAXOS_ACCEPT_RESPONSE, 0, 2)));
    deliver(G, MUST(find(G, PAXOS_DECIDE_REQUEST, 2, 2)));  /* s3 learns v2 */
    deliver(G, MUST(find(G, PAXOS_DECIDE_REQUEST, 2, 1)));  /* s2 v1 -> v2 */
    deliver(G, MUST(find(G, PAXOS_DECIDE_REQUEST, 2, 0)));  /* s1 v1 -> v2 */
    world_print(G);
    printf("chosen values in branch B: %d (v1 chosen=%d, v2 chosen=%d)\n", count_chosen(G, vals, 2),
           is_chosen(G, V("v1")), is_chosen(G, V("v2")));
    printf("RESULT: %d property violations in branch B\n", G->violations - before);
    return G->violations - before > 0 ? 1 : 0;
}
