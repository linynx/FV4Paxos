#!/bin/sh
# usage: verify/inject/faults/X2/replay.sh <absolute fixture> <tag> <absolute output dir>   (run from repo root)
# Adapted from verify/reference/replay.sh: Go is go_original unchanged (X2 is C only),
# C is verify/inject/faults/X2/paxos.c with c1/paxos.h and c1/hash.c. All outputs go to <output dir>.
set -e
R=$(pwd); FX=$1; TAG=$2; OUT=$3
V="$R/verify/inject/faults/X2"
mkdir -p "$OUT"
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go"}}' "$R" "$R" > "$OUT/overlay.json"
( cd go_original && PAXOS_TRACE_FIXTURE="$FX" go test -overlay "$OUT/overlay.json" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) | grep '^PAXOS_TRACE' > "$OUT/$TAG.go.trace"
cat > "$OUT/inject_count.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>

__attribute__((weak)) unsigned long inject_hit_count;

__attribute__((destructor)) static void inject_count_write(void)
{
    const char *path = getenv("INJECT_TRACE_FILE");
    if (path == NULL || *path == '\0') {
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
CFLAGS="-std=c11 -Wall -Wextra -Werror -pedantic -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Ic1"
clang $CFLAGS "$V/paxos.c" c1/hash.c tests/trace_format.c tests/trace.c -o "$OUT/trace"
clang $CFLAGS -DINJECT_TRACE "$V/paxos.c" c1/hash.c tests/trace_format.c tests/trace.c "$OUT/inject_count.c" -o "$OUT/trace_inject"
set +e
PAXOS_TRACE_FIXTURE="$FX" "$OUT/trace" "$FX" > "$OUT/$TAG.c.raw" 2> "$OUT/$TAG.c.stderr"
C_RC=$?
rm -f "$OUT/$TAG.hits"
PAXOS_TRACE_FIXTURE="$FX" INJECT_TRACE_FILE="$OUT/$TAG.hits" "$OUT/trace_inject" "$FX" > "$OUT/$TAG.c_inject.raw" 2> "$OUT/$TAG.c_inject.stderr"
CI_RC=$?
set -e
grep '^PAXOS_TRACE' "$OUT/$TAG.c.raw" > "$OUT/$TAG.c.trace" || true
grep '^PAXOS_TRACE' "$OUT/$TAG.c_inject.raw" > "$OUT/$TAG.c_inject.trace" || true
SAN=clean
if grep -q -E 'AddressSanitizer|UndefinedBehaviorSanitizer|runtime error|LeakSanitizer' "$OUT/$TAG.c.stderr" "$OUT/$TAG.c_inject.stderr"; then SAN=REPORT; fi
HITS=$(cat "$OUT/$TAG.hits" 2>/dev/null || echo none)
echo "$TAG: go_lines=$(wc -l < "$OUT/$TAG.go.trace") c_lines=$(wc -l < "$OUT/$TAG.c.trace") $(cmp -s "$OUT/$TAG.go.trace" "$OUT/$TAG.c.trace" && echo IDENTICAL || echo DIFFER) c_rc=$C_RC c_inject_rc=$CI_RC plain_vs_inject=$(cmp -s "$OUT/$TAG.c.trace" "$OUT/$TAG.c_inject.trace" && echo same || echo different) sanitizer=$SAN inject_hits=$HITS"
