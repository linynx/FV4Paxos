#!/bin/sh
# usage: ./build.sh name   (run from output/tests)
set -e
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -I../../input "$1.c" ../../input/paxos.c ../../input/hash.c -o "$1"
