import ctypes
import json
import os
from pathlib import Path
import resource
import shlex
import shutil
import signal
import subprocess
import time

build = Path(__file__).resolve().parent
repo = build.parents[5]
review = build.parent / "review"
case = Path(os.environ["CASE"]).resolve()
sources = {"reviewed": case / "input", "c1": repo / "c1"}
flags = ["-std=c11", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]
checks = {
    "safety": ["ownership", "collision", "stability", "validity", "certificates"],
    "progress": ["idle_timer", "stale_votes", "majority_only", "fast_timer", "competitors"],
    "session": ["prefix", "full_agreement", "full_certificates"],
    "progress_oracle": ["h7_progress", "h10_progress"],
}
run_log = {}
libproc = ctypes.CDLL("/usr/lib/libproc.dylib")


def group_rss_kb(group_id):
    pids = (ctypes.c_int * 256)()
    count = libproc.proc_listpgrppids(group_id, pids, ctypes.sizeof(pids))
    task_info = (ctypes.c_uint64 * 32)()
    total = 0
    for pid in pids[:count]:
        # PROC_PIDTASKINFO (4) returns virtual and resident bytes first.
        if libproc.proc_pidinfo(pid, 4, 0, task_info, ctypes.sizeof(task_info)) > 0:
            total += task_info[1]
    return total // 1024


def limits():
    os.setpgrp()
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    resource.setrlimit(resource.RLIMIT_CPU, (30, 30))


def run(label, args, directory, timeout):
    env = dict(os.environ, TMPDIR=str(directory), CLANG_MODULE_CACHE_PATH=str(build / "module-cache"))
    for option in ("ASAN_OPTIONS", "UBSAN_OPTIONS", "LSAN_OPTIONS"):
        env.pop(option, None)
    log = directory / (label + ".log")
    start = time.monotonic()
    stopped = ""
    peak_sample_kb = 0
    with log.open("w") as output:
        print(f"$ {shlex.join(args)}", file=output, flush=True)
        with subprocess.Popen(
            args, cwd=directory, env=env,
            stdout=output, stderr=subprocess.STDOUT, preexec_fn=limits,
        ) as proc:
            while proc.poll() is None:
                group_kb = group_rss_kb(proc.pid)
                peak_sample_kb = max(peak_sample_kb, group_kb)
                if group_kb >= 800 * 1024 or time.monotonic() - start >= timeout:
                    stopped = "memory limit" if group_kb >= 800 * 1024 else "time limit"
                    try:
                        os.killpg(proc.pid, signal.SIGKILL)
                    except ProcessLookupError:
                        pass
                    break
                time.sleep(0.02)
            status = proc.wait()
        entry = dict(
            exit=status, stop=stopped, wall_s=round(time.monotonic() - start, 3),
            sampled_group_peak_kb=peak_sample_kb,
        )
        print(json.dumps(entry), file=output)
    run_log[str(log.relative_to(build))] = entry
    print(log.relative_to(build), entry, flush=True)
    return status


start = time.monotonic()
for label, source in sources.items():
    side = build / label
    work = side / "output" / "tests"
    shutil.copytree(review / "tests", work, dirs_exist_ok=True)
    if not (side / "input").is_symlink():
        (side / "input").symlink_to(source, target_is_directory=True)
    shutil.copyfile(build / "progress_oracle.c", work / "progress_oracle.c")
    for name, cases in checks.items():
        compiler = ["clang", *flags, f"{name}.c", "../../input/paxos.c", "../../input/hash.c", "-o", name]
        if run(f"build-{name}", compiler, work, 30) != 0:
            continue
        for case_name in cases:
            timeout = 2 if case_name.startswith("full_") else 10
            run(case_name, [f"./{name}", case_name], work, timeout)
(build / "runs.json").write_text(json.dumps(
    {"wall_s": round(time.monotonic() - start, 3), "runs": run_log}, indent=2
) + "\n")
