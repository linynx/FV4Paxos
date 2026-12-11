# REPORT (case-35, single-decree Paxos, 3 nodes)

Reviewer: Claude Sonnet subagent (returned as text; saved by the coordinator, hypotheses and outcomes preserved).

Summary: no reachable violation of Q1-Q5, Q6 or Q7 found; Q8 (livelock) confirmed; three latent hazards reachable only through states the scheduler cannot produce (H1, H2, H3). No verifier used.

Tests in output/tests/: h.h (shared harness), fuzz.c (random-schedule checker of Q2a, Q2b, Q3, Q4, Q5a, Q5b, and Q1 via sanitizers), scen.c (scenarios H3-H11), ub.c (H1-H3; argument 1 = n_p overflow, 2 = decide overwrite, 3 = session_id overflow).
Build (from output/): clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -o <t> tests/<t>.c ../input/paxos.c ../input/hash.c

## Hypotheses

H1. Q1: signed overflow in next_int. Location paxos.c:209 (return number + 1), called from paxos_start_propose (243-244) on n_p and session_id and from handle_reply (447, 450). Scenario: n_p or session_id equal to INT64_MAX when the timer fires (forced through the public struct). Check: tests/ub.c cases 1 and 3 (./ub 1, ./ub 3). Outcome: CONFIRMED (latent): UBSan "paxos.c:209:19: runtime error: signed integer overflow: 9223372036854775807 + 1". A real schedule needs about 2^63 timer firings. The wrapping comment is wrong for C.

H2. Q4: DecideRequest overwrites agreed_value with no guard (paxos.c:365-366). Check ub.c case 2 (./ub 2): "agreed_value after Decide(v1) then Decide(v2): v2". Confirmed at handler level, unreachable by the scheduler.

H3. Q3/Q5: DecideRequest sets v_a without n_a or n_p (paxos.c:366). Refuted as a violation: 0 violations in 12,000 fuzz runs of 500 steps and 1,500 runs of 2,000 steps.

H4. Q2a/Q5b: the two successors after the first promise majority can carry different Accept values for the same n (paxos.c:459-471). Check scen.c t_two_accepts_same_n_different_values_in_sibling_branches: "advanced branch Accept value=v1 n=4", "later Accept value=v2 n=4". Successors differ, but one execution emits only one Accept for n=4; no violation.

H5. Q2a: proposal numbers have no node id (paxos.c:243); two proposers can use the same n. Check t_same_n_two_proposers: "s1 n=1 s2 n=1", "phases: s1=accept s2=propose". Refuted as a defect (strict > on promise).

H6. Q2a: one node fires its timer twice before its own propose is delivered, n repeats. Check t_same_n_same_node_two_sessions: "n=1,1 session=1,2". No violation (session ids separate replies, paxos.c:432).

H7. Q7/Q8: rejections do not teach the proposer the acceptors' n_p (paxos.c:449-457). Check t_stale_n_p_needs_many_timeouts: "s1 needed 51 timer firings; learned=3". Confirmed.

H8. Q8: livelock from two competing proposers. Check t_duel(60): learned=0, n_p=120,120,120 after 60 rounds. Confirmed.

H9. Q7: with one proposer and fair FIFO delivery, all nodes learn. Check t_single_proposer_live (first and last successor): learned=3 both. Refuted as a defect.

H10. Q6: deadlock freedom holds trivially (timer always enabled). With all initial values nil nothing happens (t_all_nil_no_progress: msgs=0 learned=0). paxos_send_command with nil silences a node (t_nil_cmd).

H11. Q4/Q2b: a decided node restarts a round (paxos.c:319-320). Check t_restart_after_decide_keeps_agreement: all keep v1. Refuted.

H12. Safety by random schedules (fuzz.c; random initial values, send_command, timers, duplicate, drop, both successors). ./fuzz 4000 500 {1,2,3}: violations=0 (decided_some 478/475/493); ./fuzz 1500 2000 7: violations=0. Refuted (sample, not proof). No ASan or UBSan errors apart from H1.

## Unusual behaviours that violate no listed property
- Proposer keeps the old-phase successor after the first majority; a later reply can trigger a second advance.
- Learning leaves n_a and n_p unchanged.
- Proposal numbers not unique across nodes.
- Timer restarts a round after a decision.
- Rejections ignore the acceptor's n_p.
- paxos_message_equals omits n_p for propose responses (paxos.c:508).
- paxos_server_equals returns PAXOS_PANIC when response arrays differ in length (paxos.c:556-558).
- paxos_start_propose mutates the proposer even when the address lookup reports PAXOS_PANIC (paxos.c:259); unreachable with valid me.
