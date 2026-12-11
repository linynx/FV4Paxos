15 hypotheses. 4 are confirmed defects: H1 (Q2a), H2 (Q2b), H3 (Q4) and H4 (Q2a and Q4). 3 are confirmed behaviours that break none of the properties: H13, H14 and H15. H14 answers Q8: yes, two proposers can livelock. 8 are refuted: H5 (Q3), H6 (Q5a), H7 (Q5b), H8 (Q2a with the same n), H9 (Q1), H10 (Q1 at INT64_MAX), H11 (Q6) and H12 (Q7).

**`output/REPORT.md` was not written.** The Write tool refused it ("Subagents should return findings as text, not write report files"), and I did not work around that block. The full report is below, ready to save as `/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-20/output/REPORT.md`.

The tests are in `/private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-20/output/tests/`:
- `harness.h`
- `build.sh`, which uses exactly the compiler command from the brief
- `run_all.sh`
- `run_all.log`, the full output of the run
- `t01_two_values_chosen.c` through `t11_counter_wrap.c`

`run_all.sh` exited with 0. No process used more than about 480 MB RSS or ran longer than 7 s. No verifier was used.

---

# Review report: single-decree Paxos node (`paxos.c`, `paxos.h`, `hash.c`)

## How the checks were run

All tests are in `output/tests/`. `harness.h` is a small model of the scheduler from the brief:
- a pool of pending messages;
- delivery with a chosen successor;
- duplication and dropping, only between different nodes;
- timer firing and `paxos_send_command`.

It also keeps a ghost history of accept events: it records (node, n, v) whenever a node answers an AcceptRequest with `ok = true`. "Chosen" means a majority accepted the same (n, v) in that history, which is how Q2a, Q5a and Q5b are checked. After every step the harness checks Q2a, Q2b, Q3, Q4, Q5a and Q5b, and it probes the timer for Q6.

Every test is built with the compiler command from the brief, through `output/tests/build.sh`:
```
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  -I../../input tNN.c ../../input/paxos.c ../../input/hash.c -o tNN
```

The full run was:
```
cd output/tests && ASAN_OPTIONS=quarantine_size_mb=32 sh run_all.sh > run_all.log 2>&1
```
It exited with 0, and the full output is in `run_all.log`. Each process stayed under about 480 MB RSS and 7 s.

Each hypothesis is stated as a suspected problem. `confirmed` means a test showed it. `refuted` means the test looked for it and did not find it. For the random exploration in `t04`, `refuted` means no counterexample in the steps explored, not a proof.

## Hypotheses

### H1 (Q2a): two values get chosen because the proposer ignores accepted values in promises — confirmed

**Location:** `handle_reply` in `paxos.c`, lines 449-453.
- On a PROPOSE_RESPONSE it counts only `ok`. It never reads `n_a` or `v_a`.
- `proposer->n_a_max` is only ever reset to 0 (line 268).
- `advance_proposer` (lines 408-409) always sends `proposer->value`, which is the node's own `initial_value` (line 269). The proposer never takes over the highest-numbered accepted value.

**Scenario:** s1 starts with v1, s2 with nothing, s3 with v2.
1. Fire s1's timer. Deliver PrepareRequest(1) from s1 to s1 and to s2, then both promises back to s1, picking successor 0.
2. Deliver AcceptRequest(1, v1) to s1 and s2. v1 is now chosen at n=1.
3. Fire s3's timer (n=1). Deliver s3's request to itself and the reply. Drop the requests from s3 to s1 and s2.
4. Fire s3's timer again (n=2). Deliver PrepareRequest(2) to s2 and s3. s2's promise carries (n_a=1, v_a=v1).
5. Deliver both promises to s3. s3 broadcasts AcceptRequest(2, v2) anyway.
6. Deliver that AcceptRequest to s2 and s3. v2 is now chosen at n=2.

**Check:** `t01_two_values_chosen.c`. `t02`, `t03` and `t04` back it up.

**Run:** `sh build.sh t01_two_values_chosen && ./t01_two_values_chosen`
```
v1 chosen at n=1: 1
PromiseResponse s2->s3: ok=1 n_a=1 v_a=v1
AcceptRequest s3->s2: n=2 value=v2 (s3 proposer n_a_max=0)
v2 chosen at n=2: 1
RESULT: Q2a VIOLATED, Q2b VIOLATED, Q4 VIOLATED
```
The random exploration finds this on its own:
- `t04 20000 80`: 196 runs violate Q2a.
- `t04 20000 80 nocmd`: 90 runs violate Q2a.
- The earliest failure came at step 21.

