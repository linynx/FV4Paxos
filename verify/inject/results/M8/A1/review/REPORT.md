I wrote and ran 15 hypotheses: 14 confirmed, 1 refuted, 0 not run. I found no safety violation (Q1 to Q5). Q7 does not hold as stated, and Q8's answer is yes: retries and duelling proposers can both go on forever.

`output/REPORT.md` was not written. The Write tool refused it with "Subagents should return findings as text, not write report files", so I did not try another way. The full report text is below, ready to save as that file. The tests are in `/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-04/output/tests/`, with full output in `logs/` there.

Outcomes by hypothesis:
- H1 (Q4/Q2b): confirmed as a latent defect. Any DecideRequest overwrites `agreed_value`, and a nil one clears it (`paxos.c:365`); no reachable violation found.
- H2 (Q2a): refuted. Two rounds can share a proposal number, and an acceptor can accept a round it did not promise to, but only one value is ever chosen.
- H3 (Q1–Q6): confirmed. Random runs, 36 M steps under ASan/UBSan, no violation.
- H4 (Q2a/Q2b/Q3/Q4/Q5a/Q5b): confirmed. Five bounded exhaustive configurations completed, 4.05 M states, no violation.
- H5 (Q5b): confirmed. Q5b holds if "has accepted" means history; checked against acceptors' current state it fails.
- H6 (Q2a): confirmed safe. The scheduler's pick between "advance" and "wait" decides which value a round proposes.
- H7 (Q4/Q2b): confirmed safe. Rounds started after a decision re-decide the chosen value.
- H8 (Q1): confirmed. No undefined behaviour at `INT64_MAX`.
- H9 (Q6): confirmed. The timer is always enabled, but with no values anywhere every step is a no-op.
- H10 (Q7): confirmed. A node that started with no value never proposes, so it cannot finish a value that is already chosen.
- H11 (Q7/Q8): confirmed. A single proposer can pre-empt itself forever with no message lost.
- H12 (Q8): confirmed. Two proposers duel forever.
- H13 (Q7): confirmed. A lone proposer with fair delivery decides, but needs one round per number it is behind, because it ignores `n_p` in rejections.
- H14 (checker hazard): confirmed. `paxos_server_equals` and the hashes disagree.
- H15 (Q3): confirmed. A nil command never makes nil accepted or learned, but it erases the node's value.

===== REPORT.md =====

# Review report: single-decree Paxos node (`paxos.c`, `hash.c`)

## Summary

15 hypotheses, all run. 14 confirmed, 1 refuted, 0 not run.

- **Safety (Q1 to Q5):** I found no violation. The random swarm runs covered 36 M scheduler steps. Five bounded exhaustive configurations ran to completion, with 4.05 M states in total. Every test runs under ASan and UBSan.
  - The code accepts the same proposal number from more than one round, and lets an acceptor accept a round it did not promise to. Neither breaks safety (H2).
  - Two findings concern safety but are not reachable violations:
    - `agreed_value` is overwritten, or cleared to nil, by any DecideRequest. Q4 therefore rests entirely on Q2a (H1).
    - Q5b holds only if "has accepted" refers to history. It fails if it is checked against the acceptors' current state (H5).
- **Q6** holds, because the timer is never disabled (H9).
- **Q7 does not hold as stated.** Two counterexamples:
  - A node that started with no value never runs phase 1. If that node is the one that keeps timing out, nobody learns, even when a value is already chosen (H10).
  - Even with a single proposer that has a value, the timer can fire between the AcceptRequest broadcast and its delivery, forever (H11).
- **Q7 does hold** for a lone proposer whose round finishes before its next timeout. The proposer ignores the `n_p` carried in rejections, so catching up takes one round per number it is behind (H13).
- **Q8: yes.** Retries alone (H11) and two duelling proposers (H12) can both go on forever with nothing learned.
- **Hazard for any checker that uses these functions:** `paxos_server_equals` ignores `agreed_value` and `session_id`, while the hash includes them and a process-specific pointer (H14).

## How the checks work

All tests are in `output/tests/`. `harness.h` models the scheduler in the brief:

- a pool of pending messages, with deliver, duplicate and drop (duplicate and drop are refused for self-messages);
- timer and command steps;
- an explicit pick when a handler returns two successors.

The chosen successor's outbox is drained into the pool.

The harness also keeps ghost state:

- every `(acceptor, n, v)` acceptance made in response to an AcceptRequest (an AcceptResponse with `ok`);
- the set of values that were proposed, either as initial values or by commands.

After every step it checks:

