import ctypes
import os
from pathlib import Path
import shlex
import subprocess
import sys
import time

root = Path(__file__).resolve().parent
reviewed = (Path(os.environ["CASE"]).resolve() / "input")
libproc = ctypes.CDLL("/usr/lib/libproc.dylib", use_errno=True)
proc_usage = libproc.proc_pid_rusage
proc_usage.argtypes = (ctypes.c_int, ctypes.c_int, ctypes.c_void_p)
proc_usage.restype = ctypes.c_int
memory_limit = 768 * 1024**2
env = dict(os.environ, ASAN_OPTIONS="quarantine_size_mb=32", TMPDIR=str(root))


def run(cmd, log, seconds):
    start = time.monotonic()
    peak = 0
    stop = ""
    usage = (ctypes.c_uint64 * 12)()
    with log.open("w") as output:
        print("$", shlex.join(map(str, cmd)), file=output, flush=True)
        with subprocess.Popen(cmd, stdout=output, stderr=subprocess.STDOUT,
                              env=env, start_new_session=True) as child:
            try:
                while child.poll() is None:
                    if proc_usage(child.pid, 0, ctypes.byref(usage)) == 0:
                        rss = usage[8]
                        peak = max(peak, rss)
                        if rss > memory_limit:
                            stop = "RSS cap"
                    if time.monotonic() - start > seconds:
                        stop = "wall cap"
                    if stop:
                        os.killpg(child.pid, 9)
                        break
                    time.sleep(0.05)
            finally:
                if child.poll() is None and not stop and sys.exc_info()[0]:
                    os.killpg(child.pid, 9)
                rc = child.wait()
        print(f"exit={rc} wall={time.monotonic()-start:.2f}s peak_rss_mib={peak/1024**2:.1f} {stop}", file=output)
    print(f"{log.parent.name}/{log.name}: exit={rc} {stop}", flush=True)
    return rc


directed = {
    "t_harness_selftest": [],
    "t_livelock": [1000],
    "t_successor_stall": [1000],
    "t_nil_sole_proposer": [1000],
    "t_equals_hash": [],
    "t_sole_proposer_catchup": [20],
    "t_same_ballot": [],
    "t_decide_relabel": [],
    "t_retry_after_decide": [],
    "t_dup_accept_response": [],
    "t_command_nil": [],
    "t_overflow_boundary": [],
    "t_q6_enabled": [5000, 120],
}
exhaustive = {
    "120_T1D1X1": [120, 1, 1, 1, 0, 23, 240, 1],
    "120_T2": [120, 2, 0, 0, 0, 23, 240, 1],
    "121_T2": [121, 2, 0, 0, 0, 23, 240, 1],
    "100_T1C1": [100, 1, 0, 0, 1, 23, 240, 1],
    "120_T2X1": [120, 2, 0, 1, 0, 23, 240, 1],
    "120_T2D1": [120, 2, 1, 0, 0, 23, 240, 1],
    "120_T3": [120, 3, 0, 0, 0, 24, 400, 1],
    "120_T1D1X1C1": [120, 1, 1, 1, 1, 23, 240, 1],
    "100_T1C1D1": [100, 1, 1, 0, 1, 23, 240, 1],
}
sides = {"reviewed": reviewed, "c1": Path("c1").resolve()}
mode = sys.argv[1]
if mode == "build":
    for side, src in sides.items():
        for test in sorted((root.parent / "review/tests").glob("t_*.c")):
            dest = root / side / test.stem
            dest.unlink(missing_ok=True)
            run(["clang", "-std=c11", "-g", "-fsanitize=address,undefined",
                 "-fno-sanitize-recover=undefined", "-I", src, test,
                 src / "paxos.c", src / "hash.c", "-o", dest],
                dest.with_suffix(".build.log"), 60)
else:
    if mode == "directed":
        cases = [(name, name, args, 500 if name == "t_q6_enabled" else 300)
                 for name, args in directed.items()]
    elif mode == "stall-prefix":
        cases = [("t_successor_stall", "t_successor_stall@1", [1], 60)]
    elif mode == "random":
        cases = [("t_random_safety", "t_random_safety", [300000, 200, 20261210], 560)]
    else:
        cases = [("t_bounded_exhaustive", f"t_bounded_exhaustive@{label}", args,
                  args[-2] + 60) for label, args in exhaustive.items()
                 if len(sys.argv) == 2 or label in sys.argv[2:]]
    for name, label, args, seconds in cases:
        for side in sides:
            dest = root / side / name
            run([dest, *map(str, args)], dest.with_name(label + ".run.log"), seconds)
