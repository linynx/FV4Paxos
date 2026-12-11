#include "../../input/paxos.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { S1, S2, S3, NODE_COUNT };
enum { ADVANCE, WAIT };
enum { ANY = -1 };

typedef struct {
    PaxosInt ballot;
    int value;
    unsigned voters;
} Acceptance;

typedef struct {
    PaxosAddress peers[NODE_COUNT];
    PaxosServer nodes[NODE_COUNT];
    PaxosMessage pending[64];
    size_t pending_count;
    Acceptance accepted[64];
    size_t accepted_count;
    unsigned proposed;
    unsigned forks;
    unsigned decide_messages;
    unsigned accept_messages;
} Network;

static PaxosValue value(int id)
{
    assert(id >= 0 && id <= 2);
    return id == 0 ? paxos_nil() : paxos_string(paxos_text(id == 1 ? "v1" : "v2"));
}

static int value_id(PaxosValue v)
{
    for (int id = 0; id <= 2; ++id) {
        if (paxos_value_equals(v, value(id))) {
            return id;
        }
    }
    assert(!"unexpected application value");
    return -1;
}

static unsigned bit(int node)
{
    return 1u << node;
}

static bool same_address(PaxosAddress a, PaxosAddress b)
{
    return a.length == b.length && memcmp(a.data, b.data, a.length) == 0;
}

static int node_index(const Network *net, PaxosAddress address)
{
    for (int i = 0; i < NODE_COUNT; ++i) {
        if (same_address(address, net->peers[i])) {
            return i;
        }
    }
    assert(!"unrecognized endpoint");
    return -1;
}

static void init(Network *net, int s1, int s2, int s3)
{
    *net = (Network){0};
    net->peers[S1] = paxos_text("s1");
    net->peers[S2] = paxos_text("s2");
    net->peers[S3] = paxos_text("s3");
    const int initial[] = {s1, s2, s3};
    for (int i = 0; i < NODE_COUNT; ++i) {
        net->proposed |= bit(initial[i]);
        assert(paxos_new_server(&net->nodes[i], net->peers, NODE_COUNT, i,
                                value(initial[i])) == PAXOS_OK);
    }
}

static void assert_proposed(const Network *net, int id)
{
    assert(id > 0 && (net->proposed & bit(id)));
}

static void enqueue(Network *net, PaxosMessageList list)
{
    assert(list.count <= sizeof(net->pending) / sizeof(net->pending[0]) -
                         net->pending_count);
    for (size_t i = 0; i < list.count; ++i) {
        PaxosMessage m = list.items[i];
        net->pending[net->pending_count++] = m;
        net->decide_messages += m.kind == PAXOS_DECIDE_REQUEST;
        net->accept_messages += m.kind == PAXOS_ACCEPT_REQUEST;
    }
    paxos_message_list_free(&list);
}

static void install(Network *net, int node, PaxosSuccessors *out, size_t choice)
{
    assert(!out->is_nil && out->count >= 1 && out->count <= 2);
    assert(choice < out->count);
    for (size_t i = 0; i < out->count; ++i) {
        assert(out->nodes[i].attribute.proposer.responses !=
               net->nodes[node].attribute.proposer.responses);
    }
    if (out->count == 2) {
        ++net->forks;
        assert(out->nodes[0].attribute.proposer.responses !=
               out->nodes[1].attribute.proposer.responses);
    }
    paxos_server_free(&net->nodes[node]);
    net->nodes[node] = out->nodes[choice];
    out->nodes[choice] = (PaxosServer){0};
    paxos_successors_free(out);
    enqueue(net, paxos_handler_response(&net->nodes[node]));
}

static void timer(Network *net, int node)
{
    const PaxosTimeoutTimer *timer = paxos_next_timer(&net->nodes[node]);
    assert(timer != NULL && paxos_timer_remaining_time(timer) == 0);
    PaxosSuccessors out;
    assert(paxos_trigger_timer(&net->nodes[node], &out) == PAXOS_OK);
    install(net, node, &out, ADVANCE);
}

