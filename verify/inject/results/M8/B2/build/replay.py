"""Build and replay the archived tests sequentially against both source trees."""
import json
import os
from pathlib import Path
import shlex
import subprocess
import time

build = Path(__file__).resolve().parent
tests = build.parent / "review" / "tests"
reviewed = (Path(os.environ["CASE"]).resolve() / "input")
sources = {"reviewed": reviewed, "c1": Path.cwd() / "c1"}
flags = ["-std=c11", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]
(build / "tmp").mkdir(exist_ok=True)
env = dict(os.environ, TMPDIR=str(build / "tmp"), ASAN_OPTIONS="quarantine_size_mb=32:hard_rss_limit_mb=700")
arguments = {
    "t04": [("full", ["20000", "80"]), ("nocmd", ["20000", "80", "nocmd"])],
    "t05": [("10", ["10"]), ("50", ["50"])],
    "t06": [("100", ["100"])],
}


def run(command, log_path):
    started = time.monotonic()
    with log_path.open("w") as log:
        print(f"$ {shlex.join(command)}", file=log, flush=True)
        process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT,
                                   cwd=log_path.parent, env=env)
        _, status, usage = os.wait4(process.pid, 0)
        process.returncode = os.waitstatus_to_exitcode(status)
        result = {"log": str(log_path.relative_to(build)),
                  "exit": process.returncode,
                  "wall_s": round(time.monotonic() - started, 3),
                  "peak_rss_bytes": usage.ru_maxrss}
        print(json.dumps(result), file=log)
    print(json.dumps(result), flush=True)
    return result


started = time.monotonic()
results = []
for label, source in sources.items():
    out = build / label
    out.mkdir(exist_ok=True)
    for test in sorted(tests.glob("t*.c")):
        binary = out / test.stem
        built = run(["/Library/Developer/CommandLineTools/usr/bin/clang", *flags, "-I" + str(source), str(test),
                     str(source / "paxos.c"), str(source / "hash.c"), "-o", str(binary)],
                    out / (test.stem + ".compile.log"))
        results.append(built)
        if built["exit"] != 0:
            continue
        for suffix, args in arguments.get(test.stem[:3], [("", [])]):
            variant = "-" + suffix if suffix else ""
            results.append(run([str(binary), *args], out / (test.stem + variant + ".run.log")))
(build / "replay.json").write_text(json.dumps({
    "wall_s": round(time.monotonic() - started, 2),
    "asan_options": env["ASAN_OPTIONS"],
    "results": results,
}, indent=2) + "\n")
