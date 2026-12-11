/*
 * H2 (Q7, Q8): a single proposer that keeps timing out can starve itself.
 *
 * Only s1 has a value; s2 and s3 never propose, nothing is dropped or
 * duplicated, and every message is delivered within one iteration.  The
 * timer is always enabled (timeout is never NULL, remaining time is always
 * 0), so the scheduler may fire s1's timer after its ProposeRequests were
 * answered but before the ProposeResponses are delivered.
 * paxos_start_propose (lines 243-269) opens a new session, and handle_reply
 * (line 432) drops every response whose session_id is stale.  Repeating
 * this, s1 never collects a majority in any session and no node learns.
 */
#include "harness.h"

int main(int argc, char **argv)
{
    int rounds = argc > 1 ? atoi(argv[1]) : 100;
    int init[NN] = {1, 0, 0};
    Sys s;
    sys_init(&s, init);

    long delivered = 0, stale_ignored = 0;
    for (int r = 0; r < rounds; ++r) {
        ev_timer(&s, 0);
        CHECK(paxos_timer_remaining_time(paxos_next_timer(&s.node[0])) == 0, "timer has a duration");
        PaxosInt sid = s.node[0].attribute.proposer.session_id;
        /* responses from the previous session arrive now: all ignored */
        while (find_msg(&s, PAXOS_PROPOSE_RESPONSE, 0, 0) >= 0 || find_msg(&s, PAXOS_PROPOSE_RESPONSE, 1, 0) >= 0 ||
               find_msg(&s, PAXOS_PROPOSE_RESPONSE, 2, 0) >= 0) {
            long before = s.node[0].attribute.proposer.response_count;
            for (size_t i = 0; i < s.pool.n; ++i) {
                if (s.pool.m[i].kind == PAXOS_PROPOSE_RESPONSE) {
                    CHECK(s.pool.m[i].session_id == sid - 1, "unexpected session");
                    ev_deliver(&s, i, false, 0);
                    delivered++;
                    break;
                }
            }
            CHECK(s.node[0].attribute.proposer.response_count == before, "stale response was counted");
            stale_ignored++;
        }
        CHECK(phase_is(&s, 0, PAXOS_PHASE_PROPOSE) && s.node[0].attribute.proposer.success_count == 0,
              "round %d: s1 made progress", r);
        /* the current session's requests are delivered and answered (ok) */
        delivered += deliver_all_kind(&s, PAXOS_PROPOSE_REQUEST, 0);
        CHECK(count_kind(&s, PAXOS_PROPOSE_RESPONSE) == NN, "round %d: expected 3 responses", r);
        for (size_t i = 0; i < s.pool.n; ++i) {
            CHECK(s.pool.m[i].data.propose_response.ok, "round %d: a promise was refused", r);
        }
        CHECK(!any_learned(&s), "round %d: some node learned", r);
        if (r < 2) {
            char title[64];
            snprintf(title, sizeof(title), "after round %d (3 ok responses pending)", r);
            print_sys(&s, title);
        }
    }
    print_sys(&s, "final");
    printf("rounds=%d deliveries=%ld stale responses ignored=%ld drops=0, only s1 ever timed out\n",
           rounds, delivered, stale_ignored);
    printf("VERDICT H2: confirmed - with the timer firing between request and response, "
           "%d timeouts of a single proposer, every message delivered, no node learned\n", rounds);
    sys_free(&s);
    return 0;
}
