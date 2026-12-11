/*
 * H9 (Q6): deadlock freedom. paxos_new_server sets timeout = &timeout_timer
 * (paxos.c:91) and nothing ever clears it, so paxos_trigger_timer
 * (paxos.c:308-327) always returns exactly one successor. Assertion: every
 * undecided state has an enabled event. Sub-question: when that event is a
 * pure stutter (node without a value), is the successor identical?
 *
 * States probed: fresh nodes with and without a value; a node mid-round in
 * every phase; a node after learning; a node with nil initial value whose
 * pool is empty (all three nodes nil = only stutter steps remain unless the
 * scheduler submits a command).
 */
#include "harness.h"

static int probe(const char *tag, const PaxosServer *n, int *failures)
{
    PaxosSuccessors out;
    PaxosStatus st = paxos_trigger_timer(n, &out);
    bool eq = false;
    if (out.count > 0) paxos_server_equals(&out.nodes[0], n, &eq);
    bool same_hash = out.count > 0 && paxos_server_hash(&out.nodes[0]) == paxos_server_hash(n);
    printf("  %-38s status=%d successors=%zu is_nil=%d outbox=%zu stutter(equals=%d,same_hash=%d)\n", tag,
           (int)st, out.count, out.is_nil, out.count ? out.nodes[0].response.count : 0, eq, same_hash);
    if (st != PAXOS_OK || out.count == 0) (*failures)++;
    paxos_successors_free(&out);
    return 0;
}

int main(void)
{
    harness_globals();
    int failures = 0;
    Sim s;
    PaxosValue init[NN] = {V1, VNIL, VNIL};
    sim_init(&s, init);
    probe("fresh s1 (v1)", &s.node[0], &failures);
    probe("fresh s2 (nil)", &s.node[1], &failures);
    sim_timer(&s, 0);
    probe("s1 in PROPOSE", &s.node[0], &failures);
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 0, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_REQUEST, 0, 1, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 0, 0, 0);
    sim_deliver_match(&s, PAXOS_PROPOSE_RESPONSE, 1, 0, 0);
    probe("s1 in ACCEPT", &s.node[0], &failures);
    sim_drain(&s, 0);
    probe("s1 in DECIDE, learned", &s.node[0], &failures);
    probe("s2 learned (nil initial)", &s.node[1], &failures);
    sim_free(&s);

    PaxosValue none[NN] = {VNIL, VNIL, VNIL};
    sim_init(&s, none);
    printf("all-nil configuration (empty pool):\n");
    for (int i = 0; i < NN; i++) {
        char tag[40];
        snprintf(tag, sizeof(tag), "s%d (nil), empty pool", i + 1);
        probe(tag, &s.node[i], &failures);
    }
    sim_free(&s);
    CHECK(failures == 0, "some undecided state had no timer successor");
    printf("RESULT: Q6 assertion %s (timer always enabled; for nil nodes it is a stutter step)\n",
           failures ? "REFUTED" : "CONFIRMED");
    return failures ? 1 : 0;
}