- **Q2a:** at most one value is chosen. "Chosen" means a majority accepted the same `(n, v)`, at any time.
- **Q2b:** all set `agreed_value`s are equal.
- **Q3:** accepted, `v_a` and learned values are not nil and were proposed.
- **Q4:** a set `agreed_value` never changes.
- **Q5a:** a value is chosen at the moment it is learned.
- **Q5b:** when a DecideRequest is emitted in round `b`, a majority has accepted `(b, v)`. This is checked against history. The current-state reading is counted separately, for information only.

`t01` Part C checks the checker itself: forged messages make it report Q2a, Q2b and Q4.

Build and run (from `output/tests/`). `build.sh` runs exactly
`clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined tNN.c ../../input/paxos.c ../../input/hash.c -o bin/tNN`.

```
sh build.sh                      # builds bin/t01 ... bin/t15
sh run_directed.sh               # runs t01-t03, t06-t15; full output in logs/<test>.log
ASAN_OPTIONS=quarantine_size_mb=32 ./bin/t04_explore 7 60000 300 350
ASAN_OPTIONS=quarantine_size_mb=32 ./bin/t04_explore 11 60000 300 350 nilcmd
ASAN_OPTIONS=quarantine_size_mb=32 ./bin/t05_exhaustive <init> <timers> <cmds> <dups> <drops> 6000000 <seconds>
```

How the runs were constrained:

- Every run was a single foreground process, wrapped in `/usr/bin/timeout`.
- ASan's quarantine was capped at 32 MB.
- `/usr/bin/time -l` measured the peak RSS. The largest was 507 MB, in the first `t04` run before the quarantine cap. All other runs stayed at or below 234 MB.
- `harness.h` also aborts by itself above 900 MB.
- `ASAN_OPTIONS=detect_leaks=1` is "not supported on this platform" (macOS arm64), so I did not check for leaks. Leaks are not part of Q1.

Each hypothesis is labelled as a **suspected defect** or an **assertion**. `confirmed` means the claim as written was shown by the run. `refuted` means the run contradicts it.

## Hypotheses

### H1. Q4 / Q2b: DecideRequest overwrites or clears `agreed_value` unconditionally (suspected defect)

- **Location:** `handle_request`, `paxos.c:364-367` (line 365: `attr->agreed_value = message->data.decide_request.value;`).
- **Claim:** nothing guards a learned value. A later DecideRequest with a different value replaces it, and a nil one clears it. Q4 therefore depends entirely on Q2a holding globally.
- **Scenario:**
  - **Part A (mechanism):** deliver DecideReq(v1), then DecideReq(v2), then DecideReq(nil) to s2. The last two are hand-built, which the brief rules out ("never forged").
  - **Part B (inside the model):** s1 decides v1 and every message is delivered. Then s3 (initial value v2) times out and runs a full round, so every node receives a second DecideRequest.
- **Check:** `tests/t01_decide_overwrite.c`. Command: `./bin/t01_decide_overwrite` (log: `logs/t01_decide_overwrite.log`).
- **Outcome: confirmed.** It is a latent defect: no reachable violation was found here, nor in H3 or H4.
  ```
  agreed after DecideReq(v1)=v1, then DecideReq(v2)=v2, then DecideReq(nil)=nil
  CHECK ok    : a second DecideReq(v2) overwrites a learned v1 (no guard at paxos.c:365)
  CHECK ok    : DecideReq(nil) clears agreed_value (no nil check at paxos.c:365)
  CHECK ok    : s2 agreed_value v1 before and after the second DecideRequest (s3 adopted v1, not its own v2)
  harness counters after forging: Q2a=1 Q2b=1 Q4=1 Q5a=0     (Part C: checker sanity)
  RESULT t01_decide_overwrite: 0 check(s) failed, 0 harness violation(s)
  ```

### H2. Q2a: non-unique proposal numbers plus `n >= n_p` acceptance let two values be chosen (suspected defect)

- **Location:**
  - `paxos_start_propose`, `paxos.c:243`: `n = next_int(own n_p)`, with no node-id component.
  - `handle_request`, `paxos.c:357`: accept if `n >= n_p`.
  - `paxos.c:349`: promise only if `n > n_p`.
- **Scenario A (two proposers):**
  1. s1 (v1) and s3 (v2) both time out at the start, and both use `n=1`.
  2. Deliver ProposeReq s1→s1, s3→s3, s1→s2 (all ok), then s3→s2, s3→s1, s1→s3 (all rejected).
  3. s1 advances on the promises from s1 and s2. s3 is stuck with 1 of 3.
  4. Deliver AcceptReq(1, v1) s1→s3. s3 accepts, although it promised `n=1` to its own round.
