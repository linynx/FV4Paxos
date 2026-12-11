# Glossary

## Scenarios

The paper names are used here with the repository IDs. Promela uses upper-case suffixes for scenario flags where supported. [Scenario definitions and bounds](SCENARIOS.md)

| Paper name | ID |
| --- | --- |
| basic | S0 |
| lossy | S1a |
| retry | S1b |
| decided | S1c |
| duel | S2a |
| late-rival | S2b |
| race | S2c |
| partition | S3 |
| partition-drop | S3d |
| partition-retry | S3r |

## Implementation versions

| Paper name | Repository name |
| --- | --- |
| Go reference | [go_original/](../go_original/) |
| first translation | [c0/](../c0/) (C0) |
| repaired translation | [c1/](../c1/) (C1) |

The fault variant **C1** requires unanimity. It is distinct from the repaired translation, also called **C1**.

## SPIN assumptions

| Paper name | Symbol | Model ID or flag |
| --- | --- | --- |
| Fair delivery | D | A1, weak process fairness via `pan -a -f` or explicit `PREM_A1` |
| Retry when quiet and unfinished while retries remain | T | A2, `PREM_A2` |
| Eventual advance at a majority | W | A3, `PREM_A3` |
| No premature timeout | Q | A4, `ONLYQUIET` |

Both D+Q+W and D+T+Q+W passed the checked liveness goal at the two retry bounds. A4 is encoded by `ONLYQUIET`. A1–A4 in the injection matrix are four independent C faults. [Liveness results](spin/RESULTS.md#5-r52-liveness-under-stated-assumptions-model-only)

## Methods

| ID | Method |
| --- | --- |
| M1 | Fuzz replay |
| M1s | Fuzz + snapshot API |
| M2 | Paired Go/C replay |
| M3 | Clang analyzer |
| M4 | CBMC contracts |
| M5 | Local-transition comparison |
| M6 | Monitor |
| M7 | SPIN model |
| M8 | Blind AI review with mechanical attribution |

## Fault variants and controls

| IDs | Names |
| --- | --- |
| [N1](inject/faults/N1/meta.json) | A snapshot borrows a reply bitmap that can be freed while the snapshot is still in use. |
| [A1](inject/faults/A1/meta.json) | Decide handling omits the assignment of the accepted value. |
| [A2](inject/faults/A2/meta.json) | A rejected Prepare reply omits the previously accepted ballot and value. |
| [A3](inject/faults/A3/meta.json) | A reply returns an extra waiting successor after the proposer should advance. |
| [A4](inject/faults/A4/meta.json) | Prepare is granted on an equal ballot. |
| [T1](inject/faults/T1/meta.json) | Copying a node shares the original reply bitmap. |
| [T2](inject/faults/T2/meta.json) | Addresses are compared by pointer instead of string contents. |
| [T3](inject/faults/T3/meta.json) | Incrementing the largest signed integer overflows. |
| [T4](inject/faults/T4/meta.json) | A retry keeps the old reply bitmap. |
| [B1](inject/faults/B1/meta.json) | A duplicate Accept reply is counted twice. |
| [B2](inject/faults/B2/meta.json) | The proposer skips adoption of a previously accepted value. |
| [B3](inject/faults/B3/meta.json) | The proposer adopts the first accepted value it sees instead of the one at the highest ballot. |
| [B4](inject/faults/B4/meta.json) | The proposer counts Accept replies from a stale session. |
| [C1](inject/faults/C1/meta.json) | The quorum rule requires unanimity. |
| [C2](inject/faults/C2/meta.json) | A node that has learned a value stops retrying. |
| [C3](inject/faults/C3/meta.json) | A retry keeps the old reply bitmap in both implementations. |
| [V1](inject/faults/V1/meta.json) | A node with a nil initial value may start a proposal. |
| [D1](inject/faults/D1/meta.json) | Starting a new round clears the learned value. |
| [X1](inject/faults/X1/meta.json) | The quorum expression is rewritten without changing its threshold. |
| [X2](inject/faults/X2/meta.json) | The C handler returns the same two successors in reverse order. |
| BASE | Unmodified implementation |
| K1 | One-vote quorum calibration |
| K4 | Wrong reply field calibration |
| K5 | Missing successor calibration |

See the [frozen expectations](inject/EXPECTATIONS.md), [scored matrix](inject/README.md#outcome-matrix), and [R/Q definitions](../docs/experiment-design.md).
