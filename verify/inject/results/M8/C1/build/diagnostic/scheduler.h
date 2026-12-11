#ifndef REVIEW_SCHEDULER_H
#define REVIEW_SCHEDULER_H

#include "paxos.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { S1, S2, S3, PEERS };

typedef struct {
    int node;
    PaxosInt ballot;
    PaxosValue value;
} Acceptance;

typedef struct {
    PaxosAddress addresses[PEERS];
    PaxosServer nodes[PEERS];
    PaxosMessage pending[96];
    size_t count;
    Acceptance accepted[128];
    size_t accepted_count;
} Network;

static PaxosValue value(const char *text)
{
    return text == NULL ? paxos_nil() : paxos_string(paxos_text(text));
}

static void init(Network *net, const char *first, const char *second,
                 const char *third)
{
    const char *names[] = {"s1", "s2", "s3"};
    const char *initial[] = {first, second, third};
    *net = (Network){0};
    for (int i = 0; i < PEERS; ++i) {
        net->addresses[i] = paxos_text(names[i]);
    }
    for (int i = 0; i < PEERS; ++i) {
        assert(paxos_new_server(&net->nodes[i], net->addresses, PEERS, i,
                                value(initial[i])) == PAXOS_OK);
    }
}

static void finish(Network *net)
{
    for (int i = 0; i < PEERS; ++i) {
        paxos_server_free(&net->nodes[i]);
    }
}

static PaxosProposer *proposer(Network *net, int node)
{
    return &net->nodes[node].attribute.proposer;
}

static PaxosInt session(Network *net, int node)
{
    return proposer(net, node)->session_id;
}

static bool agrees(Network *net, int node, const char *text)
{
    return paxos_value_equals(net->nodes[node].attribute.agreed_value, value(text));
}

static int node_index(const Network *net, PaxosAddress address)
{
    for (int i = 0; i < PEERS; ++i) {
        if (address.length == net->addresses[i].length &&
            memcmp(address.data, net->addresses[i].data, address.length) == 0) {
            return i;
        }
    }
    assert(0 && "address outside the three-node network");
    return -1;
}

static void enqueue(Network *net, PaxosMessageList list)
{
    assert(list.count <= sizeof(net->pending) / sizeof(net->pending[0]) - net->count);
    for (size_t i = 0; i < list.count; ++i) {
        net->pending[net->count++] = list.items[i];
    }
    paxos_message_list_free(&list);
}

static void adopt(Network *net, int node, PaxosSuccessors *out)
{
    assert(out->count > 0 && !out->is_nil);
    if (out->count == 2) {
        const PaxosProposer *moving = &out->nodes[0].attribute.proposer;
        const PaxosProposer *waiting = &out->nodes[1].attribute.proposer;
        fprintf(stderr, "advance to %s with %lld successes, %lld replies and %zu queued requests\n",
                moving->phase == PAXOS_PHASE_ACCEPT ? "Accept" : "Decide",
                (long long)waiting->success_count, (long long)waiting->response_count,
                out->nodes[0].response.count);
    } else if (out->nodes[0].response.count == PEERS &&
               net->nodes[node].attribute.proposer.phase != out->nodes[0].attribute.proposer.phase &&
               (out->nodes[0].attribute.proposer.phase == PAXOS_PHASE_ACCEPT ||
                out->nodes[0].attribute.proposer.phase == PAXOS_PHASE_DECIDE)) {
        fprintf(stderr, "advance to %s on the third reply with %zu queued requests\n",
                out->nodes[0].attribute.proposer.phase == PAXOS_PHASE_ACCEPT ? "Accept" : "Decide",
                out->nodes[0].response.count);
    }
    PaxosMessageList messages = paxos_handler_response(&out->nodes[0]);
    paxos_server_free(&net->nodes[node]);
    net->nodes[node] = out->nodes[0];
    out->nodes[0] = (PaxosServer){0};
    paxos_successors_free(out);
    enqueue(net, messages);
}

static PaxosInt fire(Network *net, int node)
{
    PaxosSuccessors out;
    assert(paxos_next_timer(&net->nodes[node]) != NULL);
    assert(paxos_trigger_timer(&net->nodes[node], &out) == PAXOS_OK);
    adopt(net, node, &out);
    return session(net, node);
}

