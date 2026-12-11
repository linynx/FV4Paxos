/*
 * H14 (Q2b, Q4 as checked by a state-space explorer): the equality used for
 * state de-duplication is not a congruence and disagrees with the hash.
 *  - paxos_server_equals (paxos.c:533-565) ignores agreed_value,
 *    proposer.session_id, the peer list and the outbox;
 *  - paxos_message_equals (paxos.c:507-512) ignores PrepareResponse.n_p;
 *  - paxos_server_hash / paxos_message_hash (hash.c) include those fields.
 * Hypothesis: (a) two servers that differ only in agreed_value compare equal,
 * so an explorer that merges equal states can lose a Q2b/Q4 violation;
 * (b) two servers that differ only in session_id compare equal yet react
 * differently to the same message; (c) equal objects have different hashes.
 */
#include "harness.h"

int main(void)
{
    harness_globals();
    int failures = 0;
    PaxosServer a, b;
    paxos_new_server(&a, PEERS, NN, 0, V1);
    paxos_new_server(&b, PEERS, NN, 0, V1);

    /* (a) agreed_value */
    b.attribute.agreed_value = V2;
    bool eq = false;
    paxos_server_equals(&a, &b, &eq);
    printf("(a) agreed_value nil vs v2: equals=%d hash_equal=%d\n", eq,
           paxos_server_hash(&a) == paxos_server_hash(&b));
    CHECK(eq, "expected equals to ignore agreed_value");
    b.attribute.agreed_value = VNIL;

    /* (b) session_id: start a round on both, then bump b's session. */
    paxos_server_free(&a);
    paxos_server_free(&b);
    paxos_new_server(&a, PEERS, NN, 0, V1);
    PaxosSuccessors ta, tb;
    paxos_trigger_timer(&a, &ta);               /* session 1, n=1 */
    PaxosServer *a1 = &ta.nodes[0];
    paxos_message_list_free(&a1->response);
    PaxosServer b1;
    paxos_server_copy(a1, &b1);
    b1.attribute.proposer.session_id = 2;       /* same everything else */
    paxos_server_equals(a1, &b1, &eq);
    PaxosMessage resp = {.kind = PAXOS_PROPOSE_RESPONSE, .from = PEERS[1], .to = PEERS[0],
                         .session_id = 1, .data.propose_response.ok = true};
    PaxosSuccessors ra, rb;
    paxos_message_handler(a1, &resp, &ra);
    paxos_message_handler(&b1, &resp, &rb);
    printf("(b) session 1 vs 2: equals=%d hash_equal=%d; after the same PrepareResponse(sess=1): success %" PRId64
           " vs %" PRId64 "\n", eq, paxos_server_hash(a1) == paxos_server_hash(&b1),
           ra.nodes[0].attribute.proposer.success_count, rb.nodes[0].attribute.proposer.success_count);
    CHECK(eq && ra.nodes[0].attribute.proposer.success_count != rb.nodes[0].attribute.proposer.success_count,
          "expected equal states with different behaviour");
    paxos_successors_free(&ra);
    paxos_successors_free(&rb);
    paxos_server_free(&b1);
    paxos_successors_free(&ta);
    (void)tb;

    /* (c) messages */
    PaxosMessage m1 = {.kind = PAXOS_PROPOSE_RESPONSE, .from = PEERS[2], .to = PEERS[0], .session_id = 3,
                       .data.propose_response = {.ok = false, .n_p = 4}};
    PaxosMessage m2 = m1;
    m2.data.propose_response.n_p = 9;
    printf("(c) PrepareResponse n_p 4 vs 9: equals=%d hash_equal=%d\n", paxos_message_equals(&m1, &m2),
           paxos_message_hash(&m1) == paxos_message_hash(&m2));
    CHECK(paxos_message_equals(&m1, &m2) && paxos_message_hash(&m1) != paxos_message_hash(&m2),
          "expected equal messages with different hashes");

    /* value hash collisions */
    PaxosValue s_nil = paxos_string(paxos_text("<nil>"));
    PaxosValue addr = paxos_address_value(paxos_text("v1"));
    PaxosMessage d1 = {.kind = PAXOS_DECIDE_REQUEST, .from = PEERS[0], .to = PEERS[1], .session_id = 1,
                       .data.decide_request.value = VNIL};
    PaxosMessage d2 = d1, d3 = d1, d4 = d1;
    d2.data.decide_request.value = s_nil;
    d3.data.decide_request.value = V1;
    d4.data.decide_request.value = addr;
    printf("    Decide(nil) vs Decide(\"<nil>\"): equals=%d hash_equal=%d; Decide(string v1) vs Decide(address v1): equals=%d hash_equal=%d\n",
           paxos_message_equals(&d1, &d2), paxos_message_hash(&d1) == paxos_message_hash(&d2),
           paxos_message_equals(&d3, &d4), paxos_message_hash(&d3) == paxos_message_hash(&d4));
    paxos_server_free(&a);
    printf("RESULT: %s\n", failures ? "not shown" : "CONFIRMED (equals is coarser than hash and not a congruence)");
    return failures ? 1 : 0;
}
