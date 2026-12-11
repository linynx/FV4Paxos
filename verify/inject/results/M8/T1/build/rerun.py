"""Build and replay the archived tests in the original relative layout."""
import ctypes
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

build = Path(__file__).resolve().parent
repo = build.parents[5]
review = build.parent / "review" / "tests"
inputs = {
    "reviewed": (Path(os.environ["CASE"]).resolve() / "input"),
    "c1": repo / "c1",
}
flags = ["-std=c11", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]

directed = [
    (1, ["ptr"]), (1, ["hash"]), (1, ["free"]),
    (2, ["ptr"]), (2, ["free"]), (3, []), (3, ["timer"]),
    (4, []), (5, []), *((n, []) for n in range(8, 17)),
]
explore = [
    ("bfs", ["bfs", "1--", "100", "0", "3000000"], False),
    ("all_nil", ["bfs", "---", "111", "0", "100000"], False),
    ("bfs_two_values", ["bfs", "1-2", "101", "0", "3000000"], False),
    ("bfs_retry", ["bfs", "1--", "200", "0", "3000000"], False),
    ("bfs_command", ["bfs", "-1-", "010", "1", "3000000"], False),
    ("random_two_values", ["random", "12-", "220", "0", "15000", "7", "200"], False),
    ("random_command", ["random", "121", "222", "1", "8000", "11", "250"], False),
    ("checker_sanity", ["random", "12-", "220", "0", "300", "1", "200"], True),
]

libproc = ctypes.CDLL("/usr/lib/libproc.dylib")

def run(command, log, env):
    started = time.monotonic()
    peak_sample_kb = 0
    capped = False
    with log.open("w") as output, subprocess.Popen(
        command, cwd=build, stdout=output, stderr=subprocess.STDOUT, env=env
    ) as process:
        while process.poll() is None:
            try:
                process.wait(timeout=0.10)
            except subprocess.TimeoutExpired:
                usage = (ctypes.c_uint64 * 12)()
                if libproc.proc_pid_rusage(process.pid, 0, ctypes.byref(usage)) == 0:
                    rss_kb = usage[8] // 1024
                    peak_sample_kb = max(peak_sample_kb, rss_kb)
                    if rss_kb >= 850_000:
                        capped = True
                        process.kill()
        result = {
            "command": [str(arg) for arg in command],
            "log": str(log.relative_to(build)),
            "exit": process.returncode,
            "rss_guard": capped,
            "sampled_peak_kb": peak_sample_kb,
            "wall_s": round(time.monotonic() - started, 3),
        }
    with (build / "runs.jsonl").open("a") as record:
        record.write(json.dumps(result) + "\n")
    print(f"{result['log']} exit={result['exit']} rss_kb={peak_sample_kb} cap={capped}", flush=True)
    return result["exit"]

env = os.environ.copy()
env["TMPDIR"] = str(build)
env["ASAN_OPTIONS"] = "detect_leaks=0:quarantine_size_mb=8:abort_on_error=0"
env.pop("MUTANT", None)
tests = sorted(review.glob("t*.c"))
resume = "--resume" in sys.argv or "--bounded" in sys.argv
existing = {}
if resume:
    for line in (build / "runs.jsonl").read_text().splitlines():
        record = json.loads(line)
        existing[record["log"]] = record
for side, source in inputs.items():
    folder = build / side
    testdir = folder / "output" / "tests"
    testdir.mkdir(parents=True, exist_ok=True)
    if not (folder / "input").is_symlink():
        (folder / "input").symlink_to(source, target_is_directory=True)
    shutil.copy2(review / "harness.h", testdir)
    for test in tests:
        if f"{side}/{test.stem}.build.log" in existing:
            continue
        local = testdir / test.name
        shutil.copy2(test, local)
        run(["clang", *flags, local, source / "paxos.c", source / "hash.c", "-o", folder / test.stem],
            folder / f"{test.stem}.build.log", env)

def run_test(side, test, args, label, mutant=False):
    folder = build / side
    binary = folder / test.stem
    if binary.is_file() and f"{side}/{test.stem}.{label}.log" not in existing:
        run([binary, *args], folder / f"{test.stem}.{label}.log",
            dict(env, MUTANT="1") if mutant else env)

for number, args in directed:
    test = next(test for test in tests if test.name.startswith(f"t{number:02d}_"))
    for side in inputs:
        run_test(side, test, args, args[0] if args else "default")

explorer = next(test for test in tests if test.name.startswith("t06_"))
for label, args, mutant in explore:
    if "--bounded" in sys.argv:
        if not any(existing[f"{side}/{explorer.stem}.{label}.log"]["rss_guard"] for side in inputs):
            continue
        args = args.copy()
        if args[0] == "bfs":
            args[4] = "300000"
        else:
            args[4] = "1000"
        label += "_bounded"
    for side in inputs:
        run_test(side, explorer, args, label, mutant)
