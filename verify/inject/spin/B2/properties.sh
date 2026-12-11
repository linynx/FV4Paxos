#!/bin/sh
set -eu
W=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$W/../../../.." && pwd)
cd "$R"
export TMPDIR="$W/build/tmp"
mkdir -p "$TMPDIR"

for s in S0 S1C S3 S2A S3R; do
    rg -q '^RESULT: ALL CHECKS PASSED$' "$W/out/r50_$s.conf.txt"
done

result() {
    log="$W/out/$1.log"
    if ! rg -q '^run_capped: finished ' "$log" ||
        rg -iq 'out of memory|reached physical memory|max search depth too small|VECTORSZ is too small' "$log"; then
        echo "$1: DNF or incomplete"
        return 2
    fi
    if rg -q '^State-vector .*errors: 0$' "$log"; then
        echo "$1: holds"
        return 0
    fi
    if rg -q '^State-vector .*errors: [1-9][0-9]*$' "$log"; then
        echo "$1: fails"
        return 1
    fi
    echo "$1: incomplete (no pan summary)"
    return 2
}

all_hold=1
for s in S0 S1C S2A S3R; do
    name="r51_$s"
    sh "$W/tools/one.sh" "$name" "-D$s -DFAULT_B2 -DHIST" "-DSAFETY" -m10000
    result "$name" || all_hold=0
done
if [ "$all_hold" -eq 1 ]; then
    for s in S1B S2C; do
        name="r51_$s"
        sh "$W/tools/one.sh" "$name" "-D$s -DFAULT_B2 -DHIST" "-DSAFETY" -m10000
        result "$name" || :
    done
fi

flags="-DFAULT_B2 -DLIVE -DDUMP -DRETRIES=2 -DONLYQUIET -DPREM_A3"
sh "$W/tools/one.sh" r52_r2_DQW "$flags" "" -a -f -m100000
rc=0
result r52_r2_DQW || rc=$?
if [ "$rc" -eq 1 ]; then
    sh "$W/tools/one.sh" r52_r2_DQW_exh "$flags -DGOAL_EXH" "" -a -f -m100000
    result r52_r2_DQW_exh || :
fi
