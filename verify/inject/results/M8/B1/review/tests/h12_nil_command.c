/* H12 (Q3, Q7): paxos_send_command with a nil value overwrites
   initial_value (line 281) and returns without proposing. Check that nil is
   never sent in an AcceptRequest / accepted / learned, and show the side effect:
   the node silently stops retrying on timeout. */
#include "world.h"
#define PREP PAXOS_PROPOSE_REQUEST
#define PREPR PAXOS_PROPOSE_RESPONSE
#define ACC PAXOS_ACCEPT_REQUEST
int main(void)
{
    World *w = world_new(paxos_string(paxos_text("v1")), paxos_nil(), paxos_nil(), 1);
    timer(w, 0, 0);
    deliver(w, PREP, 0, 0, 0, 0);
    deliver(w, PREP, 0, 1, 0, 0);
    command(w, 0, paxos_nil());           /* mid-round nil command */
    printf("  pool after nil command: %d messages; proposer value=%s initial=%s phase=%s\n", w->np,
           vstr(w->node[0].attribute.proposer.value), vstr(w->node[0].attribute.proposer.initial_value),
           paxos_phase_name(w->node[0].attribute.proposer.phase));
    deliver(w, PREPR, 0, 0, 0, 0);
    deliver(w, PREPR, 1, 0, 0, 0);
    int idx = find_msg(w, ACC, 0, 1);
    printf("  AcceptRequest value=%s\n", vstr(w->pool[idx].data.accept_request.value));
    /* drop everything else, then fire the timer: nothing is sent */
    while (w->np > 0) {
        if (node_of(w->pool[0].from) == node_of(w->pool[0].to)) deliver_idx(w, 0, 0, 0); else pool_remove(w, 0);
    }
    int before = w->np;
    timer(w, 0, 0);
    printf("  messages sent by timer after nil command: %d\n", w->np - before);
    summary(w, "H12");
    printf("RESULT: Q3 %s; retries disabled: %s\n", w->q3 ? "violated" : "holds (nil never accepted)",
           w->np == before ? "yes" : "no");
    world_free(w);
    return 0;
}
