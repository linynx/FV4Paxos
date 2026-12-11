#include "scheduler.h"

static void check_learn_certificate(void)
{
    World w;
    init(&w, value("v1"), paxos_nil());
    PaxosInt session = fire(&w, S1);
    prepare_pair(&w, S1, session, S1, S2);
    accept_pair(&w, S1, session, S1, S2);
    assert(chosen(&w, 1, value("v1")));
    assert(w.nodes[S3].attribute.n_a == 0 && learned(&w, S3, paxos_nil()));
    assert(w.learn_deliveries == 0);
    size_t pending_before = w.pending_count;
    deliver(&w, PAXOS_DECIDE_REQUEST, S1, S3, session);
    assert(w.nodes[S3].attribute.n_a == 0 && learned(&w, S3, value("v1")));
    assert(w.learn_deliveries == 1 && w.learns_certified);
    assert(w.pending_count == pending_before - 1);
    drain(&w);
    destroy(&w);
    puts("s3 learned v1 from DecideRequest after s1 and s2 accepted (1, v1)");
}

static void check_broadcast_certificate(void)
{
    World w;
    init(&w, value("v1"), paxos_nil());
    PaxosInt first = fire(&w, S1);
    deliver(&w, PAXOS_PROPOSE_REQUEST, S1, S1, first);
    deliver(&w, PAXOS_PROPOSE_REQUEST, S1, S2, first);
    duplicate(&w, PAXOS_PROPOSE_RESPONSE, S2, S1, first);
    deliver(&w, PAXOS_PROPOSE_RESPONSE, S2, S1, first);
    assert(w.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_PROPOSE);
    assert(w.nodes[S1].attribute.proposer.success_count == 1);
    deliver(&w, PAXOS_PROPOSE_RESPONSE, S1, S1, first);

    deliver(&w, PAXOS_ACCEPT_REQUEST, S1, S2, first);
    duplicate(&w, PAXOS_ACCEPT_RESPONSE, S2, S1, first);
    duplicate(&w, PAXOS_ACCEPT_RESPONSE, S2, S1, first);
    assert(w.nodes[S1].attribute.proposer.success_count == 1);
    assert(w.decide_messages == 0 && !chosen(&w, 1, value("v1")));

    PaxosInt second = submit(&w, S1, value("v2"));
    assert(second != first && w.nodes[S1].attribute.proposer.n == 2);
    prepare_pair(&w, S1, second, S2, S1);
    assert(paxos_value_equals(w.nodes[S1].attribute.proposer.value, value("v1")));

    deliver(&w, PAXOS_ACCEPT_RESPONSE, S2, S1, first);
    assert(w.nodes[S1].attribute.proposer.success_count == 0);
    deliver(&w, PAXOS_ACCEPT_REQUEST, S1, S1, second);
    deliver(&w, PAXOS_ACCEPT_RESPONSE, S1, S1, second);
    assert(w.decide_messages == 0 && !chosen(&w, 2, value("v1")));
    deliver(&w, PAXOS_ACCEPT_REQUEST, S1, S2, second);
    deliver(&w, PAXOS_ACCEPT_RESPONSE, S2, S1, second);
    assert(w.decide_messages == NODE_COUNT && w.broadcasts_certified);
    assert(chosen(&w, 2, value("v1")));
    drain(&w);
    destroy(&w);
    puts("duplicates counted once; old-session ACK ignored; first Decide broadcast certified at (2, v1)");
}

static void check_validity(void)
{
    World w;
    init(&w, paxos_nil(), paxos_nil());
    for (int peer = 0; peer < NODE_COUNT; ++peer) {
        fire(&w, peer);
    }
    assert(w.pending_count == 0 && w.history_count == 0 && w.proposed == 0);

    PaxosInt first = submit(&w, S1, value("v2"));
    prepare_pair(&w, S1, first, S1, S2);
    accept_pair(&w, S1, first, S1, S2);
    drain(&w);

    PaxosInt second = submit(&w, S2, value("v1"));
    prepare_pair(&w, S2, second, S1, S2);
    accept_pair(&w, S2, second, S1, S2);
    drain(&w);

    assert(w.proposed == 3 && w.values_valid);
    assert(w.history_count == 2 && w.learn_deliveries == 2 * NODE_COUNT);
    assert(chosen(&w, 1, value("v2")) && chosen(&w, 2, value("v2")));
    for (int peer = 0; peer < NODE_COUNT; ++peer) {
        assert(learned(&w, peer, value("v2")));
    }
    destroy(&w);
    puts("nil timers emitted nothing; both ballots accepted and learned previously proposed v2");
}

