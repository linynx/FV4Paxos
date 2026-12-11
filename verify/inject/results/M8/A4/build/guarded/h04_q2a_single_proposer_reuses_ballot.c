/* H4 (Q2a): a single proposer reuses its proposal number. paxos_start_propose
 * derives n from the node's own acceptor n_p, which only grows when the node's
 * PREPARE to itself is delivered. While that self-message is still pending, a
 * new proposal submitted with paxos_send_command gets the same n = 1 in a new
 * session; the acceptors promise again (1 >= 1, nothing accepted yet) and both
 * ACCEPT(1,v1) and ACCEPT(1,v2) are accepted by {s2,s3}. */
#include "guard.h"

enum { S1 = 0, S2 = 1, S3 = 2 };

int main(void)
{
    h_init_globals();
    World *w = world_new(V1, VNIL, VNIL, 1);
    printf("H4: single proposer, ballot reuse after send_command\n");
    fire_timer(w, S1);                                        /* session 1: PREPARE(1) */
    deliver_s(w, PAXOS_PROPOSE_REQUEST, S1, S2, 1, 0);
    deliver_s(w, PAXOS_PROPOSE_REQUEST, S1, S3, 1, 0);
    deliver_s(w, PAXOS_PROPOSE_RESPONSE, S2, S1, 1, 0);
    deliver_s(w, PAXOS_PROPOSE_RESPONSE, S3, S1, 1, 0);       /* -> ACCEPT(1,v1) session 1 */
    printf("  s1 own n_p=%" PRId64 " (its PREPARE to itself is still pending)\n", w->node[S1].attribute.n_p);
    send_command(w, S1, V2);                                  /* session 2: PREPARE(1) again */
    printf("  s1 proposer n=%" PRId64 " session=%" PRId64 "\n", w->node[S1].attribute.proposer.n,
           w->node[S1].attribute.proposer.session_id);
    deliver_s(w, PAXOS_PROPOSE_REQUEST, S1, S2, 2, 0);        /* 1 >= 1: promise again */
    deliver_s(w, PAXOS_PROPOSE_REQUEST, S1, S3, 2, 0);
    deliver_s(w, PAXOS_PROPOSE_RESPONSE, S2, S1, 2, 0);
    deliver_s(w, PAXOS_PROPOSE_RESPONSE, S3, S1, 2, 0);       /* -> ACCEPT(1,v2) session 2 */
    deliver_s(w, PAXOS_ACCEPT_REQUEST, S1, S2, 1, 0);         /* (1,v1) */
    deliver_s(w, PAXOS_ACCEPT_REQUEST, S1, S3, 1, 0);         /* (1,v1) chosen */
    deliver_if_sent(w, PAXOS_ACCEPT_REQUEST, S1, S2, 2, 0);         /* (1,v2) */
    deliver_if_sent(w, PAXOS_ACCEPT_REQUEST, S1, S3, 2, 0);         /* (1,v2) chosen */
    /* honour exactly-once delivery of the pending self messages, then finish */
    deliver_all(w, 0, 1000);
    print_state(w, "final");
    int rc = w->viol[P_Q2A] ? 1 : 0;
    print_violations(w);
    printf("RESULT H4: Q2a %s\n", rc ? "VIOLATED" : "held");
    world_free(w);
    return rc;
}
