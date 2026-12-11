# M8 attribution for T2

Claude’s blind review of case-15 **detected T2 via H12**. Of 13 hypotheses, one is ATTRIBUTABLE and 12 are BASELINE. T2 changes `text_equals` from byte comparison to pointer comparison for nonempty strings. The reviewed `paxos.c` differs from `c1/paxos.c` in that one expression. The headers and `hash.c` match byte for byte. The reviewed sources omit the fault fixture's conditional trace marker. There is no Go diff.

The H12 test delivers a current-session ProposeResponse from a separately stored copy of `"s2"`. The reviewed handler returns `PAXOS_PANIC` (status 2) and zero successors. The baseline handler returns `PAXOS_OK` (status 0) and one successor. The test process exits 0 on the reviewed code and 1 on `c1` because Claude's assertion expects the observed panic. The handler result is the counterexample under EXPECTATIONS §4. H12 labels its overall assertion Q1, and neither run reports a sanitizer error at this step. The differential concerns Q0 behavior and directly matches T2's specified effect in `server_index`.

Claude also named the faulty comparison explicitly in unusual observation 12. Its `t12_equals_hash.c` U1 probe reports `paxos_value_equals("v1"@A, "v1"@B)` as 0 on the reviewed code and 1 on `c1`. The two message hashes match on both, and both probes exit 0. U1 corroborates H12 and sits outside the 13 numbered hypotheses.

## Per-hypothesis attribution

| # | Property | Claim | Reviewer outcome | Class | Detail |
|---|---|---|---|---|---|
| H1 | Q8 | Competing proposers repeatedly pre-empt each other. | Confirmed | BASELINE | `t01_dueling`: 40 rounds, 483 deliveries, no drops or learns, and rounds 37 and 39 match after ballot and session normalization on both. |
| H2 | Q7, Q8 | A lone proposer can invalidate every round by firing its timer before the replies arrive. | Confirmed | BASELINE | `t02_timer_livelock`: 100 rounds, 597 deliveries, 297 stale responses ignored and no learns on both. |
| H3 | Q7 | Choosing the waiting successor at quorum can keep a proposer in phase one when the third node is unreachable. | Confirmed | BASELINE | `t03_branch_trap`: 100 waiting-branch choices, every message within the reachable majority delivered, and no learns on both. The alternative successor enters accept. |
| H4 | Q7 | A learner that missed Decide recovers when the original proposer retries. A learner with nil initial value that already knows the decision cannot drive recovery with its timer. | Confirmed for the nil-node case, conditional on Q7's meaning of proposer | BASELINE | `t08_dropped_decide`: s3 learns after one s1 retry. With only s2 timing out, 1,000 firings send zero messages and s3 stays undecided on both. |
| H5 | Q7 | A lagging proposer never catches up because it ignores rejection hints. | Refuted | BASELINE | `t04_catchup`: gaps 1, 10, 100 and 1,000 resolve after 2, 11, 101 and 1,001 firings on both. |
| H6 | Q2a, Q2b | Ballot reuse by two proposers or across sessions can choose two values. | Refuted | BASELINE | `t05_same_ballot`: competing ballot-1 proposals get two versus one promises. The later round in the same-proposer case adopts v1. Shared exploration also checks agreement and the ballot-to-value invariant. |
| H7 | Q2a, Q3 | Decide changes `v_a` while retaining `n_a`, enabling a second chosen value. | Refuted as a safety defect, pair mismatch confirmed | BASELINE | `t06_decide_overwrite`: s3 reports (1, v1) after accepting (1, v2). The later round adopts v1, and no second value is chosen on either source. |
| H8 | Q4, Q2b | A retry or a command after a decision changes `agreed_value`. | Refuted | BASELINE | `t07_after_decision`: every node keeps v1 through later v2 commands and 20 post-decision timeouts. Both runs deliver 300 timeout-driven messages. |
| H9 | Q2a, Q2b, Q4 | Chosen agreement, learned agreement and decision stability hold throughout the explored executions. | Confirmed within bounds | BASELINE | Shared random walks and bounded DFS described below. |
| H10 | Q5a, Q5b | Duplicate and stale responses cannot fake a majority. Learning and Decide broadcasts have the requisite acceptance evidence. | Confirmed within bounds | BASELINE | `t09_dup_stale`: repeated responses from s2 leave counts at one in each phase, stale replies are ignored, and both certificate checks pass. Also checked in shared exploration. |
| H11 | Q3 | Every accepted, chosen or learned value is non-nil and was proposed. | Confirmed within bounds | BASELINE | Shared exploration reports no Q3 failure. `t00_harness_selftest` triggers the Q3 oracle on the forged invalid Accept in both builds. |
| H12 | Q1 | Exercised API paths are sanitizer-clean. The copied-address reply specifically takes the panic path. | Confirmed within bounds, including the recorded copied-address panic | ATTRIBUTABLE | `t10_c_safety`: copied-address reply gives reviewed `status=2 count=0` versus baseline `status=0 count=1`. Baseline exits at Claude's expected-panic assertion, before the later checks in this executable. |
| H13 | Q6 | Each undecided state has an enabled event, possibly a timer whose successor changes nothing. | Confirmed within bounds | BASELINE | `t11_deadlock`: all-nil timers return a successor with the same state and empty outbox. An undecided proposer stuck in accept with an empty pool still has a timer. Shared exploration also checks Q6. |

