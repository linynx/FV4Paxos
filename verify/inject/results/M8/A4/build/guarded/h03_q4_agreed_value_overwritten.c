/* H3 (Q4): handle_request(DECIDE) assigns agreed_value unconditionally, so a
 * second DECIDE with another value overwrites an earlier decision. */
#include "scenario_collision.h"

int main(void)
{
    h_init_globals();
    World *w = world_new(V1, V2, VNIL, 1);
    printf("H3: decision stability\n");
    collision_until_decides(w);
    deliver_if_sent(w, PAXOS_DECIDE_REQUEST, S2, S3, -1, 0);         /* s3 learns v2 */
    printf("  s3 agreed=%s\n", vname(w->node[S3].attribute.agreed_value));
    deliver(w, PAXOS_DECIDE_REQUEST, S1, S3, 0);         /* s3 now holds v1 */
    printf("  s3 agreed=%s\n", vname(w->node[S3].attribute.agreed_value));
    int rc = w->viol[P_Q4] ? 1 : 0;
    print_violations(w);
    printf("RESULT H3: Q4 %s\n", rc ? "VIOLATED" : "held");
    world_free(w);
    return rc;
}
