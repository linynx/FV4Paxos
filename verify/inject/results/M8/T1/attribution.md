# M8 blind-review attribution for T1

**Outcome: DET.** Five of the 13 numbered hypotheses are attributable. T1 removes the allocation and copy of `proposer.responses` from `paxos_server_copy`. H1–H3 directly reproduce the resulting invalid ownership, and H4–H5 reproduce the effects of shared reply bits on duplicate filtering. The reviewed `paxos.c` differs from `c1/paxos.c` only by the removal of the deep-copy block. The reviewed header and hash implementation match C1 byte for byte. T1 has no Go diff.

The shortest detecting test is H1 `t01_timer_frees_input hash`. After a timer event, hashing the predecessor hits a heap-use-after-free on T1 and succeeds on C1. [T1 output](build/reviewed/t01_timer_frees_input.hash.log) · [C1 output](build/c1/t01_timer_frees_input.hash.log)

## Rerun setup

The [archived report](review/REPORT.md) and its [tests](review/tests/) match the supplied review. Every test source was built separately against the case-08 input and against unmodified `c1/` with `clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined`. Build directories reproduced the tests’ original relative include layout. No source edits or API adaptations were needed. The runs used `ASAN_OPTIONS=detect_leaks=0:quarantine_size_mb=8:abort_on_error=0` because the review harness intentionally retains old states and the relevant checks are ASan invalid accesses and UBSan failures. ASan exited 1 on the rerun where the review reported abort status 134. Some ASan traces lack source line numbers because the platform symbolizer failed, but retain the error class and relevant function names. Commands, exits, and process timings are in [runs.jsonl](build/runs.jsonl), with full logs under `build/reviewed/` and `build/c1/`.

