#include "../../input/paxos.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { S1, S2, S3, PEERS };
enum { POOL_LIMIT = 64, HISTORY_LIMIT = 64 };

typedef struct {
    PaxosInt ballot;
    PaxosValue value;
    unsigned voters;
} Acceptance;

typedef struct {
    PaxosAddress addresses[PEERS];
    PaxosServer nodes[PEERS];
    PaxosMessage pending[POOL_LIMIT];
    size_t pending_count;
    Acceptance history[HISTORY_LIMIT];
    size_t history_count;
    unsigned proposed, broadcasts, uncertified_broadcasts, uncertified_learns;
    unsigned decision_changes;
} Cluster;

static PaxosValue value(const char *text)
{
    return text ? paxos_string(paxos_text(text)) : paxos_nil();
}

static unsigned value_bit(PaxosValue v)
{
    if (paxos_value_equals(v, value("v1"))) {
        return 1;
    }
    if (paxos_value_equals(v, value("v2"))) {
        return 2;
    }
    return 0;
}

static void init(Cluster *c, const char *first, const char *second,
                 const char *third)
{
    *c = (Cluster){0};
    const char *addresses[] = {"s1", "s2", "s3"};
    const char *initial[] = {first, second, third};
    for (int i = 0; i < PEERS; ++i) {
        c->addresses[i] = paxos_text(addresses[i]);
    }
    for (int i = 0; i < PEERS; ++i) {
        c->proposed |= value_bit(value(initial[i]));
        assert(paxos_new_server(&c->nodes[i], c->addresses, PEERS, i,
                                value(initial[i])) == PAXOS_OK);
    }
}

static void cleanup(Cluster *c)
{
    for (int i = 0; i < PEERS; ++i) {
        paxos_server_free(&c->nodes[i]);
    }
}

static int index_of(const Cluster *c, PaxosAddress address)
{
    for (int i = 0; i < PEERS; ++i) {
        if (paxos_value_equals(paxos_address_value(address),
                               paxos_address_value(c->addresses[i]))) {
            return i;
        }
    }
    assert(0 && "unknown message endpoint");
    return -1;
}

static unsigned voters(const Cluster *c, PaxosInt ballot, PaxosValue v)
{
    for (size_t i = 0; i < c->history_count; ++i) {
        const Acceptance *record = &c->history[i];
        if (record->ballot == ballot && paxos_value_equals(record->value, v)) {
            return record->voters;
        }
    }
    return 0;
}

static bool majority(unsigned mask)
{
    return (mask & (mask - 1)) != 0;
}

static bool chosen(const Cluster *c, PaxosValue v)
{
    for (size_t i = 0; i < c->history_count; ++i) {
        const Acceptance *record = &c->history[i];
        if (majority(record->voters) && paxos_value_equals(record->value, v)) {
            return true;
        }
    }
    return false;
}

static void record_acceptance(Cluster *c, int node, const PaxosMessage *request)
{
    PaxosInt ballot = request->data.accept_request.n;
    PaxosValue v = request->data.accept_request.value;
    assert(c->proposed & value_bit(v));
    size_t index = 0;
    while (index < c->history_count) {
        Acceptance *record = &c->history[index];
        if (record->ballot == ballot && paxos_value_equals(record->value, v)) {
            break;
        }
        ++index;
    }
    if (index == c->history_count) {
        assert(c->history_count < HISTORY_LIMIT);
        c->history[c->history_count++] = (Acceptance){ballot, v, 0};
    }
    c->history[index].voters |= 1u << node;
}

static void enqueue(Cluster *c, PaxosMessageList *outbox)
{
    for (size_t i = 0; i < outbox->count; ++i) {
        PaxosMessage message = outbox->items[i];
        if (message.kind == PAXOS_DECIDE_REQUEST) {
            int sender = index_of(c, message.from);
            PaxosInt ballot = c->nodes[sender].attribute.proposer.n;
            ++c->broadcasts;
            if (!majority(voters(c, ballot, message.data.decide_request.value))) {
                ++c->uncertified_broadcasts;
            }
        }
        assert(c->pending_count < POOL_LIMIT);
        c->pending[c->pending_count++] = message;
    }
    paxos_message_list_free(outbox);
}

