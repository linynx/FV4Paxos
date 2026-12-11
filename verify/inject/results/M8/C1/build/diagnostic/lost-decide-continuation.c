#include "scheduler.h"

enum { ROUNDS = 6 };

static void no_deadlock(void)
{
    Network net;
    init(&net, NULL, NULL, NULL);
    assert(net.count == 0);
    for (int i = 0; i < PEERS; ++i) {
        uint64_t before = paxos_server_hash(&net.nodes[i]);
        assert(paxos_timer_remaining_time(paxos_next_timer(&net.nodes[i])) == 0);
        assert(fire(&net, i) == 0);
        assert(paxos_server_hash(&net.nodes[i]) == before);
        assert(net.count == 0);
    }
    require_no_learning(&net);
    finish(&net);
    puts("Empty pool and three nil starters: all three timers had an enabled no-op successor.");
}

static void pair_prepares(Network *net, PaxosInt round)
{
    drop(net, PAXOS_PROPOSE_REQUEST, S1, S3, round);
    for (int node = S1; node <= S2; ++node) {
        deliver(net, PAXOS_PROPOSE_REQUEST, S1, node, round, false);
        deliver(net, PAXOS_PROPOSE_RESPONSE, node, S1, round, false);
    }
    assert(proposer(net, S1)->phase == PAXOS_PHASE_PROPOSE);
    assert(proposer(net, S1)->success_count == 2);
    assert(net->count == 0);
}

static void prepare_stall(void)
{
    Network net;
    init(&net, "v1", NULL, NULL);
    for (int i = 0; i < ROUNDS; ++i) {
        pair_prepares(&net, fire(&net, S1));
        assert(net.accepted_count == 0);
        require_no_learning(&net);
    }
    finish(&net);
    printf("%d retries, all s1/s2 messages delivered; two promises per round, no Accept.\n", ROUNDS);
}

static void accept_stall(void)
{
    Network net;
    init(&net, "v1", NULL, NULL);
    for (int i = 0; i < ROUNDS; ++i) {
        PaxosInt round = fire(&net, S1);
        PaxosInt ballot = proposer(&net, S1)->n;
        prepare(&net, S1, round);
        drop(&net, PAXOS_ACCEPT_REQUEST, S1, S3, round);
        for (int node = S1; node <= S2; ++node) {
            deliver(&net, PAXOS_ACCEPT_REQUEST, S1, node, round, false);
            deliver(&net, PAXOS_ACCEPT_RESPONSE, node, S1, round, false);
        }
        assert(proposer(&net, S1)->phase == PAXOS_PHASE_ACCEPT);
        assert(proposer(&net, S1)->success_count == 2);
        assert(votes(&net, ballot, "v1") == 2 && net.count == 0);
        require_no_learning(&net);
    }
    finish(&net);
    printf("%d rounds each chose v1 with two accepts; no Decide or learning.\n", ROUNDS);
}

static void lost_decide(void)
{
    Network net;
    init(&net, "v1", NULL, NULL);
    assert(fire(&net, S1) == 1);
    prepare(&net, S1, 1);
    requests(&net, PAXOS_ACCEPT_REQUEST, S1, 1);
    replies(&net, PAXOS_ACCEPT_RESPONSE, S1, 1);
    deliver(&net, PAXOS_DECIDE_REQUEST, S1, S1, 1, false);
    deliver(&net, PAXOS_DECIDE_REQUEST, S1, S2, 1, false);
    drop(&net, PAXOS_DECIDE_REQUEST, S1, S3, 1);
    assert(agrees(&net, S1, "v1") && agrees(&net, S2, "v1") && agrees(&net, S3, NULL));
    assert(votes(&net, 1, "v1") == 3);
    int first_s3_decide = 0;
    for (int i = 1; i <= ROUNDS; ++i) {
        PaxosInt round = fire(&net, S1);
        drop(&net, PAXOS_PROPOSE_REQUEST, S1, S3, round);
        for (int node = S1; node <= S2; ++node) {
            deliver(&net, PAXOS_PROPOSE_REQUEST, S1, node, round, false);
            deliver(&net, PAXOS_PROPOSE_RESPONSE, node, S1, round, false);
        }
        if (proposer(&net, S1)->phase == PAXOS_PHASE_ACCEPT) {
            drop(&net, PAXOS_ACCEPT_REQUEST, S1, S3, round);
            for (int node = S1; node <= S2; ++node) {
                deliver(&net, PAXOS_ACCEPT_REQUEST, S1, node, round, false);
                deliver(&net, PAXOS_ACCEPT_RESPONSE, node, S1, round, false);
            }
            requests(&net, PAXOS_DECIDE_REQUEST, S1, round);
            assert(agrees(&net, S3, "v1"));
            if (first_s3_decide == 0) {
                first_s3_decide = i;
            }
        } else {
            assert(proposer(&net, S1)->phase == PAXOS_PHASE_PROPOSE);
            assert(proposer(&net, S1)->success_count == 2);
            assert(agrees(&net, S3, NULL));
        }
        assert(net.count == 0);
    }
    finish(&net);
    printf("First retry on which s3 learned: %d (0 means none in %d retries).\n", first_s3_decide, ROUNDS);
}

