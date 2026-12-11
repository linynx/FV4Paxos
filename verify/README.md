# Part C verification

Part C uses the frozen Go reference, C translations, harnesses, and corpora from the [Part A handoff](../docs/part-a.md). R experiment IDs and Q property IDs refer to the [pinned v3 design](../docs/experiment-design.md). The [scenarios](SCENARIOS.md) define the explored executions, and the [glossary](GLOSSARY.md) maps paper names to repository IDs.

| Directory | Experiments and evidence |
| --- | --- |
| [equiv/](equiv/RESULTS.md) | R01, R02, R04, R06, R07, R10, R11. Go/C comparison of local transitions, including controls K4 and K5. |
| [monitor/](monitor/RESULTS.md) | R03, R04, R05–R08, R12. Independent history monitor, explicit-state search, and control K1. |
| [cbmc/](cbmc/RESULTS.md) | R20–R25. Handler contracts and bounded C runs. |
| [spin/](spin/RESULTS.md) | R50–R53. Baseline Go/Promela conformance, safety, liveness, and trail replay. |
| [ai_review/](ai_review/output/REPORT.md) | R40. Baseline blind review of the repaired translation. |
| [reference/](reference/) | Pilot sources and a [Go overlay replay example](reference/replay.sh). |
| [tools/](tools/) | [Cap wrapper](tools/run_capped.py) and [CBMC shim](tools/cbmc_capped). |
| [inject/](inject/README.md) | Preregistration, fault variants, the 20 × 9 matrix, and agent provenance. [Variant SPIN models](inject/spin/README.md) live here. |

## Reproduction rules

- Keep `go_original/`, `c0/`, `c1/`, `fuzzing/`, `tests/`, and top-level `results/` frozen. Variant source is under `verify/inject/faults/`. Go tests and variant sources are injected with `go test -overlay`.
- Run in a separate reproduction copy so generated output stays separate from the recorded evidence. Preserve incomplete and capped runs as such.
- Use `python3 verify/tools/run_capped.py --mem-gb NUM --time-s SEC -- COMMAND` for every heavy run, one at a time. The wrapper serializes runs in this checkout and monitors their process trees. The recorded limits vary by task.

| Workload | Recorded cap |
| --- | --- |
| Large equivalence and monitor searches, including M5 and M6 | 8 GB and 900 s per large search |
| CBMC bounded schedules | 8 GB and normally 600 s, with recorded exceptions in the capped command logs |
| CBMC handler contracts through the shim | 4 GB and 300 s per run |
| Baseline and injected SPIN | 6 GB and 600 s per verifier run |
| Injection replays M1, M1s, M2 | 8 GB and 600 s |
| Clang analyzer M3 | 300 s per side across four analyzer invocations, with a 1 GB process-group guard |

Use the commands in each method’s results document when reproducing a particular measurement. The [frozen injection predictions](inject/EXPECTATIONS.md) describe planned scope. The [scored results](inject/README.md) record corrections and final evidence.
