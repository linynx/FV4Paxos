# Paxos core review

13 hypotheses checked. Nine were confirmed and four were refuted in the stated scenarios. The most immediate progress failures occur with one proposer and reliable delivery. Conflicting choices and conflicting learned values were reproduced after an accelerated session rollover.

## Build and run

Run from the review root. Each test links `input/paxos.c` and `input/hash.c` and includes `input/paxos.h` through the test fixture.

```sh
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined output/tests/safety.c input/paxos.c input/hash.c -o output/tests/safety.bin
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined output/tests/progress.c input/paxos.c input/hash.c -o output/tests/progress.bin
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined output/tests/rollover.c input/paxos.c input/hash.c -o output/tests/rollover.bin
```

All reported runs exited 0 with no AddressSanitizer or UndefinedBehaviorSanitizer diagnostics. The final timing pass reported a maximum resident size of 45,072 KB for builds and 17,920 KB for tests. The longest build took 1.45 seconds and the longest test took 0.06 seconds. Tests use addresses and values with static storage. They deliver messages produced by the code, record each successful AcceptRequest by ballot, value and recipient, and count distinct recipients when checking whether a value was chosen. The rollover tests accelerate the timer-only prefix described below. The progress tests run finite prefixes and give the scheduler rules that extend them indefinitely.

## Hypotheses

1. **Q1. The two successors at a quorum share response storage that the scheduler can free too early.**  
   `paxos.c`, `paxos_server_copy` lines 95–113, `advance_proposer` lines 377–385, and `handle_reply` lines 441–454. Start s1 with v1, deliver its prepares to all three nodes, and deliver replies from s1 and s2. Check the two successors and the original node, keep the stay successor, and free the original and the advance successor. Deliver s3's reply and drain the network.  
   **Refuted.** `output/tests/safety.bin ownership` printed “Two independent successors; stayed at 2/3, then advanced and learned v1.”

2. **Q2a. Concurrent fresh proposers can both obtain a prepare quorum at the same ballot.**  
   `paxos.c`, `paxos_start_propose` lines 219–235, `handle_request` lines 326–335, and `handle_reply` lines 425–442. Fire s1 with v1 and s2 with v2 before either self-prepare is delivered. Both issue ballot 1. Deliver each self-prepare first and deliver s1's prepare to s3 before s2's. Deliver the remaining prepares and their replies, then drain the Accept and Decide traffic. Each acceptor grants at most one successful prepare at ballot 1, so the two required quorums would have to share a success that cannot occur. This reasoning assumes replies belong to the attempts being counted.  
   **Refuted.** `output/tests/safety.bin same-ballot` printed “Ballot 1: s1 had a prepare quorum; s2 had one success; only v1 was chosen.”

3. **Q3. An initially empty cluster accepts and learns proposed, non-nil values when bootstrapped by a command and retried by another proposer.**  
   `paxos.c`, `paxos_start_propose` lines 219–225 and 249–251, `paxos_send_command` lines 255–266, `handle_reply` lines 431–435, and `handle_request` lines 336–349. Start all three nodes without an initial value and fire s1's timer. Submit v1 at s1 and deliver a prepare quorum. Drop the AcceptRequest to s3, then drain delivery so s1 and s2 choose v1 and s3 learns it. Submit v2 at s3 and drain the second round. Every recorded acceptance carries v1. Values enter a round through a non-nil initial proposal or a previously recorded value. Decide copies a proposer value, and overwriting an acceptor's value through Decide likewise preserves that origin.  
   **Confirmed.** `output/tests/safety.bin validity` printed “No traffic before a command; v1 was accepted and learned; ballot 2 adopted v1.”

4. **Q5a, Q5b. Duplicate positive AcceptResponses from one acceptor can produce a false certificate within one session.**  
   `paxos.c`, `handle_reply` lines 419–442 and `advance_proposer` lines 387–396. Advance s1 to Accept at ballot 1 and deliver its AcceptRequest only to s2. Deliver s2's positive response three times using two allowed duplications. Then deliver the self AcceptRequest and its response. Check the recorded distinct acceptances and deliver Decide to s3.  
   **Refuted.** `output/tests/safety.bin certificate` printed “Three deliveries from s2 counted once; Decide followed a second distinct acceptance.”

5. **Q6. An empty network and three nodes without initial values can leave an undecided state with no enabled event.**  
   `paxos.c`, `paxos_new_server` lines 85–92, `paxos_next_timer` lines 273–281, and `paxos_trigger_timer` lines 290–308. Start all three nodes without a value and with no messages. Fire each timer in turn. Each returns one successor and leaves the network empty. All three timers are initialized and are carried forward by the server copies. The brief counts firing one as an enabled event.  
   **Refuted.** `output/tests/progress.bin idle` printed “All three timers were enabled in an undecided state with an empty network.”

