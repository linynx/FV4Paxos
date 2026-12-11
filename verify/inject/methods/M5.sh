#!/bin/sh
# M5: exhaustive local-transition comparison over the ten scenarios
# (verify/equiv), for one fault-injection variant.
#
#   sh verify/inject/methods/M5.sh <ID>        (from the repository root)
#
# <ID> is BASE or a directory name under verify/inject/faults/. Writes
# verify/inject/results/M5/<ID>/verdict.json and its logs, replacing only that
# directory. Everything runs sequentially; every Go search of a variant that
# changes Go goes through verify/tools/run_capped.py (8 GB, 900 s). Details:
# verify/inject/methods/M5.md. Exit 0 when a verdict was written, 2 when the
# variant could not be evaluated (see results/M5/<ID>/error.log).
set -u
R=$(cd "$(dirname "$0")/../../.." && pwd)
exec python3 -I "$R/verify/inject/methods/m5/driver.py" "$@"
