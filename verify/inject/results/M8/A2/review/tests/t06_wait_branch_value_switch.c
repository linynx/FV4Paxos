/*
 * H6 (Q2a, Q5b): in the PROPOSE phase handle_reply offers a "wait" successor
 * after a majority (paxos.c:459-471). In that successor a LATER
 * PrepareResponse can still raise n_a_max and replace proposer->value
 * (paxos.c:451-454) before the AcceptRequest is sent. Hypothesis: the value
 * switch after a majority was reached can produce an AcceptRequest that
 * conflicts with a value that is already chosen, or a Decide for a value no
 * majority accepted.
 *
 * Schedule:
 *  1. s3 [v2]: timer -> Prepare(1); deliver to s3 and s2, drop to s1; replies
 *     -> s3 ACCEPT; deliver Accept(1,v2) to s3 only, drop to s1/s2.
 *     (1,v2) is accepted by s3 only: not chosen.
 *  2. s1 [v1]: timer -> Prepare(1), rejected by s2/s3; drain. timer ->
 *     Prepare(2); deliver to s1, s2, s3. Deliver replies s1, s2 (n_a = 0)
 *     -> two successors.
 *       branch A: pick 0 (advance now, value v1)
 *       branch B: pick 1 (wait), then s3's reply (n_a=1, v2) -> value v2,
 *                 forced advance (all 3 answered).
 *  3. drain both branches; compare the decided values and the monitors.
 */
#include "harness.h"

static int run(size_t pick, const char *label)
{
    Sim s;
    PaxosValue init[NN] = {V1, VNIL, V2};
    sim_init(&s, init);
    sim_timer(&s, 2);
    sim_drop_match(&s, PAXOS_PROPOSE_REQUEST, 2, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 2, 2, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 2, 1, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 2, 2, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 1, 2, 0); /* advance */
    sim_drop_match(&s, PAXOS_ACCEPT_REQUEST, 2, 0);
    sim_drop_match(&s, PAXOS_ACCEPT_REQUEST, 2, 1);
    sim_deliver_match(&s, PAXOS_ACCEPT_REQUEST, 2, 2, 0);
    sim_deliver_match(&s, PAXOS_ACCEPT_RESPONSE, 2, 2, 0);

    sim_timer(&s, 0);
    sim_drain(&s, 0);
    sim_timer(&s, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 2, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 0, 0, 0);
    size_t c = sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 1, 0, pick);
    printf("%s: successors at majority=%zu, picked %zu -> s1 phase=%s value=%s\n", label, c, pick,
           paxos_phase_name(s.node[0].attribute.proposer.phase), vname(s.node[0].attribute.proposer.value));
    if (pick == 1) {
        sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 2, 0, 0);
        printf("%s: after s3's late reply (n_a=1,v2): phase=%s value=%s\n", label,
               paxos_phase_name(s.node[0].attribute.proposer.phase), vname(s.node[0].attribute.proposer.value));
    }
    sim_drain(&s, 0);
    sim_print(&s, label);
    PaxosValue cv[2];
    int k = chosen_values(&s, cv);
    printf("%s: chosen=%d (%s) violations=%d\n\n", label, k, k ? vname(cv[0]) : "-", s.violations);
    int bad = s.violations + (k > 1);
    sim_free(&s);
    return bad;
}

int main(void)
{
    harness_globals();
    int bad = run(0, "branch A (advance)") + run(1, "branch B (wait)");
    printf("RESULT: %s\n", bad ? "Q2a/Q5b violation CONFIRMED" :
           "Q2a/Q5b hypothesis REFUTED (both branches legal; outcome depends on successor choice)");
    return bad ? 1 : 0;
}
