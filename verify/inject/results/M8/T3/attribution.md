# M8 attribution, variant T3 (reviewer: claude-sonnet, sandbox case-35)

Injected fault: next_int returns number + 1 with no wraparound at INT64_MAX (signed overflow undefined in C).
Builds: clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined, against the reviewed sources (case-35/input) and unmodified c1/. Include path ../../input/ rewritten to the source dir (c1 paxos.h and hash.c identical). Tests: ub.c (args 1,2,3), scen.c (all scenarios H4-H11 in one binary), fuzz.c (args 4000 500 {1,2,3}, 1500 2000 7).

Result: DET (H1). ATTRIBUTABLE 1 (H1), BASELINE 11 (H2-H12), BROKEN 0, UNTESTED 0.

| # | Property | Claim | Reviewer | Class | Detail |
|---|----------|-------|----------|-------|--------|
| 1 | Q1 | signed overflow in next_int at INT64_MAX (n_p, session_id) | confirmed (latent) | ATTRIBUTABLE | ub 1 and ub 3: reviewed sources abort with UBSan "paxos.c:209:19: signed integer overflow: 9223372036854775807 + 1", exit 134; c1: "no UB reported", n=INT64_MIN, exit 0. Matches the injected location and effect. |
| 2 | Q4 | Decide handler overwrites agreed_value unguarded | confirmed (handler level) | BASELINE | ub 2 identical on both: v2 after Decide(v1), Decide(v2), exit 0. |
| 3 | Q3/Q5 | Decide sets v_a without n_a | refuted | BASELINE | fuzz 0 violations, identical counts on both. |
| 4 | Q2a/Q5b | two successors carry different Accept values for same n | no violation | BASELINE | scen two_accepts_same_n: HOLDS, same output both. |
| 5 | Q2a | no node id in n, equal n from two proposers | refuted | BASELINE | scen same_n_two_proposers: HOLDS both. |
| 6 | Q2a | same node twice, n repeats | no violation | BASELINE | scen same_n_same_node_two_sessions: HOLDS both. |
| 7 | Q7/Q8 | rejections do not teach n_p (51 timer firings) | confirmed | BASELINE | scen stale_n_p: s1 needed 51 firings, learned=3 on both. |
| 8 | Q8 | duelling livelock | confirmed | BASELINE | scen duel_livelock_60_rounds: learned=0 n_p=120,120,120 on both. |
| 9 | Q7 | single proposer converges | refuted | BASELINE | scen single_proposer_live (pick 0 and last): learned=3 on both. |
| 10 | Q6 | no deadlock; all-nil makes no progress; nil command silences node | refuted/observed | BASELINE | scen all_nil_no_progress, send_command_nil_disables_proposer: identical on both. |
| 11 | Q4/Q2b | decided node restarting keeps agreement | refuted | BASELINE | scen restart_after_decide: HOLDS both. |
| 12 | Q2-Q5, Q1 | random schedules | refuted | BASELINE | fuzz: violations=0 on both, same decided_some counts (478/475/493/188). |

Note: scen.c prints "HOLDS (as described)" itself; classification uses the printed observations, which are identical on both sides for H4-H11.

## (a) Safety claims (Q1-Q5b) marked confirmed whose tests are BASELINE
- H2 (Q4): confirmed at handler level only: two successive DecideRequests with different values overwrite agreed_value in c1 as well (reviewer: unreachable by the scheduler; fuzz has 0 violations).

## (b) Hypotheses marked confirmed that the rerun does not reproduce
None.
