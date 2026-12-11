/*
 * t14_equals_hash.c - H14 (Q2b/Q4/Q7 as seen by a state-space checker):
 * paxos_server_equals (paxos.c:532-564) ignores agreed_value,
 * proposer.session_id and the peer list, while paxos_server_hash
 * (hash.c:119-176) includes them and also the timer's address.
 * paxos_message_equals ignores n_p of ProposeResponse (paxos.c:507-511).
 *
 * Checks, on reachable states only:
 *  A. a decided and an undecided state compare equal;
 *  B. two states that compare equal react differently to the same message
 *     (session_id is ignored by equals but used by handle_reply);
 *  C. equal states get different hashes (hash/equals contract is one-way);
 *  D. the server hash contains a process-specific pointer.
 */
#include "harness.h"

int main(void)
{
    h_init();
    h_verbose = 0;

    /* A: s2 before and after learning v1 (nothing else changes on s2). */
    World w;
    PaxosValue init[NN] = {V1, VNIL, VNIL};
    w_init(&w, init);
    w_timer(&w, 0, 0);
    while (w.pool.n > 0 && w_find(&w, PAXOS_DECIDE_REQUEST, 0, 1) < 0) w_deliver(&w, 0, 0, false);
    PaxosServer before;
    paxos_server_copy(&w.node[1], &before);
    must_deliver(&w, PAXOS_DECIDE_REQUEST, 0, 1, 0);
    bool eq = false;
    paxos_server_equals(&before, &w.node[1], &eq);
    printf("  A: s2 agreed %s -> %s, equals=%d, hash %016" PRIx64 " vs %016" PRIx64 "\n",
           vname(before.attribute.agreed_value), vname(w.node[1].attribute.agreed_value), eq,
           paxos_server_hash(&before), paxos_server_hash(&w.node[1]));
    CHECK(eq, "A: undecided s2 and decided s2 compare equal");
    CHECK(paxos_server_hash(&before) != paxos_server_hash(&w.node[1]), "C: ...but their hashes differ");
    paxos_server_free(&before);
    w_free(&w);

    /* B: s1 after timer (session 1, n=1, v1) vs s1 after timer + command(v1) (session 2, n=1, v1). */
    w_init(&w, init);
    w_timer(&w, 0, 0);
    PaxosServer a;
    paxos_server_copy(&w.node[0], &a);
    w_command(&w, 0, V1);
    PaxosServer *b = &w.node[0];
    paxos_server_equals(&a, b, &eq);
    CHECK(eq && a.attribute.proposer.session_id == 1 && b->attribute.proposer.session_id == 2,
          "B: session 1 and session 2 states compare equal");
    PaxosMessage resp = {.kind = PAXOS_PROPOSE_RESPONSE, .from = PEERS[1], .to = PEERS[0], .session_id = 1};
    resp.data.propose_response.ok = true; /* what s2 answers to session 1's ProposeReq(1) */
    PaxosSuccessors sa, sb;
    paxos_message_handler(&a, &resp, &sa);
    paxos_message_handler(b, &resp, &sb);
    printf("  B: same ProposeResp(sess=1, ok) -> state a: ok=%" PRId64 "/%" PRId64 ", state b: ok=%" PRId64
           "/%" PRId64 "\n",
           sa.nodes[0].attribute.proposer.success_count, sa.nodes[0].attribute.proposer.response_count,
           sb.nodes[0].attribute.proposer.success_count, sb.nodes[0].attribute.proposer.response_count);
    CHECK(sa.nodes[0].attribute.proposer.response_count == 1 && sb.nodes[0].attribute.proposer.response_count == 0,
          "B: the 'equal' states react differently to the same message");
    paxos_successors_free(&sa);
    paxos_successors_free(&sb);
    paxos_server_free(&a);

    /* Message equality ignores n_p of ProposeResponse while the hash uses it. */
    PaxosMessage r1 = resp, r2 = resp;
    r1.data.propose_response.n_p = 3;
    r2.data.propose_response.n_p = 4;
    CHECK(paxos_message_equals(&r1, &r2) && paxos_message_hash(&r1) != paxos_message_hash(&r2),
          "C: ProposeResps differing only in n_p are equal but hash differently");

    /* D: pointer inside the hash. */
    printf("  D: timer object at %p, server hash %016" PRIx64 "\n", (const void *)paxos_next_timer(&w.node[1]),
           paxos_server_hash(&w.node[1]));
    w_free(&w);
    return finish("t14_equals_hash");
}
