# Paxos code review

12 hypotheses tested. 10 were confirmed and 2 were refuted in the stated scenarios. Two confirmations use seeded counter-boundary snapshots. The full schedules leading to those snapshots were **not run**. The repeating schedules below were executed for finite prefixes. Their continuations follow from the state transitions described in each finding.

## Build and execution

The checks use the scheduler API with three nodes. Except for the two counter-boundary snapshots, the tests only deliver, duplicate, or drop messages taken from the actual outboxes. The acceptance history records successful AcceptRequest handling by distinct nodes.

I ran this from the case root. All four builds and tests exited successfully, with no ASan or UBSan diagnostics. Zsh reported at most 44,704 KiB peak resident memory and 0.16 seconds of wall time for any timed command.

```zsh
set -e
ulimit -t 590
ulimit -s 8192
mkdir -p output/tests/.tmp
export TMPDIR="$PWD/output/tests/.tmp"
TIMEFMT='%E wall, %M max RSS'
for test_name in ordinary progress boundaries metadata; do
  time clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Iinput "output/tests/$test_name.c" input/paxos.c input/hash.c -o "output/tests/.tmp/$test_name"
  time "output/tests/.tmp/$test_name"
done
```

## Hypotheses

1. **Q2a. Two proposers can choose different values using the same initial ballot. Refuted in the tested collision.**  
   `paxos.c`, `paxos_start_propose` line 243, `handle_request` lines 348–356, and `handle_reply` lines 453–464.  
   Fire s1 with v1 and s2 with v2. Both send ballot 1. Deliver their own prepares first, then s1’s prepare to s3, then the remaining prepares and replies. The strict comparison grants each acceptor’s first prepare at ballot 1 once. Only s1 gets two grants. Deliver the resulting accepts and decisions.  
   Check `output/tests/ordinary.c`, `collision`. Run `output/tests/.tmp/ordinary`.  
   Observed `collision: ballot 1, s2 only 1 prepare grant; v1 accepted by 3, v2 by 0`.

2. **Q3. An absent proposal produces no accepts, and a later proposer carries forward an accepted value. Confirmed.**  
   `paxos.c`, `paxos_start_propose` lines 239–242 and 268–269, `handle_reply` lines 453–458, and `advance_proposer` lines 410–418.  
   Initialize all three nodes without proposals and fire each timer. Submit v1 to s1 and deliver all traffic. Then submit v2 to s2 and deliver all traffic. The initial timers produce no accepts, and both ballots accept the proposed v1.  
   Check `output/tests/ordinary.c`, `validity_and_stability`. Run `output/tests/.tmp/ordinary`.  
   Observed `validity: nil starts accepted nothing; ballots 1 and 2 each accepted v1 at 3 nodes`.

3. **Q5a, Q5b. A duplicate AcceptResponse from a single voter cannot produce a certificate, and an earlier session’s prepare reply is ignored. Confirmed.**  
   `paxos.c`, `handle_reply` lines 434–460 and 463–469, `advance_proposer` lines 409–418, and `handle_request` lines 368–372.  
   Fire s1 twice before delivering its first round’s messages. Deliver s2’s positive prepare reply for the first session to the second session and check that the count stays zero. Drain those sessions and start ballot 2. Deliver a prepare quorum, then deliver s2’s AcceptRequest and its positive reply twice. Check that s1 remains in ACCEPT and nobody learns. Deliver s1’s own AcceptRequest and reply to supply the second voter, then deliver the DecideRequests.  
   Check `output/tests/ordinary.c`, `duplicate_certificate`. Run `output/tests/.tmp/ordinary`.  
   Observed `certificate: stale prepare ignored; duplicated accept counted once; Decide followed a second voter`.

4. **Q2b, Q4. A later command proposing v2 preserves the existing v1 decisions in an ordinary higher-ballot run. Confirmed.**  
   `paxos.c`, `paxos_trigger_timer` lines 319–324, `paxos_send_command` lines 280–284, `handle_reply` lines 453–458, and `handle_request` lines 368–370.  
   Submit v1 to s1 and let everyone learn. Fire s1’s timer and check for an empty outbox. Submit v2 to s2 and deliver the new round. Check all three learned values after every delivered message.  
   Check `output/tests/ordinary.c`, `validity_and_stability`. Run `output/tests/.tmp/ordinary`.  
   Observed `stability: after a learned timer and a v2 command, all 3 still learned v1`.

