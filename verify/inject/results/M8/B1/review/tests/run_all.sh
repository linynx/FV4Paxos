#!/bin/sh
# Builds and runs every check; run from output/tests. Output: run_all.log
set -e
for t in h01_dup_accept_response h02_dup_accept_request h03_split_learning h04_two_chosen \
         h05_dup_prepare_response h06_random_sim h07_timer_always_enabled h08_dueling_livelock \
         h09_single_proposer_eager_timer h10_single_proposer_liveness h11_ballot_wrap h12_nil_command \
         h13_same_ballot h14_equals_hash h15_decide_loss; do
  ./build.sh $t
done
{
for t in h01_dup_accept_response h02_dup_accept_request h03_split_learning h04_two_chosen \
         h05_dup_prepare_response h07_timer_always_enabled h11_ballot_wrap h12_nil_command \
         h13_same_ballot h14_equals_hash h15_decide_loss; do
  echo "=== $t"; ./$t
done
echo "=== h08_dueling_livelock 200"; ./h08_dueling_livelock 200
echo "=== h09_single_proposer_eager_timer 100"; ./h09_single_proposer_eager_timer 100
echo "=== h10_single_proposer_liveness 20"; ./h10_single_proposer_liveness 20
echo "=== h06_random_sim 0 20000 300 11 30"; ./h06_random_sim 0 20000 300 11 30
echo "=== h06_random_sim 1 20000 300 11 30"; ./h06_random_sim 1 20000 300 11 30
} > run_all.log 2>&1
grep -E "^===|RESULT|violated in|dup=" run_all.log
