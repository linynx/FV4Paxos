/*
 * U1 (unusual, state-space tooling): paxos_server_equals (paxos.c:524-556)
 * ignores agreed_value, session_id and the peer list, while
 * paxos_server_hash (hash.c:119-176) includes agreed_value and session_id.
 * paxos_message_equals ignores PrepareResp.n_p (paxos.c:498-503) while
 * paxos_message_hash includes it (hash.c:88).
 *
 * Consequences checked here: (a) a decided and an undecided node compare
 * equal; (b) two nodes that differ only in session_id compare equal although
 * they react differently to the same reply; (c) equal objects with different
 * hashes (equals/hash contract broken).
 */
#include "harness.h"

int main(void)
{
    h_init_addrs();
    PaxosServer a, b;
    paxos_new_server(&a, ADDR, 3, 0, V("v1"));
    paxos_new_server(&b, ADDR, 3, 0, V("v1"));
    b.attribute.agreed_value = V("v1");
    bool eq = false;
    paxos_server_equals(&a, &b, &eq);
    printf("(a) undecided vs decided(v1): equals=%d hash_equal=%d\n", eq,
           paxos_server_hash(&a) == paxos_server_hash(&b));

    PaxosServer c, d;
    paxos_new_server(&c, ADDR, 3, 0, V("v1"));
    paxos_new_server(&d, ADDR, 3, 0, V("v1"));
    c.attribute.proposer.phase = PAXOS_PHASE_PROPOSE;
    d.attribute.proposer.phase = PAXOS_PHASE_PROPOSE;
    c.attribute.proposer.n = d.attribute.proposer.n = 1;
    c.attribute.proposer.value = d.attribute.proposer.value = V("v1");
    c.attribute.proposer.session_id = 1;
    d.attribute.proposer.session_id = 2;
    paxos_server_equals(&c, &d, &eq);
    printf("(b) session 1 vs session 2: equals=%d hash_equal=%d\n", eq,
           paxos_server_hash(&c) == paxos_server_hash(&d));
    PaxosMessage r = {.kind = PAXOS_PROPOSE_RESPONSE, .from = ADDR[1], .to = ADDR[0], .session_id = 1};
    r.data.propose_response.ok = true;
    PaxosSuccessors oc, od;
    paxos_message_handler(&c, &r, &oc);
    paxos_message_handler(&d, &r, &od);
    printf("    same reply (session 1): success_count after = %lld vs %lld\n",
           (long long)oc.nodes[0].attribute.proposer.success_count,
           (long long)od.nodes[0].attribute.proposer.success_count);

    PaxosMessage m1 = r, m2 = r;
    m1.data.propose_response.n_p = 0;
    m2.data.propose_response.n_p = 7;
    printf("(c) PrepareResp differing only in n_p: equals=%d hash_equal=%d\n", paxos_message_equals(&m1, &m2),
           paxos_message_hash(&m1) == paxos_message_hash(&m2));
    return 0;
}
