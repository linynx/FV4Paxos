I checked 14 hypotheses: 4 confirmed, 10 refuted, none left unrun. Every confirmed defect is in liveness; I found no safety violation (Q1–Q5b).

The harness refused to write `output/REPORT.md` ("Subagents should return findings as text, not write report files"), so the full report is below instead. The tests, build/run scripts and logs are under `/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-19/output/tests/`.

- **Rules incident:** one exhaustive run (`t_bounded_exhaustive 120 2 0 0 0 22`) hit the tool's 120 s default and was moved to the background automatically. I stopped it straight away (task b3yp53ocx), and every later run was in the foreground with an explicit `timeout`.
- **Resources:** I used no verifiers. Peak RSS was at most about 507 MB and every process finished in under 9 minutes.

**Outcomes:**
1. Q8 livelock, with two proposers or with one: confirmed.
2. Q7 fails if the scheduler always picks the non-advancing successor: confirmed.
3. Q7: a valueless node that is the only one timing out never gets a chosen value learned: confirmed, if such a node counts as "a proposer".
4. `paxos_server_equals` is not a sound equivalence (ignores `agreed_value` and `session_id`; equal objects hash differently): confirmed. It breaks no node property by itself.
5. Q7 catch-up when rejections' `n_p` is ignored: refuted.
6. Q2a with reused ballots: refuted.
7. Q3/Q2a when Decide rewrites `v_a` without `n_a`: refuted (the rewrite happens but is harmless).
8. Q4/Q2b with retries after a decision: refuted.
9. Q5b/Q5a with duplicate or stale Accepted replies: refuted.
10. Q3 with a nil command: refuted.
11. Q1 integer overflow: refuted.
12. Q6 deadlock: refuted.
13. Safety under 300,000 random runs: refuted.
14. Safety under bounded exhaustive search: refuted within the bounds (5 configurations complete, 4 stopped at their CPU cap).

=== REPORT (intended for output/REPORT.md) ===

# Review report: single-decree Paxos node (paxos.c, paxos.h, hash.c)

## Summary

| # | Property | Hypothesis (suspected defect) | Outcome |
|---|---|---|---|
| 1 | Q8 | Retries can go on forever without anyone learning, with two proposers or with one | **confirmed** |
| 2 | Q7 | Progress needs the scheduler to pick the advancing successor; with the other pick, a sole proposer never decides | **confirmed** (adversarial successor choice) |
| 3 | Q7 | A node without its own value never runs a round, so if it is the only one timing out, a chosen value is never learned | **confirmed** (if such a node counts as "a proposer") |
| 4 | Q2b/Q4 (checking) | `paxos_server_equals` is not a sound state equivalence (ignores `agreed_value`, `session_id`), and equal objects hash differently | **confirmed** (no node property violated by itself) |
| 5 | Q7 | A proposer whose own acceptor is behind ignores the `n_p` in rejections and never catches up | refuted (one ballot per timeout) |
| 6 | Q2a | Ballots are reused across nodes (`n_p + 1`), so two values could be chosen at one ballot | refuted |
| 7 | Q3/Q2a | Decide rewrites `v_a` without `n_a`, so a later proposer adopts a wrong value | refuted (rewrite confirmed, harmless) |
| 8 | Q4/Q2b | Retries after a decision (timer still armed, own initial value) overwrite `agreed_value` | refuted |
| 9 | Q5b/Q5a | Duplicate or stale `AcceptResponse`s (no ballot in the reply) inflate the quorum, so Decide is sent early | refuted |
| 10 | Q3 | A nil `PROPOSE_COMMAND` lets nil be proposed or accepted | refuted |
| 11 | Q1 | Ballot, session or counter increments overflow `int64_t` | refuted |
| 12 | Q6 | Some reachable undecided state has no enabled event | refuted (some states can only stutter) |
| 13 | Q1, Q2a, Q2b, Q3, Q4, Q5a, Q5b | A random schedule violates a safety property | refuted (300,000 runs) |
| 14 | Q1, Q2a, Q2b, Q3, Q4, Q5a, Q5b | A bounded exhaustive schedule violates a safety property | refuted within bounds (5 configurations complete, 4 partial) |

