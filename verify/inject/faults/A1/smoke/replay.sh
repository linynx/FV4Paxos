#!/bin/sh
# Smoke test for fault variant A1: replay the six fixed scenarios of
# tests/scenarios.txt on unmodified Go (A1 changes C only) and on the A1 C
# variant, adapted from verify/reference/replay.sh. Also replays BASE (c1) for
# contrast and counts marker hits with a -DINJECT_TRACE build.
# usage: sh "verify/inject/faults/A1/smoke/replay.sh"   (from any directory)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$HERE/../../../../.." && pwd)
V="$R/verify/inject/faults/A1"
OUT="$HERE/out"
FX="$R/tests/scenarios.txt"
CFLAGS="-std=c11 -Wall -Wextra -Werror -pedantic -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
rm -rf "$OUT"
mkdir -p "$OUT/cases"

printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$OUT/overlay.json"
( cd "$R/go_original" && PAXOS_TRACE_FIXTURE="$FX" go test -overlay "$OUT/overlay.json" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$OUT/go.stdout" 2>&1 || true
grep '^PAXOS_TRACE' "$OUT/go.stdout" > "$OUT/go.trace" || true

clang $CFLAGS -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$OUT/trace_A1"
clang $CFLAGS -I"$R/c1" "$R/c1/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$OUT/trace_BASE"
clang $CFLAGS -DINJECT_TRACE -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" "$HERE/hitcount.c" -o "$OUT/trace_A1_hits"

run_c() {
    tag=$1
    set +e
    "$OUT/trace_$tag" "$FX" > "$OUT/$tag.c.stdout" 2> "$OUT/$tag.c.stderr"
    rc=$?
    set -e
    grep '^PAXOS_TRACE' "$OUT/$tag.c.stdout" > "$OUT/$tag.c.trace" || true
    if [ "$rc" -eq 0 ] && [ ! -s "$OUT/$tag.c.stderr" ]; then san=CLEAN; else san="NOT_CLEAN(rc=$rc,stderr_bytes=$(wc -c < "$OUT/$tag.c.stderr" | tr -d ' '))"; fi
    if cmp -s "$OUT/go.trace" "$OUT/$tag.c.trace"; then same=IDENTICAL; else same=DIFFER; fi
    echo "$tag: go_lines=$(wc -l < "$OUT/go.trace" | tr -d ' ') c_lines=$(wc -l < "$OUT/$tag.c.trace" | tr -d ' ') $same sanitizer=$san"
}

{
echo "date: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
echo "go: $(go version)"
echo "clang: $(clang --version | head -1)"
echo "fixture: tests/scenarios.txt sha256=$(shasum -a 256 "$FX" | cut -c1-16)"
run_c BASE
run_c A1

set +e
INJECT_TRACE_FILE="$OUT/A1.hits" "$OUT/trace_A1_hits" "$FX" > "$OUT/A1_hits.c.stdout" 2> "$OUT/A1_hits.c.stderr"
rc=$?
set -e
echo "A1 traced build (all six cases): rc=$rc marker_hits=$(cat "$OUT/A1.hits" 2>/dev/null || echo missing)"

for c in $(awk '$1=="init"{print $2}' "$FX"); do
    awk -v c="$c" '$1=="init"{on=($2==c)} on' "$FX" > "$OUT/cases/$c.txt"
    set +e
    INJECT_TRACE_FILE="$OUT/cases/$c.hits" "$OUT/trace_A1_hits" "$OUT/cases/$c.txt" > /dev/null 2> "$OUT/cases/$c.stderr"
    set -e
    awk -v c="$c" '/^PAXOS_TRACE CASE /{on=($3==c)} on' "$OUT/go.trace" > "$OUT/cases/$c.go.trace"
    awk -v c="$c" '/^PAXOS_TRACE CASE /{on=($3==c)} on' "$OUT/A1.c.trace" > "$OUT/cases/$c.c.trace"
    if cmp -s "$OUT/cases/$c.go.trace" "$OUT/cases/$c.c.trace"; then same=IDENTICAL; else same="DIFFER(first_line=$(cmp "$OUT/cases/$c.go.trace" "$OUT/cases/$c.c.trace" 2>&1 | sed -n 's/.* line \([0-9]*\).*/\1/p'))"; fi
    echo "  case $c: go_vs_A1 $same marker_hits=$(cat "$OUT/cases/$c.hits" 2>/dev/null || echo missing)"
done
} | tee "$OUT/summary.txt"
rm -rf "$OUT/trace_A1" "$OUT/trace_A1.dSYM" "$OUT/trace_BASE" "$OUT/trace_BASE.dSYM" "$OUT/trace_A1_hits" "$OUT/trace_A1_hits.dSYM"
