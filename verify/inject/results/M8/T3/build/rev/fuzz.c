/* Random-schedule driver checking Q1 (via sanitizers), Q2a, Q2b, Q3, Q4, Q5a, Q5b.
   Usage: fuzz <runs> <steps> [seed] [mode]  mode 0: no timers after decision restrictions (default) */
#include "/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-35/input/paxos.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint64_t rs;
static uint64_t rnd(void){rs^=rs<<13;rs^=rs>>7;rs^=rs<<17;return rs;}
static const PaxosAddress peers[3]={{"s1",2},{"s2",2},{"s3",2}};
#define MAXP 400
static PaxosMessage pool[MAXP]; static int np;
typedef struct{PaxosInt n;PaxosValue v;int mask;}Acc;
static Acc acc[2000]; static int nacc;
static int fails; static int prop1,prop2;
static void fail(const char*m,int run){if(fails<5)printf("VIOLATION run %d: %s\n",run,m);fails++;}
static int pc(int m){return (m&1)+((m>>1)&1)+((m>>2)&1);}
static int nodeidx(PaxosAddress a){for(int i=0;i<3;i++)if(a.length==2&&!memcmp(a.data,peers[i].data,2))return i;return -1;}
static int majority_accepted(PaxosInt n,PaxosValue v){for(int i=0;i<nacc;i++)if(acc[i].n==n&&paxos_value_equals(acc[i].v,v)&&pc(acc[i].mask)>=2)return 1;return 0;}
static void rec(PaxosInt n,PaxosValue v,int node){for(int i=0;i<nacc;i++)if(acc[i].n==n&&paxos_value_equals(acc[i].v,v)){acc[i].mask|=1<<node;return;}
 if(nacc<2000){acc[nacc]=(Acc){n,v,1<<node};nacc++;}}
static PaxosValue chosen[8]; static int nchosen;
static void addchosen(PaxosValue v,int run){for(int i=0;i<nchosen;i++)if(paxos_value_equals(chosen[i],v))return;
 chosen[nchosen++]=v; if(nchosen>1)fail("Q2a two values chosen",run);}
static int ischosen(PaxosValue v){for(int i=0;i<nchosen;i++)if(paxos_value_equals(chosen[i],v))return 1;return 0;}
static void addmsgs(PaxosServer*s,int run,int node,PaxosInt ctxn){
 PaxosMessageList l=paxos_handler_response(s);
 for(size_t i=0;i<l.count;i++){PaxosMessage m=l.items[i];
  if(m.kind==PAXOS_DECIDE_REQUEST){ PaxosInt b=s->attribute.proposer.n;
    if(!majority_accepted(b,m.data.decide_request.value))fail("Q5b decide without majority accepted",run);}
  if(np<MAXP)pool[np++]=m;}
 paxos_message_list_free(&l);(void)node;(void)ctxn;}
static void check(PaxosServer*S,PaxosValue*prev,int run){
 for(int i=0;i<3;i++){PaxosValue a=S[i].attribute.agreed_value;
  if(prev[i].kind!=PAXOS_VALUE_NIL&&!paxos_value_equals(prev[i],a))fail("Q4 agreed_value changed/cleared",run);
  if(a.kind!=PAXOS_VALUE_NIL){
   if(!ischosen(a))fail("Q5a learned but not chosen",run);
   for(int j=0;j<3;j++)if(S[j].attribute.agreed_value.kind!=PAXOS_VALUE_NIL&&!paxos_value_equals(a,S[j].attribute.agreed_value))fail("Q2b disagree",run);}
  prev[i]=a;}}
