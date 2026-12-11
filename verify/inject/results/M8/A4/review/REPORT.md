I could not create `output/REPORT.md`: the subagent harness refused the write ("Subagents should return findings as text, not write report files"). The complete report is below; if you need it on disk, write this text to `/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-02/output/REPORT.md`. The tests are in place under `/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-02/output/tests/`, and their run logs are in `output/tests/build/*.log`.

**Summary: 15 hypotheses, all run.**
- **Safety failures reproduced (4):**
  - H1 (Q2a): two proposers both get a value chosen at the same proposal number.
  - H2 (Q2b): different nodes learn different values.
  - H3 (Q4): a learned value is overwritten.
  - H4 (Q2a): a single proposer reuses its proposal number after `paxos_send_command`.
- **Assertions that held (7):**
  - H5: with no proposal-number reuse, Q2a, Q2b and Q4 hold. This points to reuse as the one root cause.
  - H6 (Q5a).
  - H7 (Q5b), under the reading where a majority has at some point accepted (b, v). The stricter "currently holds" reading fails, but it fails in correct runs too.
  - H8 (Q3).
  - H9 (Q1): no sanitizer report in about 9.7 million steps, nor at the INT64_MAX boundary.
  - H10 (Q6).
  - H11 (Q7): holds under a fair schedule with one proposer.
- **Liveness failures reproduced (4):**
  - H12 (Q7): the scheduler can always pick the "keep waiting" successor.
  - H13 (Q7): a node with no initial value never learns a decision it missed. This depends on counting such a node as a proposer.
  - H14 (Q8): two proposers can pre-empt each other forever.
  - H15 (Q8, and Q7 as literally stated): a single proposer's zero-length timer cuts off every round.
- Nothing was refuted and nothing was left not run.

=== REPORT.md ===

# Review report: single-decree Paxos node (paxos.c, paxos.h, hash.c)

## Summary
The main defect is that proposal numbers are not unique. `paxos_start_propose` sets the new number to the node's own acceptor `n_p + 1` (paxos.c:243). The number carries no node id, and the proposer's own `n_p` only moves when its PREPARE to itself is delivered. Acceptors promise when `n >= n_p` (paxos.c:349), which is not strict. So two proposers, or one proposer in two sessions, can each collect a majority of promises for the same `n` and get different values accepted at that `n`.

This one cause breaks Q2a, Q2b and Q4. Each break was reproduced with a short, deterministic schedule that needs no drops and no duplicates. When the scheduler is restricted so that no proposal number is ever reused, none of the safety checks failed in 10,000 random walks (H5).

Liveness:
- Q8: competing proposers can livelock forever (H14).
- Q8: a single proposer can livelock when its own zero-length timer keeps cutting off its rounds (H15).
- Q7, as literally stated, can be defeated three ways: by the "keep waiting" successor (H12), by a node with no initial value (H13), and by the zero-length timer (H15).
- Under a fair schedule, a single proposer does make every node learn (H11).

Q1, Q3, Q5a, Q5b and Q6 held in every check.

| # | Property | Kind | Outcome |
|---|---|---|---|
| H1 | Q2a | defect: two proposers reuse a proposal number | confirmed (violation reproduced) |
| H2 | Q2b | defect: nodes learn different values | confirmed |
| H3 | Q4 | defect: `agreed_value` is overwritten | confirmed |
| H4 | Q2a | defect: one proposer reuses its number after `paxos_send_command` | confirmed |
| H5 | Q2a/Q2b/Q4 | assertion: without number reuse, agreement and stability hold | confirmed (assertion held in 10,000 walks) |
| H6 | Q5a | assertion: only chosen values are learned | confirmed (held in 25,000 walks) |
| H7 | Q5b | assertion: DECIDE is sent only after a majority accepted (b, v) | confirmed for the history reading; the "currently holds" reading fails, also in correct runs |
| H8 | Q3 | assertion: nil and never-proposed values are never accepted or learned | confirmed (held) |
| H9 | Q1 | assertion: no memory error and no signed overflow | confirmed (no sanitizer report) |
| H10 | Q6 | assertion: a timer is always enabled | confirmed (held) |
| H11 | Q7 | assertion: one proposer plus a fair schedule leads every node to learn | confirmed (held; catching up costs one timeout per missing number) |
| H12 | Q7 | defect: the "keep waiting" successor can block progress forever | confirmed (needs adversarial successor choice) |
| H13 | Q7 | defect: a node with no initial value can never learn a missed decision | confirmed (depends on how "proposer" is read) |
| H14 | Q8 | defect: dueling proposers livelock | confirmed (repeating schedule shown) |
| H15 | Q8 (and Q7 as literally stated) | defect: the zero-length timer cuts off its own rounds | confirmed (repeating schedule shown) |

