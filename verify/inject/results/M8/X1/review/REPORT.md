# REPORT (case-36)

Reviewer: Claude Sonnet subagent (returned as text; saved by the coordinator, hypotheses and outcomes preserved).

Tests in output/tests/: sim.h (mini scheduler with pool, duplicate and drop for sender != receiver, timers, commands, random pick of one of two successors; checks Q2a, Q2b, Q3, Q4, Q5a, Q5b after every step), t_random.c (random exploration), t_misc.c (scenarios H2-H9). Build helper build.sh NAME: clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -o NAME NAME.c ../../input/paxos.c ../../input/hash.c

Overall: no violation of Q1, Q2a, Q2b, Q3, Q5a or Q5b found.

## Hypotheses

1. H1, safety under arbitrary schedules (Q2a/Q2b/Q3/Q4/Q5a/Q5b/Q1). Test t_random.c: ./build.sh t_random && ./t_random 300000 150 -> "runs=300000 violating=0 acc>=2:28756 someone_learned:5704 all_learned:2553"; no ASan/UBSan, no PANIC/NO_MEMORY. Outcome: refuted (random, not exhaustive).
2. H2, Q2a/Q8: proposal number reused by the same node (paxos.c:243, new_n = next_int(n_p)); t_samen: "H2 n after init=1, after 2nd timer before self-delivery=1 (session 2)". Confirmed as behaviour; no safety violation (strict n > n_p).
3. H3, Q4: DecideRequest overwrites agreed_value unguarded (paxos.c:364-368); t_decide_overwrite: "agreed_value now v2". Defensive gap, unreachable unless safety already broken.
4. H4, checker soundness: paxos_server_equals ignores agreed_value (also session_id, peers) while paxos_server_hash includes agreed_value (paxos.c:533-565, hash.c:140); t_equals: "equals=1 hash_equal=0". Confirmed.
5. H5: paxos_message_equals for ProposeResponse ignores n_p while the hash includes it (paxos.c:507-512, hash.c:88); t_msgeq: "message_equals=1 hash_equal=0". Confirmed.
6. H6, Q8 livelock: t_duel: "learned=0 after 40 rounds, violations=0 n_p=[40 40 40]". Confirmed.
7. H7, Q7: single proposer; with s3 messages dropped "learned=2" (s3 never learns), with full delivery "learned=3". Refuted for Q7 as stated, with the s3 caveat; Decide is never retransmitted.
8. H8: timer after decision on a learned node; t_retry_after_decide: agreed=[v1 v1 v1], viol=0. Refuted.
9. H9, Q3: paxos_send_command with nil disables the node's proposals (paxos.c:280-283, 240-242); t_nilcmd: "initial_value.kind=0, pool=0 msgs". Behaviour; no Q3 violation.
10. H10, Q5b/Q2a: accept responses matched only by session_id (paxos.c:432); no violation in H1.
11. H11, Q1: overflow and bounds by inspection plus H1 sanitizer runs; next_int wraps explicitly (paxos.c:206-210); refuted.
12. H12, Q6: timer always enabled; no deadlock (inspection); timer step can be a stutter.

## Unusual behaviours not shown to violate a property
- Two successors after a majority (advance, wait); the scheduler picks one.
- Accept without prior promise (n >= n_p), standard.
- ok=false promise replies carry n_a, v_a but are ignored; rejections never inform the next n.
- Decide sets v_a but not n_a.
- paxos_server_hash includes the timer pointer value.
- No DecideResponse, no retransmission of Decide.
