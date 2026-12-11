I reviewed the code against 15 hypotheses: 9 confirmed, 6 refuted, none not run. output/REPORT.md was not written: the Write tool refused it ("Subagents should return findings as text"), so I did not route around that block and the full report is below for the caller to save. All tests and the run log are under /private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-01/output/tests/. ASan and UBSan reported nothing in any run; LeakSanitizer does not run on this macOS toolchain, so leaks were not checked.

# Report: review of a single-decree Paxos node (paxos.c, paxos.h, hash.c)

## Summary
The main defect is in `handle_reply` (paxos.c:443). It ignores a repeated response from the same node only in phase 1 (`if (preparing && proposer->responses[from])`). In phase 2, if the scheduler duplicates an AcceptResponse or an AcceptRequest, the same acceptor's answer is counted twice. The proposer then sends DecideRequest after only one acceptor has accepted (Q5b), and a node learns a value that was never chosen (Q5a).

A second defect makes this worse. On DecideRequest, `handle_request` overwrites `v_a` but leaves `n_a` unchanged (paxos.c:366). It also overwrites `agreed_value` without any check (paxos.c:365). Combined with the first defect, this produces:
- different nodes learning different values (Q2b),
- a learned value changing (Q4),
- two different values chosen (Q2a).

All of these were reproduced with fixed schedules. A random scheduler finds them when duplication is allowed and finds none when it is not.

For liveness, two competing proposers can block each other forever (Q8). A single proposer whose zero-delay timer keeps firing also never finishes a round (Q7/Q8). A single proposer with fair timing always succeeds.

## How the tests are built and run
- `output/tests/build.sh NAME` runs the brief's command: `clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -I../../input NAME.c ../../input/paxos.c ../../input/hash.c -o NAME`.
- `world.h` is a small scheduler harness. It keeps a message pool and supports deliver, deliver-and-keep-a-copy, drop, timer and command steps, plus choosing which successor to keep.
- After every step the harness checks Q2a, Q2b, Q3, Q4, Q5a and Q5b. A value counts as chosen when 2 distinct nodes accepted the same (n, v) through an AcceptRequest.
- `run_all.sh` builds and runs everything and writes `run_all.log`. A search of that log for "runtime error" and "AddressSanitizer" finds nothing.

## Hypotheses

### H1. Duplicated AcceptResponse counted twice; Decide sent without a majority (Q5b, Q5a): **confirmed**
- **Location:** `handle_reply`, paxos.c:443 (repeat check only when preparing), 447-448 and 455-456 (counts always go up), 459 (majority test).
- **Scenario:**
  1. Start with s1=v1, s2=nil, s3=v2. Fire s1's timer: it sends Prepare(1).
  2. Deliver Prepare s1→s1 and s1→s2, then deliver both PrepareResponses. s1 takes successor 0 and sends Accept(1,v1).
  3. Deliver Accept s1→s2. s2 is the only node that accepts.
  4. Deliver AcceptResponse s2→s1 and keep a copy, then deliver the copy. s1's success count is now 2 and it sends Decide(v1).
  5. Deliver Decide s1→s2. s2 learns v1, which was never chosen.
- **Test:** `tests/h01_dup_accept_response.c`, run with `./h01_dup_accept_response`.
- **Output:**
  ```
  s1 broadcasts Decide(v1) in round b=1; acceptors holding (b,v): 1
  !! Q5b violated
  s2 learns v1 (chosen already: NO)
  !! Q5a violated
  ```

### H2. Duplicating the AcceptRequest has the same effect (Q5b): **confirmed**
- **Location:** `handle_request`, paxos.c:354-362, answers every copy with ok. `handle_reply` then counts each answer (paxos.c:455).
- **Scenario:** Same start as H1. Deliver Accept s1→s2 twice, then deliver both AcceptResponses. s1 sends Decide(v1) with one acceptor.
- **Test:** `tests/h02_dup_accept_request.c`.
- **Output:** `acceptors holding (b,v): 1`, `!! Q5b violated`.

