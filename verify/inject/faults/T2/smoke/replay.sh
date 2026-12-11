#!/bin/sh
# Adapted from verify/reference/replay.sh for fault variant T2 (C only; Go unchanged).
# usage: verify/inject/faults/T2/smoke/replay.sh [fixture]   (run from repo root)
# Writes only under verify/inject/faults/T2/smoke/out/.
set -e
R=$(pwd); FX=${1:-$R/tests/scenarios.txt}
V=verify/inject/faults/T2; O=$V/smoke/out
mkdir -p "$O"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$O/overlay.json"
( cd go_original && PAXOS_TRACE_FIXTURE="$FX" go test -overlay "$R/$O/overlay.json" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) | grep '^PAXOS_TRACE' > "$O/go.trace"
SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
clang -std=c11 -Wall -Wextra -Werror -pedantic -g $SAN -Ic1 c1/paxos.c c1/hash.c tests/trace_format.c tests/trace.c -o "$O/trace_base"
clang -std=c11 -Wall -Wextra -Werror -pedantic -g $SAN -Ic1 "$V/paxos.c" c1/hash.c tests/trace_format.c tests/trace.c -o "$O/trace_t2"
clang -std=c11 -Wall -Wextra -Werror -pedantic -g $SAN -DINJECT_TRACE -Ic1 "$V/paxos.c" c1/hash.c tests/trace_format.c tests/trace.c "$V/smoke/inject_count.c" -o "$O/trace_t2_marker"
run() { # tag binary
    set +e
    PAXOS_TRACE_FIXTURE="$FX" "$2" "$FX" > "$O/$1.stdout" 2> "$O/$1.stderr"
    rc=$?
    set -e
    grep '^PAXOS_TRACE' "$O/$1.stdout" > "$O/$1.c.trace" || true
    san=clean
    if grep -q 'AddressSanitizer\|runtime error\|LeakSanitizer' "$O/$1.stderr"; then san=REPORT; fi
    echo "$1: exit=$rc sanitizer=$san go_lines=$(wc -l < "$O/go.trace" | tr -d ' ') c_lines=$(wc -l < "$O/$1.c.trace" | tr -d ' ') $(cmp -s "$O/go.trace" "$O/$1.c.trace" && echo IDENTICAL || echo DIFFER)"
}
run base "$O/trace_base"
run t2 "$O/trace_t2"
INJECT_TRACE_FILE="$R/$O/marker.count" run t2_marker "$O/trace_t2_marker"
echo "t2_marker: inject_hit_count=$(cat "$O/marker.count" 2>/dev/null || echo missing)"
echo "go.trace sha256=$(shasum -a 256 "$O/go.trace" | cut -c1-16)"
# Activation probe: equal bytes at distinct addresses (not exercised by the six scenarios).
clang -std=c11 -Wall -Wextra -Werror -pedantic -g $SAN -Ic1 c1/paxos.c c1/hash.c "$V/smoke/probe.c" -o "$O/probe_base"
clang -std=c11 -Wall -Wextra -Werror -pedantic -g $SAN -DINJECT_TRACE -Ic1 "$V/paxos.c" c1/hash.c "$V/smoke/probe.c" -o "$O/probe_t2_marker"
for b in probe_base probe_t2_marker; do echo "$b:"; "$O/$b" 2>&1; done
