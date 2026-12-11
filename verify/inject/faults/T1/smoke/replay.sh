#!/bin/sh
# Smoke replay of tests/scenarios.txt on variant T1, adapted from verify/reference/replay.sh.
# usage: sh verify/inject/faults/T1/smoke/replay.sh   (run from repo root)
# Writes only under verify/inject/faults/T1/smoke/runs/.
set -u
R=$(pwd)
V="$R/verify/inject/faults/T1"
S="$V/smoke"
O="$S/runs"
FX="$R/tests/scenarios.txt"
CFLAGS="-std=c11 -Wall -Wextra -Werror -pedantic -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
rm -rf "$O"
mkdir -p "$O/fixtures"

awk -v dir="$O/fixtures" '
/^init / { name = $2; file = dir "/" name ".txt"; print > file; next }
file != "" && $0 !~ /^#/ && $0 !~ /^[ \t]*$/ { print >> file }
' "$FX"
cp "$FX" "$O/fixtures/all.txt"

printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$O/overlay.json"

clang $CFLAGS -I"$R/c1" "$R/c1/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$O/trace_base" || exit 1
clang $CFLAGS -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$O/trace_t1" || exit 1
clang $CFLAGS -DINJECT_TRACE -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" "$S/hits.c" -o "$O/trace_t1_hits" || exit 1

: > "$O/summary.txt"
for case in all bfs1 basic2 retries single even adopt; do
    F="$O/fixtures/$case.txt"
    ( cd "$R/go_original" && PAXOS_TRACE_FIXTURE="$F" go test -overlay "$O/overlay.json" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$O/$case.go.raw" 2>&1
    grep '^PAXOS_TRACE' "$O/$case.go.raw" > "$O/$case.go.trace"
    for build in base t1; do
        PAXOS_TRACE_FIXTURE="$F" "$O/trace_$build" "$F" > "$O/$case.$build.raw" 2> "$O/$case.$build.err"
        rc=$?
        grep '^PAXOS_TRACE' "$O/$case.$build.raw" > "$O/$case.$build.trace"
        if cmp -s "$O/$case.go.trace" "$O/$case.$build.trace"; then
            same=IDENTICAL
            first=-
        else
            same=DIFFER
            first=$(cmp "$O/$case.go.trace" "$O/$case.$build.trace" 2>&1 | head -1 | sed 's/.*line /line /')
        fi
        san=$(grep -m1 'SUMMARY:' "$O/$case.$build.err" | sed 's/^SUMMARY: //')
        [ -z "$san" ] && san=clean
        echo "$case $build: exit=$rc go_lines=$(wc -l < "$O/$case.go.trace" | tr -d ' ') c_lines=$(wc -l < "$O/$case.$build.trace" | tr -d ' ') $same first_diff=$first sanitizer=\"$san\"" | tee -a "$O/summary.txt"
    done
    rm -f "$O/$case.hits"
    INJECT_TRACE_FILE="$O/$case.hits" PAXOS_TRACE_FIXTURE="$F" "$O/trace_t1_hits" "$F" > /dev/null 2>&1
    hits=$(cat "$O/$case.hits" 2>/dev/null || echo none)
    echo "$case t1 marker: inject_hit_count=$hits" | tee -a "$O/summary.txt"
done
