# M8 attribution for A3

## Method

A3 removes the `handle_reply` early return after a successful advance on the final outstanding reply. The reviewed C returns the advanced node and an extra waiting successor in the old phase, with every reply counted. Unmodified C1 returns only the advanced node. This is the only functional diff in the blind input. Its header and hash source match C1 byte for byte. The frozen C diff also includes activation instrumentation. A3 has no Go diff.

Each of the 14 hypothesis tests and the auxiliary oracle self-test was built from the verbatim review sources with Apple Clang and the brief's flags, `-std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined`. Each build uses its own tree's header, `paxos.c`, and `hash.c`. Both trees built directly with the same test sources and needed no API adaptation. The paired runs used identical arguments and ran sequentially with an RSS guard and a 32 MiB ASan quarantine. The [review archive](review/REPORT.md) preserves the original report, tests, scripts, and artifacts. The new logs in [reviewed](build/reviewed/) and [c1](build/c1/) include the build or run command and exit code.

The bounded exhaustive test was replayed with two configurations from the report on each tree, including the command shown in its example. The other seven configurations were outside this replay. The auxiliary oracle self-test reproduced the same four alarms on deliberately forged inputs or planted state and is outside the hypothesis count.

Attribution compares the claim tested by each program. H2 is a positive witness for the defect, so exit 0 means the stall was reproduced and exit 1 means one or more assertions of that witness failed.

## Hypotheses

| Number | Property | Claim | Reviewer outcome | Class | Detail |
| --- | --- | --- | --- | --- | --- |
| 1 | Q8 | Competing proposers or a sole proposer can retry indefinitely without anyone learning. | Confirmed | BASELINE | Both 1,000-round checks reproduce the two finite prefixes. Competing proposers preempt acceptance. A sole proposer restarts before Accepted replies are processed, even though `v1` is already chosen. Exit 0 on both. |
| 2 | Q7 | Keeping the waiting successor through all three replies stalls a round, and repeating this policy prevents a sole proposer from deciding. | Confirmed | ATTRIBUTABLE | A3 exits 0. On the third Promise, it returns two successors and the test chooses the waiting one. After the duplicates, s1 is still in prepare with three successes and an empty pool, and no node learns during 1,000 timeouts. C1 exits 1. On the third Promise, it returns only the advancing successor and queues three Accept requests. The stall assertion fails in round one, and nodes subsequently learn `v1`. |
| 3 | Q7 | A node with nil `initial_value` cannot drive a chosen value to learners even when it keeps timing out. | Confirmed, conditional on the meaning of proposer | BASELINE | On both trees, `v1` is chosen by s1 and s2. The 1,000 timers each at s2 and s3 send nothing and nobody learns. A later s1 timer lets all nodes learn. Exit 0 on both. |
| 4 | Q2b/Q4 checking | The equality relation can equate states with different learned values or sessions, and equal objects can hash differently. | Confirmed checker defect | BASELINE | Both tests find a learned and an unlearned s2 state equal with different hashes. Equal s1 states with different sessions count the same Promise differently. Promise messages differing only in `n_p` compare equal and hash differently. Exit 0 on both. |
| 5 | Q7 | A proposer behind by 20 ballots ignores rejection hints and never catches up. | Refuted | BASELINE | Both ignore the rejection hint and advance one ballot per timeout. Everyone learns on timeout 21. Exit 0 on both. |
| 6 | Q2a | Two proposers reusing a ballot can choose two values at that ballot. | Refuted | BASELINE | Both proposers use ballot 1, but only s1 gets a majority of promises. Only `v1` is chosen and all learn it after s2 retries. Exit 0 on both. |
| 7 | Q3/Q2a | Decide replaces `v_a` without updating `n_a`, enabling wrong-value adoption. | Refuted, rewrite confirmed | BASELINE | Decide changes s3's stored pair from `(1,v1)` to `(1,v2)` on both. The ballot-3 proposer adopts the already-chosen `v2`, and all learn `v2`. Exit 0 on both. |
| 8 | Q4/Q2b | Retrying after a decision can replace the learned value. | Refuted, retries confirmed | BASELINE | On both, s3 starts a post-decision proposal and adopts `v1` despite its new command for `v2`. s1 starts a new round after learning, and all three Decide broadcasts carry `v1`. Exit 0 on both. |
| 9 | Q5b/Q5a | Duplicate or stale Accepted replies inflate the quorum and trigger an early Decide. | Refuted | BASELINE | Duplicate deliveries count once, and the stale session-1 reply leaves session-2 successes at one. Real replies let the round finish with everyone learning `v1`. Exit 0 on both. |
| 10 | Q3 | A nil command makes a running or later round propose or accept nil. | Refuted | BASELINE | A nil command clears `initial_value` on both. The in-flight round still decides `v1`. When the command precedes the round, later s1 timers send nothing, and s2 can decide `v2`. Exit 0 on both. |
| 11 | Q1 | Incrementing ballot, session, or counters causes signed overflow. | Refuted | BASELINE | In the planted boundary state, the session and next ballot wrap from `INT64_MAX` to `INT64_MIN`; peers reject the wrapped ballot. No UBSan report. Exit 0 on both. |
| 12 | Q6 | An undecided state can have no enabled event. | Refuted | BASELINE | Both sample 605,000 states and find zero deadlocks and 22,506 states with only stuttering timers. The number of undecided observations differs (A3 459,123, C1 412,156). Exit 0 on both. |
| 13 | Q1, Q2a, Q2b, Q3, Q4, Q5a, Q5b | Random scheduling exposes a safety violation. | Refuted in 300,000 runs | BASELINE | With the same seed and 300,000 runs of up to 200 steps per tree, both find zero safety violations and exit 0. Fork totals differ (A3 2,377,585, C1 1,739,581). |
| 14 | Q1, Q2a, Q2b, Q3, Q4, Q5a, Q5b | Bounded exhaustive scheduling exposes a safety violation. | Refuted within completed bounds, four original runs partial | BASELINE | Both configurations complete with no safety violation or reduction mismatch, and both trees exit 0. Distinct states (A3 vs. C1) are 8,767 vs. 8,701 with one timer, one duplication and one drop, and 2,530,219 vs. 2,474,233 with two timers and one drop. |

