#!/usr/bin/env python3
"""M5 driver: exhaustive local-transition comparison (verify/equiv) for one variant.

    sh verify/inject/methods/M5.sh <ID>          (from the repository root)

The method, the exact commands, the caps and the outcome rules are described in
verify/inject/methods/M5.md. In short:

  * Go side. A variant that leaves Go unchanged reuses the baseline exports
    verify/equiv/out/scen/<S>_go.txt (their sha256 must equal the values below).
    A variant that changes Go gets fresh exports: the equiv test binary is built
    as verify/equiv/run.sh builds it but without -cover (with -cover, go 1.25.1
    ignores the server.go overlay), with an overlay that also maps server.go to
    the variant, and every scenario search runs through
    verify/tools/run_capped.py (8 GB, 900 s), one at a time: S0 S1a S1c S3 S3d
    S3r in full mode, S2a S2b S1b S2c in lean mode with GOGC=50 GOMEMLIMIT=6GiB.
  * C side. verify/equiv/equiv_c.c is built against the variant's paxos.c with
    run.sh's sanitizer flags and run on every export; the comparator
    verify/equiv/compare/main.go (built here) checks every record. A second
    build with -DINJECT_TRACE and trace_hits.c counts activation-marker hits.

Writes only verify/inject/results/M5/<ID>/. Nothing runs in parallel or in the
background. Exit status 0 when verdict.json was written, 2 when the variant could
not be evaluated (then no verdict.json exists and error.log says why).
"""
import gzip
import hashlib
import json
import os
import re
import shlex
import shutil
import signal
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
R = os.path.abspath(os.path.join(HERE, "..", "..", "..", ".."))
E = os.path.join(R, "verify", "equiv")
INJ = os.path.join(R, "verify", "inject")
RUN_CAPPED = os.path.join(R, "verify", "tools", "run_capped.py")
TRACE_C = os.path.join(HERE, "trace_hits.c")

SCENARIOS = ["S0", "S1a", "S1c", "S2a", "S3", "S3d", "S3r", "S2b", "S1b", "S2c"]
LEAN = ("S2b", "S1b", "S2c")            # lean in verify/equiv (baseline exports)
# Go-changed variants: S2a too. Measured on K1: S2a in full mode passed the
# 8 GB cap after 159 s. Lean mode gives the same states, edges and record set
# as full mode on the baseline S2a (verify/equiv/RESULTS.md, section 3).
GO_LEAN = ("S2a", "S2b", "S1b", "S2c")

# Baseline Go exports (verify/equiv/out/scen/<S>_go.txt at a73e7e8): records, sha256.
BASELINE_EXPORTS = {
    "S0": (211, "61f45852e14aa915f878312d94c80586c34a35ec329e43725f0e0f60156fad6e"),
    "S1a": (385, "84d65c5f6576f50490a78914c4ff70422fcb535c683fa00b7b7c6be1a6394515"),
    "S1c": (176, "f8c95fa650284bdc961b298ed903c60729240e287688b08e56f6c6ee519769f2"),
    "S2a": (1484, "18e08d6f006e71b1393c9adc8863782c0d44bad9a59d33298e165af4c334a1be"),
    "S3": (19, "7737474729291f913b432f2be8d70529add92564f1e06febfc8e343438f48413"),
    "S3d": (19, "7737474729291f913b432f2be8d70529add92564f1e06febfc8e343438f48413"),
    "S3r": (399, "0aeddcdd1f42885ded4cf48015b0eba14d47be421fe6ca2a4bf154945e77dd95"),
    "S2b": (3440, "220bbeec51aa1f8188db5c1fcefe4f8690b011bb11d53928c144e08b03e1d06c"),
    "S1b": (5593, "c5316096d780cd79a04b93a6b709ffe722f69cf807296d4755319b51044094bc"),
    "S2c": (13384, "3cf3e2d5a39bc1770c6c1774ddd694c6d347c53f6c07bd639969797d93f840f9"),
}

CAP_MEM_GB, CAP_TIME_S = 8, 900          # every Go search of a Go-changed variant
LIGHT_MEM_MB, LIGHT_TIME_S = 1024, 600   # guard on every direct (light) command

SAN_FLAGS = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-g",
             "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]
PLAIN_FLAGS = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-g"]
# UBSAN_OPTIONS as in run.sh. abort_on_error=0 makes ASan exit(1) instead of
# abort() (macOS default), so no crash reporter runs; the report is the same.
SAN_ENV = {"UBSAN_OPTIONS": "print_stacktrace=1", "ASAN_OPTIONS": "abort_on_error=0"}
SANITIZER_RE = re.compile(r"ERROR: AddressSanitizer|runtime error:|ERROR: UndefinedBehaviorSanitizer"
                          r"|SUMMARY: (?:Address|UndefinedBehavior)Sanitizer")

# Variants whose defect has no marker but a single entry point the evaluator
# may never link: if the symbol is dead-stripped from the evaluator, no input
# can activate the defect (N1: the C0 snapshot API).
STATIC_ENTRY = {"N1": "_paxos_server_attribute"}

ID_RE = re.compile(r"^[A-Za-z0-9_]+$")


class Fatal(Exception):
    pass


# --------------------------------------------------------------------- utils

def rel(path):
    return os.path.relpath(path, R)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def one_line(text, limit=600):
    text = " / ".join(part for part in text.split("\n") if part != "")
    return text if len(text) <= limit else text[:limit] + " ..."


class Ctx:
    def __init__(self, vid, out):
        self.vid = vid
        self.out = out
        self.scen = os.path.join(out, "scen")
        self.build = os.path.join(out, "build")
        self.summary = open(os.path.join(out, "summary.txt"), "w")
        self.commands = open(os.path.join(out, "commands.txt"), "w")
        self.peak_mb = 0.0
        self.dnf_runs = []

    def say(self, text=""):
        print(text, flush=True)
        self.summary.write(text + "\n")
        self.summary.flush()

    def cmd(self, argv, env_extra=None, cwd=R):
        env = " ".join(f"{k}={shlex.quote(v)}" for k, v in (env_extra or {}).items())
        where = "" if cwd == R else f"(cd {shlex.quote(rel(cwd))} && "
        line = where + (env + " " if env else "") + " ".join(shlex.quote(a) for a in argv)
        self.commands.write(line + (")" if where else "") + "\n")
        self.commands.flush()


def group_rss_mb(pgid):
    out = subprocess.run(["ps", "-axo", "pgid=,rss="], capture_output=True, text=True).stdout
    total = 0
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] == str(pgid):
            total += int(parts[1])
    return total / 1024.0


