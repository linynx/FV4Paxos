#!/bin/sh
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/out"
for scenario in S0 S1C S3; do
	grep -qx 'RESULT: ALL CHECKS PASSED' "$OUT/r50_$scenario.conf.txt"
done

run_safety() {
	name=r51_${1}_all
	sh "$HERE/tools/one.sh" "$name" "-D$1 -DFAULT_B3 -DHIST" "-DSAFETY" -m10000
	log="$OUT/$name.log"
	grep -q '^run_capped: finished ' "$log" &&
		grep -q '^# exit status: 0$' "$log" &&
		grep -Eq 'depth reached [0-9]+, errors: 0$' "$log" &&
		! grep -Eq 'max search depth too small|out of memory|Search not completed' "$log"
}

safety_pass=1
for scenario in S0 S1C S2A S3R; do
	run_safety "$scenario" || safety_pass=0
done
if [ "$safety_pass" = 1 ]; then
	for scenario in S1B S2C; do
		run_safety "$scenario" || safety_pass=0
	done
fi

PYTHONDONTWRITEBYTECODE=1 PYTHONPATH="$HERE/tools" python3 -c '
from live_matrix import classify, verify

name = "r52_r2_DQW"
flags = "-DLIVE -DDUMP -DRETRIES=2 -DONLYQUIET -DPREM_A3 -DFAULT_B3"
verdict, info, deciding_run = verify(name, flags, fair=True)
print(name, verdict, deciding_run, info, flush=True)
if verdict == "FAILS":
    print(classify(deciding_run, flags), flush=True)
    print(verify(name + "_exh", flags + " -DGOAL_EXH", fair=True), flush=True)
'
