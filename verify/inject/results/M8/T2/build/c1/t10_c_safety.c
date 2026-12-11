/*
 * H12 (Q1): assertion -- the public API has no out-of-bounds access, invalid
 * pointer use, use after free or signed overflow, including on its error
 * paths.  Built with ASan + UBSan (-fno-sanitize-recover=undefined), so any
 * such event aborts the program.
 *
 * Exercised paths:
 *   - zero peers and an out-of-range `me`: broadcast -> paxos_address PANIC
 *     inside paxos_start_propose (lines 254-270) via timer and command;
 *   - a reply whose sender is content-equal to a peer but stored elsewhere:
 *     server_index (line 382) compares pointers -> PANIC path at line 439;
 *   - DECIDE_RESPONSE / UNKNOWN / out-of-range message kinds in handler and
 *     hash;
 *   - n_p, session_id, success/response counters at INT64_MAX: next_int
 *     (line 206) wraps instead of overflowing;
 *   - paxos_server_attribute / _free, paxos_server_equals with different
 *     response lengths (PANIC path), paxos_set_response with an empty list,
 *     paxos_handler_response, successors_free, server/message hashes.
 */
#include "harness.h"

int main(void)
{
    harness_init_peers();
    PaxosStatus st;
    PaxosSuccessors succ;

    /* zero peers */
    PaxosServer z;
    st = paxos_new_server(&z, NULL, 0, 0, val_of(1));
    CHECK(st == PAXOS_OK, "new_server(0 peers)");
    st = paxos_trigger_timer(&z, &succ);
    printf("timer on 0-peer server: status=%d count=%zu\n", (int)st, succ.count);
    CHECK(st == PAXOS_PANIC && succ.count == 0, "expected PANIC");
    paxos_successors_free(&succ);
    printf("0-peer server hash=%016" PRIx64 "\n", paxos_server_hash(&z));
    paxos_server_free(&z);

    /* out-of-range me */
    PaxosServer bad;
    st = paxos_new_server(&bad, PEERS, NN, 7, val_of(1));
    CHECK(st == PAXOS_OK, "new_server(me=7)");
    PaxosCommand cmd = {PAXOS_PROPOSE_COMMAND, val_of(2)};
    PaxosMessageList out;
    st = paxos_send_command(&bad, &cmd, &out);
    printf("command on me=7: status=%d out=%zu initial_value=%s proposer.n=%" PRId64 " phase=%s\n", (int)st, out.count,
           vname(vid_of(bad.attribute.proposer.initial_value)), bad.attribute.proposer.n,
           paxos_phase_name(bad.attribute.proposer.phase));
    CHECK(st == PAXOS_PANIC, "expected PANIC");
    paxos_message_list_free(&out);
    PaxosAddress addr;
    CHECK(paxos_address(&bad, &addr) == PAXOS_PANIC, "address");
    paxos_server_free(&bad);
    st = paxos_new_server(&bad, PEERS, NN, -1, val_of(1));
    st = paxos_trigger_timer(&bad, &succ);
    CHECK(st == PAXOS_PANIC, "me=-1");
    paxos_successors_free(&succ);
    paxos_server_free(&bad);

    /* a normal node */
    PaxosServer n0;
    st = paxos_new_server(&n0, PEERS, NN, 0, val_of(1));
    CHECK(st == PAXOS_OK, "new_server");
    st = paxos_trigger_timer(&n0, &succ);
    CHECK(st == PAXOS_OK && succ.count == 1, "timer");
    PaxosServer p0 = succ.nodes[0];
    succ.count = 0;
    PaxosMessageList req = paxos_handler_response(&p0);
    CHECK(req.count == NN, "3 proposes");
    for (size_t i = 0; i < req.count; ++i) (void)paxos_message_hash(&req.items[i]);

    /* reply from a content-equal but differently stored address */
    static char other_s2[3] = {'s', '2', 0};
    PaxosMessage reply = {.kind = PAXOS_PROPOSE_RESPONSE, .from = {other_s2, 2}, .to = PEERS[0], .session_id = 1};
    reply.data.propose_response.ok = true;
    st = paxos_message_handler(&p0, &reply, &succ);
    printf("reply from content-equal address \"s2\" (different pointer): status=%d count=%zu\n", (int)st, succ.count);
    CHECK(st == PAXOS_PANIC && succ.count == 0, "expected PANIC");
    paxos_successors_free(&succ);

    /* unusual kinds */
    PaxosMessage dr = {.kind = PAXOS_DECIDE_RESPONSE, .from = PEERS[1], .to = PEERS[0]};
    st = paxos_message_handler(&p0, &dr, &succ);
    CHECK(st == PAXOS_OK && succ.count == 0, "decide response");
    paxos_successors_free(&succ);
    PaxosMessage un = {.kind = PAXOS_UNKNOWN_MESSAGE};
    st = paxos_message_handler(&p0, &un, &succ);
    CHECK(st == PAXOS_OK && succ.count == 0, "unknown");
    paxos_successors_free(&succ);
    st = paxos_message_handler(&p0, NULL, &succ);
    CHECK(st == PAXOS_OK && succ.count == 0, "null");
    PaxosMessage weird = un;
    memset(&weird.kind, 0xff, sizeof(weird.kind)); /* out-of-range kind */
    printf("hash(unknown)=%" PRIu64 " hash(kind=0x%x)=%" PRIu64 " hash(decide-response)=%016" PRIx64 "\n",
           paxos_message_hash(&un), (unsigned)weird.kind, paxos_message_hash(&weird), paxos_message_hash(&dr));

    /* counters at INT64_MAX */
    PaxosServer big;
    CHECK(paxos_server_copy(&p0, &big) == PAXOS_OK, "copy");
    big.attribute.n_p = INT64_MAX;
    big.attribute.proposer.session_id = INT64_MAX;
    st = paxos_trigger_timer(&big, &succ);
    CHECK(st == PAXOS_OK && succ.count == 1, "timer at INT64_MAX");
    printf("n_p=INT64_MAX -> next ballot %" PRId64 ", session %" PRId64 "\n", succ.nodes[0].attribute.proposer.n,
           succ.nodes[0].attribute.proposer.session_id);
    PaxosInt wrapped = succ.nodes[0].attribute.proposer.n;
    paxos_successors_free(&succ);
    /* such a ballot can never win a promise from an acceptor at n_p = INT64_MAX */
    PaxosMessage pr = {.kind = PAXOS_PROPOSE_REQUEST, .from = PEERS[0], .to = PEERS[0], .session_id = 1};
    pr.data.propose_request.n = wrapped;
    st = paxos_message_handler(&big, &pr, &succ);
    CHECK(st == PAXOS_OK && succ.count == 1, "propose");
    printf("ProposeRequest(n=%" PRId64 ") at n_p=INT64_MAX -> ok=%d\n", wrapped,
           succ.nodes[0].response.items[0].data.propose_response.ok);
    paxos_successors_free(&succ);
    big.attribute.proposer.success_count = INT64_MAX;
    big.attribute.proposer.response_count = INT64_MAX;
    PaxosMessage okr = {.kind = PAXOS_PROPOSE_RESPONSE, .from = PEERS[1], .to = PEERS[0],
                        .session_id = big.attribute.proposer.session_id};
    okr.data.propose_response.ok = true;
    st = paxos_message_handler(&big, &okr, &succ);
    printf("reply with counters at INT64_MAX: status=%d count=%zu success_count=%" PRId64 "\n", (int)st, succ.count,
           succ.count ? succ.nodes[succ.count - 1].attribute.proposer.success_count : 0);
    paxos_successors_free(&succ);
    paxos_server_free(&big);

    /* attribute snapshot, equals with mismatched lengths, set_response */
    PaxosServerAttribute snap;
    CHECK(paxos_server_attribute(&p0, &snap) == PAXOS_OK, "attribute");
    paxos_server_attribute_free(&snap);
    PaxosServer shorter;
    CHECK(paxos_server_copy(&p0, &shorter) == PAXOS_OK, "copy");
    shorter.attribute.proposer.responses_count = 1;
    bool eq = true;
    st = paxos_server_equals(&p0, &shorter, &eq);
    printf("equals(left 3 bits, right 1 bit): status=%d equal=%d\n", (int)st, eq);
    st = paxos_server_equals(&shorter, &p0, &eq);
    printf("equals(left 1 bit, right 3 bits): status=%d equal=%d\n", (int)st, eq);
    shorter.attribute.proposer.responses_count = NN;
    paxos_server_free(&shorter);
    PaxosMessageList empty = {0};
    CHECK(paxos_set_response(&p0, &empty) == PAXOS_OK, "set_response empty");
    CHECK(paxos_set_response(&p0, &req) == PAXOS_OK, "set_response 3");
    printf("server hash=%016" PRIx64 "\n", paxos_server_hash(&p0));
    paxos_message_list_free(&req);
    paxos_server_free(&p0);
    paxos_server_free(&n0);

    printf("VERDICT H12: confirmed - no ASan/UBSan report on any of the paths above (PANIC is returned, not "
           "undefined behaviour)\n");
    return 0;
}
