/* H5 (Q5b/Q2a precondition): a duplicated PrepareResponse is NOT double
   counted (responses[from] guard at handle_reply line 443). Also checks that
   a duplicated PrepareRequest yields a second response with ok=false. */
#include "world.h"
#define PREP PAXOS_PROPOSE_REQUEST
#define PREPR PAXOS_PROPOSE_RESPONSE
int main(void)
{
    World *w = world_new(paxos_string(paxos_text("v1")), paxos_nil(), paxos_nil(), 1);
    timer(w, 0, 0);
    deliver(w, PREP, 0, 1, 1, 0);         /* dup request to s2 */
    deliver(w, PREP, 0, 1, 0, 0);
    int ok1 = w->pool[find_msg(w, PREPR, 1, 0)].data.propose_response.ok;
    deliver(w, PREPR, 1, 0, 1, 0);        /* dup the first (ok) response */
    deliver(w, PREPR, 1, 0, 0, 0);        /* the copy (ok)   */
    deliver(w, PREPR, 1, 0, 0, 0);        /* the second response (ok=false) */
    PaxosProposer *p = &w->node[0].attribute.proposer;
    printf("  first response ok=%d; s1 phase=%s success_count=%lld response_count=%lld\n", ok1,
           paxos_phase_name(p->phase), (long long)p->success_count, (long long)p->response_count);
    int bug = p->phase != PAXOS_PHASE_PROPOSE || p->success_count != 1;
    printf("RESULT: %s\n", bug ? "confirmed (prepare double counting)" : "refuted (prepare responses are de-duplicated)");
    world_free(w);
    return 0;
}
