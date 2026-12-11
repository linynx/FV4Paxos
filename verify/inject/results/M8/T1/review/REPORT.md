13 hypotheses: 12 confirmed, 1 refuted, 0 not run. Defects confirmed: H1-H5 and H8-H10. Assertions that held: H6 (within bounds), H7 (with caveats), H11, H13. H12 (suspected defect) refuted.

`output/REPORT.md` was not written: the harness refused the Write with "Subagents should return findings as text, not write report files", so the full report is below for the caller to save. Tests are in `/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-08/output/tests/`: sources `t01`-`t16`, `harness.h`, `build.sh`, `run_all.sh`, and every run's log as `out_*.txt` / `time_*.txt`. Built binaries were removed afterwards.

# Review report: single-decree Paxos core (case-08)

All tests were built with the brief's command: `clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined tNN.c ../../input/paxos.c ../../input/hash.c -o bin_tNN`. `build.sh` runs it for every `t*.c`. `run_all.sh` rebuilds and runs everything; `run_all.sh --long` adds the long exploration runs. Every run was from `output/tests/`, one process at a time. The longest took 199 s and the largest peak RSS was 507 MB. No verifier was used. Exit codes: 134 means ASan aborted, 1 means a property problem was shown, 0 means otherwise.

## Summary

One root defect explains every safety problem found:
- `paxos_server_copy` (paxos.c:95-105) copies the attribute struct by value (lines 98, 103), so a copy shares `proposer.responses` with the original. paxos.h:136-139 promises copies "own independent response bits and outboxes".
- Every handler copies its const input (paxos.c:306, 324, 386, 416) and then writes, zeroes or frees that shared array (paxos.c:251, 394, 439, 458).

This causes:
- **Memory errors, even in a plain linear run** (H1, H2, H3).
- **A handler that mutates its const input.** A scheduler that evaluates more than one event from the same stored state then sees corrupted duplicate filters. Q5b, Q5a, Q2b, Q4 and Q2a are violated (H4, H5).

When the test harness gives each call a private deep copy, the explorer found no Q2a/Q2b/Q3/Q4/Q5a/Q5b/Q6 violation (H6, H7, H12). On liveness:
- Q8: yes. Retries and competing proposers can go on forever (H9, H10).
- Q7 fails when the only node still timing out has no value (H8). It holds under a fair single-proposer schedule (H11).

## Hypotheses

**H1 (Q1) The timer handler frees its input's response array.**
- **Location:** `paxos_trigger_timer` paxos.c:306 makes a shallow copy. `paxos_start_propose` paxos.c:251 then frees `proposer->responses`, which is the input's array.
- **Scenario:** `paxos_new_server` s1 with v1, fire the timer, keep the old state, then hash or free it (as a state store or "free the old state" scheduler would).
- **Check:** `t01_timer_frees_input.c`.
- **Outcome: confirmed.**
  - `./bin_t01_timer_frees_input ptr`: input and successor arrays differ (0x...930 vs 0x...950), and the input still points at 0x...930.
  - `./bin_t01_timer_frees_input hash`: exit 134, "heap-use-after-free ... paxos_server_hash hash.c:158; freed by paxos_start_propose paxos.c:251 <- paxos_trigger_timer paxos.c:311".
  - `./bin_t01_timer_frees_input free`: exit 134, "attempting double-free ... paxos_server_free paxos.c:141".

**H2 (Q1) Two successors share one array, so `paxos_successors_free` double-frees.**
- **Location:** `handle_reply` copies at paxos.c:416, `advance_proposer` copies again at 386, and both are returned at 451 and 462. `paxos_successors_free` (paxos.c:147-148) then frees the same pointer twice.
- **Scenario:** timer s1; deliver Prepare to s1 and s2; deliver PrepareResp(s1->s1), then PrepareResp(s2->s1). This gives 2 successors.
- **Check:** `t02_successors_share_buffer.c`.
- **Outcome: confirmed.**
  - `ptr` mode: input, successor0 (accept) and successor1 (propose) all point at 0x602000000990.
  - `free` mode: exit 134, "attempting double-free paxos_server_free paxos.c:141 <- paxos_successors_free paxos.c:148".

