/* H1 (Q2a) and H2 (Q2b), plus a Q4 side effect.
 * s1 starts with v1, s2 with nothing, s3 with v2. s1 gets v1 chosen by {s1,s2};
 * s3 then runs a higher round, receives s2's promise carrying (n_a=1, v_a=v1),
 * but still sends AcceptRequest(2, v2) because handle_reply never looks at v_a. */
#include "harness.h"

int main(void)
{
    Sys s;
    harness_globals();
    PaxosValue init[NNODES] = {V1, NIL_V, V2};
    sys_init(&s, init);
    s.verbose = 1;
    enum { S1, S2, S3 };

    /* round 1 by s1 (n=1, value v1) with quorum {s1,s2} */
    fire_timer(&s, S1);
    deliver(&s, PAXOS_PROPOSE_REQUEST, S1, S1, 0);
    deliver(&s, PAXOS_PROPOSE_REQUEST, S1, S2, 0);
    deliver(&s, PAXOS_PROPOSE_RESPONSE, S1, S1, 0);
    deliver(&s, PAXOS_PROPOSE_RESPONSE, S2, S1, 0); /* majority -> successor 0 = AcceptRequest */
    deliver(&s, PAXOS_ACCEPT_REQUEST, S1, S1, 0);
    deliver(&s, PAXOS_ACCEPT_REQUEST, S1, S2, 0);
    printf("v1 chosen at n=1: %d\n", chosen(&s, 1, 1));
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S1, S1, 0);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S2, S1, 0); /* majority -> DecideRequest(v1) */
    deliver(&s, PAXOS_DECIDE_REQUEST, S1, S1, 0);
    deliver(&s, PAXOS_DECIDE_REQUEST, S1, S2, 0);
    dump(&s, "after s1 decides v1 at s1,s2 (s1's messages to s3 still pending)");

    /* s3 round with n=1 (its own n_p is 0): only its self-promise lands */
    fire_timer(&s, S3);
    deliver(&s, PAXOS_PROPOSE_REQUEST, S3, S3, 0);
    deliver(&s, PAXOS_PROPOSE_RESPONSE, S3, S3, 0);
    drop(&s, PAXOS_PROPOSE_REQUEST, S3, S1);
    drop(&s, PAXOS_PROPOSE_REQUEST, S3, S2);
    /* retry: n = n_p + 1 = 2 */
    fire_timer(&s, S3);
    deliver(&s, PAXOS_PROPOSE_REQUEST, S3, S2, 0);
    deliver(&s, PAXOS_PROPOSE_REQUEST, S3, S3, 0);
    int k = find_msg(&s, PAXOS_PROPOSE_RESPONSE, S2, S3);
    const PaxosMessage *pr = &s.pool[k];
    printf("PromiseResponse s2->s3: ok=%d n_a=%lld v_a=%s\n", pr->data.propose_response.ok,
           (long long)pr->data.propose_response.n_a, vname(pr->data.propose_response.v_a));
    deliver(&s, PAXOS_PROPOSE_RESPONSE, S2, S3, 0);
    deliver(&s, PAXOS_PROPOSE_RESPONSE, S3, S3, 0); /* majority -> AcceptRequest */
    k = find_msg(&s, PAXOS_ACCEPT_REQUEST, S3, S2);
    printf("AcceptRequest s3->s2: n=%lld value=%s (s3 proposer n_a_max=%lld)\n",
           (long long)s.pool[k].data.accept_request.n, vname(s.pool[k].data.accept_request.value),
           (long long)s.node[S3].attribute.proposer.n_a_max);
    deliver(&s, PAXOS_ACCEPT_REQUEST, S3, S2, 0);
    deliver(&s, PAXOS_ACCEPT_REQUEST, S3, S3, 0);
    printf("v2 chosen at n=2: %d\n", chosen(&s, 2, 2));
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S2, S3, 0);
    deliver(&s, PAXOS_ACCEPT_RESPONSE, S3, S3, 0);
    deliver(&s, PAXOS_DECIDE_REQUEST, S3, S3, 0);
    dump(&s, "after s3 learns v2");
    int disagree = vid(s.node[S1].attribute.agreed_value) == 1 && vid(s.node[S3].attribute.agreed_value) == 2;
    printf("Q2b: s1.agreed=%s s3.agreed=%s -> %s\n", vname(s.node[S1].attribute.agreed_value),
           vname(s.node[S3].attribute.agreed_value), disagree ? "VIOLATED" : "ok");
    deliver(&s, PAXOS_DECIDE_REQUEST, S3, S2, 0);
    print_counters(&s);
    printf("RESULT: Q2a %s, Q2b %s, Q4 %s\n", s.q2a ? "VIOLATED" : "held", s.q2b ? "VIOLATED" : "held",
           s.q4 ? "VIOLATED" : "held");
    sys_free(&s);
    return 0;
}
