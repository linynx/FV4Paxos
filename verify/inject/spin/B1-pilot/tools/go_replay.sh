#!/bin/sh
# Replay a model trail on the real Go handlers with the frozen driver tests/go_oracle_test.go
# (injected with `go test -overlay`, nothing is written into go_original/).
# Copy of verify/spin/tools/go_replay.sh, adapted for fault injection: the overlay also maps
# go_original/pkg/paxos/server.go to the variant's server.go when VARIANT names a variant that changes Go,
# and INJECT_TRACE_FILE records whether the Go activation marker fired during the replay.
#   VARIANT=B1 go_replay.sh NAME CASE UNROLL INIT1 INIT2 INIT3
# Needs out/NAME.replay.txt (tools/replay.sh).  Writes out/NAME.fixture.txt, out/NAME.go.log, out/NAME.go.txt,
# out/NAME.go_marker.txt.  One short `go test` on a fixture, started through the capped wrapper.
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
ROOT=$(cd "$HERE/../../../.." && pwd)
VARIANT=${VARIANT:-B1}
name=$1; case=$2; unroll=$3; shift 3
O="$HERE/out"
python3 "$HERE/tools/pretty.py" "$O/$name.replay.txt" --fixture "$case" "$O/$name.fixture.txt" --init "$@" --unroll "$unroll" | tail -1
ov="$O/overlay_replay_$VARIANT.json"
if [ "$VARIANT" != BASE ] && [ -f "$ROOT/verify/inject/faults/$VARIANT/server.go" ]; then
	printf '{"Replace":{"%s":"%s","%s":"%s"}}\n' \
		"$ROOT/go_original/pkg/paxos/translation_trace_test.go" "$ROOT/tests/go_oracle_test.go" \
		"$ROOT/go_original/pkg/paxos/server.go" "$ROOT/verify/inject/faults/$VARIANT/server.go" > "$ov"
else
	printf '{"Replace":{"%s":"%s"}}\n' "$ROOT/go_original/pkg/paxos/translation_trace_test.go" "$ROOT/tests/go_oracle_test.go" > "$ov"
fi
mk="$O/$name.go_marker.txt"
rm -f "$mk"
( cd "$ROOT/go_original" && INJECT_TRACE_FILE="$mk" PAXOS_TRACE_FIXTURE="$O/$name.fixture.txt" \
	python3 "$ROOT/verify/tools/run_capped.py" --mem-gb 6 --time-s 600 -- \
	go test -vet=off -overlay "$ov" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$O/$name.go.log" 2>&1
if [ -f "$mk" ]; then echo "Go activation marker: fired" >> "$O/$name.go.log"; else echo "Go activation marker: silent" >> "$O/$name.go.log"; fi
python3 "$HERE/tools/go_replay_check.py" "$O/$name.replay.txt" "$O/$name.go.log" "$unroll" | tee "$O/$name.go.txt"