static size_t find(const Cluster *c, PaxosMessageKind kind, int from, int to,
                   PaxosInt session)
{
    for (size_t i = 0; i < c->pending_count; ++i) {
        const PaxosMessage *m = &c->pending[i];
        if (m->kind == kind && m->session_id == session &&
            index_of(c, m->from) == from && index_of(c, m->to) == to) {
            return i;
        }
    }
    assert(0 && "requested message is absent");
    return 0;
}

static PaxosMessage take(Cluster *c, size_t index, bool keep)
{
    assert(index < c->pending_count);
    PaxosMessage message = c->pending[index];
    if (!keep) {
        --c->pending_count;
        for (size_t i = index; i < c->pending_count; ++i) {
            c->pending[i] = c->pending[i + 1];
        }
    }
    return message;
}

static void drop(Cluster *c, PaxosMessageKind kind, int from, int to,
                 PaxosInt session)
{
    assert(from != to);
    (void)take(c, find(c, kind, from, to, session), false);
}

static void select_node(Cluster *c, int node, PaxosSuccessors *next, size_t pick)
{
    assert(pick < next->count);
    PaxosValue before = c->nodes[node].attribute.agreed_value;
    PaxosValue after = next->nodes[pick].attribute.agreed_value;
    if (before.kind != PAXOS_VALUE_NIL && !paxos_value_equals(before, after)) {
        ++c->decision_changes;
    }
    paxos_server_free(&c->nodes[node]);
    c->nodes[node] = next->nodes[pick];
    next->nodes[pick] = (PaxosServer){0};
    paxos_successors_free(next);
    PaxosMessageList outbox = paxos_handler_response(&c->nodes[node]);
    enqueue(c, &outbox);
}

static size_t deliver_as(Cluster *c, PaxosMessageKind kind, int from, int to,
                         PaxosInt session, bool keep, size_t pick)
{
    assert(!keep || from != to);
    PaxosMessage message = take(c, find(c, kind, from, to, session), keep);
    PaxosSuccessors next;
    assert(paxos_message_handler(&c->nodes[to], &message, &next) == PAXOS_OK);
    assert(next.count <= 2 && !next.is_nil && pick < next.count);
    size_t count = next.count;
    if (kind == PAXOS_ACCEPT_REQUEST) {
        const PaxosServer *accepted = &next.nodes[pick];
        assert(accepted->response.count == 1);
        const PaxosMessage *reply = &accepted->response.items[0];
        assert(reply->kind == PAXOS_ACCEPT_RESPONSE);
        if (reply->data.accept_response.ok) {
            assert(accepted->attribute.n_a == message.data.accept_request.n);
            assert(paxos_value_equals(accepted->attribute.v_a,
                                      message.data.accept_request.value));
            record_acceptance(c, to, &message);
        }
    }
    if (kind == PAXOS_DECIDE_REQUEST) {
        assert(c->proposed & value_bit(message.data.decide_request.value));
        assert(paxos_value_equals(next.nodes[pick].attribute.agreed_value,
                                  message.data.decide_request.value));
        if (!chosen(c, message.data.decide_request.value)) {
            ++c->uncertified_learns;
        }
    }
    select_node(c, to, &next, pick);
    return count;
}

static size_t deliver(Cluster *c, PaxosMessageKind kind, int from, int to,
                      PaxosInt session)
{
    return deliver_as(c, kind, from, to, session, false, 0);
}

