#!/bin/sh
# Replay a model trail on the real Go handlers with the frozen driver tests/go_oracle_test.go
# (injected with `go test -overlay`, nothing is written into go_original/).
# Adapted from verify/spin/tools/go_replay.sh for M7 / B4: the overlay can also map
# go_original/pkg/paxos/server.go to the faulty copy verify/inject/faults/B4/server.go.
#   go_replay.sh NAME CASE UNROLL INIT1 INIT2 INIT3 [B4|BASE] [--safety]
# Needs out/NAME.replay.txt (tools/replay.sh).  Writes out/NAME.<code>.fixture.txt, .go.log, .go.txt
# (<code> = B4 or BASE).  With --safety the check does not require "nobody learned" (safety trails).
# One short `go test` on a fixture; still started through the capped wrapper so it queues behind heavy runs.
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
ROOT=$(cd "$HERE/../../../.." && pwd)
name=$1; case=$2; unroll=$3; i1=$4; i2=$5; i3=$6
code=${7:-B4}
mode=${8:-}
O="$HERE/out"
tag="$name.$code"
python3 "$HERE/tools/pretty.py" "$O/$name.replay.txt" --fixture "$case" "$O/$tag.fixture.txt" --init "$i1" "$i2" "$i3" --unroll "$unroll" | tail -1
if [ "$code" = B4 ]; then
	printf '{"Replace":{"%s":"%s","%s":"%s"}}\n' \
		"$ROOT/go_original/pkg/paxos/translation_trace_test.go" "$ROOT/tests/go_oracle_test.go" \
		"$ROOT/go_original/pkg/paxos/server.go" "$ROOT/verify/inject/faults/B4/server.go" > "$O/overlay_replay_$code.json"
else
	printf '{"Replace":{"%s":"%s"}}\n' \
		"$ROOT/go_original/pkg/paxos/translation_trace_test.go" "$ROOT/tests/go_oracle_test.go" > "$O/overlay_replay_$code.json"
fi
rm -f "$O/$tag.inject_hit"
( cd "$ROOT/go_original" && INJECT_TRACE_FILE="$O/$tag.inject_hit" PAXOS_TRACE_FIXTURE="$O/$tag.fixture.txt" \
	python3 "$ROOT/verify/tools/run_capped.py" --mem-gb 6 --time-s 600 -- \
	go test -vet=off -overlay "$O/overlay_replay_$code.json" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$O/$tag.go.log" 2>&1
python3 "$HERE/tools/go_replay_check.py" "$O/$name.replay.txt" "$O/$tag.go.log" "$unroll" $mode | tee "$O/$tag.go.txt"
if [ -f "$O/$tag.inject_hit" ]; then echo "Go activation marker injectHit(): FIRED" | tee -a "$O/$tag.go.txt"; else echo "Go activation marker injectHit(): not fired" | tee -a "$O/$tag.go.txt"; fi