def kill_group(pgid):
    for sig in (signal.SIGTERM, signal.SIGKILL):
        try:
            os.killpg(pgid, sig)
        except (ProcessLookupError, PermissionError):
            return
        time.sleep(0.5)


def run_light(ctx, argv, stdout_path, stderr_path=None, env_extra=None, cwd=R,
              timeout=LIGHT_TIME_S, mem_mb=LIGHT_MEM_MB, log=True, count_peak=True):
    """Runs one light command directly, in its own process group, killed above
    mem_mb of summed RSS or after timeout seconds. Returns a dict."""
    if log:
        ctx.cmd(argv, env_extra, cwd)
    env = os.environ.copy()
    env.update(env_extra or {})
    out = open(stdout_path, "w")
    err = open(stderr_path, "w") if stderr_path else subprocess.STDOUT
    start = time.time()
    proc = subprocess.Popen(argv, stdout=out, stderr=err, cwd=cwd, env=env, start_new_session=True)
    verdict, peak, last_poll = "finished", 0.0, 0.0
    while True:
        pid, status, usage = os.wait4(proc.pid, os.WNOHANG)
        if pid != 0:
            break
        now = time.time()
        if now - last_poll >= 0.25:
            last_poll = now
            rss = group_rss_mb(proc.pid)
            peak = max(peak, rss)
            if rss > mem_mb:
                verdict = "MEMORY-LIMIT"
            elif now - start > timeout:
                verdict = "TIME-LIMIT"
            if verdict != "finished":
                kill_group(proc.pid)
                _, status, usage = os.wait4(proc.pid, 0)
                break
        time.sleep(0.02)
    proc.returncode = os.waitstatus_to_exitcode(status)
    out.close()
    if stderr_path:
        err.close()
    peak = max(peak, usage.ru_maxrss / 1048576.0)  # bytes on macOS
    if count_peak:
        ctx.peak_mb = max(ctx.peak_mb, peak)
    return {"rc": proc.returncode, "verdict": verdict, "wall_s": round(time.time() - start, 2),
            "peak_mb": round(peak, 1)}


def run_heavy(ctx, argv, log_path, env_extra):
    """One Go search through verify/tools/run_capped.py (8 GB, 900 s)."""
    full = [sys.executable, RUN_CAPPED, "--mem-gb", str(CAP_MEM_GB), "--time-s", str(CAP_TIME_S), "--", "env"]
    full += [f"{k}={v}" for k, v in env_extra.items()] + argv
    ctx.cmd(full)
    start = time.time()
    with open(log_path, "w") as log:
        rc = subprocess.run(full, stdout=log, stderr=subprocess.STDOUT, cwd=R).returncode
    with open(log_path, errors="replace") as f:
        text = f.read()
    m = re.search(r"run_capped: (\S+) wall=([\d.]+)s peak_rss=([\d.]+)GB", text)
    verdict = m.group(1) if m else "UNKNOWN"
    peak = float(m.group(3)) * 1024 if m else None
    if peak is not None:
        ctx.peak_mb = max(ctx.peak_mb, peak)
    return {"rc": rc, "verdict": verdict, "wall_s": round(time.time() - start, 2),
            "peak_mb": round(peak, 1) if peak is not None else None,
            "run_capped": m.group(0) if m else "no run_capped line"}


def build(ctx, argv, name, cwd=R):
    log = os.path.join(ctx.build, f"{name}.build.log")
    res = run_light(ctx, argv, log, None, cwd=cwd, count_peak=False)
    if res["rc"] != 0 or res["verdict"] != "finished":
        with open(log, errors="replace") as f:
            tail = f.read()[-3000:]
        raise Fatal(f"build step {name} failed (exit {res['rc']}, {res['verdict']}):\n{tail}")


# ------------------------------------------------------------ record parsing

def read_records(path, with_status):
    """Returns (header lines, records, complete). A record is a dict with the
    raw lines, id, state, event, status (C only) and successor texts."""
    with open(path, errors="replace") as f:
        lines = f.read().split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    if len(lines) < 2 or lines[0] != "EQUIV_FORMAT 1" or not lines[1].startswith("PEERS "):
        return lines[:2], [], False
    records, complete, i, n = [], True, 2, len(lines)
    while i < n:
        if not lines[i].startswith("REC "):
            complete = False
            break
        try:
            end = lines.index("END", i)
        except ValueError:
            complete = False
            break
        block = lines[i:end + 1]
        k = 3 + (1 if with_status else 0)
        if (len(block) < k + 2 or not block[1].startswith("STATE ") or not block[2].startswith("EVENT ")
                or (with_status and not block[3].startswith("STATUS "))
                or not block[k].startswith("SUCCESSORS ")):
            complete = False
            break
        succ, cur = [], None
        for line in block[k + 1:-1]:
            if line.startswith("SUCC "):
                if cur is not None:
                    succ.append("\n".join(cur))
                cur = [line]
            elif cur is not None:
                cur.append(line)
        if cur is not None:
            succ.append("\n".join(cur))
        records.append({"lines": block, "id": block[0][4:], "state": block[1], "event": block[2],
                        "status": block[3][7:] if with_status else None, "succ": succ})
        i = end + 1
    return lines[:2], records, complete


def key(rec):
    return rec["state"] + "\n" + rec["event"]


def describe_mismatch(g, c):
    only_go = [s for s in g["succ"] if s not in c["succ"]]
    only_c = [s for s in c["succ"] if s not in g["succ"]]
    return (f"REC {g['id']}: {g['state']} | {g['event']} | Go {len(g['succ'])} successor(s), "
            f"C {len(c['succ'])}, C status {c['status']} | only in Go: "
            f"{one_line(only_go[0], 400) if only_go else '-'} | only in C: "
            f"{one_line(only_c[0], 400) if only_c else '-'}")


def describe_order(g, c):
    def heads(succ):
        return "[" + "; ".join(one_line(s.split("\n")[0], 160) for s in succ) + "]"
    return (f"REC {g['id']}: {g['state']} | {g['event']} | Go order {heads(g['succ'])} | "
            f"C order {heads(c['succ'])}")


