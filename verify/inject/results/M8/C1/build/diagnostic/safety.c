#include "scheduler.h"

#include <inttypes.h>

static void local_batch(Network *net, unsigned size)
{
    PaxosInt rounds[8];
    assert(size > 0 && size <= sizeof(rounds) / sizeof(rounds[0]));
    for (unsigned i = 0; i < size; ++i) {
        rounds[i] = fire(net, S1);
        drop(net, PAXOS_PROPOSE_REQUEST, S1, S2, rounds[i]);
        drop(net, PAXOS_PROPOSE_REQUEST, S1, S3, rounds[i]);
    }
    for (unsigned i = 0; i < size; ++i) {
        deliver(net, PAXOS_PROPOSE_REQUEST, S1, S1, rounds[i], false);
        deliver(net, PAXOS_PROPOSE_RESPONSE, S1, S1, rounds[i], false);
    }
    assert(proposer(net, S1)->phase == PAXOS_PHASE_PROPOSE);
}

static PaxosInt reuse_session_one(Network *net, bool reject_old_self_accept)
{
    assert(session(net, S1) == 1);
    PaxosInt old_promise = net->nodes[S1].attribute.n_p;
    local_batch(net, 8);
    assert(session(net, S1) == 9);
    assert(net->nodes[S1].attribute.n_p == old_promise + 1);
    assert(proposer(net, S1)->success_count == 0);
    assert(proposer(net, S1)->response_count == 1);
    if (reject_old_self_accept) {
        size_t before = net->accepted_count;
        deliver(net, PAXOS_ACCEPT_REQUEST, S1, S1, 1, false);
        deliver(net, PAXOS_ACCEPT_RESPONSE, S1, S1, 1, false);
        assert(net->accepted_count == before);
    }

    /* Each batch advances the promise once and the session eight times.
       Skip directly from the first batch to the end of batch 2^61 - 1. */
    PaxosInt last_batch_ballot = old_promise + (INT64_C(1) << 61) - 1;
    net->nodes[S1].attribute.n_p = last_batch_ballot;
    proposer(net, S1)->n = last_batch_ballot;
    proposer(net, S1)->session_id = -7;
    local_batch(net, 6);
    assert(session(net, S1) == -1);
    local_batch(net, 1);
    assert(session(net, S1) == 0);
    assert(fire(net, S1) == 1);
    return proposer(net, S1)->n;
}

static void ownership(void)
{
    Network net;
    init(&net, "v1", NULL, NULL);
    PaxosInt old = fire(&net, S1);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S2, old, false);
    PaxosInt current = fire(&net, S1);
    uint64_t before = paxos_server_hash(&net.nodes[S1]);
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S2, S1, old, false);
    assert(paxos_server_hash(&net.nodes[S1]) == before);

    PaxosServer copy;
    PaxosServerAttribute snapshot;
    assert(paxos_server_copy(&net.nodes[S1], &copy) == PAXOS_OK);
    assert(paxos_server_attribute(&net.nodes[S1], &snapshot) == PAXOS_OK);
    bool equal = false;
    assert(paxos_server_equals(&net.nodes[S1], &copy, &equal) == PAXOS_OK && equal);
    assert(copy.attribute.proposer.responses != snapshot.proposer.responses);
    assert(copy.attribute.proposer.responses != proposer(&net, S1)->responses);
    assert(snapshot.proposer.responses != proposer(&net, S1)->responses);
    assert(paxos_server_hash(&copy) == before);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S1, current, false);
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S1, S1, current, false);
    assert(proposer(&net, S1)->responses[S1]);
    assert(!copy.attribute.proposer.responses[S1] && !snapshot.proposer.responses[S1]);

    deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S1, old, false);
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S1, S1, old, false);
    drop(&net, PAXOS_PROPOSE_REQUEST, S1, S3, old);
    drop(&net, PAXOS_PROPOSE_REQUEST, S1, S2, current);
    drop(&net, PAXOS_PROPOSE_REQUEST, S1, S3, current);
    assert(net.count == 0);
    finish(&net);
    assert(paxos_server_hash(&copy) == before);
    assert(!snapshot.proposer.responses[S1]);
    paxos_server_attribute_free(&snapshot);
    paxos_server_free(&copy);
    puts("Drained messages survived replacement; copy and snapshot survived source free.");
}

static void integer_boundary(void)
{
    Network net;
    init(&net, "v1", NULL, NULL);
    local_batch(&net, 1);
    assert(proposer(&net, S1)->success_count == 1);
    /* Repeating this batch reaches this state with the same response bits. */
    net.nodes[S1].attribute.n_p = INT64_MAX - 1;
    proposer(&net, S1)->n = INT64_MAX - 1;
    proposer(&net, S1)->session_id = INT64_MAX - 1;
    local_batch(&net, 1);
    assert(session(&net, S1) == INT64_MAX);
    assert(net.nodes[S1].attribute.n_p == INT64_MAX);
    local_batch(&net, 1);
    assert(session(&net, S1) == INT64_MIN);
    assert(proposer(&net, S1)->n == INT64_MIN);
    assert(net.nodes[S1].attribute.n_p == INT64_MAX);
    assert(proposer(&net, S1)->success_count == 0);
    assert(net.count == 0);
    printf("Ballot and session moved from %" PRId64 " to %" PRId64
           "; local promise stayed at MAX.\n", INT64_MAX, INT64_MIN);
    finish(&net);
}

