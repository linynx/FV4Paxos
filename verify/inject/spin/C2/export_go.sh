#!/bin/sh
set -eu
R=$(cd "$(dirname "$0")/../../../.." && pwd)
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
    go test -vet=off -c -overlay "$G/overlay.json" -o "$G/equiv.test" ./pkg/paxos
) > "$G/build.log" 2>&1
for s in S0 S1c S3 S3r; do
    EQUIV_SCENARIO="$s" EQUIV_MODE=full EQUIV_OUT="$G/${s}_go.txt" INJECT_TRACE_FILE="$G/$s.hit" \
        "$G/equiv.test" -test.run '^TestEquivScenario$' -test.v > "$G/$s.search.log" 2>&1
    rg '^EQUIV_SCN .*finished=true' "$G/$s.search.log"
done
test ! -e "$G/S0.hit"
test -s "$G/S1c.hit"
test ! -e "$G/S3.hit"
test -s "$G/S3r.hit"
go tool nm "$G/equiv.test" | rg 'injectHit|TriggerTimer' > "$G/binary_symbols.txt"