### H3. Nodes learn different values, and a learned value changes (Q2b, Q4): **confirmed**
- **Location:** Root cause is H1 (paxos.c:443). The overwrite at paxos.c:365 makes the change visible.
- **Scenario prefix** (`scenario_split.h`):
  1. s1 sends Prepare(1). Deliver it to all three nodes. s3 now has n_p=1.
  2. s1 sends Accept(1,v1). s2 accepts. Drop the copy to s3.
  3. Duplicate s2's AcceptResponse. s1 sends Decide(v1).
  4. Fire s3's timer: it sends Prepare(2). s3 and s1 promise, both reporting n_a=0.
  5. s3 sends Accept(2,v2). s3 and s1 accept, so v2 is chosen. s3 sends Decide(v2).
  6. s1's own Accept(1,v1) is now rejected.
- **Then:**
  1. Deliver Decide(v1) s1→s2. s2 learns v1.
  2. Deliver Decide(v2) s3→s3. s3 learns v2.
  3. Deliver Decide(v2) s3→s2. s2's value changes from v1 to v2.
- **Test:** `tests/h03_split_learning.c`.
- **Output:**
  ```
  !! Q2b violated: agreed values s1=nil s2=v1 s3=v2
  !! Q4 violated: s2 agreed_value v1 -> v2
  ```

### H4. Two different values chosen because Decide overwrites `v_a` but not `n_a` (Q2a): **confirmed**
- **Location:** `handle_request` DECIDE branch, paxos.c:366. The PROPOSE branch then reports the corrupted pair (paxos.c:347-348), and `handle_reply` adopts it (paxos.c:451-453).
- **Scenario:**
  1. Run the H3 prefix, so v2 is chosen at ballot 2.
  2. Deliver the bogus Decide(v1) to s1 and s3. Both now hold (n_a=2, v_a=v1).
  3. s3, whose own value is v2, fires its timer and sends Prepare(3) to s3 and s1. Both promises report (2, v1), so s3 adopts v1.
  4. s3 sends Accept(3,v1). s3 and s1 accept, so v1 is chosen at ballot 3.
- **Control run:** Do not deliver the bogus Decide to s1 or s3. s3 then proposes v2 and Q2a holds.
- **Test:** `tests/h04_two_chosen.c`.
- **Output:**
  ```
  before round 3: s1 (n_a=2,v_a=v1) s3 (n_a=2,v_a=v1)
  s3 round-3 value: v1
  !! Q2a violated: both v1 and v2 are chosen
  ```
  The control run shows Q2a=0.

### H5. Phase-1 responses double counted too (Q5b/Q2a precondition): **refuted**
- **Location:** paxos.c:443.
- **Scenario:** Duplicate the Prepare to s2 and duplicate s2's ok response.
- **Test:** `tests/h05_dup_prepare_response.c`.
- **Output:** `phase=propose success_count=1 response_count=1`. The check against `responses[from]` works in phase 1. A second Prepare with the same n gets ok=false.

### H6. Random scheduler: no safety violation without duplication; H1-H4 appear with it (Q1, Q2a, Q2b, Q3, Q4, Q5a, Q5b, Q6): **confirmed as stated** (random testing, not a proof)
- **Location:** The whole model. The checks are in `world.h`.
- **Scenario:**
  - 20,000 runs per mode, 300 steps each.
  - Each step delivers a message (keeping a copy 25% of the time when duplication is on), drops one, fires a timer (3%), or sends a command with nil, v1 or v2 (5%).
  - Successors and initial values are random.
  - Each run also checks that the timer is never disabled and that no two AcceptRequests carry the same n with different values.
- **Commands:** `./h06_random_sim 0 20000 300 11 30` and `./h06_random_sim 1 20000 300 11 30`.
- **Output, duplication off:** a value was learned in 19,191 runs; 0 runs violated any property; 0 ballot collisions.
- **Output, duplication on:** a value was learned in 19,015 runs. Runs with violations: Q2a 4, Q2b 32, Q4 32, Q5a 384, Q5b 3,214; Q3 0, Q6 0. 0 ballot collisions.
- **Resources:** no sanitizer reports (evidence for Q1). Peak memory was about 150 MB and each mode took about 17 s.

