# Review report: single-decree Paxos node (case-34)

Reviewer: Claude Sonnet subagent (returned as text; saved by the coordinator, hypotheses and outcomes preserved).

Overall: no violation of Q1 to Q6 reachable through the scheduler; randomized scheduler under ASan and UBSan clean over 300,000 runs; three non-protocol defects (items 2, 3, 4) and one livelock (item 7).

Tests in output/tests/, built with ./build.sh <test>.c <out> (clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined <test>.c ../../input/paxos.c ../../input/hash.c -o <out>); net.h is a pool helper. Files: sim.c, t_equals.c, t_decide.c, t_live.c, t_duel.c, t_fork.c, net.h, build.sh.

Checker sim.c: randomized three-node scheduler (initial nil, v1 or v2; timer, send_command, deliver, drop, duplicate; random successor choice), checks Q2a, Q2b, Q3, Q4, Q5a, Q5b, one Accept value per (proposer, session), no PAXOS_PANIC. ./sim 300000 150 -> "runs=300000 decided_runs=17112 fail=0". Pool capped at 400; 5.7% of runs decided; checker not mutation-tested.

## Hypotheses
1. Q2a, Q3, Q5a, Q5b protocol safety with equal n from two proposers or stale/duplicate replies: refuted (strict n > n_p; sim clean).
2. Q4/Q2b: DECIDE handler has no guard (paxos.c:364-368). t_decide: "after Accept(3,v1), Decide(v2): n_a=3 v_a=v2 agreed=v2", then "after second Decide(v1): agreed=v1". Confirmed in isolation; not reachable through legal steps.
3. Checker soundness: paxos_server_equals ignores agreed_value, session_id, peers and outbox (paxos.c:538-570) while the hash includes them. t_equals: "server_equals(undecided, decided+other session) = 1 ; hashes equal = 0". Confirmed.
4. Checker soundness: paxos_message_equals ignores n_p in ProposeResponse (paxos.c:512-517), hash includes it (hash.c:88). t_equals: "message_equals=1 hash_equal=0". Confirmed.
5. Q2a/Q5b: the two successors after a quorum (paxos.c:459-476). t_fork: "successors=2", "succ1 phase=accept outbox=3 Accept(n=2,v2)", then after s3's promise (n_a=1, v1) the continuing state sends Accept(n=2,v1). Fork confirmed; safe because the scheduler takes one successor per call.
6. Q2a: DECIDE sets v_a without n_a (paxos.c:366). Unusual, not shown to violate a property.
7. Q8: duelling proposers livelock. t_duel: "after 12 duelling rounds: learned=0 n_p=(13,13,13) sessions s1=7 s2=6". Confirmed.
8. Q7 single proposer: t_live: all learn v1; with 5 early timer firings still "learned nodes=3 phase=decide session=5". Confirmed for fair schedules.
9. Q7 lone proposer behind high n_p: slow, not stuck. Not run.
10. Q1 memory safety and overflow: refuted (ASan/UBSan clean; next_int guards wrap). Wrap not exercised.
11. Q6 deadlock freedom: refuted (timer always enabled).
12. Q3 nil command: not run.
13. Q5a retry after learning re-proposes: refuted.
14. Server hash depends on a timer pointer (hash.c:166-174): not run.
15. paxos_server_attribute copies response bits safely (paxos.c:172-187): not run.

## Unusual behaviour not shown to violate a property
- Promise strict >, Accept >=: correct Paxos.
- n not unique per node; safe by strict promise.
- DecideRequest never answered.
- Decide-phase proposer terminal until its timer fires.
- Extra continuing successor after a quorum (item 5).
- A retry can reuse n before the node's own Propose is delivered; harmless because the session id changes.
- paxos_server_equals and paxos_message_equals weaker than the hashes.
