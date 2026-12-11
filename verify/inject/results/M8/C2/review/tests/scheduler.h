#ifndef REVIEW_SCHEDULER_H
#define REVIEW_SCHEDULER_H

#include "paxos.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { S1, S2, S3, NODE_COUNT, CAPACITY = 96 };

typedef struct {
    PaxosInt ballot;
    PaxosValue value;
    unsigned voters;
} Accepted;

typedef struct {
    PaxosAddress peers[NODE_COUNT];
    PaxosServer nodes[NODE_COUNT];
    PaxosMessage pending[CAPACITY];
    size_t pending_count;
    Accepted history[CAPACITY];
    size_t history_count;
} Scheduler;

static PaxosValue v1(void) { return paxos_string(paxos_text("v1")); }
static PaxosValue v2(void) { return paxos_string(paxos_text("v2")); }
static bool eq(PaxosValue a, PaxosValue b) { return paxos_value_equals(a, b); }

static void init(Scheduler *s, PaxosValue a, PaxosValue b, PaxosValue c)
{
    *s = (Scheduler){0};
    s->peers[S1] = paxos_text("s1");
    s->peers[S2] = paxos_text("s2");
    s->peers[S3] = paxos_text("s3");
    const PaxosValue initial[] = {a, b, c};
    for (int i = 0; i < NODE_COUNT; ++i) {
        assert(paxos_new_server(&s->nodes[i], s->peers, NODE_COUNT, i,
                                initial[i]) == PAXOS_OK);
    }
}

static void finish(Scheduler *s)
{
    assert(s->pending_count == 0);
    for (int i = 0; i < NODE_COUNT; ++i) {
        paxos_server_free(&s->nodes[i]);
    }
}

static int address_index(const Scheduler *s, PaxosAddress a)
{
    for (int i = 0; i < NODE_COUNT; ++i) {
        if (a.length == s->peers[i].length &&
            memcmp(a.data, s->peers[i].data, a.length) == 0) {
            return i;
        }
    }
    assert(!"message address must be a peer");
    return -1;
}

static void enqueue(Scheduler *s, int sender, PaxosMessageList list)
{
    for (size_t i = 0; i < list.count; ++i) {
        assert(s->pending_count < CAPACITY);
        assert(address_index(s, list.items[i].from) == sender);
        s->pending[s->pending_count++] = list.items[i];
    }
    paxos_message_list_free(&list);
}

static void select_successor(Scheduler *s, int node, PaxosSuccessors *out,
                             bool stay)
{
    assert(out->count == 1 || out->count == 2);
    const size_t pick = stay && out->count == 2 ? 1 : 0;
    if (out->count == 2) {
        assert(out->nodes[0].attribute.proposer.responses !=
               out->nodes[1].attribute.proposer.responses);
    }
    paxos_server_free(&s->nodes[node]);
    s->nodes[node] = out->nodes[pick];
    out->nodes[pick] = (PaxosServer){0};
    paxos_successors_free(out);
    enqueue(s, node, paxos_handler_response(&s->nodes[node]));
}

static void timer(Scheduler *s, int node)
{
    PaxosSuccessors out;
    assert(paxos_trigger_timer(&s->nodes[node], &out) == PAXOS_OK);
    assert(out.count == 1 && !out.is_nil);
    select_successor(s, node, &out, false);
}

static void command(Scheduler *s, int node, PaxosValue value)
{
    PaxosMessageList list;
    const PaxosCommand cmd = {PAXOS_PROPOSE_COMMAND, value};
    assert(paxos_send_command(&s->nodes[node], &cmd, &list) == PAXOS_OK);
    enqueue(s, node, list);
}

static size_t find(const Scheduler *s, PaxosMessageKind kind, int from, int to)
{
    for (size_t i = 0; i < s->pending_count; ++i) {
        PaxosMessage msg = s->pending[i];
        if (msg.kind == kind && address_index(s, msg.from) == from &&
            address_index(s, msg.to) == to) {
            return i;
        }
    }
    assert(!"expected message is missing");
    return 0;
}

static PaxosMessage remove_message(Scheduler *s, size_t i)
{
    assert(i < s->pending_count);
    const PaxosMessage msg = s->pending[i];
    --s->pending_count;
    memmove(&s->pending[i], &s->pending[i + 1],
            (s->pending_count - i) * sizeof(msg));
    return msg;
}

static void drop(Scheduler *s, PaxosMessageKind kind, int from, int to)
{
    assert(from != to);
    (void)remove_message(s, find(s, kind, from, to));
}

static unsigned voters(const Scheduler *s, PaxosInt ballot, PaxosValue value)
{
    for (size_t i = 0; i < s->history_count; ++i) {
        if (s->history[i].ballot == ballot && eq(s->history[i].value, value)) {
            return s->history[i].voters;
        }
    }
    return 0;
}

static bool majority(unsigned mask)
{
    return mask != 0 && (mask & (mask - 1)) != 0;
}

static void record_accept(Scheduler *s, PaxosMessage msg, int to)
{
    size_t i;
    for (i = 0; i < s->history_count; ++i) {
        if (s->history[i].ballot == msg.data.accept_request.n &&
            eq(s->history[i].value, msg.data.accept_request.value)) {
            break;
        }
    }
    if (i == s->history_count) {
        assert(i < CAPACITY);
        s->history[s->history_count++] = (Accepted){
            .ballot = msg.data.accept_request.n,
            .value = msg.data.accept_request.value
        };
    }
    s->history[i].voters |= 1u << to;
}

static void deliver_at(Scheduler *s, size_t i, bool keep, bool stay)
{
    const PaxosMessage msg = keep ? s->pending[i] : remove_message(s, i);
    const int to = address_index(s, msg.to);
    assert(!keep || address_index(s, msg.from) != to);
    PaxosSuccessors out;
    assert(paxos_message_handler(&s->nodes[to], &msg, &out) == PAXOS_OK);
    if (msg.kind == PAXOS_ACCEPT_REQUEST) {
        assert(out.count == 1);
        assert(out.nodes[0].response.count == 1);
        const PaxosMessage reply = out.nodes[0].response.items[0];
        assert(reply.kind == PAXOS_ACCEPT_RESPONSE);
        if (reply.data.accept_response.ok) {
            record_accept(s, msg, to);
        }
    }
    select_successor(s, to, &out, stay);
}

static void deliver(Scheduler *s, PaxosMessageKind kind, int from, int to,
                    bool keep, bool stay)
{
    deliver_at(s, find(s, kind, from, to), keep, stay);
}

static void send(Scheduler *s, PaxosMessageKind kind, int from, int to)
{
    deliver(s, kind, from, to, false, false);
}

static void drain(Scheduler *s)
{
    /* This limit also catches unintended message-generation loops in a check. */
    for (int i = 0; s->pending_count != 0; ++i) {
        assert(i < CAPACITY);
        deliver_at(s, 0, false, false);
    }
}

static void unlearned(const Scheduler *s)
{
    for (int i = 0; i < NODE_COUNT; ++i) {
        assert(eq(s->nodes[i].attribute.agreed_value, paxos_nil()));
    }
}

#endif
