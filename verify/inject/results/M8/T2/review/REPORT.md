13 hypotheses, all run. 4 suspected defects confirmed: H1, H2, H3, and H4 (which depends on how Q7 is read). 4 suspected defects refuted: H5, H6, H7, H8. 5 assertions held within the tested bounds: H9 to H13. No safety violation was found. Liveness (Q7, Q8) is broken.

`output/REPORT.md` was not written: the environment refused the write and said subagents must return findings as text. The full report is below. All tests, scripts and logs are under `/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-15/output/tests/`. Paths below are relative to that `case-15/` directory.

# Review report: single-decree Paxos core (`paxos.c`, `paxos.h`, `hash.c`)

## Summary

| # | Property | Hypothesis | Outcome |
|---|---|---|---|
| H1 | Q8 | Two competing proposers can pre-empt each other forever | **confirmed** |
| H2 | Q7, Q8 | One proposer that keeps timing out throws away every round it starts | **confirmed** |
| H3 | Q7 | The "wait for more responses" successor of `handle_reply` traps the proposer when the third node is unreachable | **confirmed** |
| H4 | Q7 | A node that misses the only DecideRequest learns only if a node with its own proposal retries | **confirmed** (only if a nil-valued node counts as a proposer) |
| H5 | Q7 | A proposer whose ballot is behind never catches up, because it ignores `n_p` in rejections | refuted |
| H6 | Q2a, Q2b | Non-unique ballots (two proposers, or one proposer across sessions) lead to two chosen values | refuted |
| H7 | Q2a, Q3 | A DecideRequest overwrites `v_a` but keeps `n_a`, which lets a wrong value be chosen | refuted (the inconsistent pair does occur) |
| H8 | Q4, Q2b | A retry or command after a decision changes `agreed_value` | refuted |
| H9 | Q2a, Q2b, Q4 | Agreement and stability hold in every explored execution | confirmed (bounded) |
| H10 | Q5a, Q5b | Duplicate and stale responses cannot fake a majority; every Decide is backed by a majority | confirmed (bounded) |
| H11 | Q3 | Every accepted, chosen or learned value is non-nil and was proposed | confirmed (bounded) |
| H12 | Q1 | No ASan/UBSan report on normal paths or on API error and corner paths | confirmed (bounded) |
| H13 | Q6 | Every undecided state has an enabled event | confirmed (bounded; sometimes the only event changes nothing) |

**Safety.** Q1, Q2a, Q2b, Q3, Q4, Q5a, Q5b and Q6 showed no violation.
- Random exploration: 400,000 walks, 32,175,583 scheduler steps.
- Depth-bounded exhaustive search, complete for every execution up to:
  - 18 steps with two proposers;
  - 15 steps with one proposer plus a command;
  - 14 steps with duplication.
- A self-test (`t00`) shows the property checks do fire when fed forged messages.
- Several things look like bugs but are safe: ballots that collide, a ballot reused by the same proposer, the `v_a` overwrite on Decide, and retries after a decision.

**Liveness.** Q7 and Q8 are violated, each with a concrete repeating execution. The causes:
- The timer is always enabled and has no duration.
- Every timeout starts a new session, which discards all responses still in flight.
- Nothing breaks ties between proposers: no node id in the ballot, no back-off, no leader.
- The scheduler may always choose the successor that waits for more responses.
- A node that knows the decided value but has no proposal of its own never re-sends it.

## How the checks are built and run

- **Build.** Every test under `output/tests/` is built with `build.sh NAME`, which runs: `clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -o build/NAME NAME.c ../../input/paxos.c ../../input/hash.c`.
- **Harness (`harness.h`).** A scheduler that follows the brief:
  - deliver a message, deliver and keep a copy, or drop it (copies and drops only between different nodes; a self-message is delivered once);
  - fire a timer, send a command, or pick one of two successors;
  - add the chosen successor's outbox to the pool.
- **Ghost state and checks.** The harness records every `(node, n, v)` accepted with ok, and every AcceptRequest emitted. After every step it checks:
  - Q2a: at most one chosen value.
  - Q2b: all `agreed_value`s are equal.
  - Q3: every accepted, `v_a`, learned or requested value is non-nil and was proposed.
  - Q4: `agreed_value` never changes.
  - Q5a: a Decide is delivered only for a value that is already chosen.
  - Q5b: when a Decide is broadcast, a majority has accepted `(proposer.n, v)`.
  - Q6: in an undecided state, a message is pending or some timer returns a successor.
  - BALLOT: no ballot carries two different values in AcceptRequests.
