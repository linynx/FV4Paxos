#include "scheduler.h"

static void successor_ownership(void)
{
    Network net;
    network_init(&net, value("v1"), paxos_nil(), paxos_nil());
    timer(&net, S1);
    for (int i = 0; i < NODE_COUNT; ++i) {
        deliver(&net, PAXOS_PROPOSE_REQUEST, S1, i);
    }
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S1, S1);
    size_t second = find(&net, PAXOS_PROPOSE_RESPONSE, S2, S1, OK);
    PaxosMessage reply = net.pending[second];
    remove_pending(&net, second);
    PaxosSuccessors next;
    assert(paxos_message_handler(&net.nodes[S1], &reply, &next) == PAXOS_OK);
    assert(next.count == 2);
    const PaxosProposer *before = &net.nodes[S1].attribute.proposer;
    const PaxosProposer *advance = &next.nodes[ADVANCE].attribute.proposer;
    const PaxosProposer *stay = &next.nodes[STAY].attribute.proposer;
    assert(advance->responses != stay->responses);
    assert(advance->responses != before->responses && stay->responses != before->responses);
    assert(advance->phase == PAXOS_PHASE_ACCEPT && advance->success_count == 0);
    assert(stay->phase == PAXOS_PHASE_PROPOSE && stay->success_count == 2);
    assert(!advance->responses[S2] && stay->responses[S2] && !before->responses[S2]);
    install(&net, S1, &next, STAY);
    assert(pending_kind(&net, PAXOS_ACCEPT_REQUEST) == 0);
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S3, S1);
    assert(pending_kind(&net, PAXOS_ACCEPT_REQUEST) == 3);
    drain(&net);
    assert(chosen(&net, 1, value("v1")));
    expect_learned(&net, S1, value("v1"));
    puts("Two independent successors; stayed at 2/3, then advanced and learned v1.");
    network_free(&net);
}

static void same_ballot(void)
{
    Network net;
    network_init(&net, value("v1"), value("v2"), paxos_nil());
    timer(&net, S1);
    timer(&net, S2);
    assert(net.nodes[S1].attribute.proposer.n == net.nodes[S2].attribute.proposer.n);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S1);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S2, S2);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S3);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S2);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S2, S1);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S2, S3);
    for (int proposer = S1; proposer <= S2; ++proposer) {
        for (int responder = 0; responder < NODE_COUNT; ++responder) {
            deliver(&net, PAXOS_PROPOSE_RESPONSE, responder, proposer);
        }
    }
    assert(net.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
    assert(net.nodes[S2].attribute.proposer.phase == PAXOS_PHASE_PROPOSE);
    assert(net.nodes[S2].attribute.proposer.success_count == 1);
    assert(pending_kind(&net, PAXOS_ACCEPT_REQUEST) == NODE_COUNT);
    drain(&net);
    assert(chosen(&net, 1, value("v1")) && !chosen(&net, 1, value("v2")));
    puts("Ballot 1: s1 had a prepare quorum; s2 had one success; only v1 was chosen.");
    network_free(&net);
}

static void command_validity(void)
{
    Network net;
    network_init(&net, paxos_nil(), paxos_nil(), paxos_nil());
    timer(&net, S1);
    expect_no_learning(&net);
    assert(net.count == 0 && net.accepted_count == 0);
    submit(&net, S1, value("v1"));
    deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S1);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S2);
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S1, S1);
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S2, S1);
    drop(&net, PAXOS_ACCEPT_REQUEST, S1, S3);
    drain(&net);
    expect_learned(&net, S3, value("v1"));
    assert(net.nodes[S3].attribute.n_a == 0);
    assert(paxos_value_equals(net.nodes[S3].attribute.v_a, value("v1")));
    submit(&net, S3, value("v2"));
    drain(&net);
    assert(chosen(&net, 1, value("v1")) && chosen(&net, 2, value("v1")));
    for (size_t i = 0; i < net.accepted_count; ++i) {
        assert(paxos_value_equals(net.accepts[i].value, value("v1")));
    }
    for (int i = 0; i < NODE_COUNT; ++i) {
        expect_learned(&net, i, value("v1"));
    }
    puts("No traffic before a command; v1 was accepted and learned; ballot 2 adopted v1.");
    network_free(&net);
}

static void duplicate_certificate(void)
{
    Network net;
    network_init(&net, value("v1"), paxos_nil(), paxos_nil());
    timer(&net, S1);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S1);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S2);
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S1, S1);
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S2, S1);
    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S2);
    size_t reply = find(&net, PAXOS_ACCEPT_RESPONSE, S2, S1, OK);
    deliver_index(&net, reply, true, ADVANCE);
    deliver_index(&net, reply, true, ADVANCE);
    deliver_index(&net, reply, false, ADVANCE);
    assert(net.nodes[S1].attribute.proposer.success_count == 1);
    assert(pending_kind(&net, PAXOS_DECIDE_REQUEST) == 0);
    assert(!chosen(&net, 1, value("v1")));
    expect_no_learning(&net);
    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S1);
    assert(chosen(&net, 1, value("v1")));
    deliver(&net, PAXOS_ACCEPT_RESPONSE, S1, S1);
    assert(pending_kind(&net, PAXOS_DECIDE_REQUEST) == NODE_COUNT);
    deliver(&net, PAXOS_DECIDE_REQUEST, S1, S3);
    expect_learned(&net, S3, value("v1"));
    drain(&net);
    puts("Three deliveries from s2 counted once; Decide followed a second distinct acceptance.");
    network_free(&net);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if (strcmp(argv[1], "ownership") == 0) {
        successor_ownership();
    } else if (strcmp(argv[1], "same-ballot") == 0) {
        same_ballot();
    } else if (strcmp(argv[1], "validity") == 0) {
        command_validity();
    } else {
        assert(strcmp(argv[1], "certificate") == 0);
        duplicate_certificate();
    }
    return 0;
}
