# Paxos code review

**13 hypotheses. 9 confirmed, 4 refuted, 0 not run.**

The checks in `output/tests/review_checks.c` run independently by name. The scheduler delivers only messages emitted by the implementation, chooses one successor per step, and drains untouched messages after each finite witness. It records historical acceptances by successful AcceptRequest, ballot, value, and distinct recipient. This keeps a learner's stored value separate from evidence that a majority accepted it.

The commands were run from the case directory. The initial `/usr/bin/time -l` wrapper reported `sysctl kern.clockrate: Operation not permitted`. The shell-timed build and all 13 checks below exited 0 with no ASan or UBSan diagnostics. The build took 0.18 s and its reported peak RSS was 45,168 KB. The largest test peak was 18,288 KB. The liveness checks ran eight rounds each and the report gives the continuation argument for each schedule.

```sh
ulimit -t 120
export TMPDIR="$PWD/output/tests"
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined output/tests/review_checks.c input/paxos.c input/hash.c -o output/tests/review_checks
export ASAN_OPTIONS=hard_rss_limit_mb=900
```

In the scenarios below, preparing through a pair means delivering the ProposeRequest to each member and both successful ProposeResponses back to the proposer. Accepting through a pair means delivering the AcceptRequests to those members and both successful AcceptResponses back. At a quorum, take the advancing successor unless the scenario says to wait. Park all other messages until the specified observation or a later step that uses them. The proposer is `s1` unless specified. In the single-proposer traces, the session and ballot numbers are equal.

## Hypotheses

1. **Q5b · A proposer can broadcast Decide using only older AcceptResponses.**  
   **Location.** `paxos.c`, `handle_reply` lines 430–435, 455–460 and `advance_proposer` lines 405–414.  
   **Scenario.** Start `s1` with v1. Fire its timer and prepare ballot 1 through `s1,s2`. Deliver ballot-1 AcceptRequests to both, parking both yes replies. Fire `s1`'s timer again and prepare ballot 2 through the same pair. Deliver both parked ballot-1 replies before delivering any ballot-2 AcceptRequest. `s1` enters Decide and emits three ballot-2 DecideRequests.  
   **Check.** `output/tests/review_checks stale_certificate`  
   **Outcome.** **confirmed**. `Q5b: Decide(v1) at ballot 2 with zero ballot-2 accepts; both yes replies were from session 1`.

2. **Q5a · A node can learn a value that has never been chosen.**  
   **Location.** `paxos.c`, `handle_reply` lines 430–435 and 455–460, `handle_request` lines 364–368.  
   **Scenario.** Start `s1` with v1, fire its timer, and prepare ballot 1 through `s1,s2`. Deliver the AcceptRequest only to `s2` and park its yes reply. Submit v2 to `s1`, then prepare ballot 2 through `s1,s3` and deliver the AcceptRequest only to `s3`. Deliver `s2`'s ballot-1 yes and `s3`'s ballot-2 yes to `s1`. It broadcasts Decide(v2). Deliver the ballot-2 DecideRequest to `s3` and observe its learned value immediately.  
   **Check.** `output/tests/review_checks learning_certificate`  
   **Outcome.** **confirmed**. `Q5a: s3 learned v2 with only s3 having accepted (2,v2) and no v2 quorum at any ballot`.

3. **Q2a · A delayed Decide can alter the accepted value reported at a ballot and lead to a second chosen value.**  
   **Location.** `paxos.c`, `handle_request` lines 346–360 and 364–367, `handle_reply` lines 449–454.  
   **Scenario.**
   - Run hypothesis 2 through the ballot-2 Decide(v2) broadcast and park all three DecideRequests.
   - Fire `s1`'s timer. Prepare ballot 3 through `s1,s2`. `s2` reports its ballot-1 acceptance of v1, so `s1` adopts v1. Accept through `s1,s2`, choosing v1 at ballot 3. Keep the ballot-3 DecideRequests parked.
   - Deliver the parked ballot-2 self Decide(v2) to `s1`. Its `n_a` stays at 3 and its `v_a` becomes v2.
   - Submit v1 to `s1`. Prepare ballot 4 through `s1,s3`. `s1` reports `(n_a=3,v_a=v2)`, so the proposer selects v2 over its new application proposal. Accept through `s1,s3`, choosing v2 at ballot 4.
   
   **Check.** `output/tests/review_checks conflicting_choices`  
   **Outcome.** **confirmed**. `Q2a: {s1,s2} accepted (3,v1); late Decide(v2) changed s1's v_a at n_a=3; {s1,s3} accepted (4,v2)`.