- **Scripts and logs.**
  - `run_targeted.sh` builds everything and runs `t00`–`t12`. Every test exited with status 0. Output is in `logs/<test>.log` and `logs/run_targeted.log`.
  - `run_explore.sh` runs the random walks; output in `logs/explore.log`.
  - `run_exhaustive.sh` runs one depth-bounded DFS (`exhaustive.c`); output in `logs/exhaustive.log`.
    - Each visited state is stored as a 64-bit hash of a canonical encoding: node fields, the pool as a sorted multiset, the ghost accept set and the remaining budgets.
    - A state reached again at a smaller depth is searched again, so each run is complete up to its depth bound, apart from possible hash collisions.
    - Drops are not explored separately: for these safety properties, a message never delivered within the bound is the same as a dropped one.
- **Resources.**
  - Every run recorded in the logs stayed under 150 MB peak memory (from `/usr/bin/time -l`) and under 135 s.
  - Earlier tuning runs of `exhaustive`, before I shrank ASan's quarantine buffer, peaked at 852 MB (under 1 GB) and took up to 285 s.
  - One tuning batch ran past the tool's 600 s limit and was moved to the background automatically. That batch ran three searches in a row, so no single process ran close to 10 minutes. I stopped it immediately with `pkill`, and its result is not used.
  - No external verifier was used.
  - LeakSanitizer is not supported on this platform, so leaks were not checked. Leaks are not part of Q1.

## Hypotheses

### H1 (Q8): competing proposers livelock forever. Confirmed.

**Location**
- `paxos.c` `paxos_start_propose`, line 243: the ballot is `next_int(server->attribute.n_p)`. There is no node id, no back-off and no leader.
- `handle_request` line 349 promises any higher ballot; line 357 rejects an AcceptRequest below `n_p`.
- `paxos_trigger_timer` (lines 308-327) is always enabled.

**Scenario.** s1 starts with v1, s2 with v2, s3 with nil. Nothing is dropped or duplicated.
1. s1's timer fires. Deliver the three `Propose(1)` and their responses, taking `nodes[0]`. s1 sends `Accept(1,v1)`.
2. Before those Accepts arrive, s2's timer fires. s2 has `n_p=1`, so it sends `Propose(2)`.
3. Deliver the three `Propose(2)` (all ok), then the three `Accept(1,v1)` (all rejected), then the three `AcceptResp(ok=0)`.
4. Swap roles: s2 sends `Accept(2,v2)`, and s1's timer fires with `Propose(3)`. Repeat.

The state after round r and round r+2 is the same apart from ballot and session numbers. That is a cycle that repeats forever, and no node ever learns.

**Check.** `t01_dueling.c` runs 40 rounds and compares the normalized states after rounds 37 and 39.

**Outcome: confirmed.**
```
$ ./build/t01_dueling 40
rounds=40 deliveries=483 drops=0 max ballot=41 pending=3
state(round 37) == state(round 39) up to ballot/session shift: yes
VERDICT H1: confirmed - ...
```
Answer to Q8: yes. Competing proposers (H1), and a single proposer retrying (H2, H3), can go on forever without any node learning.

### H2 (Q7, Q8): a single proposer that keeps timing out starves itself. Confirmed.

**Location**
- `paxos_timer_remaining_time` (lines 296-300) always returns 0, and `paxos_timer_wait` does nothing.
- The timer is set at line 91 and never cleared, so the check at line 311 always passes.
- Each firing starts a new session (lines 244 and 259-269).
- `handle_reply` line 432 drops every response from an older session.

**Scenario.** s1 starts with v1; s2 and s3 with nil. Repeat:
1. s1's timer fires.
2. The three ProposeResponses of the previous session arrive and are ignored.
3. The three ProposeRequests of the new session are delivered and answered ok.

Every message is delivered within one iteration, nothing is dropped, and only s1 times out. This satisfies Q7's premise, because the brief lets a timer fire "at any time". No node learns.

**Check.** `t02_timer_livelock.c`, 100 iterations.

**Outcome: confirmed.**
```
$ ./build/t02_timer_livelock 100
rounds=100 deliveries=597 stale responses ignored=297 drops=0, only s1 ever timed out
VERDICT H2: confirmed - ...
```

### H3 (Q7): the "wait" successor traps the proposer. Confirmed.

