# Single-decree Paxos review

14 hypotheses. **10 confirmed, 4 refuted, 0 not run.** The reproduced protocol failures concern agreement, decision stability, decision certificates, and liveness.

## Build and test scope

From the case directory, both builds and all 14 commands below exited 0. ASan and UBSan emitted no diagnostics. The largest recorded child peak RSS was 45,760,512 bytes. Each build took under 0.17 seconds, and each check took under 0.07 seconds.

```sh
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined output/tests/safety.c input/paxos.c input/hash.c -o output/tests/safety
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined output/tests/progress.c input/paxos.c input/hash.c -o output/tests/progress
```

The tests use an explicit pending-message pool, take the first returned successor, and record each successful AcceptRequest by acceptor, ballot, and value. Three checks seed only the integer state of demonstrated retry patterns to reach boundaries that would take more than 10 quintillion events. The report identifies those checks and gives the skipped schedules. The liveness checks execute six repetitions, with the infinite continuation described separately. Outcomes apply to the checks as scoped below.

## Hypotheses

1. **Q1 — Draining messages and replacing a node preserve the ownership of its copies and snapshots. Confirmed.**

   **Location.** `paxos.c`, `paxos_server_copy` lines 95–113, `paxos_handler_response` lines 116–120, `paxos_server_free` lines 147–151, `paxos_server_attribute` lines 172–192, and the stale-response path in `handle_reply` lines 425–435.

   **Schedule.** Fire s1, deliver its Prepare to s2, then fire s1 again before delivering s2's reply. Deliver the old reply to the new session. Copy and snapshot s1, then deliver the current round's self Prepare and reply, changing its live response bits. Drain the remaining messages and free the live nodes. Read and free the saved copy and snapshot. The harness frees each outbox after queueing its messages and frees the previous live node on replacement.

   **Check.** `output/tests/safety ownership`

   > Drained messages survived replacement; copy and snapshot survived source free.

2. **Q1 — The ballot and session counters wrap at the signed boundary without C signed overflow. Confirmed.**

   **Location.** `paxos.c`, `next_int` lines 206–209 and `paxos_start_propose` lines 243–244.

   **Schedule.** Start s1 with v1. For each round, fire s1, drop its two remote Prepares, and deliver its self Prepare and reply. Each completed round advances s1's promise, proposer ballot, and session by one while below the limit. The test executes one iteration, seeds those three counters to the reachable `INT64_MAX - 1` state, and executes the next two iterations. The wrapped negative ballot is rejected and the promise stays at `INT64_MAX`.

   **Check.** `output/tests/safety integer`

   > Ballot and session moved from 9223372036854775807 to -9223372036854775808; local promise stayed at MAX.

3. **Q2a — Two contenders at the same ballot can both enter Accept before any session ID reuse. Refuted.**

   **Location.** `paxos.c`, `paxos_start_propose` line 243, `handle_request` lines 344–352, and `handle_reply` lines 437–469.

   **Schedule.** Fire s1 with v1 and s2 with v2 before delivering either broadcast. Both start at ballot 1. Deliver s1's Prepares to all three acceptors, then s2's, then all the replies. Finish s1's Accept and Decide. Each acceptor can issue at most one positive Prepare reply at ballot 1 because it raises its promise and requires a strictly higher ballot for another positive reply. With fresh sessions, all three positive replies must belong to the same contender for either to advance.

   **Check.** `output/tests/safety collision`

   > At ballot 1, s1 obtained 3 promises and s2 obtained 0; only v1 was chosen.