Overall: I found no safety violation (Q1–Q5b). The defects are in liveness: Q8 livelock exists, Q7 fails under two readings of its premise (hypotheses 2 and 3), and `paxos_server_equals` is coarser than both the hash and the actual behaviour.

## How the checks are built and run

All tests are in `output/tests/`. `build.sh t_NAME` builds each one with exactly the brief's command:

`clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -I ../../input t_NAME.c ../../input/paxos.c ../../input/hash.c -o build/t_NAME`

`run_all.sh build|directed|random|exhaustive1|exhaustive2|exhaustive3|exhaustive4` runs everything in the foreground under `timeout` and writes `logs/<name>.log`. All outputs quoted below come from those logs. Peak RSS with ASan measured between 158 MB and 507 MB.

**Harness (`harness.h`).** It simulates the scheduler in the brief:
- **Events:** deliver, deliver and keep a copy, drop, timer, command. Self-addressed messages are never duplicated or dropped.
- **Successor choice:** when a handler returns two successors, one is picked, and only its outbox enters the pool.
- **Ghost state:** every (n, v) accepted in reply to an AcceptRequest (with its acceptor set), the chosen values, the proposed values, and the last `agreed_value` per node.

Oracles run after every step:
- **Q2a:** at most one value is chosen.
- **Q2b:** all set `agreed_value`s are equal.
- **Q3:** accepted, learned, `v_a` and proposer values are non-nil and were proposed.
- **Q4:** `agreed_value` never changes or clears.
- **Q5a:** a learned value is already chosen.
- **Q5b:** every outgoing DecideRequest(v) at ballot b needs a majority that accepted (b, v).
- **Q1:** ASan/UBSan.

`t_harness_selftest.c` shows the oracles are not vacuous. It injects forged messages or plants a counter, both outside the model, and each oracle fires:

```
$ timeout 60 ./build/t_harness_selftest
  ok   : forged early Decide -> Q5a: s2 learned v2 before it was chosen
  ok   : forged Decide(v2) -> Q4: s2 agreed_value changed from v1 to v2
  ok   : forged Accept(5, v2) at two nodes -> Q2a: more than one value chosen (mask 0x6)
  ok   : planted success count -> Q5b: s1 sends DecideRequest(v1) in round n=1 without a majority accepting it
exit=0
```

Notation: Prepare/Promise = ProposeRequest/ProposeResponse; Accept/Accepted = AcceptRequest/AcceptResponse; "advancing pick" = `nodes[0]`, "staying pick" = `nodes[1]`.

## Hypotheses

### 1. Q8: retries forever with no one learning — CONFIRMED

**Location:**
- `paxos_timer_remaining_time`, paxos.c:296-300: always 0, so there is no timer state, back-off or randomisation.
- `paxos_trigger_timer`, paxos.c:308-327: always restarts.
- `paxos_start_propose`, paxos.c:243-244: `n = n_p + 1`, new session.
- `handle_reply`, paxos.c:432: drops replies from older sessions.

**Scenario A (two proposers).** Start s1=v1, s2=v2, s3=nil. Every message is delivered; nothing is dropped or duplicated. Repeat:
1. Timer s1, giving Prepare(n1).
2. Deliver the three Prepares and the Promises; s1 sends Accept(n1, v1).
3. Timer s2, giving n2 = n1 + 1; deliver its Prepares and Promises; s2 sends Accept(n2, v2).
4. Deliver s1's three Accepts; all are rejected.
5. Deliver the rejections.
6. Timer s1 at n2 + 1, then repeat with the roles swapped.

**Scenario B (one proposer).** Start s1=v1, others nil. Each round: timer s1, deliver Prepares, Promises and Accepts (v1 is now chosen), then the timer fires again before the Accepted replies arrive, so those replies are ignored as stale.

