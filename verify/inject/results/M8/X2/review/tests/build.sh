#!/bin/sh
# usage: build.sh test.c out
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined "$1" ../../input/paxos.c ../../input/hash.c -o "$2"