4. **Q2a, Q2b, Q4 — Session ID reuse lets stale Prepare replies cause a second choice and overwrite a decision. Confirmed.**

   **Location.** `paxos.c`, `next_int` lines 206–209, `paxos_start_propose` lines 243–244 and 261–269, `handle_reply` lines 430–454 and 459–469, and the unconditional write in `handle_request` lines 364–368. The reply includes `n_p` and `n_a`, but the handler does not match it to the requested ballot.

   **Schedule.** Fire s1 with v2 at ballot 1, session 1, deliver all three Prepares, and hold their positive replies with `n_a = 0`, including the undelivered self reply. Run s2's ballot 2 with v1 through unanimous Accept and deliver its Decide to all nodes. Retry s1 until its session returns to 1, using the schedule below. Hold the new Prepare requests and deliver the three old replies. They advance s1 to Accept at the new ballot with v2. Deliver all new Accepts and replies. Deliver Decide(v2) to s1 and s3 and drop its copy to s2. Finally deliver the postponed new Prepares and their replies. The acceptance history records both choices, s1 changes from v1 to v2, and s2 still holds v1.

   **Check.** `output/tests/safety stale-prepare` uses the accelerated retry schedule below.

   > Chosen (2, v1) and (2305843009213693956, v2); s1 changed v1 to v2 while s2 kept v1.

5. **Q3 — Nil initial values or adoption during a retry can introduce a nil or unproposed application value. Refuted for the tested scenario.**

   **Location.** `paxos.c`, `paxos_start_propose` lines 237–242 and 269, `paxos_send_command` lines 280–284, `handle_reply` lines 449–454, `advance_proposer` lines 405–412, and `handle_request` lines 354–368.

   **Schedule.** Start s2 and s3 without values, and fire both timers. Neither sends a Prepare. Then run s1's v1 through Accept and Decide at ballot 1. Submit v2 to s2, let it gather all three Prepare replies at ballot 2, and deliver its Accept and Decide broadcasts. The test checks the actual accepts and final learned values. Starting a round requires a non-nil initial value, and an adopted value with a positive `n_a` comes from a prior Accept or a value copied into the acceptor by a Decide.

   **Check.** `output/tests/safety validity`

   > Nil starters sent no proposals; both ballots accepted and taught only proposed v1.

6. **Q5a, Q5b — Three Accept replies from different ballots can certify a broadcast and cause learning without any choice after session ID reuse. Confirmed.**

   **Location.** `paxos.h`, `PaxosMessage` line 63. `paxos.c`, `handle_request` lines 354–368, `handle_reply` lines 430–448 and 455–469, and `advance_proposer` lines 405–414. Accept replies carry the pre-accept promise and a session ID, and the handler counts positive replies by sender and session without correlating them with an Accept ballot.

   **Schedule.** Start s1 with v1 and deliver all Prepare messages and replies at ballot 1, session 1. Let only s2 accept, retain its positive reply, and drop the Accept to s3. Delay the self Accept until the first retry batch has raised s1's promise, then deliver it and its rejection. Reuse session 1 as below. At the second ballot, run Prepare with fresh replies, let only s3 accept, retain its positive reply, and drop the Accept to s2. Again deliver the self Accept after a higher promise and reuse session 1. At the third ballot, run fresh Prepare, let only s1 accept, and drop both remote Accepts. Deliver s1's current positive Accept reply and the two retained remote replies. Deliver the resulting Decide to all three nodes. Each ballot has exactly one accept in the event history.

   **Check.** `output/tests/safety stale-accept` uses the accelerated retry schedule twice.

   > Ballots 1, 2305843009213693955, 4611686018427387909 each had one accept; s1 broadcast Decide and all learned unchosen v1.

7. **Q5b — A duplicated positive reply can manufacture a certificate in a fresh session. Refuted.**

   **Location.** `paxos.c`, `handle_reply` lines 437–459 and `advance_proposer` lines 399–403.

   **Schedule.** Fire s1, deliver its Prepare to s2, then deliver s2's positive reply twice by retaining the remote message on its first delivery. Let s1 and s3 reply so s1 enters Accept. Deliver the Accept to s2 and apply the same duplication to its Accept reply. Observe the counts before delivering any other Accept. Each duplicate is ignored because s2's response bit for the current phase is already set.

   **Check.** `output/tests/safety duplicate`

   > s2's duplicated Prepare and Accept replies each counted once; no early Decide.

