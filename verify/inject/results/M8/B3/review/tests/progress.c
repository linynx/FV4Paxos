#include "scheduler.h"

enum { ROUNDS = 8 };

static void assert_no_learning(const World *w)
{
    assert(w->learn_deliveries == 0 && w->decide_messages == 0);
    for (int peer = 0; peer < NODE_COUNT; ++peer) {
        assert(learned(w, peer, paxos_nil()));
    }
}

static void check_idle_events(void)
{
    World w;
    init(&w, paxos_nil(), paxos_nil());
    for (int i = 0; i < ROUNDS; ++i) {
        for (int peer = 0; peer < NODE_COUNT; ++peer) {
            assert(fire(&w, peer) == 0);
            assert(w.pending_count == 0);
        }
    }
    assert_no_learning(&w);
    destroy(&w);
    puts("empty pool and no proposals; all 24 timer events returned one successor");
}

static void check_retry_with_delivery(void)
{
    World w;
    init(&w, value("v1"), paxos_nil());
    PaxosInt current = fire(&w, S1);
    for (int i = 0; i < ROUNDS; ++i) {
        to_all(&w, PAXOS_PROPOSE_REQUEST, S1, current);
        PaxosInt next = fire(&w, S1);
        assert(next != current);
        from_all(&w, PAXOS_PROPOSE_RESPONSE, S1, current);
        assert(w.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_PROPOSE);
        assert(w.nodes[S1].attribute.proposer.response_count == 0);
        assert(w.pending_count == NODE_COUNT);
        assert_no_learning(&w);
        current = next;
    }
    assert(w.history_count == 0);
    destroy(&w);
    puts("8 rounds delivered all 48 messages; each reply followed a retry and no value was learned");
}

static void check_majority_delivery(void)
{
    World w;
    init(&w, value("v1"), paxos_nil());
    for (int i = 0; i < ROUNDS; ++i) {
        PaxosInt session = fire(&w, S1);
        drop(&w, PAXOS_PROPOSE_REQUEST, S1, S3, session);
        prepare_pair(&w, S1, session, S1, S2);
        drop(&w, PAXOS_ACCEPT_REQUEST, S1, S3, session);
        accept_pair(&w, S1, session, S1, S2);
        drop(&w, PAXOS_DECIDE_REQUEST, S1, S3, session);
        deliver(&w, PAXOS_DECIDE_REQUEST, S1, S1, session);
        deliver(&w, PAXOS_DECIDE_REQUEST, S1, S2, session);
        assert(w.pending_count == 0);
        assert(learned(&w, S1, value("v1")) && learned(&w, S2, value("v1")));
        assert(learned(&w, S3, paxos_nil()));
    }
    destroy(&w);
    puts("8 rounds delivered every s1/s2 message; s1 and s2 learned v1 and s3 stayed undecided");
}

static void check_competing_proposers(void)
{
    World w;
    init(&w, value("v1"), value("v2"));
    int current = S1;
    PaxosInt current_session = fire(&w, current);
    to_all(&w, PAXOS_PROPOSE_REQUEST, current, current_session);
    from_all(&w, PAXOS_PROPOSE_RESPONSE, current, current_session);

    for (int i = 0; i < ROUNDS; ++i) {
        int next = current == S1 ? S2 : S1;
        PaxosInt next_session = fire(&w, next);
        assert(w.nodes[next].attribute.proposer.n == w.nodes[current].attribute.proposer.n + 1);
        to_all(&w, PAXOS_PROPOSE_REQUEST, next, next_session);
        to_all(&w, PAXOS_ACCEPT_REQUEST, current, current_session);
        for (int peer = 0; peer < NODE_COUNT; ++peer) {
            PaxosMessage reply = peek(&w, PAXOS_ACCEPT_RESPONSE, peer, current, current_session);
            assert(!reply.data.accept_response.ok);
        }
        from_all(&w, PAXOS_ACCEPT_RESPONSE, current, current_session);
        from_all(&w, PAXOS_PROPOSE_RESPONSE, next, next_session);
        assert(w.pending_count == NODE_COUNT);
        assert(w.nodes[next].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
        assert(w.history_count == 0);
        assert_no_learning(&w);
        current = next;
        current_session = next_session;
    }
    destroy(&w);
    puts("8 alternating preemptions rejected all 24 AcceptRequests; no node learned");
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if (strcmp(argv[1], "idle") == 0) {
        check_idle_events();
    } else if (strcmp(argv[1], "retry") == 0) {
        check_retry_with_delivery();
    } else if (strcmp(argv[1], "majority") == 0) {
        check_majority_delivery();
    } else {
        assert(strcmp(argv[1], "competing") == 0);
        check_competing_proposers();
    }
    return 0;
}
