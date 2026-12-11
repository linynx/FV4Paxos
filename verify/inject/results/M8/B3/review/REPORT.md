# Paxos core review

Twelve hypotheses were checked. Ten were **confirmed**, two were **refuted**, and zero were **not run**. The checks reproduced violations of Q2a, Q2b, Q4, and Q7 and exhibited a Q8 livelock schedule.

The tests construct fresh nodes and route only generated messages. The scheduler publishes only the selected successor's outbox. It records positive AcceptRequest handling by ballot, value, and distinct acceptor, so the choice checks use acceptance history even after a node accepts a later ballot. Each run checks a finite trace. For the liveness cases, the report also gives the rule that extends the tested trace.

## Build and execution

Run from the case directory. The commands below use the required compiler flags and include `input/paxos.h` through `-Iinput`.

```sh
ulimit -t 30
export TMPDIR="$PWD/output/tests"
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Iinput input/paxos.c input/hash.c output/tests/agreement.c -o output/tests/agreement
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Iinput input/paxos.c input/hash.c output/tests/certificates.c -o output/tests/certificates
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Iinput input/paxos.c input/hash.c output/tests/progress.c -o output/tests/progress
```

All final builds and test cases exited 0. The test runs produced no AddressSanitizer or UndefinedBehaviorSanitizer diagnostics. Successful builds took at most 0.17 seconds and reported a maximum RSS of at most 44,864 KB. Tests took at most 0.07 seconds and reported a maximum RSS of at most 18,640 KB. An initial `/usr/bin/time -l` wrapper exited with `sysctl kern.clockrate: Operation not permitted`. The successful measurements used zsh's `time`.

## Hypotheses

1. **Q2a · The first positive accepted ballot in reply order can cause two values to be chosen.**  
    Location is `handle_reply` at `paxos.c:449–454`. Once a positive `n_a` sets `n_a_max`, the check against zero prevents any later reply from replacing it. The selected value goes into AcceptRequest at `advance_proposer`, `paxos.c:405–409`.

    Start `s1` with `v1`, `s2` with `v2`, and `s3` idle. Fire `s1`'s timer for ballot 1 and deliver its prepares and replies through `s1,s2`. Deliver its AcceptRequest and reply only through `s1`, leaving a single acceptance of `(1,v1)`. Fire `s2`'s timer for ballot 2 and deliver both phases through `s2,s3`, choosing `v2`. Deliver `s2`'s self-directed DecideRequest. Fire `s2` again for ballot 3. Deliver prepares to `s1,s2`, then deliver `s1`'s reply reporting `(1,v1)` before `s2`'s reply reporting `(2,v2)`. Deliver ballot 3 AcceptRequests and replies through `s1,s2`. The test also repeats the schedule with the two ballot 3 replies reversed.

    **confirmed** · `./output/tests/agreement chosen`  
    `v2 chosen at ballot 2 and v1 at ballot 3; reversed replies choose v2 at ballot 3`

2. **Q2b · Different nodes can learn the conflicting chosen values.**  
    Location is `handle_reply` at `paxos.c:449–454` and `handle_request` at `paxos.c:364–368`.

    Run hypothesis 1 with `s1`'s reply first at ballot 3. After `s2` learns `v2` from its ballot 2 DecideRequest, deliver the ballot 3 DecideRequest for `v1` to `s1`. Leave the ballot 3 self-directed DecideRequest to `s2` pending at the observation point.

    **confirmed** · `./output/tests/agreement learned`  
    `s1 learned v1 while s2 still held v2; both learns were certified`

3. **Q4 · A later DecideRequest can overwrite a learned value.**  
    Location is `handle_request` at `paxos.c:364–368`, where line 365 assigns `agreed_value` unconditionally.

    Run hypothesis 1 with `s1`'s reply first at ballot 3. After `s2` learns `v2` at ballot 2, deliver its ballot 3 self-directed DecideRequest for `v1`.

    **confirmed** · `./output/tests/agreement stability`  
    `s2 changed agreed_value from v2 to v1 on its second DecideRequest`

