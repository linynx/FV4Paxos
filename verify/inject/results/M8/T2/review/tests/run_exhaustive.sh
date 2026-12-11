#!/bin/sh
# One bounded exhaustive search; appends to logs/exhaustive.log.
# usage: ./run_exhaustive.sh I1 I2 I3 TIMERS DUPS DROPS CMDS MAXSTATES DEPTH
cd "$(dirname "$0")"
export ASAN_OPTIONS=quarantine_size_mb=8
{
  echo "== ./build/exhaustive $*"
  /usr/bin/time -l ./build/exhaustive "$@" 2>&1 | grep -E "exhaustive|distinct|states|STATE|complete|VIOL|^ +[0-9]+\.|real|maximum resident"
} | tee -a logs/exhaustive.log
