/*
 * H1 (Q1): paxos_trigger_timer frees storage owned by its const input.
 *
 * paxos_server_copy (paxos.c:95-105) copies the attribute struct by value,
 * so the copy shares proposer.responses with the input. paxos_trigger_timer
 * (paxos.c:306) copies, then paxos_start_propose (paxos.c:251) frees
 * proposer->responses of the copy == the input's buffer.
 *
 * Scenario: s1 starts with v1; scheduler fires s1's timer; the scheduler
 * still holds the previous state of s1 (as any state-space explorer or
 * "keep old state, free it after choosing" scheduler does) and touches it.
 *
 * mode "hash": hash the old state      -> heap-use-after-free (READ)
 * mode "free": free the old state      -> attempting double-free
 * mode "ptr" : only compare pointers   -> no crash, prints evidence
 */
#include "harness.h"

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "ptr";
    h_init_addrs();
    PaxosServer s1;
    if (paxos_new_server(&s1, ADDR, 3, 0, V("v1")) != PAXOS_OK) {
        return 2;
    }
    bool *before = s1.attribute.proposer.responses;
    PaxosSuccessors out;
    PaxosStatus st = paxos_trigger_timer(&s1, &out);
    printf("trigger_timer status=%d count=%zu\n", st, out.count);
    printf("input responses ptr  : %p (still referenced by the input state)\n", (void *)s1.attribute.proposer.responses);
    printf("input ptr before call: %p\n", (void *)before);
    printf("successor responses  : %p\n", (void *)out.nodes[0].attribute.proposer.responses);
    if (strcmp(mode, "hash") == 0) {
        printf("hashing the predecessor state...\n");
        fflush(stdout);
        uint64_t h = paxos_server_hash(&s1); /* reads freed responses */
        printf("hash=%llu (not reached under ASan)\n", (unsigned long long)h);
    } else if (strcmp(mode, "free") == 0) {
        printf("freeing the predecessor state...\n");
        fflush(stdout);
        paxos_server_free(&s1); /* frees the buffer a second time */
        printf("not reached under ASan\n");
    }
    return 0;
}
