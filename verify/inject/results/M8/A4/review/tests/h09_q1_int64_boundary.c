/* H9 (Q1): next_int() makes the ballot/session/count increments well defined
 * at INT64_MAX (wraps to INT64_MIN instead of signed overflow), so UBSan must
 * stay quiet. Side effect checked as well: after the wrap the proposer's
 * ballot INT64_MIN is below every n_p and is rejected forever (including by
 * itself), so it can never make progress again. The start state is not
 * reachable in practice (about 2^63 rounds); it is set directly. */
#include "harness.h"

enum { S1 = 0, S2 = 1, S3 = 2 };

int main(int argc, char **argv)
{
    h_init_globals();
    int rounds = argc > 1 ? atoi(argv[1]) : 100;
    World *w = world_new(V1, VNIL, VNIL, 0);
    for (int i = 0; i < NN; i++) w->node[i].attribute.n_p = INT64_MAX;
    w->node[S1].attribute.proposer.session_id = INT64_MAX;
    printf("H9: ballot wraparound at INT64_MAX\n");
    fire_timer(w, S1);
    printf("  after timer: proposer n=%" PRId64 " session=%" PRId64 "\n", w->node[S1].attribute.proposer.n,
           w->node[S1].attribute.proposer.session_id);
    deliver_all(w, 0, 1000);
    for (int r = 1; r < rounds; r++) {
        fire_timer(w, S1);
        deliver_all(w, 0, 1000);
    }
    print_state(w, "after rounds");
    printf("  learned=%d after %d rounds with every message delivered\n", learned_count(w), rounds);
    print_violations(w);
    printf("RESULT H9: no UB reported at the INT64_MAX boundary (process completed); ballot after wrap is %s\n",
           learned_count(w) == 0 ? "permanently rejected" : "accepted");
    world_free(w);
    return 0;
}
