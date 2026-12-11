#include "/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-34/input/paxos.h"
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
static PaxosAddress P[3];
static PaxosServer N[3];
static PaxosMessage Q[2000]; static int nq;
static int aidx(PaxosAddress a){ for(int i=0;i<3;i++) if(a.length==P[i].length&&a.data[1]==P[i].data[1]) return i; abort(); }
static void setup(PaxosValue v0,PaxosValue v1,PaxosValue v2){ P[0]=paxos_text("s1");P[1]=paxos_text("s2");P[2]=paxos_text("s3"); nq=0;
  PaxosValue iv[3]={v0,v1,v2}; for(int i=0;i<3;i++) assert(paxos_new_server(&N[i],P,3,i,iv[i])==PAXOS_OK); }
static void put(int w){ PaxosMessageList l=paxos_handler_response(&N[w]); for(size_t k=0;k<l.count;k++) Q[nq++]=l.items[k]; paxos_message_list_free(&l); }
/* pick: 0 = continuing successor (nodes[0]) , 1 = advancing one (last) */
static void adopt(int w,PaxosSuccessors*s,int adv){ if(!s->count){paxos_successors_free(s);return;} int k=(adv&&s->count==2)?1:0; paxos_server_free(&N[w]); N[w]=s->nodes[k]; s->nodes[k]=(PaxosServer){0}; paxos_successors_free(s); put(w); }
static void timer(int w){ PaxosSuccessors s; assert(paxos_trigger_timer(&N[w],&s)==PAXOS_OK); adopt(w,&s,1); }
static void deliver(int k,int adv){ PaxosMessage m=Q[k]; Q[k]=Q[--nq]; PaxosSuccessors s; assert(paxos_message_handler(&N[aidx(m.to)],&m,&s)==PAXOS_OK); adopt(aidx(m.to),&s,adv); }
/* deliver (FIFO-ish) all queued messages whose kind is in mask and, if from>=0, sender==from */
static int drain(unsigned mask,int from){ int any=0,k=0; while(k<nq){ if((mask>>Q[k].kind&1)&&(from<0||aidx(Q[k].from)==from)){ PaxosMessage m=Q[k]; /* stable removal */ for(int j=k;j<nq-1;j++)Q[j]=Q[j+1]; nq--; PaxosSuccessors s; assert(paxos_message_handler(&N[aidx(m.to)],&m,&s)==PAXOS_OK); adopt(aidx(m.to),&s,1); any=1; k=0;} else k++; } return any; }
#define M(k) (1u<<(k))
static const char*vs(PaxosValue v){ static char b[4][16]; static int i; i=(i+1)&3; if(v.kind==PAXOS_VALUE_NIL) return "nil"; snprintf(b[i],16,"%.*s",(int)v.data.text.length,v.data.text.data); return b[i]; }
static void freeall(void){ for(int i=0;i<3;i++) paxos_server_free(&N[i]); }
