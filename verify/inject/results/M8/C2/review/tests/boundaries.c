#include "scheduler.h"

static void ballot_wrap(void)
{
    Scheduler s;
    init(&s, v1(), paxos_nil(), paxos_nil());
    PaxosServerAttribute *a = &s.nodes[S1].attribute;
    /* After MAX-1 rounds with remote prepares dropped and the self exchange delivered. */
    a->n_p = INT64_MAX - 1;
    a->proposer.n = INT64_MAX - 1;
    a->proposer.session_id = INT64_MAX - 1;
    a->proposer.phase = PAXOS_PHASE_PROPOSE;
    a->proposer.value = v1();
    a->proposer.response_count = 1;
    a->proposer.success_count = 1;
    a->proposer.responses[S1] = true;

    timer(&s, S1);
    assert(a->proposer.n == INT64_MAX && a->proposer.session_id == INT64_MAX);
    drop(&s, PAXOS_PROPOSE_REQUEST, S1, S2);
    drop(&s, PAXOS_PROPOSE_REQUEST, S1, S3);
    drain(&s);
    assert(a->n_p == INT64_MAX);

    for (int i = 0; i < 4; ++i) {
        timer(&s, S1);
        assert(a->proposer.n == INT64_MIN);
        assert(a->proposer.session_id == INT64_MIN + i);
        drain(&s);
        assert(a->n_p == INT64_MAX);
        assert(a->proposer.response_count == 3 && a->proposer.success_count == 0);
        assert(s.history_count == 0);
        unlearned(&s);
    }
    puts("ballot boundary: MAX -> MIN without UBSan overflow; four MIN ballots got zero grants");
    finish(&s);
}

static void first_round(Scheduler *s)
{
    timer(s, S1);
    send(s, PAXOS_PROPOSE_REQUEST, S1, S2);
    send(s, PAXOS_PROPOSE_REQUEST, S1, S3);
    deliver(s, PAXOS_PROPOSE_RESPONSE, S2, S1, true, false);
    deliver(s, PAXOS_PROPOSE_RESPONSE, S3, S1, true, false);
    send(s, PAXOS_ACCEPT_REQUEST, S1, S2);
    send(s, PAXOS_ACCEPT_REQUEST, S1, S3);
    deliver(s, PAXOS_ACCEPT_RESPONSE, S2, S1, true, false);
    deliver(s, PAXOS_ACCEPT_RESPONSE, S3, S1, true, false);
    send(s, PAXOS_PROPOSE_REQUEST, S1, S1);
    send(s, PAXOS_PROPOSE_RESPONSE, S1, S1);
    send(s, PAXOS_ACCEPT_REQUEST, S1, S1);
    send(s, PAXOS_ACCEPT_RESPONSE, S1, S1);
    send(s, PAXOS_DECIDE_REQUEST, S1, S1);
    send(s, PAXOS_DECIDE_REQUEST, S1, S2);
    drop(s, PAXOS_DECIDE_REQUEST, S1, S3);
    assert(s->pending_count == 4 && voters(s, 1, v1()) == 7);
}

static void pump_three(Scheduler *s)
{
    for (int i = 0; i < 3; ++i) {
        command(s, S1, v1());
        drop(s, PAXOS_PROPOSE_REQUEST, S1, S2);
        drop(s, PAXOS_PROPOSE_REQUEST, S1, S3);
    }
    for (int i = 0; i < 3; ++i) {
        send(s, PAXOS_PROPOSE_REQUEST, S1, S1);
        send(s, PAXOS_PROPOSE_RESPONSE, S1, S1);
    }
    const PaxosServerAttribute *a = &s->nodes[S1].attribute;
    assert(a->proposer.phase == PAXOS_PHASE_PROPOSE);
    assert(a->proposer.response_count == 1 && a->proposer.success_count == 0);
    assert(a->proposer.responses[S1]);
    assert(!a->proposer.responses[S2] && !a->proposer.responses[S3]);
    assert(s->pending_count == 4);
}

static void session_alias(void)
{
    Scheduler s;
    init(&s, v1(), paxos_nil(), paxos_nil());
    first_round(&s);
    PaxosServerAttribute *a = &s.nodes[S1].attribute;
    for (int i = 0; i < 3; ++i) {
        pump_three(&s);
        assert(a->n_p == 2 + i && a->proposer.n == a->n_p);
        assert(a->proposer.session_id == 4 + 3 * i);
        assert(a->n_a == 1 && eq(a->v_a, v1()) && eq(a->agreed_value, v1()));
    }

    /* Jump to the result of (2^64 - 1)/3 groups including the three above. */
    assert(UINT64_MAX % 3 == 0);
    a->n_p = (PaxosInt)(1 + UINT64_MAX / 3);
    a->proposer.n = a->n_p;
    a->proposer.session_id = 0;
    puts("session boundary: sampled 3 pump groups; seeded 3 fields for the remaining groups");

    command(&s, S1, v2());
    const PaxosInt ballot = a->proposer.n;
    assert(ballot > 1 && a->proposer.session_id == 1);
    send(&s, PAXOS_PROPOSE_RESPONSE, S2, S1);
    send(&s, PAXOS_PROPOSE_RESPONSE, S3, S1);
    assert(a->proposer.phase == PAXOS_PHASE_ACCEPT);
    assert(eq(a->proposer.value, v2()));
    send(&s, PAXOS_ACCEPT_RESPONSE, S2, S1);
    send(&s, PAXOS_ACCEPT_RESPONSE, S3, S1);
    assert(a->proposer.phase == PAXOS_PHASE_DECIDE);
    assert(voters(&s, ballot, v2()) == 0 && voters(&s, 1, v2()) == 0);
    const size_t at = find(&s, PAXOS_DECIDE_REQUEST, S1, S1);
    assert(eq(s.pending[at].data.decide_request.value, v2()));
    puts("session boundary: stale replies caused Decide(v2) with 0 votes for v2");

    send(&s, PAXOS_DECIDE_REQUEST, S1, S1);
    assert(eq(a->agreed_value, v2()) && eq(s.nodes[S2].attribute.agreed_value, v1()));
    assert(voters(&s, ballot, v2()) == 0);
    send(&s, PAXOS_DECIDE_REQUEST, S1, S2);
    assert(eq(s.nodes[S2].attribute.agreed_value, v2()));
    puts("session boundary: s1 changed v1 -> v2 before any v2 acceptance; s2 still held v1 at that step");

    send(&s, PAXOS_ACCEPT_REQUEST, S1, S2);
    send(&s, PAXOS_ACCEPT_REQUEST, S1, S3);
    assert(majority(voters(&s, 1, v1())) && majority(voters(&s, ballot, v2())));
    puts("session boundary: later accepts chose both v1 and v2 at distinct ballots");
    drain(&s);
    finish(&s);
}

int main(void)
{
    ballot_wrap();
    session_alias();
    return 0;
}