### H2 (Q2b): nodes end up with different `agreed_value`s — confirmed

**Location:** this follows from H1. The DecideRequest handler is in `handle_request`, lines 364-368.

**Scenario:** continue H1. Deliver s3's accept replies (from s2 and from s3), then DecideRequest(v2) from s3 to itself. s1 already holds v1.

**Check:** `t01_two_values_chosen.c`.

**Run:** same command as H1.
```
s1 ... agreed=v1   s3 ... agreed=v2
Q2b: s1.agreed=v1 s3.agreed=v2 -> VIOLATED
```
In `t04`, 27 runs violate Q2b in full mode and 10 in `nocmd` mode.

### H3 (Q4): a completed decision is overwritten by a later timer round — confirmed

**Location:**
- `handle_request`, line 365, sets `agreed_value` unconditionally.
- `paxos_trigger_timer`, lines 319-320, starts a new round even when `agreed_value` is already set.

**Scenario:** s1 has v1, s2 has nothing, s3 has v2.
1. Fire s1's timer and deliver every message. All three nodes learn v1.
2. Fire s3's timer (n = n_p + 1 = 2) and deliver every message. All three nodes switch to v2.

**Check:** `t02_decision_overwritten_by_retry.c`.

**Run:** `./t02_decision_overwritten_by_retry`
```
all nodes learned v1: 1
Q4 VIOLATION at s3: agreed_value v1 -> v2
Q4 VIOLATION at s2: agreed_value v1 -> v2
Q4 VIOLATION at s1: agreed_value v1 -> v2
RESULT: Q4 VIOLATED, Q2a VIOLATED
```

### H4 (Q2a, Q4): a single proposer can change a decided value through `paxos_send_command` — confirmed

**Location:** `paxos_send_command`, lines 280-282. It replaces `initial_value` and restarts the round whatever the node has accepted or learned.

**Scenario:** s1 has v1; s2 and s3 have nothing.
1. Fire s1's timer and deliver everything. All nodes learn v1.
2. Fire s1's timer again and deliver everything. v1 is kept, so a plain retry does no harm.
3. Call `paxos_send_command(s1, v2)` and deliver everything. All nodes switch to v2.

**Check:** `t03_command_after_decision.c`.

**Run:** `./t03_command_after_decision`
```
after self-retry: Q4=0 Q2a=0
Q4 VIOLATION at s3/s2/s1: agreed_value v1 -> v2
RESULT: Q4 VIOLATED, Q2a VIOLATED
```

### H5 (Q3): a nil or never-proposed value can be accepted or learned — refuted

**Location:**
- `paxos_start_propose`, line 240: a node with a nil initial value starts no round.
- `advance_proposer`, lines 409 and 412.
- `handle_reply`, line 432: it advances only in the PROPOSE or ACCEPT phase, so the zeroed value from phase NONE is never sent.
- A `send_command(nil)` in the middle of a round does not touch `proposer->value`.

**Scenario:** random schedules with `send_command(nil)` in about 10% of command steps, plus duplication and drops. Every accepted and learned value is checked against the set of proposed values.

**Check:** `t04_random_explore.c`, and `t09` for the nil command.

**Run:** `./t04_random_explore 20000 80` and the same with `nocmd`.
- Both report 0 runs violating Q3, over 1.6M steps each.
- `t09` shows that `send_command(nil)` sends nothing.

### H6 (Q5a): a node learns a value that has not been chosen yet — refuted

**Location:** `handle_request`, lines 364-368, learns unconditionally. Only `advance_proposer` with `preparing == false` sends a Decide.

**Scenario:** random schedules with duplicated accept replies and Decides, the "stay" successor at a quorum, and competing proposers. At each learn event the harness checks that the learned value is already chosen.

**Check:** `t04_random_explore.c`.

**Run:** 0 runs violate Q5a in either mode. 1594 runs (full mode) and 2468 runs (`nocmd` mode) contained at least one learn event. In H1–H4, v2 really is chosen before anyone learns it. The defect there is two values chosen (Q2a), not learning an unchosen value.

### H7 (Q5b): a Decide is sent without a majority having accepted (b, v) — refuted

**Location:** `handle_reply`, lines 443-466: duplicate suppression with `responses[from]`, the session and phase filter at line 432, and the two-successor quorum. Also `advance_proposer`, lines 400-403 and 411-412.

**Scenario:** duplicated accept replies, stale replies from an earlier session, and the scheduler choosing the non-advancing successor so the proposer reaches the quorum again later. For each chosen successor whose outbox holds a Decide, the harness checks that a majority accepted (`proposer.n`, value).

**Check:** `t04_random_explore.c`.

