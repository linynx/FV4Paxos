#include "paxos.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

__attribute__((weak)) unsigned long inject_hit_count;

static const char *status_name(PaxosStatus status)
{
    return status == PAXOS_OK ? "OK" : status == PAXOS_PANIC ? "PANIC" : "NO_MEMORY";
}

int main(void)
{
    char left_bytes[] = "v1";
    char right_bytes[] = "v1";
    PaxosValue left = paxos_string((PaxosString){left_bytes, 2});
    PaxosValue right = paxos_string((PaxosString){right_bytes, 2});
    unsigned long before = inject_hit_count;
    bool distinct = paxos_value_equals(left, right);
    unsigned long hits_distinct = inject_hit_count - before;
    before = inject_hit_count;
    bool same = paxos_value_equals(left, left);
    unsigned long hits_same = inject_hit_count - before;
    printf("PROBE value_equals distinct_pointers=%s hits=%lu same_pointer=%s hits=%lu\n",
           distinct ? "true" : "false", hits_distinct, same ? "true" : "false", hits_same);

    const PaxosAddress peers[] = {paxos_text("s1"), paxos_text("s2"), paxos_text("s3")};
    PaxosServer node = {0};
    PaxosSuccessors started = {0};
    if (paxos_new_server(&node, peers, 3, 0, paxos_string(paxos_text("v1"))) != PAXOS_OK ||
        paxos_trigger_timer(&node, &started) != PAXOS_OK || started.count == 0) {
        fprintf(stderr, "setup failed\n");
        return EXIT_FAILURE;
    }
    PaxosServer *proposer = &started.nodes[0];
    char from_bytes[] = "s2";
    PaxosMessage reply = {
        .kind = PAXOS_PROPOSE_RESPONSE,
        .from = (PaxosAddress){from_bytes, 2},
        .to = peers[0],
        .session_id = proposer->attribute.proposer.session_id,
        .data.propose_response = {.ok = true, .n_p = proposer->attribute.proposer.n, .n_a = 0,
                                  .v_a = paxos_nil()},
    };
    before = inject_hit_count;
    PaxosSuccessors handled = {0};
    PaxosStatus status = paxos_message_handler(proposer, &reply, &handled);
    printf("PROBE handler phase=%s propose_response_from_copied_address=%s successors=%zu hits=%lu\n",
           paxos_phase_name(proposer->attribute.proposer.phase), status_name(status),
           status == PAXOS_OK ? handled.count : (size_t)0, inject_hit_count - before);
    if (status == PAXOS_OK) {
        paxos_successors_free(&handled);
    }
    paxos_successors_free(&started);
    paxos_server_free(&node);
    return EXIT_SUCCESS;
}
