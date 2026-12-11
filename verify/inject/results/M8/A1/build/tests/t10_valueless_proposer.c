/*
 * t10_valueless_proposer.c - H10 (Q7): paxos_start_propose returns at once
 * when initial_value is nil (paxos.c:240-242). A node that started with no
 * value therefore never runs phase 1, even to finish a value that other
 * nodes already accepted, and a node that missed a DecideRequest has no way to
 * ask for it.
 *
 * Scenario: s1 (v1) gets (1, v1) accepted by s1 and s2, so v1 is chosen, but
 * s2's AcceptResponse and s1's messages to s3 are dropped, and s1 never times
 * out again. From then on only s3 (no value) keeps timing out, and every
 * message among the majority {s2, s3} is delivered. Nobody ever learns.
 * Control: the same prefix where s3 starts with v2 instead: s3's retries
 * recover v1 and everyone learns it.
 */
#include "harness.h"

static void prefix(World *w)
{
    w_timer(w, 0, 0);
    must_deliver(w, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    must_deliver(w, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
    must_drop(w, PAXOS_PROPOSE_REQUEST, 0, 2);
    must_deliver(w, PAXOS_PROPOSE_RESPONSE, 0, 0, 0);
    must_deliver(w, PAXOS_PROPOSE_RESPONSE, 1, 0, 0);  /* advance */
    must_deliver(w, PAXOS_ACCEPT_REQUEST, 0, 0, 0);
    must_deliver(w, PAXOS_ACCEPT_REQUEST, 0, 1, 0);    /* v1 chosen at n=1 by s1, s2 */
    must_drop(w, PAXOS_ACCEPT_REQUEST, 0, 2);
    must_drop(w, PAXOS_ACCEPT_RESPONSE, 1, 0);
    must_deliver(w, PAXOS_ACCEPT_RESPONSE, 0, 0, 0);   /* s1: 1 ok of 2 received, cannot decide */
}

static int run_s3_rounds(World *w, int rounds)
{
    for (int k = 0; k < rounds; k++) {
        w_timer(w, 2, 0);
        /* Deliver everything among s2 and s3; s1 is outside the majority. */
        for (size_t i = 0; i < w->pool.n;) {
            int f = addr_index(w->pool.m[i].from), t = addr_index(w->pool.m[i].to);
            if (f != 0 && t != 0) {
                w_deliver(w, i, 0, false);
                i = 0;
            } else if (f != t) {
                w_drop(w, i);
            } else {
                i++;
            }
        }
    }
    return any_agreed(w);
}

int main(void)
{
    h_init();
    h_verbose = 1;

    printf("== s3 has no value\n");
    World w;
    PaxosValue init[NN] = {V1, VNIL, VNIL};
    w_init(&w, init);
    prefix(&w);
    CHECK(is_chosen(&w, V1), "v1 is chosen (s1 and s2 accepted (1, v1))");
    h_verbose = 0;
    size_t trace_before = h_trace_n;
    int learned = run_s3_rounds(&w, 1000);
    h_verbose = 1;
    w_print(&w, "after 1000 timeouts of s3");
    CHECK(learned == 0, "after 1000 timeouts of s3 nobody learned (agreed nodes=%d)", learned);
    CHECK(w.node[2].attribute.proposer.session_id == 0 && h_trace_n - trace_before == 1000,
          "s3 never started a round: session_id=%" PRId64 ", 1000 timer steps sent no message",
          w.node[2].attribute.proposer.session_id);
    w_free(&w);

    printf("== control: s3 starts with v2\n");
    PaxosValue init2[NN] = {V1, VNIL, V2};
    w_init(&w, init2);
    prefix(&w);
    h_verbose = 0;
    int rounds = 0;
    while (rounds < 10 && (w.node[1].attribute.agreed_value.kind == PAXOS_VALUE_NIL ||
                           w.node[2].attribute.agreed_value.kind == PAXOS_VALUE_NIL)) {
        run_s3_rounds(&w, 1);
        rounds++;
    }
    h_verbose = 1;
    w_print(&w, "control end");
    CHECK(paxos_value_equals(w.node[1].attribute.agreed_value, V1) &&
              paxos_value_equals(w.node[2].attribute.agreed_value, V1),
          "with a value, s3 recovers v1 in %d round(s) and s2, s3 learn it", rounds);
    w_free(&w);
    return finish("t10_valueless_proposer");
}
