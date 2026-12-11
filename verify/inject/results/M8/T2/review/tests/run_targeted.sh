#!/bin/sh
# Build every test with the brief's compiler command and run the scripted
# tests t01..t12; each output goes to logs/<name>.log.
set -u
cd "$(dirname "$0")"
mkdir -p logs build
export ASAN_OPTIONS=quarantine_size_mb=8
for t in t00_harness_selftest t01_dueling t02_timer_livelock t03_branch_trap t04_catchup t05_same_ballot \
         t06_decide_overwrite t07_after_decision t08_dropped_decide t09_dup_stale \
         t10_c_safety t11_deadlock t12_equals_hash explore exhaustive; do
  echo "clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -o build/$t $t.c ../../input/paxos.c ../../input/hash.c"
  ./build.sh "$t" || { echo "BUILD FAILED: $t"; exit 1; }
done
for t in t00_harness_selftest t01_dueling t02_timer_livelock t03_branch_trap t04_catchup t05_same_ballot \
         t06_decide_overwrite t07_after_decision t08_dropped_decide t09_dup_stale \
         t10_c_safety t11_deadlock t12_equals_hash; do
  ./build/$t > logs/$t.log 2>&1
  rc=$?
  echo "$t exit=$rc :: $(grep -E '^(VERDICT|RESULT|CHECK FAILED)' logs/$t.log | head -1)"
done
