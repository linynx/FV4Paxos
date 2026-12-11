#!/bin/sh
# M7 (SPIN) for fault-injection variant B2, from the repository root:
#     sh verify/inject/spin/B2-pilot/run.sh                 # all groups: conf r51 r52 base verdict
#     sh verify/inject/spin/B2-pilot/run.sh conf r51        # only the named groups
#
# B2 (verify/inject/faults/B2): prepare-phase value adoption removed in Go and C.  The model edit is
# the single branch under -DFAULT_B2 in paxos.pml (a copy of verify/spin/paxos.pml).
#
# Groups
#   conf    Go exports of the FAULTY Go (equiv test binary, overlay maps server.go to the variant) for
#           S0 S1c S3 S3r, run directly (small; each well below 1 GB), then pan dumps of the model with
#           -DFAULT_B2 and tools/conformance.py (states, edges, depth, terminals, two-successor
#           deliveries, local transition relation).  Sensitivity: the unmodified model against the B2
#           export and the B2 model against the BASE export on S1c must both FAIL.
#   r51     R51 safety with history, all six assertions, -DFAULT_B2: S0 S1C S2A S3R, and if all four hold,
#           S1B S2C.  For every failing run: SPIN replay of the trail, per-property counts (-c0), a
#           shortest counterexample (-DREACH -i) for each violated property, and replays of those trails
#           on the faulty Go and, as a control, on the unmodified Go.
#   r52     R52 liveness row D+Q+W with RETRIES=2, -DFAULT_B2 (as tools/live_matrix.py does; the weaker
#           goal is run automatically when the row fails).
#   base    the same R51 runs and R52 row without -DFAULT_B2 (calibration of this copy: must be clean).
#   verdict write verify/inject/spin/B2-pilot/out/pilot-verdict/verdict.json and copy the evidence there.
#
# Resource rules: strictly sequential, nothing in the background; every pan goes through
# tools/one.sh, i.e. python3 verify/tools/run_capped.py --mem-gb 6 --time-s 600 (pan built with
# -DMEMLIM=4096).  A capped run is "did not finish".  Writes only under verify/inject/spin/B2-pilot/ and
# verify/inject/spin/B2-pilot/out/pilot-verdict/.
set -u
cd "$(dirname "$0")/../../../.." || exit 2
R=$(pwd)
D=verify/inject/spin/B2-pilot
F=verify/inject/faults/B2
RES=verify/inject/spin/B2-pilot/out/pilot-verdict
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
	diff verify/spin/paxos.pml $D/paxos.pml
} > $D/out/env_$(date -u +%Y%m%dT%H%M%S).txt 2>&1

