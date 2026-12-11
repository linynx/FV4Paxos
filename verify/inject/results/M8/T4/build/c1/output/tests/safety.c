#include "scheduler.h"

static void ownership(void)
{
    Network net;
    init(&net, 1u << S1, 0);
    timer(&net, S1);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S1, 1);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S2, 1);
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S1, S1, 1);

    PaxosMessage reply = remove_message(&net, find(&net, PAXOS_PROPOSE_RESPONSE,
                                                   S2, S1, 1, false));
    PaxosSuccessors out;
    assert(paxos_message_handler(&net.nodes[S1], &reply, &out) == PAXOS_OK);
    assert(out.count == 2);
    assert(out.nodes[0].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
    assert(out.nodes[0].response.count == 3);
    assert(out.nodes[1].attribute.proposer.phase == PAXOS_PHASE_PROPOSE);
    assert(out.nodes[1].attribute.proposer.responses[S1]);
    assert(out.nodes[1].attribute.proposer.responses[S2]);
    assert(!net.nodes[S1].attribute.proposer.responses[S2]);

    install(&net, S1, &out, 1);
    assert(net.nodes[S1].attribute.proposer.responses[S2]);
    assert(net.nodes[S1].attribute.proposer.response_count == 2);
    drain(&net);
    assert(chosen_at(&net, 1, 0));
    for (unsigned i = 0; i < NODES; ++i) {
        assert(learned(&net, i, 0));
    }
    destroy(&net);
    puts("two successors; freed advance branch and old state; wait branch learned v1");
}

static void collision(void)
{
    Network net;
    init(&net, 1u << S1, 1u << S2);
    timer(&net, S1);
    timer(&net, S2);
    assert(net.nodes[S1].attribute.proposer.n == 1);
    assert(net.nodes[S2].attribute.proposer.n == 1);
    prepare_pair(&net, S1, S3, 1);

    deliver(&net, PAXOS_PROPOSE_REQUEST, S2, S2, 1);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S2, S1, 1);
    deliver(&net, PAXOS_PROPOSE_REQUEST, S2, S3, 1);
    assert(deliver(&net, PAXOS_PROPOSE_RESPONSE, S2, S2, 1).data.propose_response.ok);
    assert(!deliver(&net, PAXOS_PROPOSE_RESPONSE, S1, S2, 1).data.propose_response.ok);
    assert(!deliver(&net, PAXOS_PROPOSE_RESPONSE, S3, S2, 1).data.propose_response.ok);
    assert(net.nodes[S2].attribute.proposer.success_count == 1);
    assert(net.nodes[S2].attribute.proposer.phase == PAXOS_PHASE_PROPOSE);
    drain(&net);
    assert(chosen_at(&net, 1, 0) && !chosen_value(&net, 1));
    assert(net.acceptance_count == 1);
    destroy(&net);
    puts("both proposed ballot 1; s2 received 1 OK, emitted no AcceptRequest; only v1 chosen");
}

static void stability(void)
{
    Network net;
    init(&net, 1u << S1, 0);
    timer(&net, S1);
    prepare_pair(&net, S1, S2, 1);
    accept_pair(&net, S1, S2, 1);
    deliver_at(&net, find(&net, PAXOS_DECIDE_REQUEST, S1, S3, 1, false), true, 0);
    assert(learned(&net, S3, 0));
    /* Hold back the retained copy until after the second round. */
    size_t old = find(&net, PAXOS_DECIDE_REQUEST, S1, S3, 1, false);
    while (net.pending > 1) {
        size_t i = old == 0 ? 1 : 0;
        deliver_at(&net, i, false, 0);
        if (i < old) {
            --old;
        }
    }
    assert(old == 0 && learned(&net, S1, 0) && learned(&net, S2, 0));
    timer(&net, S1);
    assert(learned(&net, S1, 0));
    command(&net, S1, 1);
    assert(learned(&net, S1, 0));
    PaxosInt session = net.nodes[S1].attribute.proposer.session_id;
    prepare_pair(&net, S1, S2, session);
    assert(paxos_value_equals(net.nodes[S1].attribute.proposer.value, net.values[0]));
    accept_pair(&net, S1, S2, session);
    deliver(&net, PAXOS_DECIDE_REQUEST, S1, S3, session);
    assert(learned(&net, S3, 0));
    deliver(&net, PAXOS_DECIDE_REQUEST, S1, S3, 1);
    assert(learned(&net, S3, 0));
    drain(&net);
    for (unsigned i = 0; i < NODES; ++i) {
        assert(learned(&net, i, 0));
    }
    assert(chosen_at(&net, 2, 0) && !chosen_value(&net, 1));
    destroy(&net);
    puts("s1 retried and submitted v2; ballot 2 chose v1; late duplicate left every learner at v1");
}

static void validity(void)
{
    Network net;
    init(&net, 0, 0);
    for (unsigned i = 0; i < NODES; ++i) {
        timer(&net, i);
        assert(net.nodes[i].attribute.proposer.phase == PAXOS_PHASE_NONE);
    }
    assert(net.pending == 0);
    command(&net, S2, 1);
    drain(&net);
    assert(net.acceptance_count == 1 && chosen_at(&net, 1, 1));
    for (unsigned i = 0; i < NODES; ++i) {
        assert(learned(&net, i, 1));
    }
    destroy(&net);
    puts("three empty timers sent nothing; after submitting v2, every successful Accept and Learn used v2");
}

static void certificates(void)
{
    Network net;
    init(&net, 1u << S1, 0);
    timer(&net, S1);
    prepare_pair(&net, S1, S2, 1);
    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S2, 1);
    size_t reply = find(&net, PAXOS_ACCEPT_RESPONSE, S2, S1, 1, false);
    deliver_at(&net, reply, true, 0);
    deliver(&net, PAXOS_ACCEPT_RESPONSE, S2, S1, 1);
    assert(net.nodes[S1].attribute.proposer.success_count == 1);
    assert(net.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
    for (size_t i = 0; i < net.pending; ++i) {
        assert(net.pool[i].kind != PAXOS_DECIDE_REQUEST);
    }
    assert(!chosen_at(&net, 1, 0));
    none_learned(&net);

    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S1, 1);
    assert(chosen_at(&net, 1, 0));
    none_learned(&net);
    deliver(&net, PAXOS_ACCEPT_RESPONSE, S1, S1, 1);
    assert(net.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_DECIDE);
    assert(net.nodes[S3].attribute.n_a == 0);
    deliver(&net, PAXOS_DECIDE_REQUEST, S1, S3, 1);
    assert(chosen_at(&net, 1, 0) && learned(&net, S3, 0));
    assert(net.nodes[S3].attribute.n_a == 0);
    drain(&net);
    destroy(&net);
    puts("duplicate s2 OK counted once; s1+s2 accepted before broadcast; s3 learned before accepting locally");
}

int main(int argc, char **argv)
{
    const Check checks[] = {
        {"ownership", ownership}, {"collision", collision}, {"stability", stability},
        {"validity", validity}, {"certificates", certificates},
    };
    return RUN_CHECK(argc, argv, checks);
}