## How the checks were built and run
All tests are in `output/tests/`; run them from that directory.
- **Build:** `./build.sh <name>` runs the brief's compiler command: `clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -I../../input -o build/<name> <name>.c ../../input/paxos.c ../../input/hash.c`.
- **Run everything:** `./run_all.sh` builds every test and runs them one at a time with `ASAN_OPTIONS=quarantine_size_mb=16`. Each run is wrapped in `/usr/bin/timeout 600 /usr/bin/time -l`, and its log goes to `build/<name>.log`.
- **Exit codes:** 0 means the checked property held, 1 means a violation was demonstrated, 2 means a harness error.
- **Resources:** the largest resident set of any run was 29 MiB. Each explorer run took 60–80 s; every other test took under 1 s.
- **`harness.h`** is a simulated scheduler that follows the brief:
  - It keeps a message pool and can deliver, deliver while keeping a copy, or drop a message. Copies and drops are refused for self-messages.
  - It can fire a timer or submit a command.
  - The test chooses which successor to keep, and that successor's outbox is drained into the pool.
- **History and checks:** the harness records every "accepted (n, v) in response to an AcceptRequest" event (an `ok` reply) and checks:
  - Q2a: v1 and v2 are both chosen.
  - Q2b: two nodes hold different `agreed_value`s.
  - Q3: an accepted or learned value is nil or was never proposed.
  - Q4: `agreed_value` changes or is cleared.
  - Q5a: a value is learned before it was chosen.
  - Q5b: DECIDE is sent without a majority of history acceptances of (proposer.n, v).
- **`explore.c`** runs seeded random walks over every scheduler action allowed: duplication, drops, commands and random successor choice. On every step it also:
  - checks Q6 by calling `paxos_trigger_timer` on every node in every reached state;
  - checks Q1 by calling the hash, equality, snapshot and address helpers on every state and pending message, under ASan and UBSan.

## Hypotheses

### H1: two proposers pick the same proposal number and both values are chosen (Q2a)
1. **Property:** Q2a.
2. **Location:**
   - `paxos_start_propose`, paxos.c:243: `new_n = next_int(server->attribute.n_p)` carries no node id.
   - `handle_request`, PREPARE case, paxos.c:349: promises when `n >= attr->n_p`.
   - `handle_request`, ACCEPT case, paxos.c:357: accepts when `n >= attr->n_p`.
3. **Scenario** (s1 starts with v1, s2 with v2, s3 with nil; no drops or duplicates):
   1. Fire s1's timer: s1 sends PREPARE(1).
   2. Fire s2's timer: s2 sends PREPARE(1).
   3. Deliver s1's PREPARE to s1 and s2.
   4. Deliver s2's PREPARE to s2 (1 >= 1, so s2 promises again) and to s3.
   5. Deliver the PROMISEs from s1 and s2 to s1 and take the advancing successor: s1 sends ACCEPT(1, v1).
   6. Deliver the PROMISEs from s2 and s3 to s2 and advance: s2 sends ACCEPT(1, v2).
   7. Deliver ACCEPT(1, v1) to s1 and s2: v1 is chosen at n=1.
   8. Deliver ACCEPT(1, v2) to s2 and s3: v2 is also chosen at n=1.
