/* H4 (Q2a, Q4) with a single proposer, and H5 (assertion: a plain timer retry by the
 * deciding proposer itself is harmless).
 * s1 (v1) is the only node with a value. It decides v1 everywhere, retries on its timer
 * (value unchanged), then the scheduler submits paxos_send_command(s1, v2). */
#include "harness.h"

int main(void)
{
    Sys s;
    harness_globals();
    PaxosValue init[NNODES] = {V1, NIL_V, NIL_V};
    sys_init(&s, init);
    s.verbose = 1;
    fire_timer(&s, 0);
    drain(&s);
    dump(&s, "after s1 decides v1");
    fire_timer(&s, 0);
    drain(&s);
    dump(&s, "after a second timer round by s1 (same value)");
    printf("after self-retry: Q4=%ld Q2a=%ld\n", s.q4, s.q2a);
    command(&s, 0, V2);
    drain(&s);
    dump(&s, "after paxos_send_command(s1, v2)");
    print_counters(&s);
    printf("RESULT: Q4 %s, Q2a %s\n", s.q4 ? "VIOLATED" : "held", s.q2a ? "VIOLATED" : "held");
    sys_free(&s);
    return 0;
}
