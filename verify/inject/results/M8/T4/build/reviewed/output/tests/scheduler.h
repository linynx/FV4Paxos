#ifndef REVIEW_SCHEDULER_H
#define REVIEW_SCHEDULER_H

#include "../../input/paxos.h"
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

enum { S1, S2, S3, NODES, POOL_LIMIT = 48, ACCEPT_LOG_LIMIT = 32 };
typedef struct {
    PaxosInt ballot;
    PaxosValue value;
    unsigned voters;
} Acceptance;

typedef struct {
    PaxosAddress peers[NODES];
    PaxosServer nodes[NODES];
    PaxosValue values[2];
    PaxosMessage pool[POOL_LIMIT];
    size_t pending;
    Acceptance accepted[ACCEPT_LOG_LIMIT];
    size_t acceptance_count;
} Network;

static void init(Network *net, unsigned v1, unsigned v2)
{
    *net = (Network){0};
    net->values[0] = paxos_string(paxos_text("v1"));
    net->values[1] = paxos_string(paxos_text("v2"));
    net->peers[S1] = paxos_text("s1");
    net->peers[S2] = paxos_text("s2");
    net->peers[S3] = paxos_text("s3");
    assert(!(v1 & v2));
    for (unsigned i = 0; i < NODES; ++i) {
        unsigned mask = 1u << i;
        PaxosValue value = paxos_nil();
        if (v1 & mask) {
            value = net->values[0];
        }
        if (v2 & mask) {
            value = net->values[1];
        }
        assert(paxos_new_server(&net->nodes[i], net->peers, NODES, i, value) == PAXOS_OK);
    }
}

static void destroy(Network *net)
{
    assert(net->pending == 0);
    for (unsigned i = 0; i < NODES; ++i) {
        paxos_server_free(&net->nodes[i]);
    }
}

static unsigned index_of(const Network *net, PaxosAddress address)
{
    for (unsigned i = 0; i < NODES; ++i) {
        if (paxos_value_equals(paxos_address_value(address),
                               paxos_address_value(net->peers[i]))) {
            return i;
        }
    }
    assert(!"unrecognized address");
    return NODES;
}

static void enqueue(Network *net, PaxosMessageList list)
{
    assert(net->pending + list.count <= POOL_LIMIT);
    for (size_t i = 0; i < list.count; ++i) {
        net->pool[net->pending++] = list.items[i];
    }
    paxos_message_list_free(&list);
}

static void install(Network *net, unsigned node, PaxosSuccessors *out, size_t branch)
{
    assert(out->count <= 2 && branch < out->count && !out->is_nil);
    PaxosServer chosen = out->nodes[branch];
    out->nodes[branch] = (PaxosServer){0};
    paxos_successors_free(out);
    paxos_server_free(&net->nodes[node]);
    net->nodes[node] = chosen;
    enqueue(net, paxos_handler_response(&net->nodes[node]));
}

static void timer(Network *net, unsigned node)
{
    PaxosSuccessors out;
    assert(paxos_trigger_timer(&net->nodes[node], &out) == PAXOS_OK);
    install(net, node, &out, 0);
}

static void command(Network *net, unsigned node, unsigned value)
{
    PaxosCommand cmd = {PAXOS_PROPOSE_COMMAND, net->values[value]};
    PaxosMessageList out;
    assert(paxos_send_command(&net->nodes[node], &cmd, &out) == PAXOS_OK);
    enqueue(net, out);
}

static void tally(Network *net, unsigned node, const PaxosMessage *msg)
{
    PaxosInt ballot = msg->data.accept_request.n;
    PaxosValue value = msg->data.accept_request.value;
    size_t i = 0;
    while (i < net->acceptance_count) {
        if (net->accepted[i].ballot == ballot &&
            paxos_value_equals(net->accepted[i].value, value)) {
            break;
        }
        ++i;
    }
    if (i == net->acceptance_count) {
        assert(i < ACCEPT_LOG_LIMIT);
        net->accepted[i] = (Acceptance){ballot, value, 0};
        ++net->acceptance_count;
    }
    net->accepted[i].voters |= 1u << node;
}

static bool majority(unsigned voters)
{
    return voters != 0 && (voters & (voters - 1)) != 0;
}

static bool chosen_at(const Network *net, PaxosInt ballot, unsigned value)
{
    for (size_t i = 0; i < net->acceptance_count; ++i) {
        if (net->accepted[i].ballot == ballot &&
            paxos_value_equals(net->accepted[i].value, net->values[value])) {
            return majority(net->accepted[i].voters);
        }
    }
    return false;
}

static bool chosen_value(const Network *net, unsigned value)
{
    for (size_t i = 0; i < net->acceptance_count; ++i) {
        if (paxos_value_equals(net->accepted[i].value, net->values[value]) &&
            majority(net->accepted[i].voters)) {
            return true;
        }
    }
    return false;
}

