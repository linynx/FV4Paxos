#!/bin/sh
# Rebuild and run every check. Logs go to out_*.txt next to this script.
# Usage: sh run_all.sh          quick checks (about 2 minutes)
#        sh run_all.sh --long   also the long exploration runs (about 13 minutes,
#                               one process at a time, ~510 MB peak RSS)
cd "$(dirname "$0")"
sh build.sh >/dev/null || exit 1
r() { # name, args...
    n=$1; shift
    log="out_${n}${LOGSUFFIX}.txt"
    ./bin_$n "$@" > "$log" 2>&1
    echo "$n $* -> exit $? ($(grep -hE 'SUMMARY|RESULT' "$log" | head -1))"
}
LOGSUFFIX=_ptr  r t01_timer_frees_input ptr
LOGSUFFIX=_hash r t01_timer_frees_input hash
LOGSUFFIX=_free r t01_timer_frees_input free
LOGSUFFIX=_ptr  r t02_successors_share_buffer ptr
LOGSUFFIX=_free r t02_successors_share_buffer free
LOGSUFFIX=      r t03_last_response_uaf
LOGSUFFIX=_timer r t03_last_response_uaf timer
LOGSUFFIX=      r t04_branch_double_count_decide
LOGSUFFIX=      r t05_branch_two_values_chosen
for t in t08_nil_node_never_recovers t09_single_proposer_preempts_itself t10_dueling_proposers \
         t11_fair_single_proposer_learns t12_same_ballot_two_proposers t13_equals_hash_mismatch \
         t14_ballot_wraparound t15_decide_handler_and_retry t16_copy_drops_outbox; do
    LOGSUFFIX= r $t
done
export ASAN_OPTIONS=quarantine_size_mb=8
LOGSUFFIX=_bfs_1--_100_0 r t06_explore bfs 1-- 100 0 3000000
LOGSUFFIX=_bfs_---_111_0 r t06_explore bfs --- 111 0 100000
if [ "$1" = "--long" ]; then
    LOGSUFFIX=_bfs_1-2_101_0 r t06_explore bfs 1-2 101 0 3000000
    LOGSUFFIX=_bfs_1--_200_0 r t06_explore bfs 1-- 200 0 3000000
    LOGSUFFIX=_bfs_-1-_010_1 r t06_explore bfs -1- 010 1 3000000
    LOGSUFFIX=_rand_12-_220_0 r t06_explore random 12- 220 0 15000 7 200
    LOGSUFFIX=_rand_121_222_1 r t06_explore random 121 222 1 8000 11 250
    MUTANT=1 LOGSUFFIX=_mutant_rand r t06_explore random 12- 220 0 300 1 200
fi