6. **Q7. Delivering a rejection ahead of the original success can starve a lone proposer despite full delivery.**  
   `paxos.c`, `handle_request` lines 326–335 and `handle_reply` lines 425–435. Fire s1 with v1 and deliver its self-prepare and reply. Deliver the prepare to each remote acceptor while keeping a copy. The first delivery succeeds and the second rejects at the now-equal promise. For each remote, deliver its rejection first and its original success second. The first reply sets the sender's response bit. Both later successes are ignored, leaving one success and an empty pool. Repeat with only s1 timing out.  
   **Confirmed.** `output/tests/progress.bin rejection-first` printed “Four fully delivered rounds; first replies left s1 at 1/3 with no Accept.”

7. **Q7. A lone proposer can abandon every attempt even with full delivery and no duplication.**  
   `paxos.c`, `paxos_trigger_timer` lines 290–308, `paxos_start_propose` lines 243–251, and `handle_reply` lines 411–417. Deliver s1's three PrepareRequests and let the replies queue. Fire s1's timer again, replacing its active session, then deliver every queued reply. Deliver the new session's requests and repeat. Each reply arrives one session late, including across the signed boundary, and no session obtains any counted reply.  
   **Confirmed.** `output/tests/progress.bin early-retry` printed “Four rounds superseded; all their replies were delivered; round 5 is queued.”

8. **Q7. The stay successor can prevent progress at a quorum while all traffic in the majority is delivered.**  
   `paxos.c`, `handle_reply` lines 441–454. Fire only s1. Deliver the self request and reply and all s1–s2 traffic. Drop the request to s3 and choose the stay successor on s2's success, the second response in a three-node cluster. With an empty pool, fire s1 again. This works at Prepare. In a second run, advance at the Prepare quorum, also drop the AcceptRequest to s3, and choose stay at the Accept quorum. Each ballot in the second run chooses v1, but no DecideRequest is emitted.  
   **Confirmed.** `output/tests/progress.bin wait-for-third` printed “Four 2/3 prepare quorums; the stay successor emitted no Accept.” and “Four 2/3 accept quorums; the stay successor emitted no Decide.”

9. **Q7. Delivery within a majority can leave a node permanently without a decision under the stated all-node guarantee.**  
   `paxos.c`, `advance_proposer` lines 387–396, `broadcast` lines 211–214, and `handle_request` lines 346–350. Fire only s1, advance whenever possible, and deliver all traffic between s1 and s2 and their self traffic. Drop every cross-node message to or from s3, including DecideRequests. The majority can learn v1 while s3 waits forever. The delivery premise allows this isolation.  
   **Confirmed.** `output/tests/progress.bin majority-only` printed “Four chosen rounds with reliable s1/s2 traffic; s3 never learned.”

10. **Q8. Competing proposers can retry indefinitely despite delivery of every message.**  
    `paxos.c`, `paxos_start_propose` lines 219–235, `handle_request` lines 326–335, and `handle_reply` lines 429–442. Give s1 and s3 v1 and s2 v2. In each round, fire all three timers, deliver all three self-prepares before cross-node prepares, then deliver all remaining traffic. Each node first promises the same ballot to itself. Each proposer gets one success and all nodes finish with the same promise. Repeat.  
    **Confirmed.** `output/tests/progress.bin competition` printed “Four competing rounds; each proposer got only its own promise; nothing learned.”

11. **Q2a. Reusing a session lets old PrepareResponses authorize a conflicting choice.**  
    `paxos.c`, `next_int` lines 188–192, `paxos_start_propose` lines 225–235 and 243–251, `handle_reply` lines 411–442, and `handle_request` lines 336–344. Use the rollover schedule below, dropping the retained old AcceptResponses. After s1 enters Accept at ballot 2 for v2, deliver its new AcceptRequests to s2 and s3. Both accept ballot 2, and the acceptance ledger still records v1 chosen at ballot 1.  
    **Confirmed with the accelerated prefix.** `output/tests/rollover.bin choices` printed “Accelerated rollover: genuine acceptances chose (1, v1) and (2, v2).”