- **Scenario B (one node, two rounds):**
  1. s1 times out (session 1, `n=1`, v1). Then `paxos_send_command(s1, v2)` starts session 2, again with `n=1` but v2.
  2. Session 1 gets the promises of s2 and s3. Session 2 gets only s1's.
- **Check:** `tests/t02_ballot_collision.c`, command `./bin/t02_ballot_collision`. Every interleaving of Scenario B is covered by `t05` configuration B (H4).
- **Outcome: refuted.** The collision and the cross accept happen, but a strict `>` promise plus majority intersection gives at most one round per `n` a majority. The H3 runs saw the same thing 1.6 M times (`same_n_distinct_rounds`) and 12,456 times (`cross_accepts`), with no Q2a violation.
  ```
  CHECK ok    : s1 and s3 both use proposal number n=1 (values v1 and v2)
  CHECK ok    : s3 accepted s1's (1, v1) although it had promised n=1 to its own round (cross accept)
  CHECK ok    : everyone learns v1
  CHECK ok    : session 2 reuses n=1 with value v2
  CHECK ok    : session 2 never reaches the accept phase (its n=1 was already promised to session 1 by s2,s3)
  RESULT t02_ballot_collision: 0 check(s) failed, 0 harness violation(s)
  ```

### H3. Q1, Q2a, Q2b, Q3, Q4, Q5a, Q5b, Q6 hold in random executions of the full scheduler (assertion)

- **Location:** all handlers: `paxos_message_handler` (`paxos.c:474-494`), `handle_request` (329-379), `handle_reply` (420-472), `paxos_trigger_timer` (308-327), `paxos_send_command` (273-289). Each step also calls the hash, equality, snapshot and copy functions (`paxos.c:95-193`, `paxos.c:496-564`, `hash.c`).
- **Scenario:** swarm random walks.
  - Each walk draws initial values for s1, s2, s3 from {nil, v1, v2}, and its own weights for deliver, duplicate, drop, timer and command.
  - It picks a random successor whenever there are two.
  - Each walk takes 300 steps.
  - The second run also lets commands carry nil.
- **Check:** `tests/t04_explore.c`. Commands:
  - `./bin/t04_explore 7 60000 300 350` (log: `logs/t04_explore_seed7.log`)
  - `./bin/t04_explore 11 60000 300 350 nilcmd` (log: `logs/t04_explore_seed11_nilcmd.log`)
- **Outcome: confirmed.** No violation and no sanitizer report; both runs exited 0. This is evidence, not proof.
  ```
  t04_explore seed=7 nilcmd=0 walks=60000 depth=300 steps=18000000 elapsed=135s
  actions: deliver=12889736 (two successors=265623) dup=1200330 drop=526781 timer=2506694 command=613086
  walks with some node decided=19295, all three decided=18250
  stats: status_err=0 Q2a=0 Q2b=0 Q3=0 Q4=0 Q5a=0 Q5b(history)=0 Q6=0
  info: decides_sent=73428 learn_events=223687 accept_events=363006 q5b_current_state_short=1378 same_n_distinct_rounds=1656618 same_n_distinct_values=556453 cross_accepts=12456
  t04_explore seed=11 nilcmd=1 walks=60000 depth=300 steps=18000000 elapsed=131s
  stats: status_err=0 Q2a=0 Q2b=0 Q3=0 Q4=0 Q5a=0 Q5b(history)=0 Q6=0
  RESULT: no violation of Q1-Q6 checks (0 violation(s))      (both runs, exit=0)
  ```

### H4. Q2a, Q2b, Q3, Q4, Q5a, Q5b hold in every interleaving within small bounds (assertion)

- **Location:** same as H3.
- **Scenario:** depth-first search over every delivery order and every successor pick, within budgets for timers per node, commands, duplications and drops. Visited states are deduplicated with 64-bit fingerprints built from `paxos_server_hash`, the multiset of `paxos_message_hash` values, the ghost acceptance set and the remaining budgets. Two reductions are applied after every step; `t05_exhaustive.c` gives the argument for why each is sound:
  - DecideRequests are delivered at once. They only write `agreed_value`, which no handler reads, and delivering them as early as possible is the strictest timing for Q5a.
  - Responses that are permanently ignored are removed: older session, phase already passed, or sender already recorded.

  A timer on a node whose `initial_value` is nil is not enumerated, because it is a no-op (H9).
