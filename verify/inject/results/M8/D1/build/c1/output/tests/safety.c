#include "scheduler.h"

static void learn_v1(Scheduler *s)
{
    init(s, 1, 0, 0);
    timer(s, S1);
    drain(s);
    assert_all_learned(s, 1);
}

static void timer_clears(void)
{
    Scheduler s;
    learn_v1(&s);
    timer(&s, S1);
    assert(s.node[S1].attribute.agreed_value.kind == PAXOS_VALUE_NIL);
    assert(learned(&s, S2) == 1 && s.count == 3);
    puts("s1 learned v1, then its timer cleared the decision and queued 3 prepares");
    drain(&s);
    finish(&s);
}

static void command_clears(void)
{
    Scheduler s;
    learn_v1(&s);
    assert(s.node[S3].attribute.proposer.initial_value.kind == PAXOS_VALUE_NIL);
    command(&s, S3, 2);
    assert(s.node[S3].attribute.agreed_value.kind == PAXOS_VALUE_NIL);
    assert(learned(&s, S1) == 1 && s.count == 3);
    puts("s3 learned v1 without proposing, then its v2 command cleared the decision");
    drain(&s);
    assert_all_learned(&s, 1);
    finish(&s);
}

static void collision(void)
{
    for (int winner = S1; winner <= S2; ++winner) {
        Scheduler s;
        int other = winner == S1 ? S2 : S1;
        init(&s, 1, 2, 0);
        timer(&s, S1);
        timer(&s, S2);
        assert(s.node[S1].attribute.proposer.n == 1);
        assert(s.node[S2].attribute.proposer.n == 1);
        deliver(&s, PAXOS_PROPOSE_REQUEST, winner, winner, ADVANCE, false);
        deliver(&s, PAXOS_PROPOSE_REQUEST, winner, S3, ADVANCE, false);
        prepare_requests(&s, other);
        deliver(&s, PAXOS_PROPOSE_REQUEST, winner, other, ADVANCE, false);
        drain(&s);
        assert(chosen(&s, 1, value((unsigned)winner + 1)));
        assert(s.node[other].attribute.proposer.success_count == 1);
        timer(&s, other);
        drain(&s);
        assert(chosen(&s, 2, value((unsigned)winner + 1)));
        assert(chosen_values(&s) == (1u << ((unsigned)winner + 1)));
        assert_all_learned(&s, (unsigned)winner + 1);
        printf("s%d won ballot 1, and the other proposer chose the same value in ballot 2\n",
               winner + 1);
        finish(&s);
    }
}

static void delayed_decide(void)
{
    Scheduler s;
    init(&s, 1, 2, 0);
    timer(&s, S1);
    prepare_requests(&s, S1);
    prepare_replies(&s, S1);
    for (int i = 0; i < NODE_COUNT; ++i)
        deliver(&s, PAXOS_ACCEPT_REQUEST, S1, i, ADVANCE, false);
    for (int i = 0; i < NODE_COUNT; ++i)
        deliver(&s, PAXOS_ACCEPT_RESPONSE, i, S1, ADVANCE, false);
    deliver(&s, PAXOS_DECIDE_REQUEST, S1, S1, ADVANCE, false);
    deliver(&s, PAXOS_DECIDE_REQUEST, S1, S3, ADVANCE, false);
    assert(learned(&s, S2) == 0);

    timer(&s, S2);
    prepare_requests(&s, S2);
    prepare_replies(&s, S2);
    for (int i = 0; i < NODE_COUNT; ++i)
        deliver(&s, PAXOS_ACCEPT_REQUEST, S2, i, ADVANCE, false);
    for (int i = 0; i < NODE_COUNT; ++i)
        deliver(&s, PAXOS_ACCEPT_RESPONSE, i, S2, ADVANCE, false);
    deliver(&s, PAXOS_DECIDE_REQUEST, S2, S2, ADVANCE, false);
    assert_all_learned(&s, 1);
    deliver(&s, PAXOS_DECIDE_REQUEST, S1, S2, ADVANCE, true);
    deliver(&s, PAXOS_DECIDE_REQUEST, S1, S2, ADVANCE, false);
    drain(&s);
    assert_all_learned(&s, 1);
    puts("s2 learned v1 in ballot 2, then received the old ballot 1 decision twice; all hold v1");
    finish(&s);
}

static void validity(void)
{
    Scheduler s;
    init(&s, 0, 0, 0);
    for (int i = 0; i < NODE_COUNT; ++i) timer(&s, i);
    assert(s.count == 0 && s.accepts == 0 && s.learns == 0);

    command(&s, S2, 2);
    drain(&s);
    assert_all_learned(&s, 2);
    command(&s, S1, 1);
    drain(&s);
    assert_all_learned(&s, 2);
    assert(s.invalid_values == 0 && chosen_values(&s) == (1u << 2));
    printf("nil starts emitted nothing; %u accepts and %u learns used proposed values\n",
           s.accepts, s.learns);
    finish(&s);
}

