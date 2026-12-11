#!/bin/sh
set -eu
W=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$W/../../../.." && pwd)
cd "$R"
rel=verify/inject/spin/B2
mkdir -p "$W/build/tmp" "$W/build/gocache" "$W/out"
export TMPDIR="$W/build/tmp" GOCACHE="$W/build/gocache"
printf '{"Replace":{"%s/go_original/pkg/paxos/zz_equiv_s0_test.go":"%s/verify/equiv/equiv_s0_test.go","%s/go_original/pkg/paxos/zz_equiv_scen_test.go":"%s/verify/equiv/equiv_scen_test.go","%s/go_original/pkg/paxos/server.go":"%s/verify/inject/faults/B2/server.go"}}\n' \
    "$R" "$R" "$R" "$R" "$R" "$R" > "$W/build/overlay_equiv.json"
( cd "$R/go_original" && go test -c -overlay "$W/build/overlay_equiv.json" \
    -o "$W/build/equiv.test" ./pkg/paxos ) > "$W/out/go_build.log" 2>&1
go tool nm "$W/build/equiv.test" > "$W/out/go_symbols.txt"
rg -q 'coms4113/hw5/pkg/paxos\.injectHit$' "$W/out/go_symbols.txt"
for s in S0 S1c S3 S2a S3r; do
    rm -f "$W/out/$s.inject"
    EQUIV_SCENARIO="$s" EQUIV_MODE=full EQUIV_OUT="$W/out/${s}_go.txt" INJECT_TRACE_FILE="$W/out/$s.inject" \
        "$W/build/equiv.test" -test.run '^TestEquivScenario$' -test.count=1 -test.timeout=20m \
        > "$W/out/${s}_search.log" 2>&1
    rg '^EQUIV_SCN .*finished=true' "$W/out/${s}_search.log"
done

for s in S0 S1c S3 S2a S3r; do
    macro=$(printf '%s' "$s" | tr '[:lower:]' '[:upper:]')
    name="r50_${macro}"
    log="$W/out/$name.log"
    go_log="$W/out/${s}_search.log"
    go_export="$rel/out/${s}_go.txt"
    states=$(sed -n 's/^EQUIV_SCN .* states=\([0-9]*\) .*/\1/p' "$go_log")
    edges=$(sed -n 's/^EQUIV_SCN .* edges=\([0-9]*\) .*/\1/p' "$go_log")
    local_count=$(sed -n 's/^EQUIV_SCN .* distinct_local=\([0-9]*\) .*/\1/p' "$go_log")
    depth=$(sed -n 's/^EQUIV_SCN .* max_depth=\([0-9]*\) .*/\1/p' "$go_log")
    terms=$(sed -n 's/^EQUIV_SCN .* terminal=\([0-9]*\) .*/\1/p' "$go_log")
    two=$(sed -n 's/^EQUIV_SCN .* two_successor_handler_events=\([0-9]*\) .*/\1/p' "$go_log")
    if [ "$s" = S2a ]; then
        STREAM="--go $go_export --iv1 v2 --expect-edges $edges --expect-local $local_count" \
            sh "$W/tools/one.sh" "$name" "-D$macro -DFAULT_B2" "-DSAFETY -DPRINTF" -m10000
    else
        DUMP=1 sh "$W/tools/one.sh" "$name" "-D$macro -DFAULT_B2 -DDUMP" "-DSAFETY -DPRINTF" -m10000
        set --
        if [ "$s" = S1c ]; then
            set -- --root-equals-terminal-of "$W/build/r50_S0/dump.txt"
        fi
        python3 "$W/tools/conformance.py" "$W/build/$name/dump.txt" --go "$go_export" \
            --expect-states "$states" --expect-edges "$edges" --expect-depth "$depth" \
            --expect-terminals "$terms" --expect-two "$two" --expect-local "$local_count" "$@" \
            > "$W/out/$name.conf.txt"
    fi
    rg '^run_capped: finished ' "$log"
    rg '^State-vector .*errors: 0$' "$log"
    awk -v n="$states" '$2=="states," && $3=="stored" && $1==n {ok=1} END {exit !ok}' "$log"
    awk -v n="$((edges + 1))" '$2=="transitions" && $1==n {ok=1} END {exit !ok}' "$log"
    if rg -iq 'out of memory|max search depth too small|search (was )?not completed|VECTORSZ is too small' "$log"; then
        exit 1
    fi
    rg '^RESULT: ALL CHECKS PASSED$' "$W/out/$name.conf.txt"
done
