#!/bin/sh
# Build one test with the compiler command from REVIEW_BRIEF.md.
# usage: ./build.sh hNN_name   (run from output/tests)
set -e
name="$1"
mkdir -p build
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  -I../../input -o "build/$name" "$name.c" ../../input/paxos.c ../../input/hash.c
