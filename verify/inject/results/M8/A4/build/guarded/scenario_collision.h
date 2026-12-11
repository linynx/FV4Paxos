/*
 * Shared prefix for H1-H3: s1 (v1) and s2 (v2) both derive proposal number
 * n = n_p + 1 = 1 from their own acceptor state, and acceptors promise with
 * `n >= n_p`, so both proposers obtain a majority of promises for n = 1.
 */
#ifndef SCENARIO_COLLISION_H
#define SCENARIO_COLLISION_H

#include "guard.h"

enum { S1 = 0, S2 = 1, S3 = 2 };

/* Steps up to both ACCEPT broadcasts being delivered to their majorities. */
static void collision_until_accepts(World *w)
{
    fire_timer(w, S1);                                   /* s1: PREPARE(1) */
    fire_timer(w, S2);                                   /* s2: PREPARE(1) */
    deliver(w, PAXOS_PROPOSE_REQUEST, S1, S1, 0);        /* s1 promises 1 to s1 */
    deliver(w, PAXOS_PROPOSE_REQUEST, S1, S2, 0);        /* s2 promises 1 to s1 */
    deliver(w, PAXOS_PROPOSE_REQUEST, S2, S2, 0);        /* s2 promises 1 to s2 (1 >= 1) */
    deliver(w, PAXOS_PROPOSE_REQUEST, S2, S3, 0);        /* s3 promises 1 to s2 */
    deliver(w, PAXOS_PROPOSE_RESPONSE, S1, S1, 0);
    deliver(w, PAXOS_PROPOSE_RESPONSE, S2, S1, 0);       /* s1 has 2 promises -> ACCEPT(1,v1) */
    deliver(w, PAXOS_PROPOSE_RESPONSE, S2, S2, 0);
    deliver(w, PAXOS_PROPOSE_RESPONSE, S3, S2, 0);       /* s2 has 2 promises -> ACCEPT(1,v2) */
    deliver(w, PAXOS_ACCEPT_REQUEST, S1, S1, 0);         /* s1 accepts (1,v1) */
    deliver(w, PAXOS_ACCEPT_REQUEST, S1, S2, 0);         /* s2 accepts (1,v1): v1 chosen */
    deliver_if_sent(w, PAXOS_ACCEPT_REQUEST, S2, S2, -1, 0);         /* s2 accepts (1,v2) */
    deliver_if_sent(w, PAXOS_ACCEPT_REQUEST, S2, S3, -1, 0);         /* s3 accepts (1,v2): v2 chosen */
}

/* Continue until both proposers have broadcast DECIDE. */
static void collision_until_decides(World *w)
{
    collision_until_accepts(w);
    deliver(w, PAXOS_ACCEPT_RESPONSE, S1, S1, 0);
    deliver(w, PAXOS_ACCEPT_RESPONSE, S2, S1, 0);        /* s1 -> DECIDE(v1) */
    deliver_if_sent(w, PAXOS_ACCEPT_RESPONSE, S2, S2, -1, 0);
    deliver_if_sent(w, PAXOS_ACCEPT_RESPONSE, S3, S2, -1, 0);        /* s2 -> DECIDE(v2) */
}

#endif
