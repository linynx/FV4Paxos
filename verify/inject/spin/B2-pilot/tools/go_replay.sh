#!/bin/sh
# Adapted from verify/spin/tools/go_replay.sh for M7/B2.
# Replay a model trail on the real Go handlers with the frozen driver tests/go_oracle_test.go
# (injected with `go test -overlay`, nothing is written into go_original/).
#   go_replay.sh NAME CASE UNROLL INIT1 INIT2 INIT3
# Environment:
#   SERVER_GO=path  also map go_original/pkg/paxos/server.go to this file in the overlay
#                   (the faulty Go of the variant); empty = unmodified go_original
#   TAG=x           suffix of the output files (default: "go"), to keep a variant and a BASE replay apart
#   CHECK="args"    extra arguments for go_replay_check.py (e.g. --safety)
# Needs out/NAME.replay.txt (tools/replay.sh).  Writes out/NAME.fixture.txt, out/NAME.TAG.log, out/NAME.TAG.txt,
# out/NAME.TAG.overlay.json.
# One short `go test` on a fixture; still started through the capped wrapper so it queues behind heavy runs.
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
ROOT=$(cd "$HERE/../../../.." && pwd)   # verify/inject/spin/B2-pilot -> repository root
name=$1; case=$2; unroll=$3; shift 3
TAG=${TAG:-go}
O="$HERE/out"
python3 "$HERE/tools/pretty.py" "$O/$name.replay.txt" --fixture "$case" "$O/$name.fixture.txt" --init "$@" --unroll "$unroll" | tail -1
ov="$O/$name.$TAG.overlay.json"
if [ -n "${SERVER_GO:-}" ]; then
	printf '{"Replace":{"%s":"%s","%s":"%s"}}\n' \
		"$ROOT/go_original/pkg/paxos/translation_trace_test.go" "$ROOT/tests/go_oracle_test.go" \
		"$ROOT/go_original/pkg/paxos/server.go" "$SERVER_GO" > "$ov"
else
	printf '{"Replace":{"%s":"%s"}}\n' "$ROOT/go_original/pkg/paxos/translation_trace_test.go" "$ROOT/tests/go_oracle_test.go" > "$ov"
fi
rm -f "$O/$name.$TAG.inject_hit"
( cd "$ROOT/go_original" && INJECT_TRACE_FILE="$O/$name.$TAG.inject_hit" PAXOS_TRACE_FIXTURE="$O/$name.fixture.txt" \
	python3 "$ROOT/verify/tools/run_capped.py" --mem-gb 6 --time-s 600 -- \
	go test -vet=off -overlay "$ov" ./pkg/paxos -run '^TestPaxosTranslationTrace$' -count=1 -v ) > "$O/$name.$TAG.log" 2>&1
# shellcheck disable=SC2086
python3 "$HERE/tools/go_replay_check.py" "$O/$name.replay.txt" "$O/$name.$TAG.log" "$unroll" ${CHECK:-} | tee "$O/$name.$TAG.txt"
if [ -f "$O/$name.$TAG.inject_hit" ]; then
	echo "Go activation marker (injectHit) fired during this replay: yes" | tee -a "$O/$name.$TAG.txt"
else
	echo "Go activation marker (injectHit) fired during this replay: no" | tee -a "$O/$name.$TAG.txt"
fi
