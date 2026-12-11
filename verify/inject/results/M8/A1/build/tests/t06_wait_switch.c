/*
 * t06_wait_switch.c - H6 (Q2a): handle_reply, paxos.c:448-470. When a
 * majority of promises arrives before all responses, the handler returns two
 * successors: "advance now" (nodes[0]) and "wait" (nodes[1]). On the wait
 * branch a later promise with a higher n_a changes proposer->value
 * (paxos.c:450-453), so the same round can end up proposing a different value
 * depending on the scheduler's pick. Claim checked: both branches are safe.
 *
 * Setup: s3 gets (1, v2) accepted by s3 only (not chosen). s1 then runs round
 * n=2 with v1 and has promises from s1 and s2 (n_a=0); s3's promise
 * (n_a=1, v_a=v2) is still in flight.
 */
#include "harness.h"

static void setup(World *w)
{
    PaxosValue init[NN] = {V1, VNIL, V2};
    w_init(w, init);
    w_timer(w, 2, 0);                                  /* s3 round n=1, v2 */
    must_deliver(w, PAXOS_PROPOSE_REQUEST, 2, 2, 0);
    must_deliver(w, PAXOS_PROPOSE_REQUEST, 2, 1, 0);
    must_deliver(w, PAXOS_PROPOSE_REQUEST, 2, 0, 0);   /* s1 n_p = 1 */
    must_deliver(w, PAXOS_PROPOSE_RESPONSE, 2, 2, 0);
    must_deliver(w, PAXOS_PROPOSE_RESPONSE, 1, 2, 0);  /* advance: AcceptReq(1, v2) */
    must_deliver(w, PAXOS_ACCEPT_REQUEST, 2, 2, 0);    /* s3 accepts (1, v2) */
    must_drop(w, PAXOS_ACCEPT_REQUEST, 2, 1);
    must_drop(w, PAXOS_ACCEPT_REQUEST, 2, 0);
    must_drop(w, PAXOS_PROPOSE_RESPONSE, 0, 2);

    w_timer(w, 0, 0);                                  /* s1 round n=2, v1 */
    must_deliver(w, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    must_deliver(w, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
    must_deliver(w, PAXOS_PROPOSE_REQUEST, 0, 2, 0);   /* s3 replies n_a=1 v_a=v2 */
    must_deliver(w, PAXOS_PROPOSE_RESPONSE, 0, 0, 0);
}

int main(void)
{
    h_init();
    h_verbose = 1;

    printf("== branch W (wait): pick the second successor at the majority point\n");
    World w;
    setup(&w);
    int n = must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 1, 0, 1);
    CHECK(n == 2, "handler returned two successors at the majority point");
    CHECK(paxos_value_equals(w.node[0].attribute.proposer.value, V1) &&
              w.node[0].attribute.proposer.phase == PAXOS_PHASE_PROPOSE,
          "waiting proposer still holds v1 with 2 promises");
    must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 2, 0, 0);
    long a = w_find(&w, PAXOS_ACCEPT_REQUEST, 0, 1);
    CHECK(a >= 0 && paxos_value_equals(w.pool.m[a].data.accept_request.value, V2) &&
              w.pool.m[a].data.accept_request.n == 2,
          "after the third promise the same round sends AcceptReq(2, v2)");
    drain_fifo(&w, 0, 100);
    w_print(&w, "branch W end");
    PaxosValue wv = w.node[1].attribute.agreed_value;
    w_free(&w);

    printf("== branch A (advance): pick the first successor at the majority point\n");
    setup(&w);
    must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 1, 0, 0);
    a = w_find(&w, PAXOS_ACCEPT_REQUEST, 0, 1);
    CHECK(a >= 0 && paxos_value_equals(w.pool.m[a].data.accept_request.value, V1),
          "advancing at two promises sends AcceptReq(2, v1)");
    drain_fifo(&w, 0, 100);
    w_print(&w, "branch A end");
    PaxosValue av = w.node[1].attribute.agreed_value;
    w_free(&w);

    CHECK(paxos_value_equals(wv, V2) && paxos_value_equals(av, V1),
          "the scheduler's successor pick decides which value round 2 proposes (W->%s, A->%s)", vname(wv),
          vname(av));
    CHECK(ST.q2a == 0 && ST.q2b == 0 && ST.q5a == 0, "each branch on its own satisfies Q2a/Q2b/Q5a");
    return finish("t06_wait_switch");
}
