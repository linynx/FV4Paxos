#!/bin/sh
# Smoke test for fault variant D1 (reference fault, Go and C changed
# identically: starting a new round clears the learned value).
# Adapted from verify/reference/replay.sh. Replays the six fixed scenarios of
# tests/scenarios.txt on the D1 Go file (injected with go test -overlay, never
# on disk) and on the D1 C file (ASan + UBSan), and on BASE (unmodified
# go_original and c1) for contrast. Activation: C marker count from a
# -DINJECT_TRACE build, Go marker via INJECT_TRACE_FILE; whole fixture and per
# case. All runs are light (six short scenarios, well under 1 GB).
# usage: sh "verify/inject/faults/D1/smoke/replay.sh"   (from any directory)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$HERE/../../../../.." && pwd)
V="$R/verify/inject/faults/D1"
OUT="$HERE/out"
FX="$R/tests/scenarios.txt"
CFLAGS="-std=c11 -Wall -Wextra -Werror -pedantic -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
rm -rf "$OUT"
mkdir -p "$OUT/cases"

printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$OUT/overlay_base.json"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go","%s/go_original/pkg/paxos/server.go":"%s/server.go"}}' "$R" "$R" "$R" "$V" > "$OUT/overlay_d1.json"

run_go() {
    ov=$1; fx=$2; stdout=$3; hitfile=$4
    rm -f "$hitfile"
    set +e
    ( cd "$R/go_original" && INJECT_TRACE_FILE="$hitfile" PAXOS_TRACE_FIXTURE="$fx" go test -overlay "$ov" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$stdout" 2>&1
    set -e
}

slice() {
    awk -v c="$1" '/^PAXOS_TRACE CASE /{on=($3==c)} on' "$2"
}

firstdiff() {
    if cmp -s "$1" "$2"; then echo IDENTICAL; else echo "DIFFER(first_line=$(cmp "$1" "$2" 2>&1 | sed -n 's/.* line \([0-9]*\).*/\1/p'))"; fi
}

run_go "$OUT/overlay_base.json" "$FX" "$OUT/BASE.go.stdout" "$OUT/BASE.go.hit"
grep '^PAXOS_TRACE' "$OUT/BASE.go.stdout" > "$OUT/BASE.go.trace" || true
run_go "$OUT/overlay_d1.json" "$FX" "$OUT/D1.go.stdout" "$OUT/D1.go.hit"
grep '^PAXOS_TRACE' "$OUT/D1.go.stdout" > "$OUT/D1.go.trace" || true

clang $CFLAGS -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$OUT/trace_D1"
clang $CFLAGS -I"$R/c1" "$R/c1/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$OUT/trace_BASE"
clang $CFLAGS -DINJECT_TRACE -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" "$HERE/hitcount.c" -o "$OUT/trace_D1_hits"

run_c() {
    tag=$1
    set +e
    "$OUT/trace_$tag" "$FX" > "$OUT/$tag.c.stdout" 2> "$OUT/$tag.c.stderr"
    rc=$?
    set -e
    grep '^PAXOS_TRACE' "$OUT/$tag.c.stdout" > "$OUT/$tag.c.trace" || true
    if [ "$rc" -eq 0 ] && [ ! -s "$OUT/$tag.c.stderr" ]; then san=CLEAN; else san="NOT_CLEAN(rc=$rc,stderr_bytes=$(wc -c < "$OUT/$tag.c.stderr" | tr -d ' '))"; fi
    echo "$tag: go_lines=$(wc -l < "$OUT/$tag.go.trace" | tr -d ' ') c_lines=$(wc -l < "$OUT/$tag.c.trace" | tr -d ' ') go_vs_c=$(firstdiff "$OUT/$tag.go.trace" "$OUT/$tag.c.trace") sanitizer=$san go_sha=$(shasum -a 256 "$OUT/$tag.go.trace" | cut -c1-16)"
}

{
echo "date: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
echo "go: $(go version)"
echo "clang: $(clang --version | head -1)"
echo "fixture: tests/scenarios.txt sha256=$(shasum -a 256 "$FX" | cut -c1-16)"
echo "variant: paxos.c sha256=$(shasum -a 256 "$V/paxos.c" | cut -c1-16) server.go sha256=$(shasum -a 256 "$V/server.go" | cut -c1-16)"
echo "go test result lines: BASE=[$(grep -E '^(ok|FAIL|---|panic)' "$OUT/BASE.go.stdout" | tr '\n' ' ')] D1=[$(grep -E '^(ok|FAIL|---|panic)' "$OUT/D1.go.stdout" | tr '\n' ' ')]"
run_c BASE
run_c D1
echo "D1 go vs BASE go: $(firstdiff "$OUT/BASE.go.trace" "$OUT/D1.go.trace")"
echo "D1 c vs BASE c: $(firstdiff "$OUT/BASE.c.trace" "$OUT/D1.c.trace")"

set +e
INJECT_TRACE_FILE="$OUT/D1.c.hits" "$OUT/trace_D1_hits" "$FX" > "$OUT/D1_hits.c.stdout" 2> "$OUT/D1_hits.c.stderr"
rc=$?
set -e
echo "D1 traced C build (all six cases): rc=$rc stderr_bytes=$(wc -c < "$OUT/D1_hits.c.stderr" | tr -d ' ') c_marker_hits=$(cat "$OUT/D1.c.hits" 2>/dev/null || echo missing) trace_same_as_untraced=$(grep '^PAXOS_TRACE' "$OUT/D1_hits.c.stdout" | cmp -s - "$OUT/D1.c.trace" && echo yes || echo NO)"
echo "D1 Go (all six cases): go_marker=$([ -f "$OUT/D1.go.hit" ] && echo FIRED || echo not_fired)"
echo "BASE Go (all six cases): go_marker_file=$([ -f "$OUT/BASE.go.hit" ] && echo PRESENT_UNEXPECTED || echo absent)"

for c in $(awk '$1=="init"{print $2}' "$FX"); do
    awk -v c="$c" '$1=="init"{on=($2==c)} on' "$FX" > "$OUT/cases/$c.txt"
    set +e
    INJECT_TRACE_FILE="$OUT/cases/$c.c.hits" "$OUT/trace_D1_hits" "$OUT/cases/$c.txt" > /dev/null 2> "$OUT/cases/$c.c.stderr"
    set -e
    run_go "$OUT/overlay_d1.json" "$OUT/cases/$c.txt" "$OUT/cases/$c.go.stdout" "$OUT/cases/$c.go.hit"
    slice "$c" "$OUT/D1.go.trace" > "$OUT/cases/$c.go.trace"
    slice "$c" "$OUT/D1.c.trace" > "$OUT/cases/$c.c.trace"
    slice "$c" "$OUT/BASE.go.trace" > "$OUT/cases/$c.basego.trace"
    slice "$c" "$OUT/BASE.c.trace" > "$OUT/cases/$c.basec.trace"
    echo "  case $c: d1go_vs_d1c $(firstdiff "$OUT/cases/$c.go.trace" "$OUT/cases/$c.c.trace") basego_vs_d1go $(firstdiff "$OUT/cases/$c.basego.trace" "$OUT/cases/$c.go.trace") basec_vs_d1c $(firstdiff "$OUT/cases/$c.basec.trace" "$OUT/cases/$c.c.trace") c_marker_hits=$(cat "$OUT/cases/$c.c.hits" 2>/dev/null || echo missing) go_marker=$([ -f "$OUT/cases/$c.go.hit" ] && echo FIRED || echo not_fired)"
done
} | tee "$OUT/summary.txt"
rm -rf "$OUT/trace_D1" "$OUT/trace_D1.dSYM" "$OUT/trace_BASE" "$OUT/trace_BASE.dSYM" "$OUT/trace_D1_hits" "$OUT/trace_D1_hits.dSYM"