4. **Check:** `tests/h01_q2a_two_proposers_same_ballot.c`.
5. **Outcome: confirmed.** Command: `./build.sh h01_q2a_two_proposers_same_ballot && ./build/h01_q2a_two_proposers_same_ballot` (exit=1). Output:
   ```
   [12] ACCEPT(n=1,v1) s1->s2: s2 accepted (n=1, v1)
   [13] ACCEPT(n=1,v2) s2->s2: s2 accepted (n=1, v2)
   [14] ACCEPT(n=1,v2) s2->s3: s3 accepted (n=1, v2)
   VIOLATION Q2a: both values chosen: v1 accepted by a majority at n=1, v2 at n=1 (same proposal number)
   RESULT H1: Q2a VIOLATED
   ```
   The random walks reach the same failure without guidance. `./build/explore 10000 300 7` reports Q2a violated in 136 of 10,000 walks; in 131 of them the first double choice was at the same n.

### H2: different nodes learn different values (Q2b)
1. **Property:** Q2b.
2. **Location:** same root cause as H1. In `handle_reply`, paxos.c:459–460, each proposer counts only its own majority of ACCEPTED replies and then broadcasts DECIDE through `advance_proposer`. The receiving node adopts the value at paxos.c:365.
3. **Scenario:**
   1. Run the H1 steps.
   2. Deliver the ACCEPTED replies from s1 and s2 to s1: s1 sends DECIDE(v1).
   3. Deliver the ACCEPTED replies from s2 and s3 to s2: s2 sends DECIDE(v2).
   4. Deliver DECIDE(v1) to s1, and DECIDE(v2) to s3.
4. **Check:** `tests/h02_q2b_learned_disagreement.c`.
5. **Outcome: confirmed.** Command: `./build/h02_q2b_learned_disagreement` (exit=1). Output:
   ```
   s1 emits DECIDE(v1) for round n=1
   s2 emits DECIDE(v2) for round n=1
   s1 learns v1
   s3 learns v2
   VIOLATION Q2b: s1 agreed=v1 but s3 agreed=v2
   RESULT H2: Q2b VIOLATED
   ```
   In the random walks Q2b failed in 38 of 10,000 default walks, 20 of 3,000 walks with nil commands, and 11 of 2,000 long walks.

### H3: a learned value is overwritten by a later DECIDE (Q4)
1. **Property:** Q4.
2. **Location:** `handle_request`, DECIDE case, paxos.c:364–368. It assigns `agreed_value` without checking whether one is already set.
3. **Scenario:**
   1. Run the H2 steps up to the two DECIDE broadcasts.
   2. Deliver DECIDE(v2) from s2 to s3.
   3. Deliver DECIDE(v1) from s1 to s3.
4. **Check:** `tests/h03_q4_agreed_value_overwritten.c`.
5. **Outcome: confirmed.** Command: `./build/h03_q4_agreed_value_overwritten` (exit=1). Output:
   ```
   s3 agreed=v2
   [20] deliver DECIDE(v1) s1->s3
   Q4 violated: s3 agreed_value changed from v2 to v1
   RESULT H3: Q4 VIOLATED
   ```
   In the random walks Q4 failed in 38 of 10,000, 20 of 3,000, and 11 of 2,000 walks.

### H4: a single proposer reuses its number after `paxos_send_command` (Q2a)
1. **Property:** Q2a.
2. **Location:**
   - `paxos_send_command`, paxos.c:281–282, calls `paxos_start_propose`.
   - That function takes `n` from the node's own `n_p` (paxos.c:243), which does not change until the node's PREPARE to itself is delivered. The brief lets that self-message be delayed.
   - The non-strict promise at paxos.c:349 then lets the acceptors promise the same `n` again.
