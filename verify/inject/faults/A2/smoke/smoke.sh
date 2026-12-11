#!/bin/sh
# Smoke test for fault variant A2, adapted from verify/reference/replay.sh.
# usage: sh verify/inject/faults/A2/smoke/smoke.sh   (from any directory)
# Replays the six fixed scenarios of tests/scenarios.txt on the unchanged Go
# reference (A2 changes C only) and on the A2 C variant built with ASan, UBSan
# and -DINJECT_TRACE, and on unmodified c1 (BASE) for comparison.
# Traces and summary.txt go to verify/inject/faults/A2/smoke/out/; binaries to a temporary directory.
set -eu
D=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$D/../../../../.." && pwd)
O="$D/out"
FX="$R/tests/scenarios.txt"
B=$(mktemp -d)
trap 'rm -rf "$B"' EXIT
rm -rf "$O"
mkdir -p "$O/cases"
say() { echo "$*"; echo "$*" >> "$O/summary.txt"; }
say "A2 smoke $(date -u +%Y-%m-%dT%H:%M:%SZ) head=$(git -C "$R" rev-parse --short HEAD 2>/dev/null || echo unknown) $(go version | cut -d' ' -f3) $(clang --version | head -1)"

printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$O/overlay.json"
( cd "$R/go_original" && PAXOS_TRACE_FIXTURE="$FX" go test -overlay "$O/overlay.json" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$O/go.raw" 2>&1 || echo "go test exit=$?"
grep '^PAXOS_TRACE' "$O/go.raw" > "$O/all.go.trace" || true

SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
clang -std=c11 -Wall -Wextra -Werror -pedantic -g $SAN -DINJECT_TRACE -I"$R/c1" \
    "$D/../paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" "$D/inject_count.c" -o "$B/trace_a2"
clang -std=c11 -Wall -Wextra -Werror -pedantic -g $SAN -I"$R/c1" \
    "$R/c1/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$B/trace_base"

run_c() {
    tag=$1; bin=$2; fixture=$3; out=$4
    set +e
    ASAN_OPTIONS=abort_on_error=0:halt_on_error=1 INJECT_TRACE_FILE="$out.hits" \
        "$bin" "$fixture" > "$out.raw" 2> "$out.err"
    rc=$?
    set -e
    grep '^PAXOS_TRACE' "$out.raw" > "$out.trace" || true
    if grep -q 'AddressSanitizer\|runtime error\|UndefinedBehaviorSanitizer' "$out.err"; then san=REPORT; else san=clean; fi
    hits=$(cat "$out.hits" 2>/dev/null || echo none)
    echo "$tag exit=$rc sanitizer=$san hits=$hits"
}

say "$(run_c "A2 all" "$B/trace_a2" "$FX" "$O/all.a2")"
say "$(run_c "BASE all" "$B/trace_base" "$FX" "$O/all.base")"

cmp_line() {
    a=$1; b=$2
    if cmp -s "$a" "$b"; then echo IDENTICAL; else echo "DIFFER first_diff_line=$(cmp "$a" "$b" 2>&1 | sed -n 's/.*line \([0-9]*\).*/\1/p')"; fi
}
say "all: go_lines=$(wc -l < "$O/all.go.trace" | tr -d ' ') a2_lines=$(wc -l < "$O/all.a2.trace" | tr -d ' ') go_vs_a2=$(cmp_line "$O/all.go.trace" "$O/all.a2.trace") go_vs_base=$(cmp_line "$O/all.go.trace" "$O/all.base.trace")"

awk -v dir="$O/cases" '/^init /{f=dir "/" $2 ".txt"} f!="" && !/^#/ && NF>0 {print > f}' "$FX"
split_trace() {
    awk -v dir="$O/cases" -v suffix="$2" '/^PAXOS_TRACE CASE /{f=dir "/" $3 "." suffix} f!="" {print > f}' "$1"
}
split_trace "$O/all.go.trace" go.trace
split_trace "$O/all.a2.trace" a2.trace
for c in $(awk '/^init /{print $2}' "$FX"); do
    run_c "A2 $c" "$B/trace_a2" "$O/cases/$c.txt" "$O/cases/$c.solo" > "$O/cases/$c.status"
    touch "$O/cases/$c.go.trace" "$O/cases/$c.a2.trace"
    cmp -s "$O/cases/$c.go.trace" "$O/cases/$c.a2.trace" || diff "$O/cases/$c.go.trace" "$O/cases/$c.a2.trace" > "$O/cases/$c.diff" || true
    say "case $c: $(cat "$O/cases/$c.status" | cut -d' ' -f3-) go_vs_a2=$(cmp_line "$O/cases/$c.go.trace" "$O/cases/$c.a2.trace")"
done
