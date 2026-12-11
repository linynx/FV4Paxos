/* H13 (Q7): DECIDE is fire-and-forget (no DecideResponse is ever sent) and a
 * node whose initial_value is nil has a no-op timer (paxos_start_propose
 * returns early), so it cannot ask for or re-propose the decision. If s3 missed
 * the single DECIDE and s3 is the node that keeps timing out, s3 never learns,
 * although every later message is delivered. A node that has learned but has
 * no initial value (s2 here) cannot help either. */
#include "harness.h"

enum { S1 = 0, S2 = 1, S3 = 2 };

int main(int argc, char **argv)
{
    h_init_globals();
    int rounds = argc > 1 ? atoi(argv[1]) : 1000;
    World *w = world_new(V1, VNIL, VNIL, 0);
    printf("H13: nil-initial node cannot catch up\n");
    fire_timer(w, S1);
    deliver(w, PAXOS_PROPOSE_REQUEST, S1, S1, 0);
    deliver(w, PAXOS_PROPOSE_REQUEST, S1, S2, 0);
    deliver(w, PAXOS_PROPOSE_REQUEST, S1, S3, 0);
    deliver(w, PAXOS_PROPOSE_RESPONSE, S1, S1, 0);
    deliver(w, PAXOS_PROPOSE_RESPONSE, S2, S1, 0);
    deliver(w, PAXOS_PROPOSE_RESPONSE, S3, S1, 0);
    deliver(w, PAXOS_ACCEPT_REQUEST, S1, S1, 0);
    deliver(w, PAXOS_ACCEPT_REQUEST, S1, S2, 0);
    deliver(w, PAXOS_ACCEPT_REQUEST, S1, S3, 0);
    deliver(w, PAXOS_ACCEPT_RESPONSE, S1, S1, 0);
    deliver(w, PAXOS_ACCEPT_RESPONSE, S2, S1, 0);
    deliver(w, PAXOS_ACCEPT_RESPONSE, S3, S1, 0);
    deliver(w, PAXOS_DECIDE_REQUEST, S1, S1, 0);
    deliver(w, PAXOS_DECIDE_REQUEST, S1, S2, 0);
    drop_s(w, PAXOS_DECIDE_REQUEST, S1, S3, -1);   /* the only DECIDE for s3 is lost */
    print_state(w, "after the decision, s3 missed DECIDE");
    long produced = 0;
    for (int r = 0; r < rounds; r++) {
        size_t before = w->pool_count;
        fire_timer(w, S3);                          /* only s3 keeps timing out */
        produced += (long)(w->pool_count - before);
        deliver_all(w, 0, 1000);
    }
    printf("  s3 timed out %d times; messages produced: %ld; s3 agreed=%s\n", rounds, produced,
           vname(w->node[S3].attribute.agreed_value));
    for (int r = 0; r < rounds; r++) {
        size_t before = w->pool_count;
        fire_timer(w, S2);                          /* s2 has learned v1 but has no initial value */
        produced += (long)(w->pool_count - before);
        deliver_all(w, 0, 1000);
    }
    printf("  s2 (learned v1, initial nil) timed out %d times; messages produced: %ld; s3 agreed=%s\n", rounds,
           produced, vname(w->node[S3].attribute.agreed_value));
    int stuck = w->node[S3].attribute.agreed_value.kind == PAXOS_VALUE_NIL;
    fire_timer(w, S1);                              /* control: s1 has a value of its own */
    deliver_all(w, 0, 1000);
    printf("  control: one timeout of s1 (initial v1) with delivery -> s3 agreed=%s\n",
           vname(w->node[S3].attribute.agreed_value));
    print_violations(w);
    printf("RESULT H13: Q7 %s\n", stuck ? "VIOLATED when the node that keeps timing out has no initial value" : "held");
    world_free(w);
    return stuck ? 1 : 0;
}
