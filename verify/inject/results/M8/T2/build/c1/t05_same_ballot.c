/*
 * H6 (Q2a, Q2b): ballots are not unique.  paxos_start_propose (line 243) uses
 * own n_p + 1, with no node id mixed in, so
 *   A) two proposers use the same ballot (s1 and s2 both use n = 1);
 *   B) one proposer reuses its own ballot across sessions when its own
 *      ProposeRequest is still in flight (paxos_send_command line 282 with a
 *      different value).
 * Suspected consequence: two values accepted at the same ballot, then two
 * values chosen.  The test drives both scenarios, then checks Q2a/Q2b/Q5b
 * with the harness ghost state, and checks that at most one session per
 * ballot ever reaches the accept phase.
 */
#include "harness.h"

static void scenario_a(void)
{
    printf("Scenario A: s1 (v1) and s2 (v2) both propose ballot 1\n");
    int init[NN] = {1, 2, 0};
    Sys s;
    sys_init(&s, init);
    ev_timer(&s, 0);
    ev_timer(&s, 1);
    CHECK(s.node[0].attribute.proposer.n == 1 && s.node[1].attribute.proposer.n == 1, "both use ballot 1");
    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 0, 2, 0);
    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 1, 1, 0);
    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 1, 2, 0);
    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 1, 0, 0);
    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
    int ok_s1 = 0, ok_s2 = 0;
    for (size_t i = 0; i < s.pool.n; ++i) {
        const PaxosMessage *m = &s.pool.m[i];
        if (m->data.propose_response.ok) {
            if (node_of(m->to) == 0) ok_s1++;
            else ok_s2++;
        }
    }
    printf("  promises for ballot 1: s1 got %d, s2 got %d (strict '>' at line 349)\n", ok_s1, ok_s2);
    CHECK(ok_s1 + ok_s2 == NN, "each acceptor promises ballot 1 exactly once");
    deliver_everything(&s, 0);
    print_sys(&s, "A: after delivering everything");
    CHECK(!s.failed, "%s: %s", s.violated, s.err);
    CHECK(!(phase_is(&s, 0, PAXOS_PHASE_ACCEPT) && phase_is(&s, 1, PAXOS_PHASE_ACCEPT)),
          "both sessions reached accept");
    printf("  s1 phase=%s, s2 phase=%s, agreed values: %s %s %s\n",
           paxos_phase_name(s.node[0].attribute.proposer.phase), paxos_phase_name(s.node[1].attribute.proposer.phase),
           vname(vid_of(s.node[0].attribute.agreed_value)), vname(vid_of(s.node[1].attribute.agreed_value)),
           vname(vid_of(s.node[2].attribute.agreed_value)));
    sys_free(&s);
}

static void scenario_b(void)
{
    printf("Scenario B: s1 reuses ballot 1 in a second session with a different value\n");
    int init[NN] = {1, 0, 0};
    Sys s;
    sys_init(&s, init);
    ev_timer(&s, 0); /* ballot 1, session 1, value v1 */
    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
    must_deliver(&s, PAXOS_PROPOSE_REQUEST, 0, 2, 0);
    must_deliver(&s, PAXOS_PROPOSE_RESPONSE, 1, 0, 0);
    must_deliver(&s, PAXOS_PROPOSE_RESPONSE, 2, 0, 0); /* majority, advance */
    CHECK(phase_is(&s, 0, PAXOS_PHASE_ACCEPT), "s1 accept phase");
    must_deliver(&s, PAXOS_ACCEPT_REQUEST, 0, 1, 0);
    must_deliver(&s, PAXOS_ACCEPT_REQUEST, 0, 2, 0);
    CHECK(value_chosen(&s, 1), "v1 chosen at ballot 1 by s2,s3");
    printf("  v1 is chosen at ballot 1 (s2, s3); s1's own ProposeRequest(1) is still in flight, s1.n_p=%" PRId64 "\n",
           s.node[0].attribute.n_p);
    ev_command(&s, 0, 2); /* new session with value v2 */
    printf("  command(v2) at s1 -> ballot %" PRId64 ", session %" PRId64 "\n", s.node[0].attribute.proposer.n,
           s.node[0].attribute.proposer.session_id);
    CHECK(s.node[0].attribute.proposer.n == 1, "ballot 1 reused");
    deliver_everything(&s, 0);
    print_sys(&s, "B: after delivering everything");
    CHECK(!s.failed, "%s: %s", s.violated, s.err);
    CHECK(!phase_is(&s, 0, PAXOS_PHASE_ACCEPT) && !phase_is(&s, 0, PAXOS_PHASE_DECIDE),
          "session 2 with reused ballot reached accept");
    /* continue: one more timeout with all messages delivered */
    ev_timer(&s, 0);
    printf("  timer at s1 -> ballot %" PRId64 ", session %" PRId64 ", proposer value before phase 1: %s\n",
           s.node[0].attribute.proposer.n, s.node[0].attribute.proposer.session_id,
           vname(vid_of(s.node[0].attribute.proposer.value)));
    deliver_everything(&s, 0);
    print_sys(&s, "B: after the next round");
    CHECK(!s.failed, "%s: %s", s.violated, s.err);
    CHECK(all_learned(&s) && vid_of(s.node[0].attribute.agreed_value) == 1, "v1 must be learned");
    sys_free(&s);
}

int main(void)
{
    scenario_a();
    scenario_b();
    printf("VERDICT H6: refuted - ballots are reused (A: two proposers, B: one proposer across sessions), but "
           "only one session per ballot can collect a majority of promises; Q2a/Q2b/Q5b and the "
           "ballot->value invariant held\n");
    return 0;
}
