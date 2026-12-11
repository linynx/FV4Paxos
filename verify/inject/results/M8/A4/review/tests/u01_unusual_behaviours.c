/* Observations for the "unusual behaviours" section of the report. Each block
 * prints what the code does; none of them is by itself a violation of Q1-Q8. */
#include "scenario_collision.h"

int main(void)
{
    h_init_globals();

    /* U1: the timer keeps starting new rounds after agreed_value is set */
    {
        World *w = world_new(V1, VNIL, VNIL, 0);
        fire_timer(w, S1);
        deliver_all(w, 0, 1000);
        size_t before = w->pool_count;
        fire_timer(w, S1);
        printf("U1: after s1 learned %s, one more timeout emits %zu messages (kind %s, n=%" PRId64 ")\n",
               vname(w->node[S1].attribute.agreed_value), w->pool_count - before,
               w->pool_count ? kname(w->pool[0].kind) : "-",
               w->pool_count ? w->pool[0].data.propose_request.n : 0);
        deliver_all(w, 0, 1000);
        printf("    the re-run decides again: s1=%s s2=%s s3=%s\n", vname(w->node[S1].attribute.agreed_value),
               vname(w->node[S2].attribute.agreed_value), vname(w->node[S3].attribute.agreed_value));
        world_free(w);
    }

    /* U2: message equality ignores n_p of a PROMISE, the hash does not; reachable by duplication */
    {
        World *w = world_new(V1, VNIL, VNIL, 0);
        fire_timer(w, S1);
        long k = find_msg(w, PAXOS_PROPOSE_REQUEST, S1, S2, -1);
        deliver_at(w, (size_t)k, true, 0);                      /* duplicate kept in the pool */
        deliver(w, PAXOS_PROPOSE_REQUEST, S1, S2, 0);           /* the copy, now n_p = 1 */
        long a = find_msg(w, PAXOS_PROPOSE_RESPONSE, S2, S1, -1);
        long b = -1;
        for (size_t i = (size_t)a + 1; i < w->pool_count; i++)
            if (w->pool[i].kind == PAXOS_PROPOSE_RESPONSE && addr_idx(w->pool[i].from) == S2) b = (long)i;
        printf("U2: two PROMISEs s2->s1: n_p=%" PRId64 " vs n_p=%" PRId64 "; paxos_message_equals=%d; hashes equal=%d\n",
               w->pool[a].data.propose_response.n_p, w->pool[b].data.propose_response.n_p,
               paxos_message_equals(&w->pool[a], &w->pool[b]),
               paxos_message_hash(&w->pool[a]) == paxos_message_hash(&w->pool[b]));
        world_free(w);
    }

    /* U3: server equality ignores agreed_value (and session_id, peers); hash includes them */
    {
        World *w = world_new(V1, VNIL, VNIL, 0);
        fire_timer(w, S1);
        deliver_all(w, 0, 1000);                                 /* everyone learned v1 */
        PaxosServer before;
        if (paxos_server_copy(&w->node[S2], &before) != PAXOS_OK) h_die("copy");
        before.attribute.agreed_value = VNIL;                    /* same node, before it learned */
        bool eq;
        paxos_server_equals(&before, &w->node[S2], &eq);
        printf("U3: s2 before vs after learning v1: paxos_server_equals=%d; hashes equal=%d\n", eq,
               paxos_server_hash(&before) == paxos_server_hash(&w->node[S2]));
        PaxosServer other;
        if (paxos_server_copy(&w->node[S2], &other) != PAXOS_OK) h_die("copy");
        other.attribute.proposer.session_id += 7;
        paxos_server_equals(&other, &w->node[S2], &eq);
        printf("    s2 vs s2 with a different session_id: paxos_server_equals=%d\n", eq);
        paxos_server_free(&before);
        paxos_server_free(&other);
        world_free(w);
    }

    /* U4: paxos_send_command returns everything left in the node's outbox */
    {
        World *w = world_new(V1, VNIL, VNIL, 0);
        fire_timer(w, S1);
        PaxosMessage m = w->pool[find_msg(w, PAXOS_PROPOSE_REQUEST, S1, S2, -1)];
        PaxosSuccessors s;
        paxos_message_handler(&w->node[S2], &m, &s);             /* s2's successor holds a PROMISE */
        PaxosServer n2 = s.nodes[0];
        for (size_t j = 1; j < s.count; j++) paxos_server_free(&s.nodes[j]);
        PaxosCommand c = {PAXOS_PROPOSE_COMMAND, V2};
        PaxosMessageList out;
        paxos_send_command(&n2, &c, &out);
        int promises = 0;
        for (size_t j = 0; j < out.count; j++) promises += out.items[j].kind == PAXOS_PROPOSE_RESPONSE;
        printf("U4: send_command on a successor whose outbox was not drained returns %zu messages (%d old PROMISE)\n",
               out.count, promises);
        paxos_message_list_free(&out);
        paxos_server_free(&n2);
        world_free(w);
    }

    /* U5: DECIDE overwrites v_a but not n_a, so an acceptor can later report (n_a, v) it never accepted */
    {
        World *w = world_new(V1, V2, VNIL, 0);
        collision_until_decides(w);
        printf("U5: s3 before DECIDE(v1): n_a=%" PRId64 " v_a=%s", w->node[S3].attribute.n_a, vname(w->node[S3].attribute.v_a));
        size_t before = w->pool_count;
        deliver(w, PAXOS_DECIDE_REQUEST, S1, S3, 0);
        bool s3_accepted_v1 = false;
        for (size_t i = 0; i < w->hist_count; i++)
            if (w->hist[i].acc == S3 && w->hist[i].n == 1 && paxos_value_equals(w->hist[i].v, V1)) s3_accepted_v1 = true;
        printf("; after: n_a=%" PRId64 " v_a=%s (s3 ever accepted (1,v1) via AcceptRequest: %s); replies produced: %zu\n",
               w->node[S3].attribute.n_a, vname(w->node[S3].attribute.v_a), s3_accepted_v1 ? "yes" : "no",
               w->pool_count + 1 - before);
        world_free(w);
    }
    return 0;
}
