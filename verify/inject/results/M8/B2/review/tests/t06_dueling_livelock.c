/* H11 (Q8): two proposers can pre-empt each other forever with no node ever learning.
 * Each half-round: proposer P times out; its PrepareRequest reaches all three nodes and is
 * promised (P's n_p equals the global max, so n = max+1); P reaches a majority and
 * broadcasts AcceptRequest; then the other proposer Q times out and gets all promises
 * before P's AcceptRequests are delivered, so they are all rejected. Repeat with P,Q swapped.
 * Every message is delivered (no drops), so this is a fair schedule with respect to messages. */
#include "harness.h"

static void half_round(Sys *s, int p)
{
    fire_timer(s, p);
    for (int to = 0; to < NNODES; to++) deliver(s, PAXOS_PROPOSE_REQUEST, p, to, 0);
}

static void finish_phase1(Sys *s, int p, int other)
{
    deliver(s, PAXOS_PROPOSE_RESPONSE, p, p, 0);
    deliver(s, PAXOS_PROPOSE_RESPONSE, other, p, 0); /* majority: advance to accept */
}

int main(int argc, char **argv)
{
    int rounds = argc > 1 ? atoi(argv[1]) : 100;
    Sys s;
    harness_globals();
    PaxosValue init[NNODES] = {V1, NIL_V, V2};
    sys_init(&s, init);
    const int A = 0, B = 2, M = 1;
    long accepts_ok = 0;
    half_round(&s, A);
    finish_phase1(&s, A, M);
    for (int r = 0; r < rounds; r++) {
        int p = (r % 2 == 0) ? B : A, q = (p == A) ? B : A;
        half_round(&s, p);               /* p pre-empts q's pending accept phase */
        size_t before = s.nhist;
        deliver_all_from(&s, PAXOS_ACCEPT_REQUEST, q);  /* all rejected */
        accepts_ok += (long)(s.nhist - before);
        deliver_all_to(&s, PAXOS_ACCEPT_RESPONSE, q);
        deliver(&s, PAXOS_PROPOSE_RESPONSE, M == p ? q : M, p, 0);
        finish_phase1(&s, p, (p == A) ? B : A);
        deliver_all_to(&s, PAXOS_PROPOSE_RESPONSE, q); /* stale, ignored */
        deliver_all_to(&s, PAXOS_PROPOSE_RESPONSE, p); /* late third response, ignored */
        if (r < 2 || r == rounds - 1) {
            char label[64];
            snprintf(label, sizeof label, "after half-round %d (proposer %s)", r + 1, NAMES[p]);
            dump(&s, label);
        }
    }
    int learned = 0;
    for (int i = 0; i < NNODES; i++) learned |= vid(s.node[i].attribute.agreed_value) != 0;
    printf("rounds=%d accepted AcceptRequests=%ld any node learned=%d pending=%zu\n", rounds, accepts_ok,
           learned, s.npool);
    print_counters(&s);
    printf("RESULT: livelock schedule %s\n", (!learned && accepts_ok == 0) ? "CONFIRMED" : "not shown");
    sys_free(&s);
    return 0;
}