static PaxosInt submit(Network *net, int node, const char *text)
{
    PaxosCommand command = {PAXOS_PROPOSE_COMMAND, value(text)};
    PaxosMessageList messages;
    assert(paxos_send_command(&net->nodes[node], &command, &messages) == PAXOS_OK);
    enqueue(net, messages);
    return session(net, node);
}

static size_t locate(const Network *net, PaxosMessageKind kind, int from,
                     int to, PaxosInt round)
{
    for (size_t i = 0; i < net->count; ++i) {
        const PaxosMessage *message = &net->pending[i];
        if (message->kind == kind && message->session_id == round &&
            node_index(net, message->from) == from &&
            node_index(net, message->to) == to) {
            return i;
        }
    }
    return net->count;
}

static void drop(Network *net, PaxosMessageKind kind, int from, int to,
                 PaxosInt round)
{
    size_t index = locate(net, kind, from, to, round);
    assert(from != to && index < net->count);
    net->pending[index] = net->pending[--net->count];
}

static void deliver_at(Network *net, size_t index, bool keep)
{
    assert(index < net->count);
    PaxosMessage message = net->pending[index];
    int to = node_index(net, message.to);
    assert(!keep || node_index(net, message.from) != to);
    if (!keep) {
        net->pending[index] = net->pending[--net->count];
    }
    PaxosSuccessors out;
    assert(paxos_message_handler(&net->nodes[to], &message, &out) == PAXOS_OK);
    assert(out.count > 0);
    if (message.kind == PAXOS_ACCEPT_REQUEST) {
        PaxosMessageList list = out.nodes[0].response;
        assert(list.count == 1 && list.items[0].kind == PAXOS_ACCEPT_RESPONSE);
        if (list.items[0].data.accept_response.ok) {
            PaxosInt ballot = message.data.accept_request.n;
            PaxosValue accepted = message.data.accept_request.value;
            assert(out.nodes[0].attribute.n_a == ballot);
            assert(paxos_value_equals(out.nodes[0].attribute.v_a, accepted));
            assert(net->accepted_count < sizeof(net->accepted) / sizeof(net->accepted[0]));
            net->accepted[net->accepted_count++] = (Acceptance){to, ballot, accepted};
        }
    }
    adopt(net, to, &out);
}

static void deliver(Network *net, PaxosMessageKind kind, int from, int to,
                    PaxosInt round, bool keep)
{
    deliver_at(net, locate(net, kind, from, to, round), keep);
}

static void requests(Network *net, PaxosMessageKind kind, int from, PaxosInt round)
{
    for (int to = 0; to < PEERS; ++to) {
        deliver(net, kind, from, to, round, false);
    }
}

static void replies(Network *net, PaxosMessageKind kind, int to, PaxosInt round)
{
    for (int from = 0; from < PEERS; ++from) {
        deliver(net, kind, from, to, round, false);
    }
}

static void prepare(Network *net, int node, PaxosInt round)
{
    requests(net, PAXOS_PROPOSE_REQUEST, node, round);
    replies(net, PAXOS_PROPOSE_RESPONSE, node, round);
    assert(proposer(net, node)->phase == PAXOS_PHASE_ACCEPT);
}

static bool has_vote(const Network *net, int node, PaxosInt ballot, PaxosValue v)
{
    for (size_t i = 0; i < net->accepted_count; ++i) {
        Acceptance a = net->accepted[i];
        if (a.node == node && a.ballot == ballot && paxos_value_equals(a.value, v)) {
            return true;
        }
    }
    return false;
}

static unsigned votes(const Network *net, PaxosInt ballot, const char *text)
{
    unsigned count = 0;
    for (int i = 0; i < PEERS; ++i) {
        count += has_vote(net, i, ballot, value(text));
    }
    return count;
}

static bool chosen(const Network *net, const char *text)
{
    for (size_t i = 0; i < net->accepted_count; ++i) {
        if (votes(net, net->accepted[i].ballot, text) >= 2) {
            return true;
        }
    }
    return false;
}

static void require_no_learning(Network *net)
{
    for (int i = 0; i < PEERS; ++i) {
        assert(agrees(net, i, NULL));
    }
}

static void run_cases(int argc, char **argv, const char *const *names,
                      void (*const *cases)(void), size_t count)
{
    assert(argc == 2);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(argv[1], names[i]) == 0) {
            cases[i]();
            return;
        }
    }
    assert(0 && "unknown test");
}

#endif