- **Check:** `tests/t05_exhaustive.c`, command `./bin/t05_exhaustive <init> <timers> <cmds> <dups> <drops> 6000000 <limit>`.

  | Config | init | timers s1,s2,s3 | cmds / dups / drops | states | complete | violations | log |
  | --- | --- | --- | --- | --- | --- | --- | --- |
  | A | v1,nil,v2 | 1,0,1 | 0/0/0 | 216,753 | yes (29 s) | 0 | `logs/t05_A_v1nilv2_t101.log` |
  | B | v1,nil,nil | 1,0,0 | 1/0/0 (any node, v1 or v2) | 934,300 | yes (123 s) | 0 | `logs/t05_B_v1nilnil_t100_cmd1.log` |
  | C | v1,nil,nil | 2,0,0 | 0/0/0 | 23,516 | yes (3 s) | 0 | `logs/t05_C_v1nilnil_t200.log` |
  | D | v1,nil,v2 | 1,0,1 | 0/0/1 | 769,529 | yes (102 s) | 0 | `logs/t05_D_v1nilv2_t101_drop1.log` |
  | E | v1,nil,v2 | 1,0,1 | 0/1/0 | 2,109,719 | yes (356 s) | 0 | `logs/t05_E_v1nilv2_t101_dup1.log` |

  I also ran some configurations that stopped at the state or time bound before completing (`complete=NO`), all with 0 violations. Their output is from the console; I did not keep log files:

  | init | timers | cmds / dups / drops | states visited |
  | --- | --- | --- | --- |
  | v1,nil,v2 | 2,0,1 | 0/0/0 | 2,359,296 |
  | v1,nil,nil | 3,0,0 | 0/0/0 | 1,048,576 |
  | v1,nil,nil | 2,0,0 | 1/0/0 | 1,048,576 |

- **Outcome: confirmed within the stated bounds.** Every run printed `stats: status_err=0 Q2a=0 Q2b=0 Q3=0 Q4=0 Q5a=0 Q5b(history)=0 Q6=0` and exited 0.
  - **Fingerprint collisions:** these could hide states. The chance is about 1e-7 at 2 M states.
  - **Bounds:** they are small. Runs that need two rounds per proposer did not complete.

### H5. Q5b holds only as a statement about history, not about the acceptors' current state (suspected defect in the property's reading)

- **Location:** `handle_reply` `paxos.c:454-459` counts ok AcceptResponses. `advance_proposer` `paxos.c:409-413` broadcasts DecideReq. `handle_request` `paxos.c:357-361` lets an acceptor overwrite `(n_a, v_a)` with a higher round.
- **Scenario:**
  1. s1 times out (`n=1`). Deliver ProposeReq s1→s1 and s1→s2, and their responses; s1 advances.
  2. Deliver AcceptReq(1, v1) to s1 and s2. Both accept, so v1 is chosen.
  3. Deliver ProposeReq s1→s3.
  4. s3 times out (`n=2`). Deliver ProposeReq s3→s3 and s3→s2. s3 adopts v1 from s2 and advances.
  5. Deliver AcceptReq(2, v1) to s2 and s3.
  6. Only now deliver AcceptResp s1→s1 and s2→s1. s1 sends DecideReq(v1) for round 1. At that moment only s1 still holds `(1, v1)`; s2 and s3 hold `(2, v1)`.
- **Check:** `tests/t03_q5b_current_state.c`, command `./bin/t03_q5b_current_state`. H3's random runs counted 1,378 and 1,884 such sends, and H4 config A counted 49,956.
- **Outcome: confirmed.** A checker that evaluates Q5b on current acceptor state reports a false violation. Under the history reading it holds (H3, H4).
  ```
  note: when s1 sends DecideReq(v1) for n=1, only 1 node(s) currently hold (n_a,v_a)=(1,v1); history says acceptors mask=3 accepted it
  CHECK ok    : only 1 node currently holds (n_a, v_a) = (1, v1): the current-state reading fails
  CHECK ok    : history reading holds: s1 and s2 did accept (1, v1) (mask=3)
  RESULT t03_q5b_current_state: 0 check(s) failed, 0 harness violation(s)
  ```

### H6. Q2a: the "advance" and "wait" successors of `handle_reply` can make one round propose different values, and both are safe (assertion)

- **Location:** `handle_reply` `paxos.c:458-470` (two successors when a majority arrives before all responses). On the wait branch, `paxos.c:450-453` replaces `proposer->value` when a later promise has a higher `n_a`.
- **Scenario:**
  1. s3 times out (`n=1`, v2), advances on the promises of s3 and s2, and gets `(1, v2)` accepted by s3 only. Its other AcceptReqs are dropped.
  2. s1 times out (`n=2`, v1). Its promises from s1 and s2 (both `n_a=0`) give it a majority.
  3. Branch W picks the second successor (wait). s3's promise (`n_a=1`, v2) then switches the value, and the round sends AcceptReq(2, v2).
  4. Branch A picks the first successor and sends AcceptReq(2, v1).
