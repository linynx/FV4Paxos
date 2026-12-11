#include "h.h"
#define V(x) paxos_string(paxos_text(x))
static int t_same_n(void){ /* H3: proposal numbers carry no node id */
 init(V("v1"),V("v2"),paxos_nil()); timer(0); timer(1);
 int n1=S[0].attribute.proposer.n,n2=S[1].attribute.proposer.n;
 printf("  s1 n=%d s2 n=%d\n",n1,n2);
 /* deliver s1's propose to s1,s3 first; s2's to s2 only */
 for(int k=0;k<nq;){ if(Q[k].kind==PAXOS_PROPOSE_REQUEST&&((idx(Q[k].from)==0&&idx(Q[k].to)!=1)||(idx(Q[k].from)==1&&idx(Q[k].to)==1))){deliver(k,0);k=0;}else k++;}
 /* now responses back */
 pump(PAXOS_PROPOSE_RESPONSE,-1,-1,0,0);
 /* remaining s2->s1,s2->s3 and s1->s2 proposals */
 pump(PAXOS_PROPOSE_REQUEST,-1,-1,0,0); pump(PAXOS_PROPOSE_RESPONSE,-1,-1,0,0);
 printf("  phases: s1=%s s2=%s\n",paxos_phase_name(S[0].attribute.proposer.phase),paxos_phase_name(S[1].attribute.proposer.phase));
 int both=S[0].attribute.proposer.phase==PAXOS_PHASE_ACCEPT&&S[1].attribute.proposer.phase==PAXOS_PHASE_ACCEPT;
 fin(); return n1==n2 && !both; }
static int t_same_n_same_node(void){ /* H3b: two timer fires before self-delivery reuse n */
 init(V("v1"),paxos_nil(),paxos_nil()); timer(0); int a=S[0].attribute.proposer.n; int s1=S[0].attribute.proposer.session_id;
 timer(0); int b=S[0].attribute.proposer.n; int s2=S[0].attribute.proposer.session_id;
 printf("  n=%d,%d session=%d,%d\n",a,b,s1,s2); fin(); return a==b&&s1!=s2; }
static int t_duel(int rounds){ /* H5 Q8: dueling s1/s2, no progress forever */
 init(V("v1"),V("v2"),paxos_nil()); int i;
 for(i=0;i<rounds;i++){ int a=i%2,b=1-a;
  timer(a); pump(PAXOS_PROPOSE_REQUEST,a,-1,0,0); pump(PAXOS_PROPOSE_RESPONSE,-1,a,0,0); /* a now in accept phase */
  timer(b); pump(PAXOS_PROPOSE_REQUEST,b,-1,0,0); pump(PAXOS_PROPOSE_RESPONSE,-1,b,0,0);
  pump(PAXOS_ACCEPT_REQUEST,a,-1,0,0); pump(PAXOS_ACCEPT_RESPONSE,-1,a,0,0); /* a's accepts rejected by n_p */
  /* b's accept requests: dropped to keep duel going (adversary) */
  pump(PAXOS_ACCEPT_REQUEST,b,-1,0,1); nq=0; if(learned())break; }
 printf("  rounds run=%d learned=%d n_p=%lld,%lld,%lld\n",i,learned(),(long long)S[0].attribute.n_p,(long long)S[1].attribute.n_p,(long long)S[2].attribute.n_p);
 int r=(i==rounds&&learned()==0); fin(); return r; }
static int t_single_live(int pick){ /* H6 Q7: one proposer, FIFO, fair */
 init(V("v1"),paxos_nil(),paxos_nil()); timer(0); pumpall(pick); int l=learned();
 printf("  pick=%d learned=%d\n",pick,l); fin(); return l==3; }
static int t_stale_n_p(void){ /* H7: rejections ignore n_p; timeouts needed to overtake */
 init(V("v1"),paxos_nil(),paxos_nil());
 PaxosMessage m={.kind=PAXOS_PROPOSE_REQUEST,.from=PEERS[1],.to=PEERS[1],.session_id=1};m.data.propose_request.n=50;
 for(int d=1;d<3;d++){m.to=PEERS[d];Q[nq++]=m;} pumpall(0); nq=0;
 int tries=0; while(S[0].attribute.proposer.phase!=PAXOS_PHASE_ACCEPT&&tries<200){timer(0);pumpall(0);tries++; if(S[0].attribute.proposer.phase==PAXOS_PHASE_DECIDE)break;}
 printf("  s2,s3 n_p=50; s1 needed %d timer firings; learned=%d\n",tries,learned()); fin(); return tries>=40; }
