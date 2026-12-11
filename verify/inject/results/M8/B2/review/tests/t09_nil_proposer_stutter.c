/* H9 (Q6) and U2: the timer is always enabled (count == 1), but for a node without a value
 * it is a no-op whose successor equals the current state. paxos_send_command with a nil
 * value silently turns a proposer into such a node. */
#include "harness.h"

int main(void)
{
    Sys s;
    harness_globals();
    PaxosValue init[NNODES] = {NIL_V, NIL_V, NIL_V};
    sys_init(&s, init);
    for (int i = 0; i < NNODES; i++) {
        PaxosSuccessors succ;
        die_status("timer", paxos_trigger_timer(&s.node[i], &succ));
        bool eq;
        die_status("equals", paxos_server_equals(&s.node[i], &succ.nodes[0], &eq));
        printf("all-nil system, %s timer: successors=%zu is_nil=%d outbox=%zu equal_to_current=%d same_hash=%d\n",
               NAMES[i], succ.count, succ.is_nil, succ.nodes[0].response.count, eq,
               paxos_server_hash(&s.node[i]) == paxos_server_hash(&succ.nodes[0]));
        paxos_successors_free(&succ);
    }
    sys_free(&s);

    PaxosValue init2[NNODES] = {V1, NIL_V, NIL_V};
    sys_init(&s, init2);
    command(&s, 0, NIL_V);
    printf("after send_command(s1, nil): messages sent=%zu initial_value=%s\n", s.npool,
           vname(s.node[0].attribute.proposer.initial_value));
    for (int t = 0; t < 5; t++) { fire_timer(&s, 0); drain(&s); }
    printf("after 5 timer rounds of s1: pending=%zu s1.agreed=%s s1.n_p=%lld\n", s.npool,
           vname(s.node[0].attribute.agreed_value), (long long)s.node[0].attribute.n_p);
    print_counters(&s);
    sys_free(&s);
    return 0;
}
