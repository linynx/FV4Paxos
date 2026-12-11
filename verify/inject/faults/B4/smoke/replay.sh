#!/bin/sh
# Smoke test for fault variant B4 (reference fault, Go and C changed
# identically): replay the six fixed scenarios of tests/scenarios.txt on the B4
# Go variant (server.go injected with go test -overlay) and on the B4 C
# variant, adapted from verify/reference/replay.sh. Also replays BASE
# (go_original + c1) for contrast, and records marker activation on both sides:
# C through a -DINJECT_TRACE build (hit count), Go through INJECT_TRACE_FILE
# (file exists iff injectHit() ran in that process).
# usage: sh "verify/inject/faults/B4/smoke/replay.sh"   (from any directory)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$HERE/../../../../.." && pwd)
V="$R/verify/inject/faults/B4"
OUT="$HERE/out"
FX="$R/tests/scenarios.txt"
CFLAGS="-std=c11 -Wall -Wextra -Werror -pedantic -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
rm -rf "$OUT"
mkdir -p "$OUT/cases"

printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$OUT/overlay_base.json"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go","%s/go_original/pkg/paxos/server.go":"%s/server.go"}}' "$R" "$R" "$R" "$V" > "$OUT/overlay_b4.json"

run_go() {
    overlay=$1; fixture=$2; stdout=$3; hitfile=$4
    rm -f "$hitfile"
    ( cd "$R/go_original" && INJECT_TRACE_FILE="$hitfile" PAXOS_TRACE_FIXTURE="$fixture" go test -vet=off -overlay "$overlay" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$stdout" 2>&1 || true
}

run_go "$OUT/overlay_base.json" "$FX" "$OUT/go_BASE.stdout" "$OUT/go_BASE.hit"
grep '^PAXOS_TRACE' "$OUT/go_BASE.stdout" > "$OUT/go_BASE.trace" || true
run_go "$OUT/overlay_b4.json" "$FX" "$OUT/go_B4.stdout" "$OUT/go_B4.hit"
grep '^PAXOS_TRACE' "$OUT/go_B4.stdout" > "$OUT/go_B4.trace" || true

clang $CFLAGS -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$OUT/trace_B4"
clang $CFLAGS -I"$R/c1" "$R/c1/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$OUT/trace_BASE"
clang $CFLAGS -DINJECT_TRACE -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" "$HERE/hitcount.c" -o "$OUT/trace_B4_hits"

run_c() {
    tag=$1
    set +e
    "$OUT/trace_$tag" "$FX" > "$OUT/$tag.c.stdout" 2> "$OUT/$tag.c.stderr"
    rc=$?
    set -e
    grep '^PAXOS_TRACE' "$OUT/$tag.c.stdout" > "$OUT/$tag.c.trace" || true
    if [ "$rc" -eq 0 ] && [ ! -s "$OUT/$tag.c.stderr" ]; then san=CLEAN; else san="NOT_CLEAN(rc=$rc,stderr_bytes=$(wc -c < "$OUT/$tag.c.stderr" | tr -d ' '))"; fi
    if cmp -s "$OUT/go_$tag.trace" "$OUT/$tag.c.trace"; then same=IDENTICAL; else same=DIFFER; fi
    echo "$tag: go_lines=$(wc -l < "$OUT/go_$tag.trace" | tr -d ' ') c_lines=$(wc -l < "$OUT/$tag.c.trace" | tr -d ' ') go_vs_c=$same sanitizer=$san"
}

{
echo "date: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
echo "go: $(go version)"
echo "clang: $(clang --version | head -1)"
echo "fixture: tests/scenarios.txt sha256=$(shasum -a 256 "$FX" | cut -c1-16)"
echo "go test results: BASE=$(grep -E '^(ok|FAIL|---)' "$OUT/go_BASE.stdout" | tr '\n' ' ') B4=$(grep -E '^(ok|FAIL|---)' "$OUT/go_B4.stdout" | tr '\n' ' ')"
run_c BASE
run_c B4
if cmp -s "$OUT/go_BASE.trace" "$OUT/go_B4.trace"; then echo "go BASE vs go B4: IDENTICAL"; else echo "go BASE vs go B4: DIFFER"; fi
if cmp -s "$OUT/BASE.c.trace" "$OUT/B4.c.trace"; then echo "c BASE vs c B4: IDENTICAL"; else echo "c BASE vs c B4: DIFFER"; fi

set +e
INJECT_TRACE_FILE="$OUT/B4.hits" "$OUT/trace_B4_hits" "$FX" > "$OUT/B4_hits.c.stdout" 2> "$OUT/B4_hits.c.stderr"
rc=$?
set -e
echo "B4 C traced build (all six cases): rc=$rc c_marker_hits=$(cat "$OUT/B4.hits" 2>/dev/null || echo missing)"
if [ -f "$OUT/go_B4.hit" ]; then gh=FIRED; else gh=NOT_FIRED; fi
echo "B4 Go run (all six cases): go_marker=$gh"

for c in $(awk '$1=="init"{print $2}' "$FX"); do
    awk -v c="$c" '$1=="init"{on=($2==c)} on' "$FX" > "$OUT/cases/$c.txt"
    set +e
    INJECT_TRACE_FILE="$OUT/cases/$c.hits" "$OUT/trace_B4_hits" "$OUT/cases/$c.txt" > /dev/null 2> "$OUT/cases/$c.stderr"
    set -e
    run_go "$OUT/overlay_b4.json" "$OUT/cases/$c.txt" "$OUT/cases/$c.go.stdout" "$OUT/cases/$c.go.hit"
    if [ -f "$OUT/cases/$c.go.hit" ]; then gh=FIRED; else gh=NOT_FIRED; fi
    awk -v c="$c" '/^PAXOS_TRACE CASE /{on=($3==c)} on' "$OUT/go_B4.trace" > "$OUT/cases/$c.go.trace"
    awk -v c="$c" '/^PAXOS_TRACE CASE /{on=($3==c)} on' "$OUT/B4.c.trace" > "$OUT/cases/$c.c.trace"
    awk -v c="$c" '/^PAXOS_TRACE CASE /{on=($3==c)} on' "$OUT/go_BASE.trace" > "$OUT/cases/$c.go_base.trace"
    if cmp -s "$OUT/cases/$c.go.trace" "$OUT/cases/$c.c.trace"; then same=IDENTICAL; else same="DIFFER(first_line=$(cmp "$OUT/cases/$c.go.trace" "$OUT/cases/$c.c.trace" 2>&1 | sed -n 's/.* line \([0-9]*\).*/\1/p'))"; fi
    if cmp -s "$OUT/cases/$c.go.trace" "$OUT/cases/$c.go_base.trace"; then vsb=IDENTICAL; else vsb=DIFFER; fi
    echo "  case $c: goB4_vs_cB4 $same goB4_vs_goBASE $vsb c_marker_hits=$(cat "$OUT/cases/$c.hits" 2>/dev/null || echo missing) go_marker=$gh"
done
} | tee "$OUT/summary.txt"
rm -rf "$OUT/trace_B4" "$OUT/trace_B4.dSYM" "$OUT/trace_BASE" "$OUT/trace_BASE.dSYM" "$OUT/trace_B4_hits" "$OUT/trace_B4_hits.dSYM"
