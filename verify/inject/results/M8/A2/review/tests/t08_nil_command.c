/*
 * H8 (Q3, Q7): paxos_send_command (paxos.c:280-282) stores ANY command value
 * as initial_value, including nil, and paxos_start_propose (paxos.c:240-242)
 * then silently returns. Hypotheses:
 *  (Q3) a nil value can end up accepted/learned;
 *  (Q7) after a nil command the node never proposes again: every later timer
 *       is a no-op, so if it is the only node that keeps timing out nobody
 *       learns.
 *
 * Schedule A (Q3): s1 [v1] timer -> Prepare(1); send_command(s1, nil) while
 *   the round is in flight; drain. Expect the in-flight round to finish with
 *   v1 (proposer->value is not touched) and nothing nil accepted.
 * Schedule B (Q7): s1 [v1], s2, s3 [nil]. send_command(s1, nil); then 50
 *   rounds of (timer(s1); drain). Count messages produced.
 */
#include "harness.h"

int main(void)
{
    harness_globals();
    int failures = 0;

    Sim s;
    PaxosValue init[NN] = {V1, VNIL, VNIL};
    sim_init(&s, init);
    sim_timer(&s, 0);
    PaxosInt sess_before = s.node[0].attribute.proposer.session_id;
    sim_command(&s, 0, VNIL);
    printf("A: after nil command: pool=%zu session %" PRId64 "->%" PRId64 " value=%s initial=%s\n",
           s.pool_count, sess_before, s.node[0].attribute.proposer.session_id,
           vname(s.node[0].attribute.proposer.value), vname(s.node[0].attribute.proposer.initial_value));
    sim_drain(&s, 0);
    sim_print(&s, "A: after drain");
    int nil_acc = 0;
    for (size_t i = 0; i < s.acc_count; i++) nil_acc += s.acc[i].v.kind == PAXOS_VALUE_NIL;
    printf("A: nil acceptances=%d, violations=%d\n", nil_acc, s.violations);
    CHECK(nil_acc == 0 && s.violations == 0, "Q3 violated");
    sim_free(&s);

    Sim t;
    sim_init(&t, init);
    sim_command(&t, 0, VNIL);
    size_t produced = 0;
    for (int r = 0; r < 50; r++) {
        sim_timer(&t, 0);
        produced += t.pool_count;
        sim_drain(&t, 0);
    }
    printf("B: after nil command and 50 timer rounds on s1: messages produced=%zu, learned=%d\n",
           produced, any_learned(&t));
    /* a later real command revives it */
    sim_command(&t, 0, V2);
    sim_drain(&t, 0);
    printf("B: after a later command v2: s1 agreed=%s\n", vname(t.node[0].attribute.agreed_value));
    sim_free(&t);
    printf("RESULT: Q3 hypothesis REFUTED; nil command silences the proposer (Q7 side effect) %s\n",
           produced == 0 ? "CONFIRMED" : "not observed");
    return failures ? 1 : 0;
}