4. **Q5a · A learner outside the accept quorum learns only after the value is chosen in this trace.**  
    Locations are `handle_reply` at `paxos.c:455–465`, `advance_proposer` at `paxos.c:410–414`, and `handle_request` at `paxos.c:364–368`.

    Fire `s1` with `v1` and deliver prepares and accepts through `s1,s2`, including their replies. Leave the PrepareRequest and AcceptRequest to `s3` pending. Check the history for `(1,v1)` and confirm `s3` is undecided. Deliver the DecideRequest to `s3` first and check its learned value.

    **confirmed** · `./output/tests/certificates learn`  
    `s3 learned v1 from DecideRequest after s1 and s2 accepted (1, v1)`

5. **Q5b · Duplicate replies and an older session's accept reply cannot create an uncertified broadcast in this trace.**  
    Locations are `handle_reply` at `paxos.c:430–456` and `paxos.c:459–465`, and `advance_proposer` at `paxos.c:405–414`.

    At ballot 1, deliver prepares to `s1,s2`. Deliver `s2`'s positive prepare reply twice before the self-reply. After entry to accept, deliver the AcceptRequest only to `s2` and deliver its positive reply twice, keeping a copy pending. Submit `v2` to `s1` to start ballot 2 and prepare through `s2,s1`, which adopts `v1`. Deliver the saved ballot 1 accept reply during ballot 2's accept phase. Deliver `s1`'s fresh acceptance and reply, check that no DecideRequest was emitted, then deliver `s2`'s fresh acceptance and reply. Check the majority for the exact ballot and value when the DecideRequests enter the pool.

    **confirmed** · `./output/tests/certificates broadcast`  
    `duplicates counted once; old-session ACK ignored; first Decide broadcast certified at (2, v1)`

6. **Q3 · An empty start followed by two application proposals produces only previously proposed, non-nil values in this trace.**  
    Locations are `paxos_start_propose` at `paxos.c:237–242` and `paxos.c:267–269`, `paxos_send_command` at `paxos.c:280–284`, `handle_reply` at `paxos.c:449–454`, and `handle_request` at `paxos.c:354–368`.

    Start all three nodes with nil and fire each timer. Submit `v2` to `s1` and complete ballot 1 through `s1,s2`, then deliver the remaining messages. Submit `v1` to `s2` and complete ballot 2 through `s1,s2` in the same way. Check each positive acceptance and each learn against the values proposed by that point.

    **confirmed** · `./output/tests/certificates validity`  
    `nil timers emitted nothing; both ballots accepted and learned previously proposed v2`

7. **Q6 · A state with an empty message pool and no initial proposals has no enabled event.**  
    Locations are `paxos_new_server` at `paxos.c:90–91`, `paxos_trigger_timer` at `paxos.c:308–326`, and the nil early return in `paxos_start_propose` at `paxos.c:239–242`.

    Start all nodes with nil and the pool empty. Fire each timer eight times in rotation. Check that every fire returns a successor despite leaving the pool empty. Enabled timer events suffice for Q6 in this state.

    **refuted** · `./output/tests/progress idle`  
    `empty pool and no proposals; all 24 timer events returned one successor`

8. **Q7 · One proposer can prevent progress by timing out between each prepare and its replies, even with delivery to every node.**  
    Locations are `paxos_trigger_timer` at `paxos.c:315–325`, `paxos_start_propose` at `paxos.c:243–244` and `paxos.c:260–269`, and `handle_reply` at `paxos.c:430–435`.

    Only `s1` has a value and fires its timer. For each round, deliver all three PrepareRequests, fire `s1` again, then deliver all three replies to the previous round. Repeat with the three newly queued requests. The test runs eight complete iterations. In an ongoing run each round's replies arrive one session late. Adjacent session IDs differ even across integer wrap, so the filter continues to discard all responses. Every generated message is delivered by the end of its corresponding iteration.

    **confirmed** · `./output/tests/progress retry`  
    `8 rounds delivered all 48 messages; each reply followed a retry and no value was learned`

9. **Q7 · Eventual delivery within a majority is insufficient for every node to learn.**  
    Locations are `broadcast` at `paxos.c:229–233` and `handle_request` at `paxos.c:364–368`.

    Fire only `s1`'s timer. In each round, deliver prepares, accepts, their replies, and decides involving `s1,s2`. Drop the three outbound requests destined for `s3`. The test repeats this for eight successful rounds with an empty pool after each. An ongoing run can retain the same partition and deliver all traffic between `s1` and `s2`, including after any ballot wrap. The premise permits dropping every DecideRequest to `s3`.

    **confirmed** · `./output/tests/progress majority`  
    `8 rounds delivered every s1/s2 message; s1 and s2 learned v1 and s3 stayed undecided`

