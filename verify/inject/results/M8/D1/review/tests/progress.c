#include "scheduler.h"

enum { ROUNDS = 12 };

static void optional_quorum(void)
{
    for (int wait_in_accept = 0; wait_in_accept <= 1; ++wait_in_accept) {
        Scheduler s;
        init(&s, 1, 0, 0);
        for (int round = 0; round < ROUNDS; ++round) {
            timer(&s, S1);
            drop(&s, PAXOS_PROPOSE_REQUEST, S1, S3);
            deliver(&s, PAXOS_PROPOSE_REQUEST, S1, S1, ADVANCE, false);
            deliver(&s, PAXOS_PROPOSE_REQUEST, S1, S2, ADVANCE, false);
            deliver(&s, PAXOS_PROPOSE_RESPONSE, S1, S1, ADVANCE, false);
            deliver(&s, PAXOS_PROPOSE_RESPONSE, S2, S1,
                    wait_in_accept ? ADVANCE : WAIT, false);
            if (wait_in_accept) {
                drop(&s, PAXOS_ACCEPT_REQUEST, S1, S3);
                deliver(&s, PAXOS_ACCEPT_REQUEST, S1, S1, ADVANCE, false);
                deliver(&s, PAXOS_ACCEPT_REQUEST, S1, S2, ADVANCE, false);
                deliver(&s, PAXOS_ACCEPT_RESPONSE, S1, S1, ADVANCE, false);
                deliver(&s, PAXOS_ACCEPT_RESPONSE, S2, S1, WAIT, false);
                assert(chosen(&s, round + 1, value(1)));
            }
            assert(s.count == 0 && s.learns == 0 && s.broadcasts == 0);
            assert(s.node[S1].attribute.proposer.success_count == 2);
        }
        assert(s.branches == (unsigned)ROUNDS * (wait_in_accept ? 2u : 1u));
        printf("%d rounds waiting at the %s quorum: all s1/s2 traffic delivered, %u learns\n",
               ROUNDS, wait_in_accept ? "accept" : "prepare", s.learns);
        finish(&s);
    }
}

static void isolated_learner(void)
{
    Scheduler s;
    init(&s, 1, 0, 0);
    for (int round = 0; round < ROUNDS; ++round) {
        timer(&s, S1);
        prepare_requests(&s, S1);
        prepare_replies(&s, S1);
        for (int i = 0; i < NODE_COUNT; ++i)
            deliver(&s, PAXOS_ACCEPT_REQUEST, S1, i, ADVANCE, false);
        for (int i = 0; i < NODE_COUNT; ++i)
            deliver(&s, PAXOS_ACCEPT_RESPONSE, i, S1, ADVANCE, false);
        drop(&s, PAXOS_DECIDE_REQUEST, S1, S3);
        drain(&s);
        assert(learned(&s, S1) == 1 && learned(&s, S2) == 1);
        assert(learned(&s, S3) == 0 && s.node[S3].attribute.n_a == round + 1);
    }
    assert(s.learns == ROUNDS * 2 && s.uncertified_broadcasts == 0);
    printf("%d rounds: s3 accepted in each round, but lost every DecideRequest and never learned\n",
           ROUNDS);
    finish(&s);
}

static void timer_preempts(void)
{
    Scheduler s;
    init(&s, 1, 0, 0);
    timer(&s, S1);
    for (int round = 0; round < ROUNDS; ++round) {
        prepare_requests(&s, S1);
        timer(&s, S1);
        prepare_replies(&s, S1);
        assert(s.node[S1].attribute.proposer.response_count == 0 && s.count == 3);
        assert(s.accepts == 0 && s.learns == 0);
    }
    printf("%d consecutive sessions had every reply delivered after the next timeout; 0 accepts, 0 learns\n",
           ROUNDS);
    drain(&s);
    finish(&s);
}