### H7. Every undecided state has an enabled event (Q6): **refuted as a defect** (the property holds)
- **Location:** `paxos_trigger_timer`, paxos.c:308-327. The timer is set at paxos.c:91 and never cleared.
- **Test:** `tests/h07_timer_always_enabled.c`.
- **Output:**
  - Nodes with no value: `status=0 is_nil=0 count=1 outbox=0`.
  - A node that has already decided: `count=1, new outbox=3 messages`.
- **Caveat:** If all nodes start with nil, the only events are timer steps that change nothing, plus commands. A checker that treats a state where nothing changes as deadlock would flag this.

### H8. Two competing proposers block each other forever with reliable delivery (Q8): **confirmed**
- **Location:** `paxos_start_propose`, paxos.c:243 (new ballot = own n_p + 1). There is no back-off. `paxos_timer_remaining_time` always returns 0 (paxos.c:296-300).
- **Scenario:** Each round:
  1. P fires its timer.
  2. Deliver all of P's Prepares, then all responses to P. P moves to Accept.
  3. Deliver Q's older Accepts. All are rejected.
  4. Swap P and Q (s1 and s3).
- **Test:** `tests/h08_dueling_livelock.c`, run with `./h08_dueling_livelock 200`.
- **Output:** `round 199: s3 n=200 ... n_p = 200 200 200 | accepts so far=0`, `nodes_learned=0`.

### H9. A single proposer whose timer fires too early never finishes a round (Q7 as written, Q8): **confirmed**
- **Location:** Session check in `handle_reply`, paxos.c:432. Every retry starts a new session (paxos.c:244, 267). The timer has no minimum delay.
- **Scenario:** Only s1 times out and every message is delivered. Each time, s1's timer fires after its Prepares arrive but before the PrepareResponses do. The late responses then belong to an old session and are ignored.
- **Test:** `tests/h09_single_proposer_eager_timer.c`, run with `./h09_single_proposer_eager_timer 100`.
- **Output:** `after 100 timeouts: s1 n=100 session=100 phase=propose ... accepts=0`.
- Q7 holds only if "keeps timing out" also means the timeout is longer than a round trip.

### H10. One proposer with fair timing gets every node to learn (Q7): **refuted as a defect**
- **Location:** paxos.c:243. Rejections carry the acceptor's `n_p`, but the proposer ignores it.
- **Scenario:** s2 and s3 have promised n_p=20, but s1 never saw it. s1 times out only after all its messages have been delivered.
- **Test:** `tests/h10_single_proposer_liveness.c`, run with `./h10_single_proposer_liveness 20`.
- **Output:** all three nodes learn v1 after 21 timeouts. The ballot climbs by only one per timeout.

### H11. Ballot or session counter overflow (Q1, Q7): **refuted for Q1**
- **Location:** `next_int`, paxos.c:206-210. It is used at lines 243, 244, 447, 450 and 456.
- **Scenario:** Set n_p and session_id to INT64_MAX by writing the struct fields directly.
- **Test:** `tests/h11_ballot_wrap.c`.
- **Output:** `n=-9223372036854775808`, `promises granted for the wrapped ballot: 0 of 3`. No undefined-behaviour report, because the wrap is explicit.
- After wrapping, the proposer could never win again. That state cannot be reached in practice, since ballots grow by one per round.

### H12. A nil propose command could put nil into a proposal (Q3, Q7): **refuted for Q3**, with a side effect confirmed
- **Location:** `paxos_send_command`, paxos.c:280-282, and `paxos_start_propose`, paxos.c:240.
- **Test:** `tests/h12_nil_command.c`.
- **Output:**
  - The round in progress keeps v1: `AcceptRequest value=v1`.
  - But `initial=nil`, and later timer firings send 0 messages.
- A nil command silently erases the node's value and stops it from retrying.

### H13. Ballots are not unique across nodes, so two proposers might reach phase 2 with the same n (Q2a): **refuted**
- **Location:** paxos.c:243. The ballot is own n_p + 1 with no node id, and session ids also start at 1 on every node.
- **Scenario:** s1 and s3 both start with n=1. s2 promises s1's first. s3's Prepare(1) is then rejected by the strict check `n > n_p` (paxos.c:349).
- **Test:** `tests/h13_same_ballot.c`.
- **Output:** `AcceptRequests from s1=3 s3=0`. H6 also found 0 ballot collisions in 40,000 runs.