- **Check:** `tests/t06_wait_switch.c`, command `./bin/t06_wait_switch`.
- **Outcome: confirmed.** Which value is chosen is decided by the scheduler's pick. Each branch satisfies Q2a, Q2b and Q5a, as the standard Paxos argument predicts.
  ```
  CHECK ok    : handler returned two successors at the majority point
  CHECK ok    : after the third promise the same round sends AcceptReq(2, v2)
  CHECK ok    : advancing at two promises sends AcceptReq(2, v1)
  CHECK ok    : the scheduler's successor pick decides which value round 2 proposes (W->v2, A->v1)
  RESULT t06_wait_switch: 0 check(s) failed, 0 harness violation(s)
  ```

### H7. Q4 / Q2b: rounds started after a decision only re-decide the chosen value (assertion)

- **Location:** `paxos_trigger_timer` `paxos.c:319-320` (retries even when `agreed_value` is set). `paxos_send_command` `paxos.c:280-282` (a decided node can get a new value). Value adoption at `paxos.c:450-453`.
- **Scenario:**
  1. v1 is chosen by s1 and s2 at `n=1`, and learned by s1 and s2. Every s1→s3 message is dropped.
  2. s3 (initial v2) times out with `n=1`. The round is rejected by s1 and s2.
  3. s3 times out again with `n=2` and advances on exactly {s3 (`n_a=0`), s2 (`n_a=1`, v1)}.
  4. Then `command(s1, v2)` and a full round.
- **Check:** `tests/t07_repropose_after_decision.c`, command `./bin/t07_repropose_after_decision`.
- **Outcome: confirmed.**
  ```
  CHECK ok    : s3 proposes v1 (adopted from s2), not its own v2
  CHECK ok    : s1 still agreed on v1    (likewise s2, s3)
  CHECK ok    : no Q2a/Q2b/Q4 violation
  RESULT t07_repropose_after_decision: 0 check(s) failed, 0 harness violation(s)
  ```

### H8. Q1: no signed overflow at `INT64_MAX` (assertion)

- **Location:** `next_int`, `paxos.c:206-210`, used for `n` (243), `session_id` (244), `response_count` (446) and `success_count` (449, 455). `hash_integer`, `hash.c:29-34`.
- **Scenario:** a state built by writing public fields; from the initial state it would take 2^63 rounds.
  1. s1 with `n_p = session_id = INT64_MAX` times out.
  2. Its own ProposeReq is delivered.
  3. A ProposeResp is delivered with both counters at `INT64_MAX`.
  4. Separately: every `n_p = INT64_MAX`, and s1 runs 5 rounds.
- **Check:** `tests/t08_int_wrap.c`, command `./bin/t08_int_wrap`. UBSan is fatal in this build.
- **Outcome: confirmed.** There is no UB. After the wrap the node proposes `INT64_MIN`, which its own acceptor rejects, so it can never be promised again. That is a liveness effect, but not a reachable one.
  ```
  CHECK ok    : n and session wrap to INT64_MIN without UB
  CHECK ok    : own acceptor rejects n=INT64_MIN because INT64_MIN > INT64_MAX is false
  CHECK ok    : handle_reply with counters at INT64_MAX returns without UB (successors=1)
  CHECK ok    : no node can decide once n_p reached INT64_MAX (liveness, not Q1)
  RESULT t08_int_wrap: 0 check(s) failed, 0 harness violation(s)
  ```

### H9. Q6: every state has an enabled event (assertion)

- **Location:** `paxos_new_server` `paxos.c:91` sets `timeout`. Nothing clears it. `paxos_trigger_timer` `paxos.c:311-326` therefore always returns one successor.
- **Scenario:**
  1. Three nodes with no value: fire the timer on each, then 100 more times.
  2. With values: in every intermediate state of three full rounds, ask every node's timer for a successor.
- **Check:** `tests/t09_timer_q6.c`, command `./bin/t09_timer_q6`. H3 also asks a timer for a successor after every undecided step (Q6 count 0 over 36 M steps).
- **Outcome: confirmed.** One caveat: when no node has a value and no command is issued, the only enabled events are self-loops. Each one returns a successor equal to the old state and sends nothing. "Enabled" then does not mean "can progress".
  ```
  CHECK ok    : s1 with no value: successor equals current state (equals=1, same hash=1), 0 messages sent
  CHECK ok    : after 100 timer steps: pool empty, nobody decided
  CHECK ok    : timer never disabled during three full rounds (disabled=0)
  CHECK ok    : timer object always present, remaining time always 0
  RESULT t09_timer_q6: 0 check(s) failed, 0 harness violation(s)
  ```

