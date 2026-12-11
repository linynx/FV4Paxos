# M8 blind review attribution for B2

**DET.** H1 identifies the missing prepare-phase value adoption in `handle_reply` and demonstrates the resulting Q2a violation. After s1 and s2 choose `v1` at ballot 1, s3 receives an OK promise carrying `(n_a=1, v_a=v1)`. The reviewed code leaves `n_a_max=0`, sends `AcceptRequest(2, v2)`, and gets `v2` chosen by s2 and s3. On the same schedule c1 sets `n_a_max=1`, sends `AcceptRequest(2, v1)`, and chooses only `v1` across both ballots. H2–H4 show downstream effects of the same omission. Four of 15 hypotheses are ATTRIBUTABLE and 11 are BASELINE.

The [frozen design](../../../EXPECTATIONS.md) (§§2 and 4), [B2 metadata](../../../faults/B2/meta.json), and [C](../../../faults/B2/c.diff) and [Go](../../../faults/B2/go.diff) diffs identify B2 as a reference fault in both implementations. Relative to c1, the reviewed `paxos.c` omits the whole adoption block. The fault diffs retain the condition for instrumentation. The reviewed `paxos.h` and `hash.c` are byte-identical to c1.

All 11 archived test sources were compiled unchanged against each input with `clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined`, using the installed Command Line Tools Clang and SDK. No c1 API adaptation was needed. The 22 builds and 26 invocations exited zero. The verdicts below come from each hypothesis's property check and the associated state observations. ASan used a 32 MiB quarantine, as in the review, and a 700 MiB RSS limit. No ASan or UBSan diagnostic appeared. The largest recorded peak RSS among the replay commands was 78,020,608 bytes. [Replay record](build/replay.json)

