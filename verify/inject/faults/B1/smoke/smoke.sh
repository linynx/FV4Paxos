#!/bin/sh
# Smoke test for fault variant B1, adapted from verify/reference/replay.sh.
# usage: sh verify/inject/faults/B1/smoke/smoke.sh   (from any directory)
# Replays the six fixed scenarios of tests/scenarios.txt, all together and one
# case at a time, on:
#   B1 Go  = go_original with server.go replaced by B1/server.go (overlay)
#   B1 C   = B1/paxos.c built with ASan, UBSan and -DINJECT_TRACE
#   BASE   = unmodified go_original and c1, for comparison
# Go activation: INJECT_TRACE_FILE exists after the run. C activation: the
# hit count written by inject_count.c. Light runs only (well under 1 GB).
# Traces and summary.txt go to B1/smoke/out/; binaries to a temporary directory.
set -eu
D=$(cd "$(dirname "$0")" && pwd)
V=$(cd "$D/.." && pwd)
R=$(cd "$V/../../../.." && pwd)
O="$D/out"
FX="$R/tests/scenarios.txt"
B=$(mktemp -d)
trap 'rm -rf "$B"' EXIT
rm -rf "$O"
mkdir -p "$O/cases"
say() { echo "$*"; echo "$*" >> "$O/summary.txt"; }
say "B1 smoke $(date -u +%Y-%m-%dT%H:%M:%SZ) head=$(git -C "$R" rev-parse --short HEAD 2>/dev/null || echo unknown) $(go version | cut -d' ' -f3) $(clang --version | head -1)"

printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go","%s/go_original/pkg/paxos/server.go":"%s/server.go"}}' "$R" "$R" "$R" "$V" > "$O/overlay_b1.json"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$O/overlay_base.json"

run_go() {
    tag=$1; overlay=$2; fixture=$3; out=$4
    rm -f "$out.hit"
    set +e
    ( cd "$R/go_original" && INJECT_TRACE_FILE="$out.hit" PAXOS_TRACE_FIXTURE="$fixture" \
        go test -overlay "$overlay" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$out.raw" 2>&1
    rc=$?
    set -e
    grep '^PAXOS_TRACE' "$out.raw" > "$out.trace" || true
    if [ -f "$out.hit" ]; then hit=yes; else hit=no; fi
    echo "$tag go_exit=$rc go_hit=$hit"
}

SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
clang -std=c11 -Wall -Wextra -Werror -pedantic -g $SAN -DINJECT_TRACE -I"$R/c1" \
    "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" "$D/inject_count.c" -o "$B/trace_b1"
clang -std=c11 -Wall -Wextra -Werror -pedantic -g $SAN -I"$R/c1" \
    "$R/c1/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$B/trace_base"

run_c() {
    tag=$1; bin=$2; fixture=$3; out=$4
    rm -f "$out.hits"
    set +e
    ASAN_OPTIONS=abort_on_error=0:halt_on_error=1 INJECT_TRACE_FILE="$out.hits" \
        "$bin" "$fixture" > "$out.raw" 2> "$out.err"
    rc=$?
    set -e
    grep '^PAXOS_TRACE' "$out.raw" > "$out.trace" || true
    if grep -q 'AddressSanitizer\|runtime error\|UndefinedBehaviorSanitizer\|LeakSanitizer' "$out.err"; then san=REPORT; else san=clean; fi
    hits=$(cat "$out.hits" 2>/dev/null || echo none)
    echo "$tag c_exit=$rc sanitizer=$san c_hits=$hits"
}

cmp_line() {
    a=$1; b=$2
    if cmp -s "$a" "$b"; then echo IDENTICAL; else echo "DIFFER first_diff_line=$(cmp "$a" "$b" 2>&1 | sed -n 's/.*line \([0-9]*\).*/\1/p')"; fi
}

say "$(run_go "B1 all" "$O/overlay_b1.json" "$FX" "$O/all.b1go")"
say "$(run_go "BASE all" "$O/overlay_base.json" "$FX" "$O/all.basego")"
say "$(run_c "B1 all" "$B/trace_b1" "$FX" "$O/all.b1c")"
say "$(run_c "BASE all" "$B/trace_base" "$FX" "$O/all.basec")"
say "all: b1go_lines=$(wc -l < "$O/all.b1go.trace" | tr -d ' ') b1c_lines=$(wc -l < "$O/all.b1c.trace" | tr -d ' ') b1go_vs_b1c=$(cmp_line "$O/all.b1go.trace" "$O/all.b1c.trace") b1go_vs_basego=$(cmp_line "$O/all.b1go.trace" "$O/all.basego.trace") b1c_vs_basec=$(cmp_line "$O/all.b1c.trace" "$O/all.basec.trace") basego_vs_basec=$(cmp_line "$O/all.basego.trace" "$O/all.basec.trace")"

awk -v dir="$O/cases" '/^init /{f=dir "/" $2 ".txt"} f!="" && !/^#/ && NF>0 {print > f}' "$FX"
for c in $(awk '/^init /{print $2}' "$FX"); do
    g=$(run_go "" "$O/overlay_b1.json" "$O/cases/$c.txt" "$O/cases/$c.b1go")
    k=$(run_c "" "$B/trace_b1" "$O/cases/$c.txt" "$O/cases/$c.b1c")
    run_c "" "$B/trace_base" "$O/cases/$c.txt" "$O/cases/$c.basec" > /dev/null
    cmp -s "$O/cases/$c.b1go.trace" "$O/cases/$c.b1c.trace" || diff "$O/cases/$c.b1go.trace" "$O/cases/$c.b1c.trace" > "$O/cases/$c.go_vs_c.diff" || true
    say "case $c:$g$k b1go_vs_b1c=$(cmp_line "$O/cases/$c.b1go.trace" "$O/cases/$c.b1c.trace") b1c_vs_basec=$(cmp_line "$O/cases/$c.b1c.trace" "$O/cases/$c.basec.trace")"
done

AX="$D/activation.txt"
say "$(run_go "B1 activation" "$O/overlay_b1.json" "$AX" "$O/act.b1go")"
say "$(run_go "BASE activation" "$O/overlay_base.json" "$AX" "$O/act.basego")"
say "$(run_c "B1 activation" "$B/trace_b1" "$AX" "$O/act.b1c")"
say "$(run_c "BASE activation" "$B/trace_base" "$AX" "$O/act.basec")"
say "activation: b1go_vs_b1c=$(cmp_line "$O/act.b1go.trace" "$O/act.b1c.trace") basego_vs_basec=$(cmp_line "$O/act.basego.trace" "$O/act.basec.trace") b1c_vs_basec=$(cmp_line "$O/act.b1c.trace" "$O/act.basec.trace") b1_step7_successors=$(awk '/^PAXOS_TRACE STEP deliver 7 /{f=1} f && /^PAXOS_TRACE SUCCESSORS/{print $3; exit}' "$O/act.b1c.trace") base_step7_successors=$(awk '/^PAXOS_TRACE STEP deliver 7 /{f=1} f && /^PAXOS_TRACE SUCCESSORS/{print $3; exit}' "$O/act.basec.trace")"
