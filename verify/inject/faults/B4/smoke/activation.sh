#!/bin/sh
# Directed activation check for fault variant B4 (complements replay.sh, whose
# six fixed scenarios never deliver a stale AcceptResponse). Replays
# smoke/stale_accept.txt on BASE (go_original + c1) and on B4 (Go via overlay,
# C variant), compares Go and C traces of each, and records both markers.
# usage: sh "verify/inject/faults/B4/smoke/activation.sh"   (from any directory)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$HERE/../../../../.." && pwd)
V="$R/verify/inject/faults/B4"
OUT="$HERE/out_activation"
FX="$HERE/stale_accept.txt"
CFLAGS="-std=c11 -Wall -Wextra -Werror -pedantic -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
rm -rf "$OUT"
mkdir -p "$OUT"

printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$OUT/overlay_base.json"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go","%s/go_original/pkg/paxos/server.go":"%s/server.go"}}' "$R" "$R" "$R" "$V" > "$OUT/overlay_b4.json"

run_go() {
    tag=$1; overlay=$2
    rm -f "$OUT/go_$tag.hit"
    ( cd "$R/go_original" && INJECT_TRACE_FILE="$OUT/go_$tag.hit" PAXOS_TRACE_FIXTURE="$FX" go test -vet=off -overlay "$overlay" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$OUT/go_$tag.stdout" 2>&1 || true
    grep '^PAXOS_TRACE' "$OUT/go_$tag.stdout" > "$OUT/go_$tag.trace" || true
}

run_c() {
    tag=$1
    set +e
    INJECT_TRACE_FILE="$OUT/c_$tag.hits" "$OUT/trace_$tag" "$FX" > "$OUT/c_$tag.stdout" 2> "$OUT/c_$tag.stderr"
    rc=$?
    set -e
    grep '^PAXOS_TRACE' "$OUT/c_$tag.stdout" > "$OUT/c_$tag.trace" || true
    if [ "$rc" -eq 0 ] && [ ! -s "$OUT/c_$tag.stderr" ]; then san=CLEAN; else san="NOT_CLEAN(rc=$rc,stderr_bytes=$(wc -c < "$OUT/c_$tag.stderr" | tr -d ' '))"; fi
    if cmp -s "$OUT/go_$tag.trace" "$OUT/c_$tag.trace"; then same=IDENTICAL; else same=DIFFER; fi
    if [ -f "$OUT/go_$tag.hit" ]; then gh=FIRED; else gh=NOT_FIRED; fi
    echo "$tag: go_lines=$(wc -l < "$OUT/go_$tag.trace" | tr -d ' ') c_lines=$(wc -l < "$OUT/c_$tag.trace" | tr -d ' ') go_vs_c=$same sanitizer=$san c_marker_hits=$(cat "$OUT/c_$tag.hits" 2>/dev/null || echo missing) go_marker=$gh go_test=$(grep -E '^(ok|FAIL)' "$OUT/go_$tag.stdout" | head -1 | cut -c1-4)"
}

run_go BASE "$OUT/overlay_base.json"
run_go B4 "$OUT/overlay_b4.json"
clang $CFLAGS -DINJECT_TRACE -I"$R/c1" "$R/c1/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" "$HERE/hitcount.c" -o "$OUT/trace_BASE"
clang $CFLAGS -DINJECT_TRACE -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" "$HERE/hitcount.c" -o "$OUT/trace_B4"

{
echo "date: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
echo "fixture: verify/inject/faults/B4/smoke/stale_accept.txt sha256=$(shasum -a 256 "$FX" | cut -c1-16)"
run_c BASE
run_c B4
if cmp -s "$OUT/go_BASE.trace" "$OUT/go_B4.trace"; then echo "go BASE vs go B4: IDENTICAL"; else echo "go BASE vs go B4: DIFFER(first_line=$(cmp "$OUT/go_BASE.trace" "$OUT/go_B4.trace" 2>&1 | sed -n 's/.* line \([0-9]*\).*/\1/p'))"; fi
} | tee "$OUT/summary.txt"
rm -rf "$OUT/trace_BASE" "$OUT/trace_BASE.dSYM" "$OUT/trace_B4" "$OUT/trace_B4.dSYM"
