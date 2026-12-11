# M8 attribution for A2

## Method

The frozen design targets Q0. In `handle_request`, A2 leaves `n_a = 0` and `v_a = nil` in a rejected PrepareResponse even when the acceptor has a nonzero accepted ballot or a non-nil accepted value. The reply still reports the same `n_p`. The proposer reads the accepted pair only from granted replies. The reviewed `paxos.c` differs from `c1/paxos.c` by this change alone, with identical headers and hash source. The frozen variant diff also contains activation instrumentation, and A2 has no Go diff.

The paired builds use each original test with Apple Clang and the brief's flags, `-std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined`, linking the corresponding `paxos.c` and `hash.c`. Each build uses its own tree's headers. The copied tests build directly against both APIs. The runs use identical arguments on both sides. Builds and runs execute sequentially with an RSS guard. All 30 builds and 36 executions completed without ASan or UBSan diagnostics. Only the two expected H15 positive controls exited nonzero. [Build commands, timings and exit codes](build/runs.json) accompany the logs in [reviewed](build/reviewed/) and [c1](build/c1/).

## Hypotheses

| Number | Property | Claim | Reviewer outcome | Class | Detail |
| --- | --- | --- | --- | --- | --- |
| H1 | Q2a | Two proposers can both win ballot 1. | Refuted | BASELINE | Across 1,440 schedules neither build advances both proposers to ACCEPT at ballot 1. Each proposer wins 720 schedules and there are zero monitor violations. |
| H2 | Q2a, Q5b | A proposer can reuse a ballot with a different value and advance. | Refuted | BASELINE | Session 2 never enters ACCEPT at reused ballot 1 with `v2`. The FIFO run and 20,000 randomized completions find zero violations. |
| H3 | Q4, Q2b | The unconditional Decide handler can overwrite a learned value. | Refuted as reachable. Unguarded handler demonstrated. | BASELINE | A forged Decide changes s3 from `v1` to `v2` and trips five monitor checks on each build. In 20,000 runs under the scheduler model, no run delivers both Decide values or reports a violation. |
| H4 | Q2a, Q3 | Decide changes `v_a` while retaining `n_a`, creating a pair the node never accepted. | Phantom pair confirmed. Safety impact refuted. | BASELINE | After accepting `(1,v2)` and learning `v1`, s3 holds `(1,v1)` and returns it with `ok=1` to Prepare(1000) on both builds. The test also delivers a rejected Prepare(1) to s3 after s3 has accepted. Its reply check covers Prepare(1000) only. Only `v1` is chosen and no violation is observed. |
| H5 | Q5b | Reply counting requires distinct senders and the current session. | Confirmed assertion | BASELINE | A duplicate PrepareResponse leaves success at 1. Three deliveries of s2's successful AcceptResponse still count once, with no Decide queued. The stale session-1 AcceptResponse arrives while session 2 is in PROPOSE and leaves success at 0. Session 2 learns `v1`. |
| H6 | Q2a, Q5b | A late promise after a prepare majority can induce a safety violation. | Refuted | BASELINE | Advancing at the first majority chooses `v1`. Waiting for s3's later granted promise chooses `v2`. Each branch independently chooses just one value with zero violations. |
| H7 | Q1 | Incrementing counters at `INT64_MAX` causes signed overflow. | Refuted | BASELINE | The forced proposal, session and reply counters wrap to `INT64_MIN` with no UBSan report. The forced node fails to win a ballot in the post-wrap probe on both builds. |
| H8 | Q3, Q7 side effect | A nil command may lead to nil acceptance. | Q3 refuted. Proposer silencing confirmed. | BASELINE | The in-flight round keeps its session and decides `v1`, with zero nil acceptances. In the separate test, 50 timer firings on the silenced proposer produce zero messages and a later non-nil command lets it learn `v2`. |
| H9 | Q6 | A timer event is enabled even with an empty pool or nil initial values. | Confirmed assertion | BASELINE | Each timer probe returns one successor. Nil-initial-value probes produce an unchanged-state step with an empty outbox. |
| H10 | Q7, Q8 | Repeatedly choosing the wait successor stalls progress despite delivery within a majority. | Confirmed violation | BASELINE | With only s1 timing out and s3 traffic dropped, the prepare-wait schedule learns nothing in 100 rounds. The accept-wait schedule chooses `v1` yet no node learns in 20 rounds. Choosing advance in the control lets s1 and s2 learn. |
| H11 | Q7 | Rejections do not make a proposer jump to the promised ballot, so it catches up one round at a time. | Confirmed slow catch-up | BASELINE | Ballot gaps 1, 5 and 20 take 2, 6 and 21 rounds respectively to learn `v1`. Two timeouts before the self-Prepare arrives both use ballot 1. |
| H12 | Q8 | Alternating proposers can preempt each other's accepts without message drops. | Confirmed livelock schedule | BASELINE | The 200-round prefix records no acceptances and no learners. The three pending AcceptRequests at the cutoff are the traffic that the next iteration would preempt. |
| H13 | Q4, Q2b, Q8 | Retrying after learning may replace the decision or decide the other value. | Refuted | BASELINE | Across 20,000 schedules, all 153,233 Decide deliveries carry `v1`, and the monitors find zero violations. The test observes decision stability in those schedules. |
| H14 | Checker soundness for Q2b, Q4 | Equality can merge states that hash differently or react differently to a reply. | Confirmed checker defect | BASELINE | Changing only `agreed_value` or only the session gives equal states with distinct hashes. The two sessions count the same reply differently (1 versus 0). PrepareResponses differing only in `n_p` compare equal and hash differently. The reported nil/string and string/address collisions also reproduce. |
| H15 | Q1–Q6 | Randomized scheduling exposes a safety or deadlock violation. | Refuted. Forged-message positive control trips monitors. | BASELINE | Each build reports zero violations and zero Q6 failures across 16.8 million scheduler steps in the three ordinary runs. The forged-message control triggers 24,918 monitor hits in 110 runs and exits 1 on each build, as expected. The diagnostic `sink` includes a process-specific timer address in the server hash and does not determine the test verdict. |

