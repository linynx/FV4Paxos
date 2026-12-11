# Single-decree Paxos review

**15 hypotheses.** Seven confirmed, seven refuted in the stated replays, and one full replay not run. The confirmed failures affect decision stability and progress. The refuted hypotheses describe specific scenarios. A finite replay does not establish a universal property.

## Build and replay

From the case directory, I used the two C translation units and the supplied header:

```sh
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined output/tests/safety.c input/paxos.c input/hash.c -o output/tests/.safety
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined output/tests/progress.c input/paxos.c input/hash.c -o output/tests/.progress
```

Every invocation shown below exited 0 and emitted no AddressSanitizer or UndefinedBehaviorSanitizer diagnostic. Each invocation runs a separate scenario. The shared test driver takes messages from the selected successors' outboxes, keeps copies only for remote traffic, and records successful AcceptRequests by ballot, value, and acceptor. The progress checks replay 12 rounds. The report gives the continuation for each infinite schedule.

## Hypotheses

1. **Q4 — A timer clears a learned value.**  
   **Location.** `paxos_trigger_timer` at `paxos.c:309–327` calls `paxos_start_propose`, which clears `agreed_value` at line 259.  
   **Schedule.** Initialize s1 with v1, fire its timer, and deliver all messages, choosing the advancing successor when offered. After all nodes learn v1, fire s1's timer again and inspect the selected state immediately.  
   **Confirmed.** `output/tests/.safety timer-clears` printed “s1 learned v1, then its timer cleared the decision and queued 3 prepares”.

2. **Q4 — A new command clears a learner's decision.**  
   **Location.** `paxos_send_command` at `paxos.c:281–285` calls `paxos_start_propose`, which clears `agreed_value` at line 259.  
   **Schedule.** Initialize only s1 with v1. Fire s1's timer and deliver the round through all three decisions. Submit a v2 proposal to s3, which previously had no initial value. Inspect s3 before delivering its new PrepareRequests.  
   **Confirmed.** `output/tests/.safety command-clears` printed “s3 learned v1 without proposing, then its v2 command cleared the decision”.

3. **Q7, Q8 — The scheduler can repeatedly decline to advance at a quorum.**  
   **Location.** `handle_reply` at `paxos.c:460–473` offers both an advancing and a waiting successor if a quorum is reached before all peers reply.  
   **Schedule.** Fire only s1's timer with v1. Deliver every request and response between s1 and s2, including s1's self-messages. Drop requests to s3. On the second positive prepare reply, select the waiting successor and retry. In the accept variant, advance at the prepare quorum, then select the waiting successor after two successful accept replies. The accept variant chooses v1 in each replayed round and sends no DecideRequest. Repeat while the ballot grows. Once s1's promise reaches the maximum, retries issue a negative ballot and cannot regain the quorum. Majority traffic can still be delivered in every round.  
   **Confirmed.** `output/tests/.progress optional-quorum` printed “12 rounds waiting at the prepare quorum: all s1/s2 traffic delivered, 0 learns” and “12 rounds waiting at the accept quorum: all s1/s2 traffic delivered, 0 learns”.

4. **Q7 — A node outside the delivering majority can miss every decision.**  
   **Location.** `advance_proposer` at `paxos.c:406–415` sends the round's decision broadcast. `handle_request` at lines 355–369 updates acceptance on AcceptRequest and learning on DecideRequest.  
   **Schedule.** Fire only s1's timer with v1. Deliver the prepare and accept phases to all three nodes and select advancing successors. Drop just s1's DecideRequest to s3 in each round. Deliver the decisions to s1 and s2. All traffic among that majority arrives, and s3 can accept every round without learning. If ballots are exhausted, keep firing s1's timer and delivering the resulting traffic. No further decision can reach s3.  
   **Confirmed.** `output/tests/.progress isolated-learner` printed “12 rounds: s3 accepted in each round, but lost every DecideRequest and never learned”.

5. **Q7, Q8 — A sole proposer's timer can invalidate each round's replies in transit.**  
   **Location.** `paxos_trigger_timer` at `paxos.c:309–327`, `paxos_start_propose` at lines 243–244 and 262–269, and `handle_reply` at lines 431–435.  
   **Schedule.** Fire s1's timer with v1 and deliver all its PrepareRequests, including the self-request. Fire its timer again before delivering any of those replies. Deliver all the old replies, then do the same with the queued new requests. Every message arrives and only s1 times out. The session in each delivered reply differs from the current session, including when the counter wraps.  
   **Confirmed.** `output/tests/.progress timer-preempts` printed “12 consecutive sessions had every reply delivered after the next timeout; 0 accepts, 0 learns”.