static PaxosInt fire(Cluster *c, int node)
{
    PaxosSuccessors next;
    assert(paxos_next_timer(&c->nodes[node]) != NULL);
    assert(paxos_trigger_timer(&c->nodes[node], &next) == PAXOS_OK);
    assert(next.count == 1 && !next.is_nil);
    select_node(c, node, &next, 0);
    return c->nodes[node].attribute.proposer.session_id;
}

static PaxosInt submit(Cluster *c, int node, const char *text)
{
    PaxosCommand command = {PAXOS_PROPOSE_COMMAND, value(text)};
    PaxosValue before = c->nodes[node].attribute.agreed_value;
    c->proposed |= value_bit(command.value);
    PaxosMessageList outbox;
    assert(paxos_send_command(&c->nodes[node], &command, &outbox) == PAXOS_OK);
    assert(paxos_value_equals(before, c->nodes[node].attribute.agreed_value));
    enqueue(c, &outbox);
    return c->nodes[node].attribute.proposer.session_id;
}

static void requests(Cluster *c, PaxosMessageKind kind, int from, PaxosInt session)
{
    for (int to = 0; to < PEERS; ++to) {
        deliver(c, kind, from, to, session);
    }
}

static void replies(Cluster *c, PaxosMessageKind kind, int to, PaxosInt session)
{
    for (int from = 0; from < PEERS; ++from) {
        deliver(c, kind, from, to, session);
    }
}

