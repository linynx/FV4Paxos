# M8 blind review attribution for B1

Claude detected B1 (**DET**). H1 identifies the changed guard in `handle_reply` at `paxos.c:443`. The same acceptor's second reply in the current accept session can advance the proposer and broadcast `Decide` with one of three acceptors, violating Q5b. Delivering that Decide also violates Q5a. H2 gives a second direct witness. H3, H4, and H6 reproduce downstream effects. In total, 5 of 15 hypotheses are ATTRIBUTABLE and 10 are BASELINE.

The frozen design (§§2 and 4), B1 metadata, and both fault diffs specify accept-phase reply deduplication as the injected change. Comparing the reviewed C files to `c1/` showed one source difference, the addition of `preparing &&` to the duplicate-reply guard. The header and hash files were byte-identical. The reviewed input had no tracing marker.

All 15 original tests were built against each source tree with `clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined`. Both H6 modes used the review's original arguments. No snapshot API adaptation was needed. The commands, exit statuses, and logs are in `build/reviewed/` and `build/c1/`. A printed `RESULT` or observed property is the test verdict. Several tests print a result and exit zero in both outcomes.

| Number | Property | Claim | Reviewer outcome | Class | Detail |
| --- | --- | --- | --- | --- | --- |
| H1 | Q5b, Q5a | A duplicated positive AcceptResponse from s2 triggers Decide with one acceptor, then s2 learns an unchosen value. | Confirmed | ATTRIBUTABLE | B1 advances to Decide and reports Q5b=1, Q5a=1. C1 stays in Accept after the duplicate. The original exits 2 on the absent Decide. The continuation reports zero violations and no learning. |
| H2 | Q5b | Duplicating the AcceptRequest elicits two positive replies from s2 and produces the same false quorum. | Confirmed | ATTRIBUTABLE | Both runs exit zero. B1 reports Q5b=1 and advances to Decide. C1 reports Q5b=0 and stays in Accept with success and response counts both 1. |
| H3 | Q2b, Q4 | A premature Decide(v1), followed by a valid Decide(v2), splits learned values and lets s2 change from v1 to v2. | Confirmed | ATTRIBUTABLE | B1 reports Q2b=1 and Q4=1. C1's original exits 2 on the absent Decide(v1). Delivering the valid Decide(v2) in the continuation yields Q2b=0 and Q4=0. |
| H4 | Q2a | A premature Decide(v1) changes s1 and s3's accepted values without changing their accepted ballots, so a later prepare adopts v1 after v2 was chosen. | Confirmed | ATTRIBUTABLE | B1 chooses v2 at ballot 2 and v1 at ballot 3. Its internal control leaves the premature Decide unapplied and reports Q2a=0. C1's original exits 2 on the absent Decide(v1). C1 retains v2 at ballot 2 and chooses v2 again at ballot 3 in the continuation. |
| H5 | Q5b, Q2a precondition | Prepare-phase duplicates might be counted twice. | Refuted | BASELINE | Both stay in Prepare with success and response counts both 1. The repeated Prepare also receives a rejection. |
| H6 | Q1, Q2a, Q2b, Q3, Q4, Q5a, Q5b, Q6 | Random schedules show safety violations when duplication is enabled. | Confirmed as sampled | ATTRIBUTABLE | With duplication enabled, B1 reproduces the reported violation counts and C1 has zero violations on the same seeded runs. Both show zero violations with duplication disabled. See counts below. |
| H7 | Q6 | Timer events remain enabled, including for nil-valued nodes. | Refuted as a defect | BASELINE | On both, nil-valued nodes have one timer successor with an empty outbox. A learned node has one successor with three outgoing messages. |
| H8 | Q8 | Alternating proposers can block each other's Accepts through higher promises. | Confirmed | BASELINE | Both complete the prescribed 200 rounds with no accepted requests and no learned values. |
| H9 | Q7, Q8 | A single proposer that times out before each set of replies can keep invalidating those replies. | Confirmed | BASELINE | Both reach ballot and session 100 in Prepare with zero accepted requests and no learned values. |
| H10 | Q7 | A single proposer with timely delivery can catch up to a higher promised ballot. | Refuted as a defect | BASELINE | On both, all three learn v1 after 21 s1 timeouts from the same initial ballot gap of 20. |
| H11 | Q1, Q7 | Forcing the ballot and session to wrap may cause UB or stall progress. | Refuted for Q1 | BASELINE | Both wrap to `INT64_MIN` without a sanitizer diagnostic and get zero of three promises for the wrapped ballot. |
| H12 | Q3, Q7 | A nil command might inject nil into an in-flight proposal or disable later retries. | Refuted for Q3, retry side effect confirmed | BASELINE | Both send an AcceptRequest carrying v1 during the current round. The command sets the initial value to nil and the later timer sends zero messages. |
| H13 | Q2a | Two proposers with the same ballot might both reach Accept. | Refuted | BASELINE | Both emit three AcceptRequests from s1 and zero from s3 on the contested ballot-1 schedule. |
| H14 | Q2b, Q4, Q5a (checker helpers) | Equality ignores safety-relevant state and can declare two objects equal even when their hashes differ. | Confirmed | BASELINE | On both, servers differing in learned value and proposer session compare equal and hash differently. So do PrepareResponses differing only in `n_p`. |
| H15 | Q7 | An isolated node misses Decide and learns after reconnection and a fresh round. | Confirmed | BASELINE | On both, s3 stays nil through 20 isolated rounds and learns v1 when s1 starts a new round after reconnection. |

