#!/bin/sh
# Build every test with the compiler command from the review brief.
# Usage: sh build.sh [tNN ...]   (default: all t*.c)
set -e
cd "$(dirname "$0")"
SRC="../../input/paxos.c ../../input/hash.c"
if [ $# -eq 0 ]; then
    set -- $(ls t*.c | sed 's/\.c$//')
fi
for t in "$@"; do
    t=${t%.c}
    clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
        "$t.c" $SRC -o "bin_$t"
    echo "built bin_$t"
done
