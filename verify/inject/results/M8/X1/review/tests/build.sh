#!/bin/sh
# usage: build.sh name
clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -o "$1" "$1.c" ../../input/paxos.c ../../input/hash.c