### Baseline safety-related confirmations

- **H14 (Q2b, Q4, Q5a, state comparison).** Two copies of the same node compare equal even when one has `agreed_value=nil` and proposer session 0 and the other has `agreed_value=v2` and session 7. Their hashes differ. A second comparison gives equality and unequal hashes for otherwise identical PrepareResponses with `n_p=3` and `n_p=4`. Source inspection also confirms that server equality omits the peer list and outbox, and that server hashing incorporates the enabled timer's address. The test demonstrates a limitation of checker state identity. It does not produce a protocol execution violating Q2b, Q4, or Q5a.

H14 was the only confirmed BASELINE hypothesis mapped to Q1–Q5b. The Q3 portion of H12 was refuted. Its confirmed side effect concerns retries (Q7).

### Reviewer confirmations the rerun did not reproduce

- None. The nine numbered hypotheses the review marked confirmed reproduced on the reviewed sources, as did H12's separately confirmed retry side effect. For H8 and H9, the tests reproduce the stated finite schedules. They do not establish infinite execution.

### H6 seeded results

Each cell counts runs with at least one occurrence of the indicated observation. All four invocations completed 20,000 runs of 300 steps with seed 11 and timer share 30 per mille. ASan and UBSan emitted no diagnostics in the reruns.

| Build | Duplication | Learned | Q2a | Q2b | Q3 | Q4 | Q5a | Q5b | Q6 | Ballot collisions |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Reviewed B1 | Off | 19,191 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| Reviewed B1 | On | 19,015 | 4 | 32 | 0 | 32 | 384 | 3,214 | 0 | 0 |
| C1 | Off | 19,191 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| C1 | On | 18,895 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |

### Confirmation of the C1 schedules

The original H1, H3, and H4 tests exit with `missing Decide` on C1 because they require a message B1 alone produces at that point in the schedule. For each test, a separate continuation under `build/continuation/` checks that the premature message exists before delivering or dropping it. These copies retain B1's original verdicts and complete on C1 with refuted verdicts and zero monitored violations. The original tests and their rerun logs are preserved.

The replay driver runs builds and tests sequentially. A local wrapper polls resident memory across each command's process tree against an 850 MB limit, and ASan applies its 750 MiB RSS limit to each test. Recorded memory and timing are in the per-command logs. No final replay hit a cap.
