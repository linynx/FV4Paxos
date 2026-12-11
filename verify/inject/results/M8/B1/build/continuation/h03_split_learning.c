/* H3 (Q2b, Q4): after H1's premature Decide(v1), v2 is chosen properly;
   nodes learn different values and s2 changes its agreed_value. */
#include "scenario_split.h"
int main(void)
{
    World *w = split_prefix(1);
    if (find_msg(w, DEC, 0, 1) >= 0)
        deliver(w, DEC, 0, 1, 0, 0);          /* s2 learns v1 */
    deliver(w, DEC, 2, 2, 0, 0);          /* s3 learns v2 -> Q2b */
    deliver(w, DEC, 2, 1, 0, 0);          /* s2: v1 -> v2   -> Q4 */
    summary(w, "H3");
    printf("RESULT: %s\n", (w->q2b > 0 && w->q4 > 0) ? "confirmed (Q2b and Q4 violated)" : "refuted");
    world_free(w);
    return 0;
}
