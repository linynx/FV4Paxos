#!/bin/sh
set -eu
cd "$(dirname "$0")/../../../.." 
. verify/inject/spin/B4-export/env.sh
mkdir -p "$B/build" "$B/tmp" "$B/out"
R="$PWD"
E="$R/verify/equiv"
printf '{"Replace":{"%s/go_original/pkg/paxos/zz_equiv_s0_test.go":"%s/equiv_s0_test.go","%s/go_original/pkg/paxos/zz_equiv_scen_test.go":"%s/equiv_scen_test.go","%s/go_original/pkg/paxos/server.go":"%s/verify/inject/faults/B4/server.go"}}\n' \
    "$R" "$E" "$R" "$E" "$R" "$R" > "$B/build/overlay_equiv.json"
(
    cd "$R/go_original"
    go test -c -overlay "$B/build/overlay_equiv.json" -o "$B/build/equiv.test" ./pkg/paxos
) > "$B/out/equiv_build.log" 2>&1 || { cat "$B/out/equiv_build.log"; exit 1; }
for s in S0 S1c S3 S3r; do
    INJECT_TRACE_FILE="$B/out/$s.go.hit" EQUIV_SCENARIO="$s" EQUIV_MODE=full EQUIV_OUT="$B/out/${s}_go.txt" \
        "$B/build/equiv.test" -test.run '^TestEquivScenario$' -test.count=1 -test.timeout=20m \
        > "$B/out/$s.search.log" 2>&1
    rg '^EQUIV_SCN' "$B/out/$s.search.log"
done
