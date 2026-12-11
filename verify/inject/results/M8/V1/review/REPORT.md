# REPORT (case-33, Paxos node review)

Reviewer: Claude Sonnet subagent (returned as text; saved verbatim by the coordinator).

Tests are in output/tests/. Shared harness common.h (scheduler stub with message pool, deliver, duplicate, drop, timer). Every test built with:
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -o T T.c ../../input/paxos.c ../../input/hash.c
Exit code 1 from t1, t2, t3, t6 means "problem demonstrated". All runs under 1 GB, seconds (t5 about 9 s).

## Hypotheses

1. Q3 (also Q2a, Q7): a node with no proposed value proposes nil, and nil can be accepted and chosen.
   Location: paxos_start_propose (paxos.c:266) sets proposer->value = proposer->initial_value, nil for a node without a value; advance_proposer (paxos.c:405-409) broadcasts AcceptRequest(n, nil) and later DecideRequest(nil); handle_request (paxos.c:354-358) accepts nil.
   Scenario: s3 (no value) times out, sends Propose(1); s3 and s2 promise; no acceptor has a value so the proposer value stays nil; s3 broadcasts Accept(1, nil); s3 and s2 accept; s3 sends Decide(nil). Later s1 (v1) retries with n=2, s2 and s3 report (n_a=1, v_a=nil), handle_reply (paxos.c:448-450) makes s1 adopt nil.
   Test: t1_nil_chosen.c. Outcome: CONFIRMED. Output: "s2 accepted n_a=1 v_a=nil ; s3 n_a=1 v_a=nil", "DecideRequest sent: yes, value=nil", "s1 proposer n=2 value after promises: nil (its own initial value is v1)", "CONFIRMED: nil accepted by majority and Decide(nil) broadcast".
   Randomized: ./t5_random 300 1 (s3 has no value) reported "Q3 chosen nil at n=1 step 8", violations=361642 (per-step re-detections, not distinct runs).

2. Q4: the DecideRequest handler overwrites agreed_value with no guard (paxos.c:362-363), also with nil.
   Test: t2_decide_overwrite.c. Outcome: confirmed at handler level (v1, then v2, then nil). No legal scheduler path found with two different Decide values; no Q4 violation in t5 mode 0.

3. Q7: a duplicated Propose request defeats a genuine promise (paxos.c:346 strict n > n_p; handle_reply paxos.c:440-445 keeps only the first response per sender). If s1 processes the ok=false reply to the duplicate first, the ok=true reply is dropped as a duplicate.
   Test: t3_dup_propose.c. Outcome: confirmed ("proposer success_count=0 response_count=1 (promise from s2 exists)"). Progress hazard, not proven non-termination.

4. Q8: dueling proposers livelock (n from own n_p only, rejected replies' n_p ignored, no back-off).
   Test: t6_duel.c (20 rounds). Outcome: confirmed ("after 20 duel rounds: nodes with accepted value=0, learned=0, n_p=40,40,40").

5. Q7/Q8: the timer is always enabled and restarts the proposer regardless of state (paxos.c:316-317). Not run.

6. Q2a, Q2b, Q3, Q4, Q5a, Q5b, Q1: randomized safety check with all nodes holding values.
   Test: t5_random.c (random scheduler with drops, duplicates, timers, send_command; tracks accepted (n, v), derives chosen values, checks agreement, validity, stability; ASan and UBSan). Outcome: refuted ("seeds=300 mode=0 violations=0 runs_with_learner=292"). Bounded random testing.

7. Q2a: same proposal number from different proposers or sessions. Majority intersection with strict > on Propose seems to prevent two values at the same n. Refuted only by random testing (t5 mode 0); no dedicated scenario.

## Unusual behaviours not shown to violate a property
- paxos_message_handler returns zero successors for DECIDE_RESPONSE and UNKNOWN messages.
- handle_reply offers advance or wait once a majority is reached; the waiting branch can advance later with a changed value; one broadcast per lineage, no safety issue found.
- Decide sets v_a without n_a (paxos.c:363); harmless for safety.
- paxos_message_equals omits n_p in PROPOSE_RESPONSE (paxos.c:505) while the hash includes it.
- Retry n is own n_p + 1; a lone proposer behind needs several retries.
- broadcast with peer_count == 0 calls realloc(..., 0) (paxos.c:225); edge case.
- handle_reply panics on an unknown sender (paxos.c:436); needs a forged message.
- No Q1 issues on exercised paths; no ASan or UBSan errors in t1 to t6.
- Q6: the timer is always enabled, so no deadlock exists.
