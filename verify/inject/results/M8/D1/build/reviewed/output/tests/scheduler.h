#ifndef REVIEW_SCHEDULER_H
#define REVIEW_SCHEDULER_H

#include "../../input/paxos.h"

#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

enum { S1, S2, S3, NODE_COUNT, LIMIT = 512 };
enum { ANY = -1, ADVANCE = 0, WAIT = 1 };

typedef struct {
    PaxosInt ballot;
    PaxosValue value;
    unsigned voters;
} Vote;

typedef struct {
    PaxosServer node[NODE_COUNT];
    PaxosAddress peers[NODE_COUNT];
    PaxosMessage pending[LIMIT];
    size_t count;
    Vote votes[LIMIT];
    size_t vote_count;
    unsigned proposed;
    unsigned accepts, learns, broadcasts, branches;
    unsigned uncertified_broadcasts, uncertified_learns, invalid_values;
} Scheduler;

static PaxosValue value(unsigned id)
{
    assert(id <= 2);
    return id ? paxos_string(paxos_text(id == 1 ? "v1" : "v2")) : paxos_nil();
}

static unsigned value_id(PaxosValue v)
{
    if (paxos_value_equals(v, value(1))) return 1;
    if (paxos_value_equals(v, value(2))) return 2;
    return 0;
}

static bool same_address(PaxosAddress a, PaxosAddress b)
{
    return paxos_value_equals(paxos_address_value(a), paxos_address_value(b));
}

static int node_id(const Scheduler *s, PaxosAddress address)
{
    for (int i = 0; i < NODE_COUNT; ++i)
        if (same_address(s->peers[i], address)) return i;
    assert(!"bad address");
    return ANY;
}

static void init(Scheduler *s, unsigned a, unsigned b, unsigned c)
{
    const unsigned initial[] = {a, b, c};
    *s = (Scheduler){0};
    s->peers[S1] = paxos_text("s1");
    s->peers[S2] = paxos_text("s2");
    s->peers[S3] = paxos_text("s3");
    for (int i = 0; i < NODE_COUNT; ++i) {
        assert(paxos_new_server(&s->node[i], s->peers, NODE_COUNT, i,
                                value(initial[i])) == PAXOS_OK);
        if (initial[i]) s->proposed |= 1u << initial[i];
    }
}

static void finish(Scheduler *s)
{
    for (int i = 0; i < NODE_COUNT; ++i) paxos_server_free(&s->node[i]);
}

static void check_value(Scheduler *s, PaxosValue v)
{
    unsigned id = value_id(v);
    if (id == 0 || !(s->proposed & (1u << id))) ++s->invalid_values;
}

static bool majority(unsigned voters)
{
    return voters == 3u || voters == 5u || voters == 6u || voters == 7u;
}

static bool chosen(const Scheduler *s, PaxosInt ballot, PaxosValue v)
{
    for (size_t i = 0; i < s->vote_count; ++i) {
        const Vote *vote = &s->votes[i];
        if (vote->ballot == ballot && paxos_value_equals(vote->value, v))
            return majority(vote->voters);
    }
    return false;
}

static unsigned chosen_values(const Scheduler *s)
{
    unsigned result = 0;
    for (size_t i = 0; i < s->vote_count; ++i)
        if (majority(s->votes[i].voters))
            result |= 1u << value_id(s->votes[i].value);
    return result;
}

static void record_vote(Scheduler *s, int who, const PaxosMessage *request)
{
    PaxosInt ballot = request->data.accept_request.n;
    PaxosValue v = request->data.accept_request.value;
    ++s->accepts;
    check_value(s, v);
    size_t i = 0;
    while (i < s->vote_count &&
           (s->votes[i].ballot != ballot || !paxos_value_equals(s->votes[i].value, v)))
        ++i;
    if (i == s->vote_count) {
        assert(i < LIMIT);
        s->votes[i] = (Vote){.ballot = ballot, .value = v};
        ++s->vote_count;
    }
    s->votes[i].voters |= 1u << who;
}

static void publish(Scheduler *s, int from, PaxosMessageList list)
{
    for (size_t i = 0; i < list.count; ++i) {
        PaxosMessage message = list.items[i];
        assert(s->count < LIMIT && node_id(s, message.from) == from);
        if (message.kind == PAXOS_DECIDE_REQUEST) {
            ++s->broadcasts;
            if (!chosen(s, s->node[from].attribute.proposer.n,
                        message.data.decide_request.value))
                ++s->uncertified_broadcasts;
        }
        s->pending[s->count++] = message;
    }
    paxos_message_list_free(&list);
}