static void broadcast_certificate(void)
{
    Scheduler s;
    init(&s, 1, 0, 0);
    timer(&s, S1);
    prepare_requests(&s, S1);
    prepare_replies(&s, S1);
    deliver(&s, PAXOS_ACCEPT_REQUEST, S1, S2, ADVANCE, false);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S2, S1, ADVANCE, true);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S2, S1, ADVANCE, true);
    assert(s.broadcasts == 0 && s.node[S1].attribute.proposer.success_count == 1);

    timer(&s, S1);
    prepare_requests(&s, S1);
    prepare_replies(&s, S1);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S2, S1, ADVANCE, false);
    assert(s.node[S1].attribute.proposer.success_count == 0);
    deliver(&s, PAXOS_ACCEPT_REQUEST, S1, S3, ADVANCE, false);
    deliver(&s, PAXOS_ACCEPT_REQUEST, S1, S1, ADVANCE, false);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S3, S1, ADVANCE, false);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S1, S1, ADVANCE, false);
    assert(s.node[S1].attribute.proposer.success_count == 0 && s.broadcasts == 0);

    deliver(&s, PAXOS_ACCEPT_REQUEST, S1, S3, ADVANCE, false);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S3, S1, ADVANCE, true);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S3, S1, ADVANCE, false);
    assert(s.broadcasts == 0 && s.node[S1].attribute.proposer.success_count == 1);
    deliver(&s, PAXOS_ACCEPT_REQUEST, S1, S2, ADVANCE, false);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S2, S1, ADVANCE, false);
    assert(chosen(&s, 2, value(1)) && s.broadcasts == 3 && s.uncertified_broadcasts == 0);
    puts("duplicate and stale AcceptResponses did not count; ballot 2 broadcast followed a real quorum");
    drain(&s);
    finish(&s);
}

static void learning_certificate(void)
{
    Scheduler s;
    init(&s, 1, 0, 0);
    timer(&s, S1);
    prepare_requests(&s, S1);
    prepare_replies(&s, S1);
    deliver(&s, PAXOS_ACCEPT_REQUEST, S1, S2, ADVANCE, false);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S2, S1, ADVANCE, false);
    assert(!chosen(&s, 1, value(1)) && s.learns == 0);
    deliver(&s, PAXOS_ACCEPT_REQUEST, S1, S3, ADVANCE, false);
    assert(chosen(&s, 1, value(1)) && s.learns == 0);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S3, S1, ADVANCE, false);
    deliver(&s, PAXOS_DECIDE_REQUEST, S1, S1, ADVANCE, false);
    assert(s.node[S1].attribute.n_a == 0 && learned(&s, S1) == 1);
    assert(paxos_value_equals(s.node[S1].attribute.v_a, value(1)));
    assert(s.uncertified_learns == 0);
    puts("s1 learned before its own AcceptRequest; s2 and s3 had already accepted (1, v1)");
    drain(&s);
    finish(&s);
}

static void branch_memory(void)
{
    Scheduler s;
    init(&s, 1, 0, 0);
    timer(&s, S1);
    prepare_requests(&s, S1);
    deliver(&s, PAXOS_PROPOSE_RESPONSE, S1, S1, ADVANCE, false);
    deliver(&s, PAXOS_PROPOSE_RESPONSE, S2, S1, WAIT, false);
    assert(s.count == 1 && s.node[S1].attribute.proposer.responses[S2]);

    PaxosServerAttribute snapshot;
    assert(paxos_server_attribute(&s.node[S1], &snapshot) == PAXOS_OK);
    assert(snapshot.proposer.responses != s.node[S1].attribute.proposer.responses);
    deliver(&s, PAXOS_PROPOSE_RESPONSE, S3, S1, ADVANCE, false);
    assert(snapshot.proposer.responses[S2] && snapshot.proposer.response_count == 2);
    paxos_server_attribute_free(&snapshot);

    for (int i = 0; i < NODE_COUNT; ++i)
        deliver(&s, PAXOS_ACCEPT_REQUEST, S1, i, ADVANCE, false);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S1, S1, ADVANCE, false);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S2, S1, ADVANCE, false);
    assert(s.branches == 2);
    assert(paxos_server_hash(&s.node[S1]) != 0);
    assert(paxos_message_hash(&s.pending[0]) != 0);
    drain(&s);
    assert_all_learned(&s, 1);
    finish(&s);
    puts("both two-successor paths ran, with independent response storage and a clean sanitizer run");
}