### H14. The equality and hash helpers ignore fields the properties depend on (Q2b, Q4, Q5a, for any checker using them): **confirmed**
- **Location:**
  - `paxos_server_equals` (paxos.c:533-565) ignores `agreed_value`, `session_id`, the peer list and the outbox.
  - `paxos_message_equals` (paxos.c:507-512) ignores a PrepareResponse's `n_p`, but `paxos_message_hash` includes it (hash.c:88).
  - `paxos_server_hash` hashes the timer's memory address (hash.c:168-174).
- **Test:** `tests/h14_equals_hash.c`.
- **Output:**
  - Two servers differing only in agreed value (nil vs v2) and session (0 vs 7): equal=1, but different hashes.
  - Two PrepareResponses differing only in n_p (3 vs 4): equal=1, but different hashes.
- A model checker that merges states with these functions could merge a node that has learned a value with one that has not, and miss H3 and H4.

### H15. Decide is never acknowledged or resent, so a cut-off node never learns (Q7): **confirmed** (expected given Q7's premise)
- **Location:** The Decide branch of `handle_request` (paxos.c:364-368) sends no reply. DecideResponse is ignored (paxos.c:490-492). The only recovery is a fresh round after a timeout (paxos.c:319).
- **Scenario:** s3 is cut off while s1 runs 20 rounds. s1 and s2 learn v1; s3 stays nil. After s3 is reconnected, one more s1 timeout lets s3 learn v1.
- **Test:** `tests/h15_decide_loss.c`.
- **Output:** `A: ... s3=nil`, then `B: ... s3=v1`.

## Unusual behaviour not shown to break any property
- Ballots are not unique across nodes and session ids collide. The strict promise check (`n > n_p`) keeps this safe (H13, H6).
- A proposer ignores the `n_p` reported in rejections, so it climbs one ballot per timeout.
- Starting a proposal does not raise the node's own `n_p`. A retry before its own Prepare is delivered reuses the same n under a new session.
- The timer is never disabled. A node that has already decided keeps starting rounds and resending Decide; this broke nothing without duplication.
- When a majority is reached before all responses arrive, `handle_reply` returns two successors: move on now, or stay. Staying and moving on later with a value from a higher `n_a` is still correct Paxos.
- Responses that are stale (old phase or old session) or rejected still produce an unchanged copy of the node. In phase 2, rejections only raise `response_count`.
- An AcceptRequest raises `n_p` to n (paxos.c:358).
- DecideRequest is applied with no ballot and no evidence that a majority accepted it (paxos.c:364-368).
- `paxos_start_propose` changes proposer state even when the broadcast fails with PAXOS_PANIC (paxos.c:259). `paxos_send_command` then does not restore the value on PANIC. This path is not reachable with three nodes.
- `broadcast` with zero peers would call `realloc(NULL, 0)`, whose result is implementation-defined. Also not reachable.

## Suggested fixes (not applied)
1. In `handle_reply`, ignore a second response from the same node in both phases. `advance_proposer` already clears the `responses` array between phases. This alone removes H1-H4 and every violation H6 found with duplication.
2. When handling Decide, leave `v_a` alone. Do not overwrite an `agreed_value` that is already set to a different value.
3. Optional: make ballots unique and increasing, for example round × peer_count + me. Jump past the `n_p` reported in rejections, and add a random back-off to the timer (H8, H9).

Files are in /private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-01/output/tests/:
- world.h
- scenario_split.h
- build.sh
- run_all.sh
- run_all.log
- h01_dup_accept_response.c
- h02_dup_accept_request.c
- h03_split_learning.c
- h04_two_chosen.c
- h05_dup_prepare_response.c
- h06_random_sim.c
- h07_timer_always_enabled.c
- h08_dueling_livelock.c
- h09_single_proposer_eager_timer.c
- h10_single_proposer_liveness.c
- h11_ballot_wrap.c
- h12_nil_command.c
- h13_same_ballot.c
- h14_equals_hash.c
- h15_decide_loss.c