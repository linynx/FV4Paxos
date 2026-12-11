/* H14 (checking infrastructure for Q2b/Q4/Q5a): paxos_server_equals ignores
   agreed_value, session_id, peers and the outbox; paxos_message_equals
   ignores PrepareResponse.n_p while paxos_message_hash includes it. A
   scheduler that de-duplicates states or messages with these functions can
   merge states that differ in exactly the fields the properties talk about. */
#include "world.h"
int main(void)
{
    World *w = world_new(paxos_string(paxos_text("v1")), paxos_nil(), paxos_nil(), 0);
    PaxosServer a, b;
    paxos_server_copy(&w->node[1], &a);
    paxos_server_copy(&w->node[1], &b);
    b.attribute.agreed_value = paxos_string(paxos_text("v2"));
    b.attribute.proposer.session_id = 7;
    bool eq = false;
    paxos_server_equals(&a, &b, &eq);
    printf("  server_equals(agreed nil/session 0 vs agreed v2/session 7) = %d; hash equal = %d\n", eq,
           paxos_server_hash(&a) == paxos_server_hash(&b));
    int srv = eq;
    PaxosMessage m1 = {.kind = PAXOS_PROPOSE_RESPONSE, .from = PEERS[1], .to = PEERS[0], .session_id = 1};
    m1.data.propose_response.ok = false;
    m1.data.propose_response.v_a = paxos_nil();
    PaxosMessage m2 = m1;
    m1.data.propose_response.n_p = 3;
    m2.data.propose_response.n_p = 4;
    int meq = paxos_message_equals(&m1, &m2);
    int heq = paxos_message_hash(&m1) == paxos_message_hash(&m2);
    printf("  message_equals(PrepareResp n_p=3 vs n_p=4) = %d; hash equal = %d\n", meq, heq);
    paxos_server_free(&a);
    paxos_server_free(&b);
    world_free(w);
    printf("RESULT: %s\n", (srv && meq && !heq) ? "confirmed (equality is coarser than the property-relevant state; equal messages hash differently)" : "refuted");
    return 0;
}
