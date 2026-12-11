#!/bin/sh
# M7 (SPIN) for fault variant B4, from the repository root:
#     sh verify/inject/spin/B4-pilot/run.sh                  # all groups, in this order
#     sh verify/inject/spin/B4-pilot/run.sh go conf ...      # only the named groups
# Groups:
#   go     Go exports of the FAULTY Go code (go test -overlay maps server.go to
#          verify/inject/faults/B4/server.go) for S0, S1c, S3, S3r: small scenarios, run directly
#   conf   model (-DFAULT_B4) dumps of S0, S1c, S3, S3r and tools/conformance.py against those exports;
#          plus the unmodified model (no -DFAULT_B4) on S3r: must give the BASE counts 1,114 / 2,989
#   probe  activation probe (-DACTPROBE, pan -c0): number of explored transitions at which the Go
#          marker condition holds (accept phase, AcceptResponse of another session)
#   r51    R51 safety with history, all six assertions: S0 S1C S2A S3R S1B S2C; per-property counts
#          (-c0) and shortest trails where it fails; trails replayed on the faulty and on the BASE Go code
#   r52    R52 liveness row D+Q+W, RETRIES=2, on B4 and (calibration) on the unmodified model
# Resource rules: strictly sequential, nothing in the background; every pan goes through
# verify/tools/run_capped.py --mem-gb 6 --time-s 600 (tools/one.sh), pan compiled with -DMEMLIM=4096.
# Writes only under verify/inject/spin/B4-pilot/ (build/, out/).
set -u
cd "$(dirname "$0")/../../../.." || exit 1
R=$(pwd)
D=verify/inject/spin/B4-pilot
ONE="sh $D/tools/one.sh"
REPLAY="sh $D/tools/replay.sh"
CONF="python3 $D/tools/conformance.py"
GOREPLAY="sh $D/tools/go_replay.sh"
F="-DFAULT_B4"
groups=${*:-go conf probe r51 r52}
mkdir -p $D/out $D/build

for g in $groups; do
case $g in
go)
	{
		date -u "+go group started %Y-%m-%dT%H:%M:%SZ"
		go version
		shasum -a 256 go_original/pkg/paxos/server.go verify/inject/faults/B4/server.go verify/equiv/equiv_scen_test.go verify/equiv/equiv_s0_test.go
	} > $D/out/go_env.txt 2>&1
	printf '{"Replace":{"%s/go_original/pkg/paxos/zz_equiv_s0_test.go":"%s/verify/equiv/equiv_s0_test.go","%s/go_original/pkg/paxos/zz_equiv_scen_test.go":"%s/verify/equiv/equiv_scen_test.go","%s/go_original/pkg/paxos/server.go":"%s/verify/inject/faults/B4/server.go"}}\n' \
		"$R" "$R" "$R" "$R" "$R" "$R" > $D/build/overlay_equiv_B4.json
	( cd go_original && go test -c -vet=off -overlay "$R/$D/build/overlay_equiv_B4.json" -o "$R/$D/build/equiv_B4.test" ./pkg/paxos ) \
		> $D/out/go_build.log 2>&1 || { echo "Go build failed"; cat $D/out/go_build.log; exit 2; }
	for s in S0 S1c S3 S3r; do
		rm -f $D/out/${s}_go.inject_hit
		( cd go_original && INJECT_TRACE_FILE="$R/$D/out/${s}_go.inject_hit" EQUIV_SCENARIO=$s EQUIV_MODE=full EQUIV_OUT="$R/$D/out/${s}_go.txt" \
			/usr/bin/time -l "$R/$D/build/equiv_B4.test" -test.run '^TestEquivScenario$' -test.count=1 -test.timeout=20m ) \
			> $D/out/${s}_go_search.log 2>&1 || { echo "Go search $s failed"; exit 2; }
		if [ -f $D/out/${s}_go.inject_hit ]; then m="FIRED"; else m="not fired"; fi
		echo "GO_MARKER $s $m" >> $D/out/${s}_go_search.log
		echo "[go $s] $(grep '^EQUIV_SCN ' $D/out/${s}_go_search.log | sed 's/ expanded.*distinct_local=/ ... distinct_local=/;s/ local_two.*//') marker=$m"
	done
	;;
