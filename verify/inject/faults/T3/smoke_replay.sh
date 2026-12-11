#!/bin/sh
# usage: verify/inject/faults/T3/smoke_replay.sh [out_dir]   (run from repo root)
# Adapted from verify/reference/replay.sh: replays the six fixed scenarios of
# tests/scenarios.txt on unmodified Go and on the T3 C variant (ASan, UBSan,
# -DINJECT_TRACE), then compares the traces and reports the marker count.
set -e
R=$(pwd)
V="$R/verify/inject/faults/T3"
FX="$R/tests/scenarios.txt"
OUT=${1:-$(mktemp -d "${TMPDIR:-/tmp}/t3_smoke.XXXXXX")}
mkdir -p "$OUT"

printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$OUT/overlay.json"
( cd "$R/go_original" && PAXOS_TRACE_FIXTURE="$FX" go test -overlay "$OUT/overlay.json" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) | grep '^PAXOS_TRACE' > "$OUT/go.trace"

cat > "$OUT/inject_count.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
__attribute__((weak)) unsigned long inject_hit_count;
__attribute__((destructor)) static void inject_report(void)
{
    const char *path = getenv("INJECT_TRACE_FILE");
    if (path == NULL || path[0] == '\0') {
        return;
    }
    FILE *file = fopen(path, "w");
    if (file == NULL) {
        return;
    }
    fprintf(file, "%lu\n", inject_hit_count);
    fclose(file);
}
EOF

clang -std=c11 -Wall -Wextra -Werror -pedantic -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -DINJECT_TRACE -I"$R/c1" "$V/paxos.c" "$R/c1/hash.c" "$R/tests/trace_format.c" "$R/tests/trace.c" \
    "$OUT/inject_count.c" -o "$OUT/trace"

rm -f "$OUT/c.hits"
set +e
INJECT_TRACE_FILE="$OUT/c.hits" PAXOS_TRACE_FIXTURE="$FX" "$OUT/trace" "$FX" > "$OUT/c.stdout" 2> "$OUT/c.stderr"
RC=$?
set -e
grep '^PAXOS_TRACE' "$OUT/c.stdout" > "$OUT/c.trace" || true

SAN=clean
if grep -q -E 'ERROR: AddressSanitizer|runtime error:|ERROR: LeakSanitizer' "$OUT/c.stderr"; then
    SAN=REPORTED
fi
HITS=$(cat "$OUT/c.hits" 2>/dev/null || echo missing)
if cmp -s "$OUT/go.trace" "$OUT/c.trace"; then CMP=IDENTICAL; else CMP=DIFFER; fi
echo "T3: out=$OUT go_lines=$(wc -l < "$OUT/go.trace" | tr -d ' ') c_lines=$(wc -l < "$OUT/c.trace" | tr -d ' ') $CMP c_exit=$RC sanitizers=$SAN inject_hits=$HITS go_sha=$(shasum -a 256 "$OUT/go.trace" | cut -c1-16) c_sha=$(shasum -a 256 "$OUT/c.trace" | cut -c1-16)"