**H3 (Q1, also affects Q6) A linear run where every call has one successor ends with a successor holding a freed array.**
- **Location:** paxos.c:457-459. When the majority arrives with the last reply, `out->nodes[0]` (a shallow copy) is returned and `paxos_server_free(&current)` frees its array.
- **Scenario:**
  1. timer s2; deliver Prepare(s2->s2), so s2.n_p = 1.
  2. timer s1, which sends Prepare n=1.
  3. Deliver the three Prepares; the one to s2 is rejected.
  4. Deliver to s1: PrepareResp(s2, ok=0), PrepareResp(s1, ok=1), PrepareResp(s3, ok=1).
  5. Either deliver Accept(s1->s1) and then AcceptResp(s1->s1), or fire s1's timer.
- **Check:** `t03_last_response_uaf.c`.
- **Outcome: confirmed.**
  - Default mode: exit 134, "heap-use-after-free handle_reply paxos.c:434; freed by paxos_server_free paxos.c:141 <- handle_reply paxos.c:458".
  - `timer` mode: exit 134, "double-free paxos_start_propose paxos.c:251". This node's always-enabled timer event aborts.

**H4 (Q5b, then Q5a, Q2b, Q4) The handler mutates its const input, so a duplicated AcceptResponse is counted twice.**
- **Location:** paxos.c:439 sets the bit in the shared array, paxos.c:394 memsets it, and the duplicate filter at 434 lets the copy through. Root cause: paxos.c:95-105.
- **Precondition:** the scheduler explores more than one event from a stored state. World copies are made with `paxos_server_copy`. A linear scheduler hits H1-H3 instead.
- **Scenario (s1=v1, s2=nil, s3=v2):**
  1. s1 runs phase 1 with s1 and s2.
  2. s2 accepts (1,v1). AcceptResp(s2->s1) is delivered with duplication; call this state G.
  3. Branch A: s3 accepts and its reply reaches s1, which zeroes the shared bits. G.s1's bits go from [0 1 0] to [0 0 0].
  4. Branch B from G: the duplicate is counted again, and s1 broadcasts Decide(v1) with 1 of 3 acceptors.
  5. Continuing B: s3 gets (2,v2) chosen with s1, and the agreed values diverge and then flip.
- **Check:** `t04_branch_double_count_decide.c`.
- **Outcome: confirmed.** Exit 1. Log lines:
  - "[Q5b] s1 broadcasts Decide(v1) in round n=1; acceptors that accepted (1,v1): 1 of 3"
  - "[Q5a] s2 learns v1; chosen already: NO"
  - "[Q2b] s1 agreed v1 but s3 agreed v2"
  - "[Q4] s2 agreed_value changed v1 -> v2"
  - "RESULT: 9 property violations in branch B"

**H5 (Q2a, Q2b, Q4) The same mechanism in phase 1 lets two values be chosen.**
- **Location:** as H4. Value adoption at paxos.c:442-445 never sees (1,v1).
- **Scenario (s1=v1, s2=v2, s3=nil):**
  1. Ballot 1 runs normally: s1 and s2 accept (1,v1), so v1 is chosen and s1 learns it.
  2. timer s2 (n=2). Prepare is delivered to s3 and s1. PrepareResp(s3->s2) is delivered with duplication; call this state G.
  3. Branch A: s1's promise arrives, s2 adopts v1 and the shared bits are zeroed.
  4. Branch B from G: the duplicate s3 promise is counted twice, s2 proposes v2, and s3 and s2 accept (2,v2).
- **Check:** `t05_branch_two_values_chosen.c`.
- **Outcome: confirmed.** Exit 1. Log lines:
  - "[Q2a] chosen values now: v1=1 v2=1"
  - "[Q2b] s1 agreed v1 but s3 agreed v2"
  - "[Q4] s1 agreed_value changed v1 -> v2"
  - "RESULT: 3 property violations in branch B"

