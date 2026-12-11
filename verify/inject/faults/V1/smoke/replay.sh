#!/bin/sh
# Smoke test of fault variant V1, adapted from verify/reference/replay.sh.
# usage: sh verify/inject/faults/V1/smoke/replay.sh   (run from the repo root)
# Replays the six fixed scenarios of tests/scenarios.txt, once as the whole
# fixture and once per scenario, on:
#   V1   Go with server.go overlaid by verify/inject/faults/V1/server.go, and
#        C built from verify/inject/faults/V1/paxos.c with ASan and UBSan;
#   BASE unmodified go_original and c1 (C also with ASan and UBSan).
# Activation: C counted with -DINJECT_TRACE (smoke/inject_count.c), Go learned
# from the INJECT_TRACE_FILE file written by injectHit(). Also runs the macOS
# leaks tool on a sanitizer-free V1 build. After the six scenarios it replays
# smoke/nil_round.txt (not one of the fixed scenarios): the pre-registered
# trigger, a timer at s2 in [v1,nil,nil], driven to a nil decision. On BASE that
# fixture cannot be replayed (the timer emits no messages). Output: smoke/out/.
set -eu
R=$(pwd)
D="$R/verify/inject/faults/V1"
O="$D/smoke/out"
FX="$R/tests/scenarios.txt"
CC="clang -std=c11 -Wall -Wextra -Werror -pedantic -g"
SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
TRACE_SRC="c1/hash.c tests/trace_format.c tests/trace.c"

rm -rf "$O"
mkdir -p "$O/cases"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$O/overlay_base.json"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go","%s/go_original/pkg/paxos/server.go":"%s/server.go"}}' "$R" "$R" "$R" "$D" > "$O/overlay_v1.json"
awk -v dir="$O/cases" '$1 == "init" { f = dir "/" $2 ".txt" } f { print > f }' "$FX"

go_trace() {
    rm -f "$4"
    if ( cd "$R/go_original" && INJECT_TRACE_FILE="$4" PAXOS_TRACE_FIXTURE="$2" go test -vet=off -overlay "$1" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$3.raw" 2>&1; then echo 0 > "$3.rc"; else echo $? > "$3.rc"; fi
    grep '^PAXOS_TRACE' "$3.raw" > "$3.trace" || true
}

c_run() {
    if "$1" "$2" > "$3.raw" 2> "$3.stderr"; then echo 0 > "$3.rc"; else echo $? > "$3.rc"; fi
    grep '^PAXOS_TRACE' "$3.raw" > "$3.trace" || true
}

verdict() {
    if cmp -s "$1" "$2"; then echo IDENTICAL; else echo "DIFFER(first:$(cmp "$1" "$2" 2>&1 | sed 's/.*line //'))"; fi
}

$CC $SAN -I"$R/c1" "$D/paxos.c" $TRACE_SRC -o "$O/trace_v1"
$CC $SAN -DINJECT_TRACE -I"$R/c1" "$D/paxos.c" $TRACE_SRC "$D/smoke/inject_count.c" -o "$O/trace_v1_hits"
$CC $SAN -I"$R/c1" "$R/c1/paxos.c" $TRACE_SRC -o "$O/trace_base"
$CC -I"$R/c1" "$D/paxos.c" $TRACE_SRC -o "$O/trace_v1_nosan"

: > "$O/summary.txt"
for fx in "$FX" "$O"/cases/*.txt "$D/smoke/nil_round.txt"; do
    if [ "$fx" = "$FX" ]; then tag=all; else tag=$(basename "$fx" .txt); fi
    go_trace "$O/overlay_v1.json" "$fx" "$O/$tag.v1go" "$O/$tag.v1go.hit"
    go_trace "$O/overlay_base.json" "$fx" "$O/$tag.basego" "$O/$tag.basego.hit"
    c_run "$O/trace_v1" "$fx" "$O/$tag.v1c"
    c_run "$O/trace_base" "$fx" "$O/$tag.basec"
    INJECT_TRACE_FILE="$O/$tag.v1c.hits" c_run "$O/trace_v1_hits" "$fx" "$O/$tag.v1chits"
    diff -u "$O/$tag.v1go.trace" "$O/$tag.v1c.trace" > "$O/$tag.v1.go_vs_c.diff" || true
    diff -u "$O/$tag.basego.trace" "$O/$tag.v1go.trace" > "$O/$tag.go.base_vs_v1.diff" || true
    printf '%s: v1 go_lines=%s c_lines=%s go_vs_c=%s go_rc=%s c_rc=%s c_stderr_bytes=%s c_hits=%s go_hit=%s hits_build_same=%s | base go_vs_c=%s go_rc=%s c_rc=%s c_stderr_bytes=%s | go base_vs_v1=%s\n' \
        "$tag" "$(wc -l < "$O/$tag.v1go.trace" | tr -d ' ')" "$(wc -l < "$O/$tag.v1c.trace" | tr -d ' ')" \
        "$(verdict "$O/$tag.v1go.trace" "$O/$tag.v1c.trace")" "$(cat "$O/$tag.v1go.rc")" "$(cat "$O/$tag.v1c.rc")" \
        "$(wc -c < "$O/$tag.v1c.stderr" | tr -d ' ')" "$(cat "$O/$tag.v1c.hits" 2>/dev/null || echo missing)" \
        "$(if [ -f "$O/$tag.v1go.hit" ]; then echo yes; else echo no; fi)" \
        "$(verdict "$O/$tag.v1c.trace" "$O/$tag.v1chits.trace")" \
        "$(verdict "$O/$tag.basego.trace" "$O/$tag.basec.trace")" "$(cat "$O/$tag.basego.rc")" "$(cat "$O/$tag.basec.rc")" \
        "$(wc -c < "$O/$tag.basec.stderr" | tr -d ' ')" \
        "$(verdict "$O/$tag.basego.trace" "$O/$tag.v1go.trace")" \
        | tee -a "$O/summary.txt"
    if leaks --atExit -- "$O/trace_v1_nosan" "$fx" > "$O/$tag.leaks" 2>&1; then lrc=0; else lrc=$?; fi
    echo "  leaks($tag, V1 no sanitizer): rc=$lrc $(grep -E 'leaks for' "$O/$tag.leaks" | head -1)" | tee -a "$O/summary.txt"
done
