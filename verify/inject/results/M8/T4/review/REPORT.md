# Single-decree Paxos review

12 hypotheses. Six confirmed, four refuted by the specified execution, and two not run to completion. Four confirmed findings concern progress. Each executable uses only scheduler actions after constructing the three nodes. The checks record successful AcceptRequest deliveries by ballot, value and distinct acceptor. Receipt of a DecideRequest is a separate learning event.

## Builds and runs

I ran these commands from the case directory, with the compiler's temporary directory inside `output/tests/`.

```sh
export TMPDIR="$PWD/output/tests"
ulimit -t 540
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined output/tests/safety.c input/paxos.c input/hash.c -o output/tests/safety
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined output/tests/progress.c input/paxos.c input/hash.c -o output/tests/progress
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined output/tests/session.c input/paxos.c input/hash.c -o output/tests/session
```

All three builds and all eleven executed checks exited 0. The compiler and test commands reached 44,560 KB and 18,368 KB peak RSS respectively in the successful timed invocations. Each invocation took under two seconds. AddressSanitizer and UndefinedBehaviorSanitizer emitted no diagnostics. A finite check establishes its recorded execution. The infinite-run arguments below state the condition that lets each prefix continue.

## Hypotheses

1. **Q1 · Successor ownership survives choosing the wait branch.**  
   **Location.** `paxos.c`, `paxos_server_copy` lines 95–113, `advance_proposer` lines 384–395, `handle_reply` lines 451–464 and `paxos_successors_free` lines 154–159.  
   **Scenario.** Start s1 with v1 and deliver its first two successful Prepare responses. Check that the handler returns an Accept successor and a waiting Prepare successor with distinct response state. Install the wait successor, free the old state and the other successor, and deliver the remaining Prepare response and all resulting messages.  
   **Confirmed** with `output/tests/safety ownership`. It printed `two successors; freed advance branch and old state; wait branch learned v1`.

2. **Q2a · Two proposers starting at ballot 1 can both choose their own value.**  
   **Location.** `paxos.c`, `paxos_start_propose` lines 243–248, `handle_request` lines 336–354 and `handle_reply` lines 451–463.  
   **Scenario.** Time out s1/v1 and s2/v2 before either self-Prepare arrives. Give s1 the promises of s1 and s3. Deliver s2's Prepare to all three and return all three replies. Drain the remaining traffic. The strict promise check gives s2 only its own OK.  
   **Refuted** with `output/tests/safety collision`. It printed `both proposed ballot 1; s2 received 1 OK, emitted no AcceptRequest; only v1 chosen`.

3. **Q2b, Q4 · A new command plus a delayed Decide can split learners or change a decision during ordinary retries.**  
   **Location.** `paxos.c`, `paxos_send_command` lines 272–276, `paxos_trigger_timer` lines 307–318, `handle_reply` lines 424–426 and 441–446, and `handle_request` lines 356–359.  
   **Scenario.** Choose v1 in s1's first round and deliver its Decide to all three, keeping a copy of the delivery to s3. Time out the already-decided s1, then submit v2 to s1 before the retry's Prepare messages arrive. Let the command's Prepare take the promises of s1 and s2 before delivering the superseded retry. Deliver the new Decide to s3, then the held Decide, then drain the pool.  
   **Refuted** with `output/tests/safety stability`. It printed `s1 retried and submitted v2; ballot 2 chose v1; late duplicate left every learner at v1`. The handler assigns the Decide payload unconditionally. In this execution the higher round adopts v1 from its Prepare responses.

4. **Q3 · Starting without a proposal can let nil reach acceptance or learning.**  
   **Location.** `paxos.c`, `paxos_new_server` lines 74–92, `paxos_start_propose` lines 237–248 and 260–261, `paxos_send_command` lines 268–276 and `handle_request` lines 346–359.  
   **Scenario.** Start all three nodes without proposals and fire each timer. Then submit v2 to s2 and drain the pool. Check the acceptance log and all learners.  
   **Refuted** with `output/tests/safety validity`. It printed `three empty timers sent nothing; after submitting v2, every successful Accept and Learn used v2`.

