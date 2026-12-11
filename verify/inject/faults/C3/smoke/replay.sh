#!/bin/sh
# Smoke test of fault variant C3, adapted from verify/reference/replay.sh.
# usage: sh verify/inject/faults/C3/smoke/replay.sh   (run from the repo root)
# Replays the six fixed scenarios of tests/scenarios.txt, once for the whole
# fixture and once per scenario, on:
#   Go C3   go_original with server.go overlaid by verify/inject/faults/C3/server.go
#   C  C3   verify/inject/faults/C3/paxos.c with c1/hash.c, ASan + UBSan
#   Go base unmodified go_original (to see whether the fault changes behaviour)
#   C  base unmodified c1 (sanity)
# Activation: Go marker via INJECT_TRACE_FILE (file exists = fired at least
# once in that process); C marker count via -DINJECT_TRACE and inject_count.c.
# Also runs the macOS leaks tool on a sanitizer-free C3 build, and the
# existing snapshot unit tests (Go TestPaxosSnapshotLifetime in
# tests/go_oracle_test.go, C tests/snapshot.c) on C3 and on the baseline.
# Output: verify/inject/faults/C3/smoke/out/.
set -eu
R=$(pwd)
D="$R/verify/inject/faults/C3"
O="$D/smoke/out"
FX="$R/tests/scenarios.txt"
CC="clang -std=c11 -Wall -Wextra -Werror -pedantic -g"
SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
TRACE_SRC="c1/hash.c tests/trace_format.c tests/trace.c"

rm -rf "$O"
mkdir -p "$O/cases"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go","%s/go_original/pkg/paxos/server.go":"%s/server.go"}}' "$R" "$R" "$R" "$D" > "$O/overlay_c3.json"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$O/overlay_base.json"
awk -v dir="$O/cases" '$1 == "init" { f = dir "/" $2 ".txt" } f { print > f }' "$FX"

