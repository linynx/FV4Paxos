/* H1 (Q2a): two proposers pick the same proposal number n = n_p + 1 and both
 * get a majority of promises because promises use `n >= n_p`; both values
 * end up accepted by a majority at n = 1. */
#include "scenario_collision.h"

int main(void)
{
    h_init_globals();
    World *w = world_new(V1, V2, VNIL, 1);
    printf("H1: two proposers, same ballot\n");
    collision_until_accepts(w);
    print_state(w, "after both ACCEPT broadcasts reached a majority");
    printf("  accepted (1,v1) by %d acceptors; accepted (1,v2) by %d acceptors\n",
           accepted_count(w, 1, V1), accepted_count(w, 1, V2));
    int rc = w->viol[P_Q2A] ? 1 : 0;
    print_violations(w);
    printf("RESULT H1: Q2a %s\n", rc ? "VIOLATED" : "held");
    world_free(w);
    return rc;
}