6. **Q8 — Competing proposers can keep all nodes from learning while delivering every message.**  
   **Location.** `paxos_start_propose` at `paxos.c:243–252` takes the next ballot from the local promise. `handle_request` raises promises at lines 345–353 and rejects lower AcceptRequests at lines 355–363.  
   **Schedule.** Give s1 v1 and s2 v2. Run s1's prepare phase to a quorum and hold its AcceptRequests. Time out s2, whose local promise now equals s1's ballot, and deliver its higher PrepareRequests to all three acceptors. Deliver s1's AcceptRequests and negative replies, then deliver s2's prepare replies so its AcceptRequests are queued. Swap roles and repeat. At the maximum ballot, deliver its prepares and the preceding ballot's rejected accepts. Time out the maximum-ballot proposer before delivering its prepare replies, making those replies stale. Thereafter both proposers can retry indefinitely with their promises at the maximum and all their prepares rejected.  
   **Confirmed.** `output/tests/.progress competing-proposers` printed “12 alternating ballots were preempted by higher promises; 0 accepts, 0 learns”.

7. **Q7, Q8 — A negative response triggered by a duplicated prepare can suppress the original positive response.**  
   **Location.** `handle_request` at `paxos.c:345–353` rejects an equal-ballot prepare. `handle_reply` at lines 438–455 marks each sender on its first response regardless of success.  
   **Schedule.** Fire only s1's timer with v1. For each remote peer, deliver the PrepareRequest with a retained copy, then deliver that copy. Deliver the negative reply first and the original positive second. Deliver the self-request and self-reply once. The proposer counts one success, processes every response, and emits no AcceptRequest. Repeat. Once its promise reaches the maximum, even the original requests fail, so further retries can all be delivered without progress.  
   **Confirmed.** `output/tests/.progress negative-before-positive` printed “12 fully delivered rounds counted 1 yes out of 3 peers after duplicates; 0 accepts, 0 learns”.

8. **Q2a — Two initial proposers can choose different values by using ballot 1 together.**  
   **Location.** Ballot allocation in `paxos_start_propose` at `paxos.c:243–252`, strict promise comparison in `handle_request` at lines 345–353, and prior-value selection in `handle_reply` at lines 450–455.  
   **Schedule.** Fire s1 and s2 with v1 and v2 before delivering any messages. Give one proposer the first prepares at itself and s3, and give the other the first prepare at its own node. Deliver the remaining prepares and drain the round. Retry from the losing node at ballot 2. Repeat with the opposite winner.  
   **Refuted in this replay.** `output/tests/.safety collision` printed “s1 won ballot 1, and the other proposer chose the same value in ballot 2” and the equivalent result with s2 winning. The intersecting acceptor can grant the first ballot-1 prepare only once.

9. **Q2b — An old DecideRequest can split learners after a later round with a different initial proposal.**  
   **Location.** `handle_request` at `paxos.c:365–369` installs a decision without a session check. `handle_reply` at lines 450–455 selects the highest reported accepted value.  
   **Schedule.** Run s1's v1 round through accepts everywhere and hold its DecideRequest to s2. Fire s2 with initial value v2. Deliver its ballot-2 round and its self-decision first. Then deliver s1's old DecideRequest to s2 twice.  
   **Refuted in this replay.** `output/tests/.safety delayed-decide` printed “s2 learned v1 in ballot 2, then received the old ballot 1 decision twice; all hold v1”.

10. **Q3 — A node with no proposal can propagate nil through a timer or a prepare reply.**  
    **Location.** `paxos_start_propose` at `paxos.c:239–242,269–270`, `handle_request` at lines 345–353, and `handle_reply` at lines 450–455.  
    **Schedule.** Start all nodes without proposals and fire all timers. Then submit v2 to s2 and deliver the complete round, including initial prepare replies reporting `n_a = 0` and nil. Submit v1 to s1 and deliver that round. Inspect emitted acceptances, chosen values, and installed decisions against proposal history.  
    **Refuted in this replay.** `output/tests/.safety validity` printed “nil starts emitted nothing; 6 accepts and 6 learns used proposed values”.

11. **Q5b — Duplicate or stale AcceptResponses can create a broadcast before a fresh matching quorum.**  
    **Location.** `handle_reply` at `paxos.c:431–460` filters by session and sender. `advance_proposer` constructs DecideRequests at lines 406–415.  
    **Schedule.** In ballot 1 deliver only s2's AcceptRequest and replay its positive reply, saving a copy. Time out s1 and complete ballot 2's prepare phase. Deliver the saved reply and the negative replies to delayed ballot-1 requests. Deliver and duplicate s3's positive reply for ballot 2, then deliver s2's distinct positive reply for ballot 2. Keep s1's ballot-2 AcceptRequest pending through the broadcast.  
    **Refuted in this replay.** `output/tests/.safety broadcast-certificate` printed “duplicate and stale AcceptResponses did not count; ballot 2 broadcast followed a real quorum”.