static void retain_session_one(Scheduler *s)
{
    init(s, 1, 0, 0);
    timer(s, S1);
    prepare_requests(s, S1);
    deliver(s, PAXOS_PROPOSE_RESPONSE, S2, S1, ADVANCE, true);
    deliver(s, PAXOS_PROPOSE_RESPONSE, S3, S1, ADVANCE, true);
    deliver(s, PAXOS_PROPOSE_RESPONSE, S1, S1, ADVANCE, false);
    for (int i = S2; i <= S3; ++i) {
        deliver(s, PAXOS_ACCEPT_REQUEST, S1, i, ADVANCE, false);
        deliver(s, PAXOS_ACCEPT_RESPONSE, i, S1, ADVANCE, true);
    }
    deliver(s, PAXOS_ACCEPT_REQUEST, S1, S1, ADVANCE, false);
    deliver(s, PAXOS_ACCEPT_RESPONSE, S1, S1, ADVANCE, false);
    for (int i = 0; i < NODE_COUNT; ++i)
        deliver(s, PAXOS_DECIDE_REQUEST, S1, i, ADVANCE, false);
    assert(s->count == 4 && chosen_values(s) == (1u << 1));
    assert_all_learned(s, 1);
}

static void wrap_fixture(void)
{
    Scheduler s;
    retain_session_one(&s);
    /* Fast-forward the two fields read by the next start_propose call.
       The intervening timer/self-delivery steps are described in REPORT.md. */
    s.node[S1].attribute.n_p = INT64_MAX;
    s.node[S1].attribute.proposer.session_id = 0;
    command(&s, S1, 2);
    assert(s.node[S1].attribute.proposer.n == INT64_MIN);
    assert(s.node[S1].attribute.proposer.session_id == 1);
    deliver(&s, PAXOS_PROPOSE_RESPONSE, S2, S1, ADVANCE, false);
    deliver(&s, PAXOS_PROPOSE_RESPONSE, S3, S1, ADVANCE, false);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S2, S1, ADVANCE, false);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S3, S1, ADVANCE, false);
    assert(s.uncertified_broadcasts == 3 && chosen_values(&s) == (1u << 1));

    deliver(&s, PAXOS_DECIDE_REQUEST, S1, S2, ADVANCE, false);
    assert(s.uncertified_learns == 1 && learned(&s, S2) == 2 && learned(&s, S3) == 1);
    drain(&s);
    assert(s.invalid_values == 0 && chosen_values(&s) == (1u << 1));
    puts("fast-forward fixture: 3 uncertified v2 decision messages; s2 switched from v1 to unchosen v2");
    finish(&s);
}

static void wrap_collision_fixture(void)
{
    Scheduler s;
    retain_session_one(&s);
    drop(&s, PAXOS_ACCEPT_RESPONSE, S2, S1);
    drop(&s, PAXOS_ACCEPT_RESPONSE, S3, S1);
    /* This variant leaves intervening self-prepares queued until after
       the conflicting acceptances. The test omits that large queue. */
    s.node[S1].attribute.proposer.session_id = 0;
    command(&s, S1, 2);
    assert(s.node[S1].attribute.proposer.n == 2);
    assert(s.node[S1].attribute.proposer.session_id == 1);
    deliver(&s, PAXOS_PROPOSE_RESPONSE, S2, S1, ADVANCE, false);
    deliver(&s, PAXOS_PROPOSE_RESPONSE, S3, S1, ADVANCE, false);
    deliver(&s, PAXOS_ACCEPT_REQUEST, S1, S2, ADVANCE, false);
    deliver(&s, PAXOS_ACCEPT_REQUEST, S1, S3, ADVANCE, false);
    assert(chosen(&s, 1, value(1)) && chosen(&s, 2, value(2)));
    puts("fast-forward fixture: saved ballot 1 prepare replies led to a new quorum for (2, v2)");
    drain(&s);
    finish(&s);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if (!strcmp(argv[1], "timer-clears")) timer_clears();
    else if (!strcmp(argv[1], "command-clears")) command_clears();
    else if (!strcmp(argv[1], "collision")) collision();
    else if (!strcmp(argv[1], "delayed-decide")) delayed_decide();
    else if (!strcmp(argv[1], "validity")) validity();
    else if (!strcmp(argv[1], "broadcast-certificate")) broadcast_certificate();
    else if (!strcmp(argv[1], "learning-certificate")) learning_certificate();
    else if (!strcmp(argv[1], "branch-memory")) branch_memory();
    else if (!strcmp(argv[1], "wrap-fixture")) wrap_fixture();
    else if (!strcmp(argv[1], "wrap-collision-fixture")) wrap_collision_fixture();
    else return 2;
    return 0;
}