**H6 (Q2a, Q2b, Q3, Q4, Q5a, Q5b; assertion) With deep copies, the protocol logic is safe.**
- **Location:** the logic at paxos.c:228-262 and 320-464.
- **Check:** `t06_explore.c`, an explicit-state explorer over the unmodified library. Each call gets a fresh private node, and the explorer stores the bits a deep copy would hold. Model:
  - Messages between different nodes stay in the pool after delivery (unlimited duplication). Self messages are delivered exactly once.
  - Both successors of every call are explored.
  - Timer and command budgets are bounded.
  - A ghost history records every acceptance.
  - `n_p` inside reply messages is abstracted to 0, because `handle_reply` never reads it.
- **Outcome: confirmed within bounds.** This is bounded evidence, not a proof. Each run below was prefixed with `ASAN_OPTIONS=quarantine_size_mb=8` and reported "RESULT: no violation".

| Command | Coverage |
| --- | --- |
| `bfs 1-- 100 0 3000000` | complete: 5099 states |
| `bfs 1-2 101 0 3000000` | depth 16, 3M states |
| `bfs 1-- 200 0 3000000` | depth 18 |
| `bfs -1- 010 1 3000000` | depth 14 |
| `random 12- 220 0 15000 7 200` | 78.9M transitions checked |
| `random 121 222 1 8000 11 250` | 77.7M transitions checked |

- **Checker sanity:** with `MUTANT=1 ... random 12- 220 0 300 1 200` (the harness forgets the bits), the explorer reports Q2a 67104, Q2b 97426, Q4 3882, Q5a 7153 and Q5b 1336 violations.

**H7 (Q6; assertion) The timer is always enabled, so there is no deadlock.**
- **Location:** paxos.c:299-318. `timeout` is never NULL.
- **Check:** every visited state in H6, plus `bfs --- 111 0 100000`.
- **Outcome: confirmed, with caveats.** Q6 violations were 0 in every run.
  - In the all-nil configuration (8 states, 0 messages), only no-op timer events exist and nothing ever decides.
  - In the H3 state with the real library, the enabled timer event aborts.

**H8 (Q7) A node without an initial value never recovers a chosen value.**
- **Location:** `paxos_start_propose` paxos.c:231-233 returns early when `initial_value` is nil.
- **Scenario:**
  1. s1 (v1) gets v1 accepted by s1 and s2. Its self AcceptResp is delivered and everything else involving s1 is lost.
  2. Only s2 (nil) keeps timing out, 100 times. Delivery among {s2, s3} is reliable.
- **Check:** `t08_nil_node_never_recovers.c`.
- **Outcome: confirmed.** Exit 1. This reads "only one proposer keeps timing out" as "only one node's timer keeps firing".
  - "messages sent by s2's timer=0, s2 state hash unchanged=yes ... 0 of 2" learned.
  - Contrast run with s2=v2: 2 of 2 learn.

**H9 (Q8, Q7) A single proposer can pre-empt itself forever.**
- **Location:**
  - paxos.c:299-318: every timeout starts a new session (235, 258).
  - paxos.c:423: replies from old sessions are ignored.
  - paxos.c:287-297: the timer has no notion of elapsed time.
- **Scenario:** 50 times: timer s1, then deliver everything pending at that moment.
- **Check:** `t09_single_proposer_preempts_itself.c`.
- **Outcome: confirmed.** Exit 1, "50 timeouts of s1, 297 deliveries, ... acceptances=0, nodes that learned=0".

**H10 (Q8) Two proposers can duel forever.**
- **Location:** paxos.c:234, 340, 348. There is no backoff and no leader.
- **Scenario:** s1 and s3 alternate. Each one's Prepare is delivered everywhere before the other's Accept, so every Accept is rejected. 25 cycles.
- **Check:** `t10_dueling_proposers.c`.
- **Outcome: confirmed.** Exit 1, "ballots reached n=51, acceptances=0, nodes that learned=0".