**Check:** `t_livelock.c`.
```
$ timeout 300 ./build/t_livelock 1000
after round 1000: s1 ballot 1999 phase accept, s2 ballot 2000 phase accept, pending=3, accepted anywhere=no, learned=no
  ok   : 1000 rounds (2000 proposal numbers used): every message delivered, no value ever accepted, no node learned [livelock confirmed]
  ok   : if s1 simply stops timing out, s2's pending round completes and nodes learn
  ok   : part B: one proposer, 1000 retries, v1 chosen since round 1, no node learned [confirmed]
exit=0
```
Nothing in the code mitigates duelling proposers. In scenario B a value is chosen but never learned.

### 2. Q7: progress depends on the successor choice — CONFIRMED (adversarial choice)

**Location:** `handle_reply`, paxos.c:459-467. At quorum the handler returns `nodes[0]` (advanced) and `nodes[1]` (stays). Later copies of an already-counted reply are ignored (paxos.c:443-446), so once all three replies have been consumed with the staying pick, the round can never advance.

**Scenario:** start s1=v1, others nil.
1. Timer s1; deliver the 3 Prepares.
2. Deliver the 3 Promises (two of them with duplication), taking the staying pick each time.
3. Deliver the duplicate copies asking for the advancing pick; each returns one unchanged successor.
4. Repeat "timer, then deliver all with the staying pick" 1000 times.

**Check:** `t_successor_stall.c`.
```
$ timeout 300 ./build/t_successor_stall 1000
  ok   : round is dead: phase still propose, successes=3, pool empty, duplicate replies yield a single unchanged successor
  ok   : 1000 timeouts of the only proposer, all messages delivered: nobody accepted or learned [confirmed]
  ok   : one round with the advancing pick: all nodes learn v1
exit=0
```
Q7's premise says nothing about the successor choice, so Q7 needs fairness there.

### 3. Q7: a valueless node never drives a chosen value to the learners — CONFIRMED (if any node whose timer fires counts as a proposer)

**Location:** `paxos_start_propose`, paxos.c:240-242 returns immediately on a nil `initial_value`, even when the node holds `v_a` or a value is already chosen. Learning happens only through the Decide sent by `advance_proposer` (paxos.c:410-414).

**Scenario:** start s1=v1, s2=nil, s3=nil.
1. Accept(1, v1) is delivered to s1 and s2, so v1 is chosen.
2. The Accept to s3 and s2's Accepted reply are lost before the stable period.
3. From then on s1 never times out; s3 and s2 time out 1000 times each. The pool stays empty.

**Check:** `t_nil_sole_proposer.c`.
```
$ timeout 300 ./build/t_nil_sole_proposer 1000
  ok   : v1 is chosen (accepted by s1 and s2), nobody has learned, no message pending
  ok   : every timeout of s2/s3 returns the unchanged node and sends nothing
  ok   : after 1000 timeouts each of s3 and s2, no node has learned the chosen v1 [confirmed]
  ok   : control: a single timeout of s1 makes every node learn v1
exit=0
```
If Q7's "proposer" means only a node that holds a value, this scenario is outside the premise.

### 4. State equality is unsound (Q2b/Q4 checking soundness) — CONFIRMED

**Location:**
- `paxos_server_equals`, paxos.c:529-561, does not compare `agreed_value`, `proposer.session_id` or `peers`.
- `paxos_message_equals`, paxos.c:503-508, ignores a ProposeResponse's `n_p`.
- `paxos_server_hash` and `paxos_message_hash` (hash.c:57-176) include all of these.

**Scenario:**
- (a) s2 before and after Decide(v1), with its `v_a` already v1.
- (b) s1 after one timer, and after a second timer fired before its self-Prepare was delivered. Both have n=1 but sessions 1 and 2; the same session-1 Promise is delivered to both.
- (c) Two Promises that differ only in `n_p`.

