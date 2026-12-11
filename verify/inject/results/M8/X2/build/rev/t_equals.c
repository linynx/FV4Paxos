#include "/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-34/input/paxos.h"
#include <stdio.h>
#include <assert.h>
int main(void){
  PaxosAddress p[3]={paxos_text("s1"),paxos_text("s2"),paxos_text("s3")};
  PaxosServer a,b; assert(paxos_new_server(&a,p,3,0,paxos_nil())==PAXOS_OK);
  assert(paxos_server_copy(&a,&b)==PAXOS_OK);
  b.attribute.agreed_value=paxos_string(paxos_text("v1"));
  b.attribute.proposer.session_id=7;
  bool eq; assert(paxos_server_equals(&a,&b,&eq)==PAXOS_OK);
  printf("server_equals(undecided, decided+other session) = %d ; hashes equal = %d\n",eq,paxos_server_hash(&a)==paxos_server_hash(&b));
  /* message equality ignores n_p of a propose response */
  PaxosMessage m1={.kind=PAXOS_PROPOSE_RESPONSE,.from=p[0],.to=p[1],.session_id=1};
  PaxosMessage m2=m1; m2.data.propose_response.n_p=5;
  printf("message_equals=%d hash_equal=%d\n",paxos_message_equals(&m1,&m2),paxos_message_hash(&m1)==paxos_message_hash(&m2));
  paxos_server_free(&a); paxos_server_free(&b);
  /* expectation of a sound state dedupe: equal => equal hash, and decided != undecided */
  assert(!eq && "server_equals must distinguish agreed_value");
  return 0; }
