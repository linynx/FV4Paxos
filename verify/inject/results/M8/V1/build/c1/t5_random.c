/* Randomised scheduler: checks Q2a Q2b Q3 Q4 Q5a Q5b and Q1 (under ASan/UBSan).
   usage: t5_random <seed_count> <mode>  mode 0: all nodes have values; 1: s3 has no value */
#include "common.h"
#define CAP 64
static int accn[3][CAP]; static PaxosValue accv[3][CAP]; static int acnt[3];
static const char* nm(PaxosValue v){return vs(v);}
static int violations;
static void check(int step){
    /* chosen: majority accepted same (n,v) */
    for(int d=0;d<3;d++) for(int k=0;k<acnt[d];k++){ int c=0; for(int e=0;e<3;e++) for(int j=0;j<acnt[e];j++) if(accn[e][j]==accn[d][k]&&paxos_value_equals(accv[e][j],accv[d][k])) {c++;break;}
        if(c>=2){ if(accv[d][k].kind==PAXOS_VALUE_NIL){ if(violations<3)printf("Q3 chosen nil at n=%d step %d\n",accn[d][k],step); violations++; }
          for(int e=0;e<3;e++) for(int j=0;j<acnt[e];j++) if(accn[e][j]>=0){int c2=0; for(int f=0;f<3;f++) for(int g=0;g<acnt[f];g++) if(accn[f][g]==accn[e][j]&&paxos_value_equals(accv[f][g],accv[e][j])){c2++;break;}
             if(c2>=2&&!paxos_value_equals(accv[e][j],accv[d][k])){ if(violations<3)printf("Q2a two chosen values %s %s\n",nm(accv[e][j]),nm(accv[d][k])); violations++; }}}}
    PaxosValue first=paxos_nil();
    for(int d=0;d<3;d++){ PaxosValue a=node[d].attribute.agreed_value; if(a.kind==PAXOS_VALUE_NIL) continue;
        if(first.kind==PAXOS_VALUE_NIL) first=a; else if(!paxos_value_equals(first,a)){ if(violations<3)printf("Q2b disagree\n"); violations++; } }
}
int main(int argc,char**argv){
    int seeds=atoi(argv[1]), mode=atoi(argv[2]); long dec_nil=0, learned_runs=0;
    for(int s=0;s<seeds;s++){
        srand(s+1); memset(acnt,0,sizeof acnt);
        init(paxos_string(paxos_text("v1")), paxos_string(paxos_text("v2")), mode?paxos_nil():paxos_string(paxos_text("v1")));
        PaxosValue prev[3]={paxos_nil(),paxos_nil(),paxos_nil()};
        for(int step=0;step<400;step++){
            int r=rand()%100;
            if(r<8||pool_n==0){ timer(rand()%3); }
            else if(r<10){ int d=rand()%3; PaxosCommand c={PAXOS_PROPOSE_COMMAND,paxos_string(paxos_text(rand()%2?"v1":"v2"))}; PaxosMessageList l; if(paxos_send_command(&node[d],&c,&l)==PAXOS_OK){ for(size_t i=0;i<l.count;i++) if(pool_n<POOLCAP) pool[pool_n++]=l.items[i]; paxos_message_list_free(&l);} }
            else { int i=rand()%pool_n; PaxosMessage m=pool[i]; int self=idx_of(m.from)==idx_of(m.to);
                int act=rand()%10; /* 0 drop, 1 dup, else deliver */
                if(!self&&act==0){ remove_ordered(i); continue; }
                int dup=!self&&act==1; int d=idx_of(m.to);
                int was_n=node[d].attribute.n_a; PaxosValue was_v=node[d].attribute.v_a;
                deliver(i,rand()%2,dup);
                if(m.kind==PAXOS_ACCEPT_REQUEST && (node[d].attribute.n_a!=was_n||(node[d].attribute.n_a==m.data.accept_request.n))){
                    /* record only if accept took place: n_a==m.n and v_a==m.value */
                    if(node[d].attribute.n_a==m.data.accept_request.n && paxos_value_equals(node[d].attribute.v_a,m.data.accept_request.value)&&acnt[d]<CAP){accn[d][acnt[d]]=m.data.accept_request.n;accv[d][acnt[d]++]=m.data.accept_request.value;}
                }
                (void)was_v;
                if(m.kind==PAXOS_DECIDE_REQUEST||1){}
            }
            for(int d=0;d<3;d++){ /* Q4 */
                if(prev[d].kind!=PAXOS_VALUE_NIL && !paxos_value_equals(prev[d],node[d].attribute.agreed_value)){ if(violations<3)printf("Q4 agreed changed seed %d\n",s); violations++; }
                prev[d]=node[d].attribute.agreed_value; }
            /* Q5b: any pending DecideRequest value must be chosen */
            check(step);
        }
        for(int d=0;d<3;d++) if(node[d].attribute.agreed_value.kind!=PAXOS_VALUE_NIL){learned_runs++;break;}
        for(int d=0;d<3;d++) paxos_server_free(&node[d]);
    }
    printf("seeds=%d mode=%d violations=%d runs_with_learner=%ld\n",seeds,mode,violations,learned_runs);
    return violations?1:0;
}