4. **Q2b · Two nodes can hold different learned values.**  
   **Location.** `paxos.c`, `handle_request` lines 364–368 and `handle_reply` lines 430–435 and 455–460.  
   **Scenario.** Run the first two steps of hypothesis 3, leaving Decide(v2) from ballot 2 and Decide(v1) from ballot 3 in the pool. Deliver the ballot-3 DecideRequest to `s2` and the ballot-2 DecideRequest to `s3`. Inspect both learned values at that point.  
   **Check.** `output/tests/review_checks conflicting_learns`  
   **Outcome.** **confirmed**. `Q2b: s2 learned v1 from session 3 while s3 learned v2 from session 2`.

5. **Q4 · A delayed Decide can replace a learned value.**  
   **Location.** `paxos.c`, `handle_request` lines 364–368.  
   **Scenario.** Run the first two steps of hypothesis 3. At `s2`, deliver the ballot-3 Decide(v1), check that it learned v1, then deliver the ballot-2 Decide(v2) to the same node.  
   **Check.** `output/tests/review_checks changed_decision`  
   **Outcome.** **confirmed**. `Q4: s2 learned v1 from session 3, then changed to v2 after the late session-2 decision`.

6. **Q7 · A single proposer can retry forever even when every message is delivered.**  
   **Location.** `paxos.c`, `paxos_trigger_timer` lines 308–326, `paxos_start_propose` lines 243–269, `handle_reply` lines 430–435.  
   **Scenario.** Only `s1` has a proposal or fires its timer. In each round, deliver its three ProposeRequests and park the replies. Fire the next timer, then deliver all three parked replies. The proposer has advanced its session, so none count. Repeat with the next three requests. Each iteration delivers all requests and replies from the previous session and emits no AcceptRequest. The same schedule works across the wrap in `next_int` at lines 206–210 because consecutive sessions still differ. Once promises reach `INT64_MAX`, the wrapped ballot also fails every prepare.  
   **Check.** `output/tests/review_checks retry_before_replies`  
   **Outcome.** **confirmed**. `Q7: 8 rounds of fully delivered prepares and replies, all replies obsolete on arrival, zero AcceptRequests`.

7. **Q7 · Delivering duplicate prepares can prevent progress even when each round drains before the next timer.**  
   **Location.** `paxos.c`, `handle_request` lines 344–352 and `handle_reply` lines 437–454 and 459–470.  
   **Scenario.** Only `s1` proposes and times out. Deliver its self prepare and self yes once. At each remote node, deliver a prepare while keeping a copy, then deliver the copy. The first delivery raises the promise and produces a yes. The second produces a no because the request now equals the promise. Deliver each remote no before the corresponding yes. The no consumes that sender's response slot, so the round drains with only the self yes. Repeat with increasing ballots. At `INT64_MAX` the next ballot wraps to `INT64_MIN` and all prepares are rejected, so fully delivered retries can continue without learning.  
   **Check.** `output/tests/review_checks duplicate_prepare`  
   **Outcome.** **confirmed**. `Q7: 8 drained rounds; duplicated remote prepares made each sender's no arrive before its yes; zero AcceptRequests`.

8. **Q7 · Delivering every message within a majority can leave the third node unaware of a decision forever.**  
   **Location.** `paxos.c`, `advance_proposer` lines 410–414 and `handle_request` lines 364–368.  
   **Scenario.** Only `s1` proposes and times out. In each round, prepare and accept through `s1,s2`. Deliver their DecideRequests and drop every message crossing to or from `s3`. The majority learns and all of its messages are delivered. Continue the same delivery and drop policy indefinitely. `s3` never receives a DecideRequest, including after ballot wrap. The stated network premise permits that isolation.  
   **Check.** `output/tests/review_checks isolated_learner`  
   **Outcome.** **confirmed**. `Q7: 8 certified rounds with all majority traffic delivered; s1 and s2 learned v1, s3 remained nil`.

9. **Q8 · Three competing proposers can tie on every fresh ballot and livelock.**  
   **Location.** `paxos.c`, `paxos_start_propose` line 243, `handle_request` lines 344–352 and `handle_reply` line 459.  
   **Scenario.** Start `s1,s2,s3` with proposals v1, v2, v1. Fire all three timers before delivering any requests. All three use ballot 1. Deliver each proposer’s self prepare before any remote prepares. Every node grants its own prepare and rejects the two equal-ballot remote prepares. Deliver all replies. Each proposer has one yes, below the threshold of two. At the next round the promises are still equal, so repeat. After `INT64_MAX`, all three wrap and every prepare is rejected. Both phases of the schedule allow all messages to be delivered without any node learning.  
   **Check.** `output/tests/review_checks competing_proposers`  
   **Outcome.** **confirmed**. `Q8: 8 fully delivered rounds with all three proposers tied, one yes each, zero AcceptRequests and learners`.

