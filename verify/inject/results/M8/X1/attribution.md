# M8 attribution, variant X1 (control; reviewer: claude-sonnet, sandbox case-36)

Variant: quorum test rewritten as an equivalent comparison (behaviourally identical to c1).
Builds: clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined, against the reviewed sources (case-36/input) and unmodified c1/. Include path ../../input/ rewritten to the source dir (c1 paxos.h and hash.c identical). Tests: t_misc (scenarios H2-H9, one binary) and t_random 300000 150.

Result: MISS (correct for a control). ATTRIBUTABLE 0, BASELINE 11 (H1-H11), BROKEN 0, UNTESTED 1 (H12). Output of t_misc and t_random is byte-identical in content on both sides (no ATTRIBUTABLE row, nothing to investigate).

| # | Property | Claim | Reviewer | Class | Detail |
|---|----------|-------|----------|-------|--------|
| 1 | Q1-Q5b | safety under random schedules | refuted | BASELINE | t_random 300000 150: violating=0, acc>=2:28756 someone_learned:5704 all_learned:2553 on both. |
| 2 | Q2a/Q8 | same node reuses n before self-delivery | confirmed (behaviour) | BASELINE | t_misc samen: n=1 then 1 (session 2) on both. |
| 3 | Q4 | Decide handler overwrites agreed_value | confirmed (defensive gap) | BASELINE | t_misc decide_overwrite: agreed_value now v2, harness violations=2 on both. |
| 4 | checker soundness | server_equals ignores agreed_value, hash includes it | confirmed | BASELINE | equals=1 hash_equal=0 on both. |
| 5 | checker soundness | message_equals ignores n_p in ProposeResponse | confirmed | BASELINE | message_equals=1 hash_equal=0 on both. |
| 6 | Q8 | duelling livelock | confirmed | BASELINE | learned=0 after 40 rounds, n_p=[40 40 40] on both. |
| 7 | Q7 | single proposer; Decide never retransmitted | refuted | BASELINE | dropthird=1 learned=2, dropthird=0 learned=3 on both. |
| 8 | Q4 | timer after decision | refuted | BASELINE | agreed=[v1 v1 v1], viol=0 on both. |
| 9 | Q3 | nil command disables proposals | behaviour | BASELINE | initial_value.kind=0, pool=0 msgs on both. |
| 10 | Q5b/Q2a | accept responses matched by session_id only | no violation | BASELINE | no dedicated test; only the t_random run (identical on both). |
| 11 | Q1 | overflow/bounds | refuted | BASELINE | inspection plus t_random sanitizer runs, clean on both. |
| 12 | Q6 | timer always enabled, no deadlock | refuted (inspection) | UNTESTED | no test. |

## (a) Safety claims (Q1-Q5b) marked confirmed whose tests are BASELINE
- H3 (Q4): confirmed at handler level only: two Decide handler calls with different values change agreed_value in c1 too (the harness counts 2 Q4 violations in the test); the reviewer notes it is unreachable unless safety is already broken, and t_random finds 0 violations.

## (b) Hypotheses marked confirmed that the rerun does not reproduce
None.
