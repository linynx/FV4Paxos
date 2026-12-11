#!/bin/sh
# Method M2 of the fault-injection evaluation (see verify/inject/methods/M2.md).
#   sh verify/inject/methods/M2.sh <ID>     (from the repository root)
# Writes verify/inject/results/M2/<ID>/verdict.json and its logs. Exit 0 when a
# verdict was produced, non-zero when the variant could not be evaluated.
set -u
[ $# -eq 1 ] || { echo "usage: sh verify/inject/methods/M2.sh <variant id>" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
exec python3 "$here/replay/m2.py" M2 "$1"
