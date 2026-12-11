/*
 * U6 (unusual): paxos.h:136-139 says server copies "own independent response
 * bits and outboxes", but paxos_server_copy (paxos.c:95-105) neither copies
 * the outbox (it is reset to empty) nor the response bits (shared, H1-H5).
 * Check: copy a timer successor whose outbox still holds its 3 Prepares.
 */
#include "harness.h"

int main(void)
{
    h_init_addrs();
    PaxosServer s;
    paxos_new_server(&s, ADDR, 3, 0, V("v1"));
    PaxosSuccessors out;
    paxos_trigger_timer(&s, &out);
    PaxosServer c;
    PaxosStatus st = paxos_server_copy(&out.nodes[0], &c);
    printf("status=%d original outbox=%zu copy outbox=%zu; response bits shared=%s\n", st,
           out.nodes[0].response.count, c.response.count,
           c.attribute.proposer.responses == out.nodes[0].attribute.proposer.responses ? "yes" : "no");
    return 0;
}
