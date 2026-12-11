/* H4 (Q2a): DecideRequest overwrites v_a but leaves n_a. After the bogus
   Decide(v1) reaches s1 and s3 (which accepted (2,v2)), they report
   (n_a=2, v_a=v1), so s3's next round proposes and gets v1 chosen at ballot 3
   although v2 was chosen at ballot 2. Control run: same schedule without the
   bogus Decide delivered to s1/s3. */
#include "scenario_split.h"
static World *run(int deliver_bogus)
{
    World *w = split_prefix(deliver_bogus);
    if (deliver_bogus && find_msg(w, DEC, 0, 0) >= 0) {
        deliver(w, DEC, 0, 0, 0, 0);      /* s1 self Decide(v1): v_a := v1, n_a stays 2 */
        deliver(w, DEC, 0, 2, 0, 0);      /* s3: v_a := v1, n_a stays 2 */
    } else if (find_msg(w, DEC, 0, 2) >= 0) {
        drop(w, DEC, 0, 2);
    }
    printf("  before round 3: s1 (n_a=%lld,v_a=%s) s3 (n_a=%lld,v_a=%s)\n",
           (long long)w->node[0].attribute.n_a, vstr(w->node[0].attribute.v_a),
           (long long)w->node[2].attribute.n_a, vstr(w->node[2].attribute.v_a));
    timer(w, 2, 0);                       /* s3 (initial value v2) Prepare(3) */
    deliver(w, PREP, 2, 2, 0, 0);
    deliver(w, PREP, 2, 0, 0, 0);
    deliver(w, PREPR, 2, 2, 0, 0);
    deliver(w, PREPR, 0, 2, 0, 0);
    printf("  s3 round-3 value: %s\n", vstr(w->node[2].attribute.proposer.value));
    deliver(w, ACC, 2, 2, 0, 0);
    deliver(w, ACC, 2, 0, 0, 0);
    return w;
}
int main(void)
{
    World *w = run(1);
    summary(w, "H4 with bogus Decide");
    int bug = w->q2a > 0;
    world_free(w);
    w = run(0);
    summary(w, "H4 control");
    int ctrl = w->q2a > 0;
    world_free(w);
    printf("RESULT: %s\n", (bug && !ctrl) ? "confirmed (Q2a violated: v2 chosen at b=2, v1 chosen at b=3)" : "refuted");
    return 0;
}
