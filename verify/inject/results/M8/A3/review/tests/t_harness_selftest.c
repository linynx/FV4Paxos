/*
 * Checker self-test (not a hypothesis about the code): shows that the
 * property oracles in harness.h fire.  It injects forged messages, which the
 * brief excludes from the model, or plants a proposer counter, so every
 * violation below is expected.
 */
#include "harness.h"

static PaxosMessage forged_decide(int to, int v)
{
    PaxosMessage m = {.kind = PAXOS_DECIDE_REQUEST, .from = PEERS[0], .to = PEERS[to], .session_id = 99};
    m.data.decide_request.value = mkval(v);
    return m;
}

int main(void)
{
    int failures = 0;
    int init[NN] = {1, 2, 0};
    World w;

    /* Q5a: learning before anything is chosen */
    world_init(&w, init);
    w.pool[w.npool++] = forged_decide(1, 2);
    step_deliver(&w, 0, 0, 0);
    EXPECT(strncmp(w.violation, "Q5a", 3) == 0, "forged early Decide -> %s", w.violation);
    world_free(&w);

    /* Q4 / Q2b: v1 decided, then a forged Decide(v2) */
    world_init(&w, init);
    step_timer(&w, 0, CHOOSE_ADVANCE);
    deliver_all(&w, CHOOSE_ADVANCE, 1000);
    w.pool[w.npool++] = forged_decide(1, 2);
    step_deliver(&w, 0, 0, 0);
    EXPECT(strncmp(w.violation, "Q4", 2) == 0 || strncmp(w.violation, "Q2", 2) == 0, "forged Decide(v2) -> %s",
           w.violation);
    world_free(&w);

    /* Q2a: v1 chosen at 1, forged Accept(5, v2) to two nodes */
    world_init(&w, init);
    step_timer(&w, 0, CHOOSE_ADVANCE);
    deliver_all(&w, CHOOSE_ADVANCE, 1000);
    for (int k = 1; k <= 2; k++) {
        PaxosMessage a = {.kind = PAXOS_ACCEPT_REQUEST, .from = PEERS[1], .to = PEERS[k], .session_id = 99};
        a.data.accept_request.n = 5;
        a.data.accept_request.value = mkval(2);
        w.pool[w.npool++] = a;
    }
    deliver_kind(&w, PAXOS_ACCEPT_REQUEST, 2, 2, 0, 0);
    deliver_kind(&w, PAXOS_ACCEPT_REQUEST, 2, 3, 0, 0);
    EXPECT(strncmp(w.violation, "Q2a", 3) == 0, "forged Accept(5, v2) at two nodes -> %s", w.violation);
    world_free(&w);

    /* Q5b: planted success count, so one real ok reply triggers Decide */
    world_init(&w, init);
    step_timer(&w, 0, CHOOSE_ADVANCE);
    for (int a = 1; a <= NN; a++) deliver_kind(&w, PAXOS_PROPOSE_REQUEST, 1, a, 0, 0);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 1, 1, 0, CHOOSE_ADVANCE);
    deliver_kind(&w, PAXOS_PROPOSE_RESPONSE, 2, 1, 0, CHOOSE_ADVANCE);
    w.node[0].attribute.proposer.success_count = 1; /* planted */
    deliver_kind(&w, PAXOS_ACCEPT_REQUEST, 1, 1, 0, 0);
    deliver_kind(&w, PAXOS_ACCEPT_RESPONSE, 1, 1, 0, CHOOSE_ADVANCE);
    EXPECT(strncmp(w.violation, "Q5b", 3) == 0, "planted success count -> %s", w.violation);
    world_free(&w);

    printf("RESULT: %s\n", failures ? "ORACLE PROBLEM" : "oracles for Q2a, Q4/Q2b, Q5a and Q5b fire on forged input");
    return failures != 0;
}