12. **Q5a, Q5b. Old AcceptResponses can trigger a Decide broadcast and learning without a matching choice.**  
    `paxos.c`, `handle_reply` lines 411–417 and 437–442, `advance_proposer` lines 387–396, and `handle_request` lines 346–350. Use the rollover schedule below, retaining the old AcceptResponses. After s1 enters Accept at ballot 2, leave its new AcceptRequests pending. Deliver the two retained successes from ballot 1, then deliver the resulting self DecideRequest. The reply handler matches Phase and session and counts the successes with no check for the ballot or value they acknowledge. The ledger has only ballot-1 acceptances for v1 when s1 broadcasts and learns v2.  
    **Confirmed with the accelerated prefix.** `output/tests/rollover.bin false-certificate` printed “Accelerated rollover: broadcast Decide(v2) at ballot 2 with no ballot-2 acceptances.” and “s1 changed its learned value from v1 to v2 while s3 still held v1.”

13. **Q2b, Q4. Conflicting DecideRequests generated after session reuse can split learners and overwrite a decision.**  
    `paxos.c`, `handle_request` lines 346–350, `handle_reply` lines 411–417 and 437–442, and `advance_proposer` lines 387–396. Let all three nodes learn v1 from the first round of the rollover schedule. Follow hypothesis 12 and deliver the new DecideRequest to s1 while leaving the one for s3 pending. Inspect s1's previous and current decisions and s3's current decision.  
    **Confirmed with the accelerated prefix.** `output/tests/rollover.bin false-certificate` printed “s1 changed its learned value from v1 to v2 while s3 still held v1.”

## Schedule extensions

- In hypotheses 6–8 and 10, the positive-ballot pattern can repeat through `INT64_MAX`. Each participating proposer's acceptor has then promised `INT64_MAX`. Subsequent timer starts calculate `INT64_MIN` from that promise, and the participating acceptors continue to reject. The scheduler can deliver every remaining message within the stated reliable set. Each round drains its own replies or, for hypothesis 7, delivers them one session late. No retained reply is required for these infinite schedules. Hypothesis 9 can continue dropping s3's incoming messages regardless of the ballot or the majority's decisions.
- For hypotheses 11–13, start s1 with v1. In ballot 1, session 1, deliver all PrepareRequests before any AcceptRequests. Deliver positive PrepareResponses from s2 and s3 while retaining a copy of each, and then deliver the self response. Deliver all AcceptRequests. Deliver the two remote positive AcceptResponses while retaining a copy of each, then deliver the self response and all three DecideRequests. Every node now has `n_p = 1` and has learned v1. The retained PrepareResponses have `n_a = 0` and nil `v_a`.
- Fire s1's timer another `2^64 - 1` times before submitting v2. Each retry sends a ballot-2 PrepareRequest to each node. Drop the remote messages and defer each self-prepare until after the witness, keeping s1's promise at 1. Each retry resets the same phase, value and counters and increments the session. At the end the session is 0. Submit v2 at s1, so the new attempt uses ballot 2 and session 1. Deliver the retained remote PrepareResponses to send AcceptRequest(2, v2). The retained AcceptResponses, when used, are also tagged session 1.
- The rollover test executes the initial round, a retry at session 2, the timer transition from `INT64_MAX` to `INT64_MIN`, the timer transition from −1 to 0, the v2 command, and the selected suffix. It assigns just `proposer.session_id` at two checkpoints to skip the timer repetitions. The omitted self-prepares have no effect on the witness because the schedule delays all of them until afterward. They can be delivered exactly once in an extension. The full `2^64`-start history was **not run**.

## Other observed behaviours

- Proposal numbers come from the local acceptor's promise and can collide across proposers. With current-session replies, strict prepare promises preserved exclusivity in hypothesis 2. `paxos.c`, `paxos_start_propose` line 225 and `handle_request` lines 331–334.
- Decide writes `v_a` without updating `n_a` or `n_p`. Hypothesis 3 reaches s3 with `v_a = v1` and `n_a = 0` before s3 next proposes. No violation was observed from that update alone. `paxos.c`, `handle_request` lines 346–350.
- The proposer ignores the promise numbers carried in rejection replies. The acceptor also places its pre-update promise in positive replies. No separate Q-property violation was established for those fields. `paxos.c`, `handle_request` lines 326–344 and `handle_reply` lines 429–442.
- PrepareResponse equality omits `n_p`, while its hash includes that field. Server equality omits `agreed_value` and `session_id`, while its hash includes both. Server hashes include the timer address. The scheduler in the brief does not require hash-based message or state identity. `paxos.c`, `paxos_message_equals` lines 489–494 and `paxos_server_equals` lines 521–545. `hash.c`, `paxos_message_hash` lines 85–92 and `paxos_server_hash` lines 138–172.
- Timers stay enabled after learning and can start another proposal. DecideRequest produces no DecideResponse, and the message handler ignores DecideResponse. The majority-only check exercised post-decision retries. `paxos.c`, `paxos_trigger_timer` lines 290–308, `handle_request` lines 346–350, and `paxos_message_handler` lines 472–474.