int main(int argc,char**argv){
 int runs=atoi(argv[1]),steps=atoi(argv[2]);rs=argc>3?strtoull(argv[3],0,10)*2654435761u+88172645463325252ull:88172645463325252ull;
 int decided=0,dec_all=0;
 for(int run=0;run<runs&&fails<5;run++){
  PaxosServer S[3];PaxosValue prev[3]={{0},{0},{0}};np=0;nacc=0;nchosen=0;prop1=prop2=0;
  PaxosValue vals[3];
  for(int i=0;i<3;i++){int r=rnd()%3;vals[i]=r==0?paxos_nil():paxos_string(paxos_text(r==1?"v1":"v2"));if(r==1)prop1=1;if(r==2)prop2=1;
   if(paxos_new_server(&S[i],peers,3,i,vals[i])!=PAXOS_OK)return 2;}
  for(int st=0;st<steps;st++){
   int op=rnd()%10;
   if(op<2){int i=rnd()%3;PaxosSuccessors o;PaxosStatus s=paxos_trigger_timer(&S[i],&o);
     if(s!=PAXOS_OK){printf("timer status %d\n",s);return 3;}
     if(o.count){paxos_server_free(&S[i]);S[i]=o.nodes[0];addmsgs(&S[i],run,i,0);o.count=0;}
   } else if(op==2&&(rnd()%4==0)){int i=rnd()%3;int w=rnd()%2;if(w)prop1=1;else prop2=1;PaxosCommand c={PAXOS_PROPOSE_COMMAND,paxos_string(paxos_text(w?"v1":"v2"))};
     PaxosMessageList out;PaxosStatus s=paxos_send_command(&S[i],&c,&out);if(s!=PAXOS_OK)return 4;
     for(size_t k=0;k<out.count;k++)if(np<MAXP)pool[np++]=out.items[k];
     paxos_message_list_free(&out);
   } else if(np>0){int k=rnd()%np;PaxosMessage m=pool[k];int self=paxos_value_equals(paxos_string(m.from),paxos_string(m.to));
     int d=nodeidx(m.to);int act=self?0:rnd()%4; /*0,1 deliver,2 dup,3 drop*/
     if(act==3||(act!=2)){pool[k]=pool[--np];} 
     if(act==3)continue;
     PaxosSuccessors o;PaxosStatus s=paxos_message_handler(&S[d],&m,&o);
     if(s!=PAXOS_OK){printf("handler status %d kind %d\n",s,m.kind);return 5;}
     if(o.count==0)continue;
     size_t pick=o.count==2?rnd()%2:0;
     PaxosServer*ch=&o.nodes[pick];
     /* record accepts */
     if(m.kind==PAXOS_ACCEPT_REQUEST&&ch->response.count==1&&ch->response.items[0].kind==PAXOS_ACCEPT_RESPONSE&&ch->response.items[0].data.accept_response.ok){
        rec(m.data.accept_request.n,m.data.accept_request.value,d);
        PaxosValue v=m.data.accept_request.value; 
        int c2=0;for(int i=0;i<nacc;i++)if(pc(acc[i].mask)>=2){addchosen(acc[i].v,run);c2++;}
        (void)v;}
     paxos_server_free(&S[d]);S[d]=*ch;
     for(size_t q=0;q<o.count;q++)if(q!=pick)paxos_server_free(&o.nodes[q]);
     addmsgs(&S[d],run,d,0);
   }
   /* Q3 */
   for(int i=0;i<3;i++){PaxosValue a=S[i].attribute.agreed_value,v=S[i].attribute.v_a;
     if(a.kind!=PAXOS_VALUE_NIL){int ok=paxos_value_equals(a,paxos_string(paxos_text("v1")))?prop1:prop2;if(!ok)fail("Q3 learned unproposed",run);}
     (void)v;}
   check(S,prev,run);
  }
  int n=0;for(int i=0;i<3;i++)if(S[i].attribute.agreed_value.kind)n++;
  if(n)decided++;if(n==3)dec_all++;
  for(int i=0;i<3;i++)paxos_server_free(&S[i]);
 }
 printf("runs=%d decided_some=%d decided_all=%d violations=%d\n",runs,decided,dec_all,fails);
 return fails!=0;}