for g in $groups; do
case $g in
conf)
	echo "== conf: Go exports of the faulty Go (B2), run directly"
	printf '{"Replace":{"%s":"%s","%s":"%s","%s":"%s"}}\n' \
		"$R/go_original/pkg/paxos/zz_equiv_s0_test.go" "$R/verify/equiv/equiv_s0_test.go" \
		"$R/go_original/pkg/paxos/zz_equiv_scen_test.go" "$R/verify/equiv/equiv_scen_test.go" \
		"$R/go_original/pkg/paxos/server.go" "$R/$F/server.go" > $D/build/go/overlay_equiv_B2.json
	# no -cover: with coverage on, go 1.25.1 ignores the server.go overlay (verify/inject/methods/M5.md)
	( cd go_original && go test -c -overlay "$R/$D/build/go/overlay_equiv_B2.json" -o "$R/$D/build/go/equiv_B2.test" ./pkg/paxos ) \
		> $D/out/go_build.log 2>&1 || { echo "Go build failed"; exit 2; }
	go tool nm $D/build/go/equiv_B2.test | grep -q 'paxos\.injectHit' \
		&& echo "overlay applied: paxos.injectHit is in the test binary" | tee -a $D/out/go_build.log \
		|| { echo "overlay NOT applied (no injectHit symbol)"; exit 2; }
	for s in S0 S1c S3 S3r; do
		rm -f $D/out/go_${s}_B2.inject_hit
		INJECT_TRACE_FILE="$R/$D/out/go_${s}_B2.inject_hit" EQUIV_SCENARIO=$s EQUIV_MODE=full EQUIV_OUT="$R/$D/out/${s}_go_B2.txt" \
			$D/build/go/equiv_B2.test -test.run '^TestEquivScenario$' -test.count=1 -test.timeout=20m \
			> $D/out/go_${s}_B2.search.log 2>&1 || { echo "Go export $s failed"; exit 2; }
		echo "$s Go export (B2): $(grep '^EQUIV_SCN ' $D/out/go_${s}_B2.search.log | cut -c1-160) ... Go marker fired: $([ -f $D/out/go_${s}_B2.inject_hit ] && echo yes || echo no)"
	done
	echo "== conf: model dumps with -DFAULT_B2 (capped) and comparison"
	for s in S0 S1C S3 S3R; do
		DUMP=1 one b2_conf_$s "-D$s -DDUMP -DFAULT_B2" "-DSAFETY -DPRINTF" -m10000 > /dev/null
	done
	for s in S0 S1c S3 S3r; do
		S=$(echo $s | tr a-z A-Z); L=$D/out/go_${s}_B2.search.log
		extra=""
		[ $S = S1C ] && extra="--root-equals-terminal-of $D/build/b2_conf_S0/dump.txt"
		# shellcheck disable=SC2086
		conf $D/build/b2_conf_$S/dump.txt --go $D/out/${s}_go_B2.txt --expect-states "$(scn $L states)" --expect-edges "$(scn $L edges)" \
			--expect-depth "$(scn $L max_depth)" --expect-terminals "$(scn $L terminal)" \
			--expect-two "$(scn $L two_successor_handler_events)" --expect-local "$(scn $L distinct_local)" $extra --list-terminals \
			> $D/out/b2_conf_$S.conf.txt
		echo "$S: $(tail -n 1 $D/out/b2_conf_$S.conf.txt)"
	done
	python3 $D/tools/activation.py $D/build/b2_conf_S0/dump.txt $D/build/b2_conf_S1C/dump.txt $D/build/b2_conf_S3/dump.txt \
		$D/build/b2_conf_S3R/dump.txt | tee $D/out/b2_conf_activation.txt
	echo "== conf: sensitivity (both must FAIL)"
	# BASE model dump with this copy (no -DFAULT_B2) on S1C, against the B2 export; and the B2 model against the BASE export
	DUMP=1 one base_conf_S1C "-DS1C -DDUMP" "-DSAFETY -DPRINTF" -m10000 > /dev/null
	conf $D/build/base_conf_S1C/dump.txt --go $D/out/S1c_go_B2.txt > $D/out/sensitivity_BASEmodel_vs_B2go_S1C.conf.txt
	echo "unmodified model vs B2 Go export, S1c: $(grep '^records only' $D/out/sensitivity_BASEmodel_vs_B2go_S1C.conf.txt); $(tail -n 1 $D/out/sensitivity_BASEmodel_vs_B2go_S1C.conf.txt)"
	conf $D/build/b2_conf_S1C/dump.txt --go verify/equiv/out/scen/S1c_go.txt > $D/out/sensitivity_B2model_vs_BASEgo_S1C.conf.txt
	echo "B2 model vs BASE Go export (verify/equiv/out/scen/S1c_go.txt), S1c: $(grep '^records only' $D/out/sensitivity_B2model_vs_BASEgo_S1C.conf.txt); $(tail -n 1 $D/out/sensitivity_B2model_vs_BASEgo_S1C.conf.txt)"
	;;
