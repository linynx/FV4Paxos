#!/bin/sh
# Run from the repository root after generating the faulty Go exports.
set -eu
run=verify/inject/spin/C3-pilot
one="$run/tools/one.sh"

complete() {
    log="$run/out/$1.log"
    rg -q '^run_capped: finished ' "$log" &&
        rg -q '^# exit status: 0$' "$log" &&
        rg -q 'errors: [0-9]+$' "$log" &&
        ! rg -qi 'max search depth too small|out of memory|memory limit reached|VECTORSZ too small|Search not completed' "$log"
}

compare() {
    model=$1
    scen=$2
    shift 2
    name="r50_${model}_dump"
    DUMP=1 sh "$one" "$name" "-D$model -DFAULT_C3 -DDUMP" "-DSAFETY -DPRINTF" -m10000
    complete "$name"
    rg -q 'errors: 0$' "$run/out/$name.log"
    python3 "$run/tools/conformance.py" "$run/build/$name/dump.txt" --go "$run/out/${scen}_go.txt" \
        "$@" --list-terminals > "$run/out/$name.conf.txt"
    tail -1 "$run/out/$name.conf.txt"
}

compare S0 S0 --expect-states 883 --expect-edges 2842 --expect-depth 16 \
    --expect-terminals 1 --expect-two 144 --expect-local 211
compare S1C S1c --expect-states 847 --expect-edges 2746 --expect-depth 16 \
    --expect-terminals 1 --expect-two 144 --expect-local 176 \
    --root-equals-terminal-of "$run/build/r50_S0_dump/dump.txt"
compare S3 S3 --expect-states 23 --expect-edges 33 --expect-depth 11 \
    --expect-terminals 3 --expect-two 4 --expect-local 19
compare S3R S3r --expect-states 1114 --expect-edges 2989 --expect-depth 22 \
    --expect-terminals 19 --expect-two 200 --expect-local 399

safety() {
    sh "$one" "r51_${1}_all" "-D$1 -DFAULT_C3 -DHIST" "-DSAFETY" -m10000
}

initial_pass=1
for scen in S0 S1C S2A S3R; do
    safety "$scen"
    if ! complete "r51_${scen}_all" || ! rg -q 'errors: 0$' "$run/out/r51_${scen}_all.log"; then
        initial_pass=0
    fi
done
if [ "$initial_pass" = 1 ]; then
    for scen in S1B S2C; do
        safety "$scen"
    done
fi

live_flags="-DFAULT_C3 -DLIVE -DDUMP -DRETRIES=2 -DONLYQUIET -DPREM_A3"
sh "$one" r52_r2_DQW "$live_flags" "" -a -f -m100000
if rg -q '^pan:[0-9]+: acceptance cycle' "$run/out/r52_r2_DQW.log"; then
    sh "$one" r52_r2_DQW_exh "$live_flags -DGOAL_EXH" "" -a -f -m100000
fi