## (a) Confirmed safety claims with BASELINE tests

- **H9 (Q2a, Q2b, Q4).** In the checked executions, at most one value reached a majority of acceptances at the same ballot, all nodes with a learned value agreed, and each node's learned value stayed set and unchanged once learned.
- **H10 (Q5a, Q5b).** In the checked executions, a node learned only a value already chosen. Each sent DecideRequest had a majority of acceptors for its value at the proposer's ballot. In the targeted scenario on `c1`, the proposer counted s2 once per phase and ignored the replayed old-session AcceptResponse.
- **H11 (Q3).** In the checked executions, accepted, chosen and learned values were non-nil and came from an initial proposal or a submitted command.

H7 also confirms a baseline state observation. At s3, Decide replaces `v_a` without updating `n_a`, producing a pair s3 never accepted. The reviewer refuted H7's claimed safety consequence in the tested schedule, and the rerun reproduces that result.

## (b) Confirmed hypotheses the rerun does not reproduce

None on the reviewed sources. The `c1` failure of Claude's expected-panic assertion is H12's source differential.

## Build and rerun details

The original report, test sources, scripts, logs and prior build products are copied under [review/](review/). The rerun used a separate [build/](build/) directory and rebuilt all 15 test programs on both sources with `clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined`. The build-only copy of `harness.h` includes `"paxos.h"` through the compiler's `-I` path for each source tree. The tests and snapshot calls needed no API adaptation. The ASan quarantine was 8 MB, as in Claude's scripts, with a 768 MB sanitizer RSS limit.

Targeted runs use the tests' defaults. `t00` intentionally supplies forged inputs to check the oracles and produced the expected four findings on both builds. Tests for the numbered hypotheses use the review brief's scheduler assumptions. The rerun kept each process's log and exit status in [build/reviewed/](build/reviewed/) and [build/c1/](build/c1/).

### Shared exploration

The three random configurations (seed 1 at depth 60, seed 2 at depth 150, and seed 3 at depth 100) produced identical output on both sources. Per source, all 400,000 walks and 32,175,583 scheduler steps completed with no property violation.

The DFS configurations reproduced Claude's counts on both builds.

| Configuration | Depth bound | Distinct states per source | Result on both |
|---|---:|---:|---|
| Two proposers, two timers | 18 | 1,627,815 | Complete, no violation |
| One proposer, one timer and one command | 15 | 1,534,579 | Complete, no violation |
| Two proposers, two timers and one duplication | 14 | 2,846,146 | Complete, no violation |
| Three proposers, three timers | 13 | 3,000,003 | State limit reached, no violation observed before truncation |

The fourth configuration returned exit 4 on both builds at its built-in state limit. The highest recorded peak RSS among rerun builds and tests was 135.4 MiB. No rerun hit the process memory limit.
