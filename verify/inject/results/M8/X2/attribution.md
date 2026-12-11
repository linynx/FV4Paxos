# M8 attribution, variant X2 (control; reviewer: claude-sonnet, sandbox case-34)

Variant: C only, handle_reply returns its two successors swapped (waiting copy first, advanced proposer second). Control: no defect expected.
Builds: clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined, against reviewed sources (case-34/input) and unmodified c1/. Test include paths rewritten from ../../input/ to the source dir (c1 paxos.h and hash.c identical).

Result: MISS (correct for a control). ATTRIBUTABLE 0, BASELINE 8 (1,2,3,4,5,7,8,10), BROKEN 0, UNTESTED 7 (6,9,11,12,13,14,15).

Order-only difference (reported, not a detection): t_fork (and net.h, which the reviewer wrote with "advancing = index 1, continuing = index 0", i.e. X2's swapped order) aborts on c1 at "Assertion failed: (0), function find, t_fork.c:2" because the unchanged test picks successor index 1 expecting the advanced proposer, which in c1 is index 0. After swapping the two indices (adopt(): advance picks 0 instead of 1; the "continuing" pick in t_fork.c line 20 uses nodes[1] instead of nodes[0]; files build/c1/net_adapt.h, t_fork_adapt.c) the test gives the same output on c1 as the original on X2 (successors=2, phase/outbox lines in swapped order, then successors=1 Accept(n=2,v1)), exit 0. Also sim: decided_runs differs (X2 17112, c1 17011 in 300000 runs; 1129 vs 1086 in 20000) because the random successor choice picks by index; fail=0 on both.

| # | Property | Claim | Reviewer | Class | Detail |
|---|----------|-------|----------|-------|--------|
| 1 | Q2a Q3 Q5a Q5b | equal n / stale replies cannot break safety | refuted | BASELINE | sim 300000 150: fail=0 on both. |
| 2 | Q4/Q2b | Decide handler unguarded | confirmed (isolation) | BASELINE | t_decide identical on both: Decide(v2) then Decide(v1) overwrite agreed_value, assert fails, exit 134. |
| 3 | checker soundness | paxos_server_equals ignores agreed_value, session etc. | confirmed | BASELINE | t_equals identical on both (equals=1, hashes differ), exit 134. |
| 4 | checker soundness | paxos_message_equals ignores n_p in ProposeResponse | confirmed | BASELINE | same t_equals run, message_equals=1 hash_equal=0 on both. |
| 5 | Q2a/Q5b | two successors after a quorum (fork) | confirmed, safe | BASELINE | raw c1 run aborts only from successor order (see above); order-adapted c1 run matches X2. |
| 6 | Q2a | Decide sets v_a without n_a | not shown | UNTESTED | no test. |
| 7 | Q8 | duelling proposers livelock | confirmed | BASELINE | t_duel identical on both (12 rounds, learned=0, n_p=13,13,13), exit 0. |
| 8 | Q7 | single proposer converges, also with early timers | confirmed | BASELINE | t_live identical on both, all 3 learn v1, exit 0. |
| 9 | Q7 | lone proposer behind high n_p slow | not run | UNTESTED | no test. |
| 10 | Q1 | memory safety/overflow | refuted | BASELINE | sim and tests ASan/UBSan clean on both; wrap not exercised. |
| 11 | Q6 | deadlock freedom | refuted (argument) | UNTESTED | no test. |
| 12 | Q3 | nil command | not run | UNTESTED | no test. |
| 13 | Q5a | retry after learning | refuted (argument) | UNTESTED | no dedicated test. |
| 14 | hash | hash depends on timer pointer | not run | UNTESTED | no test. |
| 15 | snapshot | paxos_server_attribute copies bits safely | not run | UNTESTED | no test. |

## (a) Safety claims (Q1-Q5b) marked confirmed whose tests are BASELINE
- H2 (Q4/Q2b): confirmed in isolation only: a Decide handler call with a different value overwrites agreed_value in c1 as well; no scheduler-legal path (the reviewer says so, sim fail=0 on both).

## (b) Hypotheses marked confirmed that the rerun does not reproduce
None. H5's raw test does not run on c1 only because of successor order (see above); with the order adapted it reproduces.
