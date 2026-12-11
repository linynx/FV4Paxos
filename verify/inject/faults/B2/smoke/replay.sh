#!/bin/sh
# Smoke test for fault variant B2 (reference fault: prepare-phase value adoption
# removed, Go and C changed identically). Adapted from verify/reference/replay.sh.
# Replays the six fixed scenarios of tests/scenarios.txt on:
#   Go B2  : go_original with server.go overlaid by verify/inject/faults/B2/server.go
#   C  B2  : verify/inject/faults/B2/paxos.c (+ c1/paxos.h, c1/hash.c), ASan+UBSan
# and, for contrast, on unmodified Go (BASE) and unmodified c1 (BASE).
# Marker activation: C via a -DINJECT_TRACE build (hit count), Go via
# INJECT_TRACE_FILE (file exists iff injectHit() ran at least once in that process).
# usage: sh "verify/inject/faults/B2/smoke/replay.sh"   (from any directory)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$HERE/../../../../.." && pwd)
V="$R/verify/inject/faults/B2"
OUT="$HERE/out"
FX="$R/tests/scenarios.txt"
CFLAGS="-std=c11 -Wall -Wextra -Werror -pedantic -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
rm -rf "$OUT"
mkdir -p "$OUT/cases"

printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$OUT/overlay_base.json"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go","%s/go_original/pkg/paxos/server.go":"%s/server.go"}}' "$R" "$R" "$R" "$V" > "$OUT/overlay_b2.json"

run_go() {
    overlay=$1; fixture=$2; stdout=$3; trace=$4; hitfile=$5
    rm -f "$hitfile"
    set +e
    ( cd "$R/go_original" && INJECT_TRACE_FILE="$hitfile" PAXOS_TRACE_FIXTURE="$fixture" go test -overlay "$overlay" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$stdout" 2>&1
    set -e
    grep '^PAXOS_TRACE' "$stdout" > "$trace" || true
}

go_hit() { if [ -e "$1" ]; then echo FIRED; else echo not_fired; fi; }

run_go "$OUT/overlay_base.json" "$FX" "$OUT/go_BASE.stdout" "$OUT/go_BASE.trace" "$OUT/go_BASE.hit"
run_go "$OUT/overlay_b2.json" "$FX" "$OUT/go_B2.stdout" "$OUT/go_B2.trace" "$OUT/go_B2.hit"

clang $CFLAGS -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$OUT/trace_B2"
clang $CFLAGS -I"$R/c1" "$R/c1/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$OUT/trace_BASE"
clang $CFLAGS -DINJECT_TRACE -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" "$HERE/hitcount.c" -o "$OUT/trace_B2_hits"

run_c() {
    tag=$1; gotrace=$2
    set +e
    "$OUT/trace_$tag" "$FX" > "$OUT/c_$tag.stdout" 2> "$OUT/c_$tag.stderr"
    rc=$?
    set -e
    grep '^PAXOS_TRACE' "$OUT/c_$tag.stdout" > "$OUT/c_$tag.trace" || true
    if [ "$rc" -eq 0 ] && [ ! -s "$OUT/c_$tag.stderr" ]; then san=CLEAN; else san="NOT_CLEAN(rc=$rc,stderr_bytes=$(wc -c < "$OUT/c_$tag.stderr" | tr -d ' '))"; fi
    if cmp -s "$gotrace" "$OUT/c_$tag.trace"; then same=IDENTICAL; else same=DIFFER; fi
    echo "C $tag vs Go $tag: go_lines=$(wc -l < "$gotrace" | tr -d ' ') c_lines=$(wc -l < "$OUT/c_$tag.trace" | tr -d ' ') $same sanitizer=$san"
}

first_diff() { if cmp -s "$1" "$2"; then echo IDENTICAL; else echo "DIFFER(first_line=$(cmp "$1" "$2" 2>&1 | sed -n 's/.* line \([0-9]*\).*/\1/p'))"; fi; }

{
echo "date: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
echo "go: $(go version)"
echo "clang: $(clang --version | head -1)"
echo "fixture: tests/scenarios.txt sha256=$(shasum -a 256 "$FX" | cut -c1-16)"
echo "B2 paxos.c sha256=$(shasum -a 256 "$V/paxos.c" | cut -c1-16) server.go sha256=$(shasum -a 256 "$V/server.go" | cut -c1-16)"
run_c BASE "$OUT/go_BASE.trace"
run_c B2 "$OUT/go_B2.trace"
echo "Go B2 vs Go BASE (fault effect on Go): $(first_diff "$OUT/go_BASE.trace" "$OUT/go_B2.trace")"
echo "C B2 vs C BASE (fault effect on C): $(first_diff "$OUT/c_BASE.trace" "$OUT/c_B2.trace")"
echo "Go B2 marker (all six cases, one process): $(go_hit "$OUT/go_B2.hit")"

set +e
INJECT_TRACE_FILE="$OUT/c_B2.hits" "$OUT/trace_B2_hits" "$FX" > "$OUT/c_B2_hits.stdout" 2> "$OUT/c_B2_hits.stderr"
rc=$?
set -e
echo "C B2 traced build (all six cases): rc=$rc marker_hits=$(cat "$OUT/c_B2.hits" 2>/dev/null || echo missing)"

for c in $(awk '$1=="init"{print $2}' "$FX"); do
    awk -v c="$c" '$1=="init"{on=($2==c)} on' "$FX" > "$OUT/cases/$c.txt"
    set +e
    INJECT_TRACE_FILE="$OUT/cases/$c.c.hits" "$OUT/trace_B2_hits" "$OUT/cases/$c.txt" > /dev/null 2> "$OUT/cases/$c.c.stderr"
    set -e
    run_go "$OUT/overlay_b2.json" "$OUT/cases/$c.txt" "$OUT/cases/$c.go.stdout" "$OUT/cases/$c.go_alone.trace" "$OUT/cases/$c.go.hit"
    for t in go_BASE go_B2 c_BASE c_B2; do
        awk -v c="$c" '/^PAXOS_TRACE CASE /{on=($3==c)} on' "$OUT/$t.trace" > "$OUT/cases/$c.$t.trace"
    done
    echo "  case $c: GoB2_vs_CB2 $(first_diff "$OUT/cases/$c.go_B2.trace" "$OUT/cases/$c.c_B2.trace") GoB2_vs_GoBASE $(first_diff "$OUT/cases/$c.go_BASE.trace" "$OUT/cases/$c.go_B2.trace") CB2_vs_CBASE $(first_diff "$OUT/cases/$c.c_BASE.trace" "$OUT/cases/$c.c_B2.trace") c_marker_hits=$(cat "$OUT/cases/$c.c.hits" 2>/dev/null || echo missing) go_marker=$(go_hit "$OUT/cases/$c.go.hit")"
done
} | tee "$OUT/summary.txt"
rm -rf "$OUT/trace_B2" "$OUT/trace_B2.dSYM" "$OUT/trace_BASE" "$OUT/trace_BASE.dSYM" "$OUT/trace_B2_hits" "$OUT/trace_B2_hits.dSYM"
