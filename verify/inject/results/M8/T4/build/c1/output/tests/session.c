#include "scheduler.h"

static void retain_prepares(Network *net)
{
    timer(net, S1);
    for (unsigned peer = S1; peer <= S3; ++peer) {
        deliver(net, PAXOS_PROPOSE_REQUEST, S1, peer, 1);
    }
    for (unsigned peer = S2; peer <= S3; ++peer) {
        size_t i = find(net, PAXOS_PROPOSE_RESPONSE, peer, S1, 1, false);
        PaxosMessage msg = deliver_at(net, i, true, 0);
        assert(msg.data.propose_response.ok && msg.data.propose_response.n_a == 0);
    }
    deliver(net, PAXOS_PROPOSE_RESPONSE, S1, S1, 1);
    accept_pair(net, S1, S2, 1);
    while (net->pending > 2) {
        deliver_at(net, 2, false, 0);
    }
    assert(chosen_at(net, 1, 0));
    for (unsigned peer = S1; peer <= S3; ++peer) {
        assert(learned(net, peer, 0));
    }
}

static void retain_accept(Network *net)
{
    timer(net, S1);
    prepare_pair(net, S1, S2, 1);
    drop(net, PAXOS_PROPOSE_REQUEST, S1, S3, 1);
    drop(net, PAXOS_ACCEPT_REQUEST, S1, S3, 1);
    deliver(net, PAXOS_ACCEPT_REQUEST, S1, S2, 1);
    assert(!chosen_at(net, 1, 0));
    none_learned(net);
}

static PaxosInt retry_local(Network *net)
{
    timer(net, S1);
    PaxosInt session = net->nodes[S1].attribute.proposer.session_id;
    drop(net, PAXOS_PROPOSE_REQUEST, S1, S2, session);
    drop(net, PAXOS_PROPOSE_REQUEST, S1, S3, session);
    return session;
}

static void recycle_sessions(Network *net, uint64_t groups, bool old_self_accept)
{
    PaxosInt last = 1;
    for (uint64_t group = 0; group < groups; ++group) {
        PaxosInt sessions[4];
        for (size_t i = 0; i < 4; ++i) {
            sessions[i] = retry_local(net);
        }
        if (group != 0) {
            deliver(net, PAXOS_PROPOSE_RESPONSE, S1, S1, last);
        }
        for (size_t i = 0; i < 4; ++i) {
            deliver(net, PAXOS_PROPOSE_REQUEST, S1, S1, sessions[i]);
            if (i < 3) {
                PaxosMessage reply = deliver(net, PAXOS_PROPOSE_RESPONSE, S1, S1, sessions[i]);
                assert(reply.data.propose_response.ok == (i == 0));
            }
        }
        if (group == 0 && old_self_accept) {
            deliver(net, PAXOS_ACCEPT_REQUEST, S1, S1, 1);
            assert(!deliver(net, PAXOS_ACCEPT_RESPONSE, S1, S1, 1).data.accept_response.ok);
        }
        last = sessions[3];
        assert(net->nodes[S1].attribute.n_p == (PaxosInt)group + 2);
        assert(net->nodes[S1].attribute.proposer.response_count == 0);
    }
    for (size_t i = 0; i < 3; ++i) {
        retry_local(net);
    }
    command(net, S1, 1);
    deliver(net, PAXOS_PROPOSE_RESPONSE, S1, S1, last);
}

static const uint64_t full_groups = UINT64_MAX / 4;

static void agreement_replay(uint64_t groups)
{
    Network net;
    init(&net, 1u << S1, 0);
    retain_prepares(&net);
    recycle_sessions(&net, groups, false);
    PaxosInt session = net.nodes[S1].attribute.proposer.session_id;
    PaxosInt ballot = net.nodes[S1].attribute.proposer.n;
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S2, S1, 1);
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S3, S1, 1);
    if (groups == full_groups) {
        assert(session == 1);
        assert(net.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
        accept_pair(&net, S1, S2, session);
        assert(chosen_at(&net, 1, 0) && chosen_at(&net, ballot, 1));
        deliver(&net, PAXOS_DECIDE_REQUEST, S1, S1, session);
        assert(learned(&net, S1, 1) && learned(&net, S3, 0));
        puts("reused Prepare OKs; v1 and v2 both chosen; s1 changed to v2 while s3 held v1");
    } else {
        assert(session == (PaxosInt)(4 * groups + 5));
        assert(net.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_PROPOSE);
        assert(net.nodes[S1].attribute.proposer.success_count == 0);
        puts("bounded Prepare replay: old session-1 replies ignored after 3 retry groups and a new command");
    }
    drain(&net);
    destroy(&net);
}

static void certificate_replay(uint64_t groups)
{
    Network net;
    init(&net, 1u << S1, 0);
    retain_accept(&net);
    recycle_sessions(&net, groups, true);
    PaxosInt session = net.nodes[S1].attribute.proposer.session_id;
    PaxosInt ballot = net.nodes[S1].attribute.proposer.n;
    prepare_pair(&net, S1, S3, session);
    drop(&net, PAXOS_ACCEPT_REQUEST, S1, S2, session);
    drop(&net, PAXOS_ACCEPT_REQUEST, S1, S3, session);
    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S1, session);
    deliver(&net, PAXOS_ACCEPT_RESPONSE, S1, S1, session);
    assert(deliver(&net, PAXOS_ACCEPT_RESPONSE, S2, S1, 1).data.accept_response.ok);
    assert(!chosen_at(&net, ballot, 1) && !chosen_value(&net, 1));
    if (groups == full_groups) {
        assert(session == 1);
        assert(net.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_DECIDE);
        deliver(&net, PAXOS_DECIDE_REQUEST, S1, S1, session);
        assert(learned(&net, S1, 1));
        puts("reused Accept OK; DecideRequest(v2) sent and learned with only s1 having accepted v2");
    } else {
        assert(session == (PaxosInt)(4 * groups + 5));
        assert(net.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
        assert(net.nodes[S1].attribute.proposer.success_count == 1);
        none_learned(&net);
        puts("bounded Accept replay: old session-1 OK ignored; current round counted only s1");
    }
    drain(&net);
    destroy(&net);
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        return 2;
    }
    if (strcmp(argv[1], "prefix") == 0) {
        agreement_replay(3);
        certificate_replay(3);
    } else if (strcmp(argv[1], "full_agreement") == 0) {
        agreement_replay(full_groups);
    } else if (strcmp(argv[1], "full_certificates") == 0) {
        certificate_replay(full_groups);
    } else {
        return 2;
    }
    return 0;
}