static void check_successor_ownership(void)
{
    World w;
    init(&w, value("v1"), paxos_nil());
    PaxosInt session = fire(&w, S1);
    to_all(&w, PAXOS_PROPOSE_REQUEST, S1, session);
    deliver(&w, PAXOS_PROPOSE_RESPONSE, S1, S1, session);
    size_t second = find(&w, PAXOS_PROPOSE_RESPONSE, S2, S1, session);
    assert(deliver_index(&w, second, false, WAIT) == 2);
    assert(w.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_PROPOSE);
    assert(w.nodes[S1].attribute.proposer.responses[S1]);
    assert(w.nodes[S1].attribute.proposer.responses[S2]);
    assert(!w.nodes[S1].attribute.proposer.responses[S3]);
    assert(deliver(&w, PAXOS_PROPOSE_RESPONSE, S3, S1, session) == 1);
    assert(w.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);

    to_all(&w, PAXOS_ACCEPT_REQUEST, S1, session);
    deliver(&w, PAXOS_ACCEPT_RESPONSE, S1, S1, session);
    assert(deliver(&w, PAXOS_ACCEPT_RESPONSE, S2, S1, session) == 2);
    assert(w.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_DECIDE);
    assert(!w.nodes[S1].attribute.proposer.responses[S1]);
    uint64_t state_hash = paxos_server_hash(&w.nodes[S1]);
    PaxosServer copy;
    bool equal;
    assert(paxos_server_copy(&w.nodes[S1], &copy) == PAXOS_OK);
    assert(paxos_server_equals(&w.nodes[S1], &copy, &equal) == PAXOS_OK && equal);
    assert(state_hash == paxos_server_hash(&copy));
    paxos_server_free(&copy);

    duplicate(&w, PAXOS_DECIDE_REQUEST, S1, S2, session);
    drain(&w);
    destroy(&w);
    puts("both fork choices survived freeing their sibling; copies and hashes completed");
}

static void check_diagnostic_equality(void)
{
    World w;
    init(&w, value("v1"), value("v2"));
    PaxosInt first = fire(&w, S1);
    duplicate(&w, PAXOS_PROPOSE_REQUEST, S1, S3, first);
    deliver(&w, PAXOS_PROPOSE_RESPONSE, S3, S1, first);
    duplicate(&w, PAXOS_PROPOSE_REQUEST, S1, S3, first);
    PaxosMessage old = peek(&w, PAXOS_PROPOSE_RESPONSE, S3, S1, first);
    deliver(&w, PAXOS_PROPOSE_RESPONSE, S3, S1, first);
    deliver(&w, PAXOS_PROPOSE_REQUEST, S1, S2, first);
    PaxosInt second = fire(&w, S2);
    deliver(&w, PAXOS_PROPOSE_REQUEST, S2, S3, second);
    deliver(&w, PAXOS_PROPOSE_REQUEST, S1, S3, first);
    PaxosMessage newer = peek(&w, PAXOS_PROPOSE_RESPONSE, S3, S1, first);
    assert(!old.data.propose_response.ok && !newer.data.propose_response.ok);
    assert(old.data.propose_response.n_p == 1 && newer.data.propose_response.n_p == 2);
    assert(paxos_message_equals(&old, &newer));
    assert(paxos_message_hash(&old) != paxos_message_hash(&newer));
    drain(&w);
    destroy(&w);

    init(&w, value("v1"), paxos_nil());
    first = fire(&w, S1);
    prepare_pair(&w, S1, first, S1, S2);
    accept_pair(&w, S1, first, S1, S2);
    PaxosServer before;
    assert(paxos_server_copy(&w.nodes[S2], &before) == PAXOS_OK);
    deliver(&w, PAXOS_DECIDE_REQUEST, S1, S2, first);
    bool equal;
    assert(paxos_server_equals(&before, &w.nodes[S2], &equal) == PAXOS_OK && equal);
    assert(paxos_server_hash(&before) != paxos_server_hash(&w.nodes[S2]));
    paxos_server_free(&before);
    drain(&w);
    destroy(&w);
    puts("equal prepare rejections had different hashes; a newly learned state compared equal but hashed differently");
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if (strcmp(argv[1], "learn") == 0) {
        check_learn_certificate();
    } else if (strcmp(argv[1], "broadcast") == 0) {
        check_broadcast_certificate();
    } else if (strcmp(argv[1], "validity") == 0) {
        check_validity();
    } else if (strcmp(argv[1], "diagnostics") == 0) {
        check_diagnostic_equality();
    } else {
        assert(strcmp(argv[1], "ownership") == 0);
        check_successor_ownership();
    }
    return 0;
}