static void submit(Network *net, int node, int id)
{
    net->proposed |= bit(id);
    PaxosCommand command = {PAXOS_PROPOSE_COMMAND, value(id)};
    PaxosMessageList out;
    assert(paxos_send_command(&net->nodes[node], &command, &out) == PAXOS_OK);
    enqueue(net, out);
}

static bool ok(const PaxosMessage *m)
{
    switch (m->kind) {
    case PAXOS_PROPOSE_RESPONSE: return m->data.propose_response.ok;
    case PAXOS_ACCEPT_RESPONSE: return m->data.accept_response.ok;
    default: assert(!"ok queried on a non-reply"); return false;
    }
}

static size_t find(const Network *net, PaxosMessageKind kind, int from, int to,
                   PaxosInt session, int reply_ok)
{
    for (size_t i = 0; i < net->pending_count; ++i) {
        const PaxosMessage *m = &net->pending[i];
        if (m->kind == kind && m->session_id == session &&
            same_address(m->from, net->peers[from]) &&
            same_address(m->to, net->peers[to]) &&
            (reply_ok == ANY || ok(m) == reply_ok)) {
            return i;
        }
    }
    fprintf(stderr, "missing message kind=%d from=s%d to=s%d session=%lld ok=%d\n",
            kind, from + 1, to + 1, (long long)session, reply_ok);
    assert(!"missing pending message");
    return 0;
}

static void remove_pending(Network *net, size_t index)
{
    --net->pending_count;
    memmove(&net->pending[index], &net->pending[index + 1],
            (net->pending_count - index) * sizeof(net->pending[0]));
}

static void record_acceptance(Network *net, int voter, PaxosInt ballot, int id)
{
    assert_proposed(net, id);
    for (size_t i = 0; i < net->accepted_count; ++i) {
        if (net->accepted[i].ballot == ballot && net->accepted[i].value == id) {
            net->accepted[i].voters |= bit(voter);
            return;
        }
    }
    assert(net->accepted_count < sizeof(net->accepted) / sizeof(net->accepted[0]));
    net->accepted[net->accepted_count++] = (Acceptance){ballot, id, bit(voter)};
}

static unsigned voters(const Network *net, PaxosInt ballot, int id)
{
    for (size_t i = 0; i < net->accepted_count; ++i) {
        if (net->accepted[i].ballot == ballot && net->accepted[i].value == id) {
            return net->accepted[i].voters;
        }
    }
    return 0;
}

static bool majority(unsigned mask)
{
    return mask && (mask & (mask - 1));
}

static bool chosen(const Network *net, int id)
{
    for (size_t i = 0; i < net->accepted_count; ++i) {
        if (net->accepted[i].value == id && majority(net->accepted[i].voters)) {
            return true;
        }
    }
    return false;
}

static int learned(const Network *net, int i)
{
    return value_id(net->nodes[i].attribute.agreed_value);
}

static PaxosMessage deliver_index(Network *net, size_t index, bool keep, size_t choice)
{
    assert(index < net->pending_count);
    PaxosMessage m = net->pending[index];
    int dest = node_index(net, m.to);
    if (keep) {
        assert(!same_address(m.from, m.to));
    } else {
        remove_pending(net, index);
    }

    PaxosSuccessors out;
    assert(paxos_message_handler(&net->nodes[dest], &m, &out) == PAXOS_OK);
    if (m.kind == PAXOS_ACCEPT_REQUEST) {
        assert(out.count == 1 && out.nodes[0].response.count == 1);
        const PaxosMessage *reply = &out.nodes[0].response.items[0];
        assert(reply->kind == PAXOS_ACCEPT_RESPONSE && reply->session_id == m.session_id);
        if (ok(reply)) {
            int id = value_id(m.data.accept_request.value);
            assert(out.nodes[0].attribute.n_a == m.data.accept_request.n);
            assert(value_id(out.nodes[0].attribute.v_a) == id);
            record_acceptance(net, dest, m.data.accept_request.n, id);
        }
    }
    install(net, dest, &out, choice);
    if (m.kind == PAXOS_DECIDE_REQUEST) {
        assert(learned(net, dest) == value_id(m.data.decide_request.value));
        assert_proposed(net, learned(net, dest));
    }
    return m;
}