**Check:** `t_equals_hash.c`.
```
$ timeout 60 ./build/t_equals_hash
  ok   : (a) paxos_server_equals says the two s2 states are equal although only one has learned
  ok   : (a) ... while their hashes differ
  ok   : (b) paxos_server_equals(A, B) is true
  (b) after Promise(s2->s1, ok, sess=1): A successes=1, B successes=0
  ok   : (b) 'equal' states react differently to the same message
  ok   : (c) Promise messages differing only in n_p are equal but hash differently
exit=0
```
A scheduler or explorer that merges states with `paxos_server_equals` could hide Q2b/Q4 violations or prune reachable behaviour. I could not see how the external scheduler uses these functions, so the impact on an actual checking run is not shown.

### 5. Q7: a proposer that fell behind never catches up — REFUTED

**Location:** `handle_reply`, paxos.c:447-457, never reads the rejection's `n_p`; paxos.c:243 always uses the node's own `n_p + 1`.

**Scenario:** start s1=v1, s2=v2, s3=nil.
1. s2 runs 20 prepare-only rounds while its Prepares to s1 are lost. Now s2.n_p = s3.n_p = 20 and s1.n_p = 0.
2. Only s1 times out from then on, with FIFO delivery and the advancing pick.

**Check:** `t_sole_proposer_catchup.c`.
```
$ timeout 300 ./build/t_sole_proposer_catchup 20
  timeout 21: s1 used ballot 21, learned=all
  ok   : Q7 holds here: all nodes learn v1 after 21 timeouts of s1
  ok   : ballots grew by exactly 1 per timeout (21 timeouts for a gap of 20)
  note : rejections carried n_p>=20, which was never used to skip ahead (observed)
exit=0
```
Q7 holds here, but catching up takes as many timeouts as the ballot gap.

### 6. Q2a: reused ballots allow two values at one ballot — REFUTED

**Location:** paxos.c:243 (`n = n_p + 1`, not unique per node); `handle_request`, paxos.c:349 (Prepare needs `n > n_p`) and paxos.c:357 (Accept needs `n >= n_p`).

**Scenario:** start s1=v1, s2=v2, s3=nil.
1. Both timers fire, so both send Prepare(1).
2. s1 gets promises from {s1, s3}; s2 gets only its own.
3. s1's Accept(1, v1) is accepted by s2, although s2 promised ballot 1 to its own proposer.
4. Deliver everything, then s2 retries.

**Check:** `t_same_ballot.c`.
```
$ timeout 60 ./build/t_same_ballot
  ok   : s1 and s2 both use proposal number 1 (n1=1, n2=1)
  ok   : s2 cannot reach a majority of promises for ballot 1 (successes=1)
  ok   : s2 accepts s1's (1, v1) although it promised ballot 1 to its own proposer
  ok   : only v1 is chosen (chosen mask 0x2)
  ok   : after s2 retries, every node holds v1
exit=0
```
This is safe because each acceptor gives at most one ok per ballot (strict `>`, and `n_p` never decreases). So at most one session gets a majority of promises for a given n, and only that session sends Accept(n, ·).

### 7. Q3/Q2a: Decide rewrites v_a without n_a — REFUTED (rewrite confirmed, harmless)

**Location:** `handle_request`, paxos.c:364-366 sets `agreed_value` and `v_a` but leaves `n_a` unchanged.

**Scenario:** start s1=v1, s2=v2, s3=nil.
1. (1, v1) is accepted at s3 only; the Accept to s2 is dropped.
2. s2 runs ballot 2 with s1 and s2, so v2 is chosen.
3. Decide(v2) reaches s3, which now reports (n_a=1, v_a=v2), a pair no Accept ever carried.
4. s1 retries at ballot 3 and hears only from s3 and s1.

**Check:** `t_decide_relabel.c`.
```
$ timeout 60 ./build/t_decide_relabel
  before Decide at s3: n_a=1 v_a=v1
  after  Decide at s3: n_a=1 v_a=v2
  ok   : s3 now reports (n_a=1, v_a=v2), a pair no AcceptRequest ever carried [behaviour confirmed]
  ok   : s1 (ballot 3) adopts v2, the chosen value, not its own v1
  ok   : every node ends with v2
exit=0
```
This is harmless because Decide is only ever sent for the chosen value v. Any majority contains an acceptor with `n_a >= b` that holds v, and the rewritten acceptor has `n_a < b`.