**Location.** `handle_reply` lines 459-471. When a majority arrives before all `total` responses (line 466), the function returns two successors:
- `nodes[0]` advances to the next phase;
- `nodes[1]` is the unchanged state (line 471) and keeps waiting.

**Scenario.** s1 starts with v1. The majority is {s1, s2}; s3 is unreachable. Each round:
1. s1's timer fires, and only when the pool is empty.
2. Deliver Propose s1→s1 and s1→s2; drop Propose s1→s3.
3. Deliver both responses. The second one yields two successors; the scheduler picks `nodes[1]`.

Now s1 has `success_count=2` but stays in the propose phase, the pool is empty, and only the timer remains.

**Check.** `t03_branch_trap.c`, 100 rounds. In round 0 it also shows that `nodes[0]` would have advanced.

**Outcome: confirmed.**
```
$ ./build/t03_branch_trap 100
  (alternative branch nodes[0]: s1 enters phase accept with 3 AcceptRequests)
rounds=100, two-successor choice points=100 (nodes[1] taken each time), only s1->s3 ProposeRequests dropped, only s1 timed out, timer fired only with an empty pool
VERDICT H3: confirmed - ...
```
Q7 therefore needs fairness in the choice between successors, not only a well-behaved timer.

### H4 (Q7): a missed Decide is recovered only by a node with its own proposal. Confirmed, depending on how Q7 is read.

**Location**
- The Decide is sent once per round (`advance_proposer` lines 410-414) and never acknowledged. DecideResponse is never sent, and the handler ignores it (lines 490-492).
- `paxos_start_propose` line 240 returns immediately when `initial_value` is nil, even if the node holds `agreed_value` or `v_a`.

**Scenario.** s1 starts with v1. s1 runs a full round, but `Decide s1→s3` is dropped.
- (A) s1 times out once more: s3 learns.
- (B) s1 stops. Only s2 keeps timing out. s2 learned v1 but has no proposal of its own, so it sends nothing. s3 never learns, although {s2, s3} is a majority with perfect delivery.

**Check.** `t08_dropped_decide.c`, with 1000 timeouts in (B).

**Outcome: confirmed for (B), refuted for (A).**
```
A: s3 learned v1 after one retry by s1
B: s2 timed out 1000 times, messages sent: 0; s3 agreed=nil
```
Whether (B) violates Q7 depends on whether a nil-valued node counts as a proposer. Separately, "all nodes" cannot include a node outside the majority whose messages are all dropped.

### H5 (Q7): a lagging proposer never catches up. Refuted.

**Location.** `handle_reply` lines 449-457 ignore `propose_response.n_p` and `accept_response.n_p`. Line 243 builds the ballot from the node's own `n_p` only.

**Scenario.**
1. s2 runs `gap` rounds that reach s3 but not s1, so s2 and s3 have `n_p=gap` and s1 has `n_p=0`.
2. Only s1 then times out, with all messages delivered and the advancing successor always chosen.

**Check.** `t04_catchup.c`, for gaps of 1, 10, 100 and 1000.

**Outcome: refuted.** s1's own promise raises its `n_p` by one each round, so it always catches up, after `gap+1` timeouts.
```
gap=10: s1 needed 11 timeouts (ballots 1..11); largest n_p hint in a rejection was 10 and was ignored
gap=1000 -> timeouts until all nodes learned: 1001
```

### H6 (Q2a, Q2b): non-unique ballots break agreement. Refuted.

**Location.** Line 243 (ballot = own `n_p+1`), `paxos_send_command` lines 281-282, and the strict `>` in the promise check at line 349.

**Scenario**
- (A) s1 and s2 both start with ballot 1.
- (B) s1 reuses its own ballot:
  1. v1 is chosen at (1, v1) by s2 and s3 while s1's own `Propose(1)` is still in flight.
  2. A `command(v2)` at s1 starts session 2 with ballot 1 again.
  3. Deliver everything, then fire s1's timer once more.

**Check.** `t05_same_ballot.c`, plus the BALLOT invariant in `explore` and `exhaustive`, plus a complete exhaustive run with one timer and one command at depth 15.

**Outcome: refuted.** Each node promises a given ballot at most once, and any two majorities of three overlap, so only one session per ballot can collect a majority.
```
  promises for ballot 1: s1 got 2, s2 got 1 (strict '>' at line 349)
  command(v2) at s1 -> ballot 1, session 2
  timer at s1 -> ballot 2, session 3, proposer value before phase 1: v2
```
In (B) the next round adopts v1, and every node learns v1. In all random walks, `walks where one ballot was used by two sessions in AcceptRequests : 0`.