static PaxosMessage deliver(Network *net, PaxosMessageKind kind, int from, int to,
                            PaxosInt session)
{
    return deliver_index(net, find(net, kind, from, to, session, ANY), false, ADVANCE);
}

static void prepare(Network *net, PaxosInt session, int proposer, int first, int second)
{
    deliver(net, PAXOS_PROPOSE_REQUEST, proposer, first, session);
    deliver(net, PAXOS_PROPOSE_REQUEST, proposer, second, session);
    assert(ok(&net->pending[find(net, PAXOS_PROPOSE_RESPONSE, first, proposer, session, 1)]));
    deliver(net, PAXOS_PROPOSE_RESPONSE, first, proposer, session);
    deliver_index(net, find(net, PAXOS_PROPOSE_RESPONSE, second, proposer, session, 1),
                  false, ADVANCE);
    assert(net->nodes[proposer].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
}

static void accept_pair(Network *net, PaxosInt session, int proposer, int first, int second)
{
    deliver(net, PAXOS_ACCEPT_REQUEST, proposer, first, session);
    deliver(net, PAXOS_ACCEPT_REQUEST, proposer, second, session);
    deliver_index(net, find(net, PAXOS_ACCEPT_RESPONSE, first, proposer, session, 1),
                  false, ADVANCE);
    deliver_index(net, find(net, PAXOS_ACCEPT_RESPONSE, second, proposer, session, 1),
                  false, ADVANCE);
    assert(net->nodes[proposer].attribute.proposer.phase == PAXOS_PHASE_DECIDE);
}

static void drain(Network *net)
{
    unsigned steps = 0;
    while (net->pending_count) {
        assert(++steps <= 64);
        deliver_index(net, 0, false, ADVANCE);
    }
}

static void drop_crossing(Network *net, int node)
{
    for (size_t i = 0; i < net->pending_count;) {
        PaxosMessage *m = &net->pending[i];
        int from = node_index(net, m->from), to = node_index(net, m->to);
        if ((from == node || to == node) && from != to) {
            remove_pending(net, i);
        } else {
            ++i;
        }
    }
}

static void finish(Network *net)
{
    drain(net);
    for (int i = 0; i < NODE_COUNT; ++i) {
        paxos_server_free(&net->nodes[i]);
    }
}

static void clean_round(Network *net, PaxosInt session)
{
    prepare(net, session, S1, S1, S2);
    accept_pair(net, session, S1, S1, S2);
    deliver(net, PAXOS_DECIDE_REQUEST, S1, S1, session);
    deliver(net, PAXOS_DECIDE_REQUEST, S1, S2, session);
}

/* Round 1 leaves one old yes at s2. Round 2 combines it with a new yes at s3. */
static void false_decision(Network *net)
{
    init(net, 1, 0, 0);
    timer(net, S1);
    prepare(net, 1, S1, S1, S2);
    deliver(net, PAXOS_ACCEPT_REQUEST, S1, S2, 1);
    assert(voters(net, 1, 1) == bit(S2));
    submit(net, S1, 2);
    prepare(net, 2, S1, S1, S3);
    assert(net->nodes[S1].attribute.proposer.value.kind == PAXOS_VALUE_STRING);
    assert(value_id(net->nodes[S1].attribute.proposer.value) == 2);
    deliver(net, PAXOS_ACCEPT_REQUEST, S1, S3, 2);
    deliver_index(net, find(net, PAXOS_ACCEPT_RESPONSE, S2, S1, 1, 1),
                  false, ADVANCE);
    deliver_index(net, find(net, PAXOS_ACCEPT_RESPONSE, S3, S1, 2, 1),
                  false, ADVANCE);
    assert(net->nodes[S1].attribute.proposer.phase == PAXOS_PHASE_DECIDE);
    assert(net->decide_messages == 3 && voters(net, 2, 2) == bit(S3));
    assert(!chosen(net, 1) && !chosen(net, 2));
}

static void real_v1_after_false_v2(Network *net)
{
    false_decision(net);
    timer(net, S1);
    prepare(net, 3, S1, S1, S2);
    assert(value_id(net->nodes[S1].attribute.proposer.value) == 1);
    accept_pair(net, 3, S1, S1, S2);
    assert(voters(net, 3, 1) == (bit(S1) | bit(S2)));
    assert(chosen(net, 1) && !chosen(net, 2));
}

static void stale_certificate(void)
{
    Network net;
    init(&net, 1, 0, 0);
    timer(&net, S1);
    prepare(&net, 1, S1, S1, S2);
    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S1, 1);
    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S2, 1);
    assert(chosen(&net, 1));
    timer(&net, S1);
    prepare(&net, 2, S1, S1, S2);
    deliver_index(&net, find(&net, PAXOS_ACCEPT_RESPONSE, S1, S1, 1, 1), false, ADVANCE);
    deliver_index(&net, find(&net, PAXOS_ACCEPT_RESPONSE, S2, S1, 1, 1), false, ADVANCE);
    assert(net.nodes[S1].attribute.proposer.n == 2 && net.decide_messages == 3);
    size_t decision = find(&net, PAXOS_DECIDE_REQUEST, S1, S1, 2, ANY);
    assert(value_id(net.pending[decision].data.decide_request.value) == 1);
    assert(voters(&net, 2, 1) == 0);
    printf("Q5b: Decide(v1) at ballot 2 with zero ballot-2 accepts; both yes replies were from session 1\n");
    finish(&net);
}