### 8. Q4/Q2b: retries after a decision overwrite it — REFUTED (retries confirmed)

**Location:**
- paxos.c:365: the learner overwrites `agreed_value` without checking it.
- paxos.c:319-320: the timer stays armed after a decision.
- paxos.c:280-282: `paxos_send_command`.
- paxos.c:268-269: a retry restarts from the node's own `initial_value` with `n_a_max = 0`.

**Scenario:** start s1=v1, s2=v2, s3=nil.
1. v1 is chosen by {s1, s2}; s3 learns only via Decide (n_a=0, v_a=v1). Decide copies are kept in the pool.
2. s3 gets a command with v2 and runs a round with promises from {s3, s2}.
3. s1 fires its timer after deciding; s2 fires its timer.
4. Deliver everything, including the old Decide duplicates.

**Check:** `t_retry_after_decide.c`.
```
$ timeout 60 ./build/t_retry_after_decide
  ok   : s3 learned via Decide only (n_a=0, v_a=v1)
  ok   : s3's post-decision proposal adopts v1, not v2
  ok   : s1 starts a new round after it has decided [behaviour confirmed]
  ok   : after all retries every node still holds v1
  ok   : Decide was broadcast 3 times, always with v1
exit=0
```

### 9. Q5b/Q5a: duplicate or stale Accepted replies trigger an early Decide — REFUTED

**Location:** `handle_reply`, paxos.c:432 (session and phase filter), 443-446 (per-acceptor dedup), 455-456. The reply carries no ballot.

**Scenario:** start s1=v1, others nil.
- (A) Accept(1, v1) reaches only s2, twice, producing two ok replies, which are delivered three times in total.
- (B) s1 restarts as session 2 while a session-1 ok reply is still pending. After one session-2 ok, the stale reply is delivered.

**Check:** `t_dup_accept_response.c`.
```
$ timeout 60 ./build/t_dup_accept_response
  ok   : three deliveries of s2's ok replies count once (successes=1), no Decide
  ok   : stale session-1 reply ignored in session 2 (successes=1)
  ok   : with real replies the round completes and all learn v1
  ok   : no Q5a/Q5b violation recorded (none)
exit=0
```

### 10. Q3: a nil command lets nil be proposed or accepted — REFUTED

**Location:** `paxos_send_command`, paxos.c:280-288 stores the nil value as `initial_value` and returns OK; `paxos_start_propose`, paxos.c:240-242.

**Scenario:**
- (a) s1=v1 is mid-round when it gets a nil command; then everything is delivered.
- (b) s1 gets a nil command before proposing, then times out 50 times; afterwards s2=v2 proposes.

**Check:** `t_command_nil.c`.
```
$ timeout 60 ./build/t_command_nil
  ok   : (a) nil command returns OK, clears initial_value, but the running round keeps v1
  ok   : (a) the running round still decides v1
  ok   : (b) after a nil command s1's timer never proposes again (its v1 is gone)
  ok   : (b) s2's v2 is decided; nil never appears in an Accept
exit=0
```

### 11. Q1: signed overflow in ballot, session or counter increments — REFUTED

**Location:** `next_int`, paxos.c:206-210, used at paxos.c:243-244 and 447-456.

