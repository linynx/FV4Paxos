#ifndef REVIEW_SCHEDULER_H
#define REVIEW_SCHEDULER_H

#include "paxos.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { S1, S2, S3, NODE_COUNT };
enum { ADVANCE, WAIT };

typedef struct {
    PaxosInt ballot;
    PaxosValue value;
    unsigned voters;
} Accepted;

typedef struct {
    PaxosAddress peers[NODE_COUNT];
    PaxosServer nodes[NODE_COUNT];
    PaxosMessage pending[96];
    size_t pending_count;
    Accepted history[32];
    size_t history_count;
    size_t decide_messages;
    size_t learn_deliveries;
    bool broadcasts_certified;
    bool learns_certified;
    bool values_valid;
    unsigned proposed;
} World;

static inline PaxosValue value(const char *text)
{
    return paxos_string(paxos_text(text));
}

static inline unsigned value_bit(PaxosValue candidate)
{
    if (paxos_value_equals(candidate, value("v1"))) {
        return 1u;
    }
    if (paxos_value_equals(candidate, value("v2"))) {
        return 2u;
    }
    return 0u;
}

static inline void init(World *w, PaxosValue first, PaxosValue second)
{
    *w = (World){.broadcasts_certified = true, .learns_certified = true,
                 .values_valid = true, .proposed = value_bit(first) | value_bit(second)};
    w->peers[S1] = paxos_text("s1");
    w->peers[S2] = paxos_text("s2");
    w->peers[S3] = paxos_text("s3");
    PaxosValue initial[NODE_COUNT] = {first, second, paxos_nil()};
    for (int i = 0; i < NODE_COUNT; ++i) {
        assert(paxos_new_server(&w->nodes[i], w->peers, NODE_COUNT, i, initial[i]) == PAXOS_OK);
    }
}

static inline void destroy(World *w)
{
    for (int i = 0; i < NODE_COUNT; ++i) {
        paxos_server_free(&w->nodes[i]);
    }
}

static inline bool majority(unsigned voters)
{
    return voters != 0 && (voters & (voters - 1u)) != 0;
}

static inline bool chosen(const World *w, PaxosInt ballot, PaxosValue accepted)
{
    for (size_t i = 0; i < w->history_count; ++i) {
        const Accepted *entry = &w->history[i];
        if (entry->ballot == ballot && paxos_value_equals(entry->value, accepted)) {
            return majority(entry->voters);
        }
    }
    return false;
}

static inline bool chosen_value(const World *w, PaxosValue accepted)
{
    for (size_t i = 0; i < w->history_count; ++i) {
        const Accepted *entry = &w->history[i];
        if (majority(entry->voters) && paxos_value_equals(entry->value, accepted)) {
            return true;
        }
    }
    return false;
}

static inline bool learned(const World *w, int node, PaxosValue expected)
{
    return paxos_value_equals(w->nodes[node].attribute.agreed_value, expected);
}

static inline void record_acceptance(World *w, int node, PaxosMessage request)
{
    PaxosInt ballot = request.data.accept_request.n;
    PaxosValue accepted = request.data.accept_request.value;
    w->values_valid &= (w->proposed & value_bit(accepted)) != 0;

    for (size_t i = 0; i < w->history_count; ++i) {
        Accepted *entry = &w->history[i];
        if (entry->ballot == ballot && paxos_value_equals(entry->value, accepted)) {
            entry->voters |= 1u << node;
            return;
        }
    }

    assert(w->history_count < sizeof(w->history) / sizeof(w->history[0]));
    w->history[w->history_count++] = (Accepted){ballot, accepted, 1u << node};
}

static inline void publish(World *w, int node, PaxosMessageList list)
{
    for (size_t i = 0; i < list.count; ++i) {
        PaxosMessage message = list.items[i];
        if (message.kind == PAXOS_DECIDE_REQUEST) {
            PaxosInt ballot = w->nodes[node].attribute.proposer.n;
            w->broadcasts_certified &= chosen(w, ballot,
                                              message.data.decide_request.value);
            ++w->decide_messages;
        }
        assert(w->pending_count < sizeof(w->pending) / sizeof(w->pending[0]));
        w->pending[w->pending_count++] = message;
    }
    paxos_message_list_free(&list);
}

static inline void install(World *w, int node, PaxosSuccessors *out, size_t branch)
{
    assert(branch < out->count);
    if (out->count == 2) {
        assert(out->nodes[0].attribute.proposer.responses != out->nodes[1].attribute.proposer.responses);
        assert(out->nodes[1].response.count == 0);
    }
    assert(out->nodes[branch].attribute.proposer.responses != w->nodes[node].attribute.proposer.responses);
    PaxosServer selected = out->nodes[branch];
    out->nodes[branch] = (PaxosServer){0};
    paxos_successors_free(out);
    paxos_server_free(&w->nodes[node]);
    w->nodes[node] = selected;
    publish(w, node, paxos_handler_response(&w->nodes[node]));
}

static inline PaxosInt fire(World *w, int node)
{
    PaxosSuccessors successors;
    const PaxosTimeoutTimer *timer = paxos_next_timer(&w->nodes[node]);
    assert(timer != NULL);
    assert(paxos_timer_remaining_time(timer) == 0);
    assert(paxos_trigger_timer(&w->nodes[node], &successors) == PAXOS_OK);
    assert(successors.count == 1 && !successors.is_nil);
    install(w, node, &successors, ADVANCE);
    return w->nodes[node].attribute.proposer.session_id;
}

