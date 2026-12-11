/*
 * t09_timer_q6.c - H9 (Q6): paxos_new_server sets timeout (paxos.c:91) and
 * nothing clears it, so paxos_trigger_timer (paxos.c:308-327) always returns
 * one successor. Claim checked: every state has an enabled event. Also shown:
 * when no node has a value (all start with none and no command is given),
 * the timer step is a self-loop: the successor equals the old state and
 * sends nothing, so "enabled" does not mean "can make progress".
 */
#include "harness.h"

int main(void)
{
    h_init();
    h_verbose = 0;
    World w;
    PaxosValue init[NN] = {VNIL, VNIL, VNIL};
    w_init(&w, init);
    for (int i = 0; i < NN; i++) {
        PaxosSuccessors s;
        PaxosStatus st = paxos_trigger_timer(&w.node[i], &s);
        CHECK(st == PAXOS_OK && !s.is_nil && s.count == 1, "s%d: timer enabled, one successor", i + 1);
        bool eq = false;
        paxos_server_equals(&w.node[i], &s.nodes[0], &eq);
        uint64_t h0 = paxos_server_hash(&w.node[i]), h1 = paxos_server_hash(&s.nodes[0]);
        CHECK(eq && h0 == h1 && s.nodes[0].response.count == 0,
              "s%d with no value: successor equals current state (equals=%d, same hash=%d), %zu messages sent",
              i + 1, eq, h0 == h1, s.nodes[0].response.count);
        paxos_successors_free(&s);
    }
    for (int k = 0; k < 100; k++) w_timer(&w, k % NN, 0);
    CHECK(w.pool.n == 0 && any_agreed(&w) == 0, "after 100 timer steps: pool empty, nobody decided");

    /* With a value somewhere, timers stay enabled through a whole run. */
    w_free(&w);
    PaxosValue init2[NN] = {V1, VNIL, V2};
    w_init(&w, init2);
    int disabled = 0;
    for (int round = 0; round < 3; round++) {
        w_timer(&w, round % 2 ? 2 : 0, 0);
        while (w.pool.n > 0) {
            for (int i = 0; i < NN; i++) {
                PaxosSuccessors s;
                if (paxos_trigger_timer(&w.node[i], &s) != PAXOS_OK || s.is_nil || s.count == 0) disabled++;
                paxos_successors_free(&s);
            }
            w_deliver(&w, 0, 0, false);
        }
    }
    CHECK(disabled == 0, "timer never disabled during three full rounds (disabled=%d)", disabled);
    CHECK(paxos_next_timer(&w.node[0]) != NULL && paxos_timer_remaining_time(paxos_next_timer(&w.node[0])) == 0,
          "timer object always present, remaining time always 0");
    w_free(&w);
    return finish("t09_timer_q6");
}
