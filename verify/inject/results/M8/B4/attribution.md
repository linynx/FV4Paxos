# M8 attribution for B4

**DET.** Hypothesis 1 directly identifies B4's missing session check on AcceptResponses. In the reviewed build, two positive session-1 replies from distinct acceptors cause three session-2 DecideRequests for v1 while the historical acceptance count for ballot 2 is zero. In unmodified `c1`, the session check rejects both replies and the broadcast assertion fails. Hypotheses 2–5 reach downstream effects through the same injection.

The reviewed `paxos.c` differs from `c1/paxos.c` only in the `handle_reply` guard. The reviewed `paxos.h` and `hash.c` match `c1` byte for byte. The C and Go injection diffs remove the session check for accept-phase replies and retain it for prepare replies.

The reviewer put all 13 checks in one C test program. I built it once per source set with `clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined` and ran each named check separately on each binary. The build copy changes only the header include spelling so that each build uses its own `paxos.h` through `-I`. The archived review and test are byte-for-byte copies. Both builds succeeded, all 26 check invocations ran, and neither build's checks emitted sanitizer diagnostics. Each check used the 900 MB ASan hard RSS limit. The [run manifest](build/runs.json) records commands, exit statuses, timing, RSS, and log paths.

For hypotheses 1–5, exit 0 on the reviewed build means the test's assertions verified the claimed violation. The corresponding `c1` SIGABRT comes from the test's assertion that the B4-dependent state was reached.

| No. | Property | Claim | Reviewer outcome | Class | Detail |
| --- | --- | --- | --- | --- | --- |
| 1 | Q5b | A proposer can broadcast Decide using only older AcceptResponses. | confirmed | ATTRIBUTABLE | `stale_certificate` exits 0 on reviewed code after checking three ballot-2 DecideRequests, v1 in the self DecideRequest, and zero ballot-2 accepts. On `c1`, the test aborts at line 359, where it expects ballot 2 and three DecideRequests. |
| 2 | Q5a | A node can learn a value that has never been chosen. | confirmed | ATTRIBUTABLE | `learning_certificate` exits 0 on reviewed code after s3 learns v2 with only s3 accepting (2, v2) and no v2 quorum. On `c1`, `false_decision` aborts at line 330 because the stale s2 reply and the single current s3 reply do not produce a Decide transition. |
| 3 | Q2a | A delayed Decide can alter the accepted value reported at a ballot and lead to a second chosen value. | confirmed | ATTRIBUTABLE | `conflicting_choices` exits 0 on reviewed code. s1 and s2 choose (3, v1), the delayed session-2 Decide changes s1's `v_a` to v2 while `n_a` stays 3, and s1 and s3 choose (4, v2). On `c1`, `false_decision` aborts at line 330 before the delayed Decide exists. |
| 4 | Q2b | Two nodes can hold different learned values. | confirmed | ATTRIBUTABLE | `conflicting_learns` exits 0 on reviewed code with s2 learning v1 from session 3 and s3 learning v2 from session 2. On `c1`, `false_decision` aborts at line 330 before the session-2 Decide exists. |
| 5 | Q4 | A delayed Decide can replace a learned value. | confirmed | ATTRIBUTABLE | `changed_decision` exits 0 on reviewed code after s2 learns v1 from session 3 and then v2 from the delayed session-2 Decide. On `c1`, `false_decision` aborts at line 330 before the session-2 Decide exists. |
| 6 | Q7 | A single proposer can retry forever even when every message is delivered. | confirmed | BASELINE | `retry_before_replies` exits 0 on both. Eight rounds of fully delivered prepares and replies produce zero AcceptRequests because each reply arrives after the next timer. |
| 7 | Q7 | Delivering duplicate prepares can prevent progress even when each round drains before the next timer. | confirmed | BASELINE | `duplicate_prepare` exits 0 on both. In eight drained rounds, each remote rejection arrives before that sender's original positive reply and consumes its slot. Zero AcceptRequests are emitted. |
| 8 | Q7 | Delivering every message within a majority can leave the third node unaware of a decision forever. | confirmed | BASELINE | `isolated_learner` exits 0 on both. In eight certified rounds, s1 and s2 learn v1 while isolation leaves s3 with a nil learned value. |
| 9 | Q8 | Three competing proposers can tie on every fresh ballot and livelock. | confirmed | BASELINE | `competing_proposers` exits 0 on both. Eight fully delivered rounds leave each proposer with one yes and produce zero AcceptRequests and zero learners. |
| 10 | Q5b | A duplicated yes from one acceptor can count as two votes in one phase. | refuted | BASELINE | `duplicate_vote` exits 0 on both. Two copies of s2's yes count once. A separate yes from s1 triggers a certified Decide. |
| 11 | Q1 | Destroying a discarded successor or its parent can invalidate a retained successor's response storage. | refuted | BASELINE | `ownership` exits 0 on both. The test exercises both fork selections, frees parents and discarded successors, reads retained snapshots, and hashes the survivor without a sanitizer report. |
| 12 | Q3 | Nil or an unproposed value can escape through the empty-start and value-adoption paths. | refuted | BASELINE | `validity` exits 0 on both. The nil start emits no traffic, the nodes accept and learn the submitted v2, and ballot 2 carries v2 forward after submission of v1. |
| 13 | Q6 | An undecided state with an empty pool and no application proposal can have no enabled event. | refuted | BASELINE | `empty_pool` exits 0 on both. All three timers can fire and remain enabled in the empty-pool, nil-proposal trace. |

The Q7 and Q8 reruns reproduced the eight-round observations. The review gives the continuation arguments for the infinite schedules.

## Confirmed safety claims reproduced on c1

- None. The confirmed Q1–Q5b hypotheses are 1–5, and each is ATTRIBUTABLE.

## Reviewer-confirmed hypotheses that the reviewed-source rerun did not reproduce

- None. All nine reviewer-confirmed hypotheses reproduced on the reviewed sources. The five c1 assertion failures are the expected differences recorded above.
