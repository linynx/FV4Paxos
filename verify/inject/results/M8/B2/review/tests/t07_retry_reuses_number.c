/* H12 (Q7/Q8): a timer retry before the proposer's own PrepareRequest is delivered reuses
 * the same proposal number (n = n_p + 1 with n_p unchanged) under a new session. If the
 * old session's requests are delivered first, every promise for the new session is
 * rejected (n > n_p is strict) and the old session's ok replies are discarded (session
 * mismatch): the round is lost although no other proposer exists. */
#include "harness.h"

static int find_session(const Sys *s, PaxosMessageKind kind, int to, PaxosInt session)
{
    for (size_t k = 0; k < s->npool; k++)
        if (s->pool[k].kind == kind && idx_of(s->pool[k].to) == to && s->pool[k].session_id == session)
            return (int)k;
    return -1;
}

int main(void)
{
    Sys s;
    harness_globals();
    PaxosValue init[NNODES] = {V1, NIL_V, NIL_V};
    sys_init(&s, init);
    fire_timer(&s, 0);
    fire_timer(&s, 0);
    for (size_t k = 0; k < s.npool; k++)
        printf("pending PrepareRequest to %s: n=%lld session=%lld\n", NAMES[idx_of(s.pool[k].to)],
               (long long)s.pool[k].data.propose_request.n, (long long)s.pool[k].session_id);
    for (int to = 0; to < NNODES; to++) deliver_at(&s, (size_t)find_session(&s, PAXOS_PROPOSE_REQUEST, to, 1), 0, 0);
    for (int to = 0; to < NNODES; to++) deliver_at(&s, (size_t)find_session(&s, PAXOS_PROPOSE_REQUEST, to, 2), 0, 0);
    int oks = 0;
    for (size_t k = 0; k < s.npool; k++)
        if (s.pool[k].session_id == 2) oks += s.pool[k].data.propose_response.ok;
    printf("session-2 promises granted: %d of 3\n", oks);
    drain(&s);
    dump(&s, "after all messages delivered");
    const PaxosProposer *p = &s.node[0].attribute.proposer;
    printf("s1 proposer: phase=%s responses=%lld successes=%lld -> stuck until next timeout\n",
           paxos_phase_name(p->phase), (long long)p->response_count, (long long)p->success_count);
    fire_timer(&s, 0);
    drain(&s);
    dump(&s, "after one more timeout");
    sys_free(&s);
    return 0;
}
