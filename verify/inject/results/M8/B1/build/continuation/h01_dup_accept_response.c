/* H1 (Q5b, Q5a): a duplicated AcceptResponse is counted twice, so the
   proposer broadcasts DecideRequest after only one acceptor accepted. */
#include "world.h"
#define PREP PAXOS_PROPOSE_REQUEST
#define PREPR PAXOS_PROPOSE_RESPONSE
#define ACC PAXOS_ACCEPT_REQUEST
#define ACCR PAXOS_ACCEPT_RESPONSE
#define DEC PAXOS_DECIDE_REQUEST
int main(void)
{
    World *w = world_new(paxos_string(paxos_text("v1")), paxos_nil(), paxos_string(paxos_text("v2")), 1);
    timer(w, 0, 0);                       /* s1: Prepare(1) */
    deliver(w, PREP, 0, 0, 0, 0);
    deliver(w, PREP, 0, 1, 0, 0);
    deliver(w, PREPR, 0, 0, 0, 0);
    deliver(w, PREPR, 1, 0, 0, 0);        /* majority -> successor 0 = Accept(1,v1) */
    deliver(w, ACC, 0, 1, 0, 0);          /* only s2 accepts (1,v1) */
    deliver(w, ACCR, 1, 0, 1, 0);         /* deliver and keep a copy */
    printf("  s1 success_count after first AcceptResp: %lld\n", (long long)w->node[0].attribute.proposer.success_count);
    deliver(w, ACCR, 1, 0, 0, 0);         /* the duplicate */
    printf("  s1 phase after duplicate: %s\n", paxos_phase_name(w->node[0].attribute.proposer.phase));
    if (find_msg(w, DEC, 0, 1) >= 0)
        deliver(w, DEC, 0, 1, 0, 0);          /* s2 learns v1 */
    summary(w, "H1");
    int ok = w->q5b > 0 && w->q5a > 0;
    printf("RESULT: %s\n", ok ? "confirmed (Q5b and Q5a violated)" : "refuted");
    world_free(w);
    return 0;
}
