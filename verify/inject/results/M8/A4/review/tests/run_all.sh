#!/bin/sh
# Build every test with the brief's compiler command and run them one at a
# time (never in parallel). Logs go to build/<name>.log (explore runs are also
# copied to build/explore_<profile>.log).
# Exit codes: 0 property held, 1 violation demonstrated, 2 harness error,
# anything else = crash / sanitizer abort.
cd "$(dirname "$0")"
export ASAN_OPTIONS=quarantine_size_mb=16
run() {
  name="$1"; shift
  ./build.sh "$name" || { echo "$name: BUILD FAILED"; return; }
  /usr/bin/timeout 600 /usr/bin/time -l "./build/$name" "$@" > "build/$name.log" 2> "build/$name.time"
  rc=$?
  rss=$(awk '/maximum resident set size/ {print int($1/1048576) " MiB"}' "build/$name.time")
  printf '%-48s exit=%s maxrss=%s  %s\n' "$name $*" "$rc" "$rss" "$(grep -E '^RESULT' "build/$name.log")"
}
run h01_q2a_two_proposers_same_ballot
run h02_q2b_learned_disagreement
run h03_q4_agreed_value_overwritten
run h04_q2a_single_proposer_reuses_ballot
run h08_q3_nil_command_mid_round
run h09_q1_int64_boundary 100
run h10_q6_timer_always_enabled
run h11_q7_single_proposer_fair_schedule 20
run h12_q7_adversarial_successor_choice 1000
run h13_q7_nil_node_never_catches_up 1000
run h14_q8_dueling_proposers 1000
run h15_q8_single_proposer_self_preemption 1000
run u01_unusual_behaviours
run explore 10000 300 7;          cp build/explore.log build/explore_default.log
run explore 3000 300 11 nilcmd;   cp build/explore.log build/explore_nilcmd.log
run explore 2000 1500 23;         cp build/explore.log build/explore_long.log
run explore 10000 300 31 unique;  cp build/explore.log build/explore_unique.log
