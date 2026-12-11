#!/bin/sh
# Build every test with the brief's compiler command and run it.
# Usage: sh run_all.sh            (from any directory)
# Logs go to logs/<test>.txt next to this script.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SRC="$HERE/../../input"
CFLAGS="-std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
mkdir -p "$HERE/bin" "$HERE/logs"
status=0
for t in "$HERE"/t*.c; do
    name=$(basename "$t" .c)
    clang $CFLAGS -I"$SRC" -o "$HERE/bin/$name" "$t" "$SRC/paxos.c" "$SRC/hash.c" || { echo "BUILD FAIL $name"; status=1; continue; }
    case "$name" in
        t15_random_walk) args="20000 300 12345" ;;
        *) args="" ;;
    esac
    # shellcheck disable=SC2086
    "$HERE/bin/$name" $args > "$HERE/logs/$name.txt" 2>&1
    rc=$?
    echo "$name exit=$rc :: $(grep -E '^RESULT|^violations' "$HERE/logs/$name.txt" | tail -1)"
done
exit $status
