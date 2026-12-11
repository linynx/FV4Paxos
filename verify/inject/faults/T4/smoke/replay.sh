#!/bin/sh
# Smoke test of fault variant T4, adapted from verify/reference/replay.sh.
# usage: sh verify/inject/faults/T4/smoke/replay.sh   (run from the repo root)
# Replays the six fixed scenarios of tests/scenarios.txt on unmodified Go
# (T4 does not change Go) and on verify/inject/faults/T4/paxos.c built with
# ASan and UBSan, once for the whole fixture and once per scenario. Also runs
# unmodified c1 as a baseline, counts activations with -DINJECT_TRACE, and
# runs the macOS leaks tool on a sanitizer-free build. Output: smoke/out/.
set -eu
R=$(pwd)
D="$R/verify/inject/faults/T4"
O="$D/smoke/out"
FX="$R/tests/scenarios.txt"
CC="clang -std=c11 -Wall -Wextra -Werror -pedantic -g"
SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
TRACE_SRC="c1/hash.c tests/trace_format.c tests/trace.c"

rm -rf "$O"
mkdir -p "$O/cases"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$O/overlay.json"
awk -v dir="$O/cases" '$1 == "init" { f = dir "/" $2 ".txt" } f { print > f }' "$FX"

go_trace() {
    ( cd "$R/go_original" && PAXOS_TRACE_FIXTURE="$1" go test -overlay "$O/overlay.json" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) | grep '^PAXOS_TRACE' > "$2"
}

c_run() {
    if "$1" "$2" > "$3.raw" 2> "$3.stderr"; then echo 0 > "$3.rc"; else echo $? > "$3.rc"; fi
    grep '^PAXOS_TRACE' "$3.raw" > "$3.trace" || true
}

verdict() {
    if cmp -s "$1" "$2"; then echo IDENTICAL; else echo "DIFFER(first:$(cmp "$1" "$2" 2>&1 | sed 's/.*line //'))"; fi
}

$CC $SAN -I"$R/c1" "$D/paxos.c" $TRACE_SRC -o "$O/trace_t4"
$CC $SAN -DINJECT_TRACE -I"$R/c1" "$D/paxos.c" $TRACE_SRC "$D/smoke/inject_count.c" -o "$O/trace_t4_hits"
$CC $SAN -I"$R/c1" "$R/c1/paxos.c" $TRACE_SRC -o "$O/trace_base"
$CC -I"$R/c1" "$D/paxos.c" $TRACE_SRC -o "$O/trace_t4_nosan"

: > "$O/summary.txt"
for fx in "$FX" "$O"/cases/*.txt; do
    if [ "$fx" = "$FX" ]; then tag=all; else tag=$(basename "$fx" .txt); fi
    go_trace "$fx" "$O/$tag.go.trace"
    c_run "$O/trace_t4" "$fx" "$O/$tag.t4"
    c_run "$O/trace_base" "$fx" "$O/$tag.base"
    INJECT_TRACE_FILE="$O/$tag.hits" c_run "$O/trace_t4_hits" "$fx" "$O/$tag.t4hits"
    diff -u "$O/$tag.go.trace" "$O/$tag.t4.trace" > "$O/$tag.diff" || true
    printf '%s: go_lines=%s c_lines=%s t4_vs_go=%s t4_rc=%s t4_stderr_bytes=%s hits=%s trace_build_same=%s base_vs_go=%s base_rc=%s base_stderr_bytes=%s\n' \
        "$tag" "$(wc -l < "$O/$tag.go.trace" | tr -d ' ')" "$(wc -l < "$O/$tag.t4.trace" | tr -d ' ')" \
        "$(verdict "$O/$tag.go.trace" "$O/$tag.t4.trace")" "$(cat "$O/$tag.t4.rc")" "$(wc -c < "$O/$tag.t4.stderr" | tr -d ' ')" \
        "$(cat "$O/$tag.hits" 2>/dev/null || echo missing)" "$(verdict "$O/$tag.t4.trace" "$O/$tag.t4hits.trace")" \
        "$(verdict "$O/$tag.go.trace" "$O/$tag.base.trace")" "$(cat "$O/$tag.base.rc")" "$(wc -c < "$O/$tag.base.stderr" | tr -d ' ')" \
        | tee -a "$O/summary.txt"
    if leaks --atExit -- "$O/trace_t4_nosan" "$fx" > "$O/$tag.leaks" 2>&1; then lrc=0; else lrc=$?; fi
    echo "  leaks($tag, no sanitizer): rc=$lrc $(grep -E 'leaks for' "$O/$tag.leaks" | head -1)" | tee -a "$O/summary.txt"
done
rm -rf "$O"/trace_t4 "$O"/trace_t4_hits "$O"/trace_base "$O"/trace_t4_nosan "$O"/*.dSYM
