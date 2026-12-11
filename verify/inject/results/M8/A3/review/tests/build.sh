#!/bin/sh
# Build one test with the compiler command from the brief.
# usage: ./build.sh t_name   (run from output/tests)
set -e
mkdir -p build
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I ../../input "$1.c" ../../input/paxos.c ../../input/hash.c -o "build/$1"
