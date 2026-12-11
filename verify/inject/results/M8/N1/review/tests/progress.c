#include "scheduler.h"

static void idle_timers(void)
{
    Network net;
    network_init(&net, paxos_nil(), paxos_nil(), paxos_nil());
    for (int i = 0; i < NODE_COUNT; ++i) {
        assert(paxos_timer_remaining_time(paxos_next_timer(&net.nodes[i])) == 0);
        timer(&net, i);
        assert(net.nodes[i].attribute.proposer.phase == PAXOS_PHASE_NONE);
        expect_no_learning(&net);
        assert(net.count == 0);
    }
    puts("All three timers were enabled in an undecided state with an empty network.");
    network_free(&net);
}

static void rejection_first(void)
{
    Network net;
    network_init(&net, value("v1"), paxos_nil(), paxos_nil());
    for (int round = 1; round <= 4; ++round) {
        timer(&net, S1);
        assert(net.nodes[S1].attribute.proposer.n == round);
        deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S1);
        assert(reply_ok(deliver(&net, PAXOS_PROPOSE_RESPONSE, S1, S1)));
        for (int remote = S2; remote <= S3; ++remote) {
            size_t request = find(&net, PAXOS_PROPOSE_REQUEST, S1, remote, ANY);
            deliver_index(&net, request, true, ADVANCE);
            deliver_index(&net, request, false, ADVANCE);
            size_t reject = find(&net, PAXOS_PROPOSE_RESPONSE, remote, S1, REJECTED);
            deliver_index(&net, reject, false, ADVANCE);
            size_t success = find(&net, PAXOS_PROPOSE_RESPONSE, remote, S1, OK);
            deliver_index(&net, success, false, ADVANCE);
        }
        const PaxosProposer *proposer = &net.nodes[S1].attribute.proposer;
        assert(proposer->response_count == 3 && proposer->success_count == 1);
        assert(net.count == 0 && net.accepted_count == 0);
        expect_no_learning(&net);
    }
    puts("Four fully delivered rounds; first replies left s1 at 1/3 with no Accept.");
    network_free(&net);
}

static void retry_before_replies(void)
{
    Network net;
    network_init(&net, value("v1"), paxos_nil(), paxos_nil());
    timer(&net, S1);
    for (int round = 1; round <= 4; ++round) {
        for (int i = 0; i < NODE_COUNT; ++i) {
            PaxosMessage request = deliver(&net, PAXOS_PROPOSE_REQUEST, S1, i);
            assert(request.session_id == round);
        }
        timer(&net, S1);
        for (int i = 0; i < NODE_COUNT; ++i) {
            PaxosMessage reply = deliver(&net, PAXOS_PROPOSE_RESPONSE, i, S1);
            assert(reply.session_id == round && reply_ok(reply));
        }
        const PaxosProposer *proposer = &net.nodes[S1].attribute.proposer;
        assert(proposer->session_id == round + 1 && proposer->response_count == 0);
        assert(net.count == 3 && pending_kind(&net, PAXOS_PROPOSE_REQUEST) == 3);
        assert(net.accepted_count == 0);
        expect_no_learning(&net);
    }
    puts("Four rounds superseded; all their replies were delivered; round 5 is queued.");
    network_free(&net);
}

static void majority_only(void)
{
    Network net;
    network_init(&net, value("v1"), paxos_nil(), paxos_nil());
    for (int round = 1; round <= 4; ++round) {
        timer(&net, S1);
        for (size_t steps = 0; net.count != 0; ++steps) {
            assert(steps < 64);
            PaxosMessage message = net.pending[0];
            int from = address_index(&net, message.from);
            int to = address_index(&net, message.to);
            if (to == S3 || from == S3) {
                assert(to != from);
                remove_pending(&net, 0);
            } else {
                deliver_index(&net, 0, false, ADVANCE);
            }
        }
        assert(chosen(&net, round, value("v1")));
        expect_learned(&net, S1, value("v1"));
        expect_learned(&net, S2, value("v1"));
        expect_learned(&net, S3, paxos_nil());
    }
    puts("Four chosen rounds with reliable s1/s2 traffic; s3 never learned.");
    network_free(&net);
}

static void wait_for_third(bool in_accept)
{
    Network net;
    network_init(&net, value("v1"), paxos_nil(), paxos_nil());
    for (int round = 1; round <= 4; ++round) {
        timer(&net, S1);
        assert(net.nodes[S1].attribute.proposer.n == round);
        drop(&net, PAXOS_PROPOSE_REQUEST, S1, S3);
        deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S1);
        deliver(&net, PAXOS_PROPOSE_REQUEST, S1, S2);
        deliver(&net, PAXOS_PROPOSE_RESPONSE, S1, S1);
        size_t second = find(&net, PAXOS_PROPOSE_RESPONSE, S2, S1, OK);
        deliver_index(&net, second, false, in_accept ? ADVANCE : STAY);
        if (in_accept) {
            drop(&net, PAXOS_ACCEPT_REQUEST, S1, S3);
            deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S1);
            deliver(&net, PAXOS_ACCEPT_REQUEST, S1, S2);
            deliver(&net, PAXOS_ACCEPT_RESPONSE, S1, S1);
            second = find(&net, PAXOS_ACCEPT_RESPONSE, S2, S1, OK);
            deliver_index(&net, second, false, STAY);
            assert(chosen(&net, round, value("v1")));
        }
        const PaxosProposer *proposer = &net.nodes[S1].attribute.proposer;
        assert(proposer->phase == (in_accept ? PAXOS_PHASE_ACCEPT : PAXOS_PHASE_PROPOSE));
        assert(proposer->response_count == 2 && proposer->success_count == 2);
        assert(net.count == 0);
        assert(net.accepted_count == (size_t)(in_accept ? 2 * round : 0));
        expect_no_learning(&net);
    }
    puts(in_accept ? "Four 2/3 accept quorums; the stay successor emitted no Decide."
                   : "Four 2/3 prepare quorums; the stay successor emitted no Accept.");
    network_free(&net);
}

static void competing_timers(void)
{
    Network net;
    network_init(&net, value("v1"), value("v2"), value("v1"));
    for (int round = 1; round <= 4; ++round) {
        for (int i = 0; i < NODE_COUNT; ++i) {
            timer(&net, i);
            assert(net.nodes[i].attribute.proposer.n == round);
        }
        for (int i = 0; i < NODE_COUNT; ++i) {
            deliver(&net, PAXOS_PROPOSE_REQUEST, i, i);
        }
        drain(&net);
        for (int i = 0; i < NODE_COUNT; ++i) {
            const PaxosServerAttribute *attr = &net.nodes[i].attribute;
            assert(attr->n_p == round && attr->proposer.phase == PAXOS_PHASE_PROPOSE);
            assert(attr->proposer.response_count == 3 && attr->proposer.success_count == 1);
        }
        assert(net.count == 0 && net.accepted_count == 0);
        expect_no_learning(&net);
    }
    puts("Four competing rounds; each proposer got only its own promise; nothing learned.");
    network_free(&net);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if (strcmp(argv[1], "idle") == 0) {
        idle_timers();
    } else if (strcmp(argv[1], "rejection-first") == 0) {
        rejection_first();
    } else if (strcmp(argv[1], "early-retry") == 0) {
        retry_before_replies();
    } else if (strcmp(argv[1], "majority-only") == 0) {
        majority_only();
    } else if (strcmp(argv[1], "wait-for-third") == 0) {
        wait_for_third(false);
        wait_for_third(true);
    } else {
        assert(strcmp(argv[1], "competition") == 0);
        competing_timers();
    }
    return 0;
}
