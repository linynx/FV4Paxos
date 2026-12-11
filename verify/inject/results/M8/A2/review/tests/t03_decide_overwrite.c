/*
 * H3 (Q4, Q2b): handle_request for PAXOS_DECIDE_REQUEST (paxos.c:364-368)
 * assigns agreed_value unconditionally: no check that agreed_value is unset
 * or equal, no ballot. Hypothesis: a node that has learned v1 can later be
 * switched to v2 by a second DecideRequest, violating Q4/Q2b.
 *
 * Part 1 (unit level, forged input): learn v1 via a real run, then hand the
 *   handler a DecideRequest(v2) that no proposer sent. This shows the handler
 *   itself has no guard.
 * Part 2 (reachability): the only producer of DecideRequest is
 *   advance_proposer (paxos.c:410-412) after a majority of AcceptResponses.
 *   Run the real protocol through the schedules that come closest to two
 *   decisions: the decided node keeps timing out and receives a command for
 *   the other value, while a second proposer with the other value competes.
 *   Count Decide broadcasts by value.
 */
#include "harness.h"

static uint64_t st = 0x1234567ULL;
static uint64_t rnd(void) { st ^= st << 13; st ^= st >> 7; st ^= st << 17; return st; }

int main(void)
{
    harness_globals();
    int failures = 0;

    /* Part 1 */
    Sim s;
    PaxosValue init[NN] = {V1, VNIL, VNIL};
    sim_init(&s, init);
    s.quiet = true;
    sim_timer(&s, 0);
    sim_drain(&s, 0);
    sim_print(&s, "after one clean round by s1");
    PaxosMessage forged = {.kind = PAXOS_DECIDE_REQUEST, .from = PEERS[1], .to = PEERS[2],
                           .session_id = 1, .data.decide_request.value = V2};
    pool_add(&s, forged);
    s.quiet = false; /* print every monitor hit for the forged step */
    sim_deliver(&s, s.pool_count - 1, false, 0);
    printf("part 1: s3 agreed_value after forged Decide(v2) = %s ; monitor hits=%d\n",
           vname(s.node[2].attribute.agreed_value), s.violations);
    bool unguarded = paxos_value_equals(s.node[2].attribute.agreed_value, V2);
    sim_free(&s);

    /* Part 2: real protocol only */
    long runs = 20000, viol = 0, dec_v1 = 0, dec_v2 = 0, mixed = 0;
    for (long r = 0; r < runs; r++) {
        Sim t;
        PaxosValue in2[NN] = {V1, V2, VNIL};
        sim_init(&t, in2);
        t.quiet = true;
        bool saw[3] = {false};
        int cmds = 3;
        for (int step = 0; step < 250; step++) {
            uint64_t x = rnd() % 100;
            if (t.pool_count == 0 || x < 10) {
                sim_timer(&t, (int)(rnd() % 2));
            } else if (x < 13 && cmds > 0) {
                /* push the opposite value to a node that already decided, if any */
                int who = (int)(rnd() % NN);
                PaxosValue a = t.node[who].attribute.agreed_value;
                PaxosValue v = (a.kind != PAXOS_VALUE_NIL && paxos_value_equals(a, V1)) ? V2 : V1;
                sim_command(&t, who, v);
                cmds--;
            } else {
                size_t i = (size_t)(rnd() % t.pool_count);
                bool self = addr_index(t.pool[i].from) == addr_index(t.pool[i].to);
                if (!self && rnd() % 10 == 0) {
                    sim_drop(&t, i);
                } else {
                    PaxosMessage m = t.pool[i];
                    bool dup = !self && rnd() % 3 == 0 && t.pool_count < 120;
                    sim_deliver(&t, i, dup, (size_t)(rnd() % 2));
                    if (m.kind == PAXOS_DECIDE_REQUEST) {
                        saw[paxos_value_equals(m.data.decide_request.value, V1) ? 1 : 2] = true;
                    }
                }
            }
        }
        if (saw[1]) dec_v1++;
        if (saw[2]) dec_v2++;
        if (saw[1] && saw[2]) mixed++;
        if (t.violations) {
            viol++;
            if (viol == 1) printf("first violation run %ld: %s\n", r, t.last_violation);
        }
        sim_free(&t);
    }
    printf("part 2: runs=%ld, runs delivering Decide(v1)=%ld, Decide(v2)=%ld, both values=%ld, runs with Q4/Q2b/Q5 violations=%ld\n",
           runs, dec_v1, dec_v2, mixed, viol);
    CHECK(unguarded, "handler did not overwrite");
    CHECK(mixed == 0 && viol == 0, "reachable conflicting decide: mixed=%ld viol=%ld", mixed, viol);
    printf("RESULT: handler unguarded = %s; reachable Q4 violation = %s\n",
           unguarded ? "yes (only with a forged message)" : "no",
           (mixed || viol) ? "CONFIRMED" : "REFUTED");
    return failures ? 1 : 0;
}
