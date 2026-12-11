#!/bin/sh
# Smoke test for fault variant B3, adapted from verify/reference/replay.sh.
# usage: sh verify/inject/faults/B3/smoke/smoke.sh [fixture] [outdir]   (from any directory)
# Default: replays the six fixed scenarios of tests/scenarios.txt into out/.
# With smoke/activate.txt and out_activate/ it replays the B3 activation scenario.
#   - on the B3 Go variant (server.go injected with -overlay, INJECT_TRACE_FILE set),
#   - on the B3 C variant built with ASan, UBSan and -DINJECT_TRACE,
#   - on unmodified go_original and c1 (BASE) for comparison,
# once over the whole fixture and once per case (the Go marker only says
# whether the fault fired in one process, so each case runs in its own process).
# Traces and summary.txt go to the output directory; binaries to a temporary directory.
set -eu
D=$(cd "$(dirname "$0")" && pwd)
V=$(cd "$D/.." && pwd)
R=$(cd "$D/../../../../.." && pwd)
FX=$(cd "$(dirname "${1:-$R/tests/scenarios.txt}")" && pwd)/$(basename "${1:-$R/tests/scenarios.txt}")
O="${2:-$D/out}"
case "$O" in /*) ;; *) O="$(pwd)/$O" ;; esac
case "$O" in "$D"/*) ;; *) echo "outdir must be inside $D" >&2; exit 2 ;; esac
B=$(mktemp -d)
trap 'rm -rf "$B"' EXIT
rm -rf "$O"
mkdir -p "$O/cases"
say() { echo "$*"; echo "$*" >> "$O/summary.txt"; }
say "B3 smoke fixture=${FX#$R/} $(date -u +%Y-%m-%dT%H:%M:%SZ) head=$(git -C "$R" rev-parse --short HEAD 2>/dev/null || echo unknown) $(go version | cut -d' ' -f3) $(clang --version | head -1)"

printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go","%s/go_original/pkg/paxos/server.go":"%s/server.go"}}' "$R" "$R" "$R" "$V" > "$O/overlay.b3.json"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$O/overlay.base.json"

run_go() {
    tag=$1; overlay=$2; fixture=$3; out=$4
    rm -f "$out.hits"
    set +e
    ( cd "$R/go_original" && INJECT_TRACE_FILE="$out.hits" PAXOS_TRACE_FIXTURE="$fixture" \
        go test -vet=off -overlay "$overlay" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$out.raw" 2>&1
    rc=$?
    set -e
    grep '^PAXOS_TRACE' "$out.raw" > "$out.trace" || true
    if [ -e "$out.hits" ]; then fired=yes; else fired=no; fi
    echo "$tag exit=$rc go_marker_fired=$fired"
}

SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
clang -std=c11 -Wall -Wextra -Werror -pedantic -g $SAN -DINJECT_TRACE -I"$R/c1" \
    "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" "$D/inject_count.c" -o "$B/trace_b3"
clang -std=c11 -Wall -Wextra -Werror -pedantic -g $SAN -I"$R/c1" \
    "$R/c1/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$B/trace_base"

run_c() {
    tag=$1; bin=$2; fixture=$3; out=$4
    rm -f "$out.hits"
    set +e
    ASAN_OPTIONS=abort_on_error=0:halt_on_error=1 INJECT_TRACE_FILE="$out.hits" \
        "$bin" "$fixture" > "$out.raw" 2> "$out.err"
    rc=$?
    set -e
    grep '^PAXOS_TRACE' "$out.raw" > "$out.trace" || true
    if grep -q 'AddressSanitizer\|runtime error\|UndefinedBehaviorSanitizer' "$out.err"; then san=REPORT; else san=clean; fi
    hits=$(cat "$out.hits" 2>/dev/null || echo none)
    echo "$tag exit=$rc sanitizer=$san c_hits=$hits"
}

cmp_line() {
    a=$1; b=$2
    if cmp -s "$a" "$b"; then echo IDENTICAL; else echo "DIFFER first_diff_line=$(cmp "$a" "$b" 2>&1 | sed -n 's/.*line \([0-9]*\).*/\1/p')"; fi
}

say "$(run_go "B3-Go all" "$O/overlay.b3.json" "$FX" "$O/all.b3go")"
say "$(run_go "BASE-Go all" "$O/overlay.base.json" "$FX" "$O/all.basego")"
say "$(run_c "B3-C all" "$B/trace_b3" "$FX" "$O/all.b3c")"
say "$(run_c "BASE-C all" "$B/trace_base" "$FX" "$O/all.basec")"
say "all: b3go_lines=$(wc -l < "$O/all.b3go.trace" | tr -d ' ') b3c_lines=$(wc -l < "$O/all.b3c.trace" | tr -d ' ') b3go_vs_b3c=$(cmp_line "$O/all.b3go.trace" "$O/all.b3c.trace") basego_vs_basec=$(cmp_line "$O/all.basego.trace" "$O/all.basec.trace") b3go_vs_basego=$(cmp_line "$O/all.b3go.trace" "$O/all.basego.trace")"

awk -v dir="$O/cases" '/^init /{f=dir "/" $2 ".txt"} f!="" && !/^#/ && NF>0 {print > f}' "$FX"
for c in $(awk '/^init /{print $2}' "$FX"); do
    gs=$(run_go "B3-Go $c" "$O/overlay.b3.json" "$O/cases/$c.txt" "$O/cases/$c.b3go")
    cs=$(run_c "B3-C $c" "$B/trace_b3" "$O/cases/$c.txt" "$O/cases/$c.b3c")
    bs=$(run_c "BASE-C $c" "$B/trace_base" "$O/cases/$c.txt" "$O/cases/$c.basec")
    cmp -s "$O/cases/$c.b3go.trace" "$O/cases/$c.b3c.trace" || diff "$O/cases/$c.b3go.trace" "$O/cases/$c.b3c.trace" > "$O/cases/$c.diff" || true
    say "case $c: $(echo "$gs" | cut -d' ' -f3-) $(echo "$cs" | cut -d' ' -f3-) b3go_vs_b3c=$(cmp_line "$O/cases/$c.b3go.trace" "$O/cases/$c.b3c.trace") b3c_vs_basec=$(cmp_line "$O/cases/$c.b3c.trace" "$O/cases/$c.basec.trace")"
done
