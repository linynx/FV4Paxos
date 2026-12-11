/*
 * Unusual behaviours of the equality / hash helpers used by a state-space
 * checker (not a property of the table, reported in the "unusual" section).
 *
 *   U1 text_equals (line 43) compares pointers, not bytes: two "v1" strings in
 *      different buffers are different values, although their hashes match.
 *   U2 paxos_server_equals (lines 533-565) ignores agreed_value, session_id,
 *      peers and the outbox, while paxos_server_hash includes agreed_value
 *      and session_id: equal servers can have different hashes, and a
 *      decided and an undecided node compare equal.
 *   U3 paxos_message_equals ignores ProposeResponse.n_p (line 508) while
 *      paxos_message_hash includes it.
 *   U4 paxos_server_equals is asymmetric when the response bitmaps differ in
 *      length (only the left length is iterated).
 *   U5 hash_value ignores the value kind: nil hashes like the string "<nil>",
 *      STRING and ADDRESS with the same bytes hash alike.
 */
#include "harness.h"

int main(void)
{
    harness_init_peers();
    static char other_v1[3] = {'v', '1', 0};
    PaxosValue a = val_of(1), b = paxos_string((PaxosString){other_v1, 2});
    PaxosMessage ma = {.kind = PAXOS_DECIDE_REQUEST, .from = PEERS[0], .to = PEERS[1]};
    PaxosMessage mb = ma;
    ma.data.decide_request.value = a;
    mb.data.decide_request.value = b;
    printf("U1 value_equals(\"v1\"@A, \"v1\"@B)=%d, message hashes equal=%d\n", paxos_value_equals(a, b),
           paxos_message_hash(&ma) == paxos_message_hash(&mb));

    PaxosServer x, y;
    paxos_new_server(&x, PEERS, NN, 0, val_of(1));
    paxos_server_copy(&x, &y);
    y.attribute.agreed_value = val_of(1);
    y.attribute.proposer.session_id = 42;
    bool eq = false;
    paxos_server_equals(&x, &y, &eq);
    printf("U2 undecided vs decided(session 42): equals=%d, hashes equal=%d\n", eq,
           paxos_server_hash(&x) == paxos_server_hash(&y));

    PaxosMessage r1 = {.kind = PAXOS_PROPOSE_RESPONSE, .from = PEERS[1], .to = PEERS[0], .session_id = 1};
    PaxosMessage r2 = r1;
    r1.data.propose_response.n_p = 3;
    r2.data.propose_response.n_p = 9;
    printf("U3 ProposeResponse n_p=3 vs n_p=9: equals=%d, hashes equal=%d\n", paxos_message_equals(&r1, &r2),
           paxos_message_hash(&r1) == paxos_message_hash(&r2));

    PaxosServer z;
    paxos_server_copy(&x, &z);
    z.attribute.proposer.responses[2] = true;
    size_t saved = x.attribute.proposer.responses_count;
    x.attribute.proposer.responses_count = 1;
    bool e1 = false, e2 = false;
    PaxosStatus s1 = paxos_server_equals(&x, &z, &e1);
    PaxosStatus s2 = paxos_server_equals(&z, &x, &e2);
    printf("U4 equals(x[1 bit], z[3 bits]) = %d (status %d), equals(z, x) = %d (status %d)\n", e1, (int)s1, e2,
           (int)s2);
    x.attribute.proposer.responses_count = saved;

    PaxosMessage n1 = ma, n2 = ma;
    n1.data.decide_request.value = paxos_nil();
    n2.data.decide_request.value = paxos_string(paxos_text("<nil>"));
    PaxosMessage k1 = ma, k2 = ma;
    k1.data.decide_request.value = paxos_string(PEERS[2]);
    k2.data.decide_request.value = paxos_address_value(PEERS[2]);
    printf("U5 hash(nil)==hash(\"<nil>\"): %d; hash(STRING s3)==hash(ADDRESS s3): %d, equals: %d\n",
           paxos_message_hash(&n1) == paxos_message_hash(&n2), paxos_message_hash(&k1) == paxos_message_hash(&k2),
           paxos_message_equals(&k1, &k2));

    paxos_server_free(&x);
    paxos_server_free(&y);
    paxos_server_free(&z);
    printf("RESULT: U1-U5 observed as described\n");
    return 0;
}