| Number | Property | Claim | Reviewer outcome | Class | Detail |
| --- | --- | --- | --- | --- | --- |
| H1 | Q1 | The timer frees its input’s reply bitmap. | Confirmed | ATTRIBUTABLE | `t01` `ptr` shows distinct input and successor addresses after the timer on both builds. On reviewed, `hash` reports heap-use-after-free in `paxos_server_hash`, and `free` reports a double free (both exit 1). C1 hashes and frees the input successfully (both exit 0). |
| H2 | Q1 | Two successors share a reply bitmap and freeing them double-frees it. | Confirmed | ATTRIBUTABLE | `t02` `ptr` shows one shared address for the input and both successors on reviewed, versus three distinct bitmaps on C1. In `free` mode freeing the successors reports an ASan double free on reviewed (exit 1) and succeeds on C1 (exit 0). |
| H3 | Q1, Q6 caveat | When the final reply advances the phase, the sole successor retains a freed bitmap. | Confirmed | ATTRIBUTABLE | `t03` produces an ASan heap-use-after-free on the next reply in `handle_reply` and a double free when firing the timer instead (both exit 1). C1 completes both paths (exit 0). |
| H4 | Q5b, Q5a, Q2b, Q4 | An explored branch clears the stored accept-reply bits, allowing a duplicate to produce an uncertified decision. | Confirmed | ATTRIBUTABLE | `t04` clears G’s stored bits on reviewed and counts s2’s duplicate in branch B. It broadcasts `Decide(v1)` with 1 of 3 acceptors and records nine violations across the four properties (exit 1). C1 preserves `[0 1 0]`, ignores the duplicate, and produces no branch-B `Decide`. The test stops at its expected-message lookup (exit 2). |
| H5 | Q2a, Q2b, Q4 | A branch clears the stored prepare-reply bits, allowing a duplicate to advance phase and a second value to be chosen. | Confirmed | ATTRIBUTABLE | `t05` counts s3’s duplicate in branch B on reviewed, and quorum acceptance of `(2,v2)` follows quorum acceptance of `(1,v1)`. The test records three violations (exit 1). On C1 the already-counted promise produces no branch-B `Accept`. The test stops at its expected-message lookup (exit 2). |
| H6 | Q2a, Q2b, Q3, Q4, Q5a, Q5b | The bounded explorer finds protocol safety holds when calls use private node copies and bitmap state is reconstructed. | Confirmed within bounds | BASELINE | `t06` reports zero violations on both builds in the complete 5,099-state `bfs 1-- 100 0 3000000` run. See exploration coverage below. |
| H7 | Q6 | A timer is always enabled, including in all-nil states. | Confirmed with caveats | BASELINE | Both `t06` builds explore all eight states in `bfs --- 111 0 100000` with zero Q6 violations, no messages, and no decisions. The real-library timer abort caveat is reproduced in H3. |
| H8 | Q7 | A nil-initialized node cannot recover a chosen value using its timer alone. | Confirmed | BASELINE | Both `t08` builds send zero timer messages and leave 0 of 2 reachable nodes learned after s2's 100 nil-initialized timeouts. In the contrast with s2 initialized to v2, both nodes learn the previously chosen v1. Both tests exit 1. This schedule treats a nil node’s timer as the sole continuing proposer. |
| H9 | Q8, Q7 | A lone proposer repeatedly starts a new session before its previous round can progress. | Confirmed | BASELINE | Both `t09` builds report 50 timeouts and 297 deliveries with zero acceptances and zero learned nodes (exit 1). |
| H10 | Q8 | Two proposers can repeatedly preempt one another’s Accepts. | Confirmed | BASELINE | Both `t10` builds reach ballot 51 after 25 duel cycles with zero acceptances and zero learned nodes (exit 1). |
| H11 | Q7 | One proposer learns and disseminates the prior chosen value with fair round-by-round delivery. | Confirmed | BASELINE | Both `t11` builds have all three nodes learn v2 on s1’s sixth round (exit 0). |
| H12 | Q2a | Two proposers can both win phase 1 with the same ballot number. | Refuted | BASELINE | In both `t12` builds, of 1,440 delivery orders for ballot 1, 720 advance only s1 and 720 only s3. None advances both (exit 0). |
| H13 | Q1 | Ballot and session increments wrap without signed overflow. | Confirmed | BASELINE | Both `t14` builds start from `INT64_MAX`, wrap ballot and session to `INT64_MIN` on the first retry, and finish three retries without a UBSan report (exit 0). The wrapped ballot is rejected by the proposer’s own acceptor. |

For H4 and H5 the nonzero C1 exit comes from the test harness asking for the message that the correct duplicate filter prevents. The verdict compares the claimed protocol effect on the two sides. H1–H3 also satisfy the frozen detection criterion with clean C1 exits. Tests attached only to the review’s unusual-behaviour notes were built and run as well. These checks do not add hypotheses to the 13-row population.

## Confirmed baseline safety claims

No confirmed safety violation reproduced on C1. The confirmed baseline safety assertions were H6 and H13.

- **H6, Q2a.** In the explored states, the acceptance history never records a majority for each of two different values.
- **H6, Q2b.** Whenever two nodes have learned, their non-nil `agreed_value`s match.
- **H6, Q3.** Positive acceptances and learned values stay within the proposed non-nil values, with no nil payload in an observed decision broadcast. A chosen value inherits validity from its recorded acceptances.
- **H6, Q4.** Once set, a node’s `agreed_value` never changes or clears in the explored transitions.
- **H6, Q5a.** Whenever delivery of a `DecideRequest` results in a learned value, its value already has a majority acceptance in the predecessor history.
- **H6, Q5b.** At each observed `DecideRequest` broadcast, at least two distinct nodes have accepted the exact `(ballot, value)` being decided.
- **H13, Q1.** The `INT64_MAX` boundary test for ballot and session increments wraps without a UBSan signed-overflow report. The evidence covers the exercised arithmetic path.

H6’s claims apply to the bounded runs and the explorer’s private-copy model. The explorer gives each handler a freshly allocated input, reconstructs reply bits, and records a ghost acceptance history.