static void collision(void)
{
    Network net;
    init(&net, "v1", "v2", NULL);
    assert(fire(&net, S1) == 1 && fire(&net, S2) == 1);
    assert(proposer(&net, S1)->n == 1 && proposer(&net, S2)->n == 1);
    requests(&net, PAXOS_PROPOSE_REQUEST, S1, 1);
    requests(&net, PAXOS_PROPOSE_REQUEST, S2, 1);
    replies(&net, PAXOS_PROPOSE_RESPONSE, S2, 1);
    assert(proposer(&net, S2)->phase == PAXOS_PHASE_PROPOSE);
    assert(proposer(&net, S2)->success_count == 0);
    replies(&net, PAXOS_PROPOSE_RESPONSE, S1, 1);
    requests(&net, PAXOS_ACCEPT_REQUEST, S1, 1);
    replies(&net, PAXOS_ACCEPT_RESPONSE, S1, 1);
    requests(&net, PAXOS_DECIDE_REQUEST, S1, 1);
    assert(chosen(&net, "v1") && !chosen(&net, "v2") && net.count == 0);
    finish(&net);
    puts("At ballot 1, s1 obtained 3 promises and s2 obtained 0; only v1 was chosen.");
}

static void stale_prepare(void)
{
    Network net;
    init(&net, "v2", "v1", NULL);
    assert(fire(&net, S1) == 1);
    requests(&net, PAXOS_PROPOSE_REQUEST, S1, 1);
    assert(fire(&net, S2) == 1 && proposer(&net, S2)->n == 2);
    prepare(&net, S2, 1);
    requests(&net, PAXOS_ACCEPT_REQUEST, S2, 1);
    replies(&net, PAXOS_ACCEPT_RESPONSE, S2, 1);
    requests(&net, PAXOS_DECIDE_REQUEST, S2, 1);
    assert(chosen(&net, "v1") && !chosen(&net, "v2"));
    assert(agrees(&net, S1, "v1") && agrees(&net, S2, "v1"));

    PaxosInt ballot = reuse_session_one(&net, false);
    replies(&net, PAXOS_PROPOSE_RESPONSE, S1, 1);
    assert(proposer(&net, S1)->phase == PAXOS_PHASE_ACCEPT);
    assert(paxos_value_equals(proposer(&net, S1)->value, value("v2")));
    requests(&net, PAXOS_ACCEPT_REQUEST, S1, 1);
    replies(&net, PAXOS_ACCEPT_RESPONSE, S1, 1);
    deliver(&net, PAXOS_DECIDE_REQUEST, S1, S1, 1, false);
    drop(&net, PAXOS_DECIDE_REQUEST, S1, S2, 1);
    deliver(&net, PAXOS_DECIDE_REQUEST, S1, S3, 1, false);
    assert(votes(&net, 2, "v1") == 3 && votes(&net, ballot, "v2") == 3);
    assert(agrees(&net, S1, "v2") && agrees(&net, S2, "v1") && agrees(&net, S3, "v2"));

    requests(&net, PAXOS_PROPOSE_REQUEST, S1, 1);
    replies(&net, PAXOS_PROPOSE_RESPONSE, S1, 1);
    assert(net.count == 0);
    printf("Chosen (2, v1) and (%" PRId64 ", v2); s1 changed v1 to v2 while s2 kept v1.\n",
           ballot);
    finish(&net);
}

static void validity(void)
{
    Network net;
    init(&net, "v1", NULL, NULL);
    assert(fire(&net, S2) == 0 && fire(&net, S3) == 0 && net.count == 0);
    assert(fire(&net, S1) == 1);
    prepare(&net, S1, 1);
    requests(&net, PAXOS_ACCEPT_REQUEST, S1, 1);
    replies(&net, PAXOS_ACCEPT_RESPONSE, S1, 1);
    requests(&net, PAXOS_DECIDE_REQUEST, S1, 1);
    assert(submit(&net, S2, "v2") == 1 && proposer(&net, S2)->n == 2);
    prepare(&net, S2, 1);
    requests(&net, PAXOS_ACCEPT_REQUEST, S2, 1);
    replies(&net, PAXOS_ACCEPT_RESPONSE, S2, 1);
    requests(&net, PAXOS_DECIDE_REQUEST, S2, 1);
    assert(net.accepted_count == 6 && net.count == 0);
    assert(votes(&net, 1, "v1") == 3 && votes(&net, 2, "v1") == 3);
    for (int i = 0; i < PEERS; ++i) {
        assert(agrees(&net, i, "v1"));
    }
    finish(&net);
    puts("Nil starters sent no proposals; both ballots accepted and taught only proposed v1.");
}