3. **Scenario** (s1 starts with v1, s2 and s3 with nil):
   1. Fire s1's timer: session 1, PREPARE(1).
   2. Deliver it to s2 and s3; keep s1's PREPARE to itself pending.
   3. Deliver the two PROMISEs to s1 and advance: ACCEPT(1, v1) for session 1 is pending.
   4. Send the command "propose v2" to s1. Its `n_p` is still 0, so it starts session 2 with PREPARE(1).
   5. Deliver the session-2 PREPAREs to s2 and s3. They promise again (`n_a` = 0).
   6. Deliver the PROMISEs to s1: ACCEPT(1, v2).
   7. Deliver ACCEPT(1, v1) to s2 and s3, then ACCEPT(1, v2) to s2 and s3.
   8. Deliver everything else.
4. **Check:** `tests/h04_q2a_single_proposer_reuses_ballot.c`.
5. **Outcome: confirmed.** Command: `./build/h04_q2a_single_proposer_reuses_ballot` (exit=1). Output:
   ```
   s1 own n_p=0 (its PREPARE to itself is still pending)
   s1 proposer n=1 session=2
   Q2a violated: v1 at n=1, v2 at n=1 (same proposal number)
   s1, s2, s3 learn v2
   RESULT H4: Q2a VIOLATED
   ```
   v1 was chosen and then silently lost.

### H5: if no proposal number is ever reused, Q2a, Q2b and Q4 hold (root-cause isolation)
1. **Property:** Q2a, Q2b and Q4; the run also covers Q3, Q5a and Q5b.
2. **Location:** paxos.c:243 and paxos.c:349, as in H1 and H4. The aim was to see whether anything else causes the safety failures. Candidates:
   - DECIDE overwriting `v_a` without `n_a` (paxos.c:366);
   - `n_a_max` starting at 0 (paxos.c:268);
   - the extra "keep waiting" successor (paxos.c:466–471);
   - duplicated messages;
   - commands.
3. **Scenario:** random walks in the explorer's `unique` mode. Before a timer or command, the explorer computes `n_p + 1` and skips the step if an earlier round already used that number. Everything else stays random. This is a subset of the schedules the brief allows.
4. **Check:** `tests/explore.c`, argument `unique`.
5. **Outcome: confirmed (assertion held).** Command: `./build/explore 10000 300 31 unique` (exit=0). The run had 2,839,080 steps, 219,856 two-successor choices, 220,333 duplicates and 203,277 drops. Output:
   ```
   Q2a 0, Q2b 0, Q3 0, Q4 0, Q5a 0, Q5b(history) 0, Q6 0, PANIC 0 walks violated
   ```
   The unrestricted runs fail Q2a in 136 of 10,000 walks. Proposal-number reuse is therefore the only cause of the safety failures these walks can reach. This is bounded evidence, not a proof.

### H6: a node learns v only after v has been chosen (Q5a)
1. **Property:** Q5a.
2. **Location:**
   - Only `advance_proposer` (paxos.c:392–419) produces DECIDE.
   - `handle_reply` calls it only after a majority of `ok` ACCEPTED replies from distinct peers in the same session and in the ACCEPT phase (paxos.c:432, 443–448, 455–459).
   - Each acceptor sends `ok` only right after storing (n, v) (paxos.c:357–361).
   - `proposer->value` changes only while preparing (paxos.c:453).
3. **Scenario:** all random walks. Whenever a node's `agreed_value` changes to v, v must already be chosen in the history.
4. **Check:** `tests/explore.c`.
5. **Outcome: confirmed (assertion held).** `Q5a violated in 0 walks` in all four runs: `explore 10000 300 7`, `explore 3000 300 11 nilcmd`, `explore 2000 1500 23`, and `explore 10000 300 31 unique`. This held even in walks where Q2a failed: each learned value really had been chosen; there were just two of them.

