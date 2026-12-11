/*
 * H11 (Q7): the proposer never learns the higher promise carried in a reject.
 * Rejections carry n_p (paxos.c:346, :356) but handle_reply ignores it, and
 * paxos_start_propose picks n = own n_p + 1 (paxos.c:243). The node's own
 * n_p only rises by one per round (its self-Prepare). Hypothesis: a sole
 * proposer whose acceptor lags the majority by G ballots needs G+1 complete
 * timeout rounds before it can win; liveness still holds, but only after a
 * number of rounds linear in the gap (and not at all if the timer always
 * fires before its own self-Prepare is delivered).
 *
 * Setup: s2 [v2] runs G Prepare-only rounds with s3 while s1 is cut off
 * (s2 then stops proposing). Then s1 [v1] alone times out repeatedly with
 * full connectivity; count rounds until s1 learns. Repeat for G = 1, 5, 20.
 * Part 2: if s1 fires its timer twice before its self-Prepare is delivered,
 * the second session reuses the same n.
 */
#include "harness.h"

static int rounds_needed(int gap)
{
    Sim s;
    PaxosValue init[NN] = {V1, V2, VNIL};
    sim_init(&s, init);
    s.quiet = true;
    for (int g = 0; g < gap; g++) {
        sim_timer(&s, 1);
        sim_drop_match(&s, PAXOS_PROPOSE_REQUEST, 1, 0);
        while (sim_find(&s, PAXOS_PROPOSE_REQUEST, -1, -1) >= 0) {
            sim_deliver(&s, (size_t)sim_find(&s, PAXOS_PROPOSE_REQUEST, -1, -1), false, 0);
        }
        /* drop s2's replies so s2 never reaches ACCEPT (Prepare-only rounds) */
        sim_drop_match(&s, PAXOS_PROPOSE_RESPONSE, 2, 1);
        long i;
        while ((i = sim_find(&s, PAXOS_PROPOSE_RESPONSE, 1, 1)) >= 0) {
            sim_deliver(&s, (size_t)i, false, 0);
        }
    }
    printf("gap=%d: s1.n_p=%" PRId64 " s2.n_p=%" PRId64 " s3.n_p=%" PRId64 "; ", gap,
           s.node[0].attribute.n_p, s.node[1].attribute.n_p, s.node[2].attribute.n_p);
    int rounds = 0;
    while (s.node[0].attribute.agreed_value.kind == PAXOS_VALUE_NIL && rounds < 1000) {
        sim_timer(&s, 0);
        sim_drain(&s, 0);
        rounds++;
    }
    printf("s1 needed %d timeout rounds (last ballot %" PRId64 "), learned %s, violations=%d\n", rounds,
           s.node[0].attribute.proposer.n, vname(s.node[0].attribute.agreed_value), s.violations);
    sim_free(&s);
    return rounds;
}

int main(void)
{
    harness_globals();
    int failures = 0;
    int r1 = rounds_needed(1), r5 = rounds_needed(5), r20 = rounds_needed(20);
    CHECK(r1 == 2 && r5 == 6 && r20 == 21, "rounds %d %d %d", r1, r5, r20);

    /* Part 2: impatient timer before the self-Prepare is delivered */
    Sim s;
    PaxosValue init[NN] = {V1, VNIL, VNIL};
    sim_init(&s, init);
    sim_timer(&s, 0);
    PaxosInt n1 = s.node[0].attribute.proposer.n;
    sim_timer(&s, 0);
    PaxosInt n2 = s.node[0].attribute.proposer.n;
    printf("part 2: two timeouts before self-Prepare delivery -> ballots %" PRId64 " and %" PRId64 "\n", n1, n2);
    sim_free(&s);
    printf("RESULT: linear catch-up %s\n", failures ? "NOT as predicted" : "CONFIRMED (rounds = gap + 1)");
    return failures ? 1 : 0;
}
