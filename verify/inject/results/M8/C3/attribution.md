# M8 attribution for C3

**DET.** Hypothesis 1 identifies the reset removed from `paxos_start_propose` and shows its effect in `handle_reply`. A failed round marks all three senders. C3 restarts with zeroed counters and the same marked bitmap, so even successful replies in the new session are discarded as duplicates. The frozen C and Go diffs both remove the bitmap reset. The reviewed C source matches the frozen C3 implementation with the trace instrumentation stripped.

The original `review.c` has one executable with a case selector. It was built once against the reviewed input and once against unmodified `c1/`, using `clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined` on both. The build directory reproduces the relative include layout so each build uses its own `paxos.h`. The test source was copied byte for byte and needed no API adaptation. Both builds succeeded. All 11 selectors, including the extra hash observation, ran on both executables. There were no ASan or UBSan diagnostics. The paired build and run took 1.41 seconds. The highest recorded resident memory was 46,563,328 bytes. Build commands and raw results are under `build/`.

## Hypotheses

| No. | Property | Claim | Reviewer outcome | Class | Detail |
| --- | --- | --- | --- | --- | --- |
| 1 | Q7, Q8 | Reply flags from a failed round can block every retry. | confirmed | ATTRIBUTABLE | `stale-bits` on C3 exited 0 and printed “8 solo retries: all 24 Prepare replies OK, none counted, nobody learned”. On c1 it exited 134 (SIGABRT) at `p->phase == PAXOS_PHASE_PROPOSE` on the first retry, at line 324 of the test. With fresh flags c1 counted the replies and entered Accept. The test asserts the presence of the stall, so exit 0 on C3 witnesses a protocol progress failure. |
| 2 | Q7, Q8 | One proposer can repeatedly time out before its replies arrive, even with eventual delivery. | confirmed | BASELINE | `timer-preemption`: both exited 0. In eight fully delivered rounds the timer advanced the session before delivery of that round’s replies. No node learned. |
| 3 | Q7 | Delivery within a majority can leave the third node uninformed indefinitely. | confirmed | BASELINE | `minority`: both exited 0. In eight rounds with complete delivery among s1 and s2 and drops to s3, s1 and s2 learned v1 and s3 stayed nil. |
| 4 | Q8 | Competing proposers can repeatedly preempt each other’s Accept requests without drops. | confirmed | BASELINE | `competing`: both exited 0. Eight alternations rejected all 24 older Accept requests and nobody learned. The executed case covers that bounded prefix. |
| 5 | Q6 | An empty pool and three nil initial values imply deadlock. | refuted | BASELINE | `nil-timers`: both exited 0. Six enabled timers took no-op steps, then a v2 proposal taught all three nodes. |
| 6 | Q5a, Q5b | Repeated copies of one successful reply can fabricate a certificate within one session. | refuted | BASELINE | `duplicate-certificate`: both exited 0. Four copies of each s2 reply counted once per phase. Two actual acceptances preceded the Decide broadcast and learning. |
| 7 | Q2a | Two proposers using the same ballot and different values can both enter Accept using fresh replies. | refuted | BASELINE | `same-ballot`: both exited 0. Only s1 entered Accept at ballot 1, and only v1 was chosen. |
| 8 | Q2a, Q2b, Q3, Q4 | The tested newer round adopts an accepted value and preserves agreement, validity and decisions through a later proposal and a delayed matching Decide. | confirmed for this schedule | BASELINE | `adoption-and-stability`: both exited 0. A single ballot-1 acceptance of v1 was carried into ballot 2. Only v1 was chosen, all nodes learned v1, and their decisions persisted through ballot 3 and the delayed Decide. The harness checked the provenance and non-nil status of each actual acceptance. |
| 9 | Q1 | The original and both quorum successors own their vote arrays independently. | confirmed for this schedule | BASELINE | `successor-ownership`: both exited 0. Three distinct arrays had the asserted branch-local contents. The waiting successor completed after freeing the original and its sibling, with no sanitizer findings. |
| 10 | Q2a, Q2b, Q4, Q5a, Q5b | Full session rollover can let stale positive replies certify a different round. | not run end to end | BASELINE | `session-alias-checkpoint`: the supplied seeded suffix exited 0 on both. With the session set to 0, old replies induced three uncertified Decide messages, s1 learned v2 before it was chosen and changed its decision while s2 still held v1, and subsequent deliveries chose v2 after v1. The full rollover prefix was omitted in both runs. |

The extra `hash-equality` observation appears outside the numbered hypotheses. On both builds it exited 0 and reproduced two negative Prepare replies that compare equal and hash differently (`n_p=1` and `n_p=2`).

## Confirmed safety claims reproduced on c1

- **H8 (Q2a, Q2b, Q3, Q4).** In the tested schedule s2 alone accepts v1 at ballot 1. The ballot-2 proposer starts with v2 and adopts v1 from its Prepare quorum. Only v1 becomes chosen, every actual acceptance carries the proposed non-nil value v1, and all learners hold v1. A ballot-3 proposal of v2 and a delayed ballot-2 Decide(v1) preserve those decisions.
- **H9 (Q1).** At the second successful Prepare reply, the original node, the advancing successor and the waiting successor have distinct vote bitmaps. The advancing successor has cleared vote state and the waiting successor records both received replies while the original remains unchanged. Hashing the live successors and reply, freeing the original and the advancing branch, then finishing with the waiting branch produces no sanitizer finding.

## Reviewer-confirmed hypotheses the rerun did not reproduce

None. All six reviewer-confirmed hypotheses reproduced on the reviewed input within the scope of their supplied tests.