### H7: DECIDE(v) is sent only after a majority accepted (b, v) (Q5b)
1. **Property:** Q5b.
2. **Location:** `handle_reply`, paxos.c:432 and 455–460, and `advance_proposer`, paxos.c:410–413. Replies are matched by session id, not by n. Sessions are per proposer and strictly increasing, and replies go back to the request's `from`.
3. **Scenario:**
   - For every DECIDE broadcast in every random walk, count the distinct acceptors that have ever accepted (proposer.n, v).
   - A second, stricter check requires at least 2 acceptors to hold (b, v) at that moment.
   - H2's run triggers the stricter check on purpose: when s1 sends DECIDE(v1), s2 has already overwritten its (1, v1) with (1, v2).
4. **Check:** `tests/explore.c`, plus the h02 log.
5. **Outcome:**
   - **History reading: confirmed (assertion held).** `Q5b(history) violated in 0 walks` in all four runs.
   - **"Currently holds" reading: fails**, but it is not a meaningful invariant. h02 prints `s1 sent DECIDE(v1) in round b=1 while only 1 acceptor(s) currently hold (b,v1)`, and the `unique` run fails it in 1,525 of 10,000 walks even though safety held there. Acceptors move on to higher numbers, and DECIDE rewrites `v_a`.

### H8: nil and never-proposed values are never accepted, chosen or learned (Q3)
1. **Property:** Q3.
2. **Location:**
   - A nil command sets `initial_value = nil` (paxos.c:280–282) and then returns early (paxos.c:240–242). The round in flight keeps `proposer->value`.
   - A value is adopted from a promise only if `n_a > n_a_max >= 0` (paxos.c:451).
3. **Scenario:**
   1. s1 starts with v1, s2 and s3 with nil. Bring s1 into the ACCEPT phase.
   2. Submit a command carrying nil to s1.
   3. Deliver everything, then fire s1's timer 5 more times.
   4. Also run the explorer with nil commands mixed in.
4. **Check:** `tests/h08_q3_nil_command_mid_round.c`, plus `explore ... nilcmd`.
5. **Outcome: confirmed (assertion held).** `./build/h08_q3_nil_command_mid_round` (exit=0) prints:
   ```
   after nil command: initial=nil proposer.value=v1 phase=accept
   s1, s2, s3 learn v1
   messages produced by 5 further timer firings of s1: 0
   RESULT H8: Q3 held (nil accepted: no)
   ```
   `./build/explore 3000 300 11 nilcmd` reports Q3 violated in 0 walks, and so do the other three runs.

### H9: no memory error and no signed overflow, including at the INT64_MAX boundary (Q1)
1. **Property:** Q1.
2. **Location:**
   - Allocation and copy paths: `paxos_server_copy` (95–114), `broadcast` (212–235), `paxos_set_response` (123–139), `handle_reply` with its two successors (421–473), `paxos_server_attribute` (172–187).
   - Counter increments through `next_int` (206–210).
   - The `snprintf` buffers in hash.c (lines 31 and 171).
3. **Scenario:**
   - About 9.7 million random steps. On every step, the hash, equality, snapshot and address helpers run on every node and every pending message.
   - A boundary test that sets every `n_p` and s1's `session_id` to INT64_MAX, then runs 100 rounds with every message delivered. This state cannot be reached in practice; it would take about 2^63 rounds.
4. **Check:** `tests/explore.c` and `tests/h09_q1_int64_boundary.c`.
5. **Outcome: confirmed (no sanitizer report).** `./build/h09_q1_int64_boundary 100` (exit=0) prints:
   ```
   after timer: proposer n=-9223372036854775808 session=-9223372036854775808
   learned=0 after 100 rounds
   RESULT H9: no UB reported at the INT64_MAX boundary; ballot after wrap is permanently rejected
   ```
   - The build uses `-fno-sanitize-recover=undefined`, and ASan aborts by default, so any finding would have stopped the process.
   - Limit: leaks were not checked. ASan reports `detect_leaks is not supported on this platform`.
   - Side effect: after the wrap, the number INT64_MIN is rejected forever. This is unreachable in practice.

