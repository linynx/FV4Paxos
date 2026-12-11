/* H2 (Q2b): continuation of H1. Each proposer counts its own majority of
 * ACCEPTED replies and broadcasts DECIDE with a different value. */
#include "scenario_collision.h"

int main(void)
{
    h_init_globals();
    World *w = world_new(V1, V2, VNIL, 1);
    printf("H2: learned disagreement\n");
    collision_until_decides(w);
    deliver(w, PAXOS_DECIDE_REQUEST, S1, S1, 0);         /* s1 learns v1 */
    deliver_if_sent(w, PAXOS_DECIDE_REQUEST, S2, S3, -1, 0);         /* s3 learns v2 */
    print_state(w, "after DECIDE(v1)->s1 and DECIDE(v2)->s3");
    int rc = w->viol[P_Q2B] ? 1 : 0;
    print_violations(w);
    printf("RESULT H2: Q2b %s\n", rc ? "VIOLATED" : "held");
    world_free(w);
    return rc;
}
