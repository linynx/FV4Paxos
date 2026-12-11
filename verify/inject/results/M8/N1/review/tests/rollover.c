#include "scheduler.h"

static void retain_success(Network *net, PaxosMessageKind kind, int from)
{
    size_t index = find(net, kind, from, S1, OK);
    PaxosMessage reply = deliver_index(net, index, true, ADVANCE);
    assert(reply.session_id == 1);
}

static void choose_v1_and_retain_replies(Network *net)
{
    timer(net, S1);
    for (int i = 0; i < NODE_COUNT; ++i) {
        deliver(net, PAXOS_PROPOSE_REQUEST, S1, i);
    }
    retain_success(net, PAXOS_PROPOSE_RESPONSE, S2);
    retain_success(net, PAXOS_PROPOSE_RESPONSE, S3);
    deliver(net, PAXOS_PROPOSE_RESPONSE, S1, S1);
    for (int i = 0; i < NODE_COUNT; ++i) {
        deliver(net, PAXOS_ACCEPT_REQUEST, S1, i);
    }
    retain_success(net, PAXOS_ACCEPT_RESPONSE, S2);
    retain_success(net, PAXOS_ACCEPT_RESPONSE, S3);
    deliver(net, PAXOS_ACCEPT_RESPONSE, S1, S1);
    assert(chosen(net, 1, value("v1")));
    for (int i = 0; i < NODE_COUNT; ++i) {
        deliver(net, PAXOS_DECIDE_REQUEST, S1, i);
        expect_learned(net, i, value("v1"));
        assert(net->nodes[i].attribute.n_p == 1);
    }
    assert(net->count == 4);
}

static void retry_holding_self_prepare(Network *net, PaxosInt session)
{
    timer(net, S1);
    const PaxosProposer *proposer = &net->nodes[S1].attribute.proposer;
    assert(proposer->session_id == session && proposer->n == 2);
    drop(net, PAXOS_PROPOSE_REQUEST, S1, S2);
    drop(net, PAXOS_PROPOSE_REQUEST, S1, S3);
}

static void reuse_session_one(Network *net)
{
    retry_holding_self_prepare(net, 2);
    PaxosProposer *proposer = &net->nodes[S1].attribute.proposer;
    assert(proposer->phase == PAXOS_PHASE_PROPOSE && proposer->response_count == 0);
    /*
     * Fast-forward the timer-only prefix. Each skipped timer sends ballot 2,
     * drops both cross-node prepares and leaves its self prepare pending.
     * With no deliveries, only the session differs in the active node state.
     * The omitted self messages remain pending through the witness.
     */
    proposer->session_id = INT64_MAX;
    retry_holding_self_prepare(net, INT64_MIN);
    proposer->session_id = -1;
    retry_holding_self_prepare(net, 0);
    submit(net, S1, value("v2"));
    assert(proposer->session_id == 1 && proposer->n == 2);
    assert(net->nodes[S1].attribute.n_p == 1);
    for (int from = S2; from <= S3; ++from) {
        PaxosMessage old = deliver(net, PAXOS_PROPOSE_RESPONSE, from, S1);
        assert(old.session_id == 1 && reply_ok(old));
        assert(old.data.propose_response.v_a.kind == PAXOS_VALUE_NIL);
    }
    assert(proposer->phase == PAXOS_PHASE_ACCEPT);
    assert(paxos_value_equals(proposer->value, value("v2")));
    assert(pending_kind(net, PAXOS_ACCEPT_REQUEST) == NODE_COUNT);
}

static void conflicting_choices(void)
{
    Network net;
    network_init(&net, value("v1"), paxos_nil(), paxos_nil());
    choose_v1_and_retain_replies(&net);
    drop(&net, PAXOS_ACCEPT_RESPONSE, S2, S1);
    drop(&net, PAXOS_ACCEPT_RESPONSE, S3, S1);
    reuse_session_one(&net);
    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S2);
    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S3);
    assert(chosen(&net, 1, value("v1")) && chosen(&net, 2, value("v2")));
    puts("Accelerated rollover: genuine acceptances chose (1, v1) and (2, v2).");
    drain(&net);
    network_free(&net);
}

static void false_certificate(void)
{
    Network net;
    network_init(&net, value("v1"), paxos_nil(), paxos_nil());
    choose_v1_and_retain_replies(&net);
    reuse_session_one(&net);
    for (int from = S2; from <= S3; ++from) {
        assert(reply_ok(deliver(&net, PAXOS_ACCEPT_RESPONSE, from, S1)));
    }
    assert(net.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_DECIDE);
    assert(net.nodes[S1].attribute.proposer.n == 2);
    assert(pending_kind(&net, PAXOS_DECIDE_REQUEST) == NODE_COUNT);
    assert(net.accepted_count == 3);
    assert(!chosen(&net, 1, value("v2")) && !chosen(&net, 2, value("v2")));
    puts("Accelerated rollover: broadcast Decide(v2) at ballot 2 with no ballot-2 acceptances.");
    PaxosMessage decision = deliver(&net, PAXOS_DECIDE_REQUEST, S1, S1);
    assert(paxos_value_equals(decision.data.decide_request.value, value("v2")));
    expect_learned(&net, S1, value("v2"));
    expect_learned(&net, S3, value("v1"));
    assert(net.accepted_count == 3);
    puts("s1 changed its learned value from v1 to v2 while s3 still held v1.");
    drain(&net);
    network_free(&net);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if (strcmp(argv[1], "choices") == 0) {
        conflicting_choices();
    } else {
        assert(strcmp(argv[1], "false-certificate") == 0);
        false_certificate();
    }
    return 0;
}
