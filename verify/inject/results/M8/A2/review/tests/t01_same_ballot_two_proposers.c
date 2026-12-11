/*
 * H1 (Q2a): proposal numbers are not unique across nodes.
 * paxos_start_propose (paxos.c:243) uses new_n = n_p + 1, so s1 and s2 that
 * both start from n_p = 0 both issue Prepare(1). Classic Paxos requires
 * disjoint ballot sets; the hypothesis is that two proposers can both reach
 * the accept phase with ballot 1 and get different values chosen.
 *
 * Check: s1 = v1, s2 = v2, s3 = nil. Fire s1's and s2's timers, then deliver
 * the six Prepare(1) messages in every one of the 6! = 720 orders. For each
 * order, deliver all replies and choose successor 0 (advance) or 1 (stay)
 * (both variants), then drain the pool. Count how many proposers reach the
 * ACCEPT phase with n = 1 and whether more than one value is ever chosen.
 */
#include "harness.h"

int main(void)
{
    harness_globals();
    int failures = 0;
    int perm[6] = {0, 1, 2, 3, 4, 5};
    long orders = 0, both_accept = 0, s1_wins = 0, s2_wins = 0, none = 0, viol = 0;
    long decided_v1 = 0, decided_v2 = 0;

    /* iterate over all permutations (Heap's algorithm, iterative) */
    int c[6] = {0};
    int idx = 0;
    for (;;) {
        for (int pick = 0; pick < 2; pick++) {
            Sim s;
            PaxosValue init[NN] = {V1, V2, VNIL};
            sim_init(&s, init);
            s.quiet = true;
            sim_timer(&s, 0);
            sim_timer(&s, 1);
            for (int k = 0; k < 6; k++) {
                int from = perm[k] / 3, to = perm[k] % 3;
                sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, from, to, 0);
            }
            /* deliver all PrepareResponses first */
            long i;
            while ((i = sim_find(&s, PAXOS_PROPOSE_RESPONSE, -1, -1)) >= 0) {
                sim_deliver(&s, (size_t)i, false, (size_t)pick);
            }
            int in_accept = 0;
            bool a1 = false, a2 = false;
            for (int n = 0; n < 2; n++) {
                const PaxosProposer *p = &s.node[n].attribute.proposer;
                if (p->phase == PAXOS_PHASE_ACCEPT && p->n == 1) {
                    in_accept++;
                    if (n == 0) a1 = true; else a2 = true;
                }
            }
            if (in_accept > 1) both_accept++;
            else if (a1) s1_wins++;
            else if (a2) s2_wins++;
            else none++;
            sim_drain(&s, 0);
            if (s.node[0].attribute.agreed_value.kind != PAXOS_VALUE_NIL) {
                if (paxos_value_equals(s.node[0].attribute.agreed_value, V1)) decided_v1++;
                else decided_v2++;
            }
            if (s.violations) viol++;
            orders++;
            sim_free(&s);
        }
        /* next permutation */
        while (idx < 6 && c[idx] >= idx) {
            c[idx] = 0;
            idx++;
        }
        if (idx >= 6) break;
        if (idx % 2 == 0) { int t = perm[0]; perm[0] = perm[idx]; perm[idx] = t; }
        else { int t = perm[c[idx]]; perm[c[idx]] = perm[idx]; perm[idx] = t; }
        c[idx]++;
        idx = 0;
    }

    printf("schedules=%ld (720 delivery orders x 2 successor policies)\n", orders);
    printf("both proposers in ACCEPT with n=1: %ld\n", both_accept);
    printf("only s1 in ACCEPT: %ld, only s2 in ACCEPT: %ld, neither: %ld\n", s1_wins, s2_wins, none);
    printf("after drain: s1 learned v1 in %ld, v2 in %ld; schedules with monitor violations: %ld\n",
           decided_v1, decided_v2, viol);

    /* Show one concrete schedule */
    {
        Sim s;
        PaxosValue init[NN] = {V1, V2, VNIL};
        sim_init(&s, init);
        sim_timer(&s, 0);
        sim_timer(&s, 1);
        sim_print(&s, "after timer(s1), timer(s2): both broadcast Prepare(n=1)");
        sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 2, 0); /* s1->s3 first */
        sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 1, 2, 0); /* s2->s3 rejected: 1 > 1 false */
        sim_print(&s, "s3 got Prepare(1) from s1 then from s2");
        sim_drain(&s, 0);
        sim_print(&s, "after draining everything");
        CHECK(s.violations == 0, "violations=%d", s.violations);
        sim_free(&s);
    }

    CHECK(both_accept == 0, "two proposers reached ACCEPT with the same ballot");
    CHECK(viol == 0, "monitor violations in %ld schedules", viol);
    printf("%s\n", failures ? "RESULT: hypothesis CONFIRMED (Q2a broken)" :
                              "RESULT: hypothesis REFUTED (at most one proposer wins ballot 1)");
    return failures ? 1 : 0;
}
