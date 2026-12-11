#!/bin/sh
# M4: CBMC handler contracts (verify/cbmc R21, R23a, R23b, R24, R24 with
# invariants, R25 start, R25 trigger; allocation may fail / cannot fail) plus
# R22 one step from the initial state, against one variant's paxos.c.
#
#   sh verify/inject/methods/M4.sh <ID>        (ID = BASE or a directory of verify/inject/faults)
#
# Writes verify/inject/results/M4/<ID>/verdict.json and the logs beside it,
# replacing only that directory.  Every cbmc process goes through
# verify/tools/run_capped.py, one at a time: 4 GB / 300 s per contract run,
# 8 GB / 600 s for R22.  Exit 0 whenever a verdict was written, 2 when the
# variant cannot be evaluated (no meta.json, missing source).
# Method description and calibration: verify/inject/methods/M4.md.
set -u
if [ $# -lt 1 ]; then
    echo "usage: sh verify/inject/methods/M4.sh <ID> [--no-probe]" >&2
    exit 2
fi
here=$(cd "$(dirname "$0")" && pwd) || exit 2
exec python3 "$here/m4/m4_driver.py" "$@"
