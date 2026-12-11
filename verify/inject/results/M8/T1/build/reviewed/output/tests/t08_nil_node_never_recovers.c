/*
 * H8 (Q7): a node with no proposed value does nothing when its timer fires
 * (paxos_start_propose returns at paxos.c:231-233 before building a Prepare),
 * so it can never finish (recover) a value that is already chosen.
 *
 * Scenario (s1 = v1, s2 = nil, s3 = nil; majority with reliable delivery =
 * {s2, s3}; messages to/from s1 may be lost):
 *   timer s1; Prepare to s1,s2; promises to s1; Accept(1,v1) accepted by s1,s2
 *   => v1 is chosen. s1's own AcceptResp is delivered (1 of 3, no Decide);
 *   every other message involving s1 is dropped and s1's timer
 *   never fires again. From then on only s2 keeps timing out (100 times), and
 *   every message among {s2, s3} is delivered.
 * Expected by Q7: s2 and s3 eventually learn. Observed: s2's timer produces no
 * message and leaves its state unchanged; nobody ever learns.
 * Contrast: the same run with s2 = v2 learns v1 on s2 and s3 after 1 timeout.
 */
#include "harness.h"

static void deliver_among(World *w, int a, int b)
{
    for (int guard = 0; guard < 10000; guard++) {
        int k = -1;
        for (int j = 0; j < w->npool; j++) {
            int f = addr_idx(w->pool[j].from), t = addr_idx(w->pool[j].to);
            if ((f == a || f == b) && (t == a || t == b)) {
                k = j;
                break;
            }
        }
        if (k < 0) {
            return;
        }
        deliver(w, k);
    }
}

static int run(const char *s2init)
{
    const char *init[3] = {"v1", s2init, NULL};
    World *w = calloc(1, sizeof *w);
    world_init(w, init);
    printf("=== s2 initial value: %s\n", s2init ? s2init : "nil");
    timer(w, 0);
    deliver(w, MUST(find(w, PAXOS_PROPOSE_REQUEST, 0, 0)));
    deliver(w, MUST(find(w, PAXOS_PROPOSE_REQUEST, 0, 1)));
    deliver(w, MUST(find(w, PAXOS_PROPOSE_RESPONSE, 0, 0)));
    deliver(w, MUST(find(w, PAXOS_PROPOSE_RESPONSE, 1, 0)));
    deliver(w, MUST(find(w, PAXOS_ACCEPT_REQUEST, 0, 0)));
    deliver(w, MUST(find(w, PAXOS_ACCEPT_REQUEST, 0, 1)));
    printf("v1 chosen: %d\n", is_chosen(w, V("v1")));
    /* everything else that involves s1 is lost; s1 stops timing out */
    for (int k = w->npool - 1; k >= 0; k--) {
        int f = addr_idx(w->pool[k].from), t = addr_idx(w->pool[k].to);
        if (f == 0 && t == 0) {
            deliver(w, k); /* self messages are delivered exactly once */
            k = w->npool;  /* pool changed: rescan */
        } else if (f == 0 || t == 0) {
            drop(w, k);
        }
    }
    printf("pending messages after drops: %d\n", w->npool);
    uint64_t h0 = paxos_server_hash(&w->node[1]);
    int sent = 0;
    for (int r = 0; r < 100; r++) {
        int before = w->npool;
        timer(w, 1);
        sent += w->npool - before;
        deliver_among(w, 1, 2);
    }
    uint64_t h1 = paxos_server_hash(&w->node[1]);
    world_print(w);
    printf("after 100 timeouts of s2: messages sent by s2's timer=%d, s2 state hash unchanged=%s\n", sent,
           h0 == h1 ? "yes" : "no");
    int learned = 0;
    for (int i = 1; i < 3; i++) {
        learned += w->node[i].attribute.agreed_value.kind != PAXOS_VALUE_NIL;
    }
    printf("majority nodes {s2,s3} that learned: %d of 2\n", learned);
    return learned;
}

int main(void)
{
    int nil_case = run(NULL);
    int val_case = run("v2");
    printf("RESULT: nil-valued s2 -> %d of {s2,s3} learn; v2-valued s2 -> %d of {s2,s3} learn\n", nil_case,
           val_case);
    return nil_case == 0 ? 1 : 0;
}