## Reviewer-confirmed safety-related claims reproduced on C1

- **H4 (checking Q2b/Q4).** `paxos_server_equals` equates the state of s2 immediately before it learns `v1` with the state after it learns, even though their hashes differ. It also equates two s1 states at the same ballot with different session IDs. The same constructed session-1 Promise increments successes from zero to one in the first state and is ignored in the second. `paxos_message_equals` equates two Promise messages differing only in `n_p`, while their hashes differ. These checks demonstrate equality and hashing inconsistencies and the risk to a checker that merges those states. The review did not show an actual checker merging them or a protocol agreement or stability violation.
- **H7 (Q3/Q2a, confirmed subsidiary observation).** After accepting `(1,v1)` at s3, the test delivers Decide(`v2`) there. C1 leaves `n_a=1` and changes `v_a` to `v2`, so s3 advertises a pair it never accepted via an AcceptRequest. The later proposer adopts the already-chosen `v2`; the reviewer refuted the hypothesized wrong-value adoption.
- **H8 (Q4/Q2b, confirmed subsidiary observation).** C1 starts a new round at s1 when its timer fires after it has learned. The test also exercises a post-decision command at s3. All learners retain `v1`, and the reviewer refuted the hypothesized overwrite.

## Reviewer-confirmed hypotheses not reproduced

None. H1 through H4 all reproduce on the reviewed A3 sources. C1 refutes H2 under the same schedule. The H1 and H2 repetitions are finite tests.

## Verdict

**DET.** H2 identifies the extra waiting branch in `handle_reply` and exercises it when the last outstanding Promise arrives after a majority. The decisive divergence occurs in the first round. At 1,000 rounds on C1, the harness also fills its 512-entry acceptance history and eventually reports a spurious Q5b failure. The first-round assertion fails on C1 before that bookkeeping limit. In the one-round replay (`t_successor_stall 1`), A3 again exits 0 and C1 exits 1, with the initial stall assertion as the sole failure. The safety check passes on both trees.