**Scenario:** the boundary state is planted directly (`n_p = INT64_MAX - 1` on all nodes, s1's `session_id = INT64_MAX`); the scheduler cannot reach it.
1. Timer s1 (ballot INT64_MAX), deliver everything.
2. Timer s2 (ballot wraps to INT64_MIN), deliver everything.
3. Hash and compare the resulting states.

**Check:** `t_overflow_boundary.c`, under UBSan.
```
$ timeout 60 ./build/t_overflow_boundary
  ok   : ballot INT64_MAX, session id wrapped to INT64_MIN without UB
  ok   : next ballot wraps to INT64_MIN (defined, via next_int)
  ok   : the wrapped ballot is rejected everywhere: that proposer can never win again
RESULT: no signed overflow at INT64_MAX (UBSan clean)
exit=0
```

### 12. Q6: a reachable undecided state has no enabled event — REFUTED

**Location:** paxos.c:91 sets the timer and nothing clears it; `paxos_trigger_timer`, paxos.c:308-327; `paxos_message_handler`, paxos.c:471-491.

**Scenario:** 5000 random runs of up to 120 steps over all 27 initial configurations. In every undecided state, the test checks whether some pending message or some timer yields a successor, and counts the states where every enabled event is a stuttering timer.

**Check:** `t_q6_enabled.c`.
```
$ timeout 500 ./build/t_q6_enabled 5000 120
states checked=605000 undecided=459123 deadlocked=0 undecided-with-only-stuttering-timers=22506
  ok   : every undecided state has an enabled event (Q6)
exit=0
```
In the 22,506 stuttering-only states all nodes are valueless and nothing is in flight, so Q6 holds only through no-op timers. Whether that counts as an enabled event depends on the checker.

### 13. Safety under random scheduling (Q1, Q2a, Q2b, Q3, Q4, Q5a, Q5b) — REFUTED

**Location:** all handlers, plus `hash.c` through the oracles.

**Scenario:** 300,000 runs of up to 200 steps, over all 27 configurations. Each run draws its own event weights and fork policy (random, always advance, or always stay). Oracles run after every step, and a violating run would be replayed with a trace.

**Check:** `t_random_safety.c`.
```
$ timeout 560 ./build/t_random_safety 300000 200 20261210
runs where a value was chosen            : 175856
runs where some node learned             : 116873
runs where all three nodes learned       : 108957
runs where both v1 and v2 were accepted  : 2527
runs with a value retry after a decision : 116259
two-successor forks taken                : 2377585
largest accepted proposal number         : 24
RESULT: no violation of Q1 (sanitizers), Q2a, Q2b, Q3, Q4, Q5a, Q5b
exit=0
```

### 14. Safety under bounded exhaustive scheduling — REFUTED within the bounds

**Location:** as in hypothesis 13.

**Scenario:** a depth-first search over every schedule within budgets for timers (T, on nodes with a value), duplications (D), drops (X) and commands (C). It covers every delivery order and both successors at every fork.
- **Pruning:** visited states are pruned with a fingerprint of node fields, the pending-message multiset, the ghost history and the remaining budget.
- **Reduction:** a reply its proposer already ignores (other session, past phase, or acceptor already counted) is removed from the pool, because it stays ignored forever. Each removal is cross-checked against the real handler and would abort with exit 4 on a mismatch.

**Check:** `t_bounded_exhaustive.c INIT T D X C log2tab cpu_s reduce`.

| INIT (s1 s2 s3) | T | D | X | C | Distinct states | Result |
|---|---|---|---|---|---|---|
| v1 v2 nil | 1 | 1 | 1 | 0 | 8,767 | complete |
| v1 v2 nil | 2 | 0 | 0 | 0 | 681,045 | complete |
| v1 v2 v1 | 2 | 0 | 0 | 0 | 1,762,201 | complete |
| v1 nil nil | 1 | 0 | 0 | 1 | 2,622,048 | complete |
| v1 v2 nil | 2 | 0 | 1 | 0 | 2,530,219 | complete |
| v1 v2 nil | 2 | 1 | 0 | 0 | 4,452,352 | INCOMPLETE (240 s cap) |
| v1 v2 nil | 3 | 0 | 0 | 0 | 6,881,280 | INCOMPLETE (400 s cap) |
| v1 v2 nil | 1 | 1 | 1 | 1 | 5,050,368 | INCOMPLETE (240 s cap) |
| v1 nil nil | 1 | 1 | 0 | 1 | 4,476,928 | INCOMPLETE (240 s cap) |

No run found a violation. Example:
```
$ timeout 300 ./build/t_bounded_exhaustive 120 2 0 1 0 23 240 1
distinct states=2530219 transitions=15301572 max depth=28 pool overflows=0 ignored replies removed=4476422 (reduction on)
RESULT: exhaustive within the bounds; no violation of Q1, Q2a, Q2b, Q3, Q4, Q5a, Q5b
```
An earlier, unlogged 3-timer run with a 500 s cap reached 8,400,896 states, also with no violation.

## Behaviours that look unusual for Paxos but were not shown to violate a property

1. Ballots are not unique per node (`n = n_p + 1`, paxos.c:243), and an acceptor accepts Accept(n) from a proposer it did not promise n to (hypothesis 6).
2. Decide rewrites `v_a` but not `n_a` (paxos.c:366) (hypothesis 7).
3. The learner overwrites `agreed_value` unconditionally (paxos.c:365). `PAXOS_DECIDE_RESPONSE` is never produced, and the Decide's `session_id` is unused (hypothesis 8).
4. The timer is never disarmed: decided nodes keep running full rounds from their own `initial_value` with `n_a_max = 0`, raising `n_p` and pre-empting others (paxos.c:319-320, 268-269) (hypothesis 8).
5. Rejections are ignored: there is no abort on a majority of rejections, the `n_p` they carry is unused, and `response_count` (paxos.c:447) is never read (hypothesis 5).
6. Valueless nodes never act as proposers, even when they hold an accepted value (paxos.c:240-242) (hypothesis 3).
7. A completed quorum forks into two successors (paxos.c:459-467) (hypothesis 2).
8. `n_a_max` starts at 0 and adoption uses strict `>` (paxos.c:451), so a node that learned only via Decide (n_a=0) is ignored. This is harmless.
9. Rejected Promises still carry `n_a`/`v_a`, which the proposer ignores. This is harmless.
10. `paxos_send_command` mutates the server in place, while handlers are copy-on-write. A nil command silently erases the node's proposal but returns OK, and a running round keeps its old value (hypothesis 10).
11. The ballot wraps from INT64_MAX to INT64_MIN (defined behaviour), after which that proposer can never win. This is unreachable in practice (hypothesis 11).
12. Equality and hashing disagree: `paxos_server_equals` ignores `agreed_value`, `session_id` and `peers`; `paxos_message_equals` ignores a Promise's `n_p`; `paxos_server_hash` includes the timer's address (hash.c:166-174), so server hashes differ between processes (hypothesis 4).

## Not run / limits

- Q7 and Q8 are shown with 1000-round finite prefixes whose state repeats except for ballot and session numbers; they are not machine-checked lassos.
- The safety refutations are bounded: random testing, plus exhaustive search complete up to 2 timers and partial at 3.
- `peer_count == 0` was not tested. There `broadcast` calls `realloc(NULL, 0)` (paxos.c:225), which is implementation-defined; this is outside the three-node setting.
- LeakSanitizer was not enabled, and leaks are not part of Q1.

=== FILES ===
- Tests (`/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-19/output/tests/`): `harness.h`, `t_harness_selftest.c`, `t_livelock.c`, `t_successor_stall.c`, `t_nil_sole_proposer.c`, `t_equals_hash.c`, `t_sole_proposer_catchup.c`, `t_same_ballot.c`, `t_decide_relabel.c`, `t_retry_after_decide.c`, `t_dup_accept_response.c`, `t_command_nil.c`, `t_overflow_boundary.c`, `t_q6_enabled.c`, `t_random_safety.c`, `t_bounded_exhaustive.c`
- Scripts: `/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-19/output/tests/build.sh`, `/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-19/output/tests/run_all.sh`
- Logs: `/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-19/output/tests/logs/*.log`
- Binaries: `/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-19/output/tests/build/`
- `output/REPORT.md` was not written: the harness refused it, so the text above is the report.