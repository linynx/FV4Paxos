#!/bin/sh
set -eu
D=$(cd "$(dirname "$0")" && pwd)
export TMPDIR="$D/tmp"
mkdir -p "$TMPDIR"
export SPINOPT=-o2
unset DUMP STREAM REUSE_FROM

# Fail before launching any pan if the wrapper cannot sample processes.
python3 -c 'import subprocess; subprocess.run(["ps", "-axo", "pgid=,rss="], stdout=subprocess.DEVNULL, check=True)'

for scenario in S0 S1C S3; do
    DUMP=1 sh "$D/tools/one.sh" "r50_${scenario}_dump" "-D${scenario} -DFAULT_D1 -DDUMP" "-DSAFETY -DPRINTF" -m10000
    panlog="$D/out/r50_${scenario}_dump.log"
    rg -q '^run_capped: finished' "$panlog"
    rg -q 'errors: 0$' "$panlog"
    if rg -qi 'max search depth too small|out of memory|Search not completed|reached -DMEMLIM' "$panlog"; then exit 1; fi
done

for scenario in S0 S1c S3; do
    spin_case=$(printf '%s' "$scenario" | tr '[:lower:]' '[:upper:]')
    stats=$(rg '^EQUIV_SCN name=.* finished=true' "$D/out/faulty_go/${scenario}.log")
    states=$(printf '%s\n' "$stats" | sed -E 's/.* states=([0-9]+) .*/\1/')
    edges=$(printf '%s\n' "$stats" | sed -E 's/.* edges=([0-9]+) .*/\1/')
    depth=$(printf '%s\n' "$stats" | sed -E 's/.* max_depth=([0-9]+) .*/\1/')
    terminals=$(printf '%s\n' "$stats" | sed -E 's/.* terminal=([0-9]+) .*/\1/')
    local_count=$(rg -c '^REC ' "$D/out/faulty_go/${scenario}_go.txt")
    set -- --expect-states "$states" --expect-edges "$edges" --expect-depth "$depth" --expect-terminals "$terminals" --expect-local "$local_count" --list-terminals
    if [ "$scenario" = S0 ]; then set -- "$@" --expect-two 144; fi
    if [ "$scenario" = S1c ]; then set -- "$@" --root-equals-terminal-of "$D/build/r50_S0_dump/dump.txt"; fi
    python3 "$D/tools/conformance.py" "$D/build/r50_${spin_case}_dump/dump.txt" --go "$D/out/faulty_go/${scenario}_go.txt" "$@" > "$D/out/r50_${spin_case}.conf.txt"
    cat "$D/out/r50_${spin_case}.conf.txt"
done
rg -m 1 '^X\|.*\|T\|' "$D/build/r50_S1C_dump/dump.txt" > "$D/out/s1c-first-timer.txt"

passed=1
for scenario in S0 S1C S2A S3R; do
    sh "$D/tools/one.sh" "r51_${scenario}_all" "-D${scenario} -DFAULT_D1 -DHIST" "-DSAFETY" -m10000
    panlog="$D/out/r51_${scenario}_all.log"
    if ! rg -q '^run_capped: finished' "$panlog" ||
       ! rg -q 'errors: 0$' "$panlog" ||
       rg -qi 'max search depth too small|out of memory|Search not completed|reached -DMEMLIM' "$panlog"; then
        passed=0
    fi
done
if [ "$passed" -eq 1 ]; then
    for scenario in S1B S2C; do
        sh "$D/tools/one.sh" "r51_${scenario}_all" "-D${scenario} -DFAULT_D1 -DHIST" "-DSAFETY" -m10000
    done
fi

live='-DLIVE -DFAULT_D1 -DDUMP -DRETRIES=2 -DONLYQUIET -DPREM_A3'
sh "$D/tools/one.sh" r52_r2_DQW "$live" "" -a -f -m100000
if rg -q '^run_capped: finished' "$D/out/r52_r2_DQW.log" &&
   rg -q 'acceptance cycle' "$D/out/r52_r2_DQW.log" &&
   test -s "$D/out/r52_r2_DQW.trail"; then
    sh "$D/tools/one.sh" r52_r2_DQW_exh "$live -DGOAL_EXH" "" -a -f -m100000
fi
