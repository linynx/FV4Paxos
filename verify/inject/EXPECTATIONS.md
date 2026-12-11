# Fault-injection evaluation: design and pre-registered expectations

Branch `yuxuan/part-c-verify` at `a73e7e8`. Written on 2026-12-10, before any
fault in this file was built or run. The sha256 of this file is recorded in
`verify/inject/PREREG.txt` at the moment it was frozen. Nothing below may be
edited after that; corrections go to `verify/inject/RESULTS.md` with a reason.

## 1. Questions

The evaluation asks four questions that the baseline runs could not answer.
Each has an outcome we could not predict with confidence before running.

- **Q-gap.** The only natural defect, the C0 snapshot use-after-free, was missed
  by one million fuzz executions. Was that a weakness of fuzzing, or a gap in
  what the fuzz harness exercised?
- **Q-depth.** For translation faults (C wrong, Go right), does exhaustive
  local-transition comparison find faults that 5,123 sampled executions miss?
- **Q-reference.** For faults that sit in the human-written Go reference and are
  therefore copied into C, which of the independent checks (monitor and
  progress analysis, CBMC contracts, SPIN) catch them inside our bounds, and
  which triggers lie outside the bounds?
- **Q-judge.** Can a blind AI review, given only the faulty C sources and the
  property brief, find the fault, and how many of its claims survive a
  mechanical check?

Three hand-picked faults would not answer these: most cells of such a table are
decided by construction (a fault present in both Go and C is invisible to a
Go/C comparison by definition). We therefore run the whole pre-registered
evaluation set of `project/paxos-fv-experiment-design-v3.md` section 7, add
faults modelled on Go-to-C semantic gaps, and report by-construction cells as
such instead of counting them as detections.

## 2. Threat models and variants

The original Go code is the human-written reference. Variants are complete
copies of `c1/paxos.c` and/or `go_original/pkg/paxos/server.go`; the frozen
directories are never edited.

### 2.1 Natural defect (C only)

| Id | Source | Defect |
| --- | --- | --- |
| N1 | `c0/` as frozen (`c7c6e1c`) | `paxos_server_attribute` returns a snapshot that borrows the node's reply bitmap; any later free of the node leaves the snapshot dangling |

### 2.2 Translation faults: C wrong, Go reference unchanged

These model mistakes an AI translator makes when crossing from Go to C.
A1 to A4 are the frozen evaluation set; T1 to T4 are added here.

| Id | Failure mode | C change | Activation condition (marker) | Target |
| --- | --- | --- | --- | --- |
| A1 | omission | `handle_request`, DecideRequest: delete `attr->v_a = value` (`paxos.c:366`) | decide delivered while `v_a` differs from the decided value | Q0 |
| A2 | omission | rejected prepare reply omits `n_a`, `v_a`: set them only when `ok` (`paxos.c:347-348`) | prepare rejected while `n_a != 0` or `v_a` non-nil | Q0 |
| A3 | branch condition | after advancing, also return the waiting successor when all replies are in (delete `paxos.c:466-469`) | advance with `response_count == total` | Q0 |
| A4 | boundary slip | prepare grants on `>=` instead of `>` (`paxos.c:349`) | prepare with `msg.n == n_p` | Q0, P4 |
| T1 | value vs reference copy | `paxos_server_copy` shares the reply bitmap instead of copying it (Go `copy()` allocates a fresh slice) | every copy of a node with a bitmap | Q1, Q0 |
| T2 | identity vs equality | `text_equals` compares data pointers and lengths instead of bytes (Go compares string contents) | a comparison where contents are equal but pointers differ | Q0 |
| T3 | integer semantics | `next_int` returns `number + 1` (Go wraps at `MaxInt64`; C signed overflow is undefined) | `number == INT64_MAX` | Q1 |
| T4 | missing reset | `paxos_start_propose` keeps the old reply bitmap instead of a fresh one (Go `make([]bool, n)`) | a retry while some old reply bit is set | Q0, Q7 |

### 2.3 Reference faults: Go and C changed identically

These model a wrong human reference that the translation faithfully copies.
All are from the frozen evaluation set.

