/*
 * Harness self-test: the property oracles used by explore/exhaustive must be
 * able to fail.  Messages are never forged in the real model; here the test
 * injects forged messages on purpose and expects each oracle to fire.
 */
#include "harness.h"

static void decide_v1(Sys *s)
{
    ev_timer(s, 0);
    deliver_everything(s, 0);
    CHECK(all_learned(s) && !s->failed, "setup");
}

int main(void)
{
    int init[NN] = {1, 2, 0};
    int fired = 0;

    /* Q5a + Q2b + Q4: forged Decide(v2) after v1 was learned */
    Sys s;
    sys_init(&s, init);
    decide_v1(&s);
    PaxosMessage d = {.kind = PAXOS_DECIDE_REQUEST, .from = PEERS[1], .to = PEERS[2], .session_id = 1};
    d.data.decide_request.value = val_of(2);
    pool_push(&s.pool, d);
    ev_deliver(&s, 0, false, 0);
    printf("forged Decide(v2): oracle %s fired: %s\n", s.violated, s.err);
    fired += s.failed && strcmp(s.violated, "Q5a") == 0;
    sys_free(&s);

    /* Q2a: forged Accept(9, v2) to two nodes after v1 was chosen */
    sys_init(&s, init);
    decide_v1(&s);
    for (int to = 1; to <= 2; ++to) {
        PaxosMessage a = {.kind = PAXOS_ACCEPT_REQUEST, .from = PEERS[1], .to = PEERS[to], .session_id = 7};
        a.data.accept_request.n = 9;
        a.data.accept_request.value = val_of(2);
        pool_push(&s.pool, a);
        ev_deliver(&s, s.pool.n - 1, false, 0);
    }
    printf("forged Accept(9,v2) x2: oracle %s fired: %s\n", s.violated, s.err);
    fired += s.failed && strcmp(s.violated, "Q2a") == 0;
    sys_free(&s);

    /* Q5b: forged ok AcceptResponses make s1 decide without accepts */
    sys_init(&s, init);
    ev_timer(&s, 0);
    deliver_all_kind(&s, PAXOS_PROPOSE_REQUEST, 0);
    deliver_all_kind(&s, PAXOS_PROPOSE_RESPONSE, 0);
    CHECK(phase_is(&s, 0, PAXOS_PHASE_ACCEPT), "accept phase");
    for (int from = 1; from <= 2; ++from) {
        PaxosMessage r = {.kind = PAXOS_ACCEPT_RESPONSE, .from = PEERS[from], .to = PEERS[0],
                          .session_id = s.node[0].attribute.proposer.session_id};
        r.data.accept_response.ok = true;
        pool_push(&s.pool, r);
        ev_deliver(&s, s.pool.n - 1, false, 0);
    }
    printf("forged AcceptResponses: oracle %s fired: %s\n", s.violated, s.err);
    fired += s.failed && strcmp(s.violated, "Q5b") == 0;
    sys_free(&s);

    /* Q3: a command with a value nobody proposed is fine, but an Accept of an unknown value is not */
    sys_init(&s, init);
    PaxosMessage bad = {.kind = PAXOS_ACCEPT_REQUEST, .from = PEERS[0], .to = PEERS[1], .session_id = 1};
    bad.data.accept_request.n = 1;
    bad.data.accept_request.value = paxos_int(5);
    pool_push(&s.pool, bad);
    ev_deliver(&s, 0, false, 0);
    printf("forged Accept(1, 5): oracle %s fired: %s\n", s.violated, s.err);
    fired += s.failed && strcmp(s.violated, "Q3") == 0;
    sys_free(&s);

    printf("RESULT: %d/4 oracles fired as expected\n", fired);
    CHECK(fired == 4, "an oracle did not fire");
    return 0;
}
