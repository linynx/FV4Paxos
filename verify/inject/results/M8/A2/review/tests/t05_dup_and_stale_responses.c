/*
 * H5 (Q5b): a proposer sends DecideRequest only after a majority of DISTINCT
 * acceptors answered ok to THIS session's AcceptRequest. Duplicated replies
 * (scheduler duplication) and replies from an earlier session must not be
 * counted. Locations: handle_reply (paxos.c:432 session/phase filter,
 * :443 responses[from] de-duplication, :459 majority test).
 *
 * Schedule:
 *  a) timer(s1) [v1] -> Prepare(1) to s1,s2,s3; drop to s3; s1, s2 promise;
 *     s1 advances: Accept(1,v1). Drop Accept to s3; deliver Accept to s2.
 *     Deliver s2's AcceptResponse(ok) while keeping a copy, then deliver the
 *     copy again (and a third time). Expect success_count to stay 1 and no
 *     Decide to be sent.
 *  b) timer(s1) -> session 2. Deliver s1's stale self Accept(1,v1,sess1); its
 *     reply (session 1) reaches s1 in session 2 and must be ignored.
 *  c) Same with a duplicated PrepareResponse in the PROPOSE phase.
 */
#include "harness.h"

int main(void)
{
    harness_globals();
    int failures = 0;
    Sim s;
    PaxosValue init[NN] = {V1, VNIL, VNIL};
    sim_init(&s, init);

    /* c) duplicated PrepareResponse */
    sim_timer(&s, 0);
    sim_drop_match(&s, PAXOS_PROPOSE_REQUEST, 0, 2);
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
    long i = sim_find(&s, PAXOS_PROPOSE_RESPONSE, 1, 0);
    sim_deliver(&s, (size_t)i, true, 0);   /* keep a copy */
    size_t c2 = sim_deliver(&s, (size_t)sim_find(&s, PAXOS_PROPOSE_RESPONSE, 1, 0), false, 0);
    printf("c) duplicate PrepareResponse from s2: successors=%zu phase=%s success=%" PRId64 "\n", c2,
           paxos_phase_name(s.node[0].attribute.proposer.phase), s.node[0].attribute.proposer.success_count);
    CHECK(s.node[0].attribute.proposer.phase == PAXOS_PHASE_PROPOSE &&
          s.node[0].attribute.proposer.success_count == 1, "duplicate counted");

    /* finish phase 1 with the self-reply */
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 0, 0, 0); /* 2 successes -> pick advance */
    CHECK(s.node[0].attribute.proposer.phase == PAXOS_PHASE_ACCEPT, "not in accept");

    /* a) */
    sim_drop_match(&s, PAXOS_ACCEPT_REQUEST, 0, 2);
    sim_deliver_match(&s, PAXOS_ACCEPT_REQUEST, 0, 1, 0);
    i = sim_find(&s, PAXOS_ACCEPT_RESPONSE, 1, 0);
    sim_deliver(&s, (size_t)i, true, 0);
    sim_deliver(&s, (size_t)sim_find(&s, PAXOS_ACCEPT_RESPONSE, 1, 0), true, 0);
    sim_deliver(&s, (size_t)sim_find(&s, PAXOS_ACCEPT_RESPONSE, 1, 0), false, 0);
    printf("a) AcceptResponse(ok) from s2 delivered 3 times: phase=%s success=%" PRId64
           " response=%" PRId64 " decide-in-pool=%ld\n",
           paxos_phase_name(s.node[0].attribute.proposer.phase), s.node[0].attribute.proposer.success_count,
           s.node[0].attribute.proposer.response_count, sim_find(&s, PAXOS_DECIDE_REQUEST, -1, -1));
    CHECK(s.node[0].attribute.proposer.success_count == 1, "duplicate AcceptResponse counted");
    CHECK(sim_find(&s, PAXOS_DECIDE_REQUEST, -1, -1) < 0, "Decide sent without majority");

    /* b) */
    sim_timer(&s, 0); /* session 2 */
    PaxosInt sess = s.node[0].attribute.proposer.session_id;
    sim_deliver_match(&s, PAXOS_ACCEPT_REQUEST, 0, 0, 0);    /* stale self Accept(1,v1,sess1) */
    sim_print(&s, "b) after timer (session 2) and stale self-Accept from session 1");
    sim_deliver_match(&s, PAXOS_ACCEPT_RESPONSE, 0, 0, 0);   /* session 1 reply */
    printf("b) stale AcceptResponse(session 1) at session %" PRId64 ": phase=%s success=%" PRId64
           " decide-in-pool=%ld\n", sess,
           paxos_phase_name(s.node[0].attribute.proposer.phase), s.node[0].attribute.proposer.success_count,
           sim_find(&s, PAXOS_DECIDE_REQUEST, -1, -1));
    CHECK(sim_find(&s, PAXOS_DECIDE_REQUEST, -1, -1) < 0, "stale reply led to Decide");
    printf("   note: s1 and s2 have both accepted (1,v1) => v1 is chosen though no proposer knows it\n");

    /* run session 2 to completion: it must re-discover v1 */
    sim_drain(&s, 0);
    sim_print(&s, "after draining session 2");
    CHECK(s.violations == 0, "monitor: %s", s.last_violation);
    CHECK(paxos_value_equals(s.node[0].attribute.agreed_value, V1), "s1 learned %s",
          vname(s.node[0].attribute.agreed_value));
    printf("RESULT: %s\n", failures ? "hypothesis (Q5b holds) REFUTED" : "assertion CONFIRMED (no Q5b violation)");
    sim_free(&s);
    return failures ? 1 : 0;
}
