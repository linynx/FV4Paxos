I reviewed the code and ran 15 hypotheses, each with its own test under output/tests/. output/REPORT.md was not written: the Write tool refused it with "Subagents should return findings as text, not write report files". I did not work around that, so the full report is below. All tests build with the brief's clang command, exit 0, and produced no ASan or UBSan reports.

No safety property (Q1 to Q5b) could be broken in a reachable run, and Q6 holds. Q7 fails if the scheduler keeps choosing the "wait" successor (H10). Q8 livelock exists (H12, and H10). Separately, `paxos_server_equals` disagrees with the hash (H14), which matters for any checker that merges states by equality.

Outcomes:

| # | Property | Outcome |
|---|---|---|
| H1 | Q2a | refuted |
| H2 | Q2a, Q5b | refuted |
| H3 | Q4, Q2b | refuted as reachable; the handler is unguarded |
| H4 | Q2a, Q3 | phantom pair confirmed; safety impact refuted |
| H5 | Q5b (assertion) | confirmed, holds |
| H6 | Q2a, Q5b | refuted |
| H7 | Q1 | refuted |
| H8 | Q3 | refuted; side effect confirmed |
| H9 | Q6 (assertion) | confirmed, holds |
| H10 | Q7, Q8 | **confirmed (violation)** |
| H11 | Q7 | confirmed (slow catch-up, still live) |
| H12 | Q8 | **confirmed (livelock)** |
| H13 | Q4, Q2b, Q8 | refuted |
| H14 | checker soundness for Q2b, Q4 | **confirmed** |
| H15 | Q1–Q6 random walk | refuted (0 violations in 16.8M steps; positive control fires) |

Totals: 3 violations or defects confirmed (H10, H12, H14). 2 assertions confirmed to hold (H5, H9). H4 confirmed a phantom pair with no safety impact, and H11 confirmed slow but live catch-up. The other 8 defect hypotheses were refuted.

Files are in /private/tmp/claude-501/s/192512892578/scratchpad/blind-review/case-11/output/tests/:
- t01 to t15 test files, `harness.h` and `run_all.sh`
- `bin/` for the built tests
- `logs/` for each test's output

=== REPORT.md content ===

# Review report: single-decree Paxos node (paxos.c, paxos.h, hash.c)

## How to read outcomes
- **Defect hypothesis ("X can happen"):** confirmed means it was demonstrated; refuted means the check could not produce it.
- **Assertion hypothesis ("X always holds"):** confirmed means no counterexample was found. That is bounded or random evidence, not a proof.

## Build and run
From output/tests/, build each test like this:
`clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -I../../input -o bin/<t> <t>.c ../../input/paxos.c ../../input/hash.c`
then run `./bin/<t>`.

`sh run_all.sh` does this for all 15 tests and writes `logs/<t>.txt`. The last full run took 117 s, used at most 66 MB of resident memory, every test exited 0, and no sanitizer reported anything.

`harness.h` models the scheduler from the brief:
- **Pool:** a pool of pending messages.
- **Duplication and drop:** only for messages whose sender and receiver differ; a message to self is delivered exactly once.
- **Successors:** one of up to two successors is chosen, and only the chosen one's outbox enters the pool.
- **Monitors:**
  - Q2a: at most one value is chosen. Chosen means a majority produced AcceptResponse(ok) for the same (n, v).
  - Q2b: all set agreed_values are equal.
  - Q3: accepted and learned values were proposed and are not nil.
  - Q4: agreed_value never changes once set.
  - Q5a: a node learns only a value that is already chosen.
  - Q5b: a Decide(v) sent at ballot b implies (b, v) is already chosen.

## Hypotheses

**H1 (Q2a): two proposers on the same ballot.**
- Location: paxos_start_propose paxos.c:243, `new_n = next_int(n_p)`. Ballot numbers carry no node id.
- Scenario: s1=v1, s2=v2. Both timers fire, so both send Prepare(1). The 6 Prepare(1) messages are delivered in all 720 orders, each with both successor policies (1440 schedules), then the pool is drained.
- Check: t01_same_ballot_two_proposers.c
- Outcome: **refuted**. Output: "both proposers in ACCEPT with n=1: 0 / only s1: 720, only s2: 720 / violations: 0". The promise test uses strict `n > n_p` (paxos.c:347), so an acceptor promises each ballot only once.