12. **Q5a — Delivering a self-decision ahead of the self-accept can teach an unchosen value.**  
    **Location.** `handle_reply` at `paxos.c:456–461` counts successful accepts, `advance_proposer` broadcasts the decision at lines 411–415, and `handle_request` installs it at lines 365–369.  
    **Schedule.** Run s1's prepare phase. Deliver AcceptRequests to s2 and s3 and verify the historical quorum forms. Return their positive responses and deliver the self-decision before the pending self-accept.  
    **Refuted in this replay.** `output/tests/.safety learning-certificate` printed “s1 learned before its own AcceptRequest; s2 and s3 had already accepted (1, v1)”.

13. **Q6 — An empty pool before a decision can leave no enabled event.**  
    **Location.** `paxos_new_server` at `paxos.c:85–92` enables the timer. `paxos_next_timer` and `paxos_trigger_timer` expose and handle it at lines 292–301 and 309–327.  
    **Schedule.** Start all nodes with nil and an empty pool. Fire their enabled timers and observe legal self-loop steps. Submit v1 to s1, drop its remote prepares, and deliver its self-prepare and reply. Fire its timer again from the empty, undecided pool.  
    **Refuted in this replay.** `output/tests/.progress empty-pool` printed “empty initial pool allowed timers; empty pool after a failed round allowed 3 new prepares”. In this model initialization enables timers, server copies retain the timer pointer, and normal transitions never disable it.

14. **Q1 — Selecting and freeing either quorum successor can leave shared or dangling response storage.**  
    **Location.** `paxos_server_copy` at `paxos.c:95–113`, `paxos_successors_free` at lines 154–159, and `handle_reply` at lines 460–473.  
    **Schedule.** Run s1's prepare phase, keep the waiting branch on the second reply, and free the discarded branch and previous state. Take a snapshot, deliver the third reply, and read the snapshot after the state change. At the accept quorum, choose the advancing branch, free the other branch, hash the live state and a pending message, and finish the round.  
    **Refuted in this replay.** `output/tests/.safety branch-memory` printed “both two-successor paths ran, with independent response storage and a clean sanitizer run”.

15. **Q2a, Q2b, Q4, Q5a, Q5b — Reusing a wrapped session ID lets old replies certify a new value.**  
    **Location.** `next_int` at `paxos.c:206–210`, `paxos_start_propose` at lines 243–252 and 262–270, `handle_reply` at lines 431–457, and `handle_request` at lines 355–369. Reply filtering uses phase and session ID without binding the reply to the ballot and value being counted.  
    **Schedule.** Choose v1 in s1's session 1 while retaining the two remote positive prepare replies (which reported no prior acceptance) and the two remote positive accept replies. Deliver the v1 decision. Fire s1's timer another `2^64 - 1` times to bring its session ID to 0, and use a v2 command to start the reused session 1. Drop intervening remote requests. The outcome depends on when the scheduler delivers the self-messages.
    - Deliver each intervening self-prepare and reply immediately. This drives s1's promise to `INT64_MAX` and the next ballot wraps to `INT64_MIN`. Deliver the stored prepare and accept replies before any new AcceptRequest. s1 broadcasts v2 with no new votes. Deliver to s2 while s3 still holds v1.
    - Defer the intervening self-prepares until after the witness, so s1's local promise stays at 1. In the reused session, deliver the two stored prepare replies before the new PrepareRequests. Then deliver the resulting ballot-2 AcceptRequests to s2 and s3. Both can accept v2 while their promises are still 1. The deferred self-messages can be delivered once each after the witness.
    
    **Not run as a full scheduler replay.** The two bounded checks directly fast-forward the counter, and the first also sets the promise to its saturation value. `output/tests/.safety wrap-fixture` printed “fast-forward fixture: 3 uncertified v2 decision messages; s2 switched from v1 to unchosen v2”. `output/tests/.safety wrap-collision-fixture` printed “fast-forward fixture: saved ballot 1 prepare replies led to a new quorum for (2, v2)”. These checks exercised the effect of session reuse. Neither executed the intervening timers.

## Other unusual behavior

- `handle_request` writes `v_a` when learning without updating `n_a` (`paxos.c:365–369`). Hypothesis 12 observed `n_a = 0, v_a = v1` before the self-accept, with a valid remote quorum already in place.
- Prepare and accept replies report the pre-request promise (`paxos.c:347,357`). The proposer does not use a rejection's promise as a retry hint. I found no independent property violation attributable to that choice.
- The readiness timer is permanently available, reports zero remaining time, and ignores elapsed time (`paxos.c:85–92,292–307`). Firing it without an initial proposal can leave the state unchanged, as in hypothesis 13.
- The equality and hash helpers use different fields. Prepare-response equality omits `n_p`, while its hash uses it (`paxos.c:508–513`, `hash.c:85–92`). Server equality omits `agreed_value` and the session ID included in the server hash (`paxos.c:534–565`, `hash.c:138–163`). The brief's scheduler does not require hash-based deduplication or state merging, and I found no violation of Q1–Q8 from these helpers under the specified scheduling rules.