static inline PaxosInt submit(World *w, int node, PaxosValue proposed)
{
    PaxosCommand command = {PAXOS_PROPOSE_COMMAND, proposed};
    PaxosMessageList list;
    w->proposed |= value_bit(proposed);
    assert(paxos_send_command(&w->nodes[node], &command, &list) == PAXOS_OK);
    publish(w, node, list);
    return w->nodes[node].attribute.proposer.session_id;
}

static inline bool address_is(PaxosAddress a, PaxosAddress b)
{
    return paxos_value_equals(paxos_address_value(a), paxos_address_value(b));
}

static inline size_t find(const World *w, PaxosMessageKind kind, int from, int to, PaxosInt session)
{
    for (size_t i = 0; i < w->pending_count; ++i) {
        const PaxosMessage *m = &w->pending[i];
        if (m->kind == kind && m->session_id == session &&
            address_is(m->from, w->peers[from]) && address_is(m->to, w->peers[to])) {
            return i;
        }
    }
    assert(!"expected message is missing from the pool");
    return 0;
}

static inline PaxosMessage peek(const World *w, PaxosMessageKind kind, int from, int to, PaxosInt session)
{
    return w->pending[find(w, kind, from, to, session)];
}

static inline void remove_pending(World *w, size_t index)
{
    assert(index < w->pending_count);
    --w->pending_count;
    w->pending[index] = w->pending[w->pending_count];
}

static inline void drop(World *w, PaxosMessageKind kind, int from, int to, PaxosInt session)
{
    assert(from != to);
    remove_pending(w, find(w, kind, from, to, session));
}

static inline size_t deliver_index(World *w, size_t index, bool keep, size_t branch)
{
    assert(index < w->pending_count);
    PaxosMessage message = w->pending[index];
    assert(!keep || !address_is(message.from, message.to));
    int to = 0;
    while (to < NODE_COUNT && !address_is(message.to, w->peers[to])) {
        ++to;
    }
    assert(to < NODE_COUNT);
    if (!keep) {
        remove_pending(w, index);
    }

    PaxosSuccessors out;
    assert(paxos_message_handler(&w->nodes[to], &message, &out) == PAXOS_OK);
    assert(branch < out.count && out.count <= 2);
    const PaxosServer *next = &out.nodes[branch];

    if (message.kind == PAXOS_ACCEPT_REQUEST) {
        assert(next->response.count == 1);
        const PaxosMessage *reply = &next->response.items[0];
        assert(reply->kind == PAXOS_ACCEPT_RESPONSE);
        if (reply->data.accept_response.ok) {
            assert(next->attribute.n_a == message.data.accept_request.n);
            assert(paxos_value_equals(next->attribute.v_a, message.data.accept_request.value));
            record_acceptance(w, to, message);
        }
    }
    if (message.kind == PAXOS_DECIDE_REQUEST) {
        PaxosValue decided = next->attribute.agreed_value;
        assert(paxos_value_equals(decided, message.data.decide_request.value));
        w->values_valid &= (w->proposed & value_bit(decided)) != 0;
        w->learns_certified &= chosen_value(w, decided);
        ++w->learn_deliveries;
    }

    size_t count = out.count;
    install(w, to, &out, branch);
    return count;
}

static inline size_t deliver(World *w, PaxosMessageKind kind, int from, int to, PaxosInt session)
{
    return deliver_index(w, find(w, kind, from, to, session), false, ADVANCE);
}

static inline size_t duplicate(World *w, PaxosMessageKind kind, int from, int to, PaxosInt session)
{
    return deliver_index(w, find(w, kind, from, to, session), true, ADVANCE);
}

static inline void to_all(World *w, PaxosMessageKind kind, int proposer, PaxosInt session)
{
    for (int peer = 0; peer < NODE_COUNT; ++peer) {
        deliver(w, kind, proposer, peer, session);
    }
}

static inline void from_all(World *w, PaxosMessageKind kind, int proposer, PaxosInt session)
{
    for (int peer = 0; peer < NODE_COUNT; ++peer) {
        deliver(w, kind, peer, proposer, session);
    }
}

static inline void prepare_pair(World *w, int proposer, PaxosInt session, int first, int second)
{
    deliver(w, PAXOS_PROPOSE_REQUEST, proposer, first, session);
    deliver(w, PAXOS_PROPOSE_REQUEST, proposer, second, session);
    deliver(w, PAXOS_PROPOSE_RESPONSE, first, proposer, session);
    deliver(w, PAXOS_PROPOSE_RESPONSE, second, proposer, session);
    assert(w->nodes[proposer].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
}

static inline void accept_pair(World *w, int proposer, PaxosInt session, int first, int second)
{
    deliver(w, PAXOS_ACCEPT_REQUEST, proposer, first, session);
    deliver(w, PAXOS_ACCEPT_REQUEST, proposer, second, session);
    deliver(w, PAXOS_ACCEPT_RESPONSE, first, proposer, session);
    deliver(w, PAXOS_ACCEPT_RESPONSE, second, proposer, session);
    assert(w->nodes[proposer].attribute.proposer.phase == PAXOS_PHASE_DECIDE);
}

static inline void drain(World *w)
{
    for (size_t steps = 0; w->pending_count != 0; ++steps) {
        assert(steps < 96);
        deliver_index(w, 0, false, ADVANCE);
    }
}

#endif
