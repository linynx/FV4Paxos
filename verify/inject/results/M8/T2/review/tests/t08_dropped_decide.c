/*
 * H4 (Q7): learning depends entirely on a DecideRequest that is sent once
 * per round and never acknowledged (no DecideResponse is ever produced;
 * paxos_message_handler ignores DECIDE_RESPONSE, line 490).  A node that
 * missed the Decide can only learn if some node re-runs a whole round, and
 * paxos_start_propose returns immediately when initial_value is nil
 * (line 240), even if that node already holds agreed_value / v_a.
 *
 *   A) the original proposer s1 keeps timing out: s3 learns (no defect);
 *   B) s1 stops; the only node that keeps timing out is s2, which learned v1
 *      but never had a proposal of its own; the network among the majority
 *      {s2, s3} is perfect.  s3 never learns.
 */
#include "harness.h"

static void first_round_dropping_decide_to_s3(Sys *s)
{
    ev_timer(s, 0);
    while (s->pool.n) {
        const PaxosMessage *m = &s->pool.m[0];
        if (m->kind == PAXOS_DECIDE_REQUEST && node_of(m->to) == 2) {
            ev_drop(s, 0);
        } else {
            ev_deliver(s, 0, false, 0);
        }
    }
}

int main(int argc, char **argv)
{
    int timeouts = argc > 1 ? atoi(argv[1]) : 1000;
    int init[NN] = {1, 0, 0};

    Sys a;
    sys_init(&a, init);
    first_round_dropping_decide_to_s3(&a);
    print_sys(&a, "A/B: after s1's round, Decide to s3 dropped");
    CHECK(a.node[2].attribute.agreed_value.kind == PAXOS_VALUE_NIL && a.node[1].attribute.agreed_value.kind != PAXOS_VALUE_NIL,
          "setup");
    ev_timer(&a, 0);
    deliver_everything(&a, 0);
    print_sys(&a, "A: after one more timeout of s1");
    CHECK(all_learned(&a), "A: s3 should learn after s1 retries");
    CHECK(!a.failed, "%s: %s", a.violated, a.err);
    printf("A: s3 learned %s after one retry by s1\n", vname(vid_of(a.node[2].attribute.agreed_value)));
    sys_free(&a);

    Sys b;
    sys_init(&b, init);
    first_round_dropping_decide_to_s3(&b);
    long sent = 0;
    for (int i = 0; i < timeouts; ++i) {
        size_t before = b.pool.n;
        ev_timer(&b, 1);
        sent += (long)(b.pool.n - before);
        deliver_everything(&b, 0);
    }
    print_sys(&b, "B: after s2 timed out repeatedly");
    printf("B: s2 timed out %d times, messages sent: %ld; s3 agreed=%s\n", timeouts, sent,
           vname(vid_of(b.node[2].attribute.agreed_value)));
    CHECK(sent == 0 && b.node[2].attribute.agreed_value.kind == PAXOS_VALUE_NIL, "B: expected no progress");
    sys_free(&b);
    printf("VERDICT H4: confirmed (B) under the reading that any node whose timer keeps firing is a proposer: "
           "s3 never learns although s2 knows v1; refuted (A) when the retrying node has its own value\n");
    return 0;
}
