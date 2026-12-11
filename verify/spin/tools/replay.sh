#!/bin/sh
# Replay the trail of a finished run with SPIN's simulator and print a readable event list.
#   replay.sh NAME "SPIN_DEFINES" [pretty.py arguments...]
# Reads the build trail or stages the saved out/NAME.trail; writes out/NAME.replay.txt (raw) and out/NAME.trace.txt (readable).
# The simulator replays one path; it is not a verifier run and needs no cap.
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
name=$1
sflags=$2
shift 2
B="$HERE/build/$name"
if [ ! -f "$B/paxos.pml.trail" ]; then
    [ -f "$HERE/out/$name.trail" ] || { echo "[$name] no trail to replay"; exit 0; }
    mkdir -p "$B"
    cp "$HERE/paxos.pml" "$B/paxos.pml" || exit 1
    cp "$HERE/out/$name.trail" "$B/paxos.pml.trail" || exit 1
fi
mkdir -p "$HERE/out"
# shellcheck disable=SC2086
( cd "$B" && spin -t $sflags paxos.pml ) > "$HERE/out/$name.replay.txt" 2>&1
python3 "$HERE/tools/pretty.py" "$HERE/out/$name.replay.txt" "$@" > "$HERE/out/$name.trace.txt"
cat "$HERE/out/$name.trace.txt"