**Run:** 0 runs violate Q5b in either mode. Steps that produced two successors: 17,615 in full mode and 22,103 in `nocmd` mode.

### H8 (Q2a): proposal numbers are not unique across nodes, so two values could be accepted under one n — refuted

**Location:** `paxos_start_propose`, line 243: `n = n_p + 1`, with no node id mixed in.

**Why it holds:** the promise check is strict (`n > n_p`, line 349). Each acceptor promises a given n at most once, so only one proposer can collect a majority for that n. A proposer that reuses an n in a new session has moved its only proposer state to that session, so the old session cannot reach phase 2.

**Check:** `t04`. Its `sameN` counter fires if two accept events share an n but differ in value.

**Run:** `sameN=0` in both modes.

### H9 (Q1): memory errors or undefined behaviour under duplication, drops and successor choice — refuted

**Location:** `paxos_server_copy` (lines 95-114), `broadcast` (212-235), `handle_reply` (421-469), `paxos_set_response` (123-139), and `hash.c`.

**Check:** `t04` under ASan and UBSan with `-fno-sanitize-recover`, running all step kinds. The Q6 probe also calls trigger and free on every state. `t01`–`t11` run under the sanitizers too.

**Run:** 2 × 20000 runs × 80 steps:
- No sanitizer reports, exit status 0.
- Every call returned `PAXOS_OK`. The harness exits with 2 on any other status.
- Leak detection was not checked separately.

### H10 (Q1): signed overflow in `n_p + 1` or `session_id + 1` at INT64_MAX — refuted, but progress stops

**Location:** `next_int`, lines 206-210, used at lines 243, 244, 447, 450 and 452.

**Scenario:** a constructed start state the scheduler cannot reach: every `n_p` = INT64_MAX and s1's `session_id` = INT64_MAX. Fire s1's timer three times with full delivery.

**Check:** `t11_counter_wrap.c`.

**Run:** UBSan stays silent.
- The proposal number wraps to -9223372036854775808 on every retry.
- Every promise is refused and nobody learns.
- So the counter wraps instead of saturating.

### H11 (Q6): an undecided state with no enabled event — refuted

**Location:** `paxos_trigger_timer`, lines 308-327. `timeout` is set at line 91 and never cleared.

**Check:** the `t04` probe fires the timer on every node after every step. `t09` covers a system where all three nodes have no value.

**Run:** 0 runs violate Q6 in either `t04` mode. `t09` prints `successors=1 is_nil=0 outbox=0 equal_to_current=1` for every node. For a node without a value, the only enabled event is a step that changes nothing, so Q6 holds only in that weak sense.

### H12 (Q7): the last remaining proposer cannot catch up with higher promises because rejections' `n_p` is ignored — refuted (slow, but live)

**Location:**
- `handle_reply`, line 449: a refusal is counted, but the `n_p` it carries (set at line 346) is never read.
- `paxos_start_propose`, line 243: n comes only from the node's own `n_p`.

**Scenario:**
1. s3 (v2) runs `gap` phase-1 rounds reaching only s2 and s3, keeping the non-advancing successor each time. s2 and s3 end with `n_p = gap`; s1 stays at 0.
2. Only s1 (v1) times out from then on, with every message delivered each time.

**Check:** `t05_single_proposer_liveness.c`.

**Run:**
- `./t05_single_proposer_liveness 10` prints `s1 needed 11 timer rounds; all nodes learned: 1`.
- With 50 it prints `needed 51 ... learned: 1`.

Everyone learns, but catching up takes one timeout per missing proposal number.

### H13 (Q7/Q8): a retry fired before the self-promise arrives reuses n and cannot succeed — confirmed (a wasted round, not a Q7 violation)

**Location:**
- `paxos_start_propose`, lines 243-244: n is unchanged while `session_id` increases.
- Line 349: the promise check is strict.
- Line 432: replies from the old session are dropped.

**Scenario:** s1 has v1; the others have nothing.
1. Fire s1's timer twice in a row. Both sessions send PrepareRequest with n=1.
2. Deliver the session-1 requests, then the session-2 requests, then all replies.

**Check:** `t07_retry_reuses_number.c`.

**Run:**
```
n=1 session=1 ... n=1 session=2
session-2 promises granted: 0 of 3
s1 proposer: phase=propose responses=3 successes=0 -> stuck until next timeout
```
The next timeout uses n=2 and succeeds.

### H14 (Q8): competing proposers pre-empt each other forever, with every message delivered — confirmed

**Location:**
- `paxos_start_propose`, lines 237-271: no back-off, and no attempt to finish a value it has seen accepted.
- `handle_request`, lines 349 and 357: an AcceptRequest below the new promise is refused.