5. **Q6. Three nodes without initial proposals and an empty network are deadlocked. Refuted.**  
   `paxos.c`, `paxos_new_server` line 91, `paxos_server_copy` lines 98–112, `paxos_trigger_timer` lines 308–330, and `paxos_send_command` lines 280–284.  
   Initialize all nodes without proposals and fire each timer with the pool empty. Each firing has a successor and can be repeated. Submitting a proposal also enables network traffic. The constructor enables the timer and the scheduler handlers preserve its pointer in copied states.  
   Check `output/tests/ordinary.c`, `validity_and_stability`. Run `output/tests/.tmp/ordinary`.  
   Observed `enabled: all 3 timers returned one successor with an empty outbox`.

6. **Q7. Dropping one DecideRequest can strand a node even when a majority communicates reliably. Confirmed.**  
   `paxos.c`, `advance_proposer` lines 414–418, `handle_request` lines 368–372, and `paxos_trigger_timer` lines 319–324.  
   Let s1 reach prepare and accept quorums with s1 and s2. Drop just the DecideRequest to s3 and deliver all other messages. Continue firing only s1’s timer. The timer produces an empty outbox after s1 learns, so the empty-pool state can repeat with s3 still undecided.  
   Check `output/tests/progress.c`, `drop_decide_to_minority`. Run `output/tests/.tmp/progress`.  
   Observed `minority: only s3's Decide dropped; decisions v1/v1/nil after 12 empty s1 timeouts`.

7. **Q7, Q8. One proposer can time out before its replies in every round, preventing learning even with full message delivery. Confirmed.**  
   `paxos.c`, `paxos_trigger_timer` lines 319–329, `paxos_start_propose` lines 243–244 and 261–269, and `handle_reply` lines 434–438.  
   Start s1. In each round, deliver its PrepareRequests to all three nodes. Fire s1’s timer again before delivering any of their replies, then deliver those replies. Each reply is now for the previous session. Repeat while the promises rise. After s1’s promise reaches the maximum, its wrapped ballots get refused, so the schedule can continue without learning.  
   Check `output/tests/progress.c`, `restart_before_replies`. Run `output/tests/.tmp/progress`.  
   Observed `fast retry: all requests and replies delivered for 12 sessions; 0 accepts and 0 learned`.

8. **Q7, Q8. With a responsive majority, the scheduler can always choose to wait after two prepare grants. Confirmed.**  
   `paxos.c`, `handle_reply` lines 463–476.  
   In each round, fire s1’s timer, drop its prepare to s3, and deliver the s1 and s2 prepares and replies. On the second grant pick successor 1, which remains in PROPOSE with an empty outbox. Retry when the pool is empty. Each round can do this until the maximum ballot, after which the wrapped prepares are refused and retries can continue.  
   Check `output/tests/progress.c`, `wait_on_optional_successor`. Run `output/tests/.tmp/progress`.  
   Observed `wait branch: 12 prepare quorums, 0 AcceptRequests, all s1/s2 traffic delivered`.

9. **Q7, Q8. Duplicate prepares can suppress a valid quorum even when the sole proposer waits for every reply. Confirmed.**  
   `paxos.c`, `handle_request` lines 348–356 and `handle_reply` lines 441–455.  
   In each s1 round, deliver its self prepare and reply once. Deliver each remote prepare twice. Each remote acceptor grants the first copy and refuses the second. For each peer, deliver the refusal ahead of the grant. The proposer marks both peers as having replied, then discards both grants. Fire the next timer only after delivering all replies. After ballot saturation the new requests are refused directly, so no round needs to learn.  
   Check `output/tests/progress.c`, `duplicate_prepare_refusals`. Run `output/tests/.tmp/progress`.  
   Observed `duplicate prepares: 24 remote grants arrived after refusals; 12 rounds, 0 accepts and 0 learned`.

10. **Q8. Competing proposers can preempt every accept phase and keep all nodes from learning. Confirmed.**  
    `paxos.c`, `paxos_start_propose` lines 243–244 and 261–269, `handle_request` lines 348–366, and `handle_reply` lines 434–438.  
    Fire s1 and s2 at the same ballot. Each gets its own grant. Alternate who reaches s3 first and gets its grant. Advance that proposer to ACCEPT, then fire both timers and deliver the next prepares before delivering the previous AcceptRequests. All three nodes reject those accepts because they have promised the next ballot. When the last positive ballot is followed by the wrapped ballot, the last old accepts can succeed, but their replies are already stale. Subsequent wrapped prepares are refused and no Decide is emitted.  
    Check `output/tests/progress.c`, `competing_proposers`. Run `output/tests/.tmp/progress`.  
    Output: `competition: 12 alternating accept phases, all 36 AcceptRequests rejected, 0 learned`.

