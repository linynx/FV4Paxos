#!/bin/zsh
# Build and run the review tests.  Run from output/tests:
#   ./run_all.sh build | directed | random | exhaustive1 | exhaustive2 | exhaustive3 | exhaustive4
# (each group stays under ten minutes of wall-clock time)
# Every test is built with the brief's command (see build.sh) and run in the
# foreground under `timeout`; logs go to logs/<name>.log.
set -u
cd "$(dirname "$0")"
mkdir -p build logs
export ASAN_OPTIONS=quarantine_size_mb=32

TESTS=(t_same_ballot t_random_safety t_bounded_exhaustive t_decide_relabel t_retry_after_decide
       t_dup_accept_response t_overflow_boundary t_q6_enabled t_livelock t_successor_stall
       t_nil_sole_proposer t_sole_proposer_catchup t_equals_hash t_command_nil t_harness_selftest)

run() { # name timeout_s args...
    local name=$1 t=$2; shift 2
    local log="logs/${name}.log"
    { echo "\$ timeout $t ./build/${name%%@*} $*"; timeout "$t" "./build/${name%%@*}" "$@"; echo "exit=$?"; } > "$log" 2>&1
    printf '%-40s %s | %s\n' "$name" "$(tail -1 "$log")" "$(grep -m1 '^RESULT' "$log")"
}

case "${1:-}" in
build)
    for t in $TESTS; do ./build.sh "$t" || echo "BUILD FAILED: $t"; done ;;
directed)
    run t_harness_selftest 60
    run t_same_ballot 60
    run t_decide_relabel 60
    run t_retry_after_decide 60
    run t_dup_accept_response 60
    run t_overflow_boundary 60
    run t_command_nil 60
    run t_equals_hash 60
    run t_livelock 300 1000
    run t_successor_stall 300 1000
    run t_nil_sole_proposer 300 1000
    run t_sole_proposer_catchup 300 20
    run t_q6_enabled 500 5000 120 ;;
random)
    run t_random_safety 560 300000 200 20261210 ;;
exhaustive1)
    run t_bounded_exhaustive@120_T1D1X1 300 120 1 1 1 0 23 240 1
    run t_bounded_exhaustive@120_T2 300 120 2 0 0 0 23 240 1
    run t_bounded_exhaustive@121_T2 300 121 2 0 0 0 23 240 1
    run t_bounded_exhaustive@100_T1C1 300 100 1 0 0 1 23 240 1 ;;
exhaustive2)
    run t_bounded_exhaustive@120_T2X1 300 120 2 0 1 0 23 240 1
    run t_bounded_exhaustive@120_T2D1 300 120 2 1 0 0 23 240 1 ;;
exhaustive3)
    run t_bounded_exhaustive@120_T3 460 120 3 0 0 0 24 400 1 ;;
exhaustive4)
    run t_bounded_exhaustive@120_T1D1X1C1 300 120 1 1 1 1 23 240 1
    run t_bounded_exhaustive@100_T1C1D1 300 100 1 1 0 1 23 240 1 ;;
*)
    echo "usage: $0 build|directed|random|exhaustive1|exhaustive2|exhaustive3|exhaustive4"; exit 2 ;;
esac