### H7 (Q2a, Q3): the Decide handler overwrites `v_a` but keeps `n_a`. Refuted as a safety defect; the inconsistent pair is real.

**Location.** `handle_request` lines 364-368.

**Scenario.**
1. Only s3 accepts (1, v2).
2. (2, v1) is chosen by s1 and s2.
3. `Decide(v1)` reaches s3, which now holds `n_a=1, v_a=v1`, a pair it never accepted.
4. s3 then runs rounds with v2 over the quorum {s2, s3}.

**Check.** `t06_decide_overwrite.c`.

**Outcome: refuted as a safety defect.** The overwrite only ever installs the chosen value, and every quorum also contains a node with `n_a >=` the chosen ballot.
```
  s3 reports (n_a=1, v_a=v1); s3 actually accepted (1, v2) and never (1, v1): yes
  round 2: promise to s3 from s2 carries (n_a=2, v_a=v1)
```
The random walks hit this overwrite 45 + 37 + 76 times with no violation.

### H8 (Q4, Q2b): retries and commands after a decision change `agreed_value`. Refuted.

**Location.** Lines 319-320 (retry even after a decision), line 281 (a command replaces `initial_value`), and line 365 (`agreed_value` is overwritten without a check).

**Scenario.**
1. s1 decides v1 at every node.
2. `command(v2)` at s2 and at s3, each followed by a full round.
3. 20 more timeouts at s1.

**Check.** `t07_after_decision.c`.

**Outcome: refuted.** Every later round adopts v1. Side observation: the system never goes quiet.
```
  command(v2) at decided s2: ballot 2, value v2
  DecideRequests delivered to already-decided nodes: 66; messages delivered during the 20 post-decision timeouts: 300 (15 per timeout)
```

### H9 (Q2a, Q2b, Q4): agreement and stability in all explored executions. Confirmed (bounded).

**Location.** `handle_request` lines 344-368, `handle_reply` lines 443-471, `advance_proposer` lines 392-419.

**Check.** `explore.c` (random) and `exhaustive.c` (complete up to a depth bound). `t00_harness_selftest` shows the Q2a, Q5a, Q5b and Q3 checks fire on forged messages.

**Outcome: confirmed within these bounds.**

Random exploration (`logs/explore.log`):
```
explore 200000 60 1 8 2   : v1 and v2 both accepted in 1887 walks; no violation
explore 100000 150 2 20 3 : 1314; no violation
explore 100000 100 3 4 4  : 1771; no violation
```

Exhaustive search (`logs/exhaustive.log`):
```
(v1,v2,nil) timers=2 depth 18       : 1,627,815 states, complete, no violation
(v1,nil,nil) timers=1 cmds=1 depth 15: 1,534,579 states, complete, no violation
(v1,v2,nil) timers=2 dups=1 depth 14: 2,846,146 states, complete, no violation
(v1,v2,v2) timers=3 depth 13        : state cap hit at 3,000,000, incomplete, no violation so far
```

### H10 (Q5a, Q5b): duplicate and stale responses cannot fake a majority. Confirmed (bounded).

**Location.** `handle_reply` line 432 (wrong session or phase is dropped) and line 443 (each node counted once); `advance_proposer` line 403 (the per-node record is reset when the phase advances).

**Scenario.** s1 starts with v1.
1. The Propose and Accept sent to s2 are duplicated, so s1 receives four responses from s2.
2. s1's timer fires, and an old-session AcceptResponse is then replayed into the new session.

**Check.** `t09_dup_stale.c`, plus the per-step Q5a/Q5b checks in every exploration run.

**Outcome: confirmed.** s2 was counted once, no Decide was sent without a real majority, and the stale response was ignored.

### H11 (Q3): validity. Confirmed (bounded).

**Location.** Line 240 (no round starts with nil), lines 451-453 (a value is adopted only when `n_a > n_a_max >= 0`), line 281.

**Check.** The harness Q3 check runs in every exploration run. `t00` shows it fires on a forged `Accept(1, 5)`.

**Outcome: confirmed.**

Caveat: a command carrying nil is accepted silently. It sets `initial_value` to nil, and that node stops retrying.

### H12 (Q1): C safety. Confirmed (bounded).