static void timer(Scheduler *s, int who)
{
    PaxosSuccessors out;
    assert(paxos_next_timer(&s->node[who]));
    assert(paxos_trigger_timer(&s->node[who], &out) == PAXOS_OK);
    assert(out.count == 1 && !out.is_nil);
    paxos_server_free(&s->node[who]);
    s->node[who] = out.nodes[0];
    publish(s, who, paxos_handler_response(&s->node[who]));
}

static void command(Scheduler *s, int who, unsigned id)
{
    PaxosCommand proposal = {.kind = PAXOS_PROPOSE_COMMAND, .value = value(id)};
    PaxosMessageList list;
    if (id) s->proposed |= 1u << id;
    assert(paxos_send_command(&s->node[who], &proposal, &list) == PAXOS_OK);
    publish(s, who, list);
}

static size_t find(const Scheduler *s, PaxosMessageKind kind, int from, int to)
{
    for (size_t i = 0; i < s->count; ++i)
        if (s->pending[i].kind == kind &&
            (from == ANY || from == node_id(s, s->pending[i].from)) &&
            (to == ANY || to == node_id(s, s->pending[i].to)))
            return i;
    return s->count;
}

static void remove_pending(Scheduler *s, size_t i)
{
    assert(i < s->count);
    --s->count;
    memmove(&s->pending[i], &s->pending[i + 1], (s->count - i) * sizeof(s->pending[0]));
}

static void drop(Scheduler *s, PaxosMessageKind kind, int from, int to)
{
    size_t i = find(s, kind, from, to);
    assert(i < s->count && !same_address(s->pending[i].from, s->pending[i].to));
    remove_pending(s, i);
}

static void deliver_at(Scheduler *s, size_t i, size_t branch, bool keep)
{
    assert(i < s->count);
    PaxosMessage message = s->pending[i];
    int who = node_id(s, message.to);
    if (keep)
        assert(node_id(s, message.from) != who);
    else
        remove_pending(s, i);

    PaxosSuccessors out;
    assert(paxos_message_handler(&s->node[who], &message, &out) == PAXOS_OK);
    assert(out.count >= 1 && out.count <= 2 && branch < out.count);
    if (out.count == 2) {
        ++s->branches;
        assert(out.nodes[0].attribute.proposer.responses !=
               out.nodes[1].attribute.proposer.responses);
    }
    assert(out.nodes[branch].attribute.proposer.responses !=
           s->node[who].attribute.proposer.responses);
    paxos_server_free(&s->node[who]);
    s->node[who] = out.nodes[branch];
    out.nodes[branch] = (PaxosServer){0};
    paxos_successors_free(&out);

    PaxosMessageList list = paxos_handler_response(&s->node[who]);
    if (message.kind == PAXOS_ACCEPT_REQUEST) {
        assert(list.count == 1 && list.items[0].kind == PAXOS_ACCEPT_RESPONSE);
        if (list.items[0].data.accept_response.ok) record_vote(s, who, &message);
    }
    if (message.kind == PAXOS_DECIDE_REQUEST) {
        PaxosValue v = s->node[who].attribute.agreed_value;
        ++s->learns;
        check_value(s, v);
        if (!(chosen_values(s) & (1u << value_id(v)))) ++s->uncertified_learns;
    }
    publish(s, who, list);
}

static void deliver(Scheduler *s, PaxosMessageKind kind, int from, int to,
                    size_t branch, bool keep)
{
    deliver_at(s, find(s, kind, from, to), branch, keep);
}

static void drain(Scheduler *s)
{
    for (size_t i = 0; s->count; ++i) {
        assert(i < LIMIT);
        deliver_at(s, 0, ADVANCE, false);
    }
}

static void prepare_requests(Scheduler *s, int proposer)
{
    for (int i = 0; i < NODE_COUNT; ++i)
        deliver(s, PAXOS_PROPOSE_REQUEST, proposer, i, ADVANCE, false);
}

static void prepare_replies(Scheduler *s, int proposer)
{
    for (int i = 0; i < NODE_COUNT; ++i)
        deliver(s, PAXOS_PROPOSE_RESPONSE, i, proposer, ADVANCE, false);
}

static unsigned learned(const Scheduler *s, int who)
{
    return value_id(s->node[who].attribute.agreed_value);
}

static void assert_all_learned(const Scheduler *s, unsigned id)
{
    for (int i = 0; i < NODE_COUNT; ++i) assert(learned(s, i) == id);
}

#endif
