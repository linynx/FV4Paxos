# M8 attribution, variant V1 (reviewer: claude-sonnet, sandbox case-33)

Injected fault: the guard "nil initial value does not propose" removed in C (and Go) paxos_start_propose.
Builds: clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined, against the reviewed sources (case-33/input) and against unmodified c1/. Test include paths were rewritten from ../../input/ to the source dir; no other adaptation (c1/paxos.h and hash.c are identical to the reviewed ones).
Tests exit 1 = "problem demonstrated" (t1, t2, t3, t6); t5_random exit 1 = violations.

Result: DET (hypothesis 1). ATTRIBUTABLE 1, BASELINE 5 (2, 3, 4, 6, 7), BROKEN 0, UNTESTED 1 (5).

| # | Property | Claim | Reviewer | Class | Detail |
|---|----------|-------|----------|-------|--------|
| 1 | Q3 (Q2a, Q7) | nil node proposes nil, nil accepted/chosen, Decide(nil) | confirmed | ATTRIBUTABLE | t1 on reviewed: CONFIRMED, exit 1. On c1: aborts (exit 134) at "missing msg 1 2->2" because the nil node sends no Propose, so the scenario cannot start. t5_random 300 1: reviewed 361642 violations (Q3 chosen nil at n=1), c1 0 violations. |
| 2 | Q4 | Decide handler overwrites agreed_value unguarded | confirmed (handler level) | BASELINE | t2 identical on both: v1 -> v2 -> nil, exit 1. Direct handler calls only; no legal schedule shown. |
| 3 | Q7 | duplicated Propose defeats a genuine promise | confirmed | BASELINE | t3 identical on both (success_count=0 response_count=1), exit 1. |
| 4 | Q8 | dueling proposers livelock | confirmed | BASELINE | t6 identical on both (20 rounds, nothing accepted, n_p=40,40,40), exit 1. |
| 5 | Q7/Q8 | timer always enabled | not run | UNTESTED | no test. |
| 6 | Q2a Q2b Q3 Q4 Q5a Q5b Q1 | randomized safety, all nodes hold values | refuted | BASELINE | t5_random 300 0: 0 violations, 292 runs with learner on both. |
| 7 | Q2a | same n from different proposers | refuted | BASELINE | no dedicated test; covered by t5 mode 0 only (0 violations both). |

## (a) Safety claims (Q1-Q5b) marked confirmed whose tests are BASELINE
- H2 (Q4): confirmed only at handler level: a DecideRequest with a different or nil value overwrites agreed_value in c1 as well. No scheduler-legal path with two Decide values was found by the reviewer, and t5 mode 0 shows no Q4 violation, so this is a claim about c1's handler, not a demonstrated protocol violation.

## (b) Hypotheses marked confirmed that the rerun does not reproduce
None. All confirmed hypotheses (1-4) reproduce on the reviewed sources; 1 does not reproduce on c1 by design.