**Location.** `paxos_server_copy`, `paxos_set_response`, `broadcast`, the PANIC path of `paxos_start_propose` (lines 254-270), `handle_reply` lines 437-442, `server_index`, `next_int`, `paxos_server_equals`, and `hash.c`.

**Check.** `t10_c_safety.c` covers:
- zero peers, and `me` = 7 or −1;
- a sender address with the same bytes as a peer's but stored elsewhere;
- DecideResponse, unknown, NULL and out-of-range message kinds;
- counters and `n_p` at `INT64_MAX`;
- equality on response records of different lengths;
- setting an empty response.

Every other test also runs under ASan and UBSan.

**Outcome: confirmed.** There was no sanitizer report anywhere.
```
timer on 0-peer server: status=2 count=0
command on me=7: status=2 out=0 initial_value=v2 proposer.n=1 phase=propose
reply from content-equal address "s2" (different pointer): status=2 count=0
n_p=INT64_MAX -> next ballot -9223372036854775808, session -9223372036854775808
equals(left 3 bits, right 1 bit): status=2 equal=0
equals(left 1 bit, right 3 bits): status=0 equal=1
```

### H13 (Q6): deadlock freedom. Confirmed (bounded).

**Location.** Line 91 sets the timer and nothing clears it; the check at line 311 always passes.

**Check.** `t11_deadlock.c` (all nodes start with nil; a proposer stuck in the accept phase with an empty pool), plus the Q6 check in every exploration run.

**Outcome: confirmed.** When every node starts with nil, the timer's successor equals the current state (same equality result, same hash, empty outbox). So until a command arrives, the only possible steps change nothing.

## Unusual behaviours for Paxos, with no property violation shown

1. Ballots are not unique and only non-decreasing per proposer (line 243). The same proposer can reuse a ballot while its own Propose is still in flight [t05].
2. Rounds are identified by a per-node `session_id`, not by ballot.
3. A Decide sets `v_a` without `n_a` [t06], and overwrites `agreed_value` without a check (line 365).
4. `PAXOS_DECIDE_RESPONSE` exists but is never sent and is ignored (lines 490-492). There is no Decide acknowledgment.
5. The timer never stops and has no duration. A decided system replays 15 messages on every timeout forever [t07].
6. The `n_p` hints in rejections are ignored, so catching up costs one round per ballot [t04].
7. A proposer rejected in the accept phase stays in that phase (responses=3, success=0) until its timer fires [t01].
8. Reaching a majority early yields two successors, one of which waits [t03]. In the waiting branch, `success_count` can exceed the majority.
9. `paxos_send_command` mutates the server in place:
   - it replaces `initial_value` even after a decision;
   - a nil command disables retries;
   - on PANIC it leaves the proposer half-updated [t10].
10. A node that knows the decided value but has no proposal of its own never re-proposes it (line 240) [t08].
11. Ballots and session ids wrap from `INT64_MAX` to `INT64_MIN` (line 209). That is defined behaviour, but the wrapped ballot can never win a promise. It needs 2^63 rounds, so it is unreachable in practice [t10].
12. `text_equals` (lines 43-47) compares pointers, not bytes. Two "v1" strings stored in different places are treated as different values, and a sender address with the same bytes as a peer's but a different pointer causes PANIC [t12 U1, t10].
13. `paxos_server_equals` ignores `agreed_value`, `session_id`, peers and the outbox, while the hash includes `agreed_value` and `session_id`. Equal servers can therefore have different hashes, and a decided node compares equal to an undecided one [t12 U2]. A checker that deduplicates states with this equality could merge states that differ in what Q4 and Q7 depend on.
14. `paxos_message_equals` ignores `ProposeResponse.n_p`, but the hash includes it (line 508) [t12 U3].
15. `paxos_server_equals` is asymmetric when the response records differ in length [t12 U4].
16. `hash_value` ignores the value kind: nil hashes like the string "<nil>", and a STRING and an ADDRESS with the same bytes hash alike [t12 U5].
17. `paxos_server_hash` includes the timer's memory address (hash.c lines 166-174), so the same state hashes differently from run to run. Two runs printed `eb563a75ac051842` and `e710b0d7a73280a6` for the same 0-peer server.

## Files

All under `/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-15/output/tests/`:
- Harness and scripts: `harness.h`, `build.sh`, `run_targeted.sh`, `run_explore.sh`, `run_exhaustive.sh`
- Tests: `t00_harness_selftest.c` … `t12_equals_hash.c`, `explore.c`, `exhaustive.c`
- Logs: `logs/`
- Binaries: `build/`