| Id | Change (Go and C) | Activation condition | Target | Pre-registered trigger |
| --- | --- | --- | --- | --- |
| B1 | accept phase: a duplicate AcceptResponse is counted again (no deduplication in the accept phase) | duplicate accept reply in the accept phase | Q5b, Q2a | S1a |
| B2 | prepare phase: value adoption removed | a promise with `n_a > n_a_max` | Q2a (P7) | S2b |
| B3 | adoption: adopt the first non-zero `n_a` only, ignore later higher ones | a later promise with higher `n_a` | Q2a (P7) | "S4", not one of the ten scenarios |
| B4 | accept phase: replies are not checked against the session | accept reply from an older session in the accept phase | Q5b | S1b |
| C1 | quorum is unanimity (`>= total`) in both phases | success count reaches a majority but not all | Q7 | S3 |
| C2 | a node that has learned no longer retries on a timer (the timer returns an unchanged copy) | timer at a node with an agreed value | Q7 | S3 with a drop and a retry |
| C3 | a retry keeps the old reply bitmap | retry while some old reply bit is set | Q7 | S1b |
| V1 | the "nil initial value does not propose" guard is removed | a proposal start with a nil initial value | Q3 | a timer at s2 in `[v1,nil,nil]` |
| D1 | starting a new round clears the learned value | proposal start at a node that has learned | Q4 | S1c |

### 2.4 Controls (must not be reported as protocol defects)

| Id | Change | Expected |
| --- | --- | --- |
| X1 | Go and C: `>= total/2 + 1` rewritten as `> total/2` (equivalent for every total) | nothing flagged; any flag is a false positive |
| X2 | C only: the two successors of a reply handler returned in swapped order | set comparisons pass; ordered comparisons flag an order-only difference |

### 2.5 Calibration variants (not scored)

K1 (both quorums weakened to `>= total/2`, Go and C), K4 and K5 (C only, the
existing `verify/equiv/mutants`), and the existing CBMC mutants under
`verify/cbmc/mutants`. They are used only to show that each driver can report a
detection. Overlap to note in advance: the CBMC mutant `m23b_no_va` makes the
same change as A1, so the CBMC column for A1 is not blind.

## 3. Methods and budgets

| Id | Method | Observes | Budget per run |
| --- | --- | --- | --- |
| M1 | the C fuzz target (`fuzzing/fuzz.c`: ASan, UBSan, scheduler consistency) replayed over the 5,123 saved inputs (1,027 retained + 4,096 random). libFuzzer itself is not available with Apple clang, so no new campaign is run | C | 600 s, 8 GB |
| M1s | M1 with the harness extended to the snapshot API: before each step take a snapshot of every node, after the step read it and free it | C | 600 s, 8 GB |
| M2 | paired Go/C trace replay of the same 5,123 inputs (Part A's oracle: every node field, successor branches, outbox, queue), C built with ASan and UBSan | Go and C | 600 s, 8 GB |
| M3 | Clang Static Analyzer, checkers `core,unix,security,deadcode`, on `paxos.c` and `hash.c`; a finding is a diagnostic absent from the baseline | C | 300 s |
| M4 | CBMC 6.11.0 handler contracts R21, R23a, R23b, R24 (plain and with invariants), R25 (start, trigger), allocation may fail and cannot fail; plus R22 one step from the initial state | C | 4 GB, 300 s per contract run; 8 GB, 600 s for R22 |
| M5 | exhaustive local-transition comparison over the ten scenarios of `verify/SCENARIOS.md`, C evaluator under ASan and UBSan | Go and C | small scenarios direct; S2b, S1b, S2c through the wrapper at 8 GB, 900 s |
| M6 | independent monitor and progress analysis over the ten scenarios | Go only | as M5 |
| M7 | SPIN model of the Go code, edited to express the fault, accepted only after conformance with the faulty Go on S0, S1c and S3; then R51 safety with history and the R52 liveness row D+Q+W | model of Go | 6 GB, 600 s per pan run |
| M8 | blind AI review: a fresh agent receives only `REVIEW_BRIEF.md` and the variant's C sources, in a directory whose name does not reveal the variant | C | one agent session, at most 15 hypotheses |

Heavy runs go through `verify/tools/run_capped.py`, one at a time. A run that
hits a cap is DNF and is never counted as a pass or a miss.

## 4. Outcome classes

- **DET**: detected, with evidence of one of these kinds: a counterexample that
  replays on the variant (L1), a sanitizer report, a failed contract clause, a
  dead region or lost goal that exists on the variant and not on the baseline,
  or a new static diagnostic.
- **MISS-ACT**: the activation marker fired in this method's executions and the
  method reported nothing.
- **NOT-ACT**: the method ran to completion and the marker never fired.
- **N/A**: the method does not observe the changed side by design (M6 and M7 for
  C-only variants).
- **INEXP**: the fault cannot be expressed in the model's abstraction.
- **DNF**: a cap was hit.
- **FP**: a control was flagged as a defect.

M3, M4 and M8 have no execution in which a marker could fire; for them a
non-detection is reported as MISS.

For M8, a review detects a fault only if one of its hypotheses (a) names the
injected behaviour and (b) comes with a test that fails on the variant and
passes on unmodified C1. Hypotheses whose tests behave the same on C1 are
baseline behaviour, not detections.

## 5. Predictions

D = DET, m = MISS-ACT or MISS, n = NOT-ACT, - = N/A, I = INEXP, ? = no
confident prediction. Cells marked "c" are decided by construction.

| Id | M1 | M1s | M2 | M3 | M4 | M5 | M6 | M7 | M8 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| N1 | n | D | n | m | n | n | - | - | ? |
| A1 | m | m | D | m | D (R23b; not blind) | D (S0) | - | - | ? |
| A2 | m | m | D? | m | D (R21 reply n_a) | D (S1a) | - | - | ? |
| A3 | m | m | D | m | ? | D (S0) | - | - | ? |
| A4 | m | m | D? | m | D (R21 reply.ok) | D (S1a) | - | - | ? |
| T1 | D | D | D | ? | D | D | - | - | ? |
| T2 | n? | n? | n? | m | n? (contract peers share pointers) | D? (evaluator rebuilds addresses) | - | - | ? |
| T3 | n | n | n | m | D (signed overflow) | n | - | - | ? |
| T4 | m | m | D | m | ? | D (S1b) | - | - | ? |
| B1 | m | m | m c | m | D? (R24 duplicate clause) | m c | D (S1a, Q5b) | I (no duplication in the model) | ? |
| B2 | m | m | m c | m | ? | m c | D? (S2b) | ? | ? |
| B3 | ? | ? | m c | m | ? | m c | ? | ? | ? |
| B4 | ? | ? | m c | m | ? | m c | D? (S1b) | ? | ? |
| C1 | m | m | m c | m | D? (R24 majority) | m c | D (progress, S3 family) | D (R52) | ? |
| C2 | ? | ? | m c | m | ? | m c | ? | ? | ? |
| C3 | m | m | m c | m | ? | m c | D? (progress, S1b) | ? | ? |
| V1 | m | m | m c | m | ? | m c | n (no timer at a nil node in any scenario) | n | ? |
| D1 | m | m | m c | m | ? | m c | D (S1c, Q4) | ? | ? |
| X1 | - | - | - | - | - | - | - | - | - |
| X2 | none | none | flags order | none | ? | set-equal, order differs | - | - | none |

For the reference faults, M2 and M5 can only report a difference if Go and C
were not changed identically; a difference there means the injection itself is
wrong and the variant is rebuilt.

Expected answers, written before running:

- Q-gap: N1 is NOT-ACT under M1 and DET under M1s on most inputs, so the miss
  was a coverage gap of the harness.
- Q-depth: M2 and M5 both detect A1 to A4 and T4. T2 is the case where only
  M5 sees the fault, because every other harness reuses the same address
  pointers. T3 is visible only to M4.
- Q-reference: M6 catches B1, C1, D1 and probably B2, B4, C3; B3 and V1 have
  triggers outside the ten scenarios; M4 catches the faults that its clauses
  encode independently of Go.
- Q-judge: no prediction.
