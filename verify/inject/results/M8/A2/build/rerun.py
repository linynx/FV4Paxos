import ctypes
import json
import os
from pathlib import Path
import shlex
import signal
import struct
import subprocess
import time

root = Path.cwd()
build = Path(__file__).resolve().parent
case_input = (Path(os.environ["CASE"]).resolve() / "input")
flags = ["-std=c11", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]
(build / "tmp").mkdir(exist_ok=True)
env = dict(os.environ, TMPDIR=str(build / "tmp"),
           ASAN_OPTIONS="hard_rss_limit_mb=850")
start = time.monotonic()
records = []
libproc = ctypes.CDLL("libproc.dylib", use_errno=True)

def resident_kb(pid):
    usage = ctypes.create_string_buffer(512)
    own = 0
    if libproc.proc_pid_rusage(pid, 0, usage) == 0:
        own = struct.unpack_from("Q", usage, 64)[0] // 1024
    children = (ctypes.c_int * 64)()
    count = libproc.proc_listchildpids(pid, children, ctypes.sizeof(children))
    return max([own, *(resident_kb(child) for child in children[:max(0, count)])])

def run(command, log):
    started = time.monotonic()
    sampled_rss_kb = 0
    capped = False
    with log.open("w") as output:
        with subprocess.Popen(command, cwd=log.parent, env=env, stdout=output,
                              stderr=subprocess.STDOUT, process_group=0) as process:
            while process.poll() is None:
                sampled_rss_kb = max(sampled_rss_kb, resident_kb(process.pid))
                if sampled_rss_kb >= 850_000:
                    try:
                        os.killpg(process.pid, signal.SIGKILL)
                    except ProcessLookupError:
                        pass
                    capped = True
                    break
                try:
                    process.wait(timeout=0.05)
                except subprocess.TimeoutExpired:
                    pass
            code = process.wait()
    entry = dict(command=shlex.join(map(str, command)), log=str(log.relative_to(build)),
                 exit=code, wall_s=round(time.monotonic() - started, 3),
                 sampled_rss_kb=sampled_rss_kb, capped=capped)
    records.append(entry)
    (build / "runs.json").write_text(json.dumps({
        "wall_s": round(time.monotonic() - start, 3), "runs": records
    }, indent=2) + "\n")
    print(f"{entry['log']}: exit={code}, wall={entry['wall_s']}s, sampled RSS={sampled_rss_kb} KiB", flush=True)
    return code

suites = [("reviewed", case_input), ("c1", root / "c1")]
for test in sorted((build.parent / "review" / "tests").glob("t*.c")):
    for label, src in suites:
        folder = build / label
        folder.mkdir(exist_ok=True)
        binary = folder / test.stem
        command = ["clang", *flags, "-I", src, "-o", binary, test, src / "paxos.c", src / "hash.c"]
        if run(command, binary.with_suffix(".compile.log")):
            continue
        cases = [("", [])]
        if test.stem == "t15_random_walk":
            cases = [
                ("", ["20000", "300", "12345"]),
                ("_contested", ["60000", "80", "4242", "contested"]),
                ("_selftest", ["200", "200", "1", "selftest"]),
                ("_long", ["3000", "2000", "777"]),
            ]
        for suffix, args in cases:
            run([binary, *args], folder / f"{test.stem}{suffix}.run.log")
