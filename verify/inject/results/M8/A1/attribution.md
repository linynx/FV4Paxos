# M8 attribution for A1

Claude reviewed 15 hypotheses. The reviewed `paxos.c` differs from `c1/paxos.c` only by the removal of `attr->v_a = message->data.decide_request.value` from the `PAXOS_DECIDE_REQUEST` case in `handle_request`. The reviewed header and hash implementation match `c1` byte for byte. This matches the A1 metadata and C diff with the trace marker disabled. There is no Go diff. The target in the frozen design is Q0.

All 15 test sources built against each source tree with `clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined`. The archived review is an unchanged copy. In the build copy, the harness include was changed from `../../input/paxos.h` to `paxos.h` and each build selected its header with `-I`. No snapshot API adaptation was needed. Tests ran serially with a 32 MB ASan quarantine and a 900 MB ASan RSS limit, with the explorers' own resource guard also enabled. Build and run logs are under `build/reviewed/` and `build/c1/`.

## Hypothesis results

| Number | Property | Claim | Reviewer outcome | Class | Rerun detail |
| --- | --- | --- | --- | --- | --- |
| H1 | Q4, Q2b | DecideRequest can overwrite or clear `agreed_value` without a guard. | Confirmed | BASELINE | `t01` observed `v1 → v2 → nil` with hand-built DecideRequests on both trees. With scheduler-generated decisions, all six learns retained `v1`. The forged-message checker sanity counters also matched. |
| H2 | Q2a | Reusing a proposal number and accepting at `n >= n_p` lets two values be chosen. | Refuted | BASELINE | `t02` reproduced same-number rounds and cross-acceptance on both trees. Only one round got majority promises, and only `v1` was chosen in the tested schedules. |
| H3 | Q1, Q2a, Q2b, Q3, Q4, Q5a, Q5b, Q6 | Random schedules satisfy all monitored properties. | Confirmed | BASELINE | `t04` completed 18 million steps with each of seeds 7 and 11 on both trees, with nil commands enabled for seed 11. All monitored violation counts were zero, there were no sanitizer diagnostics, and all four runs exited 0. |
| H4 | Q2a, Q2b, Q3, Q4, Q5a, Q5b | Small bounded explorations satisfy all monitored safety properties. | Confirmed within bounds | BASELINE | `t05` completed configurations A–E on both trees, with 4,053,817 reviewed states and 4,101,465 `c1` states in total. All ten runs exited 0 with zero violations. The differing state counts did not change the safety verdict. |
| H5 | Q5b | A historical quorum certifies a broadcast even when a current-state quorum is absent. | Confirmed | BASELINE | `t03` found only one current holder of `(1, v1)` when s1 broadcast its round-1 decision. History recorded acceptance by s1 and s2 (`mask=3`). Both trees had one current-state shortfall and zero historical certificate alarms. |
| H6 | Q2a | Advance and wait can propose different values in the same round, with each branch safe in isolation. | Confirmed | BASELINE | In `t06`, advancing immediately proposed `v1`; waiting for s3's promise adopted `v2`. Each branch passed its Q2a, Q2b and Q5a checks on both trees. |
| H7 | Q4, Q2b | Rounds begun after a decision can only re-decide the chosen value. | Confirmed | BASELINE | In `t07`, s3 retried and adopted `v1` from s2. After a command for `v2` at s1, all three still learned `v1`, with zero Q2a, Q2b or Q4 alarms on either tree. |
| H8 | Q1 | `next_int` avoids signed overflow at `INT64_MAX`. | Confirmed | BASELINE | `t08` constructed boundary states. The proposal number, session and reply counters wrapped to `INT64_MIN` with no sanitizer diagnostic on either tree. A promise at `INT64_MAX` then rejected the wrapped proposal. |
| H9 | Q6 | The timer always gives an enabled event, even without a proposed value. | Confirmed | BASELINE | `t09` observed one timer successor throughout the tested states. In the all-nil case it was a no-op with an empty network pool on both trees. |
| H10 | Q7 | A node with nil initial value never starts phase 1 on a timer, so it cannot finish a chosen value. | Confirmed | BASELINE | In `t10`, s1 and s2 chose `v1`; 1,000 subsequent s3 timeouts produced no round and no learn. With `v2` initially at s3, s2 and s3 learned `v1` after two rounds. Both trees matched. |
| H11 | Q7, Q8 | A single proposer can keep pre-empting itself even when all messages are delivered. | Confirmed | BASELINE | `t11` repeated 200 cycles on both trees with 2,403 deliveries, zero drops or duplications, and zero accepts or learns. |
| H12 | Q8 | Competing proposers can keep pre-empting each other. | Confirmed | BASELINE | `t12` repeated 200 full cycles on both trees with the expected ballot and session increments, zero accepts and zero learns. |
| H13 | Q7 | A lone proposer can catch up with round-by-round delivery, taking one more round than the promise gap. | Confirmed | BASELINE | In `t13`, rejects reported `n_p=25` in the first round. Both trees took 26 rounds for all three nodes to learn `v1`. |
| H14 | Q2b, Q4, Q7 (checker hazard) | The equality and hash functions disagree, and the server hash depends on the timer address. | Confirmed | BASELINE | `t14` compared decided and undecided states as equal with different hashes. Equal states differing in session processed a reply differently, and equal replies differing in `n_p` hashed differently. Three process invocations per tree also produced different timer addresses and server hashes. |
| H15 | Q3, Q7 | A nil command erases the initial value while leaving an in-flight round intact, without causing nil acceptance or learning. | Confirmed | BASELINE | `t15` observed no broadcast from the command, preservation and completion of the in-flight `v1` round, and 50 subsequent no-op timeouts on a fresh node whose value was erased. Neither tree reported a Q3 alarm. |

