/* H8 (Q3): validity. A command carrying nil sets initial_value = nil but
 * paxos_start_propose returns early, so the round already in flight keeps
 * proposer->value = v1; nil must never be accepted, chosen or learned, and the
 * nil-initial acceptors s2/s3 only ever accept values someone proposed.
 * (The random-walk part of this check is `explore ... nilcmd`.) */
#include "harness.h"

enum { S1 = 0, S2 = 1, S3 = 2 };

int main(void)
{
    h_init_globals();
    World *w = world_new(V1, VNIL, VNIL, 1);
    printf("H8: nil command in the middle of a round\n");
    fire_timer(w, S1);
    deliver(w, PAXOS_PROPOSE_REQUEST, S1, S1, 0);
    deliver(w, PAXOS_PROPOSE_REQUEST, S1, S2, 0);
    deliver(w, PAXOS_PROPOSE_RESPONSE, S1, S1, 0);
    deliver(w, PAXOS_PROPOSE_RESPONSE, S2, S1, 0);   /* -> ACCEPT(1, v1) */
    send_command(w, S1, VNIL);                       /* initial_value := nil, no new round */
    printf("  after nil command: initial=%s proposer.value=%s phase=%s pool=%zu\n",
           vname(w->node[S1].attribute.proposer.initial_value), vname(w->node[S1].attribute.proposer.value),
           paxos_phase_name(w->node[S1].attribute.proposer.phase), w->pool_count);
    deliver_all(w, 0, 1000);
    print_state(w, "after delivering everything");
    /* later timer firings are no-ops: no message is ever produced again */
    size_t before = w->pool_count;
    for (int i = 0; i < 5; i++) fire_timer(w, S1);
    printf("  messages produced by 5 further timer firings of s1: %zu\n", w->pool_count - before);
    bool nil_accepted = false;
    for (size_t i = 0; i < w->hist_count; i++)
        if (w->hist[i].v.kind == PAXOS_VALUE_NIL) nil_accepted = true;
    for (int i = 0; i < NN; i++)
        if (w->node[i].attribute.n_a > 0 && w->node[i].attribute.v_a.kind == PAXOS_VALUE_NIL) nil_accepted = true;
    int rc = (w->viol[P_Q3] || nil_accepted) ? 1 : 0;
    print_violations(w);
    printf("RESULT H8: Q3 %s (nil accepted: %s)\n", rc ? "VIOLATED" : "held", nil_accepted ? "yes" : "no");
    world_free(w);
    return rc;
}
