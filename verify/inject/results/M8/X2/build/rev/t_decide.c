#include "/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-34/input/paxos.h"
#include <stdio.h>
#include <assert.h>
static PaxosServer step(PaxosServer*s,PaxosMessage m){ PaxosSuccessors o; assert(paxos_message_handler(s,&m,&o)==PAXOS_OK); assert(o.count==1); PaxosServer r=o.nodes[0]; o.nodes[0]=(PaxosServer){0}; paxos_successors_free(&o); paxos_server_free(s); return r; }
int main(void){
  PaxosAddress p[3]={paxos_text("s1"),paxos_text("s2"),paxos_text("s3")};
  PaxosServer s; assert(paxos_new_server(&s,p,3,2,paxos_nil())==PAXOS_OK);
  PaxosMessage a={.kind=PAXOS_ACCEPT_REQUEST,.from=p[0],.to=p[2],.session_id=1};
  a.data.accept_request.n=3; a.data.accept_request.value=paxos_string(paxos_text("v1"));
  s=step(&s,a);
  PaxosMessage d={.kind=PAXOS_DECIDE_REQUEST,.from=p[1],.to=p[2],.session_id=1};
  d.data.decide_request.value=paxos_string(paxos_text("v2"));
  s=step(&s,d);
  printf("after Accept(3,v1), Decide(v2): n_a=%lld v_a=%.*s agreed=%.*s\n",(long long)s.attribute.n_a,(int)s.attribute.v_a.data.text.length,s.attribute.v_a.data.text.data,(int)s.attribute.agreed_value.data.text.length,s.attribute.agreed_value.data.text.data);
  d.data.decide_request.value=paxos_string(paxos_text("v1"));
  s=step(&s,d);
  printf("after second Decide(v1): agreed=%.*s\n",(int)s.attribute.agreed_value.data.text.length,s.attribute.agreed_value.data.text.data);
  /* Q4 as an assertion on the handler in isolation */
  assert(paxos_value_equals(s.attribute.agreed_value,paxos_string(paxos_text("v2"))) && "agreed_value must not change once set");
  paxos_server_free(&s); return 0; }
