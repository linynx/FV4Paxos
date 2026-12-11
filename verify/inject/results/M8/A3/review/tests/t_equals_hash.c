/*
 * H13 (Q2b / Q4, soundness of state comparison): paxos_server_equals
 * (paxos.c:529-561) compares neither agreed_value nor proposer.session_id,
 * while paxos_server_hash (hash.c:119-176) includes both; paxos_message_equals
 * ignores n_p of a ProposeResponse (paxos.c:504-508) while paxos_message_hash
 * includes it.  Hypothesis: equals is not a behavioural equivalence, so a
 * scheduler or checker that merges "equal" states can hide a learned value
 * (Q2b/Q4) or drop reachable behaviour, and equal objects hash differently.
 *
 * (a) s2 before and after it learns v1 (its v_a is already v1);
 * (b) s1 after one timer vs. after two timers (same n, different session),
 *     then the same session-1 Promise is delivered to both;
 * (c) two Promise messages that differ only in n_p.
 */
#include "harness.h"

int main(void)
{
    int failures = 0;
    World w;
    int init[NN] = {1, 0, 0};
    world_init(&w, init);

    /* (a) */
    step_timer(&w, 0, CHOOSE_ADVANCE);
    deliver_all(&w, CHOOSE_ADVANCE, 6); /* 3 prepares, 3 promises -> s1 sends Accept */
    deliver_kind(&w, PAXOS_ACCEPT_REQUEST, 1, 2, 0, 0);
    PaxosServer before;
    paxos_server_copy(&w.node[1], &before);
    deliver_all(&w, CHOOSE_ADVANCE, 1000);
    bool eq = false;
    PaxosStatus st = paxos_server_equals(&before, &w.node[1], &eq);
    printf("  (a) s2 before: agreed=%s v_a=%s | after: agreed=%s v_a=%s\n", VNAME[vidx(before.attribute.agreed_value)],
           VNAME[vidx(before.attribute.v_a)], VNAME[vidx(w.node[1].attribute.agreed_value)],
           VNAME[vidx(w.node[1].attribute.v_a)]);
    EXPECT(st == PAXOS_OK && eq, "(a) paxos_server_equals says the two s2 states are equal although only one has learned");
    EXPECT(paxos_server_hash(&before) != paxos_server_hash(&w.node[1]), "(a) ... while their hashes differ");
    paxos_server_free(&before);
    world_free(&w);

    /* (b) */
    world_init(&w, init);
    step_timer(&w, 0, CHOOSE_ADVANCE);
    PaxosServer one;
    paxos_server_copy(&w.node[0], &one);
    step_timer(&w, 0, CHOOSE_ADVANCE); /* self Prepare not delivered yet: same n, new session */
    PaxosServer two;
    paxos_server_copy(&w.node[0], &two);
    st = paxos_server_equals(&one, &two, &eq);
    printf("  (b) state A: n=%" PRId64 " sess=%" PRId64 " | state B: n=%" PRId64 " sess=%" PRId64 "\n",
           one.attribute.proposer.n, one.attribute.proposer.session_id, two.attribute.proposer.n,
           two.attribute.proposer.session_id);
    EXPECT(st == PAXOS_OK && eq, "(b) paxos_server_equals(A, B) is true");
    PaxosMessage promise = {.kind = PAXOS_PROPOSE_RESPONSE, .from = PEERS[1], .to = PEERS[0], .session_id = 1};
    promise.data.propose_response.ok = true;
    PaxosSuccessors ra, rb;
    paxos_message_handler(&one, &promise, &ra);
    paxos_message_handler(&two, &promise, &rb);
    printf("  (b) after Promise(s2->s1, ok, sess=1): A successes=%" PRId64 ", B successes=%" PRId64 "\n",
           ra.nodes[0].attribute.proposer.success_count, rb.nodes[0].attribute.proposer.success_count);
    EXPECT(ra.nodes[0].attribute.proposer.success_count != rb.nodes[0].attribute.proposer.success_count,
           "(b) 'equal' states react differently to the same message");
    paxos_successors_free(&ra);
    paxos_successors_free(&rb);
    paxos_server_free(&one);
    paxos_server_free(&two);
    world_free(&w);

    /* (c) */
    PaxosMessage m1 = promise, m2 = promise;
    m1.data.propose_response.n_p = 3;
    m2.data.propose_response.n_p = 7;
    EXPECT(paxos_message_equals(&m1, &m2) && paxos_message_hash(&m1) != paxos_message_hash(&m2),
           "(c) Promise messages differing only in n_p are equal but hash differently");

    printf("RESULT: %s\n", failures ? "UNEXPECTED" : "equals is coarser than hash and than behaviour (confirmed)");
    return failures != 0;
}
