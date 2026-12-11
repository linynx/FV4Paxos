#!/bin/sh
# Smoke test for fault variant C2 (reference fault: Go and C changed
# identically). Replays the six fixed scenarios of tests/scenarios.txt on the
# C2 Go file (injected with an overlay) and on the C2 C file, adapted from
# verify/reference/replay.sh. Also replays BASE (unmodified go_original and c1)
# for contrast, and records activation: C marker hits with a -DINJECT_TRACE
# build, Go marker via INJECT_TRACE_FILE, per case and for the whole fixture.
# usage: sh "verify/inject/faults/C2/smoke/replay.sh"   (from any directory)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$HERE/../../../../.." && pwd)
V="$R/verify/inject/faults/C2"
OUT="$HERE/out"
FX="$R/tests/scenarios.txt"
CFLAGS="-std=c11 -Wall -Wextra -Werror -pedantic -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
rm -rf "$OUT"
mkdir -p "$OUT/cases"

printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$OUT/overlay_base.json"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go","%s/go_original/pkg/paxos/server.go":"%s/server.go"}}' "$R" "$R" "$R" "$V" > "$OUT/overlay_c2.json"

run_go() {
    ov=$1; fx=$2; stdout=$3; hitfile=$4
    rm -f "$hitfile"
    set +e
    ( cd "$R/go_original" && INJECT_TRACE_FILE="$hitfile" PAXOS_TRACE_FIXTURE="$fx" go test -overlay "$ov" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$stdout" 2>&1
    set -e
}

run_go "$OUT/overlay_base.json" "$FX" "$OUT/BASE.go.stdout" "$OUT/BASE.go.hit"
grep '^PAXOS_TRACE' "$OUT/BASE.go.stdout" > "$OUT/BASE.go.trace" || true
run_go "$OUT/overlay_c2.json" "$FX" "$OUT/C2.go.stdout" "$OUT/C2.go.hit"
grep '^PAXOS_TRACE' "$OUT/C2.go.stdout" > "$OUT/C2.go.trace" || true

clang $CFLAGS -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$OUT/trace_C2"
clang $CFLAGS -I"$R/c1" "$R/c1/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$OUT/trace_BASE"
clang $CFLAGS -DINJECT_TRACE -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" "$HERE/hitcount.c" -o "$OUT/trace_C2_hits"

run_c() {
    tag=$1
    set +e
    "$OUT/trace_$tag" "$FX" > "$OUT/$tag.c.stdout" 2> "$OUT/$tag.c.stderr"
    rc=$?
    set -e
    grep '^PAXOS_TRACE' "$OUT/$tag.c.stdout" > "$OUT/$tag.c.trace" || true
    if [ "$rc" -eq 0 ] && [ ! -s "$OUT/$tag.c.stderr" ]; then san=CLEAN; else san="NOT_CLEAN(rc=$rc,stderr_bytes=$(wc -c < "$OUT/$tag.c.stderr" | tr -d ' '))"; fi
    if cmp -s "$OUT/$tag.go.trace" "$OUT/$tag.c.trace"; then same=IDENTICAL; else same=DIFFER; fi
    echo "$tag: go_lines=$(wc -l < "$OUT/$tag.go.trace" | tr -d ' ') c_lines=$(wc -l < "$OUT/$tag.c.trace" | tr -d ' ') go_vs_c=$same sanitizer=$san"
}

firstdiff() {
    if cmp -s "$1" "$2"; then echo IDENTICAL; else echo "DIFFER(first_line=$(cmp "$1" "$2" 2>&1 | sed -n 's/.* line \([0-9]*\).*/\1/p'))"; fi
}

{
echo "date: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
echo "go: $(go version)"
echo "clang: $(clang --version | head -1)"
echo "fixture: tests/scenarios.txt sha256=$(shasum -a 256 "$FX" | cut -c1-16)"
echo "go test exit lines: BASE=[$(grep -E '^(ok|FAIL|---)' "$OUT/BASE.go.stdout" | tr '\n' ' ')] C2=[$(grep -E '^(ok|FAIL|---)' "$OUT/C2.go.stdout" | tr '\n' ' ')]"
run_c BASE
run_c C2
echo "C2 go vs BASE go: $(firstdiff "$OUT/BASE.go.trace" "$OUT/C2.go.trace")"
echo "C2 c vs BASE c: $(firstdiff "$OUT/BASE.c.trace" "$OUT/C2.c.trace")"

set +e
INJECT_TRACE_FILE="$OUT/C2.c.hits" "$OUT/trace_C2_hits" "$FX" > "$OUT/C2_hits.c.stdout" 2> "$OUT/C2_hits.c.stderr"
rc=$?
set -e
echo "C2 traced C build (all six cases): rc=$rc c_marker_hits=$(cat "$OUT/C2.c.hits" 2>/dev/null || echo missing)"
echo "C2 Go (all six cases): go_marker=$([ -f "$OUT/C2.go.hit" ] && echo FIRED || echo not_fired)"
echo "BASE Go (all six cases): go_marker_file=$([ -f "$OUT/BASE.go.hit" ] && echo PRESENT_UNEXPECTED || echo absent)"

for c in $(awk '$1=="init"{print $2}' "$FX"); do
    awk -v c="$c" '$1=="init"{on=($2==c)} on' "$FX" > "$OUT/cases/$c.txt"
    set +e
    INJECT_TRACE_FILE="$OUT/cases/$c.c.hits" "$OUT/trace_C2_hits" "$OUT/cases/$c.txt" > /dev/null 2> "$OUT/cases/$c.c.stderr"
    set -e
    run_go "$OUT/overlay_c2.json" "$OUT/cases/$c.txt" "$OUT/cases/$c.go.stdout" "$OUT/cases/$c.go.hit"
    awk -v c="$c" '/^PAXOS_TRACE CASE /{on=($3==c)} on' "$OUT/C2.go.trace" > "$OUT/cases/$c.go.trace"
    awk -v c="$c" '/^PAXOS_TRACE CASE /{on=($3==c)} on' "$OUT/C2.c.trace" > "$OUT/cases/$c.c.trace"
    awk -v c="$c" '/^PAXOS_TRACE CASE /{on=($3==c)} on' "$OUT/BASE.go.trace" > "$OUT/cases/$c.basego.trace"
    echo "  case $c: c2go_vs_c2c $(firstdiff "$OUT/cases/$c.go.trace" "$OUT/cases/$c.c.trace") c2go_vs_basego $(firstdiff "$OUT/cases/$c.basego.trace" "$OUT/cases/$c.go.trace") c_marker_hits=$(cat "$OUT/cases/$c.c.hits" 2>/dev/null || echo missing) go_marker=$([ -f "$OUT/cases/$c.go.hit" ] && echo FIRED || echo not_fired)"
done
} | tee "$OUT/summary.txt"
rm -rf "$OUT/trace_C2" "$OUT/trace_C2.dSYM" "$OUT/trace_BASE" "$OUT/trace_BASE.dSYM" "$OUT/trace_C2_hits" "$OUT/trace_C2_hits.dSYM"
