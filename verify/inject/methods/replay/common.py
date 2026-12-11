"""Shared helpers for the replay drivers M1, M1s and M2 (verify/inject/methods/).

Only the standard library is used. Paths are absolute and may contain spaces.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent             # verify/inject/methods/replay
REPO = HERE.parents[3]                              # repository root
INJECT = REPO / "verify" / "inject"
RUN_CAPPED = REPO / "verify" / "tools" / "run_capped.py"
# Test hooks only (used to exercise the drivers on synthetic variants outside
# the repository). The evaluation never sets them.
FAULTS_DIR = Path(os.environ.get("INJECT_TEST_FAULTS_DIR") or INJECT / "faults")
RESULTS_DIR = Path(os.environ.get("INJECT_TEST_RESULTS_DIR") or INJECT / "results")

# The 5,123 saved inputs of Part A, in this order. Expected totals are Part A's
# recorded numbers (results/retained/replay.log, results/random/replay.log).
INPUT_SETS = [
    {"name": "retained", "path": REPO / "results" / "retained" / "inputs.hex",
     "inputs": 1027, "steps": 21248, "lines": 520392},
    {"name": "random", "path": REPO / "results" / "random" / "inputs.hex",
     "inputs": 4096, "steps": 96287, "lines": 3227676},
]
POPULATION = sum(s["inputs"] for s in INPUT_SETS)

# EXPECTATIONS.md section 3: 600 s and 8 GB per run for M1, M1s and M2.
CAP_MEM_GB = 8
CAP_TIME_S = 600
if os.environ.get("INJECT_TEST_CAP_TIME_S"):  # test hook (DNF path), never set in the evaluation
    CAP_TIME_S = int(os.environ["INJECT_TEST_CAP_TIME_S"])

SAN_FLAGS_M1 = ["-std=c11", "-g", "-fsanitize=address,undefined",
                "-fno-sanitize-recover=undefined"]
# Part A's instrumented replay flags (README: compare.ps1 -CFlags ...), without
# -Werror so that a warning in a variant cannot turn into a build failure.
SAN_FLAGS_M2 = ["-std=c11", "-Wall", "-Wextra", "-pedantic",
                "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                "-O1", "-g"]

# abort_on_error=0: a sanitizer report ends the process with _exit(1) instead of
# abort(), so macOS writes no crash report per input. LeakSanitizer is not
# supported on this platform (detect_leaks=1 is rejected), so leaks are not
# observed by M1, M1s or M2.
SANITIZER_ENV_FAST = {
    "ASAN_OPTIONS": "symbolize=0:detect_leaks=0:abort_on_error=0",
    "UBSAN_OPTIONS": "print_stacktrace=1:symbolize=0:abort_on_error=0",
}
SANITIZER_ENV_SYMBOLIZED = {
    "ASAN_OPTIONS": "symbolize=1:detect_leaks=0:abort_on_error=0",
    "UBSAN_OPTIONS": "print_stacktrace=1:symbolize=1:abort_on_error=0",
}


class EvaluationError(Exception):
    """The variant could not be evaluated (verdict ERROR, non-zero exit)."""


def rel(path):
    try:
        return str(Path(path).resolve().relative_to(REPO))
    except ValueError:
        return str(path)


def load_variant(vid):
    """meta.json of a variant, or the pseudo-variant BASE (unmodified c1, go_original)."""
    if vid == "BASE":
        return {
            "id": "BASE", "group": "baseline", "c_source": "c1/paxos.c",
            "c_header_dir": "c1", "go_source": None,
            "description": "unmodified c1/ and go_original/", "activation": None,
            "c_marker": False, "go_marker": False, "scored": False,
        }
    if not re.fullmatch(r"[A-Za-z0-9_]+", vid):
        raise EvaluationError(f"bad variant id {vid!r}")
    meta_path = FAULTS_DIR / vid / "meta.json"
    if not meta_path.is_file():
        raise EvaluationError(f"{rel(meta_path)} does not exist")
    meta = json.loads(meta_path.read_text())
    if meta.get("id") != vid:
        raise EvaluationError(f"{rel(meta_path)} has id {meta.get('id')!r}")
    if meta.get("c_header_dir") not in ("c1", "c0"):
        raise EvaluationError(f"{rel(meta_path)}: c_header_dir must be c1 or c0")
    for key in ("c_source", "go_source"):
        if meta.get(key) and not (REPO / meta[key]).is_file():  # absolute paths pass through
            raise EvaluationError(f"{rel(meta_path)}: {key} {meta[key]} does not exist")
    return meta


def c_paths(meta):
    """(paxos.c, header dir, hash.c) of a variant; C1 when the variant leaves C alone."""
    header_dir = REPO / meta.get("c_header_dir", "c1")
    source = REPO / meta["c_source"] if meta.get("c_source") else REPO / "c1" / "paxos.c"
    return source, header_dir, header_dir / "hash.c"


def c_changed(meta):
    return bool(meta.get("c_source")) and meta["c_source"] != "c1/paxos.c"


def snapshot_activation(meta):
    """True for a variant whose activation is the snapshot-lifetime condition
    and that has no marker (N1): the harness itself can observe it."""
    return (not meta.get("c_marker") and not meta.get("go_marker")
            and "snapshot" in (meta.get("activation") or "").lower())


def load_inputs():
    """All 5,123 inputs as dicts: index (global), set, line (1-based), hex."""
    inputs = []
    for spec in INPUT_SETS:
        lines = spec["path"].read_text().split("\n")
        if lines and lines[-1] == "":
            lines.pop()
        if len(lines) != spec["inputs"]:
            raise EvaluationError(f"{rel(spec['path'])} has {len(lines)} inputs, expected {spec['inputs']}")
        for number, text in enumerate(lines, 1):
            text = text.rstrip("\r")
            if len(text) % 2 or len(text) > 256 or re.search(r"[^0-9a-fA-F]", text):
                raise EvaluationError(f"invalid hex input at {rel(spec['path'])}:{number}")
            inputs.append({"index": len(inputs), "set": spec["name"], "line": number, "hex": text})
    return inputs


def input_name(item):
    return f"{item['set']}:{item['line']}"


def reset_dir(path):
    """Replace this method/variant pair's earlier results."""
    path = Path(path)
    if path.exists():
        shutil.rmtree(path)
    path.mkdir(parents=True)
    return path


