#!/bin/sh
set -eu
R=$(cd "$(dirname "$0")/../../../.." && pwd)
cd "$R"
C=verify/inject/spin/C2
export TMPDIR="$R/$C/tmp"
mkdir -p "$TMPDIR"
export PYTHONDONTWRITEBYTECODE=1
set -x
for s in S0 S1C S3 S3R; do
    rg -q '^RESULT: ALL CHECKS PASSED$' "$C/out/r50_${s}_dump.conf.txt"
done
safety() {
    sh "$C/tools/one.sh" "r51_${1}_all" "-D$1 -DHIST -DFAULT_C2" "-DSAFETY" -m10000
}
for s in S0 S1C S2A S3R; do
    safety "$s"
done
passed() {
    log="$C/out/r51_${1}_all.log"
    rg -q '^# exit status: 0$' "$log" &&
        rg -q '^run_capped: finished ' "$log" &&
        rg -q 'errors: 0$' "$log" &&
        ! rg -q 'max search depth too small|reached -DMEMLIM bound|out of memory' "$log"
}
if passed S0 && passed S1C && passed S2A && passed S3R; then
    for s in S1B S2C; do
        safety "$s"
    done
fi
python3 - "$C/tools" <<'PY'
import sys

sys.path.insert(0, sys.argv[1])
from live_matrix import verify

flags = "-DLIVE -DDUMP -DRETRIES=2 -DONLYQUIET -DPREM_A3 -DFAULT_C2"
name = "r52_r2_DQW"
verdict, info, deciding_run = verify(name, flags, fair=True)
print(name, verdict, info, deciding_run, flush=True)
if verdict == "FAILS":
    verdict, info, deciding_run = verify(name + "_exh", flags + " -DGOAL_EXH", fair=True)
    print(name + "_exh", verdict, info, deciding_run, flush=True)
PY
