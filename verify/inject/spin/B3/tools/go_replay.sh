#!/bin/sh
# Replay a model trail on the real Go handlers with the frozen driver tests/go_oracle_test.go
# (injected with `go test -overlay`, nothing is written into go_original/).
#   go_replay.sh NAME CASE UNROLL INIT1 INIT2 INIT3
# Needs out/NAME.replay.txt (tools/replay.sh).  Writes out/NAME.fixture.txt, out/NAME.go.log, out/NAME.go.txt.
# One short `go test` on a fixture; still started through the capped wrapper so it queues behind heavy runs.
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
ROOT=$(cd "$HERE/../../../.." && pwd)
name=$1; case=$2; unroll=$3; shift 3
O="$HERE/out"
python3 "$HERE/tools/pretty.py" "$O/$name.replay.txt" --fixture "$case" "$O/$name.fixture.txt" --init "$@" --unroll "$unroll" | tail -1
printf '{"Replace":{"%s/go_original/pkg/paxos/translation_trace_test.go":"%s/tests/go_oracle_test.go","%s/go_original/pkg/paxos/server.go":"%s/verify/inject/faults/B3/server.go"}}\n' \
    "$ROOT" "$ROOT" "$ROOT" "$ROOT" > "$O/overlay_replay.json"
rm -f "$O/$name.go.hit"
export TMPDIR="$HERE/build/tmp" GOCACHE="$HERE/build/go-cache" GOTELEMETRYDIR="$HERE/build/go-telemetry"
mkdir -p "$TMPDIR" "$GOCACHE" "$GOTELEMETRYDIR"
( cd "$ROOT/go_original" && PAXOS_TRACE_FIXTURE="$O/$name.fixture.txt" INJECT_TRACE_FILE="$O/$name.go.hit" \
    python3 "$ROOT/verify/tools/run_capped.py" --mem-gb 6 --time-s 600 -- \
	go test -vet=off -overlay "$O/overlay_replay.json" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$O/$name.go.log" 2>&1
python3 "$HERE/tools/go_replay_check.py" "$O/$name.replay.txt" "$O/$name.go.log" "$unroll" | tee "$O/$name.go.txt"