def analyse(go_recs, c_recs):
    """Per-record comparison mirroring compare/main.go (set equality plus
    PAXOS_OK is the criterion; ordered equality is secondary)."""
    res = {"compared": 0, "input_differs": 0, "set_equal": 0, "ordered_equal": 0, "status_not_ok": 0,
           "mismatch_idx": [], "order_only_idx": []}
    for idx in range(min(len(go_recs), len(c_recs))):
        g, c = go_recs[idx], c_recs[idx]
        res["compared"] += 1
        if g["id"] != c["id"] or g["state"] != c["state"] or g["event"] != c["event"]:
            res["input_differs"] += 1
        set_eq = set(g["succ"]) == set(c["succ"])
        ordered = g["succ"] == c["succ"]
        ok = c["status"] == "PAXOS_OK"
        res["set_equal"] += set_eq
        res["ordered_equal"] += ordered
        res["status_not_ok"] += not ok
        if not set_eq or not ok:
            res["mismatch_idx"].append(idx)
        elif not ordered:
            res["order_only_idx"].append(idx)
    return res


def parse_compare(path):
    with open(path, errors="replace") as f:
        text = f.read()
    m = re.search(r"^COMPARE label=\S+ (.*)$", text, re.M)
    if not m:
        return None
    return {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", m.group(1))}


def sanitizer_summary(stderr_text):
    lines = stderr_text.splitlines()
    first = next((l for l in lines if SANITIZER_RE.search(l)), None)
    if first is None:
        return None
    frame = next((l.strip() for l in lines if re.search(r"#\d+ .* in .*paxos\.c:\d+", l)), "")
    summary = next((l.strip() for l in lines if l.startswith("SUMMARY:")), "")
    text = first.strip()
    if frame:
        text += " | first paxos.c frame: " + frame
    if summary and summary not in text:
        text += " | " + summary
    return one_line(text, 700)


# ------------------------------------------------------------------- driver

def load_meta(vid):
    if vid == "BASE":
        return {"id": "BASE", "group": "baseline", "c_source": "c1/paxos.c", "c_header_dir": "c1",
                "go_source": None, "c_marker": False, "go_marker": False, "scored": False,
                "description": "unmodified c1/ and go_original/"}
    path = os.path.join(INJ, "faults", vid, "meta.json")
    if not os.path.isfile(path):
        raise Fatal(f"{rel(path)} does not exist (variant not built yet?)")
    with open(path) as f:
        meta = json.load(f)
    if meta.get("id") != vid:
        raise Fatal(f"{rel(path)}: id is {meta.get('id')!r}, expected {vid!r}")
    return meta


def write_cex(path, header, recs):
    with open(path, "w") as f:
        f.write("\n".join(header) + "\n")
        for r in recs:
            f.write("\n".join(r["lines"]) + "\n")


def main():
    if len(sys.argv) != 2 or not ID_RE.match(sys.argv[1]):
        print("usage: sh verify/inject/methods/M5.sh <ID>", file=sys.stderr)
        return 2
    vid = sys.argv[1]
    os.chdir(R)
    out = os.path.join(INJ, "results", "M5", vid)
    if os.path.isdir(out):
        shutil.rmtree(out)
    os.makedirs(os.path.join(out, "scen"))
    os.makedirs(os.path.join(out, "build"))
    os.makedirs(os.path.join(out, "cex"))
    ctx = Ctx(vid, out)
    t0 = time.time()
    try:
        verdict = evaluate(ctx, t0)
    except Fatal as e:
        with open(os.path.join(out, "error.log"), "w") as f:
            f.write(str(e) + "\n")
        ctx.say(f"M5 {vid}: COULD NOT EVALUATE: {e}")
        ctx.summary.close()
        ctx.commands.close()
        return 2
    tmp = os.path.join(out, "verdict.json.tmp")
    with open(tmp, "w") as f:
        json.dump(verdict, f, indent=2)
        f.write("\n")
    os.replace(tmp, os.path.join(out, "verdict.json"))
    ctx.say(f"verdict: {verdict['outcome']} ({rel(os.path.join(out, 'verdict.json'))})")
    ctx.summary.close()
    ctx.commands.close()
    return 0


def evaluate(ctx, t0):
    vid = ctx.vid
    meta = load_meta(vid)
    hdr = meta.get("c_header_dir") or "c1"
    if hdr not in ("c1", "c0"):
        raise Fatal(f"c_header_dir {hdr!r} is neither c1 nor c0")
    c_src = meta.get("c_source") or f"{hdr}/paxos.c"
    go_src = meta.get("go_source")
    go_changed = bool(go_src)
    for p in [c_src, f"{hdr}/paxos.h", f"{hdr}/hash.c"] + ([go_src] if go_changed else []):
        if not os.path.isfile(os.path.join(R, p)):
            raise Fatal(f"source file {p} does not exist")
    c_marker, go_marker = bool(meta.get("c_marker")), bool(meta.get("go_marker"))

    # ------------------------------------------------------------ environment
    ctx.say(f"== M5 {vid} ({meta.get('group')}): {meta.get('description', '')}")
    ctx.say(f"date: {time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime())}")
    ctx.say("go: " + subprocess.run(["go", "version"], capture_output=True, text=True).stdout.strip())
    ctx.say("clang: " + subprocess.run(["clang", "--version"], capture_output=True, text=True).stdout.splitlines()[0])
    head = subprocess.run(["git", "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
    dirty = subprocess.run(["git", "status", "--porcelain", "--", "go_original", "c0", "c1", "fuzzing",
                            "tests", "results"], capture_output=True, text=True).stdout.strip()
    ctx.say(f"commit: {head}; frozen directories {'clean' if not dirty else 'DIFFER: ' + one_line(dirty)}")
    ctx.say(f"C source: {c_src} (header dir {hdr}/, hash.c {hdr}/hash.c); Go source: "
            f"{go_src if go_changed else 'go_original/pkg/paxos/server.go (unchanged)'}")
    for p in [c_src, f"{hdr}/paxos.h", f"{hdr}/hash.c"] + ([go_src] if go_changed else []) + [
            "verify/equiv/equiv_c.c", "verify/equiv/equiv_codec.h", "verify/equiv/compare/main.go",
            "verify/equiv/union/main.go", "verify/equiv/equiv_s0_test.go", "verify/equiv/equiv_scen_test.go",
            rel(TRACE_C), rel(os.path.abspath(__file__))]:
        ctx.say(f"sha256 {sha256(os.path.join(R, p))}  {p}")

    # ----------------------------------------------------------------- builds
    B = ctx.build
    build(ctx, ["go", "build", "-o", os.path.join(B, "compare"), os.path.join(E, "compare", "main.go")], "compare")
    build(ctx, ["go", "build", "-o", os.path.join(B, "union"), os.path.join(E, "union", "main.go")], "union")
    c_files = [c_src, f"{hdr}/hash.c", "verify/equiv/equiv_c.c"]
    san_bin = os.path.join(B, "equiv_san")
    trace_bin = os.path.join(B, "equiv_trace")
    c1_bin = os.path.join(B, "equiv_C1")
    build(ctx, ["clang"] + SAN_FLAGS + [f"-I{hdr}"] + c_files + ["-o", san_bin], "equiv_san")
    build(ctx, ["clang"] + PLAIN_FLAGS + ["-DINJECT_TRACE", f"-I{hdr}"] + c_files + [rel(TRACE_C),
               "-Wl,-dead_strip", "-o", trace_bin], "equiv_trace")
    build(ctx, ["clang"] + SAN_FLAGS + ["-Ic1", "c1/paxos.c", "c1/hash.c", "verify/equiv/equiv_c.c",
               "-o", c1_bin], "equiv_C1")
    nm = subprocess.run(["nm", "-m", trace_bin], capture_output=True, text=True).stdout
    # Does the variant itself define the marker counter? Its object file must
    # hold a non-weak definition (clang emits the tentative definition as a
    # common symbol, which the linker merges into trace_hits.c's weak one).
    var_obj = os.path.join(B, "variant_trace.o")
    build(ctx, ["clang"] + PLAIN_FLAGS + ["-DINJECT_TRACE", f"-I{hdr}", "-c", c_src, "-o", var_obj], "variant_trace.o")
    obj_nm = subprocess.run(["nm", "-m", var_obj], capture_output=True, text=True).stdout
    c_marker_linked = any(l.endswith(" _inject_hit_count") and "(undefined)" not in l and "weak" not in l
                          for l in obj_nm.splitlines())
    ctx.say(f"C marker: meta c_marker={c_marker}; the variant's object defines inject_hit_count: {c_marker_linked}")
    static_entry_linked = None
    if vid in STATIC_ENTRY:
        sym = STATIC_ENTRY[vid]
        static_entry_linked = any(l.endswith(" " + sym) for l in nm.splitlines())
        # Positive control: the handlers the evaluator does call must survive
        # dead stripping, otherwise the probe proves nothing.
        control = all(any(l.endswith(" " + c) for l in nm.splitlines())
                      for c in ("_paxos_message_handler", "_paxos_trigger_timer"))
        if not control:
            static_entry_linked = None
        ctx.say(f"static entry probe: {sym} {'present in' if static_entry_linked else 'dead-stripped from'} "
                f"the evaluator (clang -Wl,-dead_strip); positive control (handlers kept): {control}")
    go_marker_present = None
    if go_changed:
        with open(os.path.join(R, go_src)) as f:
            go_marker_present = "func injectHit(" in f.read()
        ctx.say(f"Go marker: meta go_marker={go_marker}; injectHit defined in {go_src}: {go_marker_present}")

    test_bin = os.path.join(B, "equiv.test")
    go_code_differs = None
    if go_changed:
        # Built as run.sh builds equiv.test, but WITHOUT -cover -coverpkg:
        # with coverage on, go 1.25.1 instruments server.go from disk and
        # silently ignores its overlay (measured; see M5.md).
        tests = {os.path.join(R, "go_original/pkg/paxos/zz_equiv_s0_test.go"): os.path.join(E, "equiv_s0_test.go"),
                 os.path.join(R, "go_original/pkg/paxos/zz_equiv_scen_test.go"): os.path.join(E, "equiv_scen_test.go")}
        ov_path = os.path.join(ctx.out, "overlay.json")
        with open(ov_path, "w") as f:
            json.dump({"Replace": {**tests, os.path.join(R, "go_original/pkg/paxos/server.go"): os.path.join(R, go_src)}},
                      f, indent=1)
        ov_orig = os.path.join(B, "overlay_original.json")
        with open(ov_orig, "w") as f:
            json.dump({"Replace": tests}, f, indent=1)
        gdir = os.path.join(R, "go_original")
        build(ctx, ["go", "test", "-c", "-overlay", ov_path, "-o", test_bin, "./pkg/paxos"], "equiv.test", cwd=gdir)
        orig_bin = os.path.join(B, "equiv_original.test")
        build(ctx, ["go", "test", "-c", "-overlay", ov_orig, "-o", orig_bin, "./pkg/paxos"], "equiv_original.test",
              cwd=gdir)
        # Guard 1: a declared Go marker must be compiled into the test binary.
        syms = subprocess.run(["go", "tool", "nm", test_bin], capture_output=True, text=True).stdout
        if go_marker and not re.search(r"\bcoms4113/hw5/pkg/paxos\.injectHit\b", syms):
            raise Fatal("meta.json declares a Go marker but paxos.injectHit is not in the test binary: "
                        "the server.go overlay was not applied")
        # Guard 2 (diagnostic): does the machine code attributed to server.go
        # differ from the original's?
        fp = {}
        for name, binary in (("variant", test_bin), ("original", orig_bin)):
            dis = os.path.join(B, f"{name}.objdump.txt")
            run_light(ctx, ["go", "tool", "objdump", "-s", r"^coms4113/hw5/pkg/paxos\.", binary], dis, None,
                      count_peak=False)
            lines = []
            with open(dis, errors="replace") as f:
                for line in f:
                    parts = re.split(r"\t+", line.strip())
                    if len(parts) >= 4 and parts[0].startswith("server.go:"):
                        lines.append(parts[0] + " " + re.sub(r"0x[0-9a-f]+", "ADDR", parts[3]).strip())
            fp[name] = lines
        go_code_differs = fp["variant"] != fp["original"]
        ctx.say(f"Go build: equiv.test without -cover; server.go machine code differs from the original's: "
                f"{go_code_differs} ({len(fp['variant'])} vs {len(fp['original'])} instructions)")

    # ------------------------------------------------------- baseline exports
    baseline = {}
    for s in SCENARIOS:
        p = os.path.join(E, "out", "scen", f"{s}_go.txt")
        if not os.path.isfile(p):
            raise Fatal(f"baseline export {rel(p)} is missing")
        digest = sha256(p)
        if digest != BASELINE_EXPORTS[s][1]:
            raise Fatal(f"baseline export {rel(p)} changed: sha256 {digest}, expected {BASELINE_EXPORTS[s][1]}")
        baseline[s] = p
    if not go_changed:
        ctx.say("Go exports: baseline verify/equiv/out/scen/<S>_go.txt, sha256 equal to the recorded values")

    # -------------------------------------------------------------- scenarios
    rows = []
    for s in SCENARIOS:
        ctx.say("")
        ctx.say(f"== {s}")
        row = {"scenario": s, "mode": "lean" if s in (GO_LEAN if go_changed else LEAN) else "full"}
        rows.append(row)
        if go_changed:
            export = os.path.join(ctx.scen, f"{s}_go.txt")
            hit_file = os.path.join(ctx.scen, f"{s}_go_hit")
            env = {"EQUIV_SCENARIO": s, "EQUIV_MODE": row["mode"], "EQUIV_OUT": export,
                   "INJECT_TRACE_FILE": hit_file}
            if row["mode"] == "lean":
                env = {"GOGC": "50", "GOMEMLIMIT": "6GiB", **env,
                       "EQUIV_PROGRESS": os.path.join(ctx.scen, f"{s}_progress.txt")}
            log = os.path.join(ctx.scen, f"{s}_search.log")
            res = run_heavy(ctx, [test_bin, "-test.run", "^TestEquivScenario$", "-test.count=1",
                                  "-test.timeout=20m"], log, env)
            with open(log, errors="replace") as f:
                text = f.read()
            scn = re.findall(r"^EQUIV_SCN .*$", text, re.M)
            fields = dict(re.findall(r"(\w+)=(\S+)", scn[-1])) if scn else {}
            finished = res["rc"] == 0 and fields.get("finished") == "true"
            if finished:
                gstatus = "finished"
            elif res["verdict"] in ("TIME-LIMIT", "MEMORY-LIMIT"):
                gstatus = "DNF"
                ctx.dnf_runs.append(f"{s}:go-search({res['verdict']})")
            else:
                gstatus = "ERROR"
            failure = ""
            if gstatus == "ERROR":
                fl = re.findall(r"^(?:panic: .*|\s+\S+\.go:\d+: .*|--- FAIL.*)$", text, re.M)
                failure = one_line("\n".join(fl[:4]) or text[-800:], 800)
            progress = ""
            pp = os.path.join(ctx.scen, f"{s}_progress.txt")
            if gstatus == "DNF" and os.path.isfile(pp):
                with open(pp) as f:
                    ptext = f.read()
                progress = one_line(ptext, 600)
                pfields = dict(re.findall(r"(\w+)=(\S+)", ptext))
                fields.setdefault("states", pfields.get("states"))
                fields.setdefault("edges", pfields.get("edges"))
            row["go_search"] = {"status": gstatus, "rc": res["rc"], "run_capped": res["run_capped"],
                                "wall_s": res["wall_s"], "peak_mb": res["peak_mb"],
                                "states": fields.get("states"), "edges": fields.get("edges"),
                                "seconds": fields.get("seconds"), "maxrss_mb": fields.get("maxrss_mb"),
                                "failure": failure, "progress": progress}
            row["go_hit"] = os.path.exists(hit_file) if go_marker_present else None
            ctx.say(f"{s} Go search ({row['mode']}, capped): {gstatus}; {res['run_capped']}; "
                    f"states={fields.get('states')} edges={fields.get('edges')}"
                    + (f"; failure: {failure}" if failure else "") + (f"; last progress: {progress}" if progress else ""))
            if not os.path.isfile(export):
                row.update({"status": "ERROR" if gstatus != "DNF" else "DNF", "records": 0,
                            "note": "no export was written"})
                ctx.say(f"{s}: no export; nothing to evaluate")
                continue
            row["go_export_sha256"] = sha256(export)
            row["go_export_identical_to_baseline"] = row["go_export_sha256"] == BASELINE_EXPORTS[s][1]
        else:
            export = baseline[s]
            row["go_search"] = {"status": "reused-baseline"}
            row["go_export_sha256"] = BASELINE_EXPORTS[s][1]
            row["go_export_identical_to_baseline"] = True
            row["go_hit"] = None
        row["go_export"] = rel(export)
        evaluate_scenario(ctx, row, s, export, baseline[s] if go_changed else None,
                          san_bin, trace_bin, c_marker_linked)

    # ----------------------------------------------------- union of transitions
    ctx.say("")
    exports = [(r["scenario"], os.path.join(R, r["go_export"])) for r in rows if r.get("go_export")]
    union_log = os.path.join(ctx.out, "union.log")
    run_light(ctx, [os.path.join(B, "union")] + [f"{s}={p}" for s, p in exports], union_log, None)
    with open(union_log) as f:
        utext = f.read()
    m = re.search(r"UNION_TOTAL distinct=(\d+) conflicts=(\d+)", utext)
    union_distinct = int(m.group(1)) if m else None
    union_conflicts = int(m.group(2)) if m else None
    keys_all, flagged_keys = set(), set()
    for r in rows:
        keys_all |= r.pop("_keys", set())
        flagged_keys |= r.pop("_flagged", set())
    if union_distinct is not None and union_distinct != len(keys_all):
        ctx.say(f"WARNING: union tool counts {union_distinct}, the driver {len(keys_all)}")
    ctx.say(f"union of exported local transitions: {union_distinct} distinct, {union_conflicts} conflicts "
            f"(same (state, event) with different Go successors in two scenarios)")

    return decide(ctx, meta, rows, go_changed, c_marker, go_marker, c_marker_linked, go_marker_present,
                  static_entry_linked, union_distinct, len(keys_all), flagged_keys, union_conflicts,
                  c1_bin, san_bin, t0, go_code_differs)


def evaluate_scenario(ctx, row, s, export, baseline_export, san_bin, trace_bin, c_marker_linked):
    B = ctx.build
    header, go_recs, go_complete = read_records(export, False)
    row["records"] = len(go_recs)
    row["export_complete"] = go_complete and row["go_search"]["status"] in ("finished", "reused-baseline")
    row["_keys"] = {key(r) for r in go_recs}
    if baseline_export is not None:
        _, base_recs, _ = read_records(baseline_export, False)
        base_set = {key(r) + "\n" + "\n".join(r["succ"]) for r in base_recs}
        var_set = {key(r) + "\n" + "\n".join(r["succ"]) for r in go_recs}
        row["go_records_not_in_baseline"] = len(var_set - base_set)
        row["baseline_records_not_in_go"] = len(base_set - var_set)

    # Sanitized evaluator (the evidence run).
    c_out = os.path.join(ctx.scen, f"{s}_C.txt")
    c_log = os.path.join(ctx.scen, f"{s}_c.log")
    c_err = os.path.join(ctx.scen, f"{s}_c.stderr.log")
    res = run_light(ctx, [san_bin, export, c_out], c_log, c_err, env_extra=SAN_ENV)
    with open(c_err, errors="replace") as f:
        err_text = f.read()
    row["c_eval"] = {"rc": res["rc"], "verdict": res["verdict"], "wall_s": res["wall_s"], "peak_mb": res["peak_mb"]}
    san = sanitizer_summary(err_text)
    row["sanitizer"] = san
    row["c_stderr_other"] = one_line(err_text, 600) if err_text.strip() and not san else ""
    if res["verdict"] != "finished":
        ctx.dnf_runs.append(f"{s}:c-eval({res['verdict']})")

    # Trace evaluator (activation count), same export, no sanitizers.
    t_out = os.path.join(B, f"{s}_C_trace.txt")
    hits_file = os.path.join(ctx.scen, f"{s}_c_hits.txt")
    tres = run_light(ctx, [trace_bin, export, t_out], os.path.join(ctx.scen, f"{s}_trace.log"),
                     os.path.join(ctx.scen, f"{s}_trace.stderr.log"), env_extra={"INJECT_TRACE_FILE": hits_file})
    hits, hit_signal = None, None
    if os.path.isfile(hits_file):
        with open(hits_file) as f:
            mm = re.match(r"(\d+)(?: signal=(\d+))?", f.read())
        if mm:
            hits = int(mm.group(1))
            hit_signal = int(mm.group(2)) if mm.group(2) else None
    row["c_hits"] = hits if c_marker_linked else None
    row["c_hits_raw"] = hits
    row["trace_run"] = {"rc": tres["rc"], "verdict": tres["verdict"], "signal": hit_signal}

    # Comparison of the sanitized output (authoritative), with the driver's own
    # record-level analysis as a cross-check.
    cmp_log = os.path.join(ctx.scen, f"{s}_compare.log")
    cres = run_light(ctx, [os.path.join(B, "compare"), "-label", f"{ctx.vid}:{s}", "-show", "3", export, c_out],
                     cmp_log, None)
    cmp = parse_compare(cmp_log)
    row["compare_rc"] = cres["rc"]
    _, c_recs, c_complete = read_records(c_out, True) if os.path.isfile(c_out) else ([], [], False)
    c_complete = c_complete and len(c_recs) == len(go_recs)
    row["c_output_complete"] = c_complete
    source = "sanitized"
    if not c_complete and os.path.isfile(t_out):
        # The sanitized run stopped early (a sanitizer aborts it): fall back on
        # the unsanitized trace build's output for the record comparison.
        _, t_recs, t_complete = read_records(t_out, True)
        if len(t_recs) > len(c_recs):
            c_recs, source = t_recs, "unsanitized trace build"
            plain_log = os.path.join(ctx.scen, f"{s}_compare_trace_build.log")
            run_light(ctx, [os.path.join(B, "compare"), "-label", f"{ctx.vid}:{s}:trace", "-show", "3",
                            export, t_out], plain_log, None)
    a = analyse(go_recs, c_recs)
    row["comparison_source"] = source
    row["compared"] = a["compared"]
    row["set_equal"] = a["set_equal"]
    row["ordered_equal"] = a["ordered_equal"]
    row["c_status_not_ok"] = a["status_not_ok"]
    row["mismatching_records"] = len(a["mismatch_idx"])
    row["order_only_records"] = len(a["order_only_idx"])
    row["input_lines_differ"] = a["input_differs"]
    row["compare_tool"] = cmp
    row["_flagged"] = {key(go_recs[i]) for i in a["mismatch_idx"]}
    if a["mismatch_idx"]:
        i = a["mismatch_idx"][0]
        row["first_mismatch"] = describe_mismatch(go_recs[i], c_recs[i])
        row["_first_mismatch_rec"] = go_recs[i]
    if a["order_only_idx"]:
        i = a["order_only_idx"][0]
        row["first_order_only"] = describe_order(go_recs[i], c_recs[i])
    if os.path.isfile(t_out):
        row["trace_output_equal_to_sanitized"] = (c_complete and sha256(t_out) == sha256(c_out))
        os.remove(t_out)
    row["_header"] = header

    # Consistency between the comparator and the driver's analysis.
    problems = []
    if a["input_differs"]:
        problems.append(f"{a['input_differs']} records do not repeat the Go STATE/EVENT lines")
    if c_complete and cmp is None:
        problems.append(f"comparator produced no COMPARE line (exit {cres['rc']})")
    if c_complete and cmp is not None and cmp.get("mismatching_records") != len(a["mismatch_idx"]):
        problems.append(f"comparator counts {cmp.get('mismatching_records')} mismatching records, "
                        f"the driver {len(a['mismatch_idx'])}")
    if res["rc"] != 0 and not san and res["verdict"] == "finished":
        problems.append(f"C evaluator exit {res['rc']} without a sanitizer report: {row['c_stderr_other']}")
    elif row["c_stderr_other"]:
        problems.append(f"C evaluator wrote to stderr: {row['c_stderr_other']}")
    if not c_complete and not san and res["verdict"] == "finished":
        problems.append("C output incomplete without a sanitizer report")
    row["problems"] = problems

    gst = row["go_search"]["status"]
    if row["mismatching_records"] or san:
        status = "DET"
    elif gst == "DNF" or res["verdict"] != "finished":
        status = "DNF"
    elif gst == "ERROR" or problems:
        status = "ERROR"
    elif row["order_only_records"]:
        status = "ORDER-ONLY"
    else:
        status = "CLEAN"
    row["status"] = status
    ctx.say(f"{s}: records={row['records']} compared={a['compared']} ({source}) set_equal={a['set_equal']} "
            f"ordered_equal={a['ordered_equal']} mismatching={row['mismatching_records']} "
            f"c_status_not_ok={a['status_not_ok']} order_only={row['order_only_records']} "
            f"sanitizer={'YES' if san else 'no'} c_hits={hits} go_hit={row.get('go_hit')} -> {status}")
    if san:
        ctx.say(f"{s}: sanitizer: {san}")
    if row.get("first_mismatch"):
        ctx.say(f"{s}: first mismatch: {row['first_mismatch']}")
    if row.get("first_order_only") and not row.get("first_mismatch"):
        ctx.say(f"{s}: first order-only difference: {row['first_order_only']}")
    for p in problems:
        ctx.say(f"{s}: PROBLEM: {p}")


def replay_record(ctx, label, header, rec, san_bin, c1_bin):
    """L1 check: the single record alone, on the variant and on C1."""
    B = ctx.build
    cex = os.path.join(ctx.out, "cex", f"{label}_go.txt")
    write_cex(cex, header, [rec])
    result = {}
    for side, binary in (("variant", san_bin), ("C1", c1_bin)):
        c_out = os.path.join(ctx.out, "cex", f"{label}_{side}.txt")
        res = run_light(ctx, [binary, cex, c_out], os.path.join(ctx.out, "cex", f"{label}_{side}.log"),
                        os.path.join(ctx.out, "cex", f"{label}_{side}.stderr.log"), env_extra=SAN_ENV)
        with open(os.path.join(ctx.out, "cex", f"{label}_{side}.stderr.log"), errors="replace") as f:
            san = sanitizer_summary(f.read())
        cres = run_light(ctx, [os.path.join(B, "compare"), "-label", f"{label}:{side}", "-show", "1", cex, c_out],
                         os.path.join(ctx.out, "cex", f"{label}_{side}_compare.log"), None)
        result[side] = {"mismatch": cres["rc"] == 1, "compare_rc": cres["rc"], "sanitizer": bool(san),
                        "eval_rc": res["rc"]}
    return result


def locate_sanitizer(ctx, s, header, go_recs, san_bin):
    """Smallest prefix of the export whose evaluation produces a sanitizer
    report (records are independent, so the last record of that prefix is the
    input that triggers it). At most about log2(n) + 1 evaluator runs."""
    B = ctx.build

    def fires(k):
        path = os.path.join(B, "bisect_go.txt")
        write_cex(path, header, go_recs[:k])
        err = os.path.join(B, "bisect.stderr.log")
        run_light(ctx, [san_bin, path, os.path.join(B, "bisect_C.txt")], os.path.join(B, "bisect.log"), err,
                  env_extra=SAN_ENV, log=False)
        with open(err, errors="replace") as f:
            return sanitizer_summary(f.read()) is not None

    n = len(go_recs)
    if n == 0 or not fires(n):
        return None
    lo, hi = 1, n
    while lo < hi:
        mid = (lo + hi) // 2
        if fires(mid):
            hi = mid
        else:
            lo = mid + 1
    return lo - 1


def decide(ctx, meta, rows, go_changed, c_marker, go_marker, c_marker_linked, go_marker_present,
           static_entry_linked, union_distinct, n_keys, flagged_keys, union_conflicts, c1_bin, san_bin, t0,
           go_code_differs=None):
    vid = ctx.vid
    det_rows = [r for r in rows if r["status"] == "DET"]
    mismatch_rows = [r for r in rows if r.get("mismatching_records")]
    san_rows = [r for r in rows if r.get("sanitizer")]
    dnf_rows = [r for r in rows if r["status"] == "DNF"]
    err_rows = [r for r in rows if r["status"] == "ERROR"]
    order_rows = [r for r in rows if r.get("order_only_records")]
    notes = []

    # ------------------------------------------------------------ activation
    c_hits = {r["scenario"]: r.get("c_hits") for r in rows if "c_hits" in r}
    go_hits = {r["scenario"]: r.get("go_hit") for r in rows if r.get("go_hit") is not None}
    c_act = go_act = None
    parts = []
    if c_marker:
        if c_marker_linked:
            known = {s: h for s, h in c_hits.items() if h is not None}
            c_act = any(h > 0 for h in known.values()) if known else None
            parts.append("C marker hits per scenario (INJECT_TRACE evaluator build): "
                         + " ".join(f"{s}={c_hits.get(s)}" for s in SCENARIOS if s in c_hits)
                         + f", total {sum(known.values())}")
        else:
            parts.append("C marker declared in meta.json but the variant's paxos.c defines no inject_hit_count "
                         "under -DINJECT_TRACE: activation unknown")
            notes.append("C marker missing from the variant's paxos.c")
    if go_changed and go_marker:
        if go_marker_present:
            go_act = any(go_hits.values()) if go_hits else None
            fired = [s for s in SCENARIOS if go_hits.get(s)]
            parts.append("Go marker fired in: " + (", ".join(fired) if fired else "no scenario")
                         + f" (of {len(go_hits)} searched)")
        else:
            parts.append("Go marker declared in meta.json but injectHit is not defined: activation unknown")
            notes.append("Go marker missing from the variant's server.go")
    if c_act is not None and go_act is not None and c_act != go_act:
        notes.append(f"marker disagreement: C activated={c_act}, Go activated={go_act}")
    known_acts = [x for x in (c_act, go_act) if x is not None]
    activated = any(known_acts) if known_acts else None
    if vid in STATIC_ENTRY and activated is None:
        if static_entry_linked is False:
            activated = False
            parts.append(f"no marker; {STATIC_ENTRY[vid][1:]} is dead-stripped from the evaluator "
                         f"(clang -Wl,-dead_strip, checked with nm), so no input can reach the defect")
        else:
            parts.append(f"no marker; {STATIC_ENTRY[vid][1:]} is linked into the evaluator: activation unknown")
    if not parts:
        parts.append("no activation marker in this variant: activation unknown")
    if go_changed:
        parts.append(f"server.go machine code differs from the original's: {go_code_differs}")
        if go_code_differs is False:
            notes.append("the variant's server.go compiles to the same server.go machine code as go_original "
                         "(no effective Go change, or the overlay was not applied)")
        changed = [r["scenario"] for r in rows if r.get("go_export_identical_to_baseline") is False]
        parts.append("Go exports that differ from the baseline exports: "
                     + (", ".join(f"{r['scenario']} (+{r.get('go_records_not_in_baseline')}/"
                                  f"-{r.get('baseline_records_not_in_go')} records)"
                                  for r in rows if r["scenario"] in changed) if changed else "none"))
    activation_detail = "; ".join(parts)

    # -------------------------------------------------------------- evidence
    evidence_kind, evidence = "none", ""
    if det_rows:
        r = det_rows[0]
        s = r["scenario"]
        header = r["_header"]
        if r.get("sanitizer"):
            evidence_kind = "sanitizer"
            _, go_recs, _ = read_records(os.path.join(R, r["go_export"]), False)
            k = locate_sanitizer(ctx, s, header, go_recs, san_bin)
            evidence = f"{s}: {r['sanitizer']}"
            if k is not None:
                rec = go_recs[k]
                rp = replay_record(ctx, f"{s}_REC{rec['id']}", header, rec, san_bin, c1_bin)
                evidence += (f" | triggering input (prefix bisection): REC {rec['id']}: {rec['state']} | "
                             f"{rec['event']} | single-record replay: sanitizer report on the variant "
                             f"{'yes' if rp['variant']['sanitizer'] else 'NO'}, on C1 "
                             f"{'yes' if rp['C1']['sanitizer'] else 'no'}")
            else:
                evidence += " | triggering input not localised (prefix bisection did not reproduce)"
            if r.get("first_mismatch"):
                evidence += f" | also a successor mismatch ({r['comparison_source']} output): {r['first_mismatch']}"
        else:
            evidence_kind = "counterexample"
            rec = r["_first_mismatch_rec"]
            rp = replay_record(ctx, f"{s}_REC{rec['id']}", header, rec, san_bin, c1_bin)
            evidence = (f"{s} {r['first_mismatch']} ({r['mismatching_records']} of {r['records']} records of "
                        f"{s} mismatch) | single-record replay: variant "
                        f"{'differs from Go' if rp['variant']['mismatch'] else 'DOES NOT differ'}, C1 "
                        f"{'differs from Go' if rp['C1']['mismatch'] else 'matches Go'}")
    elif order_rows:
        r = order_rows[0]
        evidence_kind = "trace-difference"
        total = sum(x["order_only_records"] for x in order_rows)
        evidence = (f"order-only difference (successor sets equal, ordered lists differ; not a detection): "
                    f"{total} records in {', '.join(x['scenario'] for x in order_rows)}; first: "
                    f"{r['scenario']} {r['first_order_only']}")
    else:
        evidence = (f"none: 0 mismatching records, 0 non-OK C statuses, no sanitizer output over "
                    f"{n_keys} distinct local transitions")

    # --------------------------------------------------------------- outcome
    group = meta.get("group")
    if det_rows:
        outcome = "DET"
    elif dnf_rows:
        outcome = "DNF"
    elif err_rows:
        outcome = "ERROR"
    elif vid == "BASE" or group == "control":
        outcome = "CLEAN"
    elif activated is None:
        outcome = "CLEAN"
        notes.append("nothing flagged; no activation marker, so MISS-ACT and NOT-ACT cannot be told apart")
    elif activated:
        outcome = "MISS-ACT"
    else:
        outcome = "NOT-ACT"

    if go_changed and mismatch_rows:
        notes.insert(0, "INCONSISTENT INJECTION: Go and C were meant to be changed identically, but their local "
                        "transitions differ in " + ", ".join(r["scenario"] for r in mismatch_rows))
    if go_changed and union_conflicts:
        notes.append(f"union: {union_conflicts} (state, event) pairs have different Go successors in two scenarios")
    if vid == "BASE" or group == "control":
        if det_rows:
            notes.append("flagged although nothing should be (BASE or control): false positive of the driver or of the variant")
    if dnf_rows:
        notes.append("did not finish: " + ", ".join(r["scenario"] for r in dnf_rows)
                     + " (records collected before the stop were compared)")
    for r in err_rows:
        why = r.get("go_search", {}).get("failure") or "; ".join(r.get("problems", [])) or r.get("note", "")
        notes.append(f"ERROR in {r['scenario']}: {why}")
    if san_rows and mismatch_rows:
        notes.append("sanitizer output in " + ", ".join(r["scenario"] for r in san_rows))
    if order_rows and det_rows:
        notes.append("order-only differences in " + ", ".join(r["scenario"] for r in order_rows))

    if mismatch_rows or not san_rows:
        detections, population = len(flagged_keys), n_keys
        unit = "distinct local transitions (state, event) with a successor-set mismatch or a non-OK C status, out of the distinct local transitions evaluated"
    else:
        detections, population = len(san_rows), len([r for r in rows if r.get("records")])
        unit = "scenarios whose sanitized evaluator run reported a sanitizer error, out of the scenarios evaluated"
    notes.append(f"detections/population: {unit}")
    per = " ".join(f"{r['scenario']}:{r['status']}({r.get('mismatching_records', 0)}/{r.get('records', 0)})" for r in rows)
    notes.append(f"per scenario (status(mismatching/records)): {per}")
    notes.append(f"union of the exports: {union_distinct} distinct local transitions")
    if not go_changed:
        notes.append("Go side: baseline exports verify/equiv/out/scen/<S>_go.txt reused, sha256 verified")

    # ---------------------------------------------------------- side files
    scen_json = []
    for r in rows:
        r = {k: v for k, v in r.items() if not k.startswith("_")}
        scen_json.append(r)
    with open(os.path.join(ctx.out, "scenarios.json"), "w") as f:
        json.dump(scen_json, f, indent=2)
        f.write("\n")
    ctx.say("")
    ctx.say("| Scenario | Go export | Records | Compared | Set-equal | Ordered-equal | Mismatching | C status not OK | "
            "Sanitizer | Order-only | C hits | Go hit | Status |")
    ctx.say("| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |")
    for r in rows:
        ctx.say(f"| {r['scenario']} | {r['go_search']['status']} | {r.get('records', 0)} | {r.get('compared', '-')} | "
                f"{r.get('set_equal', '-')} | "
                f"{r.get('ordered_equal', '-')} | {r.get('mismatching_records', '-')} | {r.get('c_status_not_ok', '-')} | "
                f"{'yes' if r.get('sanitizer') else 'no'} | {r.get('order_only_records', '-')} | {r.get('c_hits')} | "
                f"{r.get('go_hit')} | {r['status']} |")
    ctx.say(f"activation: {activated} ({activation_detail})")
    ctx.say(f"evidence ({evidence_kind}): {evidence}")
    for n in notes:
        ctx.say(f"note: {n}")

    # Large text outputs are kept compressed; the build directory is removed.
    for name in sorted(os.listdir(ctx.scen)):
        if name.endswith("_C.txt") or (go_changed and name.endswith("_go.txt")):
            p = os.path.join(ctx.scen, name)
            with open(p, "rb") as src, gzip.GzipFile(p + ".gz", "wb", mtime=0) as dst:
                shutil.copyfileobj(src, dst)
            os.remove(p)
    if os.environ.get("M5_KEEP_BUILD") != "1":
        shutil.rmtree(ctx.build, ignore_errors=True)

    wall = round(time.time() - t0, 1)
    ctx.say(f"wall: {wall} s; peak RSS of the evaluation runs: {round(ctx.peak_mb, 1)} MB")
    return {
        "method": "M5",
        "variant": vid,
        "outcome": outcome,
        "activated": activated,
        "activation_detail": activation_detail,
        "evidence_kind": evidence_kind,
        "evidence": evidence,
        "detections": detections,
        "population": population,
        "wall_s": wall,
        "peak_mb": round(ctx.peak_mb, 1) if ctx.peak_mb else None,
        "dnf_runs": ctx.dnf_runs,
        "notes": " | ".join(notes),
    }


if __name__ == "__main__":
    sys.exit(main())