8. **Q6 — An empty message pool and three nodes without proposals leave no enabled event. Refuted.**

   **Location.** `paxos.c`, `paxos_new_server` line 91, `paxos_next_timer` and `paxos_timer_remaining_time` lines 291–299, `paxos_trigger_timer` lines 308–326, and `paxos_start_propose` lines 237–242.

   **Schedule.** Initialize three nodes without proposed values and leave the pool empty. Fire each timer in turn. Each returns one successor without sending traffic or learning a value. Construction enables the timers and the scheduler transitions preserve the timer pointer, so an empty pool does not remove that event.

   **Check.** `output/tests/progress no-deadlock`

   > Empty pool and three nil starters: all three timers had an enabled no-op successor.

9. **Q7 — One continuing proposer with reliable delivery among a majority can stall in Prepare. Confirmed.**

   **Location.** `paxos.c`, `handle_reply` lines 438 and 447–469, where the success threshold is the entire response array.

   **Schedule.** Only s1 proposes and fires its timer. In every round, deliver the s1 and s2 Prepare exchanges and drop s1's Prepare to s3. Both available promises arrive before the next timer. Below `INT64_MAX` two successes cannot advance the phase. Once the promise reaches `INT64_MAX`, the new negative ballot also fails, and the same delivery policy can continue forever without learning.

   **Check.** `output/tests/progress prepare-stall`

   > 6 retries, all s1/s2 messages delivered; two promises per round, no Accept.

10. **Q7 — A value can be chosen and remain unlearned when a third Accept reply never arrives. Confirmed.**

    **Location.** `paxos.c`, `handle_request` lines 354–362, `handle_reply` lines 455–469, and `advance_proposer` lines 410–414.

    **Schedule.** Only s1 proposes v1. For each round, deliver all three Prepare exchanges. Deliver Accept and its reply for s1 and s2 and drop the Accept to s3. The first round already chooses v1, but the two replies never trigger Decide. Run the same policy each retry. At the signed ballot limit, Prepare can no longer succeed and all available traffic can still be delivered on every retry. No node learns.

    **Check.** `output/tests/progress accept-stall`

    > 6 rounds each chose v1 with two accepts; no Decide or learning.

11. **Q7 — Losing a Decide to one node can leave that node undecided while a majority learns. Confirmed.**

    **Location.** `paxos.c`, `advance_proposer` lines 410–414, `handle_request` lines 364–368, `paxos_trigger_timer` lines 319–320, and `handle_reply` lines 459–471.

    **Schedule.** Complete Prepare and Accept at all three nodes for s1's v1. Deliver Decide to s1 and s2 and drop it to s3. Keep firing only s1, delivering all exchanges within the s1/s2 majority and dropping its later Prepares to s3. The timeout starts another Prepare, which can never collect a third success under this schedule. No later Decide reaches s3, although s3 accepted v1 in the first round.

    **Check.** `output/tests/progress lost-decide`

    > s3 accepted v1, missed its Decide, and remained undecided through 6 retries.

12. **Q7, Q8 — A single proposer can retry forever with every message delivered and no learning. Confirmed.**

    **Location.** `paxos.c`, `paxos_trigger_timer` lines 308–326, `paxos_start_propose` lines 243–269, and `handle_reply` lines 430–435.

    **Schedule.** Fire s1, deliver the three Prepare requests, then fire s1 again before delivering any replies. Deliver all the preceding round's replies, then process the current round in the same order. Replies are exactly one session behind, including across integer wrap, and no round advances even after ballots stop increasing. Every message is delivered within one iteration of its generation, and s1 is the only proposer.

    **Check.** `output/tests/progress rapid-timer`

    > 6 complete Prepare exchanges delivered; each reply arrived one session late.