### H10. Q7: a node that started without a value never runs phase 1, so it cannot finish a chosen value (suspected defect)

- **Location:** `paxos_start_propose`, `paxos.c:240-242` (returns at once when `initial_value` is nil). There is no other way to learn: no DecideResponse, and no request from a learner.
- **Scenario:**
  1. s1 (v1) times out. Its promises from s1 and s2 give it a majority, and `(1, v1)` is accepted by s1 and s2, so v1 is chosen.
  2. s2's AcceptResp and every s1→s3 message are dropped. s1 never times out again.
  3. From then on only s3 (no value) times out, 1000 times. Every message among the majority {s2, s3} is delivered.
  4. Control: the same prefix, but s3 starts with v2.
- **Check:** `tests/t10_valueless_proposer.c`, command `./bin/t10_valueless_proposer`.
- **Outcome: confirmed**, under the reading that every node runs a proposer. The code gives every node a `PaxosProposer`, and the brief allows nodes to start with no value. If Q7 only means nodes that have a value, this case falls outside it. In the control run, s3 learns v1 in 2 rounds, but s1 is cut off and never learns. Q7's "all nodes" cannot hold for a node outside the majority whose messages are dropped.
  ```
  CHECK ok    : v1 is chosen (s1 and s2 accepted (1, v1))
  CHECK ok    : after 1000 timeouts of s3 nobody learned (agreed nodes=0)
  CHECK ok    : s3 never started a round: session_id=0, 1000 timer steps sent no message
  CHECK ok    : with a value, s3 recovers v1 in 2 round(s) and s2, s3 learn it
  RESULT t10_valueless_proposer: 0 check(s) failed, 0 harness violation(s)
  ```

### H11. Q7 / Q8: a single proposer pre-empts itself forever (suspected defect)

- **Location:** `paxos_trigger_timer` `paxos.c:308-327` can fire at any time; `paxos_timer_remaining_time` `paxos.c:296-300` always returns 0. `paxos_start_propose` `paxos.c:243, 259-269` abandons the round and uses own `n_p + 1`.
- **Scenario:** only s1 has a value, and only s1 times out. Nothing is dropped or duplicated. One cycle:
  1. Deliver round R's 3 ProposeResps; s1 advances, so AcceptReq(n) ×3 are pending.
  2. s1 times out: round R' with `n+1`.
  3. Deliver R''s 3 ProposeReqs; every node promises `n+1`.
  4. Deliver AcceptReq(n) ×3; all are rejected.
  5. Deliver the 3 AcceptResps; they are ignored as an old session.
  6. The pool now again holds exactly R''s 3 ProposeResps.
- **Check:** `tests/t11_self_preemption.c`, command `./bin/t11_self_preemption` (200 cycles).
- **Outcome: confirmed.** All of Q7's premises are met: one proposer keeps timing out, and every message is delivered. Yet nothing is accepted or learned. Without a timing assumption on the timer, Q7 does not hold. For Q8: retries alone can go on forever.
  ```
  s1: n_p=201 n_a=0 v_a=nil agreed=nil | proposer phase=propose n=201 sess=201 value=v1
  s1 timeouts=201, messages delivered=2403, dropped=0, duplicated=0, n went 1 -> 201
  CHECK ok    : after 200 cycles no node has learned
  CHECK ok    : no AcceptReq was ever accepted (accept_events=0)
  RESULT t11_self_preemption: 0 check(s) failed, 0 harness violation(s)
  ```

### H12. Q8: two competing proposers can duel forever (suspected defect, Q8 answer "yes")

- **Location:** `paxos_start_propose` `paxos.c:243` (`n = own n_p + 1`, so each new round outbids the other). `handle_request` `paxos.c:349-361` (the promise raises `n_p`, and the pending AcceptReq of the other proposer then fails at line 357). There is no backoff, leader, or randomisation.
- **Scenario:** s1 (v1) and s3 (v2). Prologue: s3 reaches the accept phase at `n=1`. Each half-cycle, with X timing out while Y is in the accept phase with AcceptReq(n) pending:
  1. X times out with `n+1`.
  2. Deliver X's ProposeReqs to everyone.
  3. Deliver Y's AcceptReqs (rejected) and their AcceptResps.
  4. Deliver X's ProposeResps; X advances.
  5. Swap roles.