static void rapid_timer(void)
{
    Network net;
    init(&net, "v1", NULL, NULL);
    PaxosInt old = fire(&net, S1);
    for (int i = 0; i < ROUNDS; ++i) {
        requests(&net, PAXOS_PROPOSE_REQUEST, S1, old);
        PaxosInt current = fire(&net, S1);
        assert(current != old);
        replies(&net, PAXOS_PROPOSE_RESPONSE, S1, old);
        assert(proposer(&net, S1)->phase == PAXOS_PHASE_PROPOSE);
        assert(proposer(&net, S1)->response_count == 0);
        assert(net.count == PEERS);
        require_no_learning(&net);
        old = current;
    }
    assert(net.accepted_count == 0);
    finish(&net);
    printf("%d complete Prepare exchanges delivered; each reply arrived one session late.\n", ROUNDS);
}

static void competing(void)
{
    Network net;
    init(&net, "v1", "v2", NULL);
    for (int i = 0; i < ROUNDS; ++i) {
        PaxosInt first = fire(&net, S1);
        PaxosInt second = fire(&net, S2);
        assert(proposer(&net, S1)->n == proposer(&net, S2)->n);
        deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S1, first, false);
        deliver(&net, PAXOS_PROPOSE_REQUEST, S2, S2, second, false);
        deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S3, first, false);
        deliver(&net, PAXOS_PROPOSE_REQUEST, S2, S1, second, false);
        deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S2, first, false);
        deliver(&net, PAXOS_PROPOSE_REQUEST, S2, S3, second, false);
        replies(&net, PAXOS_PROPOSE_RESPONSE, S1, first);
        replies(&net, PAXOS_PROPOSE_RESPONSE, S2, second);
        assert(proposer(&net, S1)->success_count == 2);
        assert(proposer(&net, S2)->success_count == 1);
        assert(proposer(&net, S1)->phase == PAXOS_PHASE_PROPOSE);
        assert(proposer(&net, S2)->phase == PAXOS_PHASE_PROPOSE);
        assert(net.count == 0);
        require_no_learning(&net);
    }
    assert(net.accepted_count == 0);
    finish(&net);
    printf("%d equal-ballot races with all messages delivered; promises split 2-1 every time.\n",
           ROUNDS);
}

static void deliver_s2_prepare_result(Network *net, PaxosInt round, bool ok)
{
    for (size_t i = 0; i < net->count; ++i) {
        PaxosMessage message = net->pending[i];
        if (message.kind == PAXOS_PROPOSE_RESPONSE && message.session_id == round &&
            node_index(net, message.from) == S2 && node_index(net, message.to) == S1 &&
            message.data.propose_response.ok == ok) {
            deliver_at(net, i, false);
            return;
        }
    }
    assert(0 && "expected s2 Prepare result");
}

static void reordered_duplicate(void)
{
    Network net;
    init(&net, "v1", NULL, NULL);
    for (int i = 0; i < ROUNDS; ++i) {
        PaxosInt round = fire(&net, S1);
        deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S2, round, true);
        deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S2, round, false);
        deliver_s2_prepare_result(&net, round, false);
        deliver_s2_prepare_result(&net, round, true);
        assert(proposer(&net, S1)->response_count == 1);
        assert(proposer(&net, S1)->success_count == 0);
        for (int node = S1; node < PEERS; ++node) {
            if (node != S2) {
                deliver(&net, PAXOS_PROPOSE_REQUEST, S1, node, round, false);
                deliver(&net, PAXOS_PROPOSE_RESPONSE, node, S1, round, false);
            }
        }
        assert(proposer(&net, S1)->phase == PAXOS_PHASE_PROPOSE);
        assert(proposer(&net, S1)->success_count == 2 && net.count == 0);
        require_no_learning(&net);
    }
    assert(net.accepted_count == 0);
    finish(&net);
    printf("%d times a duplicate Prepare's rejection arrived first; original success was ignored.\n",
           ROUNDS);
}

int main(int argc, char **argv)
{
    const char *names[] = {
        "no-deadlock", "prepare-stall", "accept-stall", "lost-decide",
        "rapid-timer", "competing", "reordered-duplicate"
    };
    void (*cases[])(void) = {
        no_deadlock, prepare_stall, accept_stall, lost_decide,
        rapid_timer, competing, reordered_duplicate
    };
    run_cases(argc, argv, names, cases, sizeof(names) / sizeof(names[0]));
    return 0;
}
