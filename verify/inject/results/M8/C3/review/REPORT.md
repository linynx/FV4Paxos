# Single-decree Paxos review

The stale response flags can block a lone proposer even after all three nodes begin delivering every message. A lone proposer can also continually time out before consuming its replies. Separately, delivery within a majority does not guarantee that the remaining node receives a decision.

**Outcomes:** 10 hypotheses, 6 confirmed, 3 refuted, 1 not run end to end. Outcomes apply to the specific hypotheses and schedules below. The tests use a bounded message pool, duplicate only cross-node messages, and record successful Accept deliveries by voter, ballot, and value. The session rollover replay is the only case that seeds node state.

From the case root, the build completed with exit 0.

```sh
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined output/tests/review.c input/paxos.c input/hash.c -o output/tests/review_test
export ASAN_OPTIONS=hard_rss_limit_mb=900:quarantine_size_mb=16
```

Each command below exited 0 without an AddressSanitizer or UndefinedBehaviorSanitizer diagnostic. Peak child resident memory for the successful build and runs was 46,989,312 bytes.

## Hypotheses

1. **Q7, Q8 — Response flags from a failed round can block every retry.**  
   **Outcome.** `confirmed`.  
   **Location.** `input/paxos.c`, `paxos_start_propose` lines 255–261 resets the counts while preserving the flags. `handle_reply` lines 429–442 skips already-marked senders. The flag reset in `advance_proposer` lines 391–395 requires a phase advance.  
   **Schedule.** Fire s1 with v1 and s2 with v2 at ballot 1. Deliver both self Prepare requests, then s2’s Prepare to s3. Deliver the other Prepare requests. s1 receives its own success and two refusals, marking all three sender flags. Drop only s3’s successful Prepare reply to s2 and deliver s2’s remaining replies. From then on, fire only s1 and deliver every request and reply in each retry before firing again. Every reply to the tested retries succeeds but is ignored. Once all flags are set, no reply can advance the restarted proposer, even if a future ballot stops receiving positive replies.  
   **Check.** `output/tests/review_test stale-bits`  
   `8 solo retries: all 24 Prepare replies OK, none counted, nobody learned`

2. **Q7, Q8 — A lone proposer can preempt itself forever under eventual delivery.**  
   **Outcome.** `confirmed`.  
   **Location.** `input/paxos.c`, `paxos_trigger_timer` lines 300–318 restarts the proposer, `paxos_start_propose` lines 243–259 changes the session, and `handle_reply` lines 422–426 ignores replies from older sessions.  
   **Schedule.** Start s1 with v1 and fire only its timer. Deliver all three Prepare requests for the current session, fire s1 again before delivering any replies from that session, then deliver all three of those replies. Repeat in that order. Every message is delivered, including each self message. Every reply reaches s1 after the session has changed. The schedule still works if the proposal number eventually wraps and requests start failing.  
   **Check.** `output/tests/review_test timer-preemption`  
   `8 solo rounds fully delivered: each timeout made that round's replies stale`

3. **Q7 — Delivery within a majority can leave the third node permanently uninformed.**  
   **Outcome.** `confirmed`.  
   **Location.** `input/paxos.c`, `advance_proposer` lines 397–406 broadcasts Decide once per phase advance, `handle_request` lines 356–360 learns without forwarding or replying, and `paxos_start_propose` lines 240–241 leaves s3’s timer a no-op when s3 has no initial value.  
   **Schedule.** Only s1, which proposes v1, times out. Deliver every message among s1 and s2. Drop every request from s1 to s3, including Decide. After each completed round s1 and s2 know v1 and s3 remains nil. The condition allows the same drops indefinitely even when s1 belongs to the timely majority.  
   **Check.** `output/tests/review_test minority`  
   `8 rounds with s1/s2 fully delivered: they learned v1; s3 stayed nil`

4. **Q8 — Competing proposers can keep invalidating each other’s Accept requests with no drops.**  
   **Outcome.** `confirmed`.  
   **Location.** `input/paxos.c`, `paxos_start_propose` lines 243–248 derives the next ballot from the local promise, `handle_request` lines 341–353 raises promises and enforces them on Accept, and `handle_reply` lines 422–426 discards stale replies.  
   **Schedule.** Let s1 complete Prepare at ballot 1 and hold its Accept requests. Fire s2 and complete Prepare at ballot 2 before delivering s1’s Accept requests, which all fail. Fire s1 at ballot 3 before delivering its failed Accept replies. Deliver those now-stale replies, complete Prepare at ballot 3, and reject s2’s older Accept requests. Alternate. Each held request or reply is delivered one turn later. At ballot INT64_MAX, deliver the higher Prepare requests and the rejected older Accept traffic, then time out the new proposer before consuming the ballot-INT64_MAX Prepare replies. All promises are now at INT64_MAX. Both proposers can keep timing out and delivering messages, since every newly generated Prepare uses INT64_MIN and is rejected.  
   **Check.** `output/tests/review_test competing`  
   `8 alternating preemptions without drops: all 24 older Accept requests rejected`

