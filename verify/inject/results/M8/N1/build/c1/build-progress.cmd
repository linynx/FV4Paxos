clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined output/tests/progress.c input/paxos.c input/hash.c -o progress.bin