conf)
	DUMP=1 $ONE c_S0_dump  "-DS0 -DDUMP $F"  "-DSAFETY -DPRINTF" -m10000
	DUMP=1 $ONE c_S1C_dump "-DS1C -DDUMP $F" "-DSAFETY -DPRINTF" -m10000
	DUMP=1 $ONE c_S3_dump  "-DS3 -DDUMP $F"  "-DSAFETY -DPRINTF" -m10000
	DUMP=1 $ONE c_S3R_dump "-DS3R -DDUMP $F" "-DSAFETY -DPRINTF" -m10000
	# reference numbers: S0, S1c, S3 as BASE (verify/spin/RESULTS.md section 3; the fault cannot be
	# activated there); S3r from the faulty Go search (out/S3r_go_search.log)
	$CONF $D/build/c_S0_dump/dump.txt --go $D/out/S0_go.txt --expect-states 883 --expect-edges 2842 \
		--expect-depth 16 --expect-terminals 1 --expect-two 144 --expect-local 211 --list-terminals > $D/out/c_S0.conf.txt
	$CONF $D/build/c_S1C_dump/dump.txt --go $D/out/S1c_go.txt --expect-states 847 --expect-edges 2746 --expect-depth 16 \
		--expect-terminals 1 --expect-local 176 --root-equals-terminal-of $D/build/c_S0_dump/dump.txt --list-terminals > $D/out/c_S1C.conf.txt
	$CONF $D/build/c_S3_dump/dump.txt --go $D/out/S3_go.txt --expect-states 23 --expect-edges 33 --expect-depth 11 \
		--expect-terminals 3 --expect-two 4 --expect-local 19 --list-terminals > $D/out/c_S3.conf.txt
	gs=$(sed -n 's/^EQUIV_SCN .* states=\([0-9]*\) .*/\1/p' $D/out/S3r_go_search.log)
	ge=$(sed -n 's/^EQUIV_SCN .* edges=\([0-9]*\) .*/\1/p' $D/out/S3r_go_search.log)
	gd=$(sed -n 's/^EQUIV_SCN .* max_depth=\([0-9]*\) .*/\1/p' $D/out/S3r_go_search.log)
	gt=$(sed -n 's/^EQUIV_SCN .* terminal=\([0-9]*\) .*/\1/p' $D/out/S3r_go_search.log)
	gl=$(sed -n 's/^EQUIV_SCN .* distinct_local=\([0-9]*\) .*/\1/p' $D/out/S3r_go_search.log)
	$CONF $D/build/c_S3R_dump/dump.txt --go $D/out/S3r_go.txt --expect-states "$gs" --expect-edges "$ge" --expect-depth "$gd" \
		--expect-terminals "$gt" --expect-local "$gl" > $D/out/c_S3R.conf.txt
	for s in S0 S1C S3 S3R; do echo "[conf $s] $(tail -n 1 $D/out/c_$s.conf.txt)"; done
	# the copied model without -DFAULT_B4 is the BASE model: S3r counts of verify/spin/RESULTS.md (1,114 / 2,990)
	$ONE base_S3R "-DS3R" "-DSAFETY" -m10000
	;;
probe)
	for s in S0 S1C S2A S3R S1B S2C; do
		$ONE probe_$s "-D$s $F -DACTPROBE" "-DSAFETY" -m10000 -c0
	done
	# the liveness model of R52 (RETRIES=2, ONLYQUIET), claim switched off: every reachable state
	$ONE probe_LIVE_r2_Q "-DLIVE -DRETRIES=2 -DONLYQUIET $F -DACTPROBE" "-DSAFETY -DNOCLAIM" -m100000 -c0
	;;
r51)
	for s in S0 S1C S2A S3R S1B S2C; do
		$ONE r51_${s}_all "-D$s -DHIST $F" "-DSAFETY" -m10000
	done
	# per-property counts on the scenarios that fail (all violations counted, -c0)
	for s in S3R S1B; do
		if grep -q "errors: [1-9]" $D/out/r51_${s}_all.log; then
			for p in 1 2 3 4 5 6; do
				$ONE r51_${s}_p$p "-D$s -DHIST $F -DPROPSEL=$p" "-DSAFETY" -m10000 -c0
			done
		fi
	done
	# trails: the first counterexample of every failing all-property run, and the shortest ones
	# (iterative shortening -DREACH -i) for properties 6 and 5 on S3R and S1B
	for s in S3R S1B; do
		if grep -q "errors: [1-9]" $D/out/r51_${s}_all.log; then
			$REPLAY r51_${s}_all "-D$s -DHIST $F" > /dev/null
			for p in 6 5; do
				if grep -q "errors: [1-9]" $D/out/r51_${s}_p$p.log; then
					$ONE r51_${s}_p${p}_shortest "-D$s -DHIST $F -DPROPSEL=$p" "-DSAFETY -DREACH" -i -m10000
					$REPLAY r51_${s}_p${p}_shortest "-D$s -DHIST $F -DPROPSEL=$p" > /dev/null
				fi
			done
		fi
	done
	# Go replays (tests/go_oracle_test.go through go test -overlay) on the faulty Go and on BASE
	for n in r51_S3R_p6_shortest r51_S3R_p5_shortest r51_S1B_p6_shortest r51_S1B_p5_shortest r51_S3R_all r51_S1B_all; do
		if [ -f $D/out/$n.replay.txt ]; then
			$GOREPLAY $n $n 0 v1 - - B4 --safety | sed "s/^/[$n B4] /"
			$GOREPLAY $n $n 0 v1 - - BASE --safety | sed "s/^/[$n BASE] /"
		fi
	done
	;;
r52)
	python3 $D/tools/live_row.py r52_r2_DQW 2 "$F"
	python3 $D/tools/live_row.py base_r52_r2_DQW 2 ""
	;;
*)
	echo "unknown group $g"
	;;
esac
done
python3 $D/tools/summary.py > $D/out/summary.md
echo "summary: $D/out/summary.md"
