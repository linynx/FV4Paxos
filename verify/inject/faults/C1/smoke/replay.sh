#!/bin/sh
# Smoke test for fault variant C1 (quorum becomes unanimity, Go and C changed
# identically). Adapted from verify/reference/replay.sh: the six fixed scenarios
# of tests/scenarios.txt are replayed on the C1 Go variant (overlay maps
# server.go to verify/inject/faults/C1/server.go) and on the C1 C variant
# (ASan + UBSan), and also on BASE (go_original + c1) for contrast.
# Each case is replayed in its own process, because a scenario step that needs
# a successor or message the fault no longer produces stops the driver
# (Go: t.Fatalf or panic; C: exit(EXIT_FAILURE)), and the marker is per process.
# usage: sh "verify/inject/faults/C1/smoke/replay.sh"   (from any directory)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$HERE/../../../../.." && pwd)
V="$R/verify/inject/faults/C1"
OUT="$HERE/out"
FX="$R/tests/scenarios.txt"
CFLAGS="-std=c11 -Wall -Wextra -Werror -pedantic -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
SANRE='AddressSanitizer|UndefinedBehaviorSanitizer|LeakSanitizer|runtime error'
rm -rf "$OUT"
mkdir -p "$OUT/cases"

printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go","%s/go_original/pkg/paxos/server.go":"%s/server.go"}}' "$R" "$R" "$R" "$V" > "$OUT/overlay_C1.json"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$OUT/overlay_BASE.json"

clang $CFLAGS -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$OUT/trace_C1"
clang $CFLAGS -I"$R/c1" "$R/c1/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$OUT/trace_BASE"
clang $CFLAGS -DINJECT_TRACE -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" "$HERE/hitcount.c" -o "$OUT/trace_C1_hits"

run_go() {
    tag=$1; fx=$2; base=$3; hits=$4
    set +e
    ( cd "$R/go_original" && INJECT_TRACE_FILE="$hits" PAXOS_TRACE_FIXTURE="$fx" go test -vet=off -overlay "$OUT/overlay_$tag.json" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$base.go.stdout" 2>&1
    rc=$?
    set -e
    grep '^PAXOS_TRACE' "$base.go.stdout" > "$base.go.trace" || true
    echo "$rc"
}

run_c() {
    bin=$1; fx=$2; base=$3; hits=$4
    set +e
    INJECT_TRACE_FILE="$hits" "$bin" "$fx" > "$base.c.stdout" 2> "$base.c.stderr"
    rc=$?
    set -e
    grep '^PAXOS_TRACE' "$base.c.stdout" > "$base.c.trace" || true
    echo "$rc"
}

san_of() {
    if grep -Eq "$SANRE" "$1"; then echo "SANITIZER_REPORT"; else echo "clean"; fi
}

stop_of_go() {
    m=$(grep -E 'fixture line [0-9]+:|^panic:' "$1" | head -1 | sed 's/^[[:space:]]*//; s/^[^ ]*_test\.go:[0-9]*: //')
    if [ -n "$m" ]; then echo "$m"; else echo "-"; fi
}

stop_of_c() {
    m=$(grep -E 'fixture line [0-9]+:' "$1" | head -1)
    if [ -n "$m" ]; then echo "$m"; else echo "-"; fi
}

same_of() {
    if cmp -s "$1" "$2"; then echo IDENTICAL; else echo "DIFFER(first_line=$(cmp "$1" "$2" 2>&1 | sed -n 's/.* line \([0-9]*\).*/\1/p'))"; fi
}

{
echo "date: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
echo "go: $(go version)"
echo "clang: $(clang --version | head -1)"
echo "fixture: tests/scenarios.txt sha256=$(shasum -a 256 "$FX" | cut -c1-16)"
echo "variant: paxos.c sha256=$(shasum -a 256 "$V/paxos.c" | cut -c1-16) server.go sha256=$(shasum -a 256 "$V/server.go" | cut -c1-16)"

grc=$(run_go C1 "$FX" "$OUT/all_C1" "$OUT/all_C1.go.hits")
crc=$(run_c "$OUT/trace_C1" "$FX" "$OUT/all_C1" "$OUT/unused.hits")
echo "whole fixture, C1: go_rc=$grc go_lines=$(wc -l < "$OUT/all_C1.go.trace" | tr -d ' ') c_rc=$crc c_lines=$(wc -l < "$OUT/all_C1.c.trace" | tr -d ' ') go_vs_c=$(same_of "$OUT/all_C1.go.trace" "$OUT/all_C1.c.trace") c_sanitizer=$(san_of "$OUT/all_C1.c.stderr")"
echo "    go stop: $(stop_of_go "$OUT/all_C1.go.stdout")"
echo "    c stop: $(stop_of_c "$OUT/all_C1.c.stderr")"

for c in $(awk '$1=="init"{print $2}' "$FX"); do
    cf="$OUT/cases/$c.txt"
    awk -v c="$c" '$1=="init"{on=($2==c)} on' "$FX" > "$cf"
    b="$OUT/cases/$c"
    bgrc=$(run_go BASE "$cf" "$b.BASE" "$b.BASE.go.hits")
    bcrc=$(run_c "$OUT/trace_BASE" "$cf" "$b.BASE" "$b.BASE.c.hits")
    vgrc=$(run_go C1 "$cf" "$b.C1" "$b.C1.go.hits")
    vcrc=$(run_c "$OUT/trace_C1" "$cf" "$b.C1" "$b.C1.unused.hits")
    hrc=$(run_c "$OUT/trace_C1_hits" "$cf" "$b.C1_hits" "$b.C1.c.hits")
    if [ -e "$b.C1.go.hits" ]; then gm=fired; else gm=not_fired; fi
    echo "case $c:"
    echo "    BASE: go_rc=$bgrc c_rc=$bcrc go_vs_c=$(same_of "$b.BASE.go.trace" "$b.BASE.c.trace") c_sanitizer=$(san_of "$b.BASE.c.stderr")"
    echo "    C1:   go_rc=$vgrc c_rc=$vcrc go_lines=$(wc -l < "$b.C1.go.trace" | tr -d ' ') c_lines=$(wc -l < "$b.C1.c.trace" | tr -d ' ') go_vs_c=$(same_of "$b.C1.go.trace" "$b.C1.c.trace") c_sanitizer=$(san_of "$b.C1.c.stderr") traced_c_rc=$hrc"
    echo "          go_marker=$gm c_marker_hits=$(cat "$b.C1.c.hits" 2>/dev/null || echo missing)"
    echo "          C1 vs BASE (go trace): $(same_of "$b.BASE.go.trace" "$b.C1.go.trace")"
    echo "          go stop: $(stop_of_go "$b.C1.go.stdout")"
    echo "          c stop: $(stop_of_c "$b.C1.c.stderr")"
done
} | tee "$OUT/summary.txt"
rm -rf "$OUT/trace_C1" "$OUT/trace_C1.dSYM" "$OUT/trace_BASE" "$OUT/trace_BASE.dSYM" "$OUT/trace_C1_hits" "$OUT/trace_C1_hits.dSYM"
