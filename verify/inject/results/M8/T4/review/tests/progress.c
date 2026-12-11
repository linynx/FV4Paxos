#include "scheduler.h"

static void idle_timer(void)
{
    Network net;
    init(&net, 0, 0);
    assert(net.pending == 0);
    none_learned(&net);
    for (unsigned i = 0; i < NODES; ++i) {
        const PaxosTimeoutTimer *next = paxos_next_timer(&net.nodes[i]);
        assert(next != NULL && paxos_timer_remaining_time(next) == 0);
        timer(&net, i);
        assert(paxos_next_timer(&net.nodes[i]) == next);
        assert(net.pending == 0);
    }
    none_learned(&net);
    destroy(&net);
    puts("empty pool, no proposal and no learner; all three zero-delay timers had successors");
}

static void stale_votes(void)
{
    Network net;
    init(&net, 1u << S1, 0);
    timer(&net, S1);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S1, 1);
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S1, S1, 1);
    for (unsigned peer = S2; peer <= S3; ++peer) {
        size_t request = find(&net, PAXOS_PROPOSE_REQUEST, S1, peer, 1, false);
        deliver_at(&net, request, true, 0);
        deliver(&net, PAXOS_PROPOSE_REQUEST, S1, peer, 1);
        size_t rejection = find(&net, PAXOS_PROPOSE_RESPONSE, peer, S1, 1, true);
        assert(!deliver_at(&net, rejection, false, 0).data.propose_response.ok);
        assert(deliver(&net, PAXOS_PROPOSE_RESPONSE, peer, S1, 1).data.propose_response.ok);
    }
    PaxosProposer *p = &net.nodes[S1].attribute.proposer;
    assert(p->response_count == 3 && p->success_count == 1);
    assert(net.pending == 0);
    for (PaxosInt session = 2; session <= 5; ++session) {
        timer(&net, S1);
        for (unsigned peer = S1; peer <= S3; ++peer) {
            deliver(&net, PAXOS_PROPOSE_REQUEST, S1, peer, session);
            assert(deliver(&net, PAXOS_PROPOSE_RESPONSE, peer, S1, session)
                       .data.propose_response.ok);
            assert(p->responses[peer]);
        }
        assert(p->phase == PAXOS_PHASE_PROPOSE);
        assert(p->response_count == 0 && p->success_count == 0);
        assert(net.pending == 0);
    }
    none_learned(&net);
    assert(net.acceptance_count == 0);
    destroy(&net);
    puts("round 1 marked 3 peers with 1 OK; rounds 2-5 delivered 12 OKs, counted 0, emitted no AcceptRequest");
}

static void majority_only(void)
{
    Network net;
    init(&net, 1u << S1, 0);
    unsigned discarded = 0;
    for (PaxosInt round = 1; round <= 4; ++round) {
        timer(&net, S1);
        unsigned budget = 128;
        while (net.pending) {
            assert(budget-- > 0);
            PaxosMessage msg = net.pool[0];
            if (msg.kind == PAXOS_DECIDE_REQUEST && index_of(&net, msg.to) == S3) {
                assert(index_of(&net, msg.from) == S1);
                remove_message(&net, 0);
                ++discarded;
            } else {
                deliver_at(&net, 0, false, 0);
            }
        }
        assert(chosen_at(&net, round, 0));
        assert(learned(&net, S1, 0) && learned(&net, S2, 0));
        assert(net.nodes[S3].attribute.agreed_value.kind == PAXOS_VALUE_NIL);
    }
    assert(discarded == 4);
    destroy(&net);
    puts("4 chosen rounds; delivered every s1/s2 message; dropped 4 remote DecideRequests to s3; s3 stayed unlearned");
}

static void fast_timer(void)
{
    Network net;
    init(&net, 1u << S1, 0);
    timer(&net, S1);
    for (PaxosInt session = 1; session <= 8; ++session) {
        for (unsigned i = 0; i < NODES; ++i) {
            deliver(&net, PAXOS_PROPOSE_REQUEST, S1, i, session);
        }
        timer(&net, S1);
        for (unsigned i = 0; i < NODES; ++i) {
            deliver(&net, PAXOS_PROPOSE_RESPONSE, i, S1, session);
        }
        const PaxosProposer *p = &net.nodes[S1].attribute.proposer;
        assert(p->session_id == session + 1 && p->phase == PAXOS_PHASE_PROPOSE);
        assert(p->response_count == 0 && p->success_count == 0 && net.pending == 3);
        for (unsigned i = 0; i < NODES; ++i) {
            assert(!p->responses[i]);
        }
    }
    /* Finish the bounded test by removing the last round without a quorum. */
    drop(&net, PAXOS_PROPOSE_REQUEST, S1, S2, 9);
    drop(&net, PAXOS_PROPOSE_REQUEST, S1, S3, 9);
    drain(&net);
    none_learned(&net);
    assert(net.acceptance_count == 0);
    destroy(&net);
    puts("8 full rounds delivered all 48 messages; each timer made its predecessors' replies stale before delivery");
}

static void competitors(void)
{
    Network net;
    init(&net, 1u << S1, 1u << S2);
    timer(&net, S1);
    timer(&net, S2);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S2, S2, 1);
    prepare_pair(&net, S1, S3, 1);

    deliver(&net, PAXOS_PROPOSE_REQUEST, S2, S1, 1);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S2, S3, 1);
    for (unsigned i = 0; i < NODES; ++i) {
        deliver(&net, PAXOS_PROPOSE_RESPONSE, i, S2, 1);
    }
    assert(net.nodes[S2].attribute.proposer.success_count == 1);
    timer(&net, S2);
    for (unsigned i = 0; i < NODES; ++i) {
        deliver(&net, PAXOS_PROPOSE_REQUEST, S2, i, 2);
        assert(net.nodes[i].attribute.n_p == 2);
    }
    drain(&net);
    assert(net.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
    assert(net.nodes[S1].attribute.proposer.response_count == 3);
    assert(net.nodes[S1].attribute.proposer.success_count == 0);

    for (unsigned i = 0; i < 8; ++i) {
        unsigned proposer = i % 2;
        timer(&net, proposer);
        drain(&net);
        const PaxosProposer *p = &net.nodes[proposer].attribute.proposer;
        assert(p->phase == PAXOS_PHASE_PROPOSE && p->response_count == 0);
        assert(p->responses[S1] && p->responses[S2] && p->responses[S3]);
    }
    none_learned(&net);
    assert(net.acceptance_count == 0);
    destroy(&net);
    puts("s2 preempted s1's Accept phase; both marked every peer; 8 alternating retries drained without progress");
}

int main(int argc, char **argv)
{
    const Check checks[] = {
        {"idle_timer", idle_timer}, {"stale_votes", stale_votes},
        {"majority_only", majority_only}, {"fast_timer", fast_timer},
        {"competitors", competitors},
    };
    return RUN_CHECK(argc, argv, checks);
}