13. **Q8 — Competing proposers can retry forever even when every round drains the pool. Confirmed.**

    **Location.** `paxos.c`, `paxos_start_propose` line 243, `handle_request` lines 344–352, and `handle_reply` lines 459–471.

    **Schedule.** Fire s1 with v1 and s2 with v2 before delivering either Prepare. For each ballot, deliver each proposer's self Prepare first, then s1's Prepare to s3, then the remaining requests and all replies. Before the ballot limit the promises split 2–1, and both proposers have the same local promise when the pool empties. Repeating gives the next equal-ballot race. Once both have promised `INT64_MAX`, each new negative ballot loses all promises and the same alternating timers and full deliveries can continue.

    **Check.** `output/tests/progress competing`

    > 6 equal-ballot races with all messages delivered; promises split 2-1 every time.

14. **Q7 — Reordered replies to a duplicated Prepare can block a sole proposer even with full delivery and no premature timer. Confirmed.**

    **Location.** `paxos.c`, `handle_request` lines 344–352 and `handle_reply` lines 443–459.

    **Schedule.** Fire s1, deliver its remote Prepare to s2 while retaining a copy, then deliver that copy. The first request succeeds and the second is rejected at the equal ballot. Deliver the rejection before the success, then deliver the remaining Prepare exchanges. The rejection marks s2 as having replied, so the success is ignored and the other two successes are insufficient. Repeat with one duplication per round and fire the timer only after the pool empties. After the signed ballot limit, continued fully delivered retries also fail because the negative ballot cannot raise a promise.

    **Check.** `output/tests/progress reordered-duplicate`

    > 6 times a duplicate Prepare's rejection arrived first; original success was ignored.

### Accelerated retry schedule for hypotheses 4 and 6

From s1's session 1, issue batches of eight timer events before delivering any self Prepare. Drop both remote Prepare requests from every filler round. In launch order, deliver each self Prepare and its reply exactly once. All eight ballots are the same within one batch because the local promise has yet to change. The first self Prepare raises s1's promise once and the other seven reject. The final session records just its own rejection. No batch emits Accept, and the held replies from session 1 stay in the pool. In check 6 the pending old self Accept and its rejection are also delivered after the first such batch.

After `2^61 - 1` batches, the session is -7 because the counter advanced `2^64 - 8` times, and the local promise has increased by `2^61 - 1`. The tests run the first batch, then seed only s1's promise, proposer ballot, and session to their values at the end of that repetitive prefix. They run a six-timer batch to reach -1, a single filler timer with deliveries to reach 0, and one final timer to reach session 1. Even on the second reuse in hypothesis 6, the live ballot and promises remain positive and below `INT64_MAX`. The old and new protocol messages at the boundary come from executing the actual handlers.

## Unusual behaviours with no separate property violation shown

- A successful Prepare or Accept reply carries the promise from before processing the request. The proposer does not use that field to jump to a higher ballot. See `handle_request` lines 344–361 and `handle_reply` lines 449–457.
- A Decide writes the acceptor's `v_a` while leaving `n_a` unchanged. It carries no ballot and returns without emitting a DecideResponse. The certificate tests count only acceptance in response to an AcceptRequest. See `paxos.h` line 64 and `handle_request` lines 354–368.
- The success branch contains a continuation that could return two successors, but with three peers the response count is bounded by three and the success count is bounded by the response count. On reaching three successes, only the advancing successor is returned. See `handle_reply` lines 437–472.
- Message equality ignores `n_p` in Prepare replies while hashing includes it. Server equality also omits the session ID and learned value, both of which the server hash includes. The specified scheduler operates on pending messages and actual states. The review found no property violation attributed to the equality/hash mismatch under that model. See `paxos_message_equals` lines 507–512 and `paxos_server_equals` lines 539–564 in `paxos.c`, and `paxos_message_hash` lines 85–92 and `paxos_server_hash` lines 139–161 in `hash.c`.
