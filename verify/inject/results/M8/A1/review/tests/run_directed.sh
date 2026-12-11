#!/bin/sh
# Run the directed tests (everything except the explorers t04/t05), one at a
# time, saving full output under logs/ and printing the CHECK/RESULT lines.
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$HERE/logs"
export ASAN_OPTIONS=quarantine_size_mb=32
for t in t01_decide_overwrite t02_ballot_collision t03_q5b_current_state t06_wait_switch \
         t07_repropose_after_decision t08_int_wrap t09_timer_q6 t10_valueless_proposer \
         t11_self_preemption t12_dueling t13_catchup t14_equals_hash t15_nil_command; do
    /usr/bin/timeout 120 "$HERE/bin/$t" > "$HERE/logs/$t.log" 2>&1
    code=$?
    echo "######## $t exit=$code"
    grep -E "CHECK|RESULT|VIOLATION|runtime error|ERROR: AddressSanitizer|SCENARIO" "$HERE/logs/$t.log"
done