**H2 (Q2a, Q5b): one proposer reuses a ballot with a new value.**
- Location: paxos.c:243 (ballot taken from the node's own acceptor n_p), paxos_send_command paxos.c:280-282, accept test `n >= n_p` paxos.c:357.
- Scenario:
  1. timer(s1) with v1, n=1.
  2. s2 and s3 promise, and s1 sends Accept(1,v1). s1's own Prepare to itself is still pending.
  3. send_command(s1, v2) starts session 2, again with n=1 and value v2.
  4. The rest is delivered FIFO, then in 20000 random orders.
- Check: t02_same_proposer_same_ballot.c
- Outcome: **refuted**. Output: "steps where session 2 (n=1, v2) was in ACCEPT=0 ... violations=0".

**H3 (Q4, Q2b): the Decide handler overwrites agreed_value unconditionally.**
- Location: handle_request DECIDE, paxos.c:364-368.
- Scenario:
  - Part 1: a forged Decide(v2) is sent to s3 after s3 learned v1.
  - Part 2: 20000 random runs with duelling proposers, drops, duplicates, and commands for the opposite value sent to nodes that have already decided.
- Check: t03_decide_overwrite.c
- Outcome: **refuted as reachable**. The forged message does flip s3, and the monitors flag Q4, Q2b, Q5a and Q3. In real runs: "Decide(v1)=5239, Decide(v2)=3384, both values=0, violations=0". Q4 holds only because Q2a and Q5b hold.

**H4 (Q2a, Q3): Decide sets v_a but not n_a, creating a phantom pair.**
- Location: paxos.c:366. The pair is then reported in PrepareResponse at paxos.c:348-349.
- Scenario:
  1. s3 accepts (1,v2) alone, so it is not chosen.
  2. v1 is chosen at ballot 2 by {s1, s2}.
  3. Decide(v1) reaches s3, which now reports (n_a=1, v_a=v1). It never accepted that pair.
  4. s3 then re-proposes v2 three times.
- Check: t04_decide_phantom_accept.c
- Outcome: phantom pair **confirmed** ("n_a=1 v_a=v1 (it accepted (1,v2), never (1,v1))"). Safety impact **refuted**: every later acceptance is v1, and "chosen values=1 (v1); violations=0".

**H5 (Q5b, assertion): a proposer only counts distinct replies from its current session.**
- Location: handle_reply, paxos.c:432 (phase and session filter), :443-446 (de-duplication by sender), :459 (majority test).
- Scenario:
  - A PrepareResponse delivered twice.
  - An AcceptResponse(ok) from s2 delivered 3 times while s3 is cut off.
  - A stale reply from session 1 arriving after a timer started session 2.
- Check: t05_dup_and_stale_responses.c
- Outcome: **confirmed** (the assertion holds). Outputs: "success=1 decide-in-pool=-1" and "stale ... success=0". Session 2 then re-discovers v1.

**H6 (Q2a, Q5b): a late reply can switch the proposed value after a majority.**
- Location: handle_reply paxos.c:459-471 returns two successors, "advance" and "wait"; paxos.c:451-454 lets a later reply change the value.
- Scenario: s3 has accepted (1,v2) alone. s1 runs ballot 2; s1 and s2 reply with n_a=0.
  - Branch A (advance): v1 is decided.
  - Branch B (wait): s3's late reply arrives, and v2 is decided.
- Check: t06_wait_branch_value_switch.c
- Outcome: **refuted**. Both branches are legal Paxos with violations=0. Which value wins depends only on the successor choice.

**H7 (Q1): signed overflow in the counters.**
- Location: next_int paxos.c:206-210, used at paxos.c:243, 244, 447, 450, 456.
- Scenario: a unit-level probe that sets n_p, session_id, success_count and response_count to INT64_MAX, then runs a round.
- Check: t07_counter_wrap.c
- Outcome: **refuted**. Values wrap to INT64_MIN without any UBSan report. After the wrap the node can never win a ballot again, but reaching it takes 2^63 rounds, so it is unreachable in practice.

**H8 (Q3, with a Q7 side effect): a nil command.**
- Location: paxos_send_command paxos.c:280-282; paxos_start_propose paxos.c:240-242.
- Scenario:
  - A: a nil command arrives mid-round.
  - B: a nil command, then 50 timer rounds.
- Check: t08_nil_command.c
- Outcome: Q3 **refuted**. The in-flight round still decides v1, with "nil acceptances=0". Side effect **confirmed**: "messages produced=0" over the 50 rounds, so the node stays silent until a non-nil command arrives.

**H9 (Q6, assertion): deadlock freedom.**
- Location: paxos_new_server paxos.c:91 sets the timeout, and nothing ever clears it; paxos_trigger_timer paxos.c:308-327.
- Scenario: probe the timer on:
  - fresh nodes with and without a value;
  - a node in PROPOSE, in ACCEPT, and in DECIDE;
  - a node that has learned;
  - the all-nil configuration.
- Check: t09_q6_timer_enabled.c
- Outcome: **confirmed**. Every probe returns successors=1. For nodes without a value the timer is a stutter step (equals=1, same_hash=1). In PROPOSE before the self-Prepare arrives, the probe gives equals=1 but same_hash=0 (see H14).

**H10 (Q7, Q8): the wait successor stalls progress under the Q7 premise.**
- Location: handle_reply paxos.c:459-471 (the two successors), :443-446 (duplicates ignored), :466 (the only forced advance is when all peers have answered).
- Scenario:
  - Only s1 times out.
  - All s1↔s2 messages are delivered, and duplicated too.
  - All of s3's traffic is dropped.
  - The timer fires only once the pool is empty.
  - Each round, at the two-successor point the scheduler picks "wait". 100 rounds are run, plus a variant that waits in the ACCEPT phase instead.
- Check: t10_q7_wait_branch.c
- Outcome: **confirmed**. Output: "100 rounds ... nodes that learned=0" and "duplicate reply ... unchanged=1". In the variant v1 is chosen, yet nobody learns. The control run that picks "advance" decides.
- Two caveats:
  - The failure needs the scheduler to keep picking "wait". With fairness on successor choice, or with s3 reachable, the proposer advances.
  - Q7's "all nodes" can never include a node whose traffic is all dropped; in the control run s3 stays nil.

**H11 (Q7): rejections are ignored.**
- Location: rejections carry n_p (paxos.c:346, :356), but handle_reply never reads it; the next ballot is own n_p+1 (paxos.c:243).
- Scenario: s2 and s3 are ahead by a gap of G ballots; s1 is the only proposer.
- Check: t11_q7_ballot_catchup.c
- Outcome: **confirmed**. s1 needs exactly G+1 rounds: 2, 6 and 21 rounds for G = 1, 5 and 20. Two timeouts that fire before s1's own Prepare reaches itself reuse ballot 1.

**H12 (Q8): duelling proposers livelock.**
- Location: paxos.c:243, :347, :357; timer retries at paxos.c:308-327 with no backoff and no leader.
- Scenario: s1 prepares and moves to ACCEPT. s2's timer fires and it prepares a higher ballot, so s1's Accepts are all rejected. Then s1 does the same to s2. 200 rounds, with every message delivered.
- Check: t12_q8_duelling_proposers.c
- Outcome: **confirmed**. Output: "rounds=200: acceptances recorded=0 ... nodes learned=0".

**H13 (Q4, Q2b, Q8): retries after a decision.**
- Location: paxos_trigger_timer paxos.c:319-320; value reset to initial_value at paxos.c:269.
- Scenario: s1 has decided v1. Then a command for v2 to s1, or s1's timer, plus s3 proposing v2, over 20000 random runs.
- Check: t13_post_decision_retry.c
- Outcome: **refuted**. Output: "Decide deliveries=153233 of which v2=0; violations=0".

**H14 (checker soundness for Q2b and Q4): equality versus hash.**
- Location: paxos_server_equals paxos.c:533-565 ignores agreed_value, session_id, peers and the outbox. paxos_message_equals paxos.c:507-512 ignores PrepareResponse.n_p. The hashes in hash.c include all of these.
- Check: t14_equals_hash.c
- Outcome: **confirmed**:
  - Two servers differing only in agreed_value (nil vs v2): equals=1, hash_equal=0.
  - Two servers differing only in session_id (1 vs 2): equals=1, hash_equal=0, and they react differently to the same reply (success 1 vs 0).
  - Two PrepareResponses differing only in n_p (4 vs 9): equals=1, hash_equal=0.
  - Hash collisions: nil vs the string "<nil>", and STRING vs ADDRESS values with the same bytes.
- Why it matters: an explorer that merges states by equals could hide a Q2b or Q4 violation and lose behaviours.

**H15 (Q1–Q6): randomized scheduler with all monitors.**
- Check: t15_random_walk.c, run with `[runs] [steps] [seed] [mode]`.
- Outcome: **refuted** (no violation found):
  - `20000 300 12345`: 12776 runs with a decision, 0 violations.
  - `60000 80 4242 contested`: 0 violations.
  - `3000 2000 777`: 0 violations in 525 s. This one ran before I added the mode argument; the default mode's logic is unchanged.
  - `selftest`, which injects a forged Decide: "violations=24918 ... Q4: s2 agreed_value changed v1 -> v2", so the monitors do fire.
  - In total 16.8M steps ran with no sanitizer report and at most 118 MB of resident memory.

## Unusual for Paxos, but no property violation shown
1. Ballot numbers are not unique across proposers (n_p+1, no node id). They are safe only because Prepare uses a strict `>` (H1).
2. One proposer can reuse a ballot with a different value (H2, H11).
3. The n_p in rejections is ignored (H11).
4. The Decide handler:
   - checks nothing;
   - sets v_a without n_a, giving a phantom pair;
   - never sends a DecideResponse, and a delivered DecideResponse returns 0 successors (paxos.c:490-492).
5. A node keeps retrying after it has decided, using its original initial_value (H13).
6. A majority produces two successors, "advance" or "wait", so the outcome depends on the scheduler (H6, H10).
7. send_command accepts nil, which silences the proposer. Any command abandons the round in flight (H8).
8. Counters wrap to INT64_MIN, after which the node can never win a ballot. This is unreachable in practice (H7).
9. The timer is a single static object and is never disabled. Firing it on a node without a value is a stutter step. The server hash includes the timer's pointer (hash.c:166-174), so hashes differ between processes (H9).
10. equals and hash are inconsistent, and the hash has collisions (H14).
11. A value can be chosen without any node knowing it (H5(b), H10 variant).
12. A proposer can learn a value other than the one it proposed (H6, branch B).

## Not done
- No exhaustive exploration and no external verifier, as the brief requires.
- LeakSanitizer is unavailable on macOS arm64, so leaks were not checked. Leaks are not part of Q1.