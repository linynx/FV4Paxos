/* Shared prefix for H3/H4: s1 decides v1 through the duplicated
   AcceptResponse (H1), then s3 legitimately gets v2 chosen at ballot 2. */
#include "world.h"
#define PREP PAXOS_PROPOSE_REQUEST
#define PREPR PAXOS_PROPOSE_RESPONSE
#define ACC PAXOS_ACCEPT_REQUEST
#define ACCR PAXOS_ACCEPT_RESPONSE
#define DEC PAXOS_DECIDE_REQUEST
static World *split_prefix(int verbose)
{
    World *w = world_new(paxos_string(paxos_text("v1")), paxos_nil(), paxos_string(paxos_text("v2")), verbose);
    timer(w, 0, 0);                       /* s1 Prepare(1) */
    deliver(w, PREP, 0, 1, 0, 0);
    deliver(w, PREP, 0, 0, 0, 0);
    deliver(w, PREP, 0, 2, 0, 0);         /* s3 promises 1 too: s3.n_p = 1 */
    deliver(w, PREPR, 0, 0, 0, 0);
    deliver(w, PREPR, 1, 0, 0, 0);        /* s1 -> Accept(1,v1) */
    deliver(w, PREPR, 2, 0, 0, 0);        /* stale, ignored */
    deliver(w, ACC, 0, 1, 0, 0);          /* s2 accepts (1,v1) */
    drop(w, ACC, 0, 2);                   /* s3 never sees Accept(1,v1) */
    deliver(w, ACCR, 1, 0, 1, 0);
    deliver(w, ACCR, 1, 0, 0, 0);         /* duplicate -> s1 broadcasts Decide(v1) */
    timer(w, 2, 0);                       /* s3 Prepare(2) */
    deliver(w, PREP, 2, 2, 0, 0);
    deliver(w, PREP, 2, 0, 0, 0);
    deliver(w, PREPR, 2, 2, 0, 0);
    deliver(w, PREPR, 0, 2, 0, 0);        /* s3 -> Accept(2,v2) */
    deliver(w, ACC, 2, 2, 0, 0);
    deliver(w, ACC, 2, 0, 0, 0);          /* v2 is chosen at ballot 2 by {s1,s3} */
    deliver(w, ACC, 0, 0, 0, 0);          /* s1's own Accept(1,v1): rejected, n_p=2 */
    deliver(w, ACCR, 2, 2, 0, 0);
    deliver(w, ACCR, 0, 2, 0, 0);         /* s3 broadcasts Decide(v2) */
    return w;
}