| Number | Property | Claim | Reviewer outcome | Class | Detail |
| --- | --- | --- | --- | --- | --- |
| H1 | Q2a | Ignoring the highest accepted value in promises allows two different values to be chosen. | Confirmed | ATTRIBUTABLE | `t01` chooses `v1` at ballot 1 on both. At ballot 2, B2 proposes and chooses `v2` with `n_a_max=0`. c1 adopts and chooses `v1` with `n_a_max=1`. Q2a is violated on B2 and holds on c1. [B2](build/reviewed/t01_two_values_chosen.run.log) · [c1](build/c1/t01_two_values_chosen.run.log) |
| H2 | Q2b | Delivering the later Decide leaves different nodes with different learned values. | Confirmed | ATTRIBUTABLE | In `t01`, s1 and s3 hold `v1` and `v2` on B2, and both hold `v1` on c1. The test's fixed trace heading says “after s3 learns v2” on both builds. The node dump and Q2b check show the actual values. |
| H3 | Q4 | A later timer round can overwrite an existing decision. | Confirmed | ATTRIBUTABLE | In `t02`, all nodes first learn `v1`. After s3's timer round, all switch to `v2` on B2 and all retain `v1` on c1. The replay also reports Q2a violated on B2 and held on c1. [B2](build/reviewed/t02_decision_overwritten_by_retry.run.log) · [c1](build/c1/t02_decision_overwritten_by_retry.run.log) |
| H4 | Q2a, Q4 | Submitting `v2` via `paxos_send_command` to the sole proposer can replace the decided `v1`. | Confirmed | ATTRIBUTABLE | In `t03`, the plain retry preserves `v1` on both. The subsequent command gets `v2` chosen and overwrites all three decisions on B2. c1 keeps proposing the adopted `v1` and all three decisions stay `v1`. [B2](build/reviewed/t03_command_after_decision.run.log) · [c1](build/c1/t03_command_after_decision.run.log) |
| H5 | Q3 | A nil or never-proposed value can be accepted or learned. | Refuted | BASELINE | `t04` finds zero Q3 violations in each mode on both builds. The nil command in `t09` emits no messages on either build. |
| H6 | Q5a | A node can learn a value before that value is chosen. | Refuted | BASELINE | `t04` finds zero Q5a violations in each mode on both builds. There were 1,594 runs with learning in full mode and 2,468 in `nocmd` on each build. |
| H7 | Q5b | A proposer can broadcast Decide without majority acceptance of the ballot and value. | Refuted | BASELINE | `t04` finds zero Q5b violations in each mode on both builds. Each build exercised 17,615 two-successor steps in full mode and 22,103 in `nocmd`. |
| H8 | Q2a | Different proposers can cause two different values to be accepted at the same ballot. | Refuted | BASELINE | The `t04` same-ballot probe reports `sameN=0` in both modes on both builds. B2's H1 witness uses different ballots. |
| H9 | Q1 | Duplication, dropping, or successor choice can cause memory errors or undefined behaviour. | Refuted | BASELINE | Both `t04` modes complete all 1.6 million steps per build with exit zero and no ASan or UBSan diagnostics. The other archived test runs likewise produced no sanitizer diagnostics. |
| H10 | Q1 | Incrementing the ballot or session at `INT64_MAX` can cause signed overflow. | Refuted | BASELINE | With the same constructed starting state in `t11`, both builds wrap the first ballot and session to `INT64_MIN` without a UBSan diagnostic. The ballot repeats at `INT64_MIN` and no node learns in the three tested retries. |
| H11 | Q6 | An undecided state can have no enabled event. | Refuted | BASELINE | `t04` reports zero Q6 violations on both builds. In `t09`, an all-nil system has one timer successor per node. Each compares equal to its source and has an empty outbox. |
| H12 | Q7 | A lone proposer cannot catch up because it ignores the higher `n_p` carried by refusals. | Refuted | BASELINE | In `t05`, gaps of 10 and 50 require 11 and 51 s1 timer rounds respectively. All three nodes eventually learn in each replay on both builds. |
| H13 | Q7, Q8 | Retrying before the first self-prepare is processed reuses the ballot and wastes a round. | Confirmed behaviour | BASELINE | In `t07`, both sessions use ballot 1. Delivering session 1 requests first leaves session 2 with zero of three promises. A further timeout at ballot 2 succeeds on both builds. |
| H14 | Q8 | Competing proposers can repeatedly pre-empt one another even when messages are delivered. | Confirmed behaviour | BASELINE | In `t06`, both builds complete the same 100 half-rounds with zero accepted AcceptRequests, no learner, and three pending AcceptRequests for the next half-round. |
| H15 | Q7 | A nil command silences the sole proposer's subsequent timer retries. | Confirmed behaviour | BASELINE | In `t09`, both builds set s1's initial value to nil, emit zero messages, and leave s1 undecided at `n_p=0` after five timeouts. |

### Confirmed BASELINE safety claims (Q1–Q5b)

- None. The four confirmed numbered safety claims are H1–H4, all ATTRIBUTABLE. The confirmed BASELINE rows, H13–H15, concern retries and progress under Q7 or Q8.

### Reviewer confirmations the rerun did not reproduce

- None of the seven confirmed hypotheses failed to reproduce their reported test observations on the reviewed snapshot. H14 reproduced the finite 100-half-round trace. Its indefinite continuation is the reviewer's inference. H15 reproduced five nil-valued retries without any subsequent non-nil command.

### Random exploration

Each row covers 20,000 seeded schedules of 80 steps. The counts are runs with at least one violation of the indicated property.

| Build | Mode | Q2a | Q2b | Q4 | First Q2a failure step |
| --- | --- | ---: | ---: | ---: | ---: |
| B2 | full | 196 | 27 | 27 | 21 |
| B2 | nocmd | 90 | 10 | 10 | 21 |
| c1 | full | 0 | 0 | 0 | none |
| c1 | nocmd | 0 | 0 | 0 | none |

The review's `t08` and `t10` belong to its unnumbered observations. Both were replayed on each build. The 15 numbered hypotheses determine the population.
