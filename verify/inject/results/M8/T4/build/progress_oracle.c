#include "scheduler.h"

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
    timer(&net, S1);
    unsigned bits = 0;
    for (unsigned peer = S1; peer <= S3; ++peer) {
        bits += p->responses[peer];
    }
    for (unsigned peer = S1; peer <= S3; ++peer) {
        deliver(&net, PAXOS_PROPOSE_REQUEST, S1, peer, 2);
        assert(deliver(&net, PAXOS_PROPOSE_RESPONSE, peer, S1, 2).data.propose_response.ok);
    }
    drain(&net);
    bool chosen = chosen_at(&net, 2, 0);
    bool all_learned = learned(&net, S1, 0) && learned(&net, S2, 0) && learned(&net, S3, 0);
    destroy(&net);
    printf("H7 set bits immediately after retry=%u; ballot 2 chose v1=%d; all learned v1=%d\n",
           bits, chosen, all_learned);
    fflush(stdout);
    assert(chosen && all_learned);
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

    bool chosen = chosen_at(&net, 2, 1);
    bool all_learned = learned(&net, S1, 1) && learned(&net, S2, 1) && learned(&net, S3, 1);
    const PaxosProposer *p = &net.nodes[S2].attribute.proposer;
    printf("H10 after s2 retry and drain: s2 phase=%d; ballot 2 chose v2=%d; all learned v2=%d\n",
           p->phase, chosen, all_learned);
    destroy(&net);
    fflush(stdout);
    assert(chosen && all_learned);
}

int main(int argc, char **argv)
{
    const Check checks[] = {
        {"h7_progress", stale_votes},
        {"h10_progress", competitors},
    };
    return RUN_CHECK(argc, argv, checks);
}