static void stale_accept(void)
{
    Network net;
    init(&net, "v1", NULL, NULL);
    assert(fire(&net, S1) == 1);
    prepare(&net, S1, 1);
    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S2, 1, false);
    drop(&net, PAXOS_ACCEPT_REQUEST, S1, S3, 1);

    PaxosInt second = reuse_session_one(&net, true);
    prepare(&net, S1, 1);
    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S3, 1, false);
    drop(&net, PAXOS_ACCEPT_REQUEST, S1, S2, 1);

    PaxosInt third = reuse_session_one(&net, true);
    prepare(&net, S1, 1);
    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S1, 1, false);
    drop(&net, PAXOS_ACCEPT_REQUEST, S1, S2, 1);
    drop(&net, PAXOS_ACCEPT_REQUEST, S1, S3, 1);
    assert(net.accepted_count == 3 && !chosen(&net, "v1"));
    assert(votes(&net, 1, "v1") == 1 && votes(&net, second, "v1") == 1);
    assert(votes(&net, third, "v1") == 1);
    require_no_learning(&net);
    replies(&net, PAXOS_ACCEPT_RESPONSE, S1, 1);
    assert(proposer(&net, S1)->phase == PAXOS_PHASE_DECIDE);
    assert(!chosen(&net, "v1") && votes(&net, third, "v1") == 1);
    requests(&net, PAXOS_DECIDE_REQUEST, S1, 1);
    assert(!chosen(&net, "v1") && !chosen(&net, "v2") && net.count == 0);
    for (int i = 0; i < PEERS; ++i) {
        assert(agrees(&net, i, "v1"));
    }
    printf("Ballots 1, %" PRId64 ", %" PRId64
           " each had one accept; s1 broadcast Decide and all learned unchosen v1.\n", second, third);
    finish(&net);
}

static void duplicate(void)
{
    Network net;
    init(&net, "v1", NULL, NULL);
    assert(fire(&net, S1) == 1);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S2, 1, false);
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S2, S1, 1, true);
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S2, S1, 1, false);
    assert(proposer(&net, S1)->response_count == 1);
    assert(proposer(&net, S1)->success_count == 1);
    assert(proposer(&net, S1)->phase == PAXOS_PHASE_PROPOSE);

    for (int node = S1; node < PEERS; ++node) {
        if (node != S2) {
            deliver(&net, PAXOS_PROPOSE_REQUEST, S1, node, 1, false);
            deliver(&net, PAXOS_PROPOSE_RESPONSE, node, S1, 1, false);
        }
    }
    assert(proposer(&net, S1)->phase == PAXOS_PHASE_ACCEPT);
    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S2, 1, false);
    deliver(&net, PAXOS_ACCEPT_RESPONSE, S2, S1, 1, true);
    deliver(&net, PAXOS_ACCEPT_RESPONSE, S2, S1, 1, false);
    assert(proposer(&net, S1)->response_count == 1);
    assert(proposer(&net, S1)->success_count == 1);
    assert(proposer(&net, S1)->phase == PAXOS_PHASE_ACCEPT);
    assert(votes(&net, 1, "v1") == 1);
    assert(locate(&net, PAXOS_DECIDE_REQUEST, S1, S1, 1) == net.count);

    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S1, 1, false);
    deliver(&net, PAXOS_ACCEPT_RESPONSE, S1, S1, 1, false);
    drop(&net, PAXOS_ACCEPT_REQUEST, S1, S3, 1);
    assert(votes(&net, 1, "v1") == 2);
    if (proposer(&net, S1)->phase == PAXOS_PHASE_DECIDE) {
        assert(net.count == PEERS);
        requests(&net, PAXOS_DECIDE_REQUEST, S1, 1);
        puts("Decide was sent after the second distinct acceptor, with a valid certificate.");
    } else {
        assert(proposer(&net, S1)->phase == PAXOS_PHASE_ACCEPT);
        assert(net.count == 0);
        puts("No Decide was sent after two distinct acceptors.");
    }
    assert(net.count == 0);
    finish(&net);
    puts("s2's duplicated Prepare and Accept replies each counted once; no premature certificate.");
}

int main(int argc, char **argv)
{
    const char *names[] = {
        "ownership", "integer", "collision", "stale-prepare",
        "validity", "stale-accept", "duplicate"
    };
    void (*cases[])(void) = {
        ownership, integer_boundary, collision, stale_prepare,
        validity, stale_accept, duplicate
    };
    run_cases(argc, argv, names, cases, sizeof(names) / sizeof(names[0]));
    return 0;
}
