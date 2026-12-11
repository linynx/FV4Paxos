#include "/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-33/input/paxos.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define POOLCAP 256
static PaxosAddress peers[3];
static PaxosServer node[3];
static PaxosMessage pool[POOLCAP];
static int pool_n;
static void init(PaxosValue v0, PaxosValue v1, PaxosValue v2) {
    peers[0]=paxos_text("s1"); peers[1]=paxos_text("s2"); peers[2]=paxos_text("s3");
    PaxosValue v[3]={v0,v1,v2}; pool_n=0;
    for (int i=0;i<3;i++) if (paxos_new_server(&node[i],peers,3,i,v[i])!=PAXOS_OK) abort();
}
static int idx_of(PaxosAddress a){ for(int i=0;i<3;i++) if(a.length==peers[i].length&&!memcmp(a.data,peers[i].data,a.length)) return i; return -1; }
static void add_out(PaxosServer *s){
    PaxosMessageList l=paxos_handler_response(s);
    for(size_t i=0;i<l.count;i++){ if(pool_n<POOLCAP) pool[pool_n++]=l.items[i]; }
    paxos_message_list_free(&l);
}
/* find first pending message of kind k from node f to node t; -1 if none */
static int find(PaxosMessageKind k,int f,int t){
    for(int i=0;i<pool_n;i++) if(pool[i].kind==k&&idx_of(pool[i].from)==f&&idx_of(pool[i].to)==t) return i; return -1; }
static void remove_msg(int i){ pool[i]=pool[--pool_n]; /* order not kept */ }
static void remove_ordered(int i){ memmove(&pool[i],&pool[i+1],(pool_n-i-1)*sizeof(PaxosMessage)); pool_n--; }
/* deliver message i; choice picks successor; keep=1 duplicates. returns successor count */
static int deliver(int i,int choice,int keep){
    PaxosMessage m=pool[i]; if(!keep) remove_ordered(i);
    int d=idx_of(m.to); PaxosSuccessors o;
    PaxosStatus st=paxos_message_handler(&node[d],&m,&o);
    if(st!=PAXOS_OK){printf("status %d\n",st);abort();}
    int n=(int)o.count; if(n==0) return 0;
    if(choice>=n) choice=n-1;
    paxos_server_free(&node[d]); node[d]=o.nodes[choice]; o.nodes[choice]=(PaxosServer){0};
    for(int k=0;k<n;k++) if(k!=choice) paxos_server_free(&o.nodes[k]);
    add_out(&node[d]); return n;
}
static void timer(int d){
    PaxosSuccessors o; if(paxos_trigger_timer(&node[d],&o)!=PAXOS_OK) abort();
    paxos_server_free(&node[d]); node[d]=o.nodes[0]; add_out(&node[d]);
}
static void deliver_kind(PaxosMessageKind k,int f,int t){ int i=find(k,f,t); if(i<0){printf("missing msg %d %d->%d\n",k,f,t);abort();} deliver(i,0,0); }
static const char *vs(PaxosValue v){ return v.kind==PAXOS_VALUE_NIL?"nil":v.data.text.data; }