def run_logged(cmd, log, cwd=None, env=None, timeout=None):
    """Run a light command directly, appending the command and its output to log."""
    with open(log, "a") as handle:
        handle.write("$ " + " ".join(_quote(c) for c in cmd) + "\n")
        handle.flush()
        result = subprocess.run(cmd, cwd=cwd, env=env, stdout=handle, stderr=subprocess.STDOUT,
                                timeout=timeout)
        handle.write(f"[exit {result.returncode}]\n")
    return result.returncode


def _quote(text):
    text = str(text)
    return text if re.fullmatch(r"[A-Za-z0-9_./=:,+@%^-]+", text) else "'" + text.replace("'", "'\\''") + "'"


def clang(args, log):
    if run_logged(["clang"] + [str(a) for a in args], log) != 0:
        raise EvaluationError(f"clang failed, see {rel(log)}")


def undefined_symbols(objects, log):
    """Undefined symbols referenced by the given objects (nm -u)."""
    out = subprocess.run(["nm", "-u"] + [str(o) for o in objects], capture_output=True, text=True)
    with open(log, "a") as handle:
        handle.write("$ nm -u " + " ".join(_quote(o) for o in objects) + "\n")
    return {line.strip() for line in out.stdout.splitlines() if line.strip() and not line.endswith(":")}


_CAPPED_RE = re.compile(r"run_capped: (\S+) wall=([0-9.]+)s peak_rss=([0-9.]+)GB")


