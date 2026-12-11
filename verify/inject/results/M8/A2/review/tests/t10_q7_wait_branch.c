/*
 * H10 (Q7, Q8): handle_reply (paxos.c:459-471) returns TWO successors when a
 * majority is reached before every peer has answered: nodes[0] advances,
 * nodes[1] keeps waiting in the same phase. Once the scheduler picks the
 * waiting successor, the majority replies are already recorded in
 * responses[] (paxos.c:443-446), so re-delivering duplicates is ignored; the
 * only way to advance is a reply from the remaining peer. If that peer is
 * outside the majority whose messages are delivered, the session is stuck
 * until the timer fires, and the same choice can be made in every session.
 *
 * Q7 premise satisfied: only s1 times out, every message between s1 and s2
 * is delivered (duplicates too), s3 is cut off (all its traffic dropped).
 * The timer only fires when the pool is empty (no impatient timeouts).
 *
 * Per round: timer(s1); drop *->s3; deliver Prepare s1->s1, s1->s2; deliver
 * replies; at the 2-successor point pick 1 (wait); re-deliver a duplicate of
 * s2's reply; observe nothing can progress. Repeat 100 rounds.
 * Control: same state, pick 0 -> everybody in {s1,s2} learns.
 * Variant: the wait choice in the ACCEPT phase.
 */
#include "harness.h"

static void cut_s3(Sim *s)
{
    for (size_t i = s->pool_count; i > 0; i--) {
        int f = addr_index(s->pool[i - 1].from), t = addr_index(s->pool[i - 1].to);
        if ((f == 2 || t == 2) && f != t) sim_drop(s, i - 1);
    }
}

/* deliver all pending messages among {s1,s2}; at 2-successor points pick `pick`;
   every s2->s1 message is delivered twice (duplication). */
static long run_pool(Sim *s, size_t pick, long *two)
{
    long steps = 0;
    cut_s3(s);
    while (s->pool_count > 0) {
        const PaxosMessage *m = &s->pool[0];
        bool dup = addr_index(m->from) == 1 && addr_index(m->to) == 0;
        if (dup) {
            size_t c = sim_deliver(s, 0, true, pick);
            if (c == 2) (*two)++;
        }
        size_t c = sim_deliver(s, 0, false, pick);
        if (c == 2) (*two)++;
        cut_s3(s);
        steps++;
    }
    return steps;
}

int main(void)
{
    harness_globals();
    int failures = 0;
    Sim s;
    PaxosValue init[NN] = {V1, VNIL, VNIL};
    sim_init(&s, init);

    long two = 0;
    for (int r = 0; r < 100; r++) {
        sim_timer(&s, 0);
        run_pool(&s, 1, &two);
        if (r == 0 || r == 99) {
            char tag[64];
            snprintf(tag, sizeof(tag), "round %d: pool empty, s1 waiting for s3", r + 1);
            sim_print(&s, tag);
        }
    }
    printf("100 rounds, wait-branch chosen at %ld two-successor points; nodes that learned=%d\n",
           two, any_learned(&s));
    CHECK(any_learned(&s) == 0, "someone learned");

    /* Stuck-ness check: from the final state, every remaining event except the
       timer leaves s1 unchanged. Duplicate s2's last PrepareResponse by hand. */
    PaxosMessage dupresp = {.kind = PAXOS_PROPOSE_RESPONSE, .from = PEERS[1], .to = PEERS[0],
                            .session_id = s.node[0].attribute.proposer.session_id,
                            .data.propose_response.ok = true};
    PaxosSuccessors out;
    paxos_message_handler(&s.node[0], &dupresp, &out);
    bool same = false;
    paxos_server_equals(&out.nodes[0], &s.node[0], &same);
    printf("duplicate reply from s2 in waiting state: successors=%zu unchanged=%d\n", out.count, same);
    paxos_successors_free(&out);

    /* Control: same kind of round, but take the advancing successor */
    Sim c;
    sim_init(&c, init);
    long two_c = 0;
    sim_timer(&c, 0);
    run_pool(&c, 0, &two_c);
    printf("control (pick advance): s1 agreed=%s s2 agreed=%s s3 agreed=%s\n",
           vname(c.node[0].attribute.agreed_value), vname(c.node[1].attribute.agreed_value),
           vname(c.node[2].attribute.agreed_value));
    CHECK(c.node[0].attribute.agreed_value.kind != PAXOS_VALUE_NIL, "control did not decide");
    sim_free(&c);

    /* Variant: advance in PROPOSE, wait in ACCEPT */
    Sim v;
    sim_init(&v, init);
    long two_v = 0;
    for (int r = 0; r < 20; r++) {
        sim_timer(&v, 0);
        cut_s3(&v);
        /* phase 1 with advance */
        while (sim_find(&v, PAXOS_PROPOSE_REQUEST, -1, -1) >= 0 || sim_find(&v, PAXOS_PROPOSE_RESPONSE, -1, -1) >= 0) {
            long i = sim_find(&v, PAXOS_PROPOSE_REQUEST, -1, -1);
            if (i < 0) i = sim_find(&v, PAXOS_PROPOSE_RESPONSE, -1, -1);
            sim_deliver(&v, (size_t)i, false, 0);
            cut_s3(&v);
        }
        run_pool(&v, 1, &two_v);
    }
    sim_print(&v, "variant: 20 rounds, advance in PROPOSE, wait in ACCEPT");
    printf("variant: nodes that learned=%d; values chosen by the acceptance history=%d\n",
           any_learned(&v), chosen_values(&v, (PaxosValue[2]){0}));
    sim_free(&v);

    CHECK(s.violations == 0, "monitor violation");
    printf("RESULT: Q7 violation %s\n", failures ? "NOT shown" : "CONFIRMED (no node learns under the Q7 premise)");
    sim_free(&s);
    return failures ? 1 : 0;
}
