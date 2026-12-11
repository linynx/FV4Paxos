from pathlib import Path
import json
import os
import resource
import shlex
import subprocess
import time

build = Path(__file__).resolve().parent
tests = build.parent / "review" / "tests"
root = build.parents[5]
reviewed = (Path(os.environ["CASE"]).resolve() / "input")
flags = ["-std=c11", "-g", "-fsanitize=address,undefined",
         "-fno-sanitize-recover=undefined"]
(build / "tmp").mkdir(exist_ok=True)
env = dict(os.environ, ASAN_OPTIONS="quarantine_size_mb=16:hard_rss_limit_mb=768", TMPDIR=str(build / "tmp"))
test_args = {9: ["100"], 11: ["20"], **{n: ["1000"] for n in range(12, 16)}}
profiles = {
    "default": ["10000", "300", "7"],
    "nilcmd": ["3000", "300", "11", "nilcmd"],
    "long": ["2000", "1500", "23"],
    "unique": ["10000", "300", "31", "unique"],
}
results = []
start = time.monotonic()


def record(command, log):
    with log.open("w") as output:
        output.write(f"$ {shlex.join(map(str, command))}\n")
        output.flush()
        started = time.monotonic()
        try:
            child = subprocess.run(command, cwd=log.parent, env=env, stdout=output,
                                   stderr=subprocess.STDOUT, timeout=600)
            status = child.returncode
        except subprocess.TimeoutExpired:
            status = 124
        duration = time.monotonic() - started
        output.write(f"\nexit={status} wall_s={duration:.3f}\n")
    results.append({"log": str(log.relative_to(build)), "exit": status,
                    "wall_s": round(duration, 3)})
    print(f"{log.parent.name}/{log.name} exit={status} wall_s={duration:.1f}", flush=True)
    return status


for src, name in [(reviewed, "reviewed"), (root / "c1", "c1")]:
    out = build / name
    for test in sorted(tests.glob("*.c")):
        exe = out / test.stem
        if record(["clang", *flags, "-I", src, "-o", exe, test,
                   src / "paxos.c", src / "hash.c"], out / f"{test.stem}.build.log"):
            continue
        if test.stem == "explore":
            continue
        args = test_args.get(int(test.stem[1:3]), []) if test.stem.startswith("h") else []
        record([exe, *args], out / f"{test.stem}.log")

    for test in sorted((build / "guarded").glob("*.c")):
        exe = out / (test.stem + "_guarded")
        if record(["clang", *flags, "-I", src, "-I", tests, "-o", exe,
                   test, src / "paxos.c", src / "hash.c"],
                  out / (exe.name + ".build.log")) == 0:
            record([exe], out / (exe.name + ".log"))

for name in ["reviewed", "c1"]:
    out = build / name
    if (out / "explore").is_file():
        for profile, args in profiles.items():
            record([out / "explore", *args], out / f"explore_{profile}.log")

(build / "replay.json").write_text(json.dumps({
    "wall_s": round(time.monotonic() - start, 2),
    "child_peak_rss_bytes": resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss,
    "invocations": results
}, indent=2) + "\n")
