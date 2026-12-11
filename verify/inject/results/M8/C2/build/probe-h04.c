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

    command(&s, S1, v1());
    drain(&s);
    assert(voters(&s, 1, v1()) == 7);
    timer(&s, S1);
    printf("learned timer queued %zu messages\n", s.pending_count);
    while (s.pending_count != 0) {
        deliver_at(&s, 0, false, false);
        for (int i = 0; i < NODE_COUNT; ++i) {
            assert(eq(s.nodes[i].attribute.agreed_value, v1()));
        }
    }
    PaxosInt next_ballot = s.nodes[S2].attribute.n_p + 1;
    command(&s, S2, v2());
    for (int step = 0; s.pending_count != 0; ++step) {
        assert(step < CAPACITY);
        deliver_at(&s, 0, false, false);
        for (int i = 0; i < NODE_COUNT; ++i) {
            assert(eq(s.nodes[i].attribute.agreed_value, v1()));
        }
    }
    assert(voters(&s, next_ballot, v1()) == 7 && voters(&s, next_ballot, v2()) == 0);
    for (size_t i = 0; i < s.history_count; ++i) {
        assert(eq(s.history[i].value, v1()));
    }
    printf("v2 command ran at ballot %lld and all 3 accepted v1\n", (long long)next_ballot);
    puts("stability: after a learned timer and a v2 command, all 3 still learned v1");
    finish(&s);
}

static void duplicate_certificate(void)
{
    Scheduler s;
    init(&s, v1(), paxos_nil(), paxos_nil());
    for (int i = 0; i < 2; ++i) {
        timer(&s, S1);
    }
    send(&s, PAXOS_PROPOSE_REQUEST, S1, S2);
    send(&s, PAXOS_PROPOSE_RESPONSE, S2, S1);
    assert(s.nodes[S1].attribute.proposer.response_count == 0);
    send(&s, PAXOS_PROPOSE_REQUEST, S1, S2);
    /* Same ballot as the old round, so the second grant is denied. */
    send(&s, PAXOS_PROPOSE_RESPONSE, S2, S1);
    assert(s.nodes[S1].attribute.proposer.success_count == 0);
    drain(&s);

    timer(&s, S1);
    assert(s.nodes[S1].attribute.proposer.n == 2);
    send(&s, PAXOS_PROPOSE_REQUEST, S1, S1);
    send(&s, PAXOS_PROPOSE_RESPONSE, S1, S1);
    send(&s, PAXOS_PROPOSE_REQUEST, S1, S2);
    send(&s, PAXOS_PROPOSE_RESPONSE, S2, S1);
    send(&s, PAXOS_ACCEPT_REQUEST, S1, S2);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S2, S1, true, false);
    send(&s, PAXOS_ACCEPT_RESPONSE, S2, S1);
    assert(s.nodes[S1].attribute.proposer.success_count == 1);
    assert(s.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
    assert(voters(&s, 2, v1()) == (1u << S2));
    assert(s.pending_count == 3);
    unlearned(&s);
    send(&s, PAXOS_ACCEPT_REQUEST, S1, S1);
    send(&s, PAXOS_ACCEPT_RESPONSE, S1, S1);
    assert(majority(voters(&s, 2, v1())));
    assert(s.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_DECIDE);
    drain(&s);
    for (int i = 0; i < NODE_COUNT; ++i) {
        assert(eq(s.nodes[i].attribute.agreed_value, v1()));
    }
    puts("certificate: stale prepare ignored; duplicated accept counted once; Decide followed a second voter");
    finish(&s);
}


int main(void)
{
    validity_and_stability();
    return 0;
}
