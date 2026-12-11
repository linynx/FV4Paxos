#!/bin/sh
set -eu
build_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
result_dir=$(dirname "$build_dir")
review_dir="$result_dir/review/tests"
repo_dir=$(CDPATH='' cd -- "$result_dir/../../../../.." && pwd)
reviewed="${CASE:?Set CASE to the staged case directory}/input"
export ASAN_OPTIONS=quarantine_size_mb=8:hard_rss_limit_mb=768
export TMPDIR="$build_dir/tmp"
mkdir -p "$TMPDIR"
run() {
    name=$1
    label=$2
    shift 2
    rc=0
    python3 "$build_dir/run_measured.py" "$side_dir/$name" "$@" > "$side_dir/$label.run.log" 2>&1 || rc=$?
    printf '%s\n' "$rc" > "$side_dir/$label.exit"
    printf '%s %s exit=%s\n' "$side" "$label" "$rc"
}
for side in reviewed c1; do
    side_dir="$build_dir/$side"
    mkdir -p "$side_dir"
    case "$side" in
        reviewed) sources="$reviewed" ;;
        c1) sources="$repo_dir/c1" ;;
    esac
    if [ "$1" = targeted ]; then
        sed 's|#include "../../input/paxos.h"|#include "paxos.h"|' "$review_dir/harness.h" > "$side_dir/harness.h"
        for source in "$review_dir/"*.c; do
            base=$(basename "$source")
            name=${base%.c}
            cp "$source" "$side_dir/$base"
            python3 "$build_dir/run_measured.py" clang -std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
                -I "$sources" -o "$side_dir/$name" "$side_dir/$base" "$sources/paxos.c" "$sources/hash.c" \
                > "$side_dir/$name.build.log" 2>&1
        done
        for source in "$review_dir/"t*.c; do
            base=$(basename "$source")
            run "${base%.c}" "${base%.c}"
        done
    else
        case "$1" in
            random)
                run explore explore_1 200000 60 1 8 2
                run explore explore_2 100000 150 2 20 3
                run explore explore_3 100000 100 3 4 4
                ;;
            dfs1) run exhaustive exhaustive_1 1 2 0 2 0 0 0 3000000 18 ;;
            dfs2) run exhaustive exhaustive_2 1 0 0 1 0 0 1 3000000 15 ;;
            dfs3) run exhaustive exhaustive_3 1 2 0 2 1 0 0 3000000 14 ;;
            dfs4) run exhaustive exhaustive_4 1 2 2 3 0 0 0 3000000 13 ;;
        esac
    fi
done