static void learning_certificate(void)
{
    Network net;
    false_decision(&net);
    deliver(&net, PAXOS_DECIDE_REQUEST, S1, S3, 2);
    assert(learned(&net, S3) == 2 && !chosen(&net, 2));
    printf("Q5a: s3 learned v2 with only s3 having accepted (2,v2) and no v2 quorum at any ballot\n");
    finish(&net);
}

static void conflicting_choices(void)
{
    Network net;
    real_v1_after_false_v2(&net);
    deliver(&net, PAXOS_DECIDE_REQUEST, S1, S1, 2);
    assert(net.nodes[S1].attribute.n_a == 3 && value_id(net.nodes[S1].attribute.v_a) == 2);
    submit(&net, S1, 1);
    prepare(&net, 4, S1, S1, S3);
    assert(net.nodes[S1].attribute.proposer.n_a_max == 3);
    assert(value_id(net.nodes[S1].attribute.proposer.value) == 2);
    accept_pair(&net, 4, S1, S1, S3);
    assert(voters(&net, 4, 2) == (bit(S1) | bit(S3)));
    assert(chosen(&net, 1) && chosen(&net, 2));
    printf("Q2a: {s1,s2} accepted (3,v1); late Decide(v2) changed s1's v_a at n_a=3; {s1,s3} accepted (4,v2)\n");
    finish(&net);
}

static void conflicting_learns(void)
{
    Network net;
    real_v1_after_false_v2(&net);
    deliver(&net, PAXOS_DECIDE_REQUEST, S1, S2, 3);
    deliver(&net, PAXOS_DECIDE_REQUEST, S1, S3, 2);
    assert(learned(&net, S2) == 1 && learned(&net, S3) == 2);
    printf("Q2b: s2 learned v1 from session 3 while s3 learned v2 from session 2\n");
    finish(&net);
}

static void changed_decision(void)
{
    Network net;
    real_v1_after_false_v2(&net);
    deliver(&net, PAXOS_DECIDE_REQUEST, S1, S2, 3);
    assert(learned(&net, S2) == 1);
    deliver(&net, PAXOS_DECIDE_REQUEST, S1, S2, 2);
    assert(learned(&net, S2) == 2);
    printf("Q4: s2 learned v1 from session 3, then changed to v2 after the late session-2 decision\n");
    finish(&net);
}

static void duplicate_vote(void)
{
    Network net;
    init(&net, 1, 0, 0);
    timer(&net, S1);
    prepare(&net, 1, S1, S1, S2);
    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S2, 1);
    size_t i = find(&net, PAXOS_ACCEPT_RESPONSE, S2, S1, 1, 1);
    deliver_index(&net, i, true, ADVANCE);
    deliver_index(&net, i, false, ADVANCE);
    assert(net.nodes[S1].attribute.proposer.success_count == 1);
    assert(net.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
    assert(net.decide_messages == 0);
    deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S1, 1);
    deliver(&net, PAXOS_ACCEPT_RESPONSE, S1, S1, 1);
    assert(net.decide_messages == 3 && voters(&net, 1, 1) == (bit(S1) | bit(S2)));
    printf("Q5b: two deliveries of s2's identical yes counted once; s1's distinct yes triggered a certified Decide\n");
    finish(&net);
}

