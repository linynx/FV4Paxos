#!/bin/sh
# M7 (SPIN) for fault-injection variant C1, from the repository root:
#     sh verify/inject/spin/C1-pilot/run.sh                 # all groups: conf r51 r52 base verdict
#     sh verify/inject/spin/C1-pilot/run.sh conf r51        # only the named groups
#
# C1 (verify/inject/faults/C1): quorum is unanimity (`SuccessCount >= total`) in both proposer phases,
# Go and C changed identically.  Model edit: paxos.pml (a copy of verify/spin/paxos.pml) with
# `#ifdef FAULT_C1 #define MAJ 3 #endif` in front of the existing `#ifndef MAJ #define MAJ 2`; nothing
# else changed.  -DFAULT_C1 is therefore the same model as the existing -DMAJ=3.
#
# Groups
#   conf    Go exports of the FAULTY Go (verify/equiv test binary, overlay also maps server.go to the
#           variant) for S0 S1c S3 (S3 = pre-registered trigger) plus S3r and S2a, run directly (each
#           below 30 MB RSS), then pan dumps of the model with -DFAULT_C1 and tools/conformance.py
#           (states, edges, depth, terminals, two-successor deliveries, local transition relation).
#           Sensitivity: the unmodified model against the C1 export and the C1 model against the BASE
#           export on S0 must both FAIL.  Activation of the fault condition counted in every dump.
#   r51     R51 safety with history, all six assertions, -DFAULT_C1: S0 S1C S2A S3R, and if all four hold,
#           S1B S2C.
#   r52     R52 liveness row D+Q+W with RETRIES=2, -DFAULT_C1, as tools/live_matrix.py does (pan -a -f;
#           the weaker goal <> (done || exhausted) is run automatically when the row fails).  Extra:
#           row D+T+Q+W (timer forced while quiet) to tell "stuck with retries left" from "budget ran out"
#           once the timer is forced.  Trail of the failing row replayed with spin -t and on the Go
#           handlers: on the faulty Go (overlay maps server.go to the variant) and, as a control, on
#           the unmodified Go.
#   base    the same R51 runs and R52 rows without -DFAULT_C1 (calibration of this copy).
#   verdict write verify/inject/spin/C1-pilot/out/pilot-verdict/verdict.json and M7 evidence there.
#
# Resource rules: strictly sequential, nothing in the background; every pan goes through
# tools/one.sh, i.e. python3 verify/tools/run_capped.py --mem-gb 6 --time-s 600 (pan built with
# -DMEMLIM=4096).  A capped run is "did not finish".  Writes only under verify/inject/spin/C1-pilot/ and
# verify/inject/spin/C1-pilot/out/pilot-verdict/.
set -u
cd "$(dirname "$0")/../../../.." || exit 2
R=$(pwd)
D=verify/inject/spin/C1-pilot
F=verify/inject/faults/C1
RES=verify/inject/spin/C1-pilot/out/pilot-verdict
groups=${*:-conf r51 r52 base verdict}
mkdir -p $D/out $D/build/go $RES

one() { sh $D/tools/one.sh "$@"; }
conf() { python3 $D/tools/conformance.py "$@"; }
errs() { sed -n 's/.*errors: \([0-9]*\).*/\1/p' $D/out/$1.log | tail -1; }
fin() { grep -q 'run_capped: finished' $D/out/$1.log && echo yes || echo no; }
scn() { sed -n "s/^EQUIV_SCN .* $2=\([^ ]*\).*/\1/p" "$1" | tail -1; }   # field of the EQUIV_SCN line