static void competing_proposers(void)
{
    Scheduler s;
    init(&s, 1, 2, 0);
    int active = S1, next = S2;
    timer(&s, active);
    prepare_requests(&s, active);
    prepare_replies(&s, active);
    for (int round = 0; round < ROUNDS; ++round) {
        assert(s.node[active].attribute.proposer.n == round + 1 && s.count == 3);
        timer(&s, next);
        prepare_requests(&s, next);
        for (int i = 0; i < NODE_COUNT; ++i)
            deliver(&s, PAXOS_ACCEPT_REQUEST, active, i, ADVANCE, false);
        for (int i = 0; i < NODE_COUNT; ++i)
            deliver(&s, PAXOS_ACCEPT_RESPONSE, i, active, ADVANCE, false);
        assert(s.node[active].attribute.proposer.success_count == 0);
        prepare_replies(&s, next);
        assert(s.accepts == 0 && s.learns == 0);
        int previous = active;
        active = next;
        next = previous;
    }
    printf("%d alternating ballots were preempted by higher promises; 0 accepts, 0 learns\n",
           ROUNDS);
    drain(&s);
    finish(&s);
}

static void negative_before_positive(void)
{
    Scheduler s;
    init(&s, 1, 0, 0);
    for (int round = 0; round < ROUNDS; ++round) {
        timer(&s, S1);
        deliver(&s, PAXOS_PROPOSE_REQUEST, S1, S1, ADVANCE, false);
        for (int i = S2; i <= S3; ++i) {
            deliver(&s, PAXOS_PROPOSE_REQUEST, S1, i, ADVANCE, true);
            deliver(&s, PAXOS_PROPOSE_REQUEST, S1, i, ADVANCE, false);
            size_t positive = find(&s, PAXOS_PROPOSE_RESPONSE, i, S1);
            size_t negative = positive + 1;
            assert(negative < s.count);
            assert(s.pending[positive].data.propose_response.ok);
            assert(node_id(&s, s.pending[negative].from) == i);
            assert(s.pending[negative].kind == PAXOS_PROPOSE_RESPONSE &&
                   !s.pending[negative].data.propose_response.ok);
            deliver_at(&s, negative, ADVANCE, false);
            deliver_at(&s, positive, ADVANCE, false);
        }
        deliver(&s, PAXOS_PROPOSE_RESPONSE, S1, S1, ADVANCE, false);
        const PaxosProposer *p = &s.node[S1].attribute.proposer;
        assert(p->success_count == 1 && p->response_count == 3);
        assert(s.count == 0 && s.accepts == 0 && s.learns == 0);
    }
    printf("%d fully delivered rounds counted 1 yes out of 3 peers after duplicates; 0 accepts, 0 learns\n",
           ROUNDS);
    finish(&s);
}

static void empty_pool(void)
{
    Scheduler s;
    init(&s, 0, 0, 0);
    assert(s.count == 0);
    for (int i = 0; i < NODE_COUNT; ++i) {
        assert(paxos_timer_remaining_time(paxos_next_timer(&s.node[i])) == 0);
        timer(&s, i);
        assert(s.count == 0);
    }
    command(&s, S1, 1);
    drop(&s, PAXOS_PROPOSE_REQUEST, S1, S2);
    drop(&s, PAXOS_PROPOSE_REQUEST, S1, S3);
    drain(&s);
    assert(s.count == 0 && s.learns == 0);
    for (int i = 0; i < NODE_COUNT; ++i) assert(paxos_next_timer(&s.node[i]));
    timer(&s, S1);
    assert(s.count == 3);
    puts("empty initial pool allowed timers; empty pool after a failed round allowed 3 new prepares");
    drain(&s);
    finish(&s);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if (!strcmp(argv[1], "optional-quorum")) optional_quorum();
    else if (!strcmp(argv[1], "isolated-learner")) isolated_learner();
    else if (!strcmp(argv[1], "timer-preempts")) timer_preempts();
    else if (!strcmp(argv[1], "competing-proposers")) competing_proposers();
    else if (!strcmp(argv[1], "negative-before-positive")) negative_before_positive();
    else if (!strcmp(argv[1], "empty-pool")) empty_pool();
    else return 2;
    return 0;
}