11. **Q1, Q7, Q8. Counter increment is defined at the signed boundary, but a proposer stuck at a maximum promise cannot make progress. Confirmed at the seeded boundary.**  
    `paxos.c`, `next_int` lines 206–209, `paxos_start_propose` lines 243–244, and `handle_request` lines 348–356.  
    From initialization, one can raise s1’s promise one at a time by repeatedly firing its timer, dropping remote prepares, and delivering the self prepare and reply. Seed the result just before the maximum. Execute the maximum round the same way, then let only s1 time out and deliver all traffic. Its ballot remains INT64_MIN because its local promise stays at INT64_MAX. Every peer’s promise is nonnegative in this schedule, and all refuse it. The full run up to the seed was **not run**.  
    Check `output/tests/boundaries.c`, `ballot_wrap`. Run `output/tests/.tmp/boundaries`.  
    Output: `ballot boundary: MAX -> MIN without UBSan overflow; four MIN ballots got zero grants`.

12. **Q2a, Q2b, Q4, Q5a, Q5b. Reusing a session ID allows old replies to certify a different value and can lead to a second chosen value. Confirmed at the seeded boundary.**  
    `paxos.c`, `next_int` lines 206–209, `paxos_start_propose` lines 243–244 and 261–269, `handle_reply` lines 434–460 and 463–469, `advance_proposer` lines 409–418, and `handle_request` lines 358–370.  
    In s1’s session 1 at ballot 1, choose v1 with s2 and s3 and let s1 and s2 learn it. Retain one copy of each positive prepare and accept reply from s2 and s3 to s1. The prepare replies report no prior acceptance. Deliver the original round’s self messages once.

    Next, run groups of three v1 commands at s1, dropping remote prepares and delivering the three self prepare/reply pairs only after all three commands have started. Each group increases s1’s local promise by one and its session ID by three. The three self prepares use the same ballot, so only the first grants, and only the third reply matches the current session. After `(2^64 - 1) / 3` groups, session 0 is current and the local promise is `1 + (2^64 - 1) / 3`, within the signed range. The check executes the initial round and three groups, then seeds the resulting local promise, proposer ballot, and session ID. The full sequence of groups was **not run**.

    Submit v2 to s1. Its new session ID is 1. Deliver the stored prepare grants to move it to ACCEPT, then deliver the old accept grants before any current AcceptRequest. The result broadcasts Decide(v2) with zero v2 voters. Deliver it first to s1. Its learned value changes from v1 to v2 while s2 holds v1 and before v2 is chosen. Then deliver the current AcceptRequests to s2 and s3, which choose v2 at the higher ballot after v1 had already been chosen at ballot 1.  
    Check `output/tests/boundaries.c`, `session_alias`. Run `output/tests/.tmp/boundaries`.

    ```text
    session boundary: sampled 3 pump groups; seeded 3 fields for the remaining groups
    session boundary: stale replies caused Decide(v2) with 0 votes for v2
    session boundary: s1 changed v1 -> v2 before any v2 acceptance; s2 still held v1 at that step
    session boundary: later accepts chose both v1 and v2 at distinct ballots
    ```

## Other unusual behavior

- A learner receiving Decide also updates its acceptor value `v_a` while leaving `n_a` alone. The check delivered a certified Decide to s3 before its AcceptRequest and observed `v_a=v1` with `n_a=0`. A majority had already accepted v1. See `paxos.c`, `handle_request` lines 368–372.
- The equality and hash helpers disagree on reachable inputs. Two refusals of the same prepare with different `n_p` values compare equal and hash differently. A node that learns its already accepted value can also compare equal to its pre-learning snapshot while hashing differently. The scheduler in the brief has no hash-based lookup or deduplication rule, and the checks did not connect these helper results to a Q-property violation. See `paxos.c`, `paxos_message_equals` lines 511–516 and `paxos_server_equals` lines 543–567, and `hash.c`, `paxos_message_hash` lines 85–92 and `paxos_server_hash` lines 138–140 and 160–163.

Both checks are in `output/tests/metadata.c`. Run `output/tests/.tmp/metadata`.

```text
metadata: equal prepare refusals with n_p=1 and n_p=2 have different hashes
metadata: learning can change a server hash without changing equality
metadata: s3 learned v1 with v_a=v1 and n_a=0, before accepting
```
