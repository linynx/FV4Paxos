#include "scheduler.h"

static void drop_decide_to_minority(void)
{
    Scheduler s;
    init(&s, v1(), paxos_nil(), paxos_nil());
    timer(&s, S1);
    send(&s, PAXOS_PROPOSE_REQUEST, S1, S1);
    send(&s, PAXOS_PROPOSE_REQUEST, S1, S2);
    send(&s, PAXOS_PROPOSE_RESPONSE, S1, S1);
    send(&s, PAXOS_PROPOSE_RESPONSE, S2, S1);
    send(&s, PAXOS_ACCEPT_REQUEST, S1, S1);
    send(&s, PAXOS_ACCEPT_REQUEST, S1, S2);
    send(&s, PAXOS_ACCEPT_RESPONSE, S1, S1);
    send(&s, PAXOS_ACCEPT_RESPONSE, S2, S1);
    drop(&s, PAXOS_DECIDE_REQUEST, S1, S3);
    drain(&s);
    assert(eq(s.nodes[S3].attribute.agreed_value, paxos_nil()));
    timer(&s, S1);
    printf("first learned timer queued %zu messages\n", s.pending_count);
    drain(&s);
    assert(eq(s.nodes[S1].attribute.agreed_value, v1()));
    assert(eq(s.nodes[S2].attribute.agreed_value, v1()));
    PaxosValue learned = s.nodes[S3].attribute.agreed_value;
    assert(eq(learned, v1()) || eq(learned, paxos_nil()));
    printf("s3 after delivering all retry traffic: %s\n",
           eq(learned, v1()) ? "v1" : "nil");
    finish(&s);
}

static void restart_before_replies(void)
{
    Scheduler s;
    init(&s, v1(), paxos_nil(), paxos_nil());
    timer(&s, S1);
    for (int round = 1; round <= 12; ++round) {
        for (int i = 0; i < NODE_COUNT; ++i) {
            send(&s, PAXOS_PROPOSE_REQUEST, S1, i);
        }
        timer(&s, S1);
        for (int i = 0; i < NODE_COUNT; ++i) {
            send(&s, PAXOS_PROPOSE_RESPONSE, i, S1);
        }
        assert(s.nodes[S1].attribute.proposer.n == round + 1);
        assert(s.nodes[S1].attribute.proposer.response_count == 0);
        assert(s.pending_count == 3 && s.history_count == 0);
        unlearned(&s);
    }
    puts("fast retry: all requests and replies delivered for 12 sessions; 0 accepts and 0 learned");
    /* Close the finite prefix without leaving an outstanding self-message. */
    drop(&s, PAXOS_PROPOSE_REQUEST, S1, S2);
    drop(&s, PAXOS_PROPOSE_REQUEST, S1, S3);
    drain(&s);
    finish(&s);
}

static void wait_on_optional_successor(void)
{
    Scheduler s;
    init(&s, v1(), paxos_nil(), paxos_nil());
    for (int round = 1; round <= 12; ++round) {
        timer(&s, S1);
        drop(&s, PAXOS_PROPOSE_REQUEST, S1, S3);
        send(&s, PAXOS_PROPOSE_REQUEST, S1, S1);
        send(&s, PAXOS_PROPOSE_REQUEST, S1, S2);
        send(&s, PAXOS_PROPOSE_RESPONSE, S1, S1);
        deliver(&s, PAXOS_PROPOSE_RESPONSE, S2, S1, false, true);
        const PaxosProposer *p = &s.nodes[S1].attribute.proposer;
        assert(p->n == round && p->success_count == 2);
        assert(p->phase == PAXOS_PHASE_PROPOSE);
        assert(s.pending_count == 0 && s.history_count == 0);
        unlearned(&s);
    }
    puts("wait branch: 12 prepare quorums, 0 AcceptRequests, all s1/s2 traffic delivered");
    finish(&s);
}