{
	date -u "+run started %Y-%m-%dT%H:%M:%SZ (groups: $groups)"
	spin -V; cc --version | head -1; go version; python3 --version; uname -srm
	echo "git HEAD: $(git rev-parse HEAD 2>/dev/null) branch: $(git rev-parse --abbrev-ref HEAD 2>/dev/null)"
	echo "frozen directories, git status --porcelain (empty = clean): [$(git status --porcelain -- go_original c0 c1 fuzzing tests results verify/spin 2>/dev/null)]"
	shasum -a 256 go_original/pkg/paxos/server.go $F/server.go $F/go.diff $F/meta.json verify/spin/paxos.pml $D/paxos.pml
	echo "diff verify/spin/paxos.pml $D/paxos.pml:"
	diff verify/spin/paxos.pml $D/paxos.pml
} > $D/out/env_$(date -u +%Y%m%dT%H%M%S).txt 2>&1

for g in $groups; do
case $g in
conf)
	echo "== conf: Go exports of the faulty Go (C1), run directly"
	printf '{"Replace":{"%s":"%s","%s":"%s","%s":"%s"}}\n' \
		"$R/go_original/pkg/paxos/zz_equiv_s0_test.go" "$R/verify/equiv/equiv_s0_test.go" \
		"$R/go_original/pkg/paxos/zz_equiv_scen_test.go" "$R/verify/equiv/equiv_scen_test.go" \
		"$R/go_original/pkg/paxos/server.go" "$R/$F/server.go" > $D/build/go/overlay_equiv_C1.json
	# no -cover: with coverage on, go 1.25.1 ignores the server.go overlay (verify/inject/methods/M5.md)
	( cd go_original && go test -c -overlay "$R/$D/build/go/overlay_equiv_C1.json" -o "$R/$D/build/go/equiv_C1.test" ./pkg/paxos ) \
		> $D/out/go_build.log 2>&1 || { echo "Go build failed"; exit 2; }
	go tool nm $D/build/go/equiv_C1.test | grep -q 'paxos\.injectHit' \
		&& echo "overlay applied: paxos.injectHit is in the test binary" | tee -a $D/out/go_build.log \
		|| { echo "overlay NOT applied (no injectHit symbol)"; exit 2; }
	for s in S0 S1c S3 S3r S2a; do
		rm -f $D/out/go_${s}_C1.inject_hit
		INJECT_TRACE_FILE="$R/$D/out/go_${s}_C1.inject_hit" EQUIV_SCENARIO=$s EQUIV_MODE=full EQUIV_OUT="$R/$D/out/${s}_go_C1.txt" \
			$D/build/go/equiv_C1.test -test.run '^TestEquivScenario$' -test.count=1 -test.timeout=20m \
			> $D/out/go_${s}_C1.search.log 2>&1 || { echo "Go export $s failed"; exit 2; }
		echo "$s Go export (C1): $(grep '^EQUIV_SCN ' $D/out/go_${s}_C1.search.log | cut -c1-200) ... Go marker fired: $([ -f $D/out/go_${s}_C1.inject_hit ] && echo yes || echo no)"
	done
	echo "== conf: model dumps with -DFAULT_C1 (capped) and comparison"
	for s in S0 S1C S3 S3R S2A; do
		DUMP=1 one c1_conf_$s "-D$s -DDUMP -DFAULT_C1" "-DSAFETY -DPRINTF" -m10000 > /dev/null
	done
	for s in S0 S1c S3 S3r S2a; do
		S=$(echo $s | tr a-z A-Z); L=$D/out/go_${s}_C1.search.log
		extra=""
		[ $S = S1C ] && extra="--root-equals-terminal-of $D/build/c1_conf_S0/dump.txt"
		[ $S = S2A ] && extra="--iv1 v2"
		# shellcheck disable=SC2086
		conf $D/build/c1_conf_$S/dump.txt --go $D/out/${s}_go_C1.txt --expect-states "$(scn $L states)" --expect-edges "$(scn $L edges)" \
			--expect-depth "$(scn $L max_depth)" --expect-terminals "$(scn $L terminal)" \
			--expect-two "$(scn $L two_successor_handler_events)" --expect-local "$(scn $L distinct_local)" $extra --list-terminals \
			> $D/out/c1_conf_$S.conf.txt
		echo "$S: $(tail -n 1 $D/out/c1_conf_$S.conf.txt)"
	done
	python3 $D/tools/activation.py $D/build/c1_conf_S0/dump.txt $D/build/c1_conf_S1C/dump.txt $D/build/c1_conf_S3/dump.txt \
		$D/build/c1_conf_S3R/dump.txt $D/build/c1_conf_S2A/dump.txt | tee $D/out/c1_conf_activation.txt
	echo "== conf: sensitivity (both must FAIL)"
	DUMP=1 one base_conf_S0 "-DS0 -DDUMP" "-DSAFETY -DPRINTF" -m10000 > /dev/null
	conf $D/build/base_conf_S0/dump.txt --go $D/out/S0_go_C1.txt > $D/out/sensitivity_BASEmodel_vs_C1go_S0.conf.txt
	echo "unmodified model vs C1 Go export, S0: $(tail -n 1 $D/out/sensitivity_BASEmodel_vs_C1go_S0.conf.txt)"
	conf $D/build/c1_conf_S0/dump.txt --go verify/equiv/out/s0_go.txt > $D/out/sensitivity_C1model_vs_BASEgo_S0.conf.txt
	echo "C1 model vs BASE Go export (verify/equiv/out/s0_go.txt), S0: $(tail -n 1 $D/out/sensitivity_C1model_vs_BASEgo_S0.conf.txt)"
	;;