5. **Q6 — An empty pool and three nodes with no initial value constitute deadlock.**  
   **Outcome.** `refuted`.  
   **Location.** `input/paxos.c`, `paxos_new_server` line 91 installs the timer, `paxos_trigger_timer` lines 300–318 returns a successor, `paxos_start_propose` lines 240–241 emits nothing for nil, and `paxos_send_command` lines 265–276 accepts a proposal.  
   **Schedule.** Initialize all three nodes with no value and an empty pool. Fire each timer twice. Then submit v2 to s2 and deliver the resulting messages. Each no-op timeout is an enabled event under the brief, and the later proposal reaches a decision. The timer stays installed across reachable transitions because they copy the attribute and never disable it.  
   **Check.** `output/tests/review_test nil-timers`  
   `empty pool: six enabled no-op timers; one proposal command then taught all three v2`

6. **Q5a, Q5b — Duplicating a successful reply can manufacture a certificate within one session.**  
   **Outcome.** `refuted`.  
   **Location.** `input/paxos.c`, `handle_reply` lines 429–452 deduplicates by peer before counting votes, `advance_proposer` lines 391–406 resets flags and broadcasts on phase advance, and `handle_request` lines 356–360 learns on receipt of Decide.  
   **Schedule.** Let s1 start v1. Deliver s2’s successful Prepare reply four times before another reply, then deliver s1’s own and s3’s replies. In Accept, deliver the request only to s2 and deliver its successful reply four times. Verify that nothing has been chosen or broadcast. Now deliver s1’s own Accept request and then its reply. Deliver all Decide requests before delivering the Accept to s3. Each broadcast and learning event has a real majority in the recorded acceptance history.  
   **Check.** `output/tests/review_test duplicate-certificate`  
   `four copies of each s2 reply counted once; two actual accepts certified all three Decide requests`  
   `s3 learned before Accept: n_a=0, v_a=v1, agreed_value=v1`

7. **Q2a — Two proposers starting the same ballot with different values can both enter Accept for that ballot using fresh replies.**  
   **Outcome.** `refuted`.  
   **Location.** `input/paxos.c`, `paxos_start_propose` lines 243–248 does not include the proposer identity in the ballot, but `handle_request` lines 336–344 requires a strict promise increase and `handle_reply` lines 435–452 requires two different successful voters.  
   **Schedule.** Start s1 with v1 and s2 with v2 at ballot 1. Deliver their respective self Prepare requests, then give s3 s1’s Prepare first. Deliver the remaining requests and replies. s1 obtains two votes and s2 obtains one. Deliver s1’s Accept and Decide traffic. The strict increase matters because any two Prepare majorities intersect at a peer that can grant a given ballot only once. This argument requires that the replies counted in a round belong to that round.  
   **Check.** `output/tests/review_test same-ballot`  
   `two proposers used ballot 1; only s1 entered Accept and only v1 was chosen`

8. **Q2a, Q2b, Q3, Q4 — A newer round carries forward an accepted value in its Prepare quorum, preserving decisions through later proposals and delayed matching Decides.**  
   **Outcome.** `confirmed` for this schedule.  
   **Location.** `input/paxos.c`, `handle_request` lines 336–353 returns and records accepted values, `handle_reply` lines 441–446 selects the highest accepted ballot seen among successful replies, and `handle_request` lines 356–358 assigns the incoming Decide value.  
   **Schedule.** Start s1 with v1 and finish Prepare at ballot 1. Deliver Accept only to s2. Start s3 with v2 at ballot 2 and count successful Prepare replies from s2 and s3 first. Deliver the held ballot-1 Accept requests after the ballot-2 promises, so those requests fail. Complete ballot 2 and teach all three nodes v1, retaining a copy of s3’s Decide to s1. Submit v2 to s2 at ballot 3, complete the round, and deliver the retained Decide. Every actual acceptance in the check carries a proposed, non-nil value. More generally, outgoing values originate in a non-nil proposal or in an earlier accepted or learned value, since a default nil accepted value has ballot zero and cannot enter the adoption branch.  
   **Check.** `output/tests/review_test adoption-and-stability`  
   `v1 accepted by one at ballot 1, adopted at ballot 2, retained through ballot 3 and a delayed Decide`

