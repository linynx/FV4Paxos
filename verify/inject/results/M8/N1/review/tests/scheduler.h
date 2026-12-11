#ifndef REVIEW_SCHEDULER_H
#define REVIEW_SCHEDULER_H

#include "../../input/paxos.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { S1, S2, S3, NODE_COUNT };
enum { ADVANCE, STAY };
enum { REJECTED, OK, ANY };

typedef struct {
    int node;
    PaxosInt ballot;
    PaxosValue value;
} Acceptance;

typedef struct {
    PaxosAddress peers[NODE_COUNT];
    PaxosServer nodes[NODE_COUNT];
    PaxosMessage pending[64];
    size_t count;
    Acceptance accepts[64];
    size_t accepted_count;
} Network;

static PaxosValue value(const char *text)
{
    return paxos_string(paxos_text(text));
}

static void network_init(Network *net, PaxosValue s1, PaxosValue s2, PaxosValue s3)
{
    *net = (Network){0};
    net->peers[S1] = paxos_text("s1");
    net->peers[S2] = paxos_text("s2");
    net->peers[S3] = paxos_text("s3");
    PaxosValue initial[] = {s1, s2, s3};
    for (int i = 0; i < NODE_COUNT; ++i) {
        assert(paxos_new_server(&net->nodes[i], net->peers, NODE_COUNT, i, initial[i])
               == PAXOS_OK);
    }
}

static void network_free(Network *net)
{
    for (int i = 0; i < NODE_COUNT; ++i) {
        paxos_server_free(&net->nodes[i]);
    }
}

static bool same_address(PaxosAddress left, PaxosAddress right)
{
    return paxos_value_equals(paxos_address_value(left), paxos_address_value(right));
}

static int address_index(const Network *net, PaxosAddress address)
{
    for (int i = 0; i < NODE_COUNT; ++i) {
        if (same_address(net->peers[i], address)) {
            return i;
        }
    }
    assert(false);
    return -1;
}

static bool reply_ok(PaxosMessage message)
{
    if (message.kind == PAXOS_PROPOSE_RESPONSE) {
        return message.data.propose_response.ok;
    }
    assert(message.kind == PAXOS_ACCEPT_RESPONSE);
    return message.data.accept_response.ok;
}

static size_t find(const Network *net, PaxosMessageKind kind, int from, int to, int ok)
{
    for (size_t i = 0; i < net->count; ++i) {
        PaxosMessage message = net->pending[i];
        if (message.kind == kind && same_address(message.from, net->peers[from]) &&
            same_address(message.to, net->peers[to]) &&
            (ok == ANY || reply_ok(message) == ok)) {
            return i;
        }
    }
    fprintf(stderr, "Missing message kind=%d from=s%d to=s%d ok=%d\n",
            kind, from + 1, to + 1, ok);
    assert(false);
    return 0;
}

static void enqueue(Network *net, PaxosMessageList list)
{
    assert(list.count <= sizeof(net->pending) / sizeof(net->pending[0]) - net->count);
    for (size_t i = 0; i < list.count; ++i) {
        net->pending[net->count++] = list.items[i];
    }
    paxos_message_list_free(&list);
}

static void remove_pending(Network *net, size_t index)
{
    assert(index < net->count);
    --net->count;
    for (size_t i = index; i < net->count; ++i) {
        net->pending[i] = net->pending[i + 1];
    }
}

static void install(Network *net, int node, PaxosSuccessors *next, size_t choice)
{
    assert(choice < next->count && next->count <= 2);
    paxos_server_free(&net->nodes[node]);
    net->nodes[node] = next->nodes[choice];
    next->nodes[choice] = (PaxosServer){0};
    paxos_successors_free(next);
    enqueue(net, paxos_handler_response(&net->nodes[node]));
}

static PaxosMessage deliver_index(Network *net, size_t index, bool keep, size_t choice)
{
    assert(index < net->count);
    PaxosMessage message = net->pending[index];
    int to = address_index(net, message.to);
    if (keep) {
        assert(!same_address(message.from, message.to));
    } else {
        remove_pending(net, index);
    }
    PaxosSuccessors next;
    assert(paxos_message_handler(&net->nodes[to], &message, &next) == PAXOS_OK);
    assert(choice < next.count);
    PaxosMessageList outbox = next.nodes[choice].response;
    if (message.kind == PAXOS_ACCEPT_REQUEST) {
        assert(outbox.count == 1 && outbox.items[0].kind == PAXOS_ACCEPT_RESPONSE);
        if (reply_ok(outbox.items[0])) {
            assert(net->accepted_count < sizeof(net->accepts) / sizeof(net->accepts[0]));
            net->accepts[net->accepted_count++] = (Acceptance){
                to, message.data.accept_request.n, message.data.accept_request.value
            };
        }
    }
    install(net, to, &next, choice);
    return message;
}

static PaxosMessage deliver(Network *net, PaxosMessageKind kind, int from, int to)
{
    return deliver_index(net, find(net, kind, from, to, ANY), false, ADVANCE);
}

static void drop(Network *net, PaxosMessageKind kind, int from, int to)
{
    assert(from != to);
    remove_pending(net, find(net, kind, from, to, ANY));
}

static void drain(Network *net)
{
    for (size_t steps = 0; net->count != 0; ++steps) {
        assert(steps < 64);
        deliver_index(net, 0, false, ADVANCE);
    }
}

static void timer(Network *net, int node)
{
    PaxosSuccessors next;
    assert(paxos_next_timer(&net->nodes[node]) != NULL);
    assert(paxos_trigger_timer(&net->nodes[node], &next) == PAXOS_OK);
    assert(next.count == 1 && !next.is_nil);
    install(net, node, &next, ADVANCE);
}

static void submit(Network *net, int node, PaxosValue proposed)
{
    PaxosCommand command = {PAXOS_PROPOSE_COMMAND, proposed};
    PaxosMessageList outbox;
    assert(paxos_send_command(&net->nodes[node], &command, &outbox) == PAXOS_OK);
    enqueue(net, outbox);
}

static size_t pending_kind(const Network *net, PaxosMessageKind kind)
{
    size_t count = 0;
    for (size_t i = 0; i < net->count; ++i) {
        count += net->pending[i].kind == kind;
    }
    return count;
}

static bool chosen(const Network *net, PaxosInt ballot, PaxosValue proposed)
{
    bool voters[NODE_COUNT] = {false};
    for (size_t i = 0; i < net->accepted_count; ++i) {
        Acceptance accepted = net->accepts[i];
        if (accepted.ballot == ballot && paxos_value_equals(accepted.value, proposed)) {
            voters[accepted.node] = true;
        }
    }
    return voters[S1] + voters[S2] + voters[S3] >= 2;
}

static void expect_learned(const Network *net, int node, PaxosValue expected)
{
    assert(paxos_value_equals(net->nodes[node].attribute.agreed_value, expected));
}

static void expect_no_learning(const Network *net)
{
    for (int i = 0; i < NODE_COUNT; ++i) {
        expect_learned(net, i, paxos_nil());
    }
}

#endif