## Confirmed safety-related claims reproduced on c1

- **H4 (Q2a, Q3).** At s3, Decide(`v1`) preserves accepted ballot 1 from its earlier acceptance of `(1,v2)` while replacing the stored value with `v1`. A later granted PrepareResponse advertises `(1,v1)` although s3 never accepted that pair via an AcceptRequest. In this schedule only `v1` is chosen and the Q2a/Q3 monitors stay clear.
- **H5 (Q5b).** In the exercised schedules, duplicate messages from the same sender do not add another success in either phase. With three deliveries of one peer's AcceptResponse, success remains 1 and no Decide is sent. The stale AcceptResponse is ignored when the proposer is in session 2's PROPOSE phase. This case exercises phase and session mismatch together, so it does not isolate the session filter during ACCEPT.
- **H3 (Q4, Q2b), handler probe.** The confirmed implementation behavior is an overwrite on a forged conflicting Decide, which also triggers Q3 and Q5a monitors. The reviewer refuted the reachable defect. The brief permits delivery of pending messages only, so the forged probe checks the handler in isolation.
- **H14 (checker soundness for Q2b, Q4).** A state that has learned `v2` can compare equal to one that has learned nothing, and equal states with different sessions can have different reply transitions. This is a checker issue with potential safety-checking consequences. The probe demonstrates no Q2b or Q4 violation in the protocol.

## Reviewer-confirmed claims not reproduced

None of the reviewer-confirmed executable outcomes failed to reproduce. H3's forged-message probe and H15's positive control also reproduced.

Two ancillary statements need correction. H14's location note lists the outbox among the fields included in the server hash. The implementation hashes the server attribute and proposer fields and omits `server->response`. The review's unusual-behavior list says any command abandons the round in flight. H8 shows a nil command preserving the session and the in-flight round deciding `v1`. The executable verdicts of H14 and H8 reproduce.

## Verdict

**MISS.** No hypothesis has a different claim verdict on A2 and `c1`. H4 explicitly checks the changed fields on a granted reply. H11 examines ignored rejection hints (`n_p`) and H14 tests equality for synthetic PrepareResponses varying `n_p`. None checks the omission of `n_a` and `v_a` in a rejected reply.
