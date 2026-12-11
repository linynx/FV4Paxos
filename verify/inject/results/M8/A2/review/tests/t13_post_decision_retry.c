/*
 * H13 (Q4, Q2b, Q8): paxos_trigger_timer re-runs paxos_start_propose even
 * after the node has learned (paxos.c:319-320; nothing checks agreed_value).
 * A decided node therefore keeps issuing fresh ballots with its ORIGINAL
 * initial value (paxos.c:269), possibly the value that lost.
 * Hypotheses: (Q4/Q2b) such a retry, or a later command with the losing
 * value, can drive a different value to a decision; (Q8) the decided node
 * keeps pre-empting other proposers.
 *
 * Schedule: s1 [v1] decides v1 with s2 while s3 [v2] is cut off. Then
 * repeatedly: send_command(s1, v2); s3 times out with v2; random delivery
 * order of everything (20000 random completions). Check monitors and the
 * value of every Decide.
 */
#include "harness.h"

static uint64_t st = 0xDEADBEEFULL;
static uint64_t rnd(void) { st ^= st << 13; st ^= st >> 7; st ^= st << 17; return st; }

int main(void)
{
    harness_globals();
    int failures = 0;
    long runs = 20000, viol = 0, v2_decides = 0, decides = 0, retries_after_learn = 0;
    for (long r = 0; r < runs; r++) {
        Sim s;
        PaxosValue init[NN] = {V1, VNIL, V2};
        sim_init(&s, init);
        s.quiet = true;
        sim_timer(&s, 0);
        sim_drop_match(&s, PAXOS_PROPOSE_REQUEST, 0, 2);
        while (s.pool_count) {
            /* keep s3 cut off in this phase */
            sim_drop_match(&s, -1, 0, 2);
            if (s.pool_count) sim_deliver(&s, 0, false, 0);
        }
        if (r == 0) sim_print(&s, "s1 and s2 learned v1, s3 cut off");
        for (int k = 0; k < 4; k++) {
            if (rnd() % 2) sim_command(&s, 0, V2);
            else { sim_timer(&s, 0); retries_after_learn++; }
            sim_timer(&s, 2);
            for (int step = 0; step < 40 && s.pool_count; step++) {
                size_t i = (size_t)(rnd() % s.pool_count);
                PaxosMessage m = s.pool[i];
                bool self = addr_index(m.from) == addr_index(m.to);
                if (!self && rnd() % 8 == 0) { sim_drop(&s, i); continue; }
                sim_deliver(&s, i, !self && rnd() % 4 == 0, (size_t)(rnd() % 2));
                if (m.kind == PAXOS_DECIDE_REQUEST) {
                    decides++;
                    if (paxos_value_equals(m.data.decide_request.value, V2)) v2_decides++;
                }
            }
        }
        if (s.violations) {
            viol++;
            if (viol == 1) printf("first violation run %ld: %s\n", r, s.last_violation);
        }
        if (r == 0) sim_print(&s, "run 0 at the end");
        sim_free(&s);
    }
    printf("runs=%ld decided-node retries=%ld Decide deliveries=%ld of which v2=%ld; runs with violations=%ld\n",
           runs, retries_after_learn, decides, v2_decides, viol);
    CHECK(viol == 0 && v2_decides == 0, "a decided node's retry changed the outcome");
    printf("RESULT: %s\n", failures ? "CONFIRMED" : "REFUTED (retries after learning always re-decide v1)");
    return failures ? 1 : 0;
}
