#!/bin/sh
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../../.." && pwd)
BUILD="$HERE/build"
OUT="$HERE/out"
export TMPDIR="$BUILD/tmp" GOCACHE="$BUILD/go-cache" GOTELEMETRYDIR="$BUILD/go-telemetry"
mkdir -p "$TMPDIR" "$GOCACHE" "$GOTELEMETRYDIR" "$OUT"
printf '{"Replace":{"%s/go_original/pkg/paxos/zz_equiv_s0_test.go":"%s/verify/equiv/equiv_s0_test.go","%s/go_original/pkg/paxos/zz_equiv_scen_test.go":"%s/verify/equiv/equiv_scen_test.go","%s/go_original/pkg/paxos/server.go":"%s/verify/inject/faults/B3/server.go"}}\n' \
	"$ROOT" "$ROOT" "$ROOT" "$ROOT" "$ROOT" "$ROOT" > "$BUILD/overlay_equiv.json"
( cd "$ROOT/go_original" && go test -p 2 -c -cover -coverpkg=./pkg/paxos -overlay "$BUILD/overlay_equiv.json" \
	-o "$BUILD/equiv.test" ./pkg/paxos ) > "$OUT/go_build.log" 2>&1

for scenario in S0 S1c S3; do
	rm -f "$OUT/${scenario}_go.hit"
	EQUIV_SCENARIO=$scenario EQUIV_MODE=full EQUIV_OUT="$OUT/${scenario}_go.txt" \
		INJECT_TRACE_FILE="$OUT/${scenario}_go.hit" \
		"$BUILD/equiv.test" -test.run '^TestEquivScenario$' -test.count=1 -test.timeout=20m \
		> "$OUT/${scenario}_go.log" 2>&1
	grep "^EQUIV_SCN name=$scenario .* finished=true " "$OUT/${scenario}_go.log"
done

for scenario in S0 S1c S3; do
	case "$scenario" in
		S0) flag=S0; set -- --expect-depth 16 --expect-terminals 1 --expect-two 144 ;;
		S1c) flag=S1C; set -- --expect-depth 16 --expect-terminals 1 --expect-two 144 \
			--root-equals-terminal-of "$BUILD/r50_S0/dump.txt" ;;
		S3) flag=S3; set -- --expect-depth 11 --expect-terminals 3 --expect-two 4 ;;
	esac
	name=r50_$flag
	DUMP=1 sh "$HERE/tools/one.sh" "$name" "-D$flag -DFAULT_B3 -DDUMP" "-DSAFETY -DPRINTF" -m10000
	log="$OUT/$name.log"
	grep -q '^run_capped: finished ' "$log"
	grep -q '^# exit status: 0$' "$log"
	grep -Eq 'depth reached [0-9]+, errors: 0$' "$log"
	if grep -Eq 'max search depth too small|out of memory|Search not completed' "$log"; then
		exit 1
	fi
	go_summary=$(grep "^EQUIV_SCN name=$scenario " "$OUT/${scenario}_go.log")
	states=$(printf '%s\n' "$go_summary" | sed -E 's/.* states=([0-9]+) .*/\1/')
	edges=$(printf '%s\n' "$go_summary" | sed -E 's/.* edges=([0-9]+) .*/\1/')
	python3 "$HERE/tools/conformance.py" "$BUILD/$name/dump.txt" --go "$OUT/${scenario}_go.txt" \
		--expect-states "$states" --expect-edges "$edges" --list-terminals "$@" > "$OUT/$name.conf.txt"
	cat "$OUT/$name.conf.txt"
done
