"""Run one foreground build or test with a macOS resident-memory limit."""

import ctypes
import os
import resource
import signal
import subprocess
import sys
import time

MEMORY_CAP = 850_000_000
TIME_CAP = 90
libproc = ctypes.CDLL("/usr/lib/libproc.dylib", use_errno=True)


class RusageInfoV0(ctypes.Structure):
    _fields_ = [
        ("uuid", ctypes.c_ubyte * 16),
        ("user_time", ctypes.c_uint64),
        ("system_time", ctypes.c_uint64),
        ("pkg_idle_wkups", ctypes.c_uint64),
        ("interrupt_wkups", ctypes.c_uint64),
        ("pageins", ctypes.c_uint64),
        ("wired_size", ctypes.c_uint64),
        ("resident_size", ctypes.c_uint64),
        ("phys_footprint", ctypes.c_uint64),
        ("proc_start_abstime", ctypes.c_uint64),
        ("proc_exit_abstime", ctypes.c_uint64),
    ]


def resident_bytes(pid):
    info = RusageInfoV0()
    if libproc.proc_pid_rusage(pid, 0, ctypes.byref(info)) != 0:
        return 0
    children = (ctypes.c_int * 128)()
    count = libproc.proc_listchildpids(pid, children, ctypes.sizeof(children))
    return info.resident_size + sum(resident_bytes(child) for child in children[:max(0, count)] if child)


def main():
    command = sys.argv[1:]
    start = time.monotonic()
    cap_status = 0
    peak_rss = 0
    with subprocess.Popen(command, start_new_session=True) as process:
        try:
            while process.poll() is None:
                peak_rss = max(peak_rss, resident_bytes(process.pid))
                if peak_rss > MEMORY_CAP:
                    cap_status = 137
                    break
                if time.monotonic() - start > TIME_CAP:
                    cap_status = 124
                    break
                time.sleep(0.02)
        finally:
            if process.poll() is None:
                os.killpg(process.pid, signal.SIGKILL)
                process.wait()
    child_peak = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
    print(f"wall_s={time.monotonic() - start:.3f} sampled_group_rss_bytes={peak_rss} child_maxrss_bytes={child_peak}", flush=True)
    if cap_status:
        return cap_status
    return process.returncode if process.returncode >= 0 else 128 - process.returncode


if __name__ == "__main__":
    sys.exit(main())
