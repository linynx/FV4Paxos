#include "scheduler.h"

static void conflicting_rounds(World *w, bool reverse)
{
    init(w, value("v1"), value("v2"));

    PaxosInt first = fire(w, S1);
    assert(w->nodes[S1].attribute.proposer.n == 1);
    prepare_pair(w, S1, first, S1, S2);
    deliver(w, PAXOS_ACCEPT_REQUEST, S1, S1, first);
    deliver(w, PAXOS_ACCEPT_RESPONSE, S1, S1, first);
    assert(!chosen(w, 1, value("v1")));

    PaxosInt second = fire(w, S2);
    assert(w->nodes[S2].attribute.proposer.n == 2);
    prepare_pair(w, S2, second, S2, S3);
    accept_pair(w, S2, second, S2, S3);
    assert(chosen(w, 2, value("v2")));
    deliver(w, PAXOS_DECIDE_REQUEST, S2, S2, second);
    assert(learned(w, S2, value("v2")));

    PaxosInt third = fire(w, S2);
    assert(w->nodes[S2].attribute.proposer.n == 3);
    deliver(w, PAXOS_PROPOSE_REQUEST, S2, S1, third);
    deliver(w, PAXOS_PROPOSE_REQUEST, S2, S2, third);
    PaxosMessage low = peek(w, PAXOS_PROPOSE_RESPONSE, S1, S2, third);
    PaxosMessage high = peek(w, PAXOS_PROPOSE_RESPONSE, S2, S2, third);
    assert(low.data.propose_response.ok && low.data.propose_response.n_a == 1);
    assert(paxos_value_equals(low.data.propose_response.v_a, value("v1")));
    assert(high.data.propose_response.ok && high.data.propose_response.n_a == 2);
    assert(paxos_value_equals(high.data.propose_response.v_a, value("v2")));

    deliver(w, PAXOS_PROPOSE_RESPONSE, reverse ? S2 : S1, S2, third);
    deliver(w, PAXOS_PROPOSE_RESPONSE, reverse ? S1 : S2, S2, third);
    assert(w->nodes[S2].attribute.proposer.n_a_max == (reverse ? 2 : 1));
    accept_pair(w, S2, third, S1, S2);
}

static void check_conflicting_choices(void)
{
    World w;
    conflicting_rounds(&w, false);
    assert(chosen(&w, 2, value("v2")) && chosen(&w, 3, value("v1")));
    destroy(&w);

    conflicting_rounds(&w, true);
    assert(chosen(&w, 3, value("v2")) && !chosen_value(&w, value("v1")));
    destroy(&w);
    puts("v2 chosen at ballot 2 and v1 at ballot 3; reversed replies choose v2 at ballot 3");
}

static void check_conflicting_learns(void)
{
    World w;
    conflicting_rounds(&w, false);
    PaxosInt third = w.nodes[S2].attribute.proposer.session_id;
    deliver(&w, PAXOS_DECIDE_REQUEST, S2, S1, third);
    assert(learned(&w, S1, value("v1")) && learned(&w, S2, value("v2")));
    assert(w.broadcasts_certified && w.learns_certified);
    destroy(&w);
    puts("s1 learned v1 while s2 still held v2; both learns were certified");
}

static void check_changed_decision(void)
{
    World w;
    conflicting_rounds(&w, false);
    assert(learned(&w, S2, value("v2")));
    deliver(&w, PAXOS_DECIDE_REQUEST, S2, S2, w.nodes[S2].attribute.proposer.session_id);
    assert(learned(&w, S2, value("v1")));
    destroy(&w);
    puts("s2 changed agreed_value from v2 to v1 on its second DecideRequest");
}

static void check_equal_ballot(void)
{
    World w;
    init(&w, value("v1"), value("v2"));
    PaxosInt left = fire(&w, S1);
    PaxosInt right = fire(&w, S2);
    assert(w.nodes[S1].attribute.proposer.n == 1 && w.nodes[S2].attribute.proposer.n == 1);

    deliver(&w, PAXOS_PROPOSE_REQUEST, S1, S1, left);
    deliver(&w, PAXOS_PROPOSE_REQUEST, S2, S2, right);
    deliver(&w, PAXOS_PROPOSE_REQUEST, S1, S3, left);
    deliver(&w, PAXOS_PROPOSE_REQUEST, S2, S3, right);
    deliver(&w, PAXOS_PROPOSE_REQUEST, S1, S2, left);
    deliver(&w, PAXOS_PROPOSE_REQUEST, S2, S1, right);
    from_all(&w, PAXOS_PROPOSE_RESPONSE, S2, right);
    from_all(&w, PAXOS_PROPOSE_RESPONSE, S1, left);
    assert(w.nodes[S2].attribute.proposer.phase == PAXOS_PHASE_PROPOSE);
    assert(w.nodes[S2].attribute.proposer.success_count == 1);
    assert(w.nodes[S1].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
    assert(w.pending_count == NODE_COUNT);
    drain(&w);
    assert(chosen(&w, 1, value("v1")) && !chosen_value(&w, value("v2")));
    destroy(&w);
    puts("both proposed ballot 1; s2 got one promise and only s1 entered accept");
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if (strcmp(argv[1], "chosen") == 0) {
        check_conflicting_choices();
    } else if (strcmp(argv[1], "learned") == 0) {
        check_conflicting_learns();
    } else if (strcmp(argv[1], "stability") == 0) {
        check_changed_decision();
    } else {
        assert(strcmp(argv[1], "equal-ballot") == 0);
        check_equal_ballot();
    }
    return 0;
}
