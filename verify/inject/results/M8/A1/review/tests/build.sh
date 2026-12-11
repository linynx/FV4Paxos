#!/bin/sh
# Build every test with the compiler command from REVIEW_BRIEF.md.
# Run from anywhere; paths are resolved relative to this script.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
IN="$HERE/../../input"
mkdir -p "$HERE/bin"
for src in "$HERE"/t*.c; do
    name=$(basename "$src" .c)
    clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
        "$src" "$IN/paxos.c" "$IN/hash.c" -o "$HERE/bin/$name"
    echo "built bin/$name"
done
