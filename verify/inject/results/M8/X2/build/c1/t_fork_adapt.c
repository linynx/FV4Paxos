#include "net_adapt.h"
static int find(int kind,int from,int to){ for(int k=0;k<nq;k++) if(Q[k].kind==kind&&aidx(Q[k].from)==from&&aidx(Q[k].to)==to) return k; assert(0); return -1; }
int main(void){
  PaxosValue v1=paxos_string(paxos_text("v1")), v2=paxos_string(paxos_text("v2")), nil=paxos_nil();
  setup(v1,v2,nil);
  timer(0);                                   /* s1 Propose(1) to s1,s2,s3 */
  deliver(find(PAXOS_PROPOSE_REQUEST,0,0),1); deliver(find(PAXOS_PROPOSE_REQUEST,0,1),1); deliver(find(PAXOS_PROPOSE_REQUEST,0,2),1);
  deliver(find(PAXOS_PROPOSE_RESPONSE,0,0),1); deliver(find(PAXOS_PROPOSE_RESPONSE,2,0),1); /* quorum {s1,s3} -> advanced */
  deliver(find(PAXOS_ACCEPT_REQUEST,0,2),1);  /* only s3 accepts (1,v1) */
  /* s2 now proposes v2 with n=2 */
  timer(1);
  deliver(find(PAXOS_PROPOSE_REQUEST,1,1),1); deliver(find(PAXOS_PROPOSE_REQUEST,1,0),1); deliver(find(PAXOS_PROPOSE_REQUEST,1,2),1);
  deliver(find(PAXOS_PROPOSE_RESPONSE,1,1),1);
  /* second response gives quorum: look at both successors */
  PaxosMessage m=Q[find(PAXOS_PROPOSE_RESPONSE,0,1)]; PaxosSuccessors s; assert(paxos_message_handler(&N[1],&m,&s)==PAXOS_OK);
  printf("successors=%zu\n",s.count);
  for(size_t i=0;i<s.count;i++){ printf(" succ%zu phase=%s outbox=%zu",i,paxos_phase_name(s.nodes[i].attribute.proposer.phase),s.nodes[i].response.count);
    if(s.nodes[i].response.count) printf(" Accept(n=%lld,%s)",(long long)s.nodes[i].response.items[0].data.accept_request.n,vs(s.nodes[i].response.items[0].data.accept_request.value)); printf("\n"); }
  /* take continuing one (index 0), then deliver s3's promise reporting (1,v1) */
  { int k=find(PAXOS_PROPOSE_RESPONSE,0,1); Q[k]=Q[--nq]; paxos_server_free(&N[1]); N[1]=s.nodes[1]; s.nodes[1]=(PaxosServer){0}; paxos_successors_free(&s); put(1); }
  PaxosMessage m3=Q[find(PAXOS_PROPOSE_RESPONSE,2,1)]; assert(paxos_message_handler(&N[1],&m3,&s)==PAXOS_OK);
  printf("after s3's promise (n_a=%lld v_a=%s): successors=%zu\n",(long long)m3.data.propose_response.n_a,vs(m3.data.propose_response.v_a),s.count);
  for(size_t i=0;i<s.count;i++){ printf(" succ%zu phase=%s",i,paxos_phase_name(s.nodes[i].attribute.proposer.phase)); if(s.nodes[i].response.count) printf(" Accept(n=%lld,%s)",(long long)s.nodes[i].response.items[0].data.accept_request.n,vs(s.nodes[i].response.items[0].data.accept_request.value)); printf("\n"); }
  paxos_successors_free(&s); freeall(); return 0; }
