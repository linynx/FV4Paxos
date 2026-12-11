/*
 * t15_nil_command.c - H15 (Q3, Q7): paxos_send_command (paxos.c:273-289)
 * stores command->value into initial_value before calling
 * paxos_start_propose, which returns early for nil (paxos.c:240-242).
 * Claim checked (Q3): a nil command never makes nil accepted or learned.
 * Side effect shown (Q7): the node's value is erased, the round in progress
 * is not reset, and later timeouts of that node do nothing.
 * The random exploration with nil commands is t04_explore with the nilcmd flag.
 */
#include "harness.h"

int main(void)
{
    h_init();
    h_verbose = 1;
    World w;
    PaxosValue init[NN] = {V1, VNIL, VNIL};
    w_init(&w, init);

    w_timer(&w, 0, 0);
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    must_deliver(&w, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
    must_deliver(&w, PAXOS_PROPOSE_RESPONSE, 0, 0, 0);
    size_t pool_before = w.pool.n;
    PaxosCommand cmd = {PAXOS_PROPOSE_COMMAND, VNIL};
    PaxosMessageList out;
    PaxosStatus st = paxos_send_command(&w.node[0], &cmd, &out);
    tracef("command s1 value=nil -> status=%d, %zu msgs", (int)st, out.count);
    CHECK(st == PAXOS_OK && out.count == 0, "command(nil) returns OK and sends nothing");
    paxos_message_list_free(&out);
    const PaxosProposer *p = &w.node[0].attribute.proposer;
    CHECK(p->initial_value.kind == PAXOS_VALUE_NIL && paxos_value_equals(p->value, V1) &&
              p->phase == PAXOS_PHASE_PROPOSE && p->session_id == 1,
          "initial_value erased; the running round (session 1, value v1) is untouched");
    CHECK(w.pool.n == pool_before, "pool unchanged");

    drain_fifo(&w, 0, 100);
    CHECK(paxos_value_equals(w.node[1].attribute.agreed_value, V1), "the running round still decides v1");

    /* A fresh node whose only value is replaced by nil can never propose again. */
    w_free(&w);
    PaxosValue init2[NN] = {VNIL, VNIL, V2};
    w_init(&w, init2);
    st = paxos_send_command(&w.node[2], &cmd, &out);
    paxos_message_list_free(&out);
    for (int k = 0; k < 50; k++) w_timer(&w, 2, 0);
    w_print(&w, "after command(nil) at s3 and 50 timeouts");
    CHECK(w.pool.n == 0 && w.node[2].attribute.proposer.session_id == 0,
          "s3 (initial v2) never proposes after command(nil)");
    CHECK(ST.q3 == 0, "no nil or unproposed value accepted or learned");
    w_free(&w);
    return finish("t15_nil_command");
}
