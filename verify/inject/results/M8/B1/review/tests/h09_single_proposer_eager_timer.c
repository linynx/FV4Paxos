/* H9 (Q7/Q8): only s1 ever times out and every message is delivered, but the
   timer (remaining time 0, no back-off) fires after s1's Prepares are
   delivered and before the PrepareResponses arrive. The new session makes the
   late responses stale (handle_reply line 432), so no round ever completes. */
#include "world.h"
#define PREP PAXOS_PROPOSE_REQUEST
#define PREPR PAXOS_PROPOSE_RESPONSE
int main(int argc, char **argv)
{
    int rounds = argc > 1 ? atoi(argv[1]) : 100;
    World *w = world_new(paxos_string(paxos_text("v1")), paxos_nil(), paxos_nil(), 0);
    for (int r = 0; r < rounds; r++) {
        timer(w, 0, 0);
        /* deliver all pending PrepareResponses from the previous session (stale) */
        for (int i = 0; i < w->np;) {
            if (w->pool[i].kind == PREPR) deliver_idx(w, i, 0, 0); else i++;
        }
        /* deliver this session's Prepares; their responses stay in flight */
        for (int i = 0; i < w->np;) {
            if (w->pool[i].kind == PREP) deliver_idx(w, i, 0, 0); else i++;
        }
    }
    PaxosProposer *p = &w->node[0].attribute.proposer;
    printf("  after %d timeouts: s1 n=%lld session=%lld phase=%s, pending messages=%d, accepts=%d\n", rounds,
           (long long)p->n, (long long)p->session_id, paxos_phase_name(p->phase), w->np, w->nacc);
    summary(w, "H9");
    int learned = w->node[0].attribute.agreed_value.kind != PAXOS_VALUE_NIL;
    printf("RESULT: %s\n", (!learned && w->nacc == 0) ? "confirmed (single eager proposer never completes a round)" : "refuted");
    world_free(w);
    return 0;
}
