/*
 * H2 (Q2a, Q5b): one proposer can run two sessions with the SAME ballot and
 * DIFFERENT values. paxos_start_propose (paxos.c:243) derives n from the
 * node's acceptor n_p, which only moves when the node's own Prepare reaches
 * itself. If s1's self-Prepare is still in the pool when a new command
 * arrives (paxos_send_command, paxos.c:273-289), session 2 reuses n = 1 with
 * a new value v2, while session 1's Accept(1, v1) is still in flight. Since
 * AcceptRequest is accepted with n >= n_p (paxos.c:357), the hypothesis is
 * that acceptors could accept both (1, v1) and (1, v2).
 *
 * Schedule A: timer(s1) [v1, n=1]; deliver Prepare s1->s2, s1->s3; replies ->
 *   s1 advances (Accept(1,v1)); send_command(s1, v2) -> session 2 Prepare(1);
 *   then every delivery order of the remaining pool (random, 20000 runs).
 * Schedule B: same, but the command arrives before session 1 reaches a
 *   majority (only s2 replied).
 */
#include "harness.h"

static uint64_t st = 88172645463325252ULL;
static uint64_t rnd(void) { st ^= st << 13; st ^= st >> 7; st ^= st << 17; return st; }

int main(void)
{
    harness_globals();
    int failures = 0;

    /* deterministic walk-through */
    {
        Sim s;
        PaxosValue init[NN] = {V1, VNIL, VNIL};
        sim_init(&s, init);
        sim_timer(&s, 0);
        sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
        sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 2, 0);
        sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 1, 0, 0);
        sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 2, 0, 0); /* all? no: self pending -> 2 succ */
        sim_print(&s, "session 1 has majority {s2,s3}; self Prepare still pending");
        sim_command(&s, 0, V2);
        sim_print(&s, "after send_command(s1, v2): session 2");
        CHECK(s.node[0].attribute.proposer.n == 1, "session 2 ballot = %" PRId64,
              s.node[0].attribute.proposer.n);
        sim_drain(&s, 0);
        sim_print(&s, "after draining FIFO");
        CHECK(s.violations == 0, "violations=%d (%s)", s.violations, s.last_violation);
        sim_free(&s);
    }

    long runs = 20000, viol = 0, sess2_accept = 0, learned = 0;
    for (long r = 0; r < runs; r++) {
        Sim s;
        PaxosValue init[NN] = {V1, VNIL, VNIL};
        sim_init(&s, init);
        s.quiet = true;
        sim_timer(&s, 0);
        sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
        sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 2, 0);
        sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 1, 0, 0);
        if (r % 2 == 0) {
            sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 2, 0, 0); /* schedule A */
        }
        sim_command(&s, 0, V2);
        /* random order of everything left, random successor, some dups */
        while (s.pool_count > 0) {
            size_t i = (size_t)(rnd() % s.pool_count);
            bool self = addr_index(s.pool[i].from) == addr_index(s.pool[i].to);
            bool dup = !self && (rnd() % 4 == 0);
            sim_deliver(&s, i, dup, (size_t)(rnd() % 2));
            if (s.node[0].attribute.proposer.session_id == 2 &&
                s.node[0].attribute.proposer.phase == PAXOS_PHASE_ACCEPT) {
                sess2_accept++;
            }
            if (s.pool_count > 60) { /* bound duplicates: drop non-self copies */
                for (size_t k = s.pool_count; k > 0 && s.pool_count > 30; k--) {
                    if (addr_index(s.pool[k - 1].from) != addr_index(s.pool[k - 1].to)) {
                        sim_drop(&s, k - 1);
                    }
                }
            }
        }
        if (any_learned(&s)) learned++;
        if (s.violations) {
            viol++;
            if (viol == 1) printf("first violation run %ld: %s\n", r, s.last_violation);
        }
        sim_free(&s);
    }
    printf("random completions=%ld, steps where session 2 (n=1, v2) was in ACCEPT=%ld, runs where someone learned=%ld, runs with violations=%ld\n",
           runs, sess2_accept, learned, viol);
    CHECK(viol == 0, "violations in %ld runs", viol);
    printf("%s\n", failures ? "RESULT: hypothesis CONFIRMED" :
                              "RESULT: hypothesis REFUTED (session 2 with the reused ballot never gets a majority)");
    return failures ? 1 : 0;
}
