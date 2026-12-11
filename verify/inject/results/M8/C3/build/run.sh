#!/bin/bash
set -euo pipefail

build_dir="$(cd "$(dirname "$0")" && pwd -P)"
repo_dir="$(cd "$build_dir/../../../../../.." && pwd -P)"
case_dir="${CASE:?Set CASE to the staged case directory}"
cd "$build_dir"
ulimit -c 0
mkdir -p tmp
export TMPDIR="$build_dir/tmp"
export ASAN_OPTIONS=hard_rss_limit_mb=900:quarantine_size_mb=16
unset UBSAN_OPTIONS
cases=(
    stale-bits timer-preemption minority competing nil-timers
    duplicate-certificate same-ballot adoption-and-stability
    successor-ownership session-alias-checkpoint hash-equality
)
for target in reviewed c1; do
    if [[ "$target" == reviewed ]]; then
        source_dir="$case_dir/input"
    else
        source_dir="$repo_dir/c1"
    fi
    mkdir -p "$target/output/tests"
    if [[ ! -L "$target/input" ]]; then
        ln -s "$source_dir" "$target/input"
    fi
    [[ "$(readlink "$target/input")" == "$source_dir" ]]
    cp ../review/tests/review.c "$target/output/tests/review.c"

    rc=0
    python3 -B measure.py "$target/build.time" "${PAXOS_CLANG:-clang}" -std=c11 -g \
        -fsanitize=address,undefined -fno-sanitize-recover=undefined \
        "$target/output/tests/review.c" "$target/input/paxos.c" "$target/input/hash.c" \
        -o "$target/review_test" >"$target/build.stdout" 2>"$target/build.stderr" || rc=$?
    printf '%s\n' "$rc" > "$target/build.exit"
    [[ "$rc" == 0 ]] || continue

    for test_case in "${cases[@]}"; do
        rc=0
        python3 -B measure.py "$target/$test_case.time" "$target/review_test" "$test_case" \
            >"$target/$test_case.stdout" 2>"$target/$test_case.stderr" || rc=$?
        printf '%s\n' "$rc" > "$target/$test_case.exit"
    done
done
