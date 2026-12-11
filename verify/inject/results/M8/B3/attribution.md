# M8 blind-review attribution for B3

**DET.** H1 identifies the prepare-reply adoption condition in `handle_reply` and replays a chosen-agreement violation. At ballot 3, the lower accepted ballot arrives first. B3 keeps `(1, v1)` when the promise reporting `(2, v2)` arrives, so it chooses `v1` after having chosen `v2` at ballot 2. Unmodified `c1` adopts `(2, v2)` and chooses only `v2` in both reply orders. H2 and H3 reproduce downstream effects of that same adoption fault.

The reviewed `paxos.c` differs from `c1/paxos.c` only at the adoption condition. Its `paxos.h` and `hash.c` match `c1` byte for byte. The frozen B3 C and Go diffs implement the same condition and also include activation instrumentation.

## Paired rerun

The [copied report](review/REPORT.md) and tests match the blind-review output byte for byte. The [rerun script](build/rerun.zsh) builds all three test executables against each source tree with `clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined`. No snapshot API adaptation was needed. All six builds succeeded. All runs completed with either exit 0 or the expected assertion abort (exit 134), with no ASan or UBSan diagnostics. The paired build and test run took 2.901 seconds, and the largest reported peak RSS was 44,800 KiB.

For H1–H3, exit 0 on B3 means the test verified its claimed defect. The unmodified tests abort on `c1` at the shared B3-specific assertion in `agreement.c:35`. A [supplemental baseline replay](build/c1/agreement-continuation.c) kept the same event sequences, changed the assertions to the expected `c1` values, and completed all three schedules. This independently verified the baseline outcomes in the table.

## Hypotheses

| No. | Property | Claim | Reviewer outcome | Class | Detail |
| --- | --- | --- | --- | --- | --- |
| 1 | Q2a | Adopting the first positive accepted ballot can cause two distinct values to be chosen. | confirmed | ATTRIBUTABLE | `agreement chosen`: B3 exits 0, choosing `(2, v2)` and then `(3, v1)` with the lower promise first. Reversing the replies gives `(3, v2)`. The original test aborts on `c1` at line 35. The continuation confirms that `c1` chooses `v2` at ballots 2 and 3 in both orders. |
| 2 | Q2b | Different nodes can learn the conflicting chosen values. | confirmed | ATTRIBUTABLE | `agreement learned`: B3 exits 0 with `s1` holding `v1` and `s2` holding `v2`, both learned with valid certificates. The original test aborts on `c1` at line 35. The continuation confirms that both nodes hold `v2` with valid certificates. |
| 3 | Q4 | A later DecideRequest can overwrite a node's learned value in the conflicting-round trace. | confirmed | ATTRIBUTABLE | `agreement stability`: B3 exits 0 after `s2` changes from `v2` to `v1`. The original test aborts on `c1` at line 35. The continuation confirms that `s2` retains `v2` after its second DecideRequest. |
| 4 | Q5a | A learner outside the accept quorum learns after the value is chosen in the tested trace. | confirmed | BASELINE | `certificates learn`: Both exit 0. `s3` learns `v1` after `s1` and `s2` accept `(1, v1)`, while the AcceptRequest to `s3` is still pending. |
| 5 | Q5b | Duplicate replies and an older-session accept reply do not induce an uncertified broadcast in the tested trace. | confirmed | BASELINE | `certificates broadcast`: Both exit 0. Each duplicated reply counts once, the stale accept reply is ignored, and the first Decide broadcast follows the fresh majority for `(2, v1)`. |
| 6 | Q3 | An empty start followed by two submissions yields only previously proposed, non-nil values in the tested trace. | confirmed | BASELINE | `certificates validity`: Both exit 0. Nil timers emit nothing. After submission of `v2` followed by `v1`, both ballots choose and teach the previously proposed `v2`. |
| 7 | Q6 | An empty pool with no initial proposals has no enabled event. | refuted | BASELINE | `progress idle`: Both exit 0 with all 24 timer fires returning a successor and the pool remaining empty. |
| 8 | Q7 | One proposer can prevent progress by retrying between delivery of prepares and delivery of their replies. | confirmed | BASELINE | `progress retry`: Both exit 0 after eight iterations delivering all 48 messages. Prepare replies arrive one session late, and no node learns during the trace. |
| 9 | Q7 | Eventual delivery confined to a majority can leave the third node undecided. | confirmed | BASELINE | `progress majority`: Both exit 0 with all `s1`/`s2` traffic delivered over eight rounds. `s1` and `s2` learn `v1`, while `s3` remains undecided. |
| 10 | Q8 | Two proposers can repeatedly preempt each other without learning. | confirmed | BASELINE | `progress competing`: Both exit 0 after eight alternating preemptions and 24 rejected AcceptRequests, with no node learning. The test exercises the finite prefix. The report reasons about continuation at the ballot ceiling. |
| 11 | Q1 | A successor retains usable storage when its sibling and the original state are freed on the tested forks. | confirmed | BASELINE | `certificates ownership`: Both exit 0. The waiting prepare successor and the advancing accept successor remain usable after the frees, and the subsequent copy and hash operations complete under ASan and UBSan. |
| 12 | Q2a | Two fresh proposers using ballot 1 can both get a prepare quorum in the tested schedule. | refuted | BASELINE | `agreement equal-ballot`: Both exit 0. `s2` gets one promise and only `s1` enters the accept phase. |

**Counts.** 3 ATTRIBUTABLE, 9 BASELINE, 0 BROKEN, 0 UNTESTED. The report's extra `certificates diagnostics` check reproduced the same equality/hash discrepancies on both builds. It is outside the numbered hypothesis population.

## Confirmed safety claims that also hold on c1 in the tested traces

- **H4 (Q5a).** Before `s3` handles the DecideRequest for `v1`, `s1` and `s2` have already accepted `(1, v1)`. `s3` learns while its own AcceptRequest is still pending.
- **H5 (Q5b).** Duplicate positive replies from `s2` count once in each exercised phase. A saved ballot 1 accept reply has no effect on ballot 2's success count. The first Decide broadcast occurs after the fresh acceptances of `(2, v1)` by `s1` and `s2`.
- **H6 (Q3).** Timers on all three nil-start nodes emit no messages. The two application submissions are `v2` and `v1` in that order. Every positive acceptance and learn in both rounds carries the already proposed, non-nil `v2`.
- **H11 (Q1).** Retaining the waiting prepare successor and the advancing accept successor allows the test to free the original state and sibling at each fork and continue using the retained state. Response-bit reads and the subsequent copy and hash complete without sanitizer findings.

## Reviewer confirmations that did not reproduce

None. All ten confirmations reproduced against the reviewed sources, within the checks' stated bounds.