**H11 (Q7; assertion) One proposer with fair delivery gets every node to learn.**
- **Location:** paxos.c:234 and 442-445. The `n_p` carried in rejections is unused.
- **Scenario:**
  1. s3 pushes n_p of s2 and s3 to 5 and gets (5,v2) chosen without deciding.
  2. Then only s1 (n_p=0) times out, and each of its rounds runs to completion.
- **Check:** `t11_fair_single_proposer_learns.c`.
- **Outcome: confirmed.** Exit 0, "all nodes learned=1 after 6 rounds of s1; values: s1=v2 s2=v2 s3=v2; chosen values=1". The ballot only climbs by +1 per round.

**H12 (Q2a; suspected defect) Non-unique ballots let two proposers win the same n.**
- **Location:** paxos.c:234. `n_p + 1` contains no node id.
- **Scenario:** s1 and s3 both use n=1. All 720 orders of the Prepare deliveries are tried, each with 2 orders of reply delivery.
- **Check:** `t12_same_ballot_two_proposers.c`.
- **Outcome: refuted.** Exit 0, "1440 runs; both ... with n=1: 0; only s1: 720; only s3: 720". A promise requires n strictly greater than n_p (paxos.c:340). This relies on the duplicate filter, which H5 breaks.

**H13 (Q1; assertion) Ballot and session arithmetic never overflows.**
- **Location:** `next_int` paxos.c:197-201 wraps instead of overflowing.
- **Check:** `t14_ballot_wraparound.c`, with n_p and session_id set to INT64_MAX.
- **Outcome: confirmed.** Exit 0 with no UBSan report. The node wraps to n=INT64_MIN and then rejects its own Prepare forever.

## Unusual behaviours not shown to violate a property

- **U1 (`t13`, run).**
  - `paxos_server_equals` (paxos.c:524-556) ignores `agreed_value`, `session_id` and the peers. `paxos_server_hash` (hash.c:119-176) includes `agreed_value` and `session_id`.
  - `paxos_message_equals` ignores `PrepareResp.n_p` (paxos.c:498-503); the message hash includes it (hash.c:88).
  - Output: "undecided vs decided(v1): equals=1 hash_equal=0"; "session 1 vs 2: equals=1", although the same reply gives success_count 1 vs 0.
- **U2 (`t14`, run).** Wraparound makes the node unable to lead, but only after 2^63 rounds.
- **U3 (`t15`, run).** The Decide handler (paxos.c:355-358):
  - overwrites `agreed_value` and `v_a` unconditionally and keeps `n_a`;
  - sends no DecideResponse;
  - leaves an acceptor that never accepted reporting n_a=0, v_a=v1;
  - has no local Q4 guard: a hand-built Decide(v2) changes s2 from v1 to v2.
- **U4 (`t15`, run).** Decided nodes keep proposing on timeout (paxos.c:310-311). The new round re-decides the same value.
- **U5.** Ballot numbers are not unique per node, and the n_p in rejections is ignored. Catch-up is slow (t11).
- **U6 (`t16`, run).** `paxos_server_copy` drops the outbox: "original outbox=3 copy outbox=0; response bits shared=yes".
- **U7 (not run).** A reply's `from` is taken from the request's `to` (paxos.c:330).
- **U8.** The "wait" successor (paxos.c:462) may later adopt a different value. This is valid Paxos and was explored in H6.
- **U9.** Rejections never end a round early; the proposer waits for the timeout.
- **U10.** `paxos_server_hash` includes the timer's address (hash.c:166-174).
- **U11 (not run).** `paxos_send_command` mutates the node in place and replaces `initial_value` mid-round. A nil command would disable proposing on that node.

**Fix (not applied):** make `paxos_server_copy` allocate a fresh `peer_count`-sized array, copy the entries, and copy the outbox. This removes H1-H5.