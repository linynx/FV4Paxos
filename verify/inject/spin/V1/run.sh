#!/bin/sh
set -eu
cd "$(dirname "$0")/../../../.."
W=verify/inject/spin/V1
export TMPDIR="$PWD/$W/tmp"
mkdir -p "$TMPDIR"

complete_pan() {
    log="$W/out/$1.log"
    rg -q '^# exit status: 0$' "$log" &&
        rg -q '^run_capped: finished' "$log" &&
        rg -q 'errors: 0$' "$log" &&
        ! rg -q 'max search depth too small|reached -DMEMLIM bound|out of memory|Search not completed' "$log"
}

for s in S0 S1C S3; do
    DUMP=1 sh "$W/tools/one.sh" "r50_$s" "-D$s -DFAULT_V1 -DDUMP" "-DSAFETY -DPRINTF" -m10000
    complete_pan "r50_$s"
done

python3 -B "$W/tools/conformance.py" "$W/build/r50_S0/dump.txt" --go "$W/go/S0_go.txt" \
    --expect-states 883 --expect-edges 2842 --expect-depth 16 --expect-terminals 1 \
    --expect-two 144 --expect-local 211 --list-terminals > "$W/out/r50_S0.conf.txt"
python3 -B "$W/tools/conformance.py" "$W/build/r50_S1C/dump.txt" --go "$W/go/S1c_go.txt" \
    --expect-states 847 --expect-edges 2746 --expect-depth 16 --expect-terminals 1 \
    --expect-two 144 --expect-local 176 --root-equals-terminal-of "$W/build/r50_S0/dump.txt" \
    --list-terminals > "$W/out/r50_S1C.conf.txt"
python3 -B "$W/tools/conformance.py" "$W/build/r50_S3/dump.txt" --go "$W/go/S3_go.txt" \
    --expect-states 23 --expect-edges 33 --expect-depth 11 --expect-terminals 3 \
    --expect-two 4 --expect-local 19 --list-terminals > "$W/out/r50_S3.conf.txt"
rg '^RESULT:' "$W"/out/r50_*.conf.txt

first_four_pass=yes
for s in S0 S1C S2A S3R; do
    sh "$W/tools/one.sh" "r51_${s}_all" "-D$s -DFAULT_V1 -DHIST" "-DSAFETY" -m10000
    complete_pan "r51_${s}_all" || first_four_pass=no
done
if [ "$first_four_pass" = yes ]; then
    for s in S1B S2C; do
        sh "$W/tools/one.sh" "r51_${s}_all" "-D$s -DFAULT_V1 -DHIST" "-DSAFETY" -m10000
    done
fi

PYTHONPATH="$W/tools" python3 -B -c '
from live_matrix import verify

flags = "-DLIVE -DDUMP -DRETRIES=2 -DONLYQUIET -DPREM_A3 -DFAULT_V1"
verdict, stats, deciding_run = verify("r52_r2_DQW", flags, fair=True)
print("D+Q+W:", verdict, stats, deciding_run, flush=True)
if verdict == "FAILS":
    print("D+Q+W weaker goal:", verify("r52_r2_DQW_exh", flags + " -DGOAL_EXH", fair=True))
'
