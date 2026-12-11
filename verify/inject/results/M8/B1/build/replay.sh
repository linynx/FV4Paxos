#!/bin/sh
set -eu
build=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$build/../../../../../.." && pwd)
review="$build/../review/tests"
input="${CASE:?Set CASE to the staged case directory}/input"
export TMPDIR="$build/tmp/"
mkdir -p "$TMPDIR"
export PYTHONDONTWRITEBYTECODE=1
export LC_ALL=C
export ASAN_OPTIONS=hard_rss_limit_mb=750

cd "$build"
side=$1
stage=$2
case "$side" in
    reviewed) source=$input ;;
    c1) source="$repo/c1" ;;
    *) exit 2 ;;
esac
mkdir -p "$side"

record() {
    log=$1
    shift
    {
        printf 'command'
        printf ' [%s]' "$@"
        printf '\n'
        status=0
        python3 "$build/run_limited.py" "$@" || status=$?
        printf 'exit=%s\n' "$status"
    } > "$log" 2>&1
}

for test in "$review"/h*.c; do
    name=$(basename "$test" .c)
    case "$stage" in
        fixed)
            record "$side/$name.build.log" clang -std=c11 -g -fsanitize=address,undefined \
                -fno-sanitize-recover=undefined -I"$source" "$test" "$source/paxos.c" \
                "$source/hash.c" -o "$side/$name"
            if ! grep -qx 'exit=0' "$side/$name.build.log"; then continue; fi
            case "$name" in
                h06*) continue ;;
                h08*) set -- 200 ;;
                h09*) set -- 100 ;;
                h10*) set -- 20 ;;
                *) set -- ;;
            esac
            record "$side/$name.run.log" "./$side/$name" "$@"
            ;;
        continuation)
            if [ ! -f "continuation/$name.c" ]; then continue; fi
            record "$side/$name.continuation.build.log" clang -std=c11 -g \
                -fsanitize=address,undefined -fno-sanitize-recover=undefined \
                -I"$source" -I"$review" "continuation/$name.c" "$source/paxos.c" \
                "$source/hash.c" -o "$side/$name.continuation"
            if ! grep -qx 'exit=0' "$side/$name.continuation.build.log"; then continue; fi
            record "$side/$name.continuation.run.log" "./$side/$name.continuation"
            ;;
        random)
            case "$name" in h06*) ;; *) continue ;; esac
            for duplication in 0 1; do
                record "$side/$name.dup-$duplication.run.log" \
                    "./$side/$name" "$duplication" 20000 300 11 30
            done
            ;;
        *) exit 2 ;;
    esac
done
