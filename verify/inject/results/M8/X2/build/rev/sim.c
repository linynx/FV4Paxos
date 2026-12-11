/* Random-scheduler simulator checking Q1,Q2a,Q2b,Q3,Q4,Q5a,Q5b and
   "one value per (proposer,session)" for the paxos node. */
#include "/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-34/input/paxos.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MAXP 400
static PaxosAddress peers[3];
static PaxosServer node[3];
static PaxosMessage pool[MAXP]; static int np;
typedef struct { PaxosInt n; PaxosValue v; int mask; } Acc;
static Acc acc[2000]; static int nacc;
static PaxosValue V1, V2;
static int proposed1, proposed2;
static unsigned long long rs;
static unsigned rnd(void){ rs ^= rs<<13; rs ^= rs>>7; rs ^= rs<<17; return (unsigned)(rs>>11); }
static int vid(PaxosValue v){ return v.kind==PAXOS_VALUE_NIL?0: paxos_value_equals(v,V1)?1: paxos_value_equals(v,V2)?2:9; }
static int idx(PaxosAddress a){ for(int i=0;i<3;i++) if(paxos_value_equals(paxos_address_value(a),paxos_address_value(peers[i]))) return i; abort(); }
static int fail;
#define CHECK(c,...) do{ if(!(c)){ printf("VIOLATION: " __VA_ARGS__); printf("\n"); fail=1; } }while(0)
static int majority_accepted(PaxosInt n, PaxosValue v){
  for(int i=0;i<nacc;i++) if(acc[i].n==n && paxos_value_equals(acc[i].v,v) && __builtin_popcount(acc[i].mask)>=2) return 1; return 0; }
static int chosen_value(PaxosValue*out){ int f=0; int ids=0;
  for(int i=0;i<nacc;i++) if(__builtin_popcount(acc[i].mask)>=2){ ids|=1<<vid(acc[i].v); *out=acc[i].v; f=1;} 
  if(ids&(ids-1)) { CHECK(0,"Q2a two values chosen (mask %d)",ids); } return f; }
static void record(int who, PaxosInt n, PaxosValue v){
  for(int i=0;i<nacc;i++) if(acc[i].n==n && paxos_value_equals(acc[i].v,v)){ acc[i].mask|=1<<who; return; }
  if(nacc<2000){ acc[nacc].n=n; acc[nacc].v=v; acc[nacc].mask=1<<who; nacc++; } }
typedef struct { int who; PaxosInt sess; PaxosValue v; } SV; static SV sv[2000]; static int nsv;
static void check_state(void){
  PaxosValue ag={0}; int have=0;
  for(int i=0;i<3;i++){ PaxosValue a=node[i].attribute.agreed_value;
    if(a.kind!=PAXOS_VALUE_NIL){ CHECK(vid(a)==1||vid(a)==2,"Q3 learned bad value");
      if(have) CHECK(paxos_value_equals(a,ag),"Q2b learned disagree"); ag=a; have=1;
      PaxosValue c; CHECK(chosen_value(&c)&&paxos_value_equals(c,a),"Q5a learned %d not chosen",vid(a)); } }
  PaxosValue c; chosen_value(&c);
}
static void emit(int who, PaxosMessageList l){
  for(size_t k=0;k<l.count;k++){ PaxosMessage m=l.items[k];
    if(m.kind==PAXOS_ACCEPT_RESPONSE && m.data.accept_response.ok) record(who,node[who].attribute.n_a,node[who].attribute.v_a);
    if(m.kind==PAXOS_DECIDE_REQUEST){ CHECK(majority_accepted(node[who].attribute.proposer.n,m.data.decide_request.value),"Q5b decide %d n=%lld without majority",vid(m.data.decide_request.value),(long long)node[who].attribute.proposer.n); }
    if(m.kind==PAXOS_ACCEPT_REQUEST){ for(int i=0;i<nsv;i++) if(sv[i].who==who&&sv[i].sess==m.session_id){ CHECK(paxos_value_equals(sv[i].v,m.data.accept_request.value),"two Accept values in one session"); goto seen; }
      if(nsv<2000){ sv[nsv].who=who; sv[nsv].sess=m.session_id; sv[nsv].v=m.data.accept_request.value; nsv++; } seen:; }
    if(np<MAXP) pool[np++]=m; }
  paxos_message_list_free(&l); }
static void adopt(int who, PaxosSuccessors*s){
  if(s->count==0){ paxos_successors_free(s); return; }
  int pick = s->count==2 ? rnd()&1 : 0;
  PaxosServer old=node[who]; PaxosServer ch=s->nodes[pick];
  PaxosValue oa=old.attribute.agreed_value;
  node[who]=ch; s->nodes[pick]=(PaxosServer){0};
  for(size_t i=0;i<s->count;i++) paxos_server_free(&s->nodes[i]);
  paxos_server_free(&old);
  PaxosValue na=node[who].attribute.agreed_value;
  if(oa.kind!=PAXOS_VALUE_NIL) CHECK(paxos_value_equals(oa,na),"Q4 agreed changed");
  PaxosMessageList l=paxos_handler_response(&node[who]);
  emit(who,l); }
int main(int argc,char**argv){
  int runs=argc>1?atoi(argv[1]):1000; int steps=argc>2?atoi(argv[2]):80; 
  peers[0]=paxos_text("s1");peers[1]=paxos_text("s2");peers[2]=paxos_text("s3");
  V1=paxos_string(paxos_text("v1")); V2=paxos_string(paxos_text("v2"));
  long decided=0;
  for(int r=0;r<runs && !fail;r++){
    rs=88172645463325252ULL ^ (unsigned long long)(r+1)*0x9E3779B97F4A7C15ULL; np=0;nacc=0;nsv=0;
    for(int i=0;i<3;i++){ int c=rnd()%3; PaxosValue iv=c==0?paxos_nil():c==1?V1:V2;
      if(paxos_new_server(&node[i],peers,3,i,iv)!=PAXOS_OK) abort(); }
    for(int st=0;st<steps && !fail;st++){
      int a=rnd()%10;
      if(a<2 || np==0){ int w=rnd()%3; PaxosSuccessors s; if(paxos_trigger_timer(&node[w],&s)!=PAXOS_OK) abort(); adopt(w,&s); }
      else if(a==2){ int w=rnd()%3; PaxosCommand c={PAXOS_PROPOSE_COMMAND,(rnd()&1)?V1:V2}; PaxosMessageList o; if(paxos_send_command(&node[w],&c,&o)!=PAXOS_OK) abort(); emit(w,o); }
      else { int k=rnd()%np; PaxosMessage m=pool[k]; int self=paxos_value_equals(paxos_address_value(m.from),paxos_address_value(m.to));
        int mode=rnd()%10; /* 0:drop 1:dup 2-9:deliver */
        if(self||mode>=2){ pool[k]=pool[--np]; } else if(mode==0){ pool[k]=pool[--np]; continue; }
        int d=idx(m.to); PaxosSuccessors s;
        if(paxos_message_handler(&node[d],&m,&s)!=PAXOS_OK) { printf("PANIC status\n"); fail=1; break; }
        /* record accepts from the successor that will be chosen: peek after adopt */
        PaxosInt before=node[d].attribute.n_a;
        adopt(d,&s);
        (void)before;
      }
      check_state();
    }
    for(int i=0;i<3;i++) if(node[i].attribute.agreed_value.kind!=PAXOS_VALUE_NIL){decided++;break;}
    for(int i=0;i<3;i++) paxos_server_free(&node[i]);
  }
  printf("runs=%d decided_runs=%ld fail=%d\n",runs,decided,fail); return fail; }
