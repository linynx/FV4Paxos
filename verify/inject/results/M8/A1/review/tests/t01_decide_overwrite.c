/*
 * t01_decide_overwrite.c - H1 (Q4, Q2b): handle_request, paxos.c:364-367,
 * writes agreed_value from every DecideRequest without looking at the value
 * already learned, and without rejecting nil.
 *
 * Part A (mechanism, outside the scheduler model because it hand-builds
 * DecideRequests that no proposer sent): a learned v1 is replaced by v2 and
 * then cleared by nil.
 * Part B (inside the model): a node receives two DecideRequests from two
 * different proposers/rounds. Both carry the chosen value, so agreed_value
 * is rewritten but does not change.
 */
#include "harness.h"

static PaxosValue decide_into(const PaxosServer *s, PaxosValue v, PaxosServer *out)
{
    PaxosMessage m = {.kind = PAXOS_DECIDE_REQUEST, .from = PEERS[0], .to = PEERS[1], .session_id = 1};
    m.data.decide_request.value = v;
    PaxosSuccessors succ;
    if (paxos_message_handler(s, &m, &succ) != PAXOS_OK || succ.count != 1) abort();
    *out = succ.nodes[0];
    return out->attribute.agreed_value;
}

int main(void)
{
    h_init();
    h_verbose = 1;

    printf("== Part A: hand-built DecideRequests (mechanism only)\n");
    PaxosServer s0, s1, s2, s3;
    if (paxos_new_server(&s0, PEERS, NN, 1, VNIL) != PAXOS_OK) abort();
    PaxosValue a1 = decide_into(&s0, V1, &s1);
    PaxosValue a2 = decide_into(&s1, V2, &s2);
    PaxosValue a3 = decide_into(&s2, VNIL, &s3);
    printf("  agreed after DecideReq(v1)=%s, then DecideReq(v2)=%s, then DecideReq(nil)=%s\n", vname(a1), vname(a2),
           vname(a3));
    CHECK(paxos_value_equals(a1, V1), "first DecideReq(v1) sets agreed_value=v1");
    CHECK(paxos_value_equals(a2, V2), "a second DecideReq(v2) overwrites a learned v1 (no guard at paxos.c:365)");
    CHECK(a3.kind == PAXOS_VALUE_NIL, "DecideReq(nil) clears agreed_value (no nil check at paxos.c:365)");
    paxos_server_free(&s0);
    paxos_server_free(&s1);
    paxos_server_free(&s2);
    paxos_server_free(&s3);

    printf("== Part B: two real DecideRequests reach s2 (scheduler model)\n");
    World w;
    PaxosValue init[NN] = {V1, VNIL, V2};
    w_init(&w, init);
    w_timer(&w, 0, 0);            /* s1 round n=1 with v1 */
    drain_fifo(&w, 0, 100);       /* everything delivered: all learn v1 */
    PaxosValue first = w.node[1].attribute.agreed_value;
    w_timer(&w, 2, 0);            /* s3 (initial v2) times out after the decision */
    drain_fifo(&w, 0, 100);
    PaxosValue second = w.node[1].attribute.agreed_value;
    w_print(&w, "after s3's extra round");
    CHECK(ST.learn_events >= 6, "s1..s3 each processed at least two DecideRequests (learn_events=%lu)",
          ST.learn_events);
    CHECK(paxos_value_equals(first, V1) && paxos_value_equals(second, V1),
          "s2 agreed_value v1 before and after the second DecideRequest (s3 adopted v1, not its own v2)");
    CHECK(ST.q4 == 0 && ST.q2b == 0, "no Q4/Q2b violation in the model run");

    printf("== Part C: checker sanity (forged messages, outside the model; counters restored afterwards)\n");
    Stats saved = ST;
    int saved_limit = h_print_limit;
    h_print_limit = 0;
    PaxosMessage forged_acc = {.kind = PAXOS_ACCEPT_REQUEST, .from = PEERS[2], .session_id = 99};
    forged_acc.data.accept_request.n = 50;
    forged_acc.data.accept_request.value = V2;
    for (int to = 0; to < 2; to++) {
        forged_acc.to = PEERS[to];
        pool_push(&w.pool, forged_acc);
        w_deliver(&w, w.pool.n - 1, 0, false);
    }
    PaxosMessage forged_dec = {.kind = PAXOS_DECIDE_REQUEST, .from = PEERS[2], .to = PEERS[1], .session_id = 99};
    forged_dec.data.decide_request.value = V2;
    pool_push(&w.pool, forged_dec);
    w_deliver(&w, w.pool.n - 1, 0, false);
    printf("  harness counters after forging: Q2a=%lu Q2b=%lu Q4=%lu Q5a=%lu\n", ST.q2a, ST.q2b, ST.q4, ST.q5a);
    CHECK(ST.q2a > saved.q2a && ST.q2b > saved.q2b && ST.q4 > saved.q4,
          "the harness flags Q2a, Q2b and Q4 when the forged (50, v2) is accepted by s1, s2 and s2 learns v2");
    ST = saved;
    h_print_limit = saved_limit;
    w_free(&w);
    return finish("t01_decide_overwrite");
}
