#include "scheduler.h"

static void prepare_response_metadata(void)
{
    Scheduler s;
    init(&s, v1(), v2(), paxos_nil());
    timer(&s, S1);
    timer(&s, S2);
    drop(&s, PAXOS_PROPOSE_REQUEST, S2, S1);
    drop(&s, PAXOS_PROPOSE_REQUEST, S2, S3);
    drop(&s, PAXOS_PROPOSE_REQUEST, S1, S3);
    send(&s, PAXOS_PROPOSE_REQUEST, S2, S2);
    send(&s, PAXOS_PROPOSE_RESPONSE, S2, S2);
    deliver(&s, PAXOS_PROPOSE_REQUEST, S1, S2, true, false);
    const PaxosMessage first = s.pending[find(&s, PAXOS_PROPOSE_RESPONSE, S2, S1)];
    timer(&s, S2);
    drop(&s, PAXOS_PROPOSE_REQUEST, S2, S1);
    drop(&s, PAXOS_PROPOSE_REQUEST, S2, S3);
    send(&s, PAXOS_PROPOSE_REQUEST, S2, S2);
    send(&s, PAXOS_PROPOSE_RESPONSE, S2, S2);
    send(&s, PAXOS_PROPOSE_REQUEST, S1, S2);
    const PaxosMessage second = s.pending[s.pending_count - 1];
    assert(!first.data.propose_response.ok && !second.data.propose_response.ok);
    assert(first.data.propose_response.n_p == 1 && second.data.propose_response.n_p == 2);
    assert(paxos_message_equals(&first, &second));
    assert(paxos_message_hash(&first) != paxos_message_hash(&second));
    puts("metadata: equal prepare refusals with n_p=1 and n_p=2 have different hashes");
    drain(&s);
    finish(&s);
}

static void decision_metadata(void)
{
    Scheduler s;
    init(&s, v1(), paxos_nil(), paxos_nil());
    timer(&s, S1);
    for (int i = S1; i <= S2; ++i) {
        send(&s, PAXOS_PROPOSE_REQUEST, S1, i);
        send(&s, PAXOS_PROPOSE_RESPONSE, i, S1);
    }
    for (int i = S1; i <= S2; ++i) {
        send(&s, PAXOS_ACCEPT_REQUEST, S1, i);
        send(&s, PAXOS_ACCEPT_RESPONSE, i, S1);
    }
    PaxosServer before;
    assert(paxos_server_copy(&s.nodes[S2], &before) == PAXOS_OK);
    send(&s, PAXOS_DECIDE_REQUEST, S1, S2);
    bool equal;
    assert(paxos_server_equals(&before, &s.nodes[S2], &equal) == PAXOS_OK);
    assert(equal);
    assert(paxos_server_hash(&before) != paxos_server_hash(&s.nodes[S2]));
    paxos_server_free(&before);
    send(&s, PAXOS_DECIDE_REQUEST, S1, S3);
    assert(s.nodes[S3].attribute.n_a == 0);
    assert(eq(s.nodes[S3].attribute.v_a, v1()));
    assert(voters(&s, 1, v1()) == ((1u << S1) | (1u << S2)));
    puts("metadata: learning can change a server hash without changing equality");
    puts("metadata: s3 learned v1 with v_a=v1 and n_a=0, before accepting");
    drain(&s);
    finish(&s);
}

int main(void)
{
    prepare_response_metadata();
    decision_metadata();
    return 0;
}