static void prepare_all(Cluster *c, int node, PaxosInt session)
{
    requests(c, PAXOS_PROPOSE_REQUEST, node, session);
    replies(c, PAXOS_PROPOSE_RESPONSE, node, session);
    assert(c->nodes[node].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
}

static void accept_all(Cluster *c, int node, PaxosInt session)
{
    requests(c, PAXOS_ACCEPT_REQUEST, node, session);
    replies(c, PAXOS_ACCEPT_RESPONSE, node, session);
    assert(c->nodes[node].attribute.proposer.phase == PAXOS_PHASE_DECIDE);
}

static void learned(const Cluster *c, int node, const char *text)
{
    assert(paxos_value_equals(c->nodes[node].attribute.agreed_value, value(text)));
}

static void none_learned(const Cluster *c)
{
    for (int i = 0; i < PEERS; ++i) {
        learned(c, i, NULL);
    }
}

static void stale_bits(void)
{
    Cluster c;
    init(&c, "v1", "v2", NULL);
    assert(fire(&c, S1) == 1);
    assert(fire(&c, S2) == 1);
    deliver(&c, PAXOS_PROPOSE_REQUEST, S1, S1, 1);
    deliver(&c, PAXOS_PROPOSE_REQUEST, S2, S2, 1);
    deliver(&c, PAXOS_PROPOSE_REQUEST, S2, S3, 1);
    deliver(&c, PAXOS_PROPOSE_REQUEST, S1, S2, 1);
    deliver(&c, PAXOS_PROPOSE_REQUEST, S1, S3, 1);
    deliver(&c, PAXOS_PROPOSE_REQUEST, S2, S1, 1);
    replies(&c, PAXOS_PROPOSE_RESPONSE, S1, 1);
    drop(&c, PAXOS_PROPOSE_RESPONSE, S3, S2, 1);
    deliver(&c, PAXOS_PROPOSE_RESPONSE, S2, S2, 1);
    deliver(&c, PAXOS_PROPOSE_RESPONSE, S1, S2, 1);

    const PaxosProposer *p = &c.nodes[S1].attribute.proposer;
    assert(p->response_count == 3 && p->success_count == 1);
    for (int i = 0; i < PEERS; ++i) {
        assert(p->responses[i]);
    }
    for (PaxosInt session = 2; session <= 9; ++session) {
        assert(fire(&c, S1) == session && p->n == session);
        requests(&c, PAXOS_PROPOSE_REQUEST, S1, session);
        for (int from = 0; from < PEERS; ++from) {
            size_t i = find(&c, PAXOS_PROPOSE_RESPONSE, from, S1, session);
            assert(c.pending[i].data.propose_response.ok);
            deliver(&c, PAXOS_PROPOSE_RESPONSE, from, S1, session);
        }
        assert(p->phase == PAXOS_PHASE_PROPOSE);
        assert(p->response_count == 0 && p->success_count == 0);
        assert(c.pending_count == 0);
        none_learned(&c);
    }
    assert(c.history_count == 0 && c.broadcasts == 0);
    puts("8 solo retries: all 24 Prepare replies OK, none counted, nobody learned");
    cleanup(&c);
}

static void timer_preemption(void)
{
    Cluster c;
    init(&c, "v1", NULL, NULL);
    assert(fire(&c, S1) == 1);
    for (PaxosInt session = 1; session <= 8; ++session) {
        requests(&c, PAXOS_PROPOSE_REQUEST, S1, session);
        assert(fire(&c, S1) == session + 1);
        replies(&c, PAXOS_PROPOSE_RESPONSE, S1, session);
        const PaxosProposer *p = &c.nodes[S1].attribute.proposer;
        assert(p->phase == PAXOS_PHASE_PROPOSE);
        assert(p->response_count == 0 && p->success_count == 0);
        assert(c.pending_count == PEERS);
        none_learned(&c);
    }
    assert(c.history_count == 0 && c.broadcasts == 0);
    puts("8 solo rounds fully delivered: each timeout made that round's replies stale");
    cleanup(&c);
}

static void minority(void)
{
    Cluster c;
    init(&c, "v1", NULL, NULL);
    for (PaxosInt session = 1; session <= 8; ++session) {
        assert(fire(&c, S1) == session);
        drop(&c, PAXOS_PROPOSE_REQUEST, S1, S3, session);
        deliver(&c, PAXOS_PROPOSE_REQUEST, S1, S1, session);
        deliver(&c, PAXOS_PROPOSE_REQUEST, S1, S2, session);
        deliver(&c, PAXOS_PROPOSE_RESPONSE, S1, S1, session);
        deliver(&c, PAXOS_PROPOSE_RESPONSE, S2, S1, session);
        drop(&c, PAXOS_ACCEPT_REQUEST, S1, S3, session);
        deliver(&c, PAXOS_ACCEPT_REQUEST, S1, S1, session);
        deliver(&c, PAXOS_ACCEPT_REQUEST, S1, S2, session);
        deliver(&c, PAXOS_ACCEPT_RESPONSE, S1, S1, session);
        deliver(&c, PAXOS_ACCEPT_RESPONSE, S2, S1, session);
        drop(&c, PAXOS_DECIDE_REQUEST, S1, S3, session);
        deliver(&c, PAXOS_DECIDE_REQUEST, S1, S1, session);
        deliver(&c, PAXOS_DECIDE_REQUEST, S1, S2, session);
        assert(c.pending_count == 0);
        learned(&c, S1, "v1");
        learned(&c, S2, "v1");
        learned(&c, S3, NULL);
    }
    assert(c.uncertified_broadcasts == 0 && c.uncertified_learns == 0);
    puts("8 rounds with s1/s2 fully delivered: they learned v1; s3 stayed nil");
    cleanup(&c);
}

static void competing(void)
{
    Cluster c;
    init(&c, "v1", "v2", NULL);
    PaxosInt rejected_session[PEERS] = {0};
    int older = S1;
    PaxosInt older_session = fire(&c, older);
    prepare_all(&c, older, older_session);
    for (PaxosInt ballot = 2; ballot <= 9; ++ballot) {
        int newer = older == S1 ? S2 : S1;
        PaxosInt session = fire(&c, newer);
        assert(c.nodes[newer].attribute.proposer.n == ballot);
        if (rejected_session[newer] != 0) {
            replies(&c, PAXOS_ACCEPT_RESPONSE, newer, rejected_session[newer]);
        }
        prepare_all(&c, newer, session);
        requests(&c, PAXOS_ACCEPT_REQUEST, older, older_session);
        for (int from = 0; from < PEERS; ++from) {
            size_t i = find(&c, PAXOS_ACCEPT_RESPONSE, from, older, older_session);
            assert(!c.pending[i].data.accept_response.ok);
        }
        rejected_session[older] = older_session;
        older = newer;
        older_session = session;
        assert(c.history_count == 0 && c.broadcasts == 0);
        none_learned(&c);
    }
    puts("8 alternating preemptions without drops: all 24 older Accept requests rejected");
    cleanup(&c);
}

static void nil_timers(void)
{
    Cluster c;
    init(&c, NULL, NULL, NULL);
    for (int pass = 0; pass < 2; ++pass) {
        for (int node = 0; node < PEERS; ++node) {
            assert(paxos_timer_remaining_time(paxos_next_timer(&c.nodes[node])) == 0);
            assert(fire(&c, node) == 0);
            assert(c.nodes[node].attribute.proposer.phase == PAXOS_PHASE_NONE);
            assert(c.pending_count == 0);
        }
        none_learned(&c);
    }
    PaxosInt session = submit(&c, S2, "v2");
    prepare_all(&c, S2, session);
    accept_all(&c, S2, session);
    requests(&c, PAXOS_DECIDE_REQUEST, S2, session);
    for (int node = 0; node < PEERS; ++node) {
        learned(&c, node, "v2");
    }
    puts("empty pool: six enabled no-op timers; one proposal command then taught all three v2");
    cleanup(&c);
}

static void duplicate_certificate(void)
{
    Cluster c;
    init(&c, "v1", NULL, NULL);
    PaxosInt session = fire(&c, S1);
    requests(&c, PAXOS_PROPOSE_REQUEST, S1, session);
    for (int i = 0; i < 4; ++i) {
        deliver_as(&c, PAXOS_PROPOSE_RESPONSE, S2, S1, session, i < 3, 0);
    }
    const PaxosProposer *p = &c.nodes[S1].attribute.proposer;
    assert(p->phase == PAXOS_PHASE_PROPOSE && p->success_count == 1);
    deliver(&c, PAXOS_PROPOSE_RESPONSE, S1, S1, session);
    deliver(&c, PAXOS_PROPOSE_RESPONSE, S3, S1, session);
    assert(p->phase == PAXOS_PHASE_ACCEPT);
    deliver(&c, PAXOS_ACCEPT_REQUEST, S1, S2, session);
    for (int i = 0; i < 4; ++i) {
        deliver_as(&c, PAXOS_ACCEPT_RESPONSE, S2, S1, session, i < 3, 0);
    }
    assert(p->phase == PAXOS_PHASE_ACCEPT && p->success_count == 1);
    assert(!chosen(&c, value("v1")) && c.broadcasts == 0);
    deliver(&c, PAXOS_ACCEPT_REQUEST, S1, S1, session);
    assert(chosen(&c, value("v1")) && c.broadcasts == 0);
    deliver(&c, PAXOS_ACCEPT_RESPONSE, S1, S1, session);
    assert(c.broadcasts == PEERS && c.uncertified_broadcasts == 0);
    requests(&c, PAXOS_DECIDE_REQUEST, S1, session);
    assert(c.uncertified_learns == 0);
    for (int node = 0; node < PEERS; ++node) {
        learned(&c, node, "v1");
    }
    assert(c.nodes[S3].attribute.n_a == 0);
    assert(paxos_value_equals(c.nodes[S3].attribute.v_a, value("v1")));
    deliver(&c, PAXOS_ACCEPT_REQUEST, S1, S3, session);
    deliver(&c, PAXOS_ACCEPT_RESPONSE, S3, S1, session);
    assert(c.pending_count == 0);
    puts("four copies of each s2 reply counted once; two actual accepts certified all three Decide requests");
    puts("s3 learned before Accept: n_a=0, v_a=v1, agreed_value=v1");
    cleanup(&c);
}

static void same_ballot(void)
{
    Cluster c;
    init(&c, "v1", "v2", NULL);
    assert(fire(&c, S1) == 1 && fire(&c, S2) == 1);
    assert(c.nodes[S1].attribute.proposer.n == 1 && c.nodes[S2].attribute.proposer.n == 1);
    deliver(&c, PAXOS_PROPOSE_REQUEST, S1, S1, 1);
    deliver(&c, PAXOS_PROPOSE_REQUEST, S2, S2, 1);
    deliver(&c, PAXOS_PROPOSE_REQUEST, S1, S3, 1);
    deliver(&c, PAXOS_PROPOSE_REQUEST, S2, S3, 1);
    deliver(&c, PAXOS_PROPOSE_REQUEST, S1, S2, 1);
    deliver(&c, PAXOS_PROPOSE_REQUEST, S2, S1, 1);
    replies(&c, PAXOS_PROPOSE_RESPONSE, S1, 1);
    replies(&c, PAXOS_PROPOSE_RESPONSE, S2, 1);
    assert(c.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
    const PaxosProposer *rival = &c.nodes[S2].attribute.proposer;
    assert(rival->phase == PAXOS_PHASE_PROPOSE && rival->success_count == 1);
    accept_all(&c, S1, 1);
    requests(&c, PAXOS_DECIDE_REQUEST, S1, 1);
    assert(chosen(&c, value("v1")) && !chosen(&c, value("v2")));
    for (int node = 0; node < PEERS; ++node) {
        learned(&c, node, "v1");
    }
    assert(c.pending_count == 0);
    puts("two proposers used ballot 1; only s1 entered Accept and only v1 was chosen");
    cleanup(&c);
}

static void adoption_and_stability(void)
{
    Cluster c;
    init(&c, "v1", NULL, "v2");
    assert(fire(&c, S1) == 1);
    prepare_all(&c, S1, 1);
    deliver(&c, PAXOS_ACCEPT_REQUEST, S1, S2, 1);
    deliver(&c, PAXOS_ACCEPT_RESPONSE, S2, S1, 1);
    assert(!chosen(&c, value("v1")));

    assert(fire(&c, S3) == 1 && c.nodes[S3].attribute.proposer.n == 2);
    requests(&c, PAXOS_PROPOSE_REQUEST, S3, 1);
    deliver(&c, PAXOS_PROPOSE_RESPONSE, S2, S3, 1);
    deliver(&c, PAXOS_PROPOSE_RESPONSE, S3, S3, 1);
    deliver(&c, PAXOS_PROPOSE_RESPONSE, S1, S3, 1);
    assert(paxos_value_equals(c.nodes[S3].attribute.proposer.value, value("v1")));
    deliver(&c, PAXOS_ACCEPT_REQUEST, S1, S1, 1);
    deliver(&c, PAXOS_ACCEPT_REQUEST, S1, S3, 1);
    deliver(&c, PAXOS_ACCEPT_RESPONSE, S1, S1, 1);
    deliver(&c, PAXOS_ACCEPT_RESPONSE, S3, S1, 1);
    assert(voters(&c, 1, value("v1")) == (1u << S2));

    accept_all(&c, S3, 1);
    deliver_as(&c, PAXOS_DECIDE_REQUEST, S3, S1, 1, true, 0);
    deliver(&c, PAXOS_DECIDE_REQUEST, S3, S2, 1);
    deliver(&c, PAXOS_DECIDE_REQUEST, S3, S3, 1);
    for (int node = 0; node < PEERS; ++node) {
        learned(&c, node, "v1");
    }

    assert(submit(&c, S2, "v2") == 1 && c.nodes[S2].attribute.proposer.n == 3);
    prepare_all(&c, S2, 1);
    accept_all(&c, S2, 1);
    requests(&c, PAXOS_DECIDE_REQUEST, S2, 1);
    deliver(&c, PAXOS_DECIDE_REQUEST, S3, S1, 1);
    for (int node = 0; node < PEERS; ++node) {
        learned(&c, node, "v1");
    }
    assert(chosen(&c, value("v1")) && !chosen(&c, value("v2")));
    assert(c.uncertified_broadcasts == 0 && c.uncertified_learns == 0);
    assert(c.pending_count == 0);
    assert(c.decision_changes == 0);
    puts("v1 accepted by one at ballot 1, adopted at ballot 2, retained through ballot 3 and a delayed Decide");
    cleanup(&c);
}

static void successor_ownership(void)
{
    Cluster c;
    init(&c, "v1", NULL, NULL);
    PaxosInt session = fire(&c, S1);
    requests(&c, PAXOS_PROPOSE_REQUEST, S1, session);
    deliver(&c, PAXOS_PROPOSE_RESPONSE, S1, S1, session);
    size_t index = find(&c, PAXOS_PROPOSE_RESPONSE, S2, S1, session);
    PaxosMessage message = take(&c, index, false);
    PaxosSuccessors next;
    assert(paxos_message_handler(&c.nodes[S1], &message, &next) == PAXOS_OK);
    assert(next.count == 2);
    const PaxosProposer *original = &c.nodes[S1].attribute.proposer;
    const PaxosProposer *advance = &next.nodes[0].attribute.proposer;
    const PaxosProposer *wait = &next.nodes[1].attribute.proposer;
    assert(original->responses != advance->responses && original->responses != wait->responses);
    assert(advance->responses != wait->responses);
    assert(advance->phase == PAXOS_PHASE_ACCEPT && !advance->responses[S1]);
    assert(wait->phase == PAXOS_PHASE_PROPOSE && wait->responses[S1] && wait->responses[S2]);
    assert(!original->responses[S2]);
    (void)paxos_server_hash(&next.nodes[0]);
    (void)paxos_server_hash(&next.nodes[1]);
    (void)paxos_message_hash(&message);
    select_node(&c, S1, &next, 1);
    assert(deliver(&c, PAXOS_PROPOSE_RESPONSE, S3, S1, session) == 1);
    accept_all(&c, S1, session);
    requests(&c, PAXOS_DECIDE_REQUEST, S1, session);
    for (int node = 0; node < PEERS; ++node) {
        learned(&c, node, "v1");
    }
    assert(c.pending_count == 0);
    puts("two independent successors; retained the wait branch, freed its sibling, then completed");
    cleanup(&c);
}

static void session_alias_checkpoint(void)
{
    Cluster c;
    init(&c, "v1", NULL, NULL);
    assert(fire(&c, S1) == 1);
    requests(&c, PAXOS_PROPOSE_REQUEST, S1, 1);
    deliver_as(&c, PAXOS_PROPOSE_RESPONSE, S2, S1, 1, true, 0);
    deliver_as(&c, PAXOS_PROPOSE_RESPONSE, S3, S1, 1, true, 0);
    deliver(&c, PAXOS_PROPOSE_RESPONSE, S1, S1, 1);
    requests(&c, PAXOS_ACCEPT_REQUEST, S1, 1);
    deliver_as(&c, PAXOS_ACCEPT_RESPONSE, S2, S1, 1, true, 0);
    deliver_as(&c, PAXOS_ACCEPT_RESPONSE, S3, S1, 1, true, 0);
    deliver(&c, PAXOS_ACCEPT_RESPONSE, S1, S1, 1);
    requests(&c, PAXOS_DECIDE_REQUEST, S1, 1);
    assert(chosen(&c, value("v1")) && c.uncertified_broadcasts == 0);

    assert(fire(&c, S1) == 2);
    drop(&c, PAXOS_PROPOSE_REQUEST, S1, S2, 2);
    drop(&c, PAXOS_PROPOSE_REQUEST, S1, S3, 2);
    /* Fast-forward the remaining retries with self Prepare requests deferred.
       Their pending messages, apart from the first, are omitted from this replay. */
    c.nodes[S1].attribute.proposer.session_id = 0;

    assert(submit(&c, S1, "v2") == 1 && c.nodes[S1].attribute.proposer.n == 2);
    deliver(&c, PAXOS_PROPOSE_RESPONSE, S2, S1, 1);
    deliver(&c, PAXOS_PROPOSE_RESPONSE, S3, S1, 1);
    assert(c.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
    deliver(&c, PAXOS_ACCEPT_RESPONSE, S2, S1, 1);
    deliver(&c, PAXOS_ACCEPT_RESPONSE, S3, S1, 1);
    assert(c.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_DECIDE);
    assert(voters(&c, 2, value("v2")) == 0 && c.uncertified_broadcasts == PEERS);
    learned(&c, S1, "v1");
    deliver(&c, PAXOS_DECIDE_REQUEST, S1, S1, 1);
    learned(&c, S1, "v2");
    learned(&c, S2, "v1");
    assert(c.uncertified_learns == 1 && c.decision_changes == 1);
    deliver(&c, PAXOS_ACCEPT_REQUEST, S1, S2, 1);
    deliver(&c, PAXOS_ACCEPT_REQUEST, S1, S3, 1);
    assert(chosen(&c, value("v1")) && chosen(&c, value("v2")));
    puts("seeded replay: 3 uncertified Decide messages; s1 changed v1 to v2 before v2 was chosen");
    puts("seeded replay: two later Accept deliveries chose v2 after v1; full counter traversal omitted");
    cleanup(&c);
}

static void hash_equality(void)
{
    Cluster c;
    init(&c, "v1", "v2", NULL);
    assert(fire(&c, S1) == 1 && fire(&c, S2) == 1);
    deliver(&c, PAXOS_PROPOSE_REQUEST, S2, S2, 1);
    deliver_as(&c, PAXOS_PROPOSE_REQUEST, S1, S2, 1, true, 0);
    size_t index = find(&c, PAXOS_PROPOSE_RESPONSE, S2, S1, 1);
    PaxosMessage first = c.pending[index];
    assert(fire(&c, S2) == 2);
    deliver(&c, PAXOS_PROPOSE_REQUEST, S2, S2, 2);
    deliver(&c, PAXOS_PROPOSE_REQUEST, S1, S2, 1);
    PaxosMessage second = c.pending[c.pending_count - 1];
    assert(!first.data.propose_response.ok && !second.data.propose_response.ok);
    assert(first.data.propose_response.n_p == 1 && second.data.propose_response.n_p == 2);
    assert(paxos_message_equals(&first, &second));
    assert(paxos_message_hash(&first) != paxos_message_hash(&second));
    puts("two generated negative Prepare replies compare equal and hash differently (n_p=1 and n_p=2)");
    cleanup(&c);
}

int main(int argc, char **argv)
{
    static const struct {
        const char *name;
        void (*run)(void);
    } cases[] = {
        {"stale-bits", stale_bits},
        {"timer-preemption", timer_preemption},
        {"minority", minority},
        {"competing", competing},
        {"nil-timers", nil_timers},
        {"duplicate-certificate", duplicate_certificate},
        {"same-ballot", same_ballot},
        {"adoption-and-stability", adoption_and_stability},
        {"successor-ownership", successor_ownership},
        {"session-alias-checkpoint", session_alias_checkpoint},
        {"hash-equality", hash_equality},
    };
    if (argc == 2) {
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
            if (strcmp(argv[1], cases[i].name) == 0) {
                cases[i].run();
                return 0;
            }
        }
    }
    fputs("Usage: review_test CASE\n", stderr);
    return 2;
}
