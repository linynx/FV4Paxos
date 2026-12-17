#include "paxos.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#ifdef NDEBUG
#error "Regression checks require assertions; compile with -UNDEBUG"
#endif

static void drain(PaxosServer *s) {
    PaxosMessageList out = paxos_handler_response(s);
    paxos_message_list_free(&out);
}

int main(void) {
    const PaxosAddress peers[] = {paxos_text("s1"),paxos_text("s2"),paxos_text("s3")};
    PaxosServer s;
    assert(paxos_new_server(&s,peers,3,0,paxos_string(paxos_text("v1")))==PAXOS_OK);
    assert(paxos_start_propose(&s)==PAXOS_OK);
    drain(&s);
    PaxosMessage reply={0};
    reply.kind=PAXOS_PROPOSE_RESPONSE;
    reply.from=peers[0]; reply.to=peers[0]; reply.session_id=1;
    reply.data.propose_response.ok=true;
    PaxosSuccessors first,duplicate,stale,both;
    assert(paxos_message_handler(&s,&reply,&first)==PAXOS_OK && first.count==1);
    assert(s.attribute.proposer.response_count==0 && !s.attribute.proposer.responses[0]);
    PaxosServer *one=&first.nodes[0];
    assert(paxos_message_handler(one,&reply,&duplicate)==PAXOS_OK && duplicate.count==1);
    assert(duplicate.nodes[0].attribute.proposer.response_count==1);
    reply.from=peers[1]; reply.session_id=0;
    assert(paxos_message_handler(one,&reply,&stale)==PAXOS_OK && stale.count==1);
    assert(stale.nodes[0].attribute.proposer.response_count==1);
    reply.session_id=1;
    assert(paxos_message_handler(one,&reply,&both)==PAXOS_OK && both.count==2);
    assert(both.nodes[0].attribute.proposer.phase==PAXOS_PHASE_ACCEPT);
    assert(both.nodes[1].attribute.proposer.phase==PAXOS_PHASE_PROPOSE);
    both.nodes[0].attribute.proposer.responses[2]=true;
    assert(!both.nodes[1].attribute.proposer.responses[2]);
    assert(!one->attribute.proposer.responses[1]);
    paxos_successors_free(&both); paxos_successors_free(&stale);
    paxos_successors_free(&duplicate); paxos_successors_free(&first);

    s.attribute.agreed_value=paxos_string(paxos_text("v1"));
    s.attribute.proposer.responses[1]=true;
    s.attribute.proposer.response_count=1;
    PaxosServerAttribute snap;
    assert(paxos_server_attribute(&s,&snap)==PAXOS_OK);
    assert(paxos_start_propose(&s)==PAXOS_OK);
    assert(s.attribute.agreed_value.kind==PAXOS_VALUE_STRING);
    assert(s.attribute.proposer.session_id==2 && s.attribute.proposer.response_count==0);
    assert(!s.attribute.proposer.responses[1] && snap.proposer.responses[1]);
    s.attribute.n_p=INT64_MAX; s.attribute.proposer.session_id=INT64_MAX;
    assert(paxos_start_propose(&s)==PAXOS_OK);
    assert(s.attribute.proposer.n==INT64_MIN && s.attribute.proposer.session_id==INT64_MIN);
    paxos_server_free(&s);
    assert(snap.proposer.responses[1]);
    paxos_server_attribute_free(&snap);

    char left[]="same",right[]="same";
    assert(paxos_value_equals(paxos_string(paxos_text(left)),paxos_string(paxos_text(right))));
    puts("C handler regressions passed: input/successor isolation, duplicate/stale replies, retry reset, decision retention, snapshot lifetime, wraparound, value equality.");
    return 0;
}
