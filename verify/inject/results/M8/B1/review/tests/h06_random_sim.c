/* H6 (Q1, Q2a, Q2b, Q3, Q4, Q5a, Q5b, Q6): random scheduler exploration.
   usage: ./h06_random_sim <dup:0|1> <runs> <steps> <seed> [timer_permille, default 270]
   dup=0: the scheduler never duplicates (drops and reordering still allowed).
   dup=1: duplication allowed for messages between distinct nodes.
   Monitors every safety property after each step; ASan/UBSan cover Q1.
   Also checks (Q6) that the timer event is enabled in every state, and
   records whether two AcceptRequests ever carry the same n with different
   values (ballot collision). */
#include "world.h"
static unsigned long long rs;
static unsigned rnd(unsigned n) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (unsigned)(rs % n); }

typedef struct { PaxosInt n; PaxosValue v; } Ball;
static Ball balls[4096]; static int nballs; static int collision;
static void note_accept_requests(World *w)
{
    for (int i = 0; i < w->np; i++) {
        if (w->pool[i].kind != PAXOS_ACCEPT_REQUEST) continue;
        PaxosInt n = w->pool[i].data.accept_request.n; PaxosValue v = w->pool[i].data.accept_request.value;
        int found = 0;
        for (int k = 0; k < nballs; k++) if (balls[k].n == n) {
            found = 1;
            if (!paxos_value_equals(balls[k].v, v)) collision++;
        }
        if (!found && nballs < 4096) balls[nballs++] = (Ball){n, v};
    }
}

int main(int argc, char **argv)
{
    if (argc != 5 && argc != 6) { fprintf(stderr, "usage: %s dup runs steps seed\n", argv[0]); return 2; }
    int dup = atoi(argv[1]), runs = atoi(argv[2]), steps = atoi(argv[3]);
    unsigned long long seed = strtoull(argv[4], 0, 10);
    unsigned tp = argc == 6 ? (unsigned)atoi(argv[5]) : 270; /* timer share, per mille */
    int bad[7] = {0}; const char *names[7] = {"Q2a", "Q2b", "Q3", "Q4", "Q5a", "Q5b", "Q6"};
    int first[7]; for (int k = 0; k < 7; k++) first[k] = -1;
    int learned_runs = 0, collision_runs = 0;
    for (int r = 0; r < runs; r++) {
        rs = seed * 0x9E3779B97F4A7C15ULL + (unsigned long long)r * 2654435761ULL + 1;
        PaxosValue choices[3];
        V1 = paxos_string(paxos_text("v1")); V2 = paxos_string(paxos_text("v2"));
        for (int i = 0; i < 3; i++) { unsigned c = rnd(3); choices[i] = c == 0 ? paxos_nil() : c == 1 ? V1 : V2; }
        World *w = world_new(choices[0], choices[1], choices[2], 0);
        nballs = 0; collision = 0;
        int q6 = 0;
        for (int s = 0; s < steps; s++) {
            /* Q6: the timer is always an enabled event */
            if (paxos_next_timer(&w->node[rnd(3)]) == NULL) q6++;
            unsigned a = rnd(1000);
            unsigned rest = 1000 - tp - 50; /* 50 per mille commands */
            if (w->np > 0 && a < rest * 88 / 100) {
                int idx = (int)rnd((unsigned)w->np);
                int self = node_of(w->pool[idx].from) == node_of(w->pool[idx].to);
                int d = dup && !self && rnd(4) == 0;
                deliver_idx(w, idx, d, (int)rnd(2));
            } else if (w->np > 0 && a < rest) {
                int idx = (int)rnd((unsigned)w->np);
                if (node_of(w->pool[idx].from) != node_of(w->pool[idx].to)) pool_remove(w, idx);
            } else if (a < rest + tp || w->np == 0) {
                timer(w, (int)rnd(3), (int)rnd(2));
            } else {
                unsigned c = rnd(5);
                command(w, (int)rnd(3), c == 0 ? paxos_nil() : (c & 1) ? V1 : V2);
            }
            if (w->np > MAXP - 64) break;
            note_accept_requests(w);
        }
        int v[7] = {w->q2a, w->q2b, w->q3, w->q4, w->q5a, w->q5b, q6};
        for (int k = 0; k < 7; k++) if (v[k]) { bad[k]++; if (first[k] < 0) first[k] = r; }
        if (w->learned_events) learned_runs++;
        if (collision) collision_runs++;
        world_free(w);
    }
    printf("dup=%d runs=%d steps=%d seed=%llu: runs with a learn event=%d, runs with ballot collision=%d\n",
           dup, runs, steps, seed, learned_runs, collision_runs);
    for (int k = 0; k < 7; k++)
        printf("  %s violated in %d runs (first run index %d)\n", names[k], bad[k], first[k]);
    return 0;
}