go_trace() {
    rm -f "$4"
    if ( cd "$R/go_original" && INJECT_TRACE_FILE="$4" PAXOS_TRACE_FIXTURE="$2" go test -vet=off -overlay "$1" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$3.raw" 2>&1; then echo 0 > "$3.rc"; else echo $? > "$3.rc"; fi
    grep '^PAXOS_TRACE' "$3.raw" > "$3" || true
}

c_run() {
    if "$1" "$2" > "$3.raw" 2> "$3.stderr"; then echo 0 > "$3.rc"; else echo $? > "$3.rc"; fi
    grep '^PAXOS_TRACE' "$3.raw" > "$3.trace" || true
}

verdict() {
    if cmp -s "$1" "$2"; then echo IDENTICAL; else echo "DIFFER(first:$(cmp "$1" "$2" 2>&1 | sed 's/.*line //'))"; fi
}

$CC $SAN -I"$R/c1" "$D/paxos.c" $TRACE_SRC -o "$O/trace_c3"
$CC $SAN -DINJECT_TRACE -I"$R/c1" "$D/paxos.c" $TRACE_SRC "$D/smoke/inject_count.c" -o "$O/trace_c3_hits"
$CC $SAN -I"$R/c1" "$R/c1/paxos.c" $TRACE_SRC -o "$O/trace_base"
$CC -I"$R/c1" "$D/paxos.c" $TRACE_SRC -o "$O/trace_c3_nosan"

: > "$O/summary.txt"
for fx in "$FX" "$O"/cases/*.txt; do
    if [ "$fx" = "$FX" ]; then tag=all; else tag=$(basename "$fx" .txt); fi
    go_trace "$O/overlay_c3.json" "$fx" "$O/$tag.go.trace" "$O/$tag.gohit"
    go_trace "$O/overlay_base.json" "$fx" "$O/$tag.gobase.trace" "$O/$tag.gobasehit"
    c_run "$O/trace_c3" "$fx" "$O/$tag.c3"
    c_run "$O/trace_base" "$fx" "$O/$tag.base"
    INJECT_TRACE_FILE="$O/$tag.chits" c_run "$O/trace_c3_hits" "$fx" "$O/$tag.c3hits"
    diff -u "$O/$tag.go.trace" "$O/$tag.c3.trace" > "$O/$tag.go_vs_c.diff" || true
    diff -u "$O/$tag.gobase.trace" "$O/$tag.go.trace" > "$O/$tag.gobase_vs_go.diff" || true
    if [ -e "$O/$tag.gohit" ]; then gohit=fired; else gohit=none; fi
    printf '%s: go_rc=%s gobase_rc=%s go_lines=%s c_lines=%s c3go_vs_c3c=%s c3c_rc=%s c3c_stderr_bytes=%s go_marker=%s c_hits=%s hits_build_same_trace=%s gobase_vs_c3go=%s cbase_vs_gobase=%s cbase_rc=%s cbase_stderr_bytes=%s\n' \
        "$tag" "$(cat "$O/$tag.go.trace.rc")" "$(cat "$O/$tag.gobase.trace.rc")" "$(wc -l < "$O/$tag.go.trace" | tr -d ' ')" "$(wc -l < "$O/$tag.c3.trace" | tr -d ' ')" \
        "$(verdict "$O/$tag.go.trace" "$O/$tag.c3.trace")" "$(cat "$O/$tag.c3.rc")" "$(wc -c < "$O/$tag.c3.stderr" | tr -d ' ')" \
        "$gohit" "$(cat "$O/$tag.chits" 2>/dev/null || echo missing)" "$(verdict "$O/$tag.c3.trace" "$O/$tag.c3hits.trace")" \
        "$(verdict "$O/$tag.gobase.trace" "$O/$tag.go.trace")" \
        "$(verdict "$O/$tag.gobase.trace" "$O/$tag.base.trace")" "$(cat "$O/$tag.base.rc")" "$(wc -c < "$O/$tag.base.stderr" | tr -d ' ')" \
        | tee -a "$O/summary.txt"
    if leaks --atExit -- "$O/trace_c3_nosan" "$fx" > "$O/$tag.leaks" 2>&1; then lrc=0; else lrc=$?; fi
    echo "  leaks($tag, no sanitizer): rc=$lrc $(grep -E 'leaks for' "$O/$tag.leaks" | head -1)" | tee -a "$O/summary.txt"
done

go_unit() {
    rm -f "$3"
    if ( cd "$R/go_original" && INJECT_TRACE_FILE="$3" go test -vet=off -overlay "$1" ./pkg/paxos -run '^TestPaxosSnapshotLifetime$' -count=1 -v ) > "$2" 2>&1; then echo 0; else echo $?; fi
}
grc=$(go_unit "$O/overlay_c3.json" "$O/snapshot.go_c3.out" "$O/snapshot.gohit")
brc=$(go_unit "$O/overlay_base.json" "$O/snapshot.go_base.out" "$O/snapshot.gobasehit")
if [ -e "$O/snapshot.gohit" ]; then gohit=fired; else gohit=none; fi
$CC $SAN -DINJECT_TRACE -I"$R/c1" "$D/paxos.c" c1/hash.c tests/snapshot.c "$D/smoke/inject_count.c" -o "$O/snap_c3"
$CC $SAN -I"$R/c1" "$R/c1/paxos.c" c1/hash.c tests/snapshot.c -o "$O/snap_base"
if INJECT_TRACE_FILE="$O/snapshot.chits" "$O/snap_c3" > "$O/snapshot.c_c3.out" 2>&1; then crc=0; else crc=$?; fi
if "$O/snap_base" > "$O/snapshot.c_base.out" 2>&1; then cbrc=0; else cbrc=$?; fi
printf 'snapshot-unit: go_c3_rc=%s go_marker=%s go_c3_msg=%s go_base_rc=%s c_c3_rc=%s c_hits=%s c_c3_msg=%s c_base_rc=%s\n' \
    "$grc" "$gohit" "$(grep -m1 'translation_trace_test.go' "$O/snapshot.go_c3.out" | sed 's/^ *//' || true)" "$brc" \
    "$crc" "$(cat "$O/snapshot.chits" 2>/dev/null || echo missing)" "$(head -1 "$O/snapshot.c_c3.out")" "$cbrc" | tee -a "$O/summary.txt"
rm -rf "$O"/trace_c3 "$O"/trace_c3_hits "$O"/trace_base "$O"/trace_c3_nosan "$O"/snap_c3 "$O"/snap_base "$O"/*.dSYM
