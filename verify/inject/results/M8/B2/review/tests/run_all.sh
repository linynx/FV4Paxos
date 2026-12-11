#!/bin/sh
# Builds and runs every test. Run from output/tests: sh run_all.sh > run_all.log 2>&1
set -e
for t in t01_two_values_chosen t02_decision_overwritten_by_retry t03_command_after_decision \
         t05_single_proposer_liveness t06_dueling_livelock t07_retry_reuses_number t08_equals_hash \
         t09_nil_proposer_stutter t10_decide_sets_va_without_na t11_counter_wrap t04_random_explore; do
  sh build.sh "$t"
done
for t in t01_two_values_chosen t02_decision_overwritten_by_retry t03_command_after_decision \
         t07_retry_reuses_number t08_equals_hash t09_nil_proposer_stutter t10_decide_sets_va_without_na \
         t11_counter_wrap; do
  echo "===== $t"; ./"$t"; echo "exit=$?"
done
echo "===== t05_single_proposer_liveness 10"; ./t05_single_proposer_liveness 10; echo "exit=$?"
echo "===== t05_single_proposer_liveness 50"; ./t05_single_proposer_liveness 50 | tail -2; echo "exit=$?"
echo "===== t06_dueling_livelock 100"; ./t06_dueling_livelock 100; echo "exit=$?"
echo "===== t04_random_explore 20000 80"; ./t04_random_explore 20000 80; echo "exit=$?"
echo "===== t04_random_explore 20000 80 nocmd"; ./t04_random_explore 20000 80 nocmd; echo "exit=$?"
