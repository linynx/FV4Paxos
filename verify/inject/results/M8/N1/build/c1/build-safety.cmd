clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined output/tests/safety.c input/paxos.c input/hash.c -o safety.bin
