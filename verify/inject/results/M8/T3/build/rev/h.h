#include "/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-35/input/paxos.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
static const PaxosAddress PEERS[3]={{"s1",2},{"s2",2},{"s3",2}};
#define MAXP 2000
static PaxosMessage Q[MAXP]; static int nq;
static PaxosServer S[3];
static int idx(PaxosAddress a){for(int i=0;i<3;i++)if(!memcmp(a.data,PEERS[i].data,2))return i;abort();}
static void init(PaxosValue a,PaxosValue b,PaxosValue c){nq=0;PaxosValue v[3]={a,b,c};for(int i=0;i<3;i++)assert(paxos_new_server(&S[i],PEERS,3,i,v[i])==PAXOS_OK);}
static void fin(void){for(int i=0;i<3;i++)paxos_server_free(&S[i]);}
static void push(PaxosServer*s){PaxosMessageList l=paxos_handler_response(s);for(size_t i=0;i<l.count;i++)Q[nq++]=l.items[i];paxos_message_list_free(&l);}
static void timer(int i){PaxosSuccessors o;assert(paxos_trigger_timer(&S[i],&o)==PAXOS_OK);assert(o.count==1);paxos_server_free(&S[i]);S[i]=o.nodes[0];push(&S[i]);}
static void cmd(int i,const char*v){PaxosCommand c={PAXOS_PROPOSE_COMMAND,paxos_string(paxos_text(v))};PaxosMessageList out;assert(paxos_send_command(&S[i],&c,&out)==PAXOS_OK);for(size_t k=0;k<out.count;k++)Q[nq++]=out.items[k];paxos_message_list_free(&out);}
static void rm(int k){memmove(&Q[k],&Q[k+1],(nq-k-1)*sizeof(Q[0]));nq--;}
/* deliver Q[k]; pick: which successor (0 = first listed, -1 = last). returns successor count */
static int deliver(int k,int pick){PaxosMessage m=Q[k];rm(k);int d=idx(m.to);PaxosSuccessors o;assert(paxos_message_handler(&S[d],&m,&o)==PAXOS_OK);
 if(!o.count)return 0;int p=pick<0?(int)o.count-1:pick;if(p>=(int)o.count)p=0;
 paxos_server_free(&S[d]);S[d]=o.nodes[p];for(size_t q=0;q<o.count;q++)if((int)q!=p)paxos_server_free(&o.nodes[q]);push(&S[d]);return (int)o.count;}
/* deliver (FIFO) all queued messages of kind from (-1 any) to (-1 any); dropmask: drop instead */
static int pump(PaxosMessageKind kind,int from,int to,int pick,int drop){int n=0;
 for(int k=0;k<nq;){PaxosMessage*m=&Q[k];if(m->kind==kind&&(from<0||idx(m->from)==from)&&(to<0||idx(m->to)==to)){if(drop)rm(k);else deliver(k,pick);n++;k=0;}else k++;}return n;}
static int pumpall(int pick){int n=0;while(nq){deliver(0,pick);n++;if(n>100000)break;}return n;}
static int learned(void){int n=0;for(int i=0;i<3;i++)if(S[i].attribute.agreed_value.kind!=PAXOS_VALUE_NIL)n++;return n;}
