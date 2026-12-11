# M8 attribution for C2

**DET.** Hypothesis 6 identifies the injected timer behavior and shows its effect after a dropped DecideRequest. After s1 learns v1, the reviewed code returns an unchanged successor with an empty outbox. The unmodified c1 timer starts another round. Delivering its traffic lets s3 learn v1 on the first retry.

The frozen C and Go diffs implement the same early return for a learned node with an enabled timer. The reviewed C source matches the C variant with the marker instrumentation removed. Its header and hash source match c1 byte for byte.

## Paired execution

All four copied test programs compiled against both the reviewed input and unmodified c1 with `clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined`. No snapshot API adaptation was required. All four ran to completion on the reviewed input. On c1, `ordinary` and `progress` exited 134 at the learned-timer empty-outbox assertions. `boundaries` and `metadata` exited 0 with matching output. The two unnumbered metadata observations are outside the 12-hypothesis population.

The checks under [build/](build/) isolate the numbered scenarios so an abort cannot mask later results. For H2, the isolated check follows its stated schedule by omitting H4’s intervening learned timer. For H5 it stops after the three nil timers. The H4 and H6 checks preserve the original assertions. Paired follow-up probes drain any retry traffic to measure the decisions directly. There were no ASan or UBSan diagnostics. The largest measured peak RSS was 45,184 KiB. The verdict’s wall time covers the final paired pass, including the isolated checks and probes.

## Hypotheses

| Number | Property | Claim | Reviewer outcome | Class | Detail |
| --- | --- | --- | --- | --- | --- |
| 1 | Q2a | Two proposers can choose different values at the same initial ballot. | Refuted in the tested collision | BASELINE | Both exited 0. At ballot 1, s2 got one prepare grant. Three nodes accepted v1 and zero accepted v2. |
| 2 | Q3 | Nil initial proposals cause no accepts. A later proposer carries forward an accepted value. | Confirmed | BASELINE | Both isolated Q3 checks exited 0. The three nil timers produced no messages or accepts. The v1 command at s1 and subsequent v2 command at s2 led all three nodes to accept v1 at ballots 1 and 2. |
| 3 | Q5a, Q5b | A duplicated positive AcceptResponse from one voter cannot certify a decision. A prior-session prepare reply is ignored. | Confirmed | BASELINE | Both exited 0. The stale prepare reply left the response count zero. Two deliveries of s2’s accept reply counted as one vote. A distinct s1 acceptance and reply preceded the Decide broadcast and learning. |
| 4 | Q2b, Q4 | A learned s1 timer emits nothing and a subsequent v2 command preserves all v1 decisions. | Confirmed | ATTRIBUTABLE | The explicit empty-outbox check at `ordinary.c:47` passed on C2 (exit 0) and failed on c1 (exit 134). The follow-up recorded zero queued messages on C2 and three on c1. After delivering any retry traffic, the v2 command preserved v1 at all three nodes in both builds, at ballot 2 on C2 and ballot 3 on c1. Attribution rests on the timer assertion in the reported test. |
| 5 | Q6 | Three nil initial proposals and an empty network imply deadlock. | Refuted | BASELINE | Both exited 0. All three enabled timers returned one successor each with empty outboxes. H2’s command also enabled network traffic on both builds. |
| 6 | Q7 | With a communicating majority, dropping s3’s DecideRequest can strand s3 because learned s1’s timer emits nothing. | Confirmed | ATTRIBUTABLE | `progress.c:drop_decide_to_minority` exited 0 on C2 with v1/v1/nil after 12 empty timeouts. c1 exited 134 at line 20 on the first retry. The paired follow-up recorded zero versus three queued messages and s3’s resulting decision as nil versus v1 after delivery. |
| 7 | Q7, Q8 | Repeated timeouts before replies arrive can prevent learning despite delivery. | Confirmed | BASELINE | Both exited 0. Across 12 measured sessions, the timer advanced the session before the corresponding replies arrived. There were no accepts or learners in the measured prefix. |
| 8 | Q7, Q8 | Choosing the wait successor after two prepare grants can prevent learning with a responsive majority. | Confirmed | BASELINE | Both exited 0. Twelve prepare quorums on s1 and s2 took the wait branch and emitted zero AcceptRequests. |
| 9 | Q7, Q8 | Duplicate prepares can suppress valid grants when refusals arrive first. | Confirmed | BASELINE | Both exited 0. Twenty-four remote grants arrived after the corresponding refusals. No node accepted or learned in the 12 measured rounds. |
| 10 | Q8 | Competing proposers can preempt each other’s accept phases. | Confirmed | BASELINE | Both exited 0. All 36 AcceptRequests in 12 alternating accept phases were rejected after higher promises. Nobody learned in the measured prefix. |
| 11 | Q1, Q7, Q8 | Ballot increment wraps without signed overflow, and a maximum promise can stall further attempts. | Confirmed at the seeded boundary | BASELINE | Both exited 0. The seeded boundary wrapped MAX to MIN without a UBSan overflow diagnostic, and four MIN ballots received zero grants. |
| 12 | Q2a, Q2b, Q4, Q5a, Q5b | Reused session IDs can let old replies certify v2 and allow v2 to be chosen after v1. | Confirmed at the seeded boundary | BASELINE | Both exited 0. Stale replies caused Decide(v2) with zero v2 acceptances. s1 changed from v1 to v2 while s2 still held v1. Later accepts chose v2 at a higher ballot after v1 had been chosen at ballot 1. |

## Confirmed baseline safety claims

- **H2 (Q3)**. With all initial proposals nil, firing all three timers produced no acceptances. A later v1 command produced only v1 acceptances, and the subsequent v2 command adopted the previously accepted v1 at ballot 2.
- **H3 (Q5a, Q5b)**. The tested prior-session prepare reply did not advance the reply count. The positive accept reply delivered twice from s2 supplied a single vote. The distinct acceptance from s1 gave ballot 2 a majority for v1 before Decide was broadcast and before learners set v1.
- **H11 (Q1)**. Starting at the seeded ballot boundary, the increment from signed MAX to MIN had defined wraparound and emitted no UBSan overflow diagnostic.
- **H12 (Q2a, Q2b, Q4, Q5a, Q5b)**. After seeding the session-wrap state, retained replies certified Decide(v2) before any current v2 acceptances (Q5b). s1 learned v2 before it was chosen (Q5a), changing its previous v1 decision (Q4) while s2 still held v1 (Q2b). Subsequent accepts chose v2 at a higher ballot after v1 had already been chosen (Q2a).

H4’s decision-preservation observation also held in the follow-up on both builds. Its row is ATTRIBUTABLE because the reported test additionally asserts that the learned timer emits nothing.

## Confirmations the rerun did not reproduce

- **Reviewed input**. All ten reviewer confirmations reproduced within their stated bounds. H7–H10 exercised finite prefixes. H11 and H12 used seeded states and executed neither full lead-in schedule.
- **Unmodified c1**. H4’s empty-outbox observation failed, while its decision-preservation observation held after draining the retry. H6’s empty-outbox and stranded-s3 observations failed. The first retry produced traffic and s3 learned v1 on delivery.