10. **Q8 · Two proposers can keep preempting each other without any node learning.**  
    Locations are `paxos_start_propose` at `paxos.c:243–252` and `paxos.c:260–269`, `handle_request` at `paxos.c:344–362`, and `handle_reply` at `paxos.c:430–435` and `paxos.c:455–465`.

    Start `s1` and `s2` with different values. Prepare ballot 1 at all nodes for `s1`. Hold its AcceptRequests while `s2` fires and delivers ballot 2 prepares to all nodes. Deliver and collect the ballot 1 accepts and rejections, then deliver ballot 2 prepare replies. Alternate roles. All generated messages in each preempted round are delivered. At the finite ballot ceiling, the proposer with pending `INT64_MAX` accepts can fire its timer before any such replies are delivered. Deliver those accepts and their now-stale replies. All promises are then `INT64_MAX` and subsequent prepares use `INT64_MIN` via `next_int` at `paxos.c:206–209`. Both proposers can keep timing out and receiving rejections forever. The eight preemptions were run. The ceiling continuation follows from the code.

    **confirmed** · `./output/tests/progress competing`  
    `8 alternating preemptions rejected all 24 AcceptRequests; no node learned`

11. **Q1 · The surviving successor owns usable storage after either branch of a two-successor reply is discarded.**  
    Locations are `paxos_server_copy` at `paxos.c:95–113`, `paxos_server_free` and `paxos_successors_free` at `paxos.c:147–159`, and `handle_reply` at `paxos.c:459–471`.

    Fire `s1` with `v1` and deliver prepares to all nodes. At the second successful prepare reply, select the waiting successor and release the moving sibling and original state. Read the retained response bits and deliver the third reply. At the second accept reply, select the moving successor and release the waiting sibling and original state. Copy and hash the surviving state, duplicate a remote DecideRequest, then drain the pool. This checks ownership on the exercised paths with ASan and UBSan.

    **confirmed** · `./output/tests/certificates ownership`  
    `both fork choices survived freeing their sibling; copies and hashes completed`

12. **Q2a · Two fresh proposers using the same ballot can both obtain a prepare quorum.**  
    Locations are `paxos_start_propose` at `paxos.c:243–252` and `handle_request` at `paxos.c:344–352`.

    Fire `s1` and `s2` before delivering anything, so both pick ballot 1. Give each proposer its self-prepare first. Deliver `s1`'s prepare to `s3` before `s2`'s prepare, then deliver the cross-prepares and all replies. Each acceptor's first successful prepare raises its promise to ballot 1, so a second request for that ballot fails the strict comparison. Only one proposer in this fresh pair can obtain two promises.

    **refuted** · `./output/tests/agreement equal-ballot`  
    `both proposed ballot 1; s2 got one promise and only s1 entered accept`

## Unusual behavior without a separate property violation shown

- DecideRequest assigns `v_a` without updating `n_a` and sends no acknowledgement. In `./output/tests/certificates learn`, `s3` learned `v1` with `n_a == 0` and produced no reply. The certificate came from the acceptance history of `s1,s2`. See `handle_request` at `paxos.c:364–368`.
- A proposer can choose a waiting successor at a quorum and continue counting any outstanding reply. The ownership check exercised that branch. See `handle_reply` at `paxos.c:459–471`.
- Two negative PrepareResponses from the same sender and session can compare equal while hashing differently. Deliver a duplicated prepare after one promise and again after a higher promise, with no intervening acceptance at that acceptor. State equality can also ignore a newly learned value when the local accepted value already matches the decision. Both discrepancies were exercised with `./output/tests/certificates diagnostics`, which printed `equal prepare rejections had different hashes; a newly learned state compared equal but hashed differently`. The specified scheduler operates on pending messages and does not rely on these helpers. See `paxos_message_equals` at `paxos.c:507–512`, `paxos_server_equals` at `paxos.c:539–551`, and the hash fields at `hash.c:85–92` and `hash.c:134–140`.