r51)
	echo "== r51: safety with history, -DFAULT_C1"
	failed=""
	for s in S0 S1C S2A S3R; do
		one c1_r51_$s "-D$s -DHIST -DFAULT_C1" "-DSAFETY" -m10000 | grep -E 'errors|run_capped|stored'
		[ "$(fin c1_r51_$s)" = yes ] && [ "$(errs c1_r51_$s)" = 0 ] || failed="$failed $s"
	done
	if [ -z "$failed" ]; then
		echo "S0 S1C S2A S3R hold: running S1B and S2C"
		for s in S1B S2C; do
			one c1_r51_$s "-D$s -DHIST -DFAULT_C1" "-DSAFETY" -m10000 | grep -E 'errors|run_capped|stored'
		done
	else
		echo "failing or unfinished among the first four:$failed (S1B, S2C not run)"
	fi
	;;
r52)
	echo "== r52: liveness row D+Q+W (required) and D+T+Q+W (extra), RETRIES=2, -DFAULT_C1"
	python3 $D/tools/live_matrix.py 2 --rows DQW,DTQW --extra "-DFAULT_C1" --prefix c1_r52
	cat $D/out/c1_r52_matrix_r2.md
	# replay the deciding trail of every failing row: spin -t, activation count, Go (faulty, then unmodified)
	for n in $(sed -n 's/.*| \*\*FAILS\*\* | \([^ |]*\) |.*/\1/p' $D/out/c1_r52_matrix_r2.md); do
		echo "-- trail $n"
		sh $D/tools/replay.sh $n "-DLIVE -DDUMP -DRETRIES=2 -DFAULT_C1 -DONLYQUIET -DPREM_A3 $(case $n in *DTQW*) echo -DPREM_A2;; esac)" > /dev/null
		cat $D/out/$n.trace.txt
		python3 $D/tools/activation.py $D/out/$n.replay.txt | tee $D/out/$n.activation.txt
		SERVER_GO="$R/$F/server.go" TAG=go_C1 sh $D/tools/go_replay.sh $n $n 0 v1 - -
		TAG=go_BASE sh $D/tools/go_replay.sh $n $n 0 v1 - -
	done
	;;
base)
	echo "== base: the same runs without -DFAULT_C1 (calibration of this copy)"
	for s in S0 S1C S2A S3R S1B S2C; do
		one base_r51_$s "-D$s -DHIST" "-DSAFETY" -m10000 | grep -E 'errors|run_capped|stored'
	done
	python3 $D/tools/live_matrix.py 2 --rows DQW,DTQW --prefix base_r52
	cat $D/out/base_r52_matrix_r2.md
	;;
verdict)
	python3 $D/tools/verdict.py
	;;
*)
	echo "unknown group $g"
	;;
esac
done
exit 0