9. **Q1 — The original and both quorum successors own separate vote arrays and can be freed independently.**  
   **Outcome.** `confirmed` for this schedule.  
   **Location.** `input/paxos.c`, `paxos_server_copy` lines 95–113 independently allocates vote arrays, `handle_reply` lines 451–464 can return both branches, and `paxos_server_free` / `paxos_successors_free` lines 147–159 release their storage.  
   **Schedule.** Fire s1 and deliver all Prepare requests. Give s1 two successful replies, including its self reply, while holding the third reply. Inspect both successors and the original, choose the waiting successor, free its sibling and the original, then deliver the third reply and finish the round. The test checks that all three allocations differ, branch mutations are isolated, and the selected successor remains usable. It also reads the generated message and both live successors through the hash helpers.  
   **Check.** `output/tests/review_test successor-ownership`  
   `two independent successors; retained the wait branch, freed its sibling, then completed`

10. **Q2a, Q2b, Q4, Q5a, Q5b — A full session rollover permits stale positive replies to certify a different round.**  
   **Outcome.** `not run`.  
    **Location.** `input/paxos.c`, `next_int` lines 206–210 wraps explicitly, `paxos_start_propose` lines 243–248 reuses the wrapped session, `handle_reply` lines 422–426 and 439–449 validate replies by phase, session, and sender with no ballot check, and `handle_request` lines 356–358 overwrites the decision on receipt. `input/paxos.h` lines 60–65 shows the reply and Decide fields.  
    **Schedule.** Have s1 choose and learn v1 at ballot 1, session 1, and retain successful Prepare and Accept reply copies from s2 and s3. Deliver the round’s self messages once, so s1’s promise is 1. Fire s1 another 2^64 − 1 times, dropping those cross-node Prepare requests and deferring all of their self Prepare requests. Its session reaches 0 while its promise stays 1. Submit v2 to s1 to start ballot 2, session 1. Before any fresh request delivery, deliver the two old Prepare replies carrying no prior acceptance and then the two old Accept replies. This schedules Decide(v2) without any Accept of v2. Deliver it to s1 while s2 still knows v1, then deliver the fresh ballot-2 Accept requests to s2 and s3. Those accepts choose v2 after v1. Deferred self messages can be delivered exactly once afterward.  
    **Check.** `output/tests/review_test session-alias-checkpoint` replays the suffix after setting the session to 0 and omitting the deferred retry traffic other than the first self request. The full scheduler prefix was not executed.  
    `seeded replay: 3 uncertified Decide messages; s1 changed v1 to v2 before v2 was chosen`  
    `seeded replay: two later Accept deliveries chose v2 after v1; full counter traversal omitted`

## Other unusual behaviors

- A Decide overwrites `v_a` without changing `n_a` (`input/paxos.c`, `handle_request`, lines 356–360). The duplicate-certificate test gives s3 `v_a=v1` and `n_a=0` after a certified Decide. The adoption condition at line 443 ignores this zero ballot.
- Equal-ballot Prepare retransmissions receive a failure, and reply handling counts the first matching message from a peer even when it indicates failure (`handle_request`, lines 336–344, and `handle_reply`, lines 429–449). Ballots also use a plain integer without a proposer identifier. Hypothesis 7 illustrates why fresh replies from such a collision do not by themselves create two Prepare quorums.
- The scheduler may stay in the current phase after a majority until all peers reply, by selecting the waiting successor (`handle_reply`, lines 451–464). The ownership check exercises that branch. With two replies out of three, selecting the advancing branch already suffices.
- Learning leaves the timer enabled and allows new rounds. A Decide sends no acknowledgment and carries no ballot (`paxos_trigger_timer`, lines 300–318, `handle_request`, lines 356–360, and `input/paxos.h`, lines 64–65). Hypothesis 8 exercises an ordinary later round that preserves the decision.
- Prepare replies can compare equal while hashing differently (`paxos_message_equals`, lines 499–504, and `input/hash.c`, `paxos_message_hash`, lines 85–93). `output/tests/review_test hash-equality` printed `two generated negative Prepare replies compare equal and hash differently (n_p=1 and n_p=2)`. Server equality likewise omits `agreed_value` and the session while server hashing includes them (`paxos_server_equals`, lines 531–543, and `paxos_server_hash`, lines 140–163). Server hashing also includes the timer address (lines 166–174). The specified pool need not use hashing or equality for any scheduler event.
