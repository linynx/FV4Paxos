# Humans Specify, AI Generates, Tools Decide
## Verifying a Go-to-C translation of single-decree Paxos

An AI agent translated a Go implementation of single-decree Paxos to C. The team wrote a three-layer specification: the Go reference defines translation fidelity, protocol properties use independent history variables to track events such as acceptance and learning, and explicit bounds and assumptions define the scope of each claim. AI agents generated the checkers. Sanitizers, explicit-state search, CBMC, SPIN, and the Clang Static Analyzer decided the verification outcomes. The project also measures which faults each method can see by running a [20-variant fault-injection evaluation](verify/inject/README.md).

## Repository map

| Directory | Contents |
| --- | --- |
| [go_original/](go_original/) | Frozen Go reference and its tests |
| [c0/](c0/) | First C translation |
| [c1/](c1/) | Repaired C translation |
| [fuzzing/](fuzzing/) | Fuzzer, legal-event scheduler, and seed corpus |
| [tests/](tests/) | Replay, snapshot, and random-campaign harnesses |
| [results/](results/) | Part A logs and replayable input corpora |
| [docs/](docs/) | [Experiment design](docs/experiment-design.md) and [Part A handoff](docs/part-a.md) |
| [part_b/](part_b/README.md) | Part B Windows static-analysis probes, bounded checks, and recorded results |
| [verify/](verify/README.md) | Part C verification pipeline and evidence |
| [verify/equiv/](verify/equiv/RESULTS.md) | Go/C comparison of local transitions |
| [verify/monitor/](verify/monitor/RESULTS.md) | Independent protocol monitor and state search |
| [verify/cbmc/](verify/cbmc/RESULTS.md) | Handler contracts and bounded checks on C |
| [verify/spin/](verify/spin/RESULTS.md) | Baseline Promela model, conformance, safety, and liveness |
| [verify/ai_review/](verify/ai_review/output/REPORT.md) | Baseline blind review of the repaired translation |
| [verify/reference/](verify/reference/) | Replay and pilot harnesses |
| [verify/tools/](verify/tools/) | Time and memory cap wrapper and CBMC shim |
| [verify/regression/](verify/regression/README.md) | Portable lightweight regression entry point and offline evidence audit |
| [verify/inject/](verify/inject/README.md) | Variant sources, method drivers, verdicts, and agent briefs |

## Baseline verification

| Method | Recorded result |
| --- | --- |
| [Go/C local-transition comparison](verify/equiv/RESULTS.md) | 18,862 distinct transitions across ten scenarios, zero mismatches |
| [Independent Go monitor](verify/monitor/RESULTS.md) | No violation in ten scenarios, up to 6,127,873 states |
| [CBMC](verify/cbmc/RESULTS.md) | Five handler contracts passed. One step, two steps, and three steps split by first event passed. The single three-step formula hit the 8 GB cap. |
| [SPIN](verify/spin/RESULTS.md) | The basic scenario reproduced 883 states and 2,842 edges. Within the checked bounds, liveness required fair delivery, no premature timeout, and eventual advance at a majority. A livelock cycle was found and its handler prefix replayed in Go. |
| [Blind AI review](verify/ai_review/output/REPORT.md) | 15 hypotheses, nine confirmed and six refuted, with no safety violation found in the baseline review |

## Fault-injection results

| Item | Recorded result |
| --- | --- |
| [Full matrix](verify/inject/README.md#outcome-matrix) | Complete at 20 variants × 9 methods, with 170 recorded paper verdicts and ten SPIN cells classified by applicability |
| [Harness coverage](verify/inject/README.md#predictions-and-results) | The snapshot-aware replay detected the first translation’s use-after-free on the first input. Plain replay never called the snapshot API. |
| [Independent checks](verify/inject/README.md#predictions-and-results) | The monitor detected six shared Go/C faults and SPIN detected four. CBMC flagged 16 of 18 non-controls and produced one false positive on a successor-order control. |
| [Blind review and attribution](verify/inject/README.md#predictions-and-results) | Attributed tests detected 15 of 18 non-controls. Of 262 hypotheses, 42 were classified as attributable. |

## How to reproduce

For a fast consistency and regression check that preserves the recorded results:

```sh
python verify/tools/audit_results.py
python verify/regression/run.py --go go --cc clang
```

The [regression guide](verify/regression/README.md) explains coverage, optional
sanitizers, generated output, and the distinction between an evidence audit and
a new verification campaign. Part B was integrated from commit `2f64598` without
changing the frozen Go/C implementations or the archived Part C verdicts.

Part C was tested on macOS arm64 with Go **1.25.1**, Apple Clang **21.0.0** (`clang-2100.4.1.1`) with ASan and UBSan, CBMC **6.11.0**, SPIN **6.5.2**, and Python **3.15.2**. Part A uses PowerShell on Windows with its own toolchain versions and replay commands. [Part A handoff](docs/part-a.md)

Run from the root of a separate reproduction copy, since the drivers write to the recorded output directories. Run heavy work one job at a time through [the cap wrapper](verify/tools/run_capped.py). The drivers set the recorded per-run time and memory limits. [Limits and evidence](verify/README.md)

```sh
sh verify/equiv/run.sh
sh verify/equiv/run.sh large
sh verify/equiv/run.sh report
sh verify/monitor/run.sh large
bash verify/cbmc/run.sh
sh verify/spin/run.sh
bash verify/ai_review/output/build.sh
bash verify/ai_review/output/run_directed.sh
bash verify/ai_review/output/run_explorers.sh bfs
bash verify/ai_review/output/run_explorers.sh rand
bash verify/ai_review/output/run_mutants.sh
sh verify/inject/run_matrix.sh
```

The matrix script covers seven scripted columns. Follow the [M7 and M8 procedures](verify/inject/README.md#reproduce-the-evaluation) for SPIN variants and blind review. See the [glossary](verify/GLOSSARY.md) for scenario, assumption, and method names.
