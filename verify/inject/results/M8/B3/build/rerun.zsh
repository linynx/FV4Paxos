#!/bin/zsh
setopt errexit nounset
zmodload zsh/datetime
start_time=$EPOCHREALTIME
ulimit -t 30
ulimit -c 0
repo_dir=${1:A}
build_dir=${0:A:h}
test_dir="$build_dir/../review/tests"
reviewed_dir="${CASE:?Set CASE to the staged case directory}/input"
export TMPDIR="$build_dir/tmp"
mkdir -p "$TMPDIR"
TIMEFMT='elapsed_s=%E peak_rss_kib=%M'
flags=(-std=c11 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined)

for target in reviewed c1; do
    source_dir="$reviewed_dir"
    if [[ $target == c1 ]]; then
        source_dir="$repo_dir/c1"
    fi
    target_dir="$build_dir/$target"

    for suite in agreement certificates progress; do
        rc=0
        { time clang "${flags[@]}" -I"$source_dir" "$source_dir/paxos.c" "$source_dir/hash.c" \
            "$test_dir/$suite.c" -o "$target_dir/$suite"; } >"$target_dir/$suite.build.log" 2>&1 || rc=$?
        print -r -- "exit=$rc" >>"$target_dir/$suite.build.log"
        print -r -- "build $target/$suite exit=$rc"
        if (( rc != 0 )); then
            continue
        fi

        case $suite in
            agreement) cases=(chosen learned stability equal-ballot) ;;
            certificates) cases=(learn broadcast validity ownership diagnostics) ;;
            progress) cases=(idle retry majority competing) ;;
        esac
        for test_case in "${cases[@]}"; do
            rc=0
            { time "$target_dir/$suite" "$test_case"; } >"$target_dir/$suite.$test_case.log" 2>&1 || rc=$?
            print -r -- "exit=$rc" >>"$target_dir/$suite.$test_case.log"
            print -r -- "run $target/$suite $test_case exit=$rc"
        done
    done
done
printf '%.3f\n' "$(( EPOCHREALTIME - start_time ))" >"$build_dir/wall_s.txt"
