#!/bin/sh
# Usage: sh build.sh tNN_name   (run from output/tests)
set -e
IN=../../input
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  -I"$IN" "$1.c" "$IN/paxos.c" "$IN/hash.c" -o "$1"
