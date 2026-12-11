#!/bin/sh
set -eu
R=$(cd "$(dirname "$0")/../../../../../.." && pwd)
cd "$R"
C=verify/inject/spin/C2
G="$R/$C/go"
export TMPDIR="$R/$C/tmp"
export GOCACHE="$G/cache"
export GOPROXY=off GOSUMDB=off
mkdir -p "$TMPDIR" "$G/cache" "$R/$C/out"
set -x
date -u '+%Y-%m-%dT%H:%M:%SZ'
git rev-parse HEAD
git branch --show-current
go version
spin -V
cc --version
python3 --version
uname -srm
shasum -a 256 verify/spin/paxos.pml "$C/paxos.pml" verify/inject/faults/C2/server.go
printf '{"Replace":{"%s/go_original/pkg/paxos/zz_equiv_s0_test.go":"%s/verify/equiv/equiv_s0_test.go","%s/go_original/pkg/paxos/zz_equiv_scen_test.go":"%s/verify/equiv/equiv_scen_test.go","%s/go_original/pkg/paxos/server.go":"%s/verify/inject/faults/C2/server.go"}}\n' \
    "$R" "$R" "$R" "$R" "$R" "$R" > "$G/overlay.json"
(
    cd "$R/go_original"
    go test -c -cover -coverpkg=./pkg/paxos -overlay "$G/overlay.json" -o "$G/equiv.test" ./pkg/paxos
) > "$G/build.log" 2>&1
for s in S0 S1c S3 S3r; do
    EQUIV_SCENARIO="$s" EQUIV_MODE=full EQUIV_OUT="$G/${s}_go.txt" INJECT_TRACE_FILE="$G/$s.hit" \
        "$G/equiv.test" -test.run '^TestEquivScenario$' -test.v > "$G/$s.search.log" 2>&1
    rg '^EQUIV_SCN .*finished=true' "$G/$s.search.log"
done
for s in S0 S1c S3 S3r; do
    model_s=$(printf '%s' "$s" | tr '[:lower:]' '[:upper:]')
    name="r50_${model_s}_dump"
    DUMP=1 sh "$C/tools/one.sh" "$name" "-D$model_s -DFAULT_C2 -DDUMP" "-DSAFETY -DPRINTF" -m10000
    rg -q '^run_capped: finished ' "$C/out/$name.log"
    rg -q '^# exit status: 0$' "$C/out/$name.log"
    rg -q 'errors: 0$' "$C/out/$name.log"
    if rg -q 'max search depth too small|reached -DMEMLIM bound|out of memory' "$C/out/$name.log"; then exit 1; fi
    summary=$(rg '^EQUIV_SCN ' "$G/$s.search.log")
    field() { printf '%s\n' "$summary" | sed -En "s/^.* $1=([^ ]+).*$/\1/p"; }
    states=$(field states)
    edges=$(field edges)
    depth=$(field max_depth)
    terminals=$(field terminal)
    local_count=$(field distinct_local)
    # Pan's count has an extra transition for storing the initial state.
    rg -q "^[[:space:]]*$states states, stored" "$C/out/$name.log"
    rg -q "^[[:space:]]*$((edges + 1)) transitions " "$C/out/$name.log"
    set --
    if [ "$s" = S1c ]; then
        set -- --root-equals-terminal-of "$C/build/r50_S0_dump/dump.txt"
    fi
    python3 "$C/tools/conformance.py" "$C/build/$name/dump.txt" --go "$G/${s}_go.txt" \
        --expect-states "$states" --expect-edges "$edges" --expect-depth "$depth" \
        --expect-terminals "$terminals" --expect-local "$local_count" --list-terminals "$@" > "$C/out/$name.conf.txt"
    cat "$C/out/$name.conf.txt"
done
