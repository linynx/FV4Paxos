/* Shared mini scheduler for the tests. Includes no source; link paxos.c hash.c. */
#include "/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-36/input/paxos.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#define NN 3
#define POOLMAX 256
static PaxosAddress PEERS[NN];
static PaxosValue V1, V2;
typedef struct {
    PaxosServer s[NN];
    PaxosMessage pool[POOLMAX]; int np;
    PaxosValue prev_agreed[NN];
    /* accept log: acceptor, n, value */
    struct { int who; PaxosInt n; PaxosValue v; } acc[512]; int nacc;
    int violations;
    char why[256];
} World;
static void sim_init(void){ PEERS[0]=paxos_text("s1");PEERS[1]=paxos_text("s2");PEERS[2]=paxos_text("s3");
  V1=paxos_string(paxos_text("v1")); V2=paxos_string(paxos_text("v2")); }
static void pool_add(World*w,PaxosMessageList l){
  for(size_t i=0;i<l.count;i++){ if(w->np<POOLMAX) w->pool[w->np++]=l.items[i]; }
  paxos_message_list_free(&l); }
static void fail(World*w,const char*m){ if(!w->violations) snprintf(w->why,sizeof w->why,"%s",m); w->violations++; }
static int idx_of(PaxosAddress a){ for(int i=0;i<NN;i++) if(a.length==PEERS[i].length&&!memcmp(a.data,PEERS[i].data,a.length)) return i; return -1; }
static int is_nonnil_legal(PaxosValue v){ return paxos_value_equals(v,V1)||paxos_value_equals(v,V2); }
static void world_init(World*w,PaxosValue p0,PaxosValue p1,PaxosValue p2){
  memset(w,0,sizeof *w); PaxosValue p[3]={p0,p1,p2};
  for(int i=0;i<NN;i++){ assert(paxos_new_server(&w->s[i],PEERS,NN,i,p[i])==PAXOS_OK);
    assert(paxos_start_propose(&w->s[i])==PAXOS_OK); pool_add(w,paxos_handler_response(&w->s[i])); w->prev_agreed[i]=paxos_nil(); } }
static void world_free(World*w){ for(int i=0;i<NN;i++) paxos_server_free(&w->s[i]); }
static void check(World*w){
  PaxosValue first=paxos_nil();
  for(int i=0;i<NN;i++){ PaxosValue a=w->s[i].attribute.agreed_value;
    if(w->prev_agreed[i].kind!=PAXOS_VALUE_NIL && !paxos_value_equals(a,w->prev_agreed[i])) fail(w,"Q4 agreed_value changed/cleared");
    w->prev_agreed[i]=a;
    if(a.kind!=PAXOS_VALUE_NIL){ if(!is_nonnil_legal(a)) fail(w,"Q3 learned illegal value");
      if(first.kind==PAXOS_VALUE_NIL) first=a; else if(!paxos_value_equals(first,a)) fail(w,"Q2b learned disagreement"); }
    PaxosValue va=w->s[i].attribute.v_a; if(va.kind!=PAXOS_VALUE_NIL && !is_nonnil_legal(va)) fail(w,"Q3 accepted illegal value"); }
  /* chosen: majority acceptors for same (n,v) */
  PaxosValue chosen=paxos_nil();
  for(int a=0;a<w->nacc;a++){ int mask=0; for(int b=0;b<w->nacc;b++) if(w->acc[b].n==w->acc[a].n&&paxos_value_equals(w->acc[b].v,w->acc[a].v)) mask|=1<<w->acc[b].who;
    int c=__builtin_popcount(mask); if(c>=2){ if(chosen.kind==PAXOS_VALUE_NIL) chosen=w->acc[a].v; else if(!paxos_value_equals(chosen,w->acc[a].v)) fail(w,"Q2a two values chosen"); } }
  for(int i=0;i<NN;i++){ PaxosValue a=w->s[i].attribute.agreed_value; if(a.kind!=PAXOS_VALUE_NIL && !paxos_value_equals(a,chosen)) fail(w,"Q5a learned but not chosen"); }
}
/* number of acceptors that accepted (n,v) */
static int acc_count(World*w,PaxosInt n,PaxosValue v){ int mask=0; for(int b=0;b<w->nacc;b++) if(w->acc[b].n==n&&paxos_value_equals(w->acc[b].v,v)) mask|=1<<w->acc[b].who; return __builtin_popcount(mask); }
static void adopt(World*w,int node,PaxosServer*succ){
  PaxosMessageList out=paxos_handler_response(succ);
  /* Q5b: decide broadcast must be backed by majority accepted (proposer.n, value) */
  for(size_t i=0;i<out.count;i++) if(out.items[i].kind==PAXOS_DECIDE_REQUEST){ PaxosInt b=succ->attribute.proposer.n;
     if(acc_count(w,b,out.items[i].data.decide_request.value)<2) fail(w,"Q5b decide without majority accepted"); }
  paxos_server_free(&w->s[node]); w->s[node]=*succ; *succ=(PaxosServer){0}; pool_add(w,out); }
static void deliver(World*w,int mi,int keep,unsigned*rng){
  PaxosMessage m=w->pool[mi]; if(!keep){ w->pool[mi]=w->pool[--w->np]; }
  int d=idx_of(m.to); PaxosSuccessors su;
  /* record accept before handler */
  PaxosStatus st=paxos_message_handler(&w->s[d],&m,&su); if(st!=PAXOS_OK){ fail(w,"handler returned PANIC/NOMEM"); return; }
  if(su.count==0){ return; }
  *rng=*rng*1103515245u+12345u; int pick=(su.count==2)?((*rng>>16)&1):0;
  if(m.kind==PAXOS_ACCEPT_REQUEST){ /* ok iff response says ok */
     PaxosMessageList r=su.nodes[pick].response; if(r.count==1&&r.items[0].data.accept_response.ok&&w->nacc<512){ w->acc[w->nacc].who=d;w->acc[w->nacc].n=m.data.accept_request.n;w->acc[w->nacc].v=m.data.accept_request.value;w->nacc++; } }
  adopt(w,d,&su.nodes[pick]);
  for(size_t i=0;i<su.count;i++) paxos_server_free(&su.nodes[i]);
}
static void timer(World*w,int d,unsigned*rng){ PaxosSuccessors su; if(paxos_trigger_timer(&w->s[d],&su)!=PAXOS_OK){fail(w,"timer status");return;} if(su.count){ adopt(w,d,&su.nodes[0]); } for(size_t i=0;i<su.count;i++) paxos_server_free(&su.nodes[i]); (void)rng; }
static void command(World*w,int d,PaxosValue v){ PaxosCommand c={PAXOS_PROPOSE_COMMAND,v}; PaxosMessageList l; if(paxos_send_command(&w->s[d],&c,&l)!=PAXOS_OK){fail(w,"cmd status");return;} pool_add(w,l); }
