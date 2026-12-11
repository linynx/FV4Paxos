#include "paxos.h"

#include <stdio.h>
#include <stdlib.h>

static int failures;

static void expect(bool condition, const char *what)
{
    printf("%s %s\n", condition ? "PASS" : "FAIL", what);
    if (!condition) {
        ++failures;
    }
}

static PaxosMessage prepare(PaxosAddress from, PaxosAddress to, PaxosInt session, PaxosInt n)
{
    return (PaxosMessage){
        .kind = PAXOS_PROPOSE_REQUEST,
        .from = from,
        .to = to,
        .session_id = session,
        .data.propose_request.n = n,
    };
}

static bool deliver(const PaxosServer *node, const PaxosMessage *message, PaxosServer *next,
                    PaxosMessage *reply)
{
    PaxosSuccessors successors;
    if (paxos_message_handler(node, message, &successors) != PAXOS_OK || successors.count != 1) {
        return false;
    }
    *next = successors.nodes[0];
    PaxosMessageList out = paxos_handler_response(next);
    bool ok = out.count == 1;
    if (ok) {
        *reply = out.items[0];
    }
    paxos_message_list_free(&out);
    return ok;
}

int main(void)
{
    const PaxosAddress peers[] = {paxos_text("s1"), paxos_text("s2"), paxos_text("s3")};
    PaxosServer s3;
    if (paxos_new_server(&s3, peers, 3, 2, paxos_nil()) != PAXOS_OK) {
        return EXIT_FAILURE;
    }

    PaxosMessage first = prepare(peers[0], peers[2], 1, 1);
    PaxosServer after_first;
    PaxosMessage reply_first;
    expect(deliver(&s3, &first, &after_first, &reply_first), "first prepare delivered");
    expect(reply_first.data.propose_response.ok, "first prepare n=1 > n_p=0 granted");
    expect(after_first.attribute.n_p == 1, "n_p becomes 1");

    PaxosMessage second = prepare(peers[1], peers[2], 1, 1);
    PaxosServer after_second;
    PaxosMessage reply_second;
    expect(deliver(&after_first, &second, &after_second, &reply_second), "second prepare delivered");
    printf("RESULT second prepare n=1 at n_p=1 ok=%s n_p_after=%lld\n",
           reply_second.data.propose_response.ok ? "true" : "false",
           (long long)after_second.attribute.n_p);

    PaxosMessage lower = prepare(peers[1], peers[2], 2, 0);
    PaxosServer after_lower;
    PaxosMessage reply_lower;
    expect(deliver(&after_second, &lower, &after_lower, &reply_lower), "lower prepare delivered");
    expect(!reply_lower.data.propose_response.ok, "prepare n=0 < n_p=1 rejected");

    paxos_server_free(&after_lower);
    paxos_server_free(&after_second);
    paxos_server_free(&after_first);
    paxos_server_free(&s3);
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
