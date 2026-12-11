#!/bin/sh
# Randomised exploration runs (build first with ./run_targeted.sh or ./build.sh explore).
cd "$(dirname "$0")"
export ASAN_OPTIONS=quarantine_size_mb=8
for cfg in "200000 60 1 8 2" "100000 150 2 20 3" "100000 100 3 4 4"; do
  set -- $cfg
  echo "== ./build/explore $*"
  /usr/bin/time -l ./build/explore "$@" 2>&1 | grep -E "explore|walks|deliver|max|no viol|VIOL|maximum resident|real|^ +\[|^ +s[123]:"
done
