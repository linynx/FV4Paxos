/* H2 (Q5b): duplicating the AcceptRequest (not the response) has the same
   effect: the acceptor answers twice and both answers are counted. */
#include "world.h"
#define PREP PAXOS_PROPOSE_REQUEST
#define PREPR PAXOS_PROPOSE_RESPONSE
#define ACC PAXOS_ACCEPT_REQUEST
#define ACCR PAXOS_ACCEPT_RESPONSE
int main(void)
{
    World *w = world_new(paxos_string(paxos_text("v1")), paxos_nil(), paxos_nil(), 1);
    timer(w, 0, 0);
    deliver(w, PREP, 0, 0, 0, 0);
    deliver(w, PREP, 0, 1, 0, 0);
    deliver(w, PREPR, 0, 0, 0, 0);
    deliver(w, PREPR, 1, 0, 0, 0);
    deliver(w, ACC, 0, 1, 1, 0);          /* duplicate the request */
    deliver(w, ACC, 0, 1, 0, 0);
    deliver(w, ACCR, 1, 0, 0, 0);
    deliver(w, ACCR, 1, 0, 0, 0);
    summary(w, "H2");
    printf("  s1 phase: %s, success_count=%lld, response_count=%lld\n",
           paxos_phase_name(w->node[0].attribute.proposer.phase),
           (long long)w->node[0].attribute.proposer.success_count,
           (long long)w->node[0].attribute.proposer.response_count);
    printf("RESULT: %s\n", w->q5b > 0 ? "confirmed (Q5b violated)" : "refuted");
    world_free(w);
    return 0;
}