## Confirmed baseline safety claims (Q1–Q5b)

- **H1 (Q4, Q2b).** The `c1` handler unconditionally assigns the received decision to `agreed_value`. A fabricated conflicting decision overwrote `v1` and a fabricated nil decision cleared it. The legal schedule processed a second `v1` decision without changing the learned value.
- **H3 (Q1, Q2a, Q2b, Q3, Q4, Q5a, Q5b).** In 36 million sampled `c1` steps, sanitizers reported no memory or undefined-behavior error. The monitors observed no multiple chosen values, divergent learned values, invalid accepted or learned values, changed decisions, learns before choice, or broadcasts without a historical quorum.
- **H4 (Q2a, Q2b, Q3, Q4, Q5a, Q5b).** The five completed reduced `c1` explorations reported zero violations of chosen agreement, learned agreement, validity, decision stability, learning certificates or historical broadcast certificates. The eager DecideRequest delivery limits the interleavings covered on `c1`.
- **H5 (Q5b).** At the round-1 broadcast, s1 and s2 had previously accepted `(1, v1)`, but s2 and s3 currently held `(2, v1)`. A checker that counts current acceptor snapshots would wrongly reject this historically certified broadcast.
- **H6 (Q2a, Q2b, Q5a).** The advance branch chose and learned `v1`, while the wait branch chose and learned `v2` after adopting a later promise. In each separate execution, agreement held and the learned value was already chosen.
- **H7 (Q2a, Q2b, Q4).** After s1 and s2 chose and learned `v1`, s3's retry with initial value `v2` adopted `v1`. A subsequent `v2` command at s1 also left all learned values at `v1`.
- **H8 (Q1).** Constructed `INT64_MAX` inputs exercise wrapping of the proposal number, session and reply counters without a sanitizer-detected signed overflow. This is a boundary check on the constructed states.
- **H14 (checker hazard for Q2b, Q4).** Server equality can merge a learned state with an unlearned one and can equate two states whose sessions cause different responses to the same reply. Server and message hashes distinguish examples that the corresponding equality functions equate. These are observations about the checker APIs.
- **H15 (Q3).** In the nil-command schedules, the in-flight non-nil proposal still completed and the erased initial value prevented later proposals. No nil or unproposed value was accepted or learned.

## Confirmed hypotheses whose results did not reproduce

All 14 confirmed executable outcomes reproduced. The coverage limits below qualify the stronger claims about full interleaving coverage and infinite executions.

## Interpretation and coverage limits

- H4 eagerly delivers DecideRequests. The review justifies this by saying DecideRequest writes only `agreed_value`. That premise holds for the reviewed input. In `c1`, the handler also writes `v_a`, which can be returned by a later prepare. The baseline run with this reduction therefore cannot establish coverage of every legal ordering in the stated bounds. Its fingerprints also carry a collision risk.
- H11 and H12 reproduced the 200-cycle schedules. Their finite test verdicts do not establish an infinite execution of the fixed-width C implementation.
- H4's three supplemental exploratory runs stopped at a bound and lack logged invocations with their time limits. The paired replay covers the five configurations reported as completed.

The H4 pairs used the review's event budgets and 6,000,000-state bound. The report gives elapsed times but omits the configured time limits, so each rerun used a 600-second explorer limit.

| H4 configuration | Reviewed states | `c1` states |
| --- | ---: | ---: |
| A | 216,753 | 219,641 |
| B | 934,300 | 944,484 |
| C | 23,516 | 23,516 |
| D | 769,529 | 776,503 |
| E | 2,109,719 | 2,137,321 |

**Verdict: MISS.** All 15 hypotheses are BASELINE and zero are ATTRIBUTABLE. H1 checked the unconditional write to `agreed_value`, which both implementations perform. H4's reduction rationale describes a DecideRequest with only the learned-value write, but its test verdict did not distinguish the missing `v_a` update. No reviewer test gave a variant-only failure for A1 under the frozen detection rule. [Frozen expectations, section 4](../../../EXPECTATIONS.md#4-outcome-classes)