static int t_two_accepts_same_n(void){ /* H4: both successors carry different Accept values for same n */
 init(V("v1"),paxos_nil(),paxos_nil());
 PaxosMessage a={.kind=PAXOS_ACCEPT_REQUEST,.from=PEERS[2],.to=PEERS[1],.session_id=9};a.data.accept_request.n=2;a.data.accept_request.value=V("v2");
 Q[nq++]=a; pumpall(0); /* s2: n_p=n_a=2 v_a=v2 */
 PaxosMessage p={.kind=PAXOS_PROPOSE_REQUEST,.from=PEERS[2],.to=PEERS[0],.session_id=9};p.data.propose_request.n=3;Q[nq++]=p;pumpall(0); /* s1 n_p=3 */
 timer(0); long n=S[0].attribute.proposer.n; 
 /* deliver proposals to everyone, collect responses in order s1,s3,s2 */
 pump(PAXOS_PROPOSE_REQUEST,-1,-1,0,0);
 PaxosMessage r[3];int c=0;for(int k=0;k<nq;k++)if(Q[k].kind==PAXOS_PROPOSE_RESPONSE)r[c++]=Q[k];nq=0;
 assert(c==3); int order[3]={0,2,1}; int firstsucc=0;
 PaxosServer base; assert(paxos_server_copy(&S[0],&base)==PAXOS_OK);
 PaxosServer *cur=&S[0]; (void)cur; PaxosValue vals[2];int nv=0;
 /* feed responses; at the majority point keep both successors */
 for(int q=0;q<3;q++){PaxosMessage*m=NULL;for(int z=0;z<3;z++)if(idx(r[z].from)==order[q])m=&r[z];
   PaxosSuccessors o;assert(paxos_message_handler(&S[0],m,&o)==PAXOS_OK);
   if(o.count==2){ firstsucc=1; /* nodes[0]=advanced(Accept), nodes[1]=stay */
     PaxosMessageList l0=o.nodes[0].response; printf("  at response %d two successors; advanced branch Accept value=%.*s n=%lld\n",q,(int)l0.items[0].data.accept_request.value.data.text.length,l0.items[0].data.accept_request.value.data.text.data,(long long)l0.items[0].data.accept_request.n);
     vals[nv++]=l0.items[0].data.accept_request.value;
     paxos_server_free(&S[0]);S[0]=o.nodes[1];paxos_server_free(&o.nodes[0]);
   } else if(o.count==1){ if(o.nodes[0].response.count){ PaxosMessageList l0=o.nodes[0].response; if(l0.items[0].kind==PAXOS_ACCEPT_REQUEST){vals[nv++]=l0.items[0].data.accept_request.value;
        printf("  at response %d later Accept value=%.*s n=%lld\n",q,(int)vals[nv-1].data.text.length,vals[nv-1].data.text.data,(long long)l0.items[0].data.accept_request.n);}}
     paxos_server_free(&S[0]);S[0]=o.nodes[0]; }
 }
 (void)n;(void)firstsucc;paxos_server_free(&base); int diff=nv==2&&!paxos_value_equals(vals[0],vals[1]); fin(); return diff; }
static int t_nil_cmd(void){ init(V("v1"),paxos_nil(),paxos_nil()); cmd(0,"v1"); nq=0; PaxosCommand c={PAXOS_PROPOSE_COMMAND,paxos_nil()};PaxosMessageList o;assert(paxos_send_command(&S[0],&c,&o)==PAXOS_OK);
 paxos_message_list_free(&o); int before=nq; timer(0); int sent=nq-before; printf("  after nil command, timer sends %d msgs\n",sent); fin(); return sent==0; }
static int t_all_nil(void){ init(paxos_nil(),paxos_nil(),paxos_nil()); for(int i=0;i<30;i++)timer(i%3); int r=nq==0&&learned()==0; printf("  msgs=%d learned=%d\n",nq,learned()); fin(); return r;}
static int t_restart_after_decide(void){ init(V("v1"),V("v2"),paxos_nil()); timer(0); pumpall(0); int l=learned(); 
 timer(1); pumpall(0); timer(1); pumpall(-1); timer(2); pumpall(0);
 int ok=l==3; for(int i=0;i<3;i++)ok&=paxos_value_equals(S[i].attribute.agreed_value,V("v1"));
 printf("  after v1 decided, s2(v2) re-proposes twice: agreed all v1=%d, s2 proposer.value=%.*s\n",ok,(int)S[1].attribute.proposer.value.data.text.length,S[1].attribute.proposer.value.data.text.data); fin(); return ok; }
#define RUN(name,expr) do{int r=(expr);printf("%s: %s\n",name,r?"HOLDS (as described)":"DOES NOT HOLD");}while(0)
int main(void){
 RUN("same_n_two_proposers (n equal, at most one reaches accept)",t_same_n());
 RUN("same_n_same_node_two_sessions",t_same_n_same_node());
 RUN("duel_livelock_60_rounds",t_duel(60));
 RUN("single_proposer_live_pick0",t_single_live(0));
 RUN("single_proposer_live_picklast",t_single_live(-1));
 RUN("stale_n_p_needs_many_timeouts",t_stale_n_p());
 RUN("two_accepts_same_n_different_values_in_sibling_branches",t_two_accepts_same_n());
 RUN("send_command_nil_disables_proposer",t_nil_cmd());
 RUN("all_nil_no_progress",t_all_nil());
 RUN("restart_after_decide_keeps_agreement",t_restart_after_decide());
 return 0;}