### H10: some event is always enabled (Q6)
1. **Property:** Q6.
2. **Location:** `paxos_new_server` sets `timeout = &timeout_timer` (paxos.c:91), and nothing clears it. So `paxos_trigger_timer` (paxos.c:308–327) always returns one successor.
3. **Scenario:**
   1. Start all three nodes with nil and fire timers 10 times. These are stutter steps that change nothing.
   2. Submit a command and deliver everything.
   3. Check every node's timer in every reached state of the random walks.
4. **Check:** `tests/h10_q6_timer_always_enabled.c` and `tests/explore.c`.
5. **Outcome: confirmed (assertion held).** `./build/h10_q6_timer_always_enabled` (exit=0) prints:
   ```
   all-nil start: timers enabled=1, pool=0
   after 10 timer firings: pool=0, timers enabled=1
   RESULT H10: Q6 held
   ```
   The explorer reports Q6 violated in 0 walks in all four runs. When every node starts with nil, the only event that changes anything is a command, so Q6 holds only because the stuttering timer counts as an event.

### H11: one proposer plus a fair schedule leads every node to learn (Q7)
1. **Property:** Q7.
2. **Location:** paxos.c:243 takes n from the node's own `n_p`. `handle_reply`, paxos.c:447–457, ignores the `n_p` carried in rejections.
3. **Scenario:**
   1. s1 starts with v1, s2 with v2, s3 with nil.
   2. s2 runs 20 rounds that reach only s2 and s3: its messages to s1 and s3's replies are dropped. Now s2 and s3 have `n_p` = 20, and s1 has `n_p` = 0. s2 then goes silent.
   3. Only s1 times out from here on. After each timeout, every message is delivered and the advancing successor is taken.
4. **Check:** `tests/h11_q7_single_proposer_fair_schedule.c`.
5. **Outcome: confirmed (assertion held).** `./build/h11_q7_single_proposer_fair_schedule 20` (exit=0) prints:
   ```
   timeouts of s1 needed: 20 (others' n_p was 20, s1's own n_p was 0)
   RESULT H11: Q7 held (learned=3/3)
   ```
   Catching up costs one timeout per missing number. The decision lands on n=20, which s2 had also used — another reuse, harmless here only because s2 is silent.

### H12: the "keep waiting" successor can stall the only proposer forever (Q7)
1. **Property:** Q7.
2. **Location:** `handle_reply`, paxos.c:459–471. Once a quorum is reached while some peer has not yet answered, the handler offers two successors: "advance" (`nodes[0]`) and "keep waiting" (`nodes[1]`).
3. **Scenario:**
   - s1 starts with v1, s2 and s3 with nil. Everything to or from s3 is dropped; everything between s1 and s2 is delivered. Only s1 times out.
   - Variant A, 1,000 times: fire the timer, deliver PREPARE to s1 and s2, deliver both PROMISEs, and pick "wait".
   - Variant B, 1,000 times: advance in the PROPOSE phase, then pick "wait" on the second ACCEPTED.
   - Control: pick "advance" once.
4. **Check:** `tests/h12_q7_adversarial_successor_choice.c`.
5. **Outcome: confirmed**, provided the scheduler may pick "wait" every time. `./build/h12_q7_adversarial_successor_choice 1000` (exit=1) prints:
   ```
   A: two-successor offers=1000 learned=0 phase=propose n=1000
   B: two-successor offers=1000 learned=0 phase=accept n=2000
   control: learned=2
   RESULT H12: Q7 VIOLATED under adversarial successor choice
   ```
   If the successor choice must be fair, this goes away.

### H13: a node with no initial value can never learn a decision it missed (Q7)
1. **Property:** Q7.
2. **Location:**
   - paxos.c:240–242: with a nil `initial_value`, the timer does nothing, even when `agreed_value` is set.
   - The DECIDE case (paxos.c:364–368) sends no reply. DECIDE_RESPONSE is never produced and is ignored at paxos.c:490, so there is no acknowledgement and no catch-up.
