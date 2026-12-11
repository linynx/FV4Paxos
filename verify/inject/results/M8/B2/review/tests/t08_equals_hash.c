/* Unusual behaviour U1: paxos_server_equals ignores agreed_value, session_id and the
 * outbox, while paxos_server_hash includes agreed_value and session_id. Two reachable
 * states that compare equal therefore hash differently, and a checker that deduplicates
 * states by equality alone would merge a decided node with an undecided one. */
#include "harness.h"

static void compare(const char *label, const PaxosServer *a, const PaxosServer *b)
{
    bool eq;
    die_status("paxos_server_equals", paxos_server_equals(a, b, &eq));
    printf("%s: equals=%d hash_a=%016llx hash_b=%016llx\n", label, eq,
           (unsigned long long)paxos_server_hash(a), (unsigned long long)paxos_server_hash(b));
}

int main(void)
{
    Sys s;
    harness_globals();
    PaxosValue init[NNODES] = {V1, NIL_V, NIL_V};
    sys_init(&s, init);
    /* (a) agreed_value only */
    fire_timer(&s, 0);
    PaxosServer undecided = {0};
    while (s.npool > 0) { /* deliver everything; snapshot s2 just before its DecideRequest */
        if (s.pool[0].kind == PAXOS_DECIDE_REQUEST && idx_of(s.pool[0].to) == 1)
            die_status("copy", paxos_server_copy(&s.node[1], &undecided));
        deliver_at(&s, 0, 0, 0);
    }
    printf("s2 decided=%s vs pre-decide copy=%s\n", vname(s.node[1].attribute.agreed_value),
           vname(undecided.attribute.agreed_value));
    compare("decided vs undecided s2", &s.node[1], &undecided);
    paxos_server_free(&undecided);
    sys_free(&s);

    /* (b) session_id only: two timer firings before any delivery */
    sys_init(&s, init);
    PaxosServer one, two;
    PaxosSuccessors succ;
    die_status("timer", paxos_trigger_timer(&s.node[0], &succ));
    one = succ.nodes[0];
    die_status("timer", paxos_trigger_timer(&one, &succ));
    two = succ.nodes[0];
    printf("session %lld n=%lld vs session %lld n=%lld\n", (long long)one.attribute.proposer.session_id,
           (long long)one.attribute.proposer.n, (long long)two.attribute.proposer.session_id,
           (long long)two.attribute.proposer.n);
    compare("timer once vs timer twice", &one, &two);
    paxos_server_free(&one);
    paxos_server_free(&two);
    sys_free(&s);
    return 0;
}