static void duplicate_prepare_refusals(void)
{
    Scheduler s;
    init(&s, v1(), paxos_nil(), paxos_nil());
    for (int round = 1; round <= 12; ++round) {
        timer(&s, S1);
        send(&s, PAXOS_PROPOSE_REQUEST, S1, S1);
        send(&s, PAXOS_PROPOSE_RESPONSE, S1, S1);
        for (int peer = S2; peer <= S3; ++peer) {
            deliver(&s, PAXOS_PROPOSE_REQUEST, S1, peer, true, false);
            send(&s, PAXOS_PROPOSE_REQUEST, S1, peer);
            const size_t last = s.pending_count - 1;
            const PaxosMessage refusal = s.pending[last];
            assert(refusal.kind == PAXOS_PROPOSE_RESPONSE);
            assert(address_index(&s, refusal.from) == peer);
            assert(!refusal.data.propose_response.ok);
            deliver_at(&s, last, false, false);
            const size_t first = find(&s, PAXOS_PROPOSE_RESPONSE, peer, S1);
            assert(s.pending[first].data.propose_response.ok);
            deliver_at(&s, first, false, false);
        }
        const PaxosProposer *p = &s.nodes[S1].attribute.proposer;
        assert(p->n == round && p->phase == PAXOS_PHASE_PROPOSE);
        assert(p->success_count == 1 && p->response_count == 3);
        assert(s.pending_count == 0 && s.history_count == 0);
        unlearned(&s);
    }
    puts("duplicate prepares: 24 remote grants arrived after refusals; 12 rounds, 0 accepts and 0 learned");
    finish(&s);
}

static void competing_requests(Scheduler *s, int winner)
{
    const int loser = 1 - winner;
    send(s, PAXOS_PROPOSE_REQUEST, S1, S1);
    send(s, PAXOS_PROPOSE_REQUEST, S2, S2);
    send(s, PAXOS_PROPOSE_REQUEST, S1, S2);
    send(s, PAXOS_PROPOSE_REQUEST, S2, S1);
    send(s, PAXOS_PROPOSE_REQUEST, winner, S3);
    send(s, PAXOS_PROPOSE_REQUEST, loser, S3);
}

static void reject_previous_accepts(Scheduler *s, int previous)
{
    for (int i = 0; i < NODE_COUNT; ++i) {
        send(s, PAXOS_ACCEPT_REQUEST, previous, i);
        const size_t at = find(s, PAXOS_ACCEPT_RESPONSE, i, previous);
        assert(!s->pending[at].data.accept_response.ok);
        deliver_at(s, at, false, false);
    }
}

static void competing_proposers(void)
{
    Scheduler s;
    init(&s, v1(), v2(), paxos_nil());
    int previous = -1;
    for (int round = 1; round <= 12; ++round) {
        const int winner = round % 2;
        timer(&s, S1);
        timer(&s, S2);
        competing_requests(&s, winner);
        if (previous >= 0) {
            reject_previous_accepts(&s, previous);
        }
        for (int proposer = S1; proposer <= S2; ++proposer) {
            send(&s, PAXOS_PROPOSE_RESPONSE, proposer, proposer);
            send(&s, PAXOS_PROPOSE_RESPONSE, S3, proposer);
            send(&s, PAXOS_PROPOSE_RESPONSE, 1 - proposer, proposer);
        }
        assert(s.nodes[winner].attribute.proposer.phase == PAXOS_PHASE_ACCEPT);
        assert(s.nodes[1 - winner].attribute.proposer.phase == PAXOS_PHASE_PROPOSE);
        assert(s.pending_count == 3 && s.history_count == 0);
        unlearned(&s);
        previous = winner;
    }
    timer(&s, S1);
    timer(&s, S2);
    competing_requests(&s, S1);
    reject_previous_accepts(&s, previous);
    assert(s.history_count == 0);
    puts("competition: 12 alternating accept phases, all 36 AcceptRequests rejected, 0 learned");
    /* This cleanup happens after the measured prefix. */
    drop(&s, PAXOS_PROPOSE_RESPONSE, S3, S1);
    drain(&s);
    finish(&s);
}


int main(void)
{
    drop_decide_to_minority();
    return 0;
}
