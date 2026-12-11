/*
 * H4 (Q2a, Q3): the DecideRequest handler writes v_a but leaves n_a alone
 * (paxos.c:366). An acceptor that accepted (1, v2) and later receives
 * Decide(v1) reports (n_a=1, v_a=v1) in its next PrepareResponse
 * (paxos.c:348-349), a pair it never accepted. Hypothesis: a later proposer
 * can be steered to a wrong value by this phantom pair.
 *
 * Schedule:
 *  1. timer(s2) [v2] -> Prepare(1); deliver to s2, s3; replies -> s2 ACCEPT;
 *     drop Prepare/Accept to s1; deliver Accept(1,v2) to s3 only (s2's
 *     self-Accept stays pending). s3 now holds (1, v2); (1, v2) is NOT chosen.
 *  2. timer(s1) [v1] -> Prepare(1) rejected by s2, s3; drain s1 traffic.
 *     timer(s1) -> Prepare(2); s3 partitioned; s1, s2 promise with n_a = 0;
 *     s1 proposes v1, s1 and s2 accept (2, v1): v1 chosen; Decide(v1).
 *  3. deliver Decide(v1) to s3 -> s3 reports (1, v1).
 *  4. s3 becomes proposer (command v2) and runs to completion with every
 *     quorum; check the value it decides and the monitors.
 */
#include "harness.h"

int main(void)
{
    harness_globals();
    int failures = 0;
    Sim s;
    PaxosValue init[NN] = {V1, V2, VNIL};
    sim_init(&s, init);

    /* 1 */
    sim_timer(&s, 1);
    sim_drop_match(&s, PAXOS_PROPOSE_REQUEST, 1, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 1, 1, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 1, 2, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 1, 1, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 2, 1, 0); /* majority -> advance */
    sim_drop_match(&s, PAXOS_ACCEPT_REQUEST, 1, 0);
    sim_deliver_match(&s, PAXOS_ACCEPT_REQUEST, 1, 2, 0);   /* s3 accepts (1, v2) */
    sim_drop_match(&s, PAXOS_ACCEPT_RESPONSE, 2, 1);
    sim_print(&s, "step 1: s3 accepted (1,v2); s2 self-Accept pending");

    /* 2 */
    sim_timer(&s, 0);                                   /* Prepare(1) from s1 */
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 2, 0);
    while (sim_find(&s, PAXOS_PROPOSE_RESPONSE, -1, 0) >= 0) {
        sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, -1, 0, 0);
    }
    sim_timer(&s, 0);                                   /* Prepare(2) from s1 */
    sim_drop_match(&s, PAXOS_PROPOSE_REQUEST, 0, 2);
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 0, 0, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 1, 0, 0); /* advance with v1 */
    sim_drop_match(&s, PAXOS_ACCEPT_REQUEST, 0, 2);
    sim_deliver_match(&s, PAXOS_ACCEPT_REQUEST, 0, 0, 0);
    sim_deliver_match(&s, PAXOS_ACCEPT_REQUEST, 0, 1, 0);
    sim_deliver_match(&s, PAXOS_ACCEPT_RESPONSE, 0, 0, 0);
    sim_deliver_match(&s, PAXOS_ACCEPT_RESPONSE, 1, 0, 0); /* advance -> Decide(v1) */
    sim_print(&s, "step 2: v1 chosen at ballot 2 by {s1,s2}; Decide(v1) broadcast");

    /* 3 */
    PaxosInt n_a_before = s.node[2].attribute.n_a;
    sim_deliver_match(&s, PAXOS_DECIDE_REQUEST, 0, 2, 0);
    const PaxosServerAttribute *a3 = &s.node[2].attribute;
    printf("step 3: s3 after Decide(v1): n_a=%" PRId64 " v_a=%s (it accepted (1,v2), never (1,v1))\n",
           a3->n_a, vname(a3->v_a));
    bool phantom = a3->n_a == n_a_before && n_a_before == 1 && paxos_value_equals(a3->v_a, V1);

    /* what s3 now reports to a Prepare */
    PaxosMessage probe = {.kind = PAXOS_PROPOSE_REQUEST, .from = PEERS[2], .to = PEERS[2],
                          .session_id = 77, .data.propose_request.n = 1000};
    PaxosSuccessors out;
    paxos_message_handler(&s.node[2], &probe, &out);
    PaxosMessageList ob = out.nodes[0].response;
    printf("        s3's PrepareResponse to Prepare(1000): ok=%d n_a=%" PRId64 " v_a=%s\n",
           ob.items[0].data.propose_response.ok, ob.items[0].data.propose_response.n_a,
           vname(ob.items[0].data.propose_response.v_a));
    paxos_successors_free(&out);

    /* 4 */
    sim_drain(&s, 0);  /* flush everything, including s2's stale self-Accept(1,v2) */
    long accepts_before = (long)s.acc_count;
    for (int round = 0; round < 3; round++) {
        sim_command(&s, 2, V2);   /* s3 proposes v2; quorum includes its phantom pair */
        sim_drain(&s, 0);
    }
    printf("step 4: acceptances recorded while s3 re-proposed v2:");
    for (size_t i = (size_t)accepts_before; i < s.acc_count; i++) {
        printf(" s%d(%" PRId64 ",%s)", s.acc[i].node + 1, s.acc[i].n, vname(s.acc[i].v));
    }
    printf("\n");
    sim_print(&s, "step 4: after s3 re-proposed v2 three times");
    PaxosValue cv[2];
    int k = chosen_values(&s, cv);
    printf("chosen values=%d (%s); violations=%d %s\n", k, k ? vname(cv[0]) : "-", s.violations,
           s.violations ? s.last_violation : "");
    CHECK(phantom, "phantom (n_a, v_a) pair not produced");
    CHECK(s.violations == 0 && k == 1, "safety impact");
    printf("RESULT: phantom pair %s; safety impact %s\n", phantom ? "CONFIRMED" : "not produced",
           (s.violations == 0 && k == 1) ? "REFUTED" : "CONFIRMED");
    sim_free(&s);
    return failures ? 1 : 0;
}
