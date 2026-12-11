#include "scheduler.h"

static void collision(void)
{
    Scheduler s;
    init(&s, v1(), v2(), paxos_nil());
    timer(&s, S1);
    timer(&s, S2);
    assert(s.nodes[S1].attribute.proposer.n == 1);
    assert(s.nodes[S2].attribute.proposer.n == 1);
    send(&s, PAXOS_PROPOSE_REQUEST, S1, S1);
    send(&s, PAXOS_PROPOSE_REQUEST, S2, S2);
    send(&s, PAXOS_PROPOSE_REQUEST, S1, S3);
    send(&s, PAXOS_PROPOSE_REQUEST, S2, S3);
    send(&s, PAXOS_PROPOSE_REQUEST, S1, S2);
    send(&s, PAXOS_PROPOSE_REQUEST, S2, S1);
    send(&s, PAXOS_PROPOSE_RESPONSE, S2, S2);
    send(&s, PAXOS_PROPOSE_RESPONSE, S3, S2);
    send(&s, PAXOS_PROPOSE_RESPONSE, S1, S2);
    assert(s.nodes[S2].attribute.proposer.success_count == 1);
    assert(s.nodes[S2].attribute.proposer.phase == PAXOS_PHASE_PROPOSE);
    drain(&s);
    assert(voters(&s, 1, v1()) == 7 && voters(&s, 1, v2()) == 0);
    for (int i = 0; i < NODE_COUNT; ++i) {
        assert(eq(s.nodes[i].attribute.agreed_value, v1()));
    }
    puts("collision: ballot 1, s2 only 1 prepare grant; v1 accepted by 3, v2 by 0");
    finish(&s);
}

static void validity_and_stability(void)
{
    Scheduler s;
    init(&s, paxos_nil(), paxos_nil(), paxos_nil());
    for (int i = 0; i < NODE_COUNT; ++i) {
        assert(paxos_next_timer(&s.nodes[i]) != NULL);
        timer(&s, i);
    }
    assert(s.pending_count == 0 && s.history_count == 0);
    unlearned(&s);
    puts("enabled: all 3 timers returned one successor with an empty outbox");
    finish(&s);
}


int main(void)
{
    validity_and_stability();
    return 0;
}