static bool learned(const Network *net, unsigned node, unsigned value)
{
    return paxos_value_equals(net->nodes[node].attribute.agreed_value,
                              net->values[value]);
}

static void none_learned(const Network *net)
{
    for (unsigned i = 0; i < NODES; ++i) {
        assert(net->nodes[i].attribute.agreed_value.kind == PAXOS_VALUE_NIL);
    }
}

static PaxosMessage remove_message(Network *net, size_t i)
{
    assert(i < net->pending);
    PaxosMessage msg = net->pool[i];
    --net->pending;
    memmove(net->pool + i, net->pool + i + 1,
            (net->pending - i) * sizeof(net->pool[0]));
    return msg;
}

static PaxosMessage deliver_at(Network *net, size_t i, bool keep, size_t branch)
{
    assert(i < net->pending);
    PaxosMessage msg = net->pool[i];
    unsigned to = index_of(net, msg.to);
    assert(!keep || index_of(net, msg.from) != to);
    if (!keep) {
        remove_message(net, i);
    }
    PaxosSuccessors out;
    assert(paxos_message_handler(&net->nodes[to], &msg, &out) == PAXOS_OK);
    assert(branch < out.count);
    if (msg.kind == PAXOS_ACCEPT_REQUEST) {
        assert(out.nodes[branch].response.count == 1);
        const PaxosMessage *reply = out.nodes[branch].response.items;
        assert(reply->kind == PAXOS_ACCEPT_RESPONSE);
        if (reply->data.accept_response.ok) {
            const PaxosServerAttribute *attr = &out.nodes[branch].attribute;
            assert(attr->n_a == msg.data.accept_request.n);
            assert(paxos_value_equals(attr->v_a, msg.data.accept_request.value));
            tally(net, to, &msg);
        }
    }
    install(net, to, &out, branch);
    return msg;
}

static size_t find(const Network *net, PaxosMessageKind kind,
                   unsigned from, unsigned to, PaxosInt session, bool last)
{
    size_t found = net->pending;
    for (size_t i = 0; i < net->pending; ++i) {
        const PaxosMessage *msg = &net->pool[i];
        if (msg->kind == kind && msg->session_id == session &&
            index_of(net, msg->from) == from && index_of(net, msg->to) == to) {
            found = i;
            if (!last) {
                break;
            }
        }
    }
    assert(found < net->pending);
    return found;
}

static PaxosMessage deliver(Network *net, PaxosMessageKind kind,
                            unsigned from, unsigned to, PaxosInt session)
{
    return deliver_at(net, find(net, kind, from, to, session, false), false, 0);
}

static void drop(Network *net, PaxosMessageKind kind,
                 unsigned from, unsigned to, PaxosInt session)
{
    assert(from != to);
    remove_message(net, find(net, kind, from, to, session, false));
}

static void drain(Network *net)
{
    unsigned budget = 128;
    while (net->pending) {
        assert(budget-- > 0);
        deliver_at(net, 0, false, 0);
    }
}

static void prepare_pair(Network *net, unsigned proposer, unsigned peer, PaxosInt session)
{
    deliver(net, PAXOS_PROPOSE_REQUEST, proposer, proposer, session);
    deliver(net, PAXOS_PROPOSE_REQUEST, proposer, peer, session);
    deliver(net, PAXOS_PROPOSE_RESPONSE, proposer, proposer, session);
    deliver(net, PAXOS_PROPOSE_RESPONSE, peer, proposer, session);
    assert(net->nodes[proposer].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
}

static void accept_pair(Network *net, unsigned proposer, unsigned peer, PaxosInt session)
{
    deliver(net, PAXOS_ACCEPT_REQUEST, proposer, proposer, session);
    deliver(net, PAXOS_ACCEPT_REQUEST, proposer, peer, session);
    deliver(net, PAXOS_ACCEPT_RESPONSE, proposer, proposer, session);
    deliver(net, PAXOS_ACCEPT_RESPONSE, peer, proposer, session);
    assert(net->nodes[proposer].attribute.proposer.phase == PAXOS_PHASE_DECIDE);
}

typedef struct {
    const char *name;
    void (*run)(void);
} Check;

static int run_check(int argc, char **argv, const Check *checks, size_t count)
{
    if (argc == 2) {
        for (size_t i = 0; i < count; ++i) {
            if (strcmp(argv[1], checks[i].name) == 0) {
                checks[i].run();
                return 0;
            }
        }
    }
    fputs("select one named check\n", stderr);
    return 2;
}

#define RUN_CHECK(argc, argv, checks) \
    run_check((argc), (argv), (checks), sizeof(checks) / sizeof((checks)[0]))

#endif
