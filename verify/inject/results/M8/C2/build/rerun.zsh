#!/bin/zsh
set -eu
zmodload zsh/datetime
baseline="$1"
reviewed="$2"
export TMPDIR="$PWD/tmp"
export ASAN_OPTIONS=hard_rss_limit_mb=900
ulimit -t 30
ulimit -c 0
TIMEFMT='%E wall, %M KiB max RSS'
started_at=$EPOCHREALTIME
python3 derive-checks.py
for side in reviewed c1; do
  source="$reviewed"
  if [[ "$side" == c1 ]]; then source="$baseline"; fi
  for test_name in ordinary progress boundaries metadata h{01..12} probe-h04 probe-h06; do
    test_source="$test_name.c"
    if [[ "$test_name" == (ordinary|progress|boundaries|metadata) ]]; then
      test_source="../review/tests/$test_name.c"
    fi
    run="$side.$test_name"
    { time clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -I"$source" -I../review/tests "$test_source" "$source/paxos.c" "$source/hash.c" -o "$run"; } > "$run.build.stdout" 2> "$run.build.stderr"
    exit_code=0
    { time "./$run"; } > "$run.stdout" 2> "$run.stderr" || exit_code=$?
    print -r -- "$exit_code" > "$run.status"
    print -r -- "$run exit $exit_code"
    cat "$run.stdout"
    sed -n '/Assertion failed/p; /ERROR:/p; /runtime error:/p' "$run.stderr"
  done
done
elapsed=$(( EPOCHREALTIME - started_at ))
printf '%.3f\n' "$elapsed" > wall_s