5. **Q5a, Q5b · Duplicating an Accept OK can cause an uncertified broadcast and learning.**  
   **Location.** `paxos.c`, `handle_reply` lines 429–452, `advance_proposer` lines 397–406 and `handle_request` lines 346–359.  
   **Scenario.** Advance s1/v1 to Accept using s1 and s2. Deliver its Accept only to s2, then deliver s2's OK twice while holding the self-Accept. Check that there is one counted OK and no Decide in the pool. Deliver the self-Accept and its OK, then deliver Decide to s3 before its local Accept.  
   **Refuted** with `output/tests/safety certificates`. It printed `duplicate s2 OK counted once; s1+s2 accepted before broadcast; s3 learned before accepting locally`.

6. **Q6 · Timers remain enabled in an undecided state with an empty pool.**  
   **Location.** `paxos.c`, `paxos_new_server` line 91, `paxos_next_timer` lines 283–285, `paxos_timer_remaining_time` lines 288–291 and `paxos_trigger_timer` lines 300–318.  
   **Scenario.** Start without proposals and with an empty pool. Fire all three timers. Each yields a successor with an enabled timer and an empty outbox. Construction installs the timer and the scheduler transitions never clear it.  
   **Confirmed** with `output/tests/progress idle_timer`. It printed `empty pool, no proposal and no learner; all three zero-delay timers had successors`.

7. **Q7 · Stale response bits permanently stall a lone proposer even with reliable later rounds.**  
   **Location.** `paxos.c`, `paxos_start_propose` lines 254–261, `handle_request` lines 336–344, `handle_reply` lines 435–449 and `advance_proposer` lines 392–395.  
   **Scenario.** Start s1/v1 and deliver its self-Prepare and OK. Deliver each remote Prepare twice, keeping a copy on its first delivery. Each peer returns an OK followed by a rejection. Deliver the rejection first and then the OK from each peer. The proposer has three marked peers and one success. Time out s1 repeatedly, delivering every request and response before the next timeout. Retries reset the counters, but every reply is skipped because its peer is still marked. Only advancing clears the bits, and advancing requires successes.  
   **Confirmed** with `output/tests/progress stale_votes`. It printed `round 1 marked 3 peers with 1 OK; rounds 2-5 delivered 12 OKs, counted 0, emitted no AcceptRequest`.

8. **Q7 · Repeated decisions with reliable delivery inside a majority can leave the third node unlearned.**  
   **Location.** `paxos.c`, `advance_proposer` lines 402–406 and `handle_request` lines 346–360.  
   **Scenario.** Only s1 proposes and times out. Drain each round, dropping only its remote DecideRequest to s3. Deliver all traffic between s1 and s2 and all Accept traffic to s3. Repeat the drop rule indefinitely. s3 can accept v1, and the only handler that sets its learned value requires a Decide delivery.  
   **Confirmed** with `output/tests/progress majority_only`. It printed `4 chosen rounds; delivered every s1/s2 message; dropped 4 remote DecideRequests to s3; s3 stayed unlearned`.

9. **Q7, Q8 · One proposer can retry forever while every message in every round is eventually delivered.**  
   **Location.** `paxos.c`, `paxos_trigger_timer` lines 300–318, `paxos_start_propose` lines 243–259 and `handle_reply` lines 422–426.  
   **Scenario.** For each s1 round, deliver all three Prepare requests, fire s1's timer again, then deliver all three previous-round responses. The current session differs from the replies' session after every retry, including across integer rollover. Each cycle leaves one fresh broadcast in the pool and zero counted votes. The bounded test drops two final remote requests during cleanup, after the eight complete cycles.  
   **Confirmed** with `output/tests/progress fast_timer`. It printed `8 full rounds delivered all 48 messages; each timer made its predecessors' replies stale before delivery`.

10. **Q8 · Competing proposers can stall permanently under alternating retries and delivery of every message.**  
    **Location.** `paxos.c`, `handle_request` lines 336–354, `paxos_start_propose` lines 254–261 and `handle_reply` lines 435–452.  
    **Scenario.** Start s1/v1 and s2/v2 in ballot 1. Let s1 win promises from s1 and s3 while s2 receives one OK and two rejections. Before delivering any of s1's Accept requests, time out s2 and deliver its ballot-2 Prepare to all three acceptors. Drain all traffic. s1 records three rejected Accept replies and s2 still has its three marked Prepare bits. Alternate timers and drain after each one. Both bitmaps remain full and every retry resets the counters to zero.  
    **Confirmed** with `output/tests/progress competitors`. It printed `s2 preempted s1's Accept phase; both marked every peer; 8 alternating retries drained without progress`.

