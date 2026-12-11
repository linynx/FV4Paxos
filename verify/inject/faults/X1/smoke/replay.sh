#!/bin/sh
# Smoke test for control variant X1 (quorum test rewritten as an equivalent
# comparison, Go and C changed identically). Adapted from
# verify/reference/replay.sh: the six fixed scenarios of tests/scenarios.txt are
# replayed on the X1 Go variant (overlay maps server.go to
# verify/inject/faults/X1/server.go) and on the X1 C variant (ASan + UBSan), and
# on BASE (go_original + c1) for contrast. X1 must give the same traces as BASE.
# Each case is also replayed in its own process, because the Go marker is per
# process. Also runs a small exhaustive check that the original and rewritten
# comparisons agree (equiv.c, equiv_go/main.go).
# usage: sh "verify/inject/faults/X1/smoke/replay.sh"   (from any directory)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$HERE/../../../../.." && pwd)
V="$R/verify/inject/faults/X1"
OUT="$HERE/out"
FX="$R/tests/scenarios.txt"
CFLAGS="-std=c11 -Wall -Wextra -Werror -pedantic -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
SANRE='AddressSanitizer|UndefinedBehaviorSanitizer|LeakSanitizer|runtime error'
rm -rf "$OUT"
mkdir -p "$OUT/cases"

printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go","%s/go_original/pkg/paxos/server.go":"%s/server.go"}}' "$R" "$R" "$R" "$V" > "$OUT/overlay_X1.json"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$OUT/overlay_BASE.json"

clang $CFLAGS -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$OUT/trace_X1"
clang $CFLAGS -I"$R/c1" "$R/c1/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$OUT/trace_BASE"
clang $CFLAGS -DINJECT_TRACE -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" "$HERE/hitcount.c" -o "$OUT/trace_X1_hits"
clang $CFLAGS "$HERE/equiv.c" -o "$OUT/equiv"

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

set +e
"$OUT/equiv" > "$OUT/equiv_c.txt" 2>&1; erc=$?
( cd "$HERE/equiv_go" && go run main.go ) > "$OUT/equiv_go.txt" 2>&1; egrc=$?
set -e
echo "$(tail -1 "$OUT/equiv_c.txt") rc=$erc sanitizer=$(san_of "$OUT/equiv_c.txt")"
echo "$(tail -1 "$OUT/equiv_go.txt") rc=$egrc"

grc=$(run_go X1 "$FX" "$OUT/all_X1" "$OUT/all_X1.go.hits")
crc=$(run_c "$OUT/trace_X1" "$FX" "$OUT/all_X1" "$OUT/all_X1.unused.hits")
hrc=$(run_c "$OUT/trace_X1_hits" "$FX" "$OUT/all_X1_hits" "$OUT/all_X1.c.hits")
bgrc=$(run_go BASE "$FX" "$OUT/all_BASE" "$OUT/all_BASE.go.hits")
bcrc=$(run_c "$OUT/trace_BASE" "$FX" "$OUT/all_BASE" "$OUT/all_BASE.unused.hits")
if [ -e "$OUT/all_X1.go.hits" ]; then gm=fired; else gm=not_fired; fi
echo "whole fixture:"
echo "    BASE: go_rc=$bgrc c_rc=$bcrc go_lines=$(wc -l < "$OUT/all_BASE.go.trace" | tr -d ' ') c_lines=$(wc -l < "$OUT/all_BASE.c.trace" | tr -d ' ') go_vs_c=$(same_of "$OUT/all_BASE.go.trace" "$OUT/all_BASE.c.trace") c_sanitizer=$(san_of "$OUT/all_BASE.c.stderr")"
echo "    X1:   go_rc=$grc c_rc=$crc go_lines=$(wc -l < "$OUT/all_X1.go.trace" | tr -d ' ') c_lines=$(wc -l < "$OUT/all_X1.c.trace" | tr -d ' ') go_vs_c=$(same_of "$OUT/all_X1.go.trace" "$OUT/all_X1.c.trace") c_sanitizer=$(san_of "$OUT/all_X1.c.stderr") traced_c_rc=$hrc traced_c_sanitizer=$(san_of "$OUT/all_X1_hits.c.stderr")"
echo "          go_marker=$gm c_marker_hits=$(cat "$OUT/all_X1.c.hits" 2>/dev/null || echo missing)"
echo "          X1 vs BASE: go $(same_of "$OUT/all_BASE.go.trace" "$OUT/all_X1.go.trace") c $(same_of "$OUT/all_BASE.c.trace" "$OUT/all_X1.c.trace") traced_c $(same_of "$OUT/all_X1.c.trace" "$OUT/all_X1_hits.c.trace")"
echo "          go stop: $(stop_of_go "$OUT/all_X1.go.stdout")"
echo "          c stop: $(stop_of_c "$OUT/all_X1.c.stderr")"

for c in $(awk '$1=="init"{print $2}' "$FX"); do
    cf="$OUT/cases/$c.txt"
    awk -v c="$c" '$1=="init"{on=($2==c)} on' "$FX" > "$cf"
    b="$OUT/cases/$c"
    bgrc=$(run_go BASE "$cf" "$b.BASE" "$b.BASE.go.hits")
    bcrc=$(run_c "$OUT/trace_BASE" "$cf" "$b.BASE" "$b.BASE.c.hits")
    vgrc=$(run_go X1 "$cf" "$b.X1" "$b.X1.go.hits")
    vcrc=$(run_c "$OUT/trace_X1" "$cf" "$b.X1" "$b.X1.unused.hits")
    hrc=$(run_c "$OUT/trace_X1_hits" "$cf" "$b.X1_hits" "$b.X1.c.hits")
    if [ -e "$b.X1.go.hits" ]; then gm=fired; else gm=not_fired; fi
    echo "case $c:"
    echo "    BASE: go_rc=$bgrc c_rc=$bcrc go_lines=$(wc -l < "$b.BASE.go.trace" | tr -d ' ') go_vs_c=$(same_of "$b.BASE.go.trace" "$b.BASE.c.trace") c_sanitizer=$(san_of "$b.BASE.c.stderr")"
    echo "    X1:   go_rc=$vgrc c_rc=$vcrc go_lines=$(wc -l < "$b.X1.go.trace" | tr -d ' ') c_lines=$(wc -l < "$b.X1.c.trace" | tr -d ' ') go_vs_c=$(same_of "$b.X1.go.trace" "$b.X1.c.trace") c_sanitizer=$(san_of "$b.X1.c.stderr") traced_c_rc=$hrc traced_c_sanitizer=$(san_of "$b.X1_hits.c.stderr")"
    echo "          go_marker=$gm c_marker_hits=$(cat "$b.X1.c.hits" 2>/dev/null || echo missing)"
    echo "          X1 vs BASE: go $(same_of "$b.BASE.go.trace" "$b.X1.go.trace") c $(same_of "$b.BASE.c.trace" "$b.X1.c.trace") traced_c $(same_of "$b.X1.c.trace" "$b.X1_hits.c.trace")"
    echo "          go stop: $(stop_of_go "$b.X1.go.stdout")"
    echo "          c stop: $(stop_of_c "$b.X1.c.stderr")"
done
} | tee "$OUT/summary.txt"
rm -rf "$OUT/trace_X1" "$OUT/trace_X1.dSYM" "$OUT/trace_BASE" "$OUT/trace_BASE.dSYM" "$OUT/trace_X1_hits" "$OUT/trace_X1_hits.dSYM" "$OUT/equiv" "$OUT/equiv.dSYM"