r51)
	echo "== r51: safety with history, -DFAULT_B2"
	failed=""
	for s in S0 S1C S2A S3R; do
		one b2_r51_$s "-D$s -DHIST -DFAULT_B2" "-DSAFETY" -m10000 | grep -E 'errors|run_capped|stored'
		[ "$(fin b2_r51_$s)" = yes ] && [ "$(errs b2_r51_$s)" = 0 ] || failed="$failed $s"
	done
	if [ -z "$failed" ]; then
		echo "S0 S1C S2A S3R hold: running S1B and S2C"
		for s in S1B S2C; do
			one b2_r51_$s "-D$s -DHIST -DFAULT_B2" "-DSAFETY" -m10000 | grep -E 'errors|run_capped|stored'
		done
		echo "S1B S2C run" > $D/out/b2_r51_large_ran.txt
	else
		echo "failing or unfinished among the first four:$failed (S1B, S2C not run)"
		rm -f $D/out/b2_r51_large_ran.txt
	fi
	for s in S0 S1C S2A S3R S1B S2C; do
		[ -f $D/out/b2_r51_$s.log ] || continue
		[ "$(errs b2_r51_$s)" = 0 ] && continue
		[ -z "$(errs b2_r51_$s)" ] && continue
		case $s in S2A|S2C) init="v1 v2 -" ;; *) init="v1 - -" ;; esac
		echo "-- $s fails: replay of the first trail"
		sh $D/tools/replay.sh b2_r51_$s "-D$s -DHIST -DFAULT_B2" > /dev/null
		tail -n 3 $D/out/b2_r51_$s.trace.txt
		python3 $D/tools/activation.py $D/out/b2_r51_$s.replay.txt
		# shellcheck disable=SC2086
		SERVER_GO="$R/$F/server.go" TAG=go_B2 CHECK=--safety sh $D/tools/go_replay.sh b2_r51_$s $s 0 $init
		# shellcheck disable=SC2086
		TAG=go_BASE CHECK=--safety sh $D/tools/go_replay.sh b2_r51_$s $s 0 $init
		echo "-- $s: all violations per property (-c0), one property per run"
		for p in 1 2 3 4 5 6; do
			one b2_r51_${s}_p$p "-D$s -DHIST -DFAULT_B2 -DPROPSEL=$p" "-DSAFETY" -m10000 -c0 | grep -E 'errors|run_capped'
		done
		for p in 1 2 3 4 5 6; do
			e=$(errs b2_r51_${s}_p$p)
			[ -n "$e" ] && [ "$e" != 0 ] || continue
			echo "-- $s property $p: shortest counterexample (-DREACH -i) and Go replays"
			one b2_r51_${s}_p${p}_shortest "-D$s -DHIST -DFAULT_B2 -DPROPSEL=$p" "-DSAFETY -DREACH" -i -m10000 | grep -E 'errors|run_capped|depth'
			sh $D/tools/replay.sh b2_r51_${s}_p${p}_shortest "-D$s -DHIST -DFAULT_B2 -DPROPSEL=$p" > /dev/null
			tail -n 2 $D/out/b2_r51_${s}_p${p}_shortest.trace.txt
			python3 $D/tools/activation.py $D/out/b2_r51_${s}_p${p}_shortest.replay.txt
			# shellcheck disable=SC2086
			SERVER_GO="$R/$F/server.go" TAG=go_B2 CHECK=--safety sh $D/tools/go_replay.sh b2_r51_${s}_p${p}_shortest $s 0 $init
			# shellcheck disable=SC2086
			TAG=go_BASE CHECK=--safety sh $D/tools/go_replay.sh b2_r51_${s}_p${p}_shortest $s 0 $init
		done
	done
	;;
r52)
	echo "== r52: liveness row D+Q+W, RETRIES=2, -DFAULT_B2"
	python3 $D/tools/live_matrix.py 2 --rows DQW --extra "-DFAULT_B2" --prefix b2_r52
	;;
base)
	echo "== base: the same runs without -DFAULT_B2 (calibration of this copy)"
	for s in S0 S1C S2A S3R S1B S2C; do
		one base_r51_$s "-D$s -DHIST" "-DSAFETY" -m10000 | grep -E 'errors|run_capped|stored'
	done
	python3 $D/tools/live_matrix.py 2 --rows DQW --prefix base_r52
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