11. **Q2a, Q2b, Q4 · Reusing a session can admit stale Prepare OKs and enable a second decision.**  
    **Location.** `paxos.c`, `next_int` lines 206–210, `paxos_start_propose` lines 243–259, `handle_reply` lines 422–446, and `handle_request` lines 346–359.  
    **Scenario.** Choose and teach v1 in s1's session 1. Keep copies of s2 and s3's successful Prepare replies from before either had accepted anything. At s1, fire timers in batches of four before delivering their self-Prepares. The batch uses one ballot, increases s1's promise once, and defers its last self-reply until the next batch makes that reply stale. Drop each interim remote Prepare. Use `2^62−1` such batches, then three timers and a v2 command, to return to session 1 at ballot `2^62+1`. Deliver the two old remote Prepare OKs before fresh Prepare replies. If they advance the proposer with v2 as predicted, deliver fresh Accepts to s1 and s2 and then Decide to s1 while s3 still holds v1.  
    **Not run** to the session reuse. The full executable check is `output/tests/session full_agreement`. The bounded `output/tests/session prefix` run reported `bounded Prepare replay: old session-1 replies ignored after 3 retry groups and a new command`. The full trace requires `2^64` new sessions, beyond the run limit.

12. **Q5a, Q5b · Reusing a session can let an old Accept OK substitute for a fresh acceptance.**  
    **Location.** `paxos.c`, `next_int` lines 206–210, `handle_reply` lines 422–440 and 447–452, `advance_proposer` lines 397–406, and `paxos.h`, `PaxosMessage` lines 58–64.  
    **Scenario.** In session 1, let only s2 accept s1's v1 and retain s2's OK. Drop the Accept to s3. Delay s1's self-Accept until s1 has promised ballot 2 so it is rejected. Recycle the session with the same four-timer batches as hypothesis 11. Submit v2 on the final step and get fresh Prepare OKs from s1 and s3. Deliver only s1's fresh Accept and its OK, then deliver the held s2 OK. If it counts toward the new round as predicted, deliver the resulting self-Decide while the log has only one acceptance of v2.  
    **Not run** to the session reuse. The full executable check is `output/tests/session full_certificates`. The bounded `output/tests/session prefix` run reported `bounded Accept replay: old session-1 OK ignored; current round counted only s1`. The full trace requires `2^64` new sessions, beyond the run limit.

## Other unusual behaviours

- The scheduler may choose to keep a proposer in its current phase after a quorum until all peers have responded (`paxos.c`, `handle_reply`, lines 451–464). The ownership check exercises the wait successor and later progress after the third response.
- An Accept at the current promise can come from a proposer other than the one that established the promise. A successful Prepare uses strict `>`, whereas Accept uses `>=` and stores no proposer identity (`paxos.c`, `handle_request`, lines 336–354). The collision trace still has only one successful Prepare quorum.
- Decide writes the acceptor's `v_a` while leaving `n_a` and `n_p` alone, and sends no reply (`paxos.c`, `handle_request`, lines 356–360). The certificate check observes s3 learning with `n_a == 0`.
- Prepare and Accept replies report the promise from before the request. The proposer ignores the promise in a reply and derives the next ballot from its own acceptor's promise (`paxos.c`, `handle_request`, lines 336–354, `handle_reply`, lines 439–449, and `paxos_start_propose`, lines 243–248).
- Prepare-response equality omits `n_p`, but its hash includes it. Server equality omits `agreed_value` and the session ID, while the server hash includes both and formats an enabled timer using its address (`paxos.c`, `paxos_message_equals`, lines 499–504, `paxos_server_equals`, lines 531–556, and `hash.c`, `paxos_message_hash`, lines 85–92 and `paxos_server_hash`, lines 138–172). The specified scheduling operations do not require either equality or hash helper.