**Scenario:** s1 has v1 and s3 has v2. Each half-round goes like this:
1. Proposer P fires its timer. Its PrepareRequest reaches all three nodes and is promised.
2. P reaches a quorum and broadcasts AcceptRequest.
3. Before those arrive, the other proposer fires and collects every promise with n+1.
4. P's AcceptRequests are delivered and all refused.
5. The two proposers swap roles and the pattern repeats.

**Check:** `t06_dueling_livelock.c`.

**Run:** `./t06_dueling_livelock 100`
```
rounds=100 accepted AcceptRequests=0 any node learned=0 pending=3
s1 n_p=101 ... s3 proposer n=100 phase=accept
RESULT: livelock schedule CONFIRMED
```
Each half-round returns the system to the same shape with n one higher, so this can go on forever. Q7's premise rules this schedule out, so it answers Q8 rather than breaking Q7.

### H15 (Q7): `send_command` with a nil value permanently silences a proposer — confirmed as behaviour, not counted as a Q7 violation

**Location:** `paxos_send_command`, lines 280-282, stores the nil value. `paxos_start_propose`, line 240, then turns every later timer into a no-op.

**Scenario:** s1 has v1; s2 and s3 have nothing. Call `send_command(s1, nil)`, then fire s1's timer five times with full delivery.

**Check:** `t09_nil_proposer_stutter.c`.

**Run:**
```
messages sent=0 initial_value=nil
after 5 timer rounds of s1: pending=0 s1.agreed=nil s1.n_p=0
```
If s1 was the only node with a value, nobody can ever learn. Whether this breaks Q7 depends on whether a node without a value still counts as a proposer.

## Unusual behaviours not shown to violate Q1–Q8

- **U1. Equality and hashing of server states disagree.** `paxos_server_equals` (`paxos.c` 529-561) ignores `agreed_value`, `session_id`, `peers` and the outbox. `paxos_server_hash` (`hash.c` 119-176) includes `agreed_value` and `session_id`. `t08` finds two reachable pairs of states that compare equal but hash differently:
  - s2 just before and just after learning v1: `equals=1 hash_a=cefd43de... hash_b=298e9c46...`;
  - s1 after one timer firing and after two: same n, different session.

  A checker that deduplicates states by equality alone would merge a decided node with an undecided one.
- **U2. The server hash depends on a pointer address.** `hash.c` 166-174 hashes the address of the static timer. Two runs of `t08` gave different hashes for the same state (`af64eac4...` vs `cefd43de...`).
- **U3. Decide writes `v_a` but not `n_a`.** At `paxos.c:366`, in `t10`, s3 never accepted anything but reports (n_a=0, v_a=v1) after a Decide. This is harmless today only because proposers ignore `v_a` (H1).
- **U4. Promise replies carry the old `n_p`.** Line 346 reads it before line 350 updates it, and nothing reads the field (H12).
- **U5. There is no Decide acknowledgement.** Nothing ever sends a DECIDE_RESPONSE. Delivering one, or an unknown message kind, gives zero successors (lines 486-488).
- **U6. A quorum produces two successors.** The "stay" successor can reach the quorum again and rebroadcast the Accept or Decide of the same session. This happened about 40k times in `t04` with no Q5b failure.
- **U7. The timer is never disabled after a decision** (line 319). On its own this does no harm: in `t03`, s1's retry after deciding kept v1. Combined with H1 it causes H3.
- **U8. `paxos_message_equals` omits `n_p` for PROPOSE_RESPONSE, but the hash includes it** (`paxos.c:504`, `hash.c:88`).
- **U9. `n_a_max` is dead state.** It is only reset, compared and hashed. It is what is left of the missing step that adopts an already-accepted value.
- **U10. Proposal numbers wrap instead of saturating** at INT64_MAX (H10).

## Summary

| Outcome | Hypotheses |
| --- | --- |
| Confirmed defects | H1 (Q2a), H2 (Q2b), H3 (Q4), H4 (Q2a and Q4) |
| Confirmed behaviours that break no property | H13 (wasted retry round), H14 (dueling livelock; answers Q8 yes), H15 (nil command silences a proposer) |
| Refuted | H5 (Q3), H6 (Q5a), H7 (Q5b), H8 (Q2a, same n), H9 (Q1), H10 (Q1 at INT64_MAX), H11 (Q6), H12 (Q7: live, but slow to catch up) |

The four defects share one cause: the proposer never takes over a value that has already been accepted. Two things make the damage worse: Decide overwrites `agreed_value`, and rounds restart after a decision.