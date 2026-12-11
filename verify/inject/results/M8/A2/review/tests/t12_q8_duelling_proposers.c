/*
 * H12 (Q8): two proposers that keep timing out can pre-empt each other
 * forever, with NO message ever dropped. Prepare(n) is promised whenever
 * n > n_p (paxos.c:347) and the new ballot is always own n_p + 1
 * (paxos.c:243), so each new Prepare from one proposer invalidates the other
 * proposer's in-flight AcceptRequests (rejected by n >= n_p, paxos.c:357).
 *
 * Round k (s1 [v1] and s2 [v2], s3 [nil]):
 *   timer(s1) -> Prepare(a); deliver all Prepare(a) and replies; s1 -> ACCEPT,
 *     Accept(a, v1) now pending (not yet delivered);
 *   timer(s2) -> Prepare(a+1); deliver all Prepare(a+1) and replies; s2 ->
 *     ACCEPT, Accept(a+1, v2) pending;
 *   deliver s1's Accept(a, v1) everywhere: all reject; deliver the replies.
 *   Next round s1 times out first again and kills s2's Accept(a+1) the same way.
 * Every message is delivered exactly once. Run 200 rounds.
 */
#include "harness.h"

static void deliver_kind(Sim *s, int kind, int from, size_t pick)
{
    long i;
    while ((i = sim_find(s, kind, from, -1)) >= 0) sim_deliver(s, (size_t)i, false, pick);
}

static void prepare_phase(Sim *s, int who)
{
    sim_timer(s, who);
    deliver_kind(s, PAXOS_PROPOSE_REQUEST, who, 0);
    /* replies travel to `who` */
    long i;
    while ((i = sim_find(s, PAXOS_PROPOSE_RESPONSE, -1, who)) >= 0) sim_deliver(s, (size_t)i, false, 0);
}

static void kill_accepts(Sim *s, int who)
{
    deliver_kind(s, PAXOS_ACCEPT_REQUEST, who, 0);
    long i;
    while ((i = sim_find(s, PAXOS_ACCEPT_RESPONSE, -1, who)) >= 0) sim_deliver(s, (size_t)i, false, 0);
}

int main(void)
{
    harness_globals();
    int failures = 0;
    Sim s;
    PaxosValue init[NN] = {V1, V2, VNIL};
    sim_init(&s, init);

    long delivered_before = 0;
    int rounds = 200;
    for (int r = 0; r < rounds; r++) {
        prepare_phase(&s, 0);          /* s1 reaches ACCEPT */
        if (r > 0) kill_accepts(&s, 1); /* s2's previous Accept dies */
        prepare_phase(&s, 1);          /* s2 reaches ACCEPT */
        kill_accepts(&s, 0);           /* s1's Accept dies */
        if (r < 2 || r == rounds - 1) {
            char tag[80];
            snprintf(tag, sizeof(tag), "after duel round %d", r + 1);
            sim_print(&s, tag);
        }
    }
    (void)delivered_before;
    int accepted = 0;
    for (int i = 0; i < NN; i++) accepted += s.node[i].attribute.n_a != 0;
    printf("rounds=%d: acceptances recorded=%zu, nodes with n_a!=0=%d, nodes learned=%d, pool=%zu, violations=%d\n",
           rounds, s.acc_count, accepted, any_learned(&s), s.pool_count, s.violations);
    CHECK(any_learned(&s) == 0 && s.acc_count == 0, "progress happened");
    printf("RESULT: livelock %s\n", failures ? "NOT shown" : "CONFIRMED (no value accepted, no node learns)");
    sim_free(&s);
    return failures ? 1 : 0;
}
