/*
 * H1 (Q8): two competing proposers can pre-empt each other forever.
 *
 * s1 proposes v1, s2 proposes v2, s3 has no value.  Every message is
 * delivered (none dropped, none duplicated).  Each round:
 *   1. the current proposer P completes phase 1 with a majority and
 *      broadcasts AcceptRequest(n);
 *   2. before those AcceptRequests arrive, the other proposer Q times out;
 *      its ballot is Q.n_p + 1 = n + 1 (paxos_start_propose, line 243), so all
 *      acceptors promise it (handle_request, line 349);
 *   3. P's AcceptRequests are then rejected (line 357), so P never decides;
 *   4. roles swap.
 * The test runs ROUNDS rounds and checks that the global state after round r
 * and after round r+2 are identical up to a shift of the ballot numbers and
 * session ids, i.e. the pattern is a lasso that can repeat forever.
 */
#include "harness.h"

typedef struct {
    PaxosInt n_p, n_a, pn, sid;
    int va, agreed, phase, value;
    PaxosInt success, responses;
} Shape;

static void shape_of(const Sys *s, Shape out[NN], PaxosInt base_ballot, PaxosInt base_sid[NN])
{
    for (int i = 0; i < NN; ++i) {
        const PaxosServerAttribute *a = &s->node[i].attribute;
        memset(&out[i], 0, sizeof(out[i]));
        out[i].n_p = a->n_p - base_ballot;
        out[i].n_a = a->n_a;
        out[i].pn = a->proposer.n ? a->proposer.n - base_ballot : 0;
        out[i].sid = a->proposer.session_id - base_sid[i];
        out[i].va = vid_of(a->v_a);
        out[i].agreed = vid_of(a->agreed_value);
        out[i].phase = (int)a->proposer.phase;
        out[i].value = vid_of(a->proposer.value);
        out[i].success = a->proposer.success_count;
        out[i].responses = a->proposer.response_count;
    }
}

int main(int argc, char **argv)
{
    int rounds = argc > 1 ? atoi(argv[1]) : 40;
    int init[NN] = {1, 2, 0};
    Sys s;
    sys_init(&s, init);
    s.verbose = 0;

    long delivered = 0, dropped = 0;
    Shape shapes[3][NN];
    PaxosInt max_ballot = 0;

    ev_timer(&s, 0); /* s1 starts */
    for (int r = 0; r < rounds; ++r) {
        int p = r % 2, q = 1 - p;
        delivered += deliver_all_kind(&s, PAXOS_PROPOSE_REQUEST, 0);
        delivered += deliver_all_kind(&s, PAXOS_PROPOSE_RESPONSE, 0); /* take the advancing successor */
        CHECK(phase_is(&s, p, PAXOS_PHASE_ACCEPT), "round %d: s%d did not reach the accept phase", r, p + 1);
        PaxosInt n = s.node[p].attribute.proposer.n;
        CHECK(count_kind(&s, PAXOS_ACCEPT_REQUEST) == NN, "round %d: expected 3 AcceptRequests", r);

        ev_timer(&s, q); /* competitor times out before the AcceptRequests arrive */
        CHECK(s.node[q].attribute.proposer.n == n + 1, "round %d: competitor ballot %" PRId64 " != %" PRId64,
              r, s.node[q].attribute.proposer.n, n + 1);
        delivered += deliver_all_kind(&s, PAXOS_PROPOSE_REQUEST, 0);
        delivered += deliver_all_kind(&s, PAXOS_ACCEPT_REQUEST, 0);
        delivered += deliver_all_kind(&s, PAXOS_ACCEPT_RESPONSE, 0);
        CHECK(count_kind(&s, PAXOS_DECIDE_REQUEST) == 0, "round %d: a Decide was sent", r);
        CHECK(!any_learned(&s), "round %d: some node learned", r);
        CHECK(!s.failed, "round %d: harness reported %s: %s", r, s.violated, s.err);
        if (n + 1 > max_ballot) max_ballot = n + 1;

        if (r < 3 || r == rounds - 1) {
            char title[64];
            snprintf(title, sizeof(title), "after round %d (s%d pre-empted by s%d)", r, p + 1, q + 1);
            print_sys(&s, title);
        }
        if (r >= rounds - 3) {
            PaxosInt base_sid[NN];
            for (int i = 0; i < NN; ++i) base_sid[i] = s.node[i].attribute.proposer.session_id;
            /* normalise: ballots relative to the newest ballot, sids relative to each node */
            shape_of(&s, shapes[r - (rounds - 3)], n + 1, base_sid);
            for (int i = 0; i < NN; ++i) shapes[r - (rounds - 3)][i].sid = 0;
        }
    }
    /* state after round R-3 and R-1 have the same proposer roles: compare shapes */
    int same = memcmp(shapes[0], shapes[2], sizeof(shapes[0])) == 0;
    printf("rounds=%d deliveries=%ld drops=%ld max ballot=%" PRId64 " pending=%zu\n",
           rounds, delivered, dropped, max_ballot, s.pool.n);
    printf("state(round %d) == state(round %d) up to ballot/session shift: %s\n",
           rounds - 3, rounds - 1, same ? "yes" : "no");
    CHECK(same, "the pattern is not periodic");
    printf("VERDICT H1: confirmed - %d rounds of duelling proposers, every message delivered, "
           "no Decide sent, no node learned; the round pattern repeats (lasso)\n", rounds);
    sys_free(&s);
    return 0;
}