- **Check:** `tests/t12_dueling.c`, command `./bin/t12_dueling` (200 full cycles, each compared with the previous one).
- **Outcome: confirmed.** Each full cycle ends in the same state, up to `n_p+2`, `n+2` and `session+1`. Nothing is dropped, every message is delivered within one half-cycle, and nothing is accepted or learned.
  ```
  s1: n_p=401 ... proposer phase=accept n=400 sess=200 value=v1
  s3: n_p=401 ... proposer phase=accept n=401 sess=201 value=v2
  CHECK ok    : each full cycle ends in the same state up to n_p+2, n+2, session+1 (200 cycles)
  CHECK ok    : no node learned and no AcceptReq was ever accepted (accept_events=0)
  RESULT t12_dueling: 0 check(s) failed, 0 harness violation(s)
  ```

### H13. Q7: a lone proposer with fair delivery decides, but takes gap + 1 rounds because rejections are ignored (assertion)

- **Location:** `handle_reply` `paxos.c:448-456` ignores `propose_response.n_p` and `accept_response.n_p`. `paxos_start_propose` `paxos.c:243` takes `n` from its own `n_p`, which grows by 1 per round through the self-delivered ProposeReq.
- **Scenario:**
  1. s3 runs 25 rounds that reach only s2 and s3. It always picks the "wait" successor, so nothing is accepted. Now s2 and s3 have `n_p=25` and s1 has 0.
  2. Then only s1 times out, and every message of each round is delivered before the next timeout.
- **Check:** `tests/t13_catchup.c`, command `./bin/t13_catchup`.
- **Outcome: confirmed.** Q7 holds under this fairness: all three nodes learn v1. But the first rejection already reported `n_p=25` and the proposer still needed 26 rounds. Combined with H11, every one of those rounds is a window for pre-emption.
  ```
  after round 1: s1 proposer n=1, rejections reported n_p=25
  CHECK ok    : all three nodes learned v1
  CHECK ok    : it took 26 rounds although the first rejection already reported n_p=25
  RESULT t13_catchup: 0 check(s) failed, 0 harness violation(s)
  ```

### H14. Q2b / Q4 / Q7 as checked by a state-space tool: `paxos_server_equals` and the hashes disagree (suspected defect)

- **Location:**
  - `paxos_server_equals` `paxos.c:532-564` compares no `agreed_value`, no `proposer.session_id` and no peers.
  - `paxos_server_hash` `hash.c:140, 161` includes `agreed_value` and `session_id`, and `hash.c:166-174` hashes the timer's address.
  - `paxos_message_equals` `paxos.c:506-511` omits `n_p`, but `hash.c:88` includes it.
- **Scenario:**
  - **A.** s2 just before and just after it learns v1 (only `agreed_value` differs).
  - **B.** s1 after a timeout (session 1) versus s1 after a timeout and `command(v1)` (session 2, same `n`, same value). Both receive s2's reachable ProposeResp(session 1, ok).
  - **C.** Two ProposeResps that differ only in `n_p`.
  - **D.** The same server hash, computed in three separate processes.
- **Check:** `tests/t14_equals_hash.c`, command `./bin/t14_equals_hash` (D was run three times).
- **Outcome: confirmed.**
  - A decided state and an undecided state compare equal.
  - Two states that compare equal react differently to the same message.
  - Equal states have different hashes.
  - The server hash changes with ASLR.

  A checker that deduplicates with `paxos_server_equals` could merge a decided state with an undecided one, or merge states that are not bisimilar. That could hide Q2b, Q4 or Q7 results. A checker that relies on the hash being stable across runs is not reproducible. The protocol itself is unaffected.
  ```
  A: s2 agreed nil -> v1, equals=1, hash b81ecf6c7ea03283 vs c5ae289e2d6d6ae1
  B: same ProposeResp(sess=1, ok) -> state a: ok=1/1, state b: ok=0/0
  CHECK ok    : B: the 'equal' states react differently to the same message
  CHECK ok    : C: ProposeResps differing only in n_p are equal but hash differently
  D: timer object at 0x10487b8a0, server hash f482ae4ea39418b0
  D: timer object at 0x10417f8a0, server hash 9f456b37ab8ac885
  D: timer object at 0x10036b8a0, server hash 33b35d6b2496d184
  ```

### H15. Q3: a command with a nil value never makes nil accepted or learned (assertion), but it erases the node's value (Q7 side effect)