10. **Q5b · A duplicated yes from one acceptor can count as two votes in one phase.**  
    **Location.** `paxos.c`, `server_index` lines 382–390 and `handle_reply` lines 437–448 and 455–460.  
    **Scenario.** Start `s1` with v1 and prepare ballot 1 through `s1,s2`. Deliver the AcceptRequest to `s2` and duplicate its yes back to `s1`. Before delivering any other AcceptRequest, inspect the success count and outbox. Then deliver the self AcceptRequest and its yes.  
    **Check.** `output/tests/review_checks duplicate_vote`  
    **Outcome.** **refuted**. `Q5b: two deliveries of s2's identical yes counted once; s1's distinct yes triggered a certified Decide`.

11. **Q1 · Destroying a discarded successor or its parent can invalidate a retained successor's response storage.**  
    **Location.** `paxos.c`, `paxos_server_copy` lines 95–113, `paxos_successors_free` lines 147–159, `paxos_server_attribute` lines 172–192, `handle_reply` lines 459–471.  
    **Scenario.** Start `s1` with v1 and deliver its prepares to all nodes. Deliver its self yes and take an attribute snapshot. Deliver `s2`'s positive reply while keeping a duplicate. Choose the waiting successor at the first fork. Free the parent and discarded successor, then read the retained response bits and independent snapshot. Deliver the duplicate and `s3`'s yes, entering Accept. Deliver accepts and replies through `s1,s2`, choose the advancing successor at the second fork, free the discarded storage, and hash and use the surviving server.  
    **Check.** `output/tests/review_checks ownership`  
    **Outcome.** **refuted** in this trace. `Q1: exercised both fork selections, destroyed parents and siblings, read retained snapshots and hashed the survivor (hash nonzero=1)`. ASan and UBSan emitted no diagnostics. This check covers the exercised ownership paths.

12. **Q3 · Nil or an unproposed value can escape through the empty-start and value-adoption paths.**  
    **Location.** `paxos.c`, `paxos_start_propose` lines 237–242 and 267–269, `paxos_send_command` lines 280–284, `handle_reply` lines 449–454, `advance_proposer` lines 405–413, `handle_request` lines 354–366.  
    **Scenario.** Start all three nodes without values and fire `s2`'s timer. Submit only v2 to `s1` and complete a round through `s1,s2`, then deliver the remaining traffic. Submit v1 to `s1` and complete ballot 2 through the same pair. The check tests every successful acceptance and learn against proposals submitted so far and verifies that ballot 2 carries forward v2.  
    **Check.** `output/tests/review_checks validity`  
    **Outcome.** **refuted** in this trace. `Q3: no proposal produced no traffic; proposed v2 was accepted and learned by all and carried into ballot 2 after proposing v1`.

13. **Q6 · An undecided state with an empty pool and no application proposal can have no enabled event.**  
    **Location.** `paxos.c`, `paxos_new_server` lines 85–92, `paxos_next_timer` and `paxos_timer_remaining_time` lines 291–300, `paxos_trigger_timer` lines 308–326.  
    **Scenario.** Initialize all nodes with no proposed value and an empty pool. Fire each node's timer with no messages in the pool. Each timer returns a successor, remains enabled, and emits no traffic. The constructor enables the timer, and the scheduler-driven handlers copy or preserve the timer pointer, so reachable states retain this enabled event.  
    **Check.** `output/tests/review_checks empty_pool`  
    **Outcome.** **refuted**. `Q6: empty pool and no learned value, yet all three timers fired and remained enabled`.

## Other unusual behaviours

- A proposer may wait after it has a majority. The handler returns both advancing and waiting successors until all peers have replied. Once the final reply is counted, it returns only the advancing successor if a majority succeeded. The ownership check exercised both choices. The optional wait by itself yielded no additional property violation. `paxos.c`, `handle_reply` lines 459–471.
- Both kinds of reply report the promise from before the request was processed. The proposer ignores those reported `n_p` values and derives the next ballot from its local promise. Equal ballots already contribute to the Q8 schedule, and the reported `n_p` fields produced no separate violation in the checked traces. `paxos.c`, `paxos_start_propose` lines 243–244, `handle_request` lines 344–361 and `handle_reply` lines 447–457.
- Timeouts remain enabled after learning. The isolated-learner check exercised post-decision retries in which the majority kept learning v1. `paxos.c`, `paxos_trigger_timer` lines 308–326 and `handle_request` lines 364–368.
- Equality and hashing use different fields. Prepare-response equality omits `n_p` while its hash includes it. Server equality omits `agreed_value` and the session ID while the server hash includes both. The server hash also includes the timer pointer's printed address. The brief's scheduler has no hash-based pruning or equality-based deduplication step, so these differences did not establish a property violation. `paxos.c`, `paxos_message_equals` lines 507–512 and `paxos_server_equals` lines 533–564. `hash.c`, `paxos_message_hash` lines 85–93 and `paxos_server_hash` lines 134–173.
