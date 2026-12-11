# M1s: M1 with the harness extended to the snapshot API

Design: `verify/inject/EXPECTATIONS.md` section 3 (M1s), question Q-gap.
Driver: `sh verify/inject/methods/M1s.sh <ID>` from the repository root. Code:
`M1s.sh`, `replay/m1.py` (shared with M1), `replay/common.py`,
`replay/replay_main.c`, `replay/snapshot_target.c`.

## What it does

The Part A fuzz harness never called the attribute snapshot API
(`paxos_server_attribute`), which is where the only natural defect, the C0
snapshot use-after-free (N1), lives. M1s keeps everything of M1 (same inputs,
same scheduler, same sanitizers, same replay main, same restart after a crash,
same outcome rules) and replaces the fuzz target by
`replay/snapshot_target.c`, which is `fuzzing/fuzz.c` (not edited) plus:

- before every step, for each of the three nodes of the schedule: remember the
  node's live reply-bitmap pointer, then take a snapshot with
  `paxos_server_attribute`;
- run the step exactly as `fuzz.c` does (abort on a non-`PAXOS_OK` step or a
  scheduler-consistency failure);
- after the step, for each snapshot: read every field of `PaxosServerAttribute`
  and `PaxosProposer` in declaration order, all `responses_count` reply bits,
  and the bytes of the borrowed peer and value strings, folding them into a
  volatile sink so the reads cannot be optimised away; then free the snapshot
  with `paxos_server_attribute_free`.

For N1 (`c_header_dir` = `c0`) the target is built with `-DSNAPSHOT_API_C0`
and uses C0's API: `PaxosServerAttribute paxos_server_attribute(const
PaxosServer *)` returns the snapshot by value and there is no free function.
The target includes `"paxos.h"` through `-I <c_header_dir>` before
`schedule.h`, so C0's declarations win the shared include guard.

Activation probe for N1 (no marker): before reading a snapshot, the target
checks whether the snapshot's reply bitmap is the node's live bitmap from
before the step and the step released it (the node now holds a different
bitmap). This compares pointer values only and never dereferences the released
bitmap. It is a harness-level observation of N1's activation condition ("a
snapshot read after its node was freed"); a C1-style snapshot owns a copy, so
the probe can never hold for C1-based variants. It was written before N1 was
run and was not tuned on it.

## Build and run

As M1, with `replay/snapshot_target.c` in place of `fuzzing/fuzz.c`:

```sh
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
      -DINJECT_TRACE [-DSNAPSHOT_API_C0] -I <c_header_dir> -I fuzzing \
      -c verify/inject/methods/replay/snapshot_target.c -o target.o
python3 verify/tools/run_capped.py --mem-gb 8 --time-s 600 -- \
    python3 verify/inject/methods/replay/m1.py --inner verify/inject/results/M1s/<ID>
```

Sanitizer options, restart rule, first-crash symbolized rerun (here on the M1s
binary itself, which also reports the step and the failed check), caps,
`wall_s` and `peak_mb` are as in `M1.md`.

## Outcome

As M1. Additionally, for N1 `activated` is true when the snapshot-lifetime
probe held on at least one input, and `activation_detail` gives on how many.
`notes` gives the number of snapshots taken (3 per step; 352,605 for the
117,535 steps of the 5,123 inputs when no input stops early).

## Files per run (`verify/inject/results/M1s/<ID>/`)

As M1; `per_input.csv` also has the snapshots taken and the probe count per
input.

## Calibration

CALIBRATION_PLACEHOLDER

## Retained evidence and reruns

The same evidence rule as M1 applies. The first translation’s snapshot witness is [first_crash_symbolized.txt](../results/M1s/N1/first_crash_symbolized.txt). Rerun `sh verify/inject/methods/M1s.sh ID` in a reproduction copy to recreate the raw replay log. [Final matrix](../README.md#outcome-matrix)