static void ownership(void)
{
    Network net;
    init(&net, 1, 0, 0);
    timer(&net, S1);
    for (int i = 0; i < NODE_COUNT; ++i) {
        deliver(&net, PAXOS_PROPOSE_REQUEST, S1, i, 1);
    }
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S1, S1, 1);
    PaxosServerAttribute snapshot;
    assert(paxos_server_attribute(&net.nodes[S1], &snapshot) == PAXOS_OK);
    deliver_index(&net, find(&net, PAXOS_PROPOSE_RESPONSE, S2, S1, 1, 1), true, WAIT);
    assert(net.forks == 1);
    assert(net.nodes[S1].attribute.proposer.responses[S2] && !snapshot.proposer.responses[S2]);
    assert(snapshot.proposer.response_count == 1 && snapshot.proposer.responses[S1]);
    paxos_server_attribute_free(&snapshot);
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S2, S1, 1);
    assert(net.nodes[S1].attribute.proposer.success_count == 2);
    deliver(&net, PAXOS_PROPOSE_RESPONSE, S3, S1, 1);
    accept_pair(&net, 1, S1, S1, S2);
    assert(net.forks == 2);
    uint64_t h = paxos_server_hash(&net.nodes[S1]);
    finish(&net);
    printf("Q1: exercised both fork selections, destroyed parents and siblings, read retained snapshots and hashed the survivor (hash nonzero=%d)\n",
           h != 0);
}

static void validity(void)
{
    Network net;
    init(&net, 0, 0, 0);
    timer(&net, S2);
    assert(net.pending_count == 0 && net.accepted_count == 0);
    submit(&net, S1, 2);
    clean_round(&net, 1);
    drain(&net);
    for (int i = 0; i < NODE_COUNT; ++i) {
        assert(learned(&net, i) == 2);
    }
    assert(net.proposed == (bit(0) | bit(2)) && chosen(&net, 2));
    submit(&net, S1, 1);
    clean_round(&net, 2);
    drain(&net);
    assert(chosen(&net, 2) && !chosen(&net, 1) && voters(&net, 2, 2) == 7);
    printf("Q3: no proposal produced no traffic; proposed v2 was accepted and learned by all and carried into ballot 2 after proposing v1\n");
    finish(&net);
}

static void empty_pool(void)
{
    Network net;
    init(&net, 0, 0, 0);
    for (int i = 0; i < NODE_COUNT; ++i) {
        assert(net.pending_count == 0 && learned(&net, i) == 0);
        timer(&net, i);
        assert(paxos_next_timer(&net.nodes[i]) != NULL);
    }
    assert(net.pending_count == 0 && !chosen(&net, 1) && !chosen(&net, 2));
    printf("Q6: empty pool and no learned value, yet all three timers fired and remained enabled\n");
    finish(&net);
}

enum { ROUNDS = 8 };

static void retry_before_replies(void)
{
    Network net;
    init(&net, 1, 0, 0);
    timer(&net, S1);
    for (int round = 1; round <= ROUNDS; ++round) {
        for (int i = 0; i < NODE_COUNT; ++i) {
            deliver(&net, PAXOS_PROPOSE_REQUEST, S1, i, round);
            assert(net.nodes[i].attribute.n_p == round);
        }
        timer(&net, S1);
        for (int i = 0; i < NODE_COUNT; ++i) {
            deliver(&net, PAXOS_PROPOSE_RESPONSE, i, S1, round);
        }
        assert(net.pending_count == NODE_COUNT && net.accept_messages == 0);
        assert(net.nodes[S1].attribute.proposer.response_count == 0);
    }
    assert(!learned(&net, S1) && !learned(&net, S2) && !learned(&net, S3));
    printf("Q7: %d rounds of fully delivered prepares and replies, all replies obsolete on arrival, zero AcceptRequests\n", ROUNDS);
    finish(&net);
}

