#!/bin/sh
# Replay a model trail on the real Go handlers with the frozen driver tests/go_oracle_test.go
# (injected with `go test -overlay`, nothing is written into go_original/).
#   go_replay.sh NAME CASE UNROLL INIT1 INIT2 INIT3
# Needs out/NAME.replay.txt (tools/replay.sh).  Writes out/NAME.fixture.txt, out/NAME.go.log, out/NAME.go.txt.
# One short `go test` on a fixture; still started through the capped wrapper so it queues behind heavy runs.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
ROOT=$(cd "$HERE/../../../.." && pwd)
name=$1; case=$2; unroll=$3; shift 3
O="$HERE/out"
mkdir -p "$O" "$HERE/build/go-cache"
python3 "$HERE/tools/pretty.py" "$O/$name.replay.txt" --fixture "$case" "$O/$name.fixture.txt" --init "$@" --unroll "$unroll" > "$O/$name.fixture.log"
tail -1 "$O/$name.fixture.log"
printf '{"Replace":{"%s":"%s","%s":"%s"}}\n' \
    "$ROOT/go_original/pkg/paxos/translation_trace_test.go" "$ROOT/tests/go_oracle_test.go" \
    "$ROOT/go_original/pkg/paxos/server.go" "$ROOT/verify/inject/faults/C1/server.go" > "$O/overlay_replay.json"
( cd "$ROOT/go_original" && TMPDIR="$HERE/build" GOCACHE="$HERE/build/go-cache" PAXOS_TRACE_FIXTURE="$O/$name.fixture.txt" \
    INJECT_TRACE_FILE="$O/$name.go.hit" python3 "$ROOT/verify/tools/run_capped.py" --mem-gb 6 --time-s 600 -- \
	go test -vet=off -overlay "$O/overlay_replay.json" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$O/$name.go.log" 2>&1
status=0
PYTHONDONTWRITEBYTECODE=1 python3 "$HERE/tools/go_replay_check.py" "$O/$name.replay.txt" "$O/$name.go.log" "$unroll" > "$O/$name.go.txt" || status=$?
cat "$O/$name.go.txt"
exit "$status"