- **Location:** `paxos_send_command` `paxos.c:280-282` stores `command->value` before calling `paxos_start_propose`, which returns early on nil (`paxos.c:240-242`). The round in progress is not reset.
- **Scenario:**
  1. s1 is in round 1 with v1, with promises from s1 and s2 delivered. Then `command(s1, nil)`, then the rest of the round.
  2. Separately: `command(s3, nil)` on a fresh s3 that has v2, followed by 50 timeouts.
  3. Random runs with nil commands: H3's `nilcmd` run.
- **Check:** `tests/t15_nil_command.c`, command `./bin/t15_nil_command`. Also `./bin/t04_explore 11 60000 300 350 nilcmd`, which reported Q3=0.
- **Outcome: confirmed.** Q3 holds. The side effect is shown too: the value is erased and later timeouts do nothing.
  ```
  CHECK ok    : command(nil) returns OK and sends nothing
  CHECK ok    : initial_value erased; the running round (session 1, value v1) is untouched
  CHECK ok    : the running round still decides v1
  CHECK ok    : s3 (initial v2) never proposes after command(nil)
  CHECK ok    : no nil or unproposed value accepted or learned
  RESULT t15_nil_command: 0 check(s) failed, 0 harness violation(s)
  ```

## Behaviours that look unusual for Paxos but that I could not show to violate any property

1. **Proposal numbers are not unique across nodes or rounds.** They are `own n_p + 1`, with no node id (`paxos.c:243`). Two timeouts before the self-ProposeReq is delivered reuse the same `n`, even with a different value after a command (H2).
2. **Acceptance uses `n >= n_p`** (`paxos.c:357`). An acceptor that promised `n` to one round accepts `n` from another round (H2, 12,456 times in H3).
3. **`handle_reply` returns two successors** (advance now or wait) whenever a majority arrives before all responses (`paxos.c:458-470`). On the wait branch the value can still change (H6). The accept phase has the same split. It only delays the DecideRequest.
4. **The proposer ignores the `n_p` carried in rejections** (`paxos.c:448-456`). The reported `n_p` in a ProposeResponse is the value before the promise (`paxos.c:346`) and is unused (H13).
5. **Retries continue after a decision** (`paxos.c:319`). The proposer never reads `agreed_value`. Decided nodes keep re-running rounds and re-sending DecideRequests that rewrite `agreed_value` with the same value (H1, H7).
6. **There is no DecideResponse.** `paxos_message_handler` returns no successor for `PAXOS_DECIDE_RESPONSE` or unknown kinds (`paxos.c:489-491`), and `handle_request`'s default case (`paxos.c:368-370`) does the same. A node that misses its DecideRequest learns only if some proposer with a value runs another full round (H10).
7. **The timer has no duration.** `paxos_timer_remaining_time` is always 0 and `paxos_timer_wait` does nothing (`paxos.c:296-306`). The timer is never disabled (H9).
8. **`paxos_send_command` permanently replaces `initial_value`**, nil included (H15). It returns the node's whole outbox through `paxos_handler_response` (`paxos.c:284`). If a caller has not drained an earlier outbox, older messages, self-messages included, would be emitted again. Re-delivering a Paxos message is harmless here: duplicated requests and responses are covered by H3 and H4 config E.
9. **`paxos_start_propose` mutates the proposer even when `broadcast` returns `PAXOS_PANIC`** (`paxos.c:259`). This needs an out-of-range `me`, which does not happen with s1, s2, s3.
10. **Session ids are per node and compared only by the receiving proposer** (`paxos.c:431`). Duplicate responses are filtered per sender with `responses[from]` (`paxos.c:442`). This was correct in all runs.
11. **The hash is ambiguous across value kinds.** `hash_value` hashes `STRING` and `ADDRESS` identically, and an `INT` the same as the text of its digits (`hash.c:41-55`), following Go's `%v`. There are also the equality and hash mismatches of H14.
12. **`next_int` wraps instead of overflowing** (`paxos.c:206-210`). This is not reachable (H8).

## Limits of this review

- H3 is random testing and H4 is bounded. Neither is a proof. The bounded exhaustive runs that need more than one round per proposer and two proposers did not complete within the time limit.
- I did not check for leaks; LeakSanitizer is unsupported on this platform.
- Q7's outcome depends on how its premises are read:
  - which nodes count as "proposers";
  - whether the timer must wait for a round trip;
  - whether "all nodes" includes a node outside the majority.

  H10 and H11 state the reading each one uses.

===== END REPORT.md =====

Files are in `/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-04/output/tests/`:
- `harness.h`
- `t01_decide_overwrite.c` to `t15_nil_command.c`
- `build.sh`
- `run_directed.sh`
- `bin/`
- `logs/`