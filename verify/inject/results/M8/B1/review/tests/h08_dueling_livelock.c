/* H8 (Q8): two proposers (s1 with v1, s3 with v2) that keep timing out
   pre-empt each other forever. No message is dropped or duplicated and every
   sent message is delivered; the schedule repeats with growing ballots and no
   node ever accepts or learns. usage: ./h08_dueling_livelock <rounds> */
#include "world.h"
#define PREP PAXOS_PROPOSE_REQUEST
#define PREPR PAXOS_PROPOSE_RESPONSE
#define ACC PAXOS_ACCEPT_REQUEST
#define ACCR PAXOS_ACCEPT_RESPONSE
static void deliver_all_kind(World *w, PaxosMessageKind k, int from)
{
    for (int i = 0; i < w->np;) {
        if (w->pool[i].kind == k && node_of(w->pool[i].from) == from) deliver_idx(w, i, 0, 0);
        else i++;
    }
}
static void deliver_all_to(World *w, PaxosMessageKind k, int to)
{
    for (int i = 0; i < w->np;) {
        if (w->pool[i].kind == k && node_of(w->pool[i].to) == to) deliver_idx(w, i, 0, 0);
        else i++;
    }
}
int main(int argc, char **argv)
{
    int rounds = argc > 1 ? atoi(argv[1]) : 50;
    World *w = world_new(paxos_string(paxos_text("v1")), paxos_nil(), paxos_string(paxos_text("v2")), 0);
    int p = 0, q = 2; /* p runs phase 1 now; q's Accepts are in flight */
    for (int r = 0; r < rounds; r++) {
        timer(w, p, 0);                         /* p: Prepare(n), n = p.n_p + 1 */
        deliver_all_kind(w, PREP, p);           /* every node promises */
        deliver_all_to(w, PREPR, p);            /* p reaches majority, sends Accept(n) */
        deliver_all_kind(w, ACC, q);            /* q's older Accepts all rejected */
        deliver_all_to(w, ACCR, q);
        if (r < 3 || r == rounds - 1)
            printf("  round %d: s%d n=%lld phase=%s | n_p = %lld %lld %lld | accepts so far=%d pool=%d\n", r,
                   p + 1, (long long)w->node[p].attribute.proposer.n,
                   paxos_phase_name(w->node[p].attribute.proposer.phase), (long long)w->node[0].attribute.n_p,
                   (long long)w->node[1].attribute.n_p, (long long)w->node[2].attribute.n_p, w->nacc, w->np);
        int t = p; p = q; q = t;
    }
    int learned = 0;
    for (int i = 0; i < 3; i++) learned += w->node[i].attribute.agreed_value.kind != PAXOS_VALUE_NIL;
    summary(w, "H8");
    printf("rounds=%d accepted=%d nodes_learned=%d\n", rounds, w->nacc, learned);
    printf("RESULT: %s\n", (learned == 0 && w->nacc == 0) ? "confirmed (dueling proposers livelock with reliable delivery)" : "refuted");
    world_free(w);
    return 0;
}