def run_capped(inner_cmd, log):
    """Run the evaluation phase through verify/tools/run_capped.py.

    Returns a dict: status (exit status; 124 is the time limit and 137 the memory
    cap, both DNF), wall (seconds run_capped measured after taking the lock),
    peak_mb (run_capped's peak RSS of the process group), word (its verdict),
    elapsed (seconds of this call) and wait (elapsed - wall: time queued for the
    machine-wide lock behind other heavy runs, plus start-up)."""
    cmd = [sys.executable, str(RUN_CAPPED), "--mem-gb", str(CAP_MEM_GB),
           "--time-s", str(CAP_TIME_S), "--"] + [str(c) for c in inner_cmd]
    started = time.time()
    with open(log, "a") as handle:
        handle.write("$ " + " ".join(_quote(c) for c in cmd) + "\n")
        handle.flush()
        proc = subprocess.run(cmd, stdout=handle, stderr=subprocess.PIPE, text=True, cwd=REPO)
        handle.write(proc.stderr)
        handle.write(f"[exit {proc.returncode}, {time.time() - started:.1f}s including any wait for the lock]\n")
    elapsed = time.time() - started
    match = None
    for line in proc.stderr.splitlines():
        found = _CAPPED_RE.search(line)
        if found:
            match = found
    out = {"status": proc.returncode, "wall": None, "peak_mb": None, "word": None,
           "elapsed": elapsed, "wait": 0.0}
    if match is not None:
        out.update(wall=float(match.group(2)), peak_mb=float(match.group(3)) * 1024.0,
                   word=match.group(1), wait=max(0.0, elapsed - float(match.group(2))))
    return out


def write_json(path, data):
    tmp = Path(str(path) + ".tmp")
    tmp.write_text(json.dumps(data, indent=2, sort_keys=False) + "\n")
    tmp.replace(path)


def write_verdict(outdir, method, vid, outcome, activated, activation_detail, evidence_kind,
                  evidence, detections, population, wall_s, peak_mb, dnf_runs, notes):
    verdict = {
        "method": method,
        "variant": vid,
        "outcome": outcome,
        "activated": activated,
        "activation_detail": activation_detail,
        "evidence_kind": evidence_kind,
        "evidence": evidence,
        "detections": int(detections),
        "population": int(population),
        "wall_s": round(float(wall_s), 2),
        "peak_mb": None if peak_mb is None else round(float(peak_mb), 1),
        "dnf_runs": list(dnf_runs),
        "notes": notes,
    }
    write_json(Path(outdir) / "verdict.json", verdict)
    return verdict


def _clean(line):
    """Drop pids, addresses and registers from a sanitizer line."""
    line = re.sub(r"^==\d+==", "", line.strip())
    line = re.sub(r" at pc 0x[0-9a-f]+ bp 0x[0-9a-f]+ sp 0x[0-9a-f]+", "", line)
    line = re.sub(r" (on|on unknown) address 0x[0-9a-f]+", "", line)
    line = re.sub(r" at 0x[0-9a-f]+ thread", " thread", line)
    line = re.sub(r"^(#\d+) 0x[0-9a-f]+ in ", r"\1 ", line)
    line = re.sub(r"\(pc 0x[0-9a-f]+ bp 0x[0-9a-f]+ sp 0x[0-9a-f]+ T\d+\)", "", line)
    return line.strip()


def sanitizer_summary(stderr_text):
    """Address-free one-line kind of the first sanitizer report in stderr, or None."""
    error_line = None
    for line in stderr_text.splitlines():
        if "runtime error:" in line:
            text = re.sub(r"^.*?(\S+:\d+:\d+: runtime error:)", r"\1", line.strip())
            return "UBSan " + text
        if line.startswith("SUMMARY: AddressSanitizer:"):
            kind = line.split("SUMMARY: AddressSanitizer:", 1)[1].strip().split(" ")[0]
            return "AddressSanitizer " + kind
        if "ERROR: AddressSanitizer:" in line and error_line is None:
            error_line = _clean(line.split("ERROR: AddressSanitizer:", 1)[1])
    return None if error_line is None else "AddressSanitizer " + error_line


def sanitizer_detail(stderr_text, max_frames=6):
    """The first lines of the report that a reader needs: error, access, top frames."""
    lines = stderr_text.splitlines()
    keep = []
    for i, line in enumerate(lines):
        if "ERROR: AddressSanitizer" in line or "runtime error:" in line:
            keep.append(_clean(line))
            frames = 0
            for follow in lines[i + 1:]:
                follow = follow.strip()
                if follow.startswith("#"):
                    keep.append(_clean(follow))
                    frames += 1
                    if frames >= max_frames:
                        break
                elif follow.startswith(("READ", "WRITE")):
                    keep.append(_clean(follow))
                elif frames and not follow:
                    break
            break
    for i, line in enumerate(lines):
        if line.strip().startswith("freed by thread"):
            keep.append("freed by:")
            for follow in lines[i + 1:i + 4]:
                if follow.strip().startswith("#"):
                    keep.append(_clean(follow))
            break
    return " | ".join(keep)
