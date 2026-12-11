/*
 * U3/U4/U5 (unusual, no property violation shown on honest runs):
 *  U3: DecideRequest overwrites agreed_value and v_a unconditionally and
 *      leaves n_a unchanged (paxos.c:355-358): no local guard for Q4, and an
 *      acceptor can afterwards report (n_a, v_a) pairs it never accepted.
 *  U4: paxos_trigger_timer restarts a round even after the node has decided
 *      (paxos.c:310-311): decided nodes keep proposing forever.
 *  U5: no DecideResponse is ever sent; v_a set by Decide is visible in later
 *      promises.
 *
 * Part 1 (honest run): s1 decides v1 with s1,s2; s3 never saw Accept. Then
 *   s1's timer fires again: a new round starts, it re-adopts v1 (from s1/s2's
 *   n_a = 1) and re-decides v1: Q2a/Q4 stay intact.
 * Part 2 (unit level, message outside the model): deliver a DecideRequest
 *   carrying a different value to a decided node.
 */
#include "harness.h"

int main(void)
{
    const char *init[3] = {"v1", NULL, "v2"};
    World *w = calloc(1, sizeof *w);
    world_init(w, init);
    timer(w, 0);
    deliver(w, MUST(find(w, PAXOS_PROPOSE_REQUEST, 0, 0)));
    deliver(w, MUST(find(w, PAXOS_PROPOSE_REQUEST, 0, 1)));
    deliver(w, MUST(find(w, PAXOS_PROPOSE_RESPONSE, 0, 0)));
    deliver(w, MUST(find(w, PAXOS_PROPOSE_RESPONSE, 1, 0)));
    deliver(w, MUST(find(w, PAXOS_ACCEPT_REQUEST, 0, 0)));
    deliver(w, MUST(find(w, PAXOS_ACCEPT_REQUEST, 0, 1)));
    deliver(w, MUST(find(w, PAXOS_ACCEPT_RESPONSE, 0, 0)));
    deliver(w, MUST(find(w, PAXOS_ACCEPT_RESPONSE, 1, 0)));
    deliver(w, MUST(find(w, PAXOS_DECIDE_REQUEST, 0, 0)));
    deliver(w, MUST(find(w, PAXOS_DECIDE_REQUEST, 0, 2)));
    printf("after decision:\n");
    world_print(w);
    printf("s3 (never accepted) now has n_a=%lld v_a=%s\n", (long long)w->node[2].attribute.n_a,
           vstr(w->node[2].attribute.v_a));
    while (w->npool > 0) {
        drop(w, 0);
    }
    int before = w->npool;
    timer(w, 0); /* decided node retries */
    printf("U4: decided s1 timer -> %d new messages, phase=%s n=%lld\n", w->npool - before,
           paxos_phase_name(w->node[0].attribute.proposer.phase), (long long)w->node[0].attribute.proposer.n);
    for (int guard = 0; guard < 1000 && w->npool > 0; guard++) {
        deliver_pick(w, 0, false, 0);
    }
    world_print(w);
    printf("Part 1 violations: %d\n", w->violations);

    /* Part 2: unit-level probe of the Decide handler */
    PaxosMessage d = {.kind = PAXOS_DECIDE_REQUEST, .from = ADDR[2], .to = ADDR[1], .session_id = 9};
    d.data.decide_request.value = V("v2");
    PaxosSuccessors out;
    paxos_message_handler(&w->node[1], &d, &out);
    printf("U3: s2 agreed %s -> %s after a DecideRequest(v2); n_a=%lld v_a=%s; reply messages=%zu\n",
           vstr(w->node[1].attribute.agreed_value), vstr(out.nodes[0].attribute.agreed_value),
           (long long)out.nodes[0].attribute.n_a, vstr(out.nodes[0].attribute.v_a), out.nodes[0].response.count);
    return 0;
}