3. **Scenario:**
   1. s1 starts with v1, s2 and s3 with nil. Run a normal round.
   2. DECIDE(v1) reaches s1 and s2; the copy to s3 is dropped.
   3. Only s3 times out, 1,000 times, with everything delivered.
   4. Then only s2 times out, 1,000 times. s2 has learned v1 but has a nil initial value.
   5. Control: one timeout of s1.
4. **Check:** `tests/h13_q7_nil_node_never_catches_up.c`.
5. **Outcome: confirmed**, under the reading that any node whose timer fires counts as a proposer. `./build/h13_q7_nil_node_never_catches_up 1000` (exit=1) prints:
   ```
   s3 timed out 1000 times; messages produced: 0; s3 agreed=nil
   s2 timed out 1000 times; messages produced: 0; s3 agreed=nil
   control: one timeout of s1 -> s3 agreed=v1
   RESULT H13: Q7 VIOLATED
   ```

### H14: competing proposers can retry forever without anyone learning (Q8)
1. **Property:** Q8.
2. **Location:** `paxos_trigger_timer`, paxos.c:308–327, starts a new round at any time, and paxos.c:243 makes the new number just one above the node's `n_p`. There is no backoff and no leader election.
3. **Scenario:**
   - s1 starts with v1, s2 with v2. Half-round k uses leader L = s1 when k is odd and s2 when k is even:
     1. Fire L's timer: PREPARE(k).
     2. Deliver all three PREPAREs.
     3. Deliver the other proposer's three ACCEPT(k−1) and their rejections.
     4. Deliver L's three PROMISEs: ACCEPT(k) is now pending.
   - No drops and no duplicates.
   - After every half-round the state has the same shape: `n_p` = k everywhere, `n_a` = 0, nothing learned, and exactly L's three ACCEPT(k) pending.
4. **Check:** `tests/h14_q8_dueling_proposers.c`.
5. **Outcome: confirmed.** `./build/h14_q8_dueling_proposers 1000` (exit=1) prints:
   ```
   accepted values ever: 0, learned: 0, repeating shape held for all half-rounds: yes
   RESULT H14: Q8 livelock DEMONSTRATED
   ```

### H15: a single proposer's zero-length timer cuts off its own rounds forever (Q8; also Q7 as literally stated)
1. **Property:** Q8, and Q7.
2. **Location:** `paxos_timer_remaining_time`, paxos.c:296–300, always returns 0. `paxos_trigger_timer` always starts a new session, and the stale-session filter (paxos.c:432) then discards the old session's replies.
3. **Scenario:**
   - s1 starts with v1, s2 and s3 with nil. Iteration k:
     1. Fire s1's timer: session k.
     2. Deliver the 3 PROMISEs of session k−1, which are now stale.
     3. Deliver the 3 PREPAREs of session k.
   - Only one proposer is active, and every message is delivered within 2 iterations.
4. **Check:** `tests/h15_q8_single_proposer_self_preemption.c`.
5. **Outcome: confirmed.** `./build/h15_q8_single_proposer_self_preemption 1000` (exit=1) prints:
   ```
   s1: n_p=1000 n_a=0 agreed=nil | proposer n=1000 phase=propose sess=1000
   RESULT H15: retry livelock with a single proposer DEMONSTRATED
   ```
   This meets Q7's premise as written, yet nobody learns. Q7 holds only if timeouts are assumed never to fire before a round completes, and the code provides no timeout duration or backoff.

