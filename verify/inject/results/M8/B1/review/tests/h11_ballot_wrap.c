/* H11 (Q1, Q7): paxos_start_propose computes n_p + 1 and session_id + 1 via
   next_int, which wraps INT64_MAX to INT64_MIN instead of overflowing. Check
   that no UB fires under UBSan and show the consequence: the wrapped ballot is
   below every promise, so the proposer can never win again. The state is
   forced by writing the public struct fields; it is not reachable from the
   initial state in any feasible number of steps. */
#include "world.h"
#include <stdint.h>
#define PREP PAXOS_PROPOSE_REQUEST
int main(void)
{
    World *w = world_new(paxos_string(paxos_text("v1")), paxos_nil(), paxos_nil(), 0);
    for (int i = 0; i < 3; i++) w->node[i].attribute.n_p = INT64_MAX;
    w->node[0].attribute.proposer.session_id = INT64_MAX;
    timer(w, 0, 0);
    PaxosProposer *p = &w->node[0].attribute.proposer;
    printf("  after timer: n=%lld session=%lld\n", (long long)p->n, (long long)p->session_id);
    int okc = 0;
    deliver(w, PREP, 0, 1, 0, 0);
    deliver(w, PREP, 0, 2, 0, 0);
    deliver(w, PREP, 0, 0, 0, 0);
    for (int i = 0; i < w->np; i++) okc += w->pool[i].data.propose_response.ok;
    printf("  promises granted for the wrapped ballot: %d of 3\n", okc);
    /* hash/equality on extreme values */
    printf("  hash(s1)=%llu\n", (unsigned long long)paxos_server_hash(&w->node[0]));
    printf("RESULT: no UB reported (Q1 holds here); wrapped ballot n=%lld gets %d promises\n", (long long)p->n, okc);
    world_free(w);
    return 0;
}
