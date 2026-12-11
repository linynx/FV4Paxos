#!/bin/sh
# Smoke test for fault variant A4, adapted from verify/reference/replay.sh.
# usage: sh verify/inject/faults/A4/smoke/replay.sh   (run from repo root)
# Go is go_original unchanged (A4 changes C only); C is verify/inject/faults/A4/paxos.c.
# Outputs go to verify/inject/faults/A4/smoke/out/.
set -u
R=$(pwd)
D="$R/verify/inject/faults/A4"
S="$D/smoke"
O="$S/out"
FX="$R/tests/scenarios.txt"
mkdir -p "$O"
CFLAGS="-std=c11 -Wall -Wextra -Werror -pedantic -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"

printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$O/overlay.json"
( cd "$R/go_original" && PAXOS_TRACE_FIXTURE="$FX" go test -overlay "$O/overlay.json" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$O/go.log" 2>&1
echo "go_rc=$?"
grep '^PAXOS_TRACE' "$O/go.log" > "$O/A4.go.trace"

clang $CFLAGS -I"$R/c1" "$D/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" -o "$O/trace" || exit 1
clang $CFLAGS -DINJECT_TRACE -I"$R/c1" "$D/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" "$S/inject_count.c" -o "$O/trace_marked" || exit 1

"$O/trace" "$FX" > "$O/c.stdout" 2> "$O/c.stderr"
echo "c_rc=$?"
grep '^PAXOS_TRACE' "$O/c.stdout" > "$O/A4.c.trace"

rm -f "$O/inject_hits"
INJECT_TRACE_FILE="$O/inject_hits" "$O/trace_marked" "$FX" > "$O/c_marked.stdout" 2> "$O/c_marked.stderr"
echo "c_marked_rc=$?"
grep '^PAXOS_TRACE' "$O/c_marked.stdout" > "$O/A4.c_marked.trace"
echo "inject_hit_count=$(cat "$O/inject_hits" 2>/dev/null || echo missing)"

for f in c.stderr c_marked.stderr; do
    if grep -q -E 'AddressSanitizer|runtime error|LeakSanitizer|UndefinedBehaviorSanitizer' "$O/$f"; then
        echo "$f: SANITIZER REPORT"
    elif [ -s "$O/$f" ]; then
        echo "$f: non-empty, no sanitizer report"
    else
        echo "$f: empty"
    fi
done
cmp -s "$O/A4.c.trace" "$O/A4.c_marked.trace" && echo "marked build trace: IDENTICAL to plain build" || echo "marked build trace: DIFFER from plain build"
echo "A4: go_lines=$(wc -l < "$O/A4.go.trace") c_lines=$(wc -l < "$O/A4.c.trace") $(cmp -s "$O/A4.go.trace" "$O/A4.c.trace" && echo IDENTICAL || echo DIFFER)"
diff "$O/A4.go.trace" "$O/A4.c.trace" > "$O/go_vs_c.diff"
echo "diff_lines=$(wc -l < "$O/go_vs_c.diff")"

for v in c1 A4; do
    if [ "$v" = c1 ]; then src="$R/c1/paxos.c"; else src="$D/paxos.c"; fi
    clang $CFLAGS -DINJECT_TRACE -I"$R/c1" "$src" "$R/c1/hash.c" "$S/activation.c" "$S/inject_count.c" -o "$O/activation_$v" || exit 1
    rm -f "$O/activation_$v.hits"
    INJECT_TRACE_FILE="$O/activation_$v.hits" "$O/activation_$v" > "$O/activation_$v.out" 2>&1
    echo "activation_$v rc=$? hits=$(cat "$O/activation_$v.hits" 2>/dev/null || echo missing) $(grep '^RESULT' "$O/activation_$v.out")"
done