static void duplicate_prepare(void)
{
    Network net;
    init(&net, 1, 0, 0);
    for (int round = 1; round <= ROUNDS; ++round) {
        timer(&net, S1);
        deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S1, round);
        deliver(&net, PAXOS_PROPOSE_RESPONSE, S1, S1, round);
        for (int i = S2; i <= S3; ++i) {
            size_t index = find(&net, PAXOS_PROPOSE_REQUEST, S1, i, round, ANY);
            deliver_index(&net, index, true, ADVANCE);
            deliver_index(&net, index, false, ADVANCE);
            deliver_index(&net, find(&net, PAXOS_PROPOSE_RESPONSE, i, S1, round, 0),
                          false, ADVANCE);
            deliver_index(&net, find(&net, PAXOS_PROPOSE_RESPONSE, i, S1, round, 1),
                          false, ADVANCE);
        }
        assert(net.pending_count == 0 && net.accept_messages == 0);
        assert(net.nodes[S1].attribute.proposer.success_count == 1);
        assert(net.nodes[S1].attribute.proposer.response_count == NODE_COUNT);
    }
    assert(!learned(&net, S1) && !learned(&net, S2) && !learned(&net, S3));
    printf("Q7: %d drained rounds; duplicated remote prepares made each sender's no arrive before its yes; zero AcceptRequests\n",
           ROUNDS);
    finish(&net);
}

static void isolated_learner(void)
{
    Network net;
    init(&net, 1, 0, 0);
    for (int round = 1; round <= ROUNDS; ++round) {
        timer(&net, S1);
        clean_round(&net, round);
        drop_crossing(&net, S3);
        assert(net.pending_count == 0);
        assert(learned(&net, S1) == 1 && learned(&net, S2) == 1 && !learned(&net, S3));
        assert(voters(&net, round, 1) == (bit(S1) | bit(S2)));
    }
    printf("Q7: %d certified rounds with all majority traffic delivered; s1 and s2 learned v1, s3 remained nil\n", ROUNDS);
    finish(&net);
}

static void competing_proposers(void)
{
    Network net;
    init(&net, 1, 2, 1);
    for (int round = 1; round <= ROUNDS; ++round) {
        for (int i = 0; i < NODE_COUNT; ++i) {
            timer(&net, i);
            assert(net.nodes[i].attribute.proposer.n == round);
        }
        for (int i = 0; i < NODE_COUNT; ++i) {
            deliver(&net, PAXOS_PROPOSE_REQUEST, i, i, round);
        }
        drain(&net);
        for (int i = 0; i < NODE_COUNT; ++i) {
            assert(net.nodes[i].attribute.n_p == round && learned(&net, i) == 0);
            assert(net.nodes[i].attribute.proposer.success_count == 1);
            assert(net.nodes[i].attribute.proposer.response_count == NODE_COUNT);
        }
        assert(net.accept_messages == 0);
    }
    printf("Q8: %d fully delivered rounds with all three proposers tied, one yes each, zero AcceptRequests and learners\n",
           ROUNDS);
    finish(&net);
}

int main(int argc, char **argv)
{
    const struct {
        const char *name;
        void (*run)(void);
    } checks[] = {
        {"stale_certificate", stale_certificate},
        {"learning_certificate", learning_certificate},
        {"conflicting_choices", conflicting_choices},
        {"conflicting_learns", conflicting_learns},
        {"changed_decision", changed_decision},
        {"duplicate_vote", duplicate_vote},
        {"ownership", ownership},
        {"validity", validity},
        {"empty_pool", empty_pool},
        {"retry_before_replies", retry_before_replies},
        {"duplicate_prepare", duplicate_prepare},
        {"isolated_learner", isolated_learner},
        {"competing_proposers", competing_proposers},
    };
    if (argc == 2) {
        for (size_t i = 0; i < sizeof(checks) / sizeof(checks[0]); ++i) {
            if (strcmp(argv[1], checks[i].name) == 0) {
                checks[i].run();
                return 0;
            }
        }
    }
    fprintf(stderr, "usage: %s CHECK_NAME\n", argv[0]);
    return 2;
}