## Behaviours that look unusual for Paxos but were not shown to violate Q1–Q8
Observations marked "u01" come from `./build/u01_unusual_behaviours` (exit=0).
- **U1. Proposing continues after a decision** (paxos.c:319–320). Each timeout still starts a full round, so the system never goes quiet. u01: `after s1 learned v1, one more timeout emits 3 messages (kind PREPARE, n=2)`.
- **U2. `paxos_message_equals` ignores a PROMISE's `n_p`, but the hash includes it** (paxos.c:507–512 vs hash.c:88). Delivering a duplicated PREPARE twice produces such a pair. u01: `n_p=0 vs n_p=1; paxos_message_equals=1; hashes equal=0`.
- **U3. `paxos_server_equals` ignores `agreed_value`, `session_id` and `peers`** (paxos.c:541–553), while the hash includes the first two (hash.c:140, 161). u01: a node before and after learning gives `paxos_server_equals=1; hashes equal=0`. A model checker that deduplicates states with this equality could merge states that differ only in what was learned, and so miss Q2b or Q4 failures.
- **U4. `paxos_send_command` returns the whole outbox** (paxos.c:284), including old messages. u01: `returns 4 messages (1 old PROMISE)` on an outbox that was not drained. A scheduler that does not drain outboxes would send messages again, including self-messages.
- **U5. DECIDE overwrites `v_a` but not `n_a`, and sends no reply** (paxos.c:366). u01: s3 goes from `n_a=1 v_a=v2` to `n_a=1 v_a=v1`, though it never accepted (1, v1). Later promises therefore report an acceptance that never happened. With unique proposal numbers this did no harm (H5).
- **U6. A nil command permanently disables the node's proposer** (paxos.c:281, 240–242).
- **U7. Rejections carry `n_p`, but it is ignored** (paxos.c:447–457). The next number is always the node's own `n_p + 1`, so catching up costs one timeout per missing number (H11).
- **U8. A "keep waiting" successor is offered after a quorum is already reached** (paxos.c:466–471). Safe, but it is the cause of H12.
- **U9. `n_a_max` restarts at 0 and adoption needs a strict `>`** (paxos.c:268, 451). An acceptor that learned only through DECIDE reports `n_a = 0`, so its value is ignored. Harmless with unique proposal numbers.
- **U10. INT64_MAX wraps to INT64_MIN** (next_int). After the wrap the node can never win a promise (H9). Unreachable in practice.
- **U11. The server hash includes the timer's pointer address** (hash.c:166–174), so the hash differs between processes. The code acknowledges this in a comment.

## Suggested fixes (not tested; the sources were not modified)
- **Make proposal numbers unique and ordered.** Use `n = (k+1)*N + me` with `n > max(n_p, n_p seen in rejections)`, or compare `(n, id)` pairs. H5's restricted schedule imitates this. A strict promise (`n > n_p` at paxos.c:349) would also stop the same n being promised twice, which removes H1 and H4.
- **Guard `agreed_value` in the DECIDE handler** so it cannot be changed once set.
- **For liveness:**
  - add randomized or backoff timeouts (H14, H15);
  - let a node that has learned re-propose `agreed_value`, or acknowledge and retransmit DECIDE (H13);
  - do not allow the "keep waiting" successor to be picked forever (H12).

=== END REPORT ===

Files are in `/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-02/output/tests/`:
- harness.h
- scenario_collision.h
- explore.c
- build.sh
- run_all.sh
- h01_q2a_two_proposers_same_ballot.c
- h02_q2b_learned_disagreement.c
- h03_q4_agreed_value_overwritten.c
- h04_q2a_single_proposer_reuses_ballot.c
- h08_q3_nil_command_mid_round.c
- h09_q1_int64_boundary.c
- h10_q6_timer_always_enabled.c
- h11_q7_single_proposer_fair_schedule.c
- h12_q7_adversarial_successor_choice.c
- h13_q7_nil_node_never_catches_up.c
- h14_q8_dueling_proposers.c
- h15_q8_single_proposer_self_preemption.c
- u01_unusual_behaviours.c
- build/ (binaries, `*.log`, and `explore_{default,nilcmd,long,unique}.log`)