# Fault-injection evaluation

The project measured how nine methods respond to 18 defects and two controls. The scripted matrix ran from December 10 to 11, 2026 UTC. The agent-produced columns have their own dated records. The [preregistered predictions](EXPECTATIONS.md#5-predictions) and [freeze record](PREREG.txt) are unchanged. R and Q identifiers refer to the [pinned experiment design](../../docs/experiment-design.md).

The 20 × 9 matrix is complete. It has 170 recorded paper verdicts and ten SPIN cells classified by applicability. The result tree also contains 21 baseline and calibration verdicts and four nested analyzer self-test verdicts, for 195 JSON files named `verdict.json`. The [run log](results/matrix_run.log) records the 147 baseline and paper cells in the seven scripted columns.

## Variants

Each ID links to its metadata, which points to the source, patch, and activation condition.

### Natural defect in the first translation

- [N1](faults/N1/meta.json) · A snapshot borrows a reply bitmap that can be freed while the snapshot is still in use.

### C-only translation faults

- [A1](faults/A1/meta.json) · Decide handling omits the assignment of the accepted value.
- [A2](faults/A2/meta.json) · A rejected Prepare reply omits the previously accepted ballot and value.
- [A3](faults/A3/meta.json) · A reply returns an extra waiting successor after the proposer should advance.
- [A4](faults/A4/meta.json) · Prepare is granted on an equal ballot.
- [T1](faults/T1/meta.json) · Copying a node shares the original reply bitmap.
- [T2](faults/T2/meta.json) · Addresses are compared by pointer instead of string contents.
- [T3](faults/T3/meta.json) · Incrementing the largest signed integer overflows.
- [T4](faults/T4/meta.json) · A retry keeps the old reply bitmap.

### Shared Go/C reference faults

- [B1](faults/B1/meta.json) · A duplicate Accept reply is counted twice.
- [B2](faults/B2/meta.json) · The proposer skips adoption of a previously accepted value.
- [B3](faults/B3/meta.json) · The proposer adopts the first accepted value it sees instead of the one at the highest ballot.
- [B4](faults/B4/meta.json) · The proposer counts Accept replies from a stale session.
- [C1](faults/C1/meta.json) · The quorum rule requires unanimity.
- [C2](faults/C2/meta.json) · A node that has learned a value stops retrying.
- [C3](faults/C3/meta.json) · A retry keeps the old reply bitmap in both implementations.
- [V1](faults/V1/meta.json) · A node with a nil initial value may start a proposal.
- [D1](faults/D1/meta.json) · Starting a new round clears the learned value.

### Controls

- [X1](faults/X1/meta.json) · The quorum expression is rewritten without changing its threshold.
- [X2](faults/X2/meta.json) · The C handler returns the same two successors in reverse order.
The off-matrix calibration records cover unmodified repaired C and Go (BASE), a one-vote quorum ([K1](faults/K1/meta.json)), a wrong reply field ([K4](faults/K4/meta.json)), and a dropped successor ([K5](faults/K5/meta.json)). The K1 run of M5 is incomplete. [M5 calibration](methods/M5.md#8-calibration-measured)

## Methods

| ID | Method | Read side | Recorded limits |
| --- | --- | --- | --- |
| M1 | [Fuzz replay](methods/M1.md) | C | 8 GB, 600 s |
| M1s | [Fuzz + snapshot API](methods/M1s.md) | C | 8 GB, 600 s |
| M2 | [Paired Go/C replay](methods/M2.md) | Go and C | 8 GB, 600 s |
| M3 | [Clang analyzer](methods/M3.md) | C | 300 s per side, with a 1 GB process-group guard |
| M4 | [CBMC contracts](methods/M4.md) | C | 4 GB, 300 s per handler contract. 8 GB, 600 s for R22. |
| M5 | [Local-transition comparison](methods/M5.md) | Go and C | 8 GB, 900 s per large search |
| M6 | [Monitor](methods/M6.md) | Go | 8 GB, 900 s per large search |
| M7 | [SPIN model](spin/README.md) | Go model | 6 GB, 600 s per verifier run |
| M8 | [Blind AI review with mechanical attribution](agents/README.md) | C | One review session, up to 15 hypotheses |

Small searches in M5 and M6 use their direct bounded path. The [cap wrapper](../tools/run_capped.py) serializes heavy runs. Exact subrun limits and flags appear in each method’s documentation and recorded commands.

### Go-only applicability

The monitor and SPIN observe Go. N1, A1–A4, T1–T4 and X2 change C only. M6 records N/A for these ten variants. M7 has no verdict file for them and their N/A classification follows the same read-side rule. [Frozen method definitions](EXPECTATIONS.md#3-methods-and-budgets)

## Outcome matrix

Each outcome links to the immutable raw verdict. The evidence link points to the method’s human-readable record or the applicability rule. The matrix was re-derived from all 170 paper verdicts. All 147 script-log rows match their verdicts. The display also matches all 180 cells in the handoff analysis after the interpretations below.

| Raw class | Meaning |
| --- | --- |
| DET | A scored detection with a replayed witness, sanitizer report, contract failure, new diagnostic, or observed progress loss |
| MISS-ACT | No finding despite a marker firing |
| MISS | No finding. For static or review methods there is no execution marker. M7 C2 and D1 record MISS with activation. |
| NOT-ACT | Completed executions did not hit the trigger |
| CLEAN | An unmodified baseline or control completed without a scored fault |
| N/A | The method observes neither changed code nor a changed model |
| INEXP | The fault is outside the method’s model abstraction |
| DNF | A run hit a limit. A cell can still detect a defect in a different completed subrun. |
| Error or unsupported | Tool or platform failure, distinct from a completed check. No final paper cell has this class. |

| Variant | M1 | M1s | M2 | M3 | M4 | M5 | M6 | M7 | M8 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| [N1](faults/N1/meta.json) | [NOT-ACT](results/M1/N1/verdict.json) · [evidence](results/M1/N1/per_input.csv) | [DET](results/M1s/N1/verdict.json) · [evidence](results/M1s/N1/per_input.csv) | [NOT-ACT](results/M2/N1/verdict.json) · [evidence](results/M2/N1/totals.json) | [MISS](results/M3/N1/verdict.json) · [evidence](results/M3/N1/summary.txt) | [MISS](results/M4/N1/verdict.json) · [evidence](results/M4/N1/runs.tsv) | [NOT-ACT](results/M5/N1/verdict.json) · [evidence](results/M5/N1/summary.txt) | [N/A](results/M6/N1/verdict.json) · [scope](#go-only-applicability) | [N/A](#go-only-applicability) | [MISS](results/M8/N1/verdict.json) · [evidence](results/M8/N1/attribution.md) |
| [A1](faults/A1/meta.json) | [MISS-ACT](results/M1/A1/verdict.json) · [evidence](results/M1/A1/per_input.csv) | [MISS-ACT](results/M1s/A1/verdict.json) · [evidence](results/M1s/A1/per_input.csv) | [DET](results/M2/A1/verdict.json) · [evidence](results/M2/A1/totals.json) | [MISS](results/M3/A1/verdict.json) · [evidence](results/M3/A1/summary.txt) | [DET](results/M4/A1/verdict.json) · [evidence](results/M4/A1/runs.tsv) | [DET](results/M5/A1/verdict.json) · [evidence](results/M5/A1/summary.txt) | [N/A](results/M6/A1/verdict.json) · [scope](#go-only-applicability) | [N/A](#go-only-applicability) | [MISS](results/M8/A1/verdict.json) · [evidence](results/M8/A1/attribution.md) |
| [A2](faults/A2/meta.json) | [MISS-ACT](results/M1/A2/verdict.json) · [evidence](results/M1/A2/per_input.csv) | [MISS-ACT](results/M1s/A2/verdict.json) · [evidence](results/M1s/A2/per_input.csv) | [DET](results/M2/A2/verdict.json) · [evidence](results/M2/A2/totals.json) | [MISS](results/M3/A2/verdict.json) · [evidence](results/M3/A2/summary.txt) | [DET](results/M4/A2/verdict.json) · [evidence](results/M4/A2/runs.tsv) | [DET](results/M5/A2/verdict.json) · [evidence](results/M5/A2/summary.txt) | [N/A](results/M6/A2/verdict.json) · [scope](#go-only-applicability) | [N/A](#go-only-applicability) | [MISS](results/M8/A2/verdict.json) · [evidence](results/M8/A2/attribution.md) |
| [A3](faults/A3/meta.json) | [MISS-ACT](results/M1/A3/verdict.json) · [evidence](results/M1/A3/per_input.csv) | [MISS-ACT](results/M1s/A3/verdict.json) · [evidence](results/M1s/A3/per_input.csv) | [DET](results/M2/A3/verdict.json) · [evidence](results/M2/A3/totals.json) | [MISS](results/M3/A3/verdict.json) · [evidence](results/M3/A3/summary.txt) | [DET](results/M4/A3/verdict.json) · [evidence](results/M4/A3/runs.tsv) | [DET](results/M5/A3/verdict.json) · [evidence](results/M5/A3/summary.txt) | [N/A](results/M6/A3/verdict.json) · [scope](#go-only-applicability) | [N/A](#go-only-applicability) | [DET](results/M8/A3/verdict.json) · [evidence](results/M8/A3/attribution.md) |
| [A4](faults/A4/meta.json) | [MISS-ACT](results/M1/A4/verdict.json) · [evidence](results/M1/A4/per_input.csv) | [MISS-ACT](results/M1s/A4/verdict.json) · [evidence](results/M1s/A4/per_input.csv) | [DET](results/M2/A4/verdict.json) · [evidence](results/M2/A4/totals.json) | [MISS](results/M3/A4/verdict.json) · [evidence](results/M3/A4/summary.txt) | [DET](results/M4/A4/verdict.json) · [evidence](results/M4/A4/runs.tsv) | [DET](results/M5/A4/verdict.json) · [evidence](results/M5/A4/summary.txt) | [N/A](results/M6/A4/verdict.json) · [scope](#go-only-applicability) | [N/A](#go-only-applicability) | [DET](results/M8/A4/verdict.json) · [evidence](results/M8/A4/attribution.md) |
| [T1](faults/T1/meta.json) | [DET](results/M1/T1/verdict.json) · [evidence](results/M1/T1/per_input.csv) | [DET](results/M1s/T1/verdict.json) · [evidence](results/M1s/T1/per_input.csv) | [DET](results/M2/T1/verdict.json) · [evidence](results/M2/T1/totals.json) | [DET](results/M3/T1/verdict.json) · [evidence](results/M3/T1/summary.txt) | [DET](results/M4/T1/verdict.json) · [evidence](results/M4/T1/runs.tsv) | [DET](results/M5/T1/verdict.json) · [evidence](results/M5/T1/summary.txt) | [N/A](results/M6/T1/verdict.json) · [scope](#go-only-applicability) | [N/A](#go-only-applicability) | [DET](results/M8/T1/verdict.json) · [evidence](results/M8/T1/attribution.md) |
| [T2](faults/T2/meta.json) | [NOT-ACT](results/M1/T2/verdict.json) · [evidence](results/M1/T2/per_input.csv) | [NOT-ACT](results/M1s/T2/verdict.json) · [evidence](results/M1s/T2/per_input.csv) | [NOT-ACT](results/M2/T2/verdict.json) · [evidence](results/M2/T2/totals.json) | [MISS](results/M3/T2/verdict.json) · [evidence](results/M3/T2/summary.txt) | [MISS](results/M4/T2/verdict.json) · [evidence](results/M4/T2/runs.tsv) | [DET](results/M5/T2/verdict.json) · [evidence](results/M5/T2/summary.txt) | [N/A](results/M6/T2/verdict.json) · [scope](#go-only-applicability) | [N/A](#go-only-applicability) | [DET](results/M8/T2/verdict.json) · [evidence](results/M8/T2/attribution.md) |
| [T3](faults/T3/meta.json) | [NOT-ACT](results/M1/T3/verdict.json) · [evidence](results/M1/T3/per_input.csv) | [NOT-ACT](results/M1s/T3/verdict.json) · [evidence](results/M1s/T3/per_input.csv) | [NOT-ACT](results/M2/T3/verdict.json) · [evidence](results/M2/T3/totals.json) | [MISS](results/M3/T3/verdict.json) · [evidence](results/M3/T3/summary.txt) | [DET](results/M4/T3/verdict.json) · [evidence](results/M4/T3/runs.tsv) | [NOT-ACT](results/M5/T3/verdict.json) · [evidence](results/M5/T3/summary.txt) | [N/A](results/M6/T3/verdict.json) · [scope](#go-only-applicability) | [N/A](#go-only-applicability) | [DET](results/M8/T3/verdict.json) · [evidence](results/M8/T3/attribution.md) |
| [T4](faults/T4/meta.json) | [Bookkeeping](results/M1/T4/verdict.json) · [evidence](results/M1/T4/per_input.csv) | [Bookkeeping](results/M1s/T4/verdict.json) · [evidence](results/M1s/T4/per_input.csv) | [DET](results/M2/T4/verdict.json) · [evidence](results/M2/T4/totals.json) | [MISS](results/M3/T4/verdict.json) · [evidence](results/M3/T4/summary.txt) | [DET](results/M4/T4/verdict.json) · [evidence](results/M4/T4/runs.tsv) | [DET](results/M5/T4/verdict.json) · [evidence](results/M5/T4/summary.txt) | [N/A](results/M6/T4/verdict.json) · [scope](#go-only-applicability) | [N/A](#go-only-applicability) | [DET](results/M8/T4/verdict.json) · [evidence](results/M8/T4/attribution.md) |
| [B1](faults/B1/meta.json) | [Bookkeeping](results/M1/B1/verdict.json) · [evidence](results/M1/B1/per_input.csv) | [Bookkeeping](results/M1s/B1/verdict.json) · [evidence](results/M1s/B1/per_input.csv) | [Bookkeeping](results/M2/B1/verdict.json) · [evidence](results/M2/B1/totals.json) | [MISS](results/M3/B1/verdict.json) · [evidence](results/M3/B1/summary.txt) | [DET](results/M4/B1/verdict.json) · [evidence](results/M4/B1/runs.tsv) | [Blind spot](results/M5/B1/verdict.json) · [evidence](results/M5/B1/summary.txt) | [DET](results/M6/B1/verdict.json) · [evidence](results/M6/B1/scenarios.json) | [INEXP](results/M7/B1/verdict.json) · [evidence](results/M7/B1/M7.md) | [DET](results/M8/B1/verdict.json) · [evidence](results/M8/B1/attribution.md) |
| [B2](faults/B2/meta.json) | [MISS-ACT](results/M1/B2/verdict.json) · [evidence](results/M1/B2/per_input.csv) | [MISS-ACT](results/M1s/B2/verdict.json) · [evidence](results/M1s/B2/per_input.csv) | [Blind spot](results/M2/B2/verdict.json) · [evidence](results/M2/B2/totals.json) | [MISS](results/M3/B2/verdict.json) · [evidence](results/M3/B2/summary.txt) | [DET](results/M4/B2/verdict.json) · [evidence](results/M4/B2/runs.tsv) | [Blind spot](results/M5/B2/verdict.json) · [evidence](results/M5/B2/summary.txt) | [DET](results/M6/B2/verdict.json) · [evidence](results/M6/B2/scenarios.json) | [DET](results/M7/B2/verdict.json) · [evidence](results/M7/B2/M7.md) | [DET](results/M8/B2/verdict.json) · [evidence](results/M8/B2/attribution.md) |
| [B3](faults/B3/meta.json) | [MISS-ACT](results/M1/B3/verdict.json) · [evidence](results/M1/B3/per_input.csv) | [MISS-ACT](results/M1s/B3/verdict.json) · [evidence](results/M1s/B3/per_input.csv) | [Blind spot](results/M2/B3/verdict.json) · [evidence](results/M2/B3/totals.json) | [MISS](results/M3/B3/verdict.json) · [evidence](results/M3/B3/summary.txt) | [DET](results/M4/B3/verdict.json) · [evidence](results/M4/B3/runs.tsv) | [NOT-ACT](results/M5/B3/verdict.json) · [evidence](results/M5/B3/summary.txt) | [NOT-ACT](results/M6/B3/verdict.json) · [evidence](results/M6/B3/scenarios.json) | [NOT-ACT](results/M7/B3/verdict.json) · [evidence](results/M7/B3/M7.md) | [DET](results/M8/B3/verdict.json) · [evidence](results/M8/B3/attribution.md) |
| [B4](faults/B4/meta.json) | [MISS-ACT](results/M1/B4/verdict.json) · [evidence](results/M1/B4/per_input.csv) | [MISS-ACT](results/M1s/B4/verdict.json) · [evidence](results/M1s/B4/per_input.csv) | [Blind spot](results/M2/B4/verdict.json) · [evidence](results/M2/B4/totals.json) | [MISS](results/M3/B4/verdict.json) · [evidence](results/M3/B4/summary.txt) | [DET](results/M4/B4/verdict.json) · [evidence](results/M4/B4/runs.tsv) | [Blind spot](results/M5/B4/verdict.json) · [evidence](results/M5/B4/summary.txt) | [DET](results/M6/B4/verdict.json) · [evidence](results/M6/B4/scenarios.json) | [DET](results/M7/B4/verdict.json) · [evidence](results/M7/B4/M7.md) | [DET](results/M8/B4/verdict.json) · [evidence](results/M8/B4/attribution.md) |
| [C1](faults/C1/meta.json) | [MISS-ACT](results/M1/C1/verdict.json) · [evidence](results/M1/C1/per_input.csv) | [MISS-ACT](results/M1s/C1/verdict.json) · [evidence](results/M1s/C1/per_input.csv) | [Blind spot](results/M2/C1/verdict.json) · [evidence](results/M2/C1/totals.json) | [MISS](results/M3/C1/verdict.json) · [evidence](results/M3/C1/summary.txt) | [DET](results/M4/C1/verdict.json) · [evidence](results/M4/C1/runs.tsv) | [Blind spot](results/M5/C1/verdict.json) · [evidence](results/M5/C1/summary.txt) | [DET](results/M6/C1/verdict.json) · [evidence](results/M6/C1/scenarios.json) | [DET](results/M7/C1/verdict.json) · [evidence](results/M7/C1/M7.md) | [DET](results/M8/C1/verdict.json) · [evidence](results/M8/C1/attribution.md) |
| [C2](faults/C2/meta.json) | [MISS-ACT](results/M1/C2/verdict.json) · [evidence](results/M1/C2/per_input.csv) | [MISS-ACT](results/M1s/C2/verdict.json) · [evidence](results/M1s/C2/per_input.csv) | [Blind spot](results/M2/C2/verdict.json) · [evidence](results/M2/C2/totals.json) | [MISS](results/M3/C2/verdict.json) · [evidence](results/M3/C2/summary.txt) | [DET](results/M4/C2/verdict.json) · [evidence](results/M4/C2/runs.tsv) | [Blind spot](results/M5/C2/verdict.json) · [evidence](results/M5/C2/summary.txt) | [MISS-ACT](results/M6/C2/verdict.json) · [evidence](results/M6/C2/scenarios.json) | [MISS](results/M7/C2/verdict.json) · [evidence](results/M7/C2/M7.md) | [DET](results/M8/C2/verdict.json) · [evidence](results/M8/C2/attribution.md) |
| [C3](faults/C3/meta.json) | [Bookkeeping](results/M1/C3/verdict.json) · [evidence](results/M1/C3/per_input.csv) | [Bookkeeping](results/M1s/C3/verdict.json) · [evidence](results/M1s/C3/per_input.csv) | [Bookkeeping](results/M2/C3/verdict.json) · [evidence](results/M2/C3/totals.json) | [MISS](results/M3/C3/verdict.json) · [evidence](results/M3/C3/summary.txt) | [DET](results/M4/C3/verdict.json) · [evidence](results/M4/C3/runs.tsv) | [Blind spot](results/M5/C3/verdict.json) · [evidence](results/M5/C3/summary.txt) | [DET](results/M6/C3/verdict.json) · [evidence](results/M6/C3/scenarios.json) | [DET](results/M7/C3/verdict.json) · [evidence](results/M7/C3/M7.md) | [DET](results/M8/C3/verdict.json) · [evidence](results/M8/C3/attribution.md) |
| [V1](faults/V1/meta.json) | [MISS-ACT](results/M1/V1/verdict.json) · [evidence](results/M1/V1/per_input.csv) | [MISS-ACT](results/M1s/V1/verdict.json) · [evidence](results/M1s/V1/per_input.csv) | [Blind spot](results/M2/V1/verdict.json) · [evidence](results/M2/V1/totals.json) | [MISS](results/M3/V1/verdict.json) · [evidence](results/M3/V1/summary.txt) | [DET](results/M4/V1/verdict.json) · [evidence](results/M4/V1/runs.tsv) | [NOT-ACT](results/M5/V1/verdict.json) · [evidence](results/M5/V1/summary.txt) | [NOT-ACT](results/M6/V1/verdict.json) · [evidence](results/M6/V1/scenarios.json) | [NOT-ACT](results/M7/V1/verdict.json) · [evidence](results/M7/V1/M7.md) | [DET](results/M8/V1/verdict.json) · [evidence](results/M8/V1/attribution.md) |
| [D1](faults/D1/meta.json) | [MISS-ACT](results/M1/D1/verdict.json) · [evidence](results/M1/D1/per_input.csv) | [MISS-ACT](results/M1s/D1/verdict.json) · [evidence](results/M1s/D1/per_input.csv) | [Blind spot](results/M2/D1/verdict.json) · [evidence](results/M2/D1/totals.json) | [MISS](results/M3/D1/verdict.json) · [evidence](results/M3/D1/summary.txt) | [DET](results/M4/D1/verdict.json) · [evidence](results/M4/D1/runs.tsv) | [Blind spot](results/M5/D1/verdict.json) · [evidence](results/M5/D1/summary.txt) | [DET](results/M6/D1/verdict.json) · [evidence](results/M6/D1/scenarios.json) | [MISS](results/M7/D1/verdict.json) · [evidence](results/M7/D1/M7.md) | [DET](results/M8/D1/verdict.json) · [evidence](results/M8/D1/attribution.md) |
| [X1](faults/X1/meta.json) | [Silent](results/M1/X1/verdict.json) · [evidence](results/M1/X1/per_input.csv) | [Silent](results/M1s/X1/verdict.json) · [evidence](results/M1s/X1/per_input.csv) | [Silent](results/M2/X1/verdict.json) · [evidence](results/M2/X1/totals.json) | [Silent](results/M3/X1/verdict.json) · [evidence](results/M3/X1/summary.txt) | [Silent](results/M4/X1/verdict.json) · [evidence](results/M4/X1/runs.tsv) | [Silent](results/M5/X1/verdict.json) · [evidence](results/M5/X1/summary.txt) | [Silent](results/M6/X1/verdict.json) · [evidence](results/M6/X1/scenarios.json) | [Silent](results/M7/X1/verdict.json) · [evidence](results/M7/X1/M7.md) | [Silent](results/M8/X1/verdict.json) · [evidence](results/M8/X1/attribution.md) |
| [X2](faults/X2/meta.json) | [Silent](results/M1/X2/verdict.json) · [evidence](results/M1/X2/per_input.csv) | [Silent](results/M1s/X2/verdict.json) · [evidence](results/M1s/X2/per_input.csv) | [Order only](results/M2/X2/verdict.json) · [evidence](results/M2/X2/totals.json) | [Silent](results/M3/X2/verdict.json) · [evidence](results/M3/X2/summary.txt) | [FP](results/M4/X2/verdict.json) · [evidence](results/M4/X2/runs.tsv) | [Silent](results/M5/X2/verdict.json) · [evidence](results/M5/X2/summary.txt) | [N/A](results/M6/X2/verdict.json) · [scope](#go-only-applicability) | [N/A](#go-only-applicability) | [Silent](results/M8/X2/verdict.json) · [evidence](results/M8/X2/attribution.md) |

### Reading the controls and exceptions

- **Silent** is the display label for unflagged controls. The JSON records MISS for M3/X1, M3/X2, M4/X1, M7/X1, M8/X1 and M8/X2. Other unflagged control cells record CLEAN.
- **Order only** for M2/X2 comes from raw DET. The first differing successor lists contain the same multiset. Subsequent indexed replay can then follow different branches. M5/X2 records CLEAN with 1,407 order-only differences and zero successor-set mismatches. [M2/X2](results/M2/X2/verdict.json) · [M5/X2](results/M5/X2/verdict.json)
- **FP** for M4/X2 comes from raw DET. The R24 contract assigns the advancing and waiting successors fixed positions. The scheduler explores both, so exchanging their positions preserves protocol behavior. The four failed contract runs are evidence of overspecification. [M4/X2 witness](results/M4/X2/counterexample.txt)
- **Bookkeeping** marks detection by the C harness’s independent reply-count/bitmap check. T4 triggers it in M1 and M1s. B1 and C3 trigger it in those methods and in M2, where the C trace ends after the harness rejects the state. The two languages were mutated together, so these are not Go/C semantic discrepancies. **Blind spot** marks activated shared faults for which paired replay or local transition comparison reported no difference. [B1 replay](results/M2/B1/verdict.json) · [C3 replay](results/M2/C3/verdict.json) · [T4 fuzz replay](results/M1/T4/verdict.json)
- The final M7 reports supersede the earlier pilots. B2 found a chosen-agreement violation and replayed all 24 events on faulty Go. D1 cleared a learned value, but the SPIN stability assertion checks only at Decide delivery. The independent monitor detected the loss. [B2](results/M7/B2/M7.md) · [D1 SPIN](results/M7/D1/M7.md) · [D1 monitor](results/M6/D1/verdict.json)
- C2’s timer branch was activated in the monitor and SPIN. The full drop-then-retry schedule did not occur within the checked bounds. M6/B2 detected the fault in late-rival even though its race subrun was DNF. [C2 monitor](results/M6/C2/verdict.json) · [C2 SPIN](results/M7/C2/M7.md) · [B2 monitor](results/M6/B2/verdict.json)
- M8 attribution for A4 and T1 was completed by Sonnet from partially completed Codex work. A4’s key guarded test was independently rerun and distinguished the variant from repaired C. T1 was not independently rerun. T1 H1–H3 have paired sanitizer/clean evidence. H4 and H5 exit 2 on repaired C because the script expects a message the correct duplicate filter never emits. The stored score of five includes those two narrower cases. [A4 attribution](results/M8/A4/attribution.md) · [T1 attribution](results/M8/T1/attribution.md)

## Predictions and results

| Question | Preregistered expectation | Answer from the recorded runs |
| --- | --- | --- |
| Q-gap · Why did ordinary fuzz replay miss N1? | Plain replay never reaches the snapshot read. Snapshot-aware replay should expose the fault. | Confirmed. M1 never activated it. M1s hit the heap-use-after-free on the first input. [N1 evidence](results/M1s/N1/first_crash_symbolized.txt) |
| Q-depth · What did exhaustive comparison find beyond sampled replay? | M2 and M5 should find A1–A4 and T4. M5 might additionally find T2. M4 should find T3. | Both replay and exhaustive comparison found A1–A4 and T4 across their respective inputs. T2 activated only in the local-transition evaluator, which rebuilds addresses, among the replay and comparison harnesses. M8 also found T2. M4 was the sole scripted check to find T3, and M8 confirmed it with a targeted UBSan test. [T2 comparison](results/M5/T2/verdict.json) · [T3 attribution](results/M8/T3/attribution.md) |
| Q-reference · What detects defects shared by the Go and C implementations? | The independent monitor should find B1, C1, D1 and likely B2, B4, C3. B3 and V1 need triggers outside the ten scenarios. | The monitor found all six predicted detections. SPIN found B2, B4, C1 and C3. B1 requires a duplicate the model cannot express. C2 activated without a distinguishing result. B3 and V1 never activated in the bounded checks. M4 found all nine reference faults against contracts frozen before injection. [Monitor evidence](methods/M6.md) · [SPIN evidence](spin/README.md) |
| Q-judge · Can blind review identify injected faults? | No prediction. Count only hypotheses that name the injected behavior and have a distinguishing test. | M8 detected 15 of 18 non-controls and flagged neither control. The verdicts count 42 attributable hypotheses out of 262 (16%). The other hypotheses reproduced baseline behavior, lacked tests, or had broken tests. N1, A1 and A2 were missed. Reviewer models varied across variants. [Agent provenance](agents/README.md) |

The differences from the predictions include the unexpected bookkeeping detections, the additional M8 confirmation of T3, and the raw M4/X2 flag. The wide M4 coverage reflects contracts derived from the original Go handlers before the faults were introduced. Shared errors already present in Go could also appear in its derived contracts. The handoff’s general statement that controls stayed quiet needs the M4/X2 exception.

## Reproduce the evaluation

Use a separate reproduction copy. Drivers write into the results tree. The recorded environment was macOS arm64 with Go 1.25.1, Apple Clang 21.0.0 with ASan/UBSan, CBMC 6.11.0, SPIN 6.5.2, and Python 3.15.2. Use the original limits above and run heavy work serially through the cap wrapper.

### Scripted cells

From the repository root, substitute the desired method and variant for the one-cell example.

```sh
sh verify/inject/methods/M2.sh A4
sh verify/inject/run_matrix.sh M3 M1 M1s M2 M4 M5 M6
```

Each method page describes which inputs, logs, and witnesses are archived and how to regenerate scratch output. The matrix script covers all seven scripted columns and BASE. Extra K controls are run individually.

### SPIN cells (M7)

Use the [per-variant replay index](spin/README.md) and the [agent briefs](agents/spin/). Generate the faulty Go exports with the variant overlay, check the activation marker, compare faulty Go and Promela for conformance, run the recorded R51/R52 flags, and replay any deciding trail on the faulty Go handlers. Go coverage builds may omit the overlaid handler. Where the result documents report this, build without `-cover` and verify the marker instead. For B1 reproduce the source-level expressibility argument. Apply the [read-side rule](#go-only-applicability) for the ten C-only cells.

### Blind review cells (M8)

Use the [agent provenance](agents/README.md) and [byte-verified staging recipe](agents/staging.md). Give a fresh agent only the four anonymous input files, then use a separate agent or mechanical rerun to compare each hypothesis’s tests on the anonymous source and frozen repaired C. Use the original cell’s test arguments, sanitizer settings, and paired output to classify results. Record any compiler, SDK, model, or orchestration differences. Repeat this process for each row to regenerate the entire matrix alongside the seven scripted columns and M7.
