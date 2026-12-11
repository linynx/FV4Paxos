#!/bin/sh
# Adapted from verify/reference/replay.sh for fault variant A3.
# usage: replay.sh <output dir> [fixture] [tag]
#   fixture defaults to tests/scenarios.txt, tag to A3.
#   C_SOURCE overrides the C file (default: the variant's paxos.c; use c1/paxos.c for BASE).
#   The Go side uses go_original/ unchanged unless the variant directory holds server.go.
# Writes only into <output dir>. Light: one go test of the trace oracle and one ASan/UBSan C run.
set -eu
V=$(cd "$(dirname "$0")/.." && pwd)
R=$(cd "$V/../../../.." && pwd)
OUT=$1
FX=${2:-$R/tests/scenarios.txt}
TAG=${3:-A3}
CSRC=${C_SOURCE:-$V/paxos.c}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)

if [ -f "$V/server.go" ]; then
  printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go","%s/go_original/pkg/paxos/server.go":"%s/server.go"}}' "$R" "$R" "$R" "$V" > "$OUT/overlay.json"
else
  printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$OUT/overlay.json"
fi

rm -f "$OUT/$TAG.go.hit" "$OUT/$TAG.c.hits"
set +e
( cd "$R/go_original" && INJECT_TRACE_FILE="$OUT/$TAG.go.hit" PAXOS_TRACE_FIXTURE="$FX" \
    go test -overlay "$OUT/overlay.json" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) \
  > "$OUT/$TAG.go.out" 2>&1
GO_RC=$?
set -e
grep '^PAXOS_TRACE' "$OUT/$TAG.go.out" > "$OUT/$TAG.go.trace" || true

clang -std=c11 -Wall -Wextra -Werror -pedantic -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  -DINJECT_TRACE -I"$R/c1" "$CSRC" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" "$V/smoke/hitcount.c" \
  -o "$OUT/$TAG.trace.bin"
set +e
INJECT_TRACE_FILE="$OUT/$TAG.c.hits" ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=print_stacktrace=1 \
  "$OUT/$TAG.trace.bin" "$FX" > "$OUT/$TAG.c.out" 2> "$OUT/$TAG.c.err"
C_RC=$?
set -e
grep '^PAXOS_TRACE' "$OUT/$TAG.c.out" > "$OUT/$TAG.c.trace" || true

if grep -q -e 'AddressSanitizer' -e 'runtime error' -e 'UndefinedBehaviorSanitizer' "$OUT/$TAG.c.err"; then
  SAN=REPORT
else
  SAN=clean
fi
if cmp -s "$OUT/$TAG.go.trace" "$OUT/$TAG.c.trace"; then
  CMP=IDENTICAL
else
  CMP=DIFFER
fi
diff "$OUT/$TAG.go.trace" "$OUT/$TAG.c.trace" > "$OUT/$TAG.diff" || true
GO_HIT=no
[ -f "$OUT/$TAG.go.hit" ] && GO_HIT=yes
C_HITS=absent
[ -f "$OUT/$TAG.c.hits" ] && C_HITS=$(cat "$OUT/$TAG.c.hits")
echo "$TAG: go_rc=$GO_RC c_rc=$C_RC go_lines=$(wc -l < "$OUT/$TAG.go.trace" | tr -d ' ') c_lines=$(wc -l < "$OUT/$TAG.c.trace" | tr -d ' ') $CMP diff_lines=$(grep -c '^[<>]' "$OUT/$TAG.diff" || true) sanitizer=$SAN c_stderr_bytes=$(wc -c < "$OUT/$TAG.c.err" | tr -d ' ') c_marker_hits=$C_HITS go_marker_file=$GO_HIT"
