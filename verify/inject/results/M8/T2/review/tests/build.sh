#!/bin/sh
# Build one test: ./build.sh NAME   (NAME.c -> build/NAME)
set -e
cd "$(dirname "$0")"
mkdir -p build
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  -o "build/$1" "$1.c" ../../input/paxos.c ../../input/hash.c
