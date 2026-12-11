#!/usr/bin/env python3
"""M6: independent monitor and progress analysis of verify/monitor, on one variant's Go code.

Called by verify/inject/methods/M6.sh <ID> from the repository root. See
verify/inject/methods/M6.md for the method, the commands and the decision rules.

Writes only verify/inject/results/M6/<ID>/ (replaced as a whole) and, when the
reference for unmodified Go is missing or stale, verify/inject/methods/m6/base_ref/.
Everything runs sequentially. The million-state scenarios (S2b, S1b, S2c) and
the hunts in them go only through verify/tools/run_capped.py.
"""
import hashlib
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import textwrap
import time

ROOT = os.getcwd()
GO = os.path.join(ROOT, "go_original")
PKG = os.path.join(GO, "pkg")
M6DIR = os.path.join(ROOT, "verify", "inject", "methods", "m6")
DRIVER = os.path.join(M6DIR, "search_driver_m6.go")
DUMP_C = os.path.join(M6DIR, "inject_dump.c")
MONITOR = os.path.join(ROOT, "verify", "monitor", "monitor", "monitor.go")
BASELINE_OUT = os.path.join(ROOT, "verify", "monitor", "out")
SERVER_GO = os.path.join(PKG, "paxos", "server.go")
ORACLE = os.path.join(ROOT, "tests", "go_oracle_test.go")
RUN_CAPPED = os.path.join(ROOT, "verify", "tools", "run_capped.py")
FAULTS = os.environ.get("M6_FAULTS_DIR", os.path.join(ROOT, "verify", "inject", "faults"))
RESULTS = os.environ.get("M6_RESULTS_DIR", os.path.join(ROOT, "verify", "inject", "results", "M6"))
BASE_REF = os.environ.get("M6_BASE_REF_DIR", os.path.join(M6DIR, "base_ref"))

SMALL = ["S3", "S3d", "S1c", "S0", "S3r", "S1a", "S2a"]
LARGE = ["S2b", "S1b", "S2c"]
S3FAM = {"S3", "S3d", "S3r"}
CAP_GB, CAP_S = 8, 900          # heavy runs (SCENARIOS.md, EXPECTATIONS.md M5/M6)
SELF_LIMIT_MB = 800             # direct runs must stay well under 1 GB
SAFETY = {"Q2a", "Q2b", "Q3", "Q4", "Q5a", "Q5b", "accept-evidence-mismatch"}
DIAGNOSTIC = {"H1", "H2", "H3"}

# verify/monitor/RESULTS.md section 3 and 6 (unmodified code), for the BASE calibration.
RESULTS_MD = {
    "S3": dict(proto=(23, 33), hist=(23, 33), depth=11, term=(2, 0, 1, 0)),
    "S3d": dict(proto=(37, 56), hist=(37, 56), depth=11, term=(6, 1, 1, 0)),
    "S1c": dict(proto=(847, 2746), hist=(991, 3070), depth=16, term=(0, 0, 0, 4)),
    "S0": dict(proto=(883, 2842), hist=(883, 2842), depth=16, term=(0, 0, 0, 1)),
    "S3r": dict(proto=(1114, 2989), hist=(1154, 3061), depth=22, term=(14, 0, 9, 0)),
    "S1a": dict(proto=(24676, 121270), hist=(24676, 121270), depth=17, term=(20, 0, 4, 8)),
    "S2a": dict(proto=(152462, 796736), hist=(152462, 796736), depth=23, term=(0, 0, 0, 4)),
    "S2b": dict(proto=(1625357, 10412010), hist=(2054471, 12752517), depth=32, term=(0, 0, 0, 15)),
    "S1b": dict(proto=(2305022, 14283573), hist=(3061306, 18279531), depth=31, term=(4, 0, 0, 27)),
    "S2c": dict(proto=(5149125, 31935104), hist=(6127873, 37181344), depth=32, term=(0, 0, 0, 58)),
}
RESULTS_MD_DEAD = {"S3": (1, 2), "S3d": (1, 16), "S3r": (79, 212)}  # (goal states, dead states), section 7


def sha(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def kv(text):
    """key=value tokens of a line; '(of_which_x=3)' counts too."""
    out = {}
    for tok in text.split():
        tok = tok.strip("(),")
        if "=" in tok:
            k, v = tok.split("=", 1)
            out[k] = v
    return out


def num(x):
    try:
        return int(x)
    except (TypeError, ValueError):
        try:
            return float(str(x).rstrip("sMB"))
        except ValueError:
            return None


class Ctx:
    def __init__(self, vid):
        self.vid = vid
        self.out = os.path.join(RESULTS, vid)
        self.runs = []          # every process started, with exit status, wall, peak
        self.t0 = time.time()
        b = os.environ.get("M6_CALL_BUDGET_S")
        self.budget = float(b) if b else None  # wall-clock budget of this call (resume afterwards)

    def over_budget(self, reserve=0.0):
        return self.budget is not None and time.time() - self.t0 > self.budget - reserve

    def path(self, *p):
        return os.path.join(self.out, *p)

    def log(self, msg):
        line = time.strftime("%H:%M:%S") + " " + msg
        print("M6 " + line, flush=True)
        with open(self.path("driver.log"), "a") as f:
            f.write(line + "\n")


# ---------------------------------------------------------------------------
# processes

def run(ctx, name, cmd, cwd, env_extra, log, capped):
    env = dict(os.environ)
    env.update(env_extra)
    if capped:
        env["GOGC"] = "50"
        env["GOMEMLIMIT"] = "6GiB"
        cmd = [sys.executable, RUN_CAPPED, "--mem-gb", str(CAP_GB), "--time-s", str(CAP_S), "--"] + cmd
    start = time.time()
    interrupted = False
    with open(log, "w") as f:
        f.write("# cwd: %s\n# env: %s\n# cmd: %s\n" % (cwd, " ".join("%s=%s" % kv_ for kv_ in sorted(env_extra.items())),
                                                       " ".join(cmd)))
        f.flush()
        proc = subprocess.Popen(cmd, cwd=cwd, env=env, stdout=f, stderr=subprocess.STDOUT)
        while True:
            try:
                st = proc.wait(timeout=1.0)
                break
            except subprocess.TimeoutExpired:
                if capped and ctx.budget is not None and time.time() - ctx.t0 > ctx.budget:
                    # M6_CALL_BUDGET_S: cancel through run_capped (it relays SIGTERM to its
                    # watchdog, which kills the command's process group, or, if still queued,
                    # exits as soon as it gets the lock without starting anything).
                    proc.send_signal(signal.SIGTERM)
                    try:
                        st = proc.wait(timeout=30)
                    except subprocess.TimeoutExpired:
                        st = -1
                    interrupted = True
                    break
    wall = time.time() - start
    with open(log, "a") as f:
        f.write("exit=%d\n" % st)
        if interrupted:
            f.write("INTERRUPTED: per-call budget M6_CALL_BUDGET_S=%s reached; cancelled through run_capped\n" % ctx.budget)
    text = open(log, errors="replace").read()
    rec = {"name": name, "capped": capped, "exit": st, "wall_s": round(wall, 2), "log": os.path.relpath(log, ROOT)}
    if interrupted:
        rec["interrupted"] = True
    m = re.search(r"run_capped: (\S+) wall=([\d.]+)s peak_rss=([\d.]+)GB", text)
    if m:
        rec["run_capped"] = m.group(1)
        rec["capped_wall_s"] = float(m.group(2))
        rec["peak_mb"] = round(float(m.group(3)) * 1024)
        rec["queue_wait_s"] = round(max(0.0, wall - float(m.group(2))), 1)
    else:
        peaks = [float(x) for x in re.findall(r"peak_rss=(\d+)MB", text)]
        rec["peak_mb"] = max(peaks) if peaks else None
    if capped and st in (124, 137) and not interrupted:
        rec["dnf"] = {124: "time limit %d s" % CAP_S, 137: "memory cap %d GB" % CAP_GB}[st]
    ctx.runs.append(rec)
    return rec, text


def go_test(ctx, name, overlay, test, env_extra, log, capped=False):
    cmd = ["go", "test", "-vet=off", "-timeout", "30m", "-overlay", overlay, "./pkg/paxos",
           "-run", "^%s$" % test, "-count=1", "-v"]
    return run(ctx, name, cmd, GO, env_extra, log, capped)


_GO_VERSION = None


def go_version():
    global _GO_VERSION
    if _GO_VERSION is None:
        _GO_VERSION = subprocess.run(["go", "version"], capture_output=True, text=True).stdout.strip()
    return _GO_VERSION


def fingerprint(kind, s, server_src, extra):
    """Every input a scenario or hunt run depends on (M6_RESUME reuses a log only when this matches)."""
    d = {"kind": kind, "scenario": s, "driver": sha(DRIVER), "monitor": sha(MONITOR), "server": sha(server_src or SERVER_GO),
         "caps": [CAP_GB, CAP_S, SELF_LIMIT_MB], "go": go_version(), "extra": extra}
    return hashlib.sha256(json.dumps(d, sort_keys=True).encode()).hexdigest()


def save_cached(ctx, stem, fp, rec, runlabel):
    json.dump({"fingerprint": fp, "rec": rec, "run": runlabel}, open(ctx.path(stem + ".run.json"), "w"), indent=1)


def load_cached(ctx, stem, fp):
    pj, lg = ctx.path(stem + ".run.json"), ctx.path(stem + ".log")
    if not (os.path.exists(pj) and os.path.exists(lg)):
        return None
    d = json.load(open(pj))
    if d.get("fingerprint") != fp:
        return None
    rec = dict(d["rec"], reused=True)
    ctx.runs.append(rec)
    return rec, open(lg, errors="replace").read(), d["run"]


def write_overlay(path, mapping):
    with open(path, "w") as f:
        json.dump({"Replace": mapping}, f, indent=1)


def search_overlay(server_src):
    m = {os.path.join(PKG, "paxosmon", "monitor.go"): MONITOR,
         os.path.join(PKG, "paxos", "zz_m6_search_test.go"): DRIVER}
    if server_src:
        m[SERVER_GO] = server_src
    return m


def replay_overlay(server_src):
    m = {os.path.join(PKG, "paxos", "translation_trace_test.go"): ORACLE}
    if server_src:
        m[SERVER_GO] = server_src
    return m


# ---------------------------------------------------------------------------
# logs

def parse_baseline(s):
    """verify/monitor/out/scn_<S>.log (the original driver on unmodified code)."""
    p = os.path.join(BASELINE_OUT, "scn_%s.log" % s)
    b = {"log": os.path.relpath(p, ROOT), "classes": [], "progress": []}
    for line in open(p, errors="replace"):
        line = line.rstrip("\n")
        h = "MON %s/with-history " % s
        if not line.startswith(h):
            continue
        rest = line[len(h):]
        if rest.startswith("FINISHED"):
            d = kv(rest)
            b["states"], b["edges"], b["max_depth"] = num(d["states"]), num(d["edges"]), num(d["max_depth"])
        elif rest.startswith("projection:"):
            d = kv(rest)
            b["protocol_states"], b["protocol_edges"] = num(d["protocol_states"]), num(d["protocol_edges"])
        elif rest.startswith("terminal states:"):
            d = kv(rest)
            b["terminals"] = [num(d[str(k)]) for k in range(4)]
        elif rest.startswith("  terminal class"):
            b["classes"].append(rest.split("): ", 1)[1])
        elif rest.startswith("alarm_edges="):
            b["alarm_edges"] = num(rest.split("=", 1)[1])
        elif rest.startswith("antecedents (states):"):
            b["s1s2_states"] = num(kv(rest)["s1_and_s2_learned"])
        elif rest.startswith("witness counts:"):
            b["witness"] = rest.split(": ", 1)[1]
        elif rest.startswith("PROGRESS") and "event" not in rest and "end state" not in rest:
            b["progress"].append(rest)
            if rest.startswith("PROGRESS goal="):
                d = kv(rest.split(":", 1)[1])
                b["dead_states"], b["goal_states"] = num(d["dead_states"]), num(d["goal_states"])
    t = b["terminals"]
    b["max_learners"] = max(k for k in range(4) if t[k] > 0)
    b["min_learners"] = min(k for k in range(4) if t[k] > 0)
    return b


def parse_examples(text):
    exs, cur = [], None
    for line in text.splitlines():
        if line.startswith("M6_EXAMPLE_BEGIN "):
            f = line.split()
            cur = {"scenario": f[1], "kind": f[2], "events": num(f[3].split("=")[1]),
                   "prefix_events": num(f[4].split("=")[1]), "fixture": [], "expect": {}, "expect_out": [], "note": "",
                   "prefix": "", "path": "", "last": None}
        elif cur is None:
            continue
        elif line.startswith("M6_EXAMPLE_NOTE "):
            cur["note"] = line[len("M6_EXAMPLE_NOTE "):]
        elif line.startswith("M6_EXAMPLE_PREFIX "):
            cur["prefix"] = line[len("M6_EXAMPLE_PREFIX "):]
        elif line.startswith("M6_EXAMPLE_PATH "):
            cur["path"] = line[len("M6_EXAMPLE_PATH "):]
        elif line.startswith("M6_EXAMPLE_DROPS "):
            cur["drops_left_out"] = num(line.split()[1])
        elif line.startswith("M6_FIXTURE "):
            cur["fixture"].append(line[len("M6_FIXTURE "):])
        elif line.startswith("M6_EXPECT_LAST "):
            cur["last"] = line[len("M6_EXPECT_LAST "):]
        elif line.startswith("M6_EXPECT_OUT "):
            cur["expect_out"].append(line[len("M6_EXPECT_OUT "):])
        elif line.startswith("M6_EXPECT "):
            f = line.split(None, 2)
            cur["expect"][int(f[1])] = kv(f[2])
        elif line.startswith("M6_EXAMPLE_END"):
            exs.append(cur)
            cur = None
    return exs


def parse_scenario_log(s, text):
    r = {"classes": {}, "first_alarm": None, "alarm_texts": [], "progress_lines": []}
    for line in text.splitlines():
        if line.startswith("M6 SCN %s " % s):
            d = kv(line)
            r["finished"] = d.get("finished") == "true"
            if "aborted" in line:
                r["aborted"] = line.split("aborted=", 1)[1]
            for k in ("states", "edges", "protocol_states", "protocol_edges", "max_depth"):
                if k in d:
                    r[k] = num(d[k])
            if "time" in d:
                r["search_s"] = num(d["time"])
            r["mode"] = d.get("mode")
        elif line.startswith("M6 GOAL %s " % s):
            d = kv(line)
            r["goal"] = {"name": d["goal"], "goal_states": num(d["goal_states"]),
                         "s1s2_states": num(d["s1s2_states"]), "all3_states": num(d["all3_states"])}
        elif line.startswith("M6 TERMINALS %s " % s):
            d = kv(line)
            r["terminals"] = [num(d["l%d" % k]) for k in range(4)]
            r["new_deficient"] = num(d["new_deficient"])
            r["deficit"] = num(d.get("deficit"))
        elif line.startswith("M6 TCLASS %s " % s):
            head, cls = line.split(" class=", 1)
            d = kv(head)
            r["classes"][cls] = {"count": num(d["count"]), "depth": num(d["depth"]),
                                 "new_deficient": d["new_deficient"] == "true"}
        elif line.startswith("M6 ALARMS %s " % s):
            d = kv(line)
            r["alarm_edges"] = num(d["edges"])
            r["alarm_props"] = {} if d["props"] == "-" else {p.split(":")[0]: num(p.split(":")[1]) for p in d["props"].split(",")}
        elif line.startswith("M6 FIRST_ALARM %s " % s):
            d = kv(line)
            r["first_alarm"] = {"depth": num(d["depth"]), "props": d["props"].split(",")}
        elif line.startswith("M6 FIRST_ALARM_TEXT %s " % s):
            r["alarm_texts"].append(line[len("M6 FIRST_ALARM_TEXT %s " % s):])
        elif line.startswith("M6 DEAD %s " % s):
            r["dead"] = {k: (num(v) if num(v) is not None else v) for k, v in kv(line).items()}
        elif line.startswith("M6 CROSSCHECK %s " % s):
            r["crosscheck"] = "ok=true" in line
        elif line.startswith("M6 SCENARIO_DONE %s" % s):
            r["done"] = True
        elif line.startswith("M6 SCENARIO_ABORTED %s" % s):
            r["self_guard"] = True
        elif line.startswith("MON %s/with-history witness counts: " % s):
            r["witness"] = line.split("witness counts: ", 1)[1]
        elif line.startswith("MON %s/with-history PROGRESS" % s) and "event" not in line and "end state" not in line:
            r["progress_lines"].append(line[len("MON %s/with-history " % s):])
        elif line.startswith("M6 REF_WRITTEN %s" % s):
            r["ref_written"] = True
    if r["first_alarm"] is not None:
        r["first_alarm"]["text"] = r["alarm_texts"]
    m = re.search(r"^panic: (.*)$", text, re.M)
    if m:
        r["panic"] = m.group(1)
    r["examples"] = parse_examples(text)
    return r


def normalized_mon_lines(text, s):
    """MON lines of one scenario without timing, memory and progress lines (for the BASE comparison)."""
    out = []
    for line in text.splitlines():
        if not line.startswith("MON ") or line.startswith("MON mode="):
            continue
        if " progress: " in line or "process peak_rss" in line or "/example:" in line:
            continue
        line = re.sub(r" time=[\d.]+s", "", line)
        line = re.sub(r" peak_rss=\d+MB", "", line)
        out.append(line)
    return out


# ---------------------------------------------------------------------------
# reference on unmodified Go (dead/live per protocol configuration)

def ref_manifest_expected():
    return {"driver": sha(DRIVER), "monitor": sha(MONITOR), "server_go": sha(SERVER_GO)}


def ref_valid():
    mp = os.path.join(BASE_REF, "manifest.json")
    if not os.path.exists(mp):
        return False
    try:
        m = json.load(open(mp))
    except ValueError:
        return False
    if m.get("hashes") != ref_manifest_expected():
        return False
    return all(os.path.exists(os.path.join(BASE_REF, "%s.ref" % s)) for s in SMALL)


def install_ref(tmpdir, dead_counts, source):
    os.makedirs(BASE_REF, exist_ok=True)
    for s in SMALL:
        os.replace(os.path.join(tmpdir, "%s.ref" % s), os.path.join(BASE_REF, "%s.ref" % s))
    man = {"hashes": ref_manifest_expected(), "dead": dead_counts, "written_by": source,
           "date_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
           "format": "17-byte records: 16-byte truncated SHA-256 of the protocol key (incl. budgets), 1 byte dead(1)/live(0); goal per M6.md"}
    tmp = os.path.join(BASE_REF, "manifest.json.tmp%d" % os.getpid())
    json.dump(man, open(tmp, "w"), indent=1)
    os.replace(tmp, os.path.join(BASE_REF, "manifest.json"))


def ensure_ref(ctx):
    if ref_valid():
        ctx.log("BASE reference %s is current" % os.path.relpath(BASE_REF, ROOT))
        return True
    ctx.log("BASE reference missing or stale: regenerating it on unmodified Go (small scenarios, direct)")
    tmpdir = ctx.path("base_ref_gen")
    os.makedirs(tmpdir, exist_ok=True)
    ov = ctx.path("overlay_search_base.json")
    write_overlay(ov, search_overlay(None))
    dead = {}
    for s in SMALL:
        rec, text = go_test(ctx, "base_ref:%s" % s, ov, "TestM6Search",
                            {"MON_SCENARIOS": s, "M6_SELF_LIMIT_MB": str(SELF_LIMIT_MB),
                             "M6_REF_OUT": os.path.join(tmpdir, "%s.ref" % s)},
                            os.path.join(tmpdir, "scn_%s.log" % s))
        r = parse_scenario_log(s, text)
        if rec["exit"] != 0 or not r.get("done") or not r.get("ref_written"):
            ctx.log("BASE reference generation failed in %s (exit %d)" % (s, rec["exit"]))
            return False
        dead[s] = r["dead"]
    install_ref(tmpdir, dead, "M6.sh %s (regenerated)" % ctx.vid)
    return True


# ---------------------------------------------------------------------------
# replays (L1 evidence)

def trace_final(lines):
    """Rebuild the final node states and the last step's chosen outbox from PAXOS_TRACE lines."""
    nodes, steps = {}, 0
    cur = None  # current step: {"branch", "target", "succ": [(fields, [msgs])]}
    last_out = None
    mode = None

    def close():
        nonlocal cur, last_out
        if cur is not None and cur["target"] is not None and cur["branch"] < len(cur["succ"]):
            fields, msgs = cur["succ"][cur["branch"]]
            nodes[cur["target"]] = fields
            last_out = msgs
        cur = None

    for line in lines:
        f = line.split(None, 1)
        if not f:
            continue
        tag, rest = f[0], (f[1] if len(f) > 1 else "")
        if tag == "CASE":
            close()
            nodes, steps, last_out = {}, 0, None
        elif tag == "INITIAL":
            d = kv(rest)
            nodes[int(d["me"])] = d
        elif tag == "STEP":
            close()
            toks = rest.split()
            cur = {"branch": int(toks[-1]), "target": None, "succ": []}
            steps += 1
            mode = None
        elif tag == "PARENT" and cur is not None:
            cur["target"] = int(kv(rest)["me"])
            mode = "parent"
        elif tag == "SUCCESSOR" and cur is not None:
            cur["succ"].append((kv(rest), []))
            mode = "succ"
        elif tag == "MESSAGE" and cur is not None and mode == "succ":
            cur["succ"][-1][1].append(re.sub(r" hash=\S+$", "", rest))
    close()
    return nodes, last_out, steps


FIELDS = ["np", "na", "va", "agreed", "n", "phase", "max", "value", "success", "responses", "bits", "session", "initial"]


def compare_end(ex, nodes, last_out):
    diffs = []
    for i, want in sorted(ex["expect"].items()):
        got = nodes.get(i)
        if got is None:
            diffs.append("node %d missing" % i)
            continue
        for k in FIELDS:
            if want.get(k, "") != got.get(k, ""):
                diffs.append("node s%d %s: expected %s, replay %s" % (i + 1, k, want.get(k, ""), got.get(k, "")))
    if ex["last"] and ex["last"] != "drop":
        if sorted(ex["expect_out"]) != sorted(last_out or []):
            diffs.append("last outbox: expected %s, replay %s" % (ex["expect_out"], last_out))
    return diffs


def fixture_reject(text):
    m = re.search(r"fixture line (\d+): ([^\n]*)", text)
    return ("fixture line %s: %s" % (m.group(1), m.group(2).strip())) if m else None


def classify_replay(ex, text, exit_code, fixture_lines):
    lines = [l[len("PAXOS_TRACE "):] for l in text.splitlines() if l.startswith("PAXOS_TRACE ")]
    nodes, last_out, steps = trace_final(lines)
    res = {"exit": exit_code, "trace_lines": len(lines), "steps_replayed": steps, "steps_in_fixture": fixture_lines}
    san = re.search(r"(ERROR: AddressSanitizer[^\n]*|runtime error:[^\n]*|SUMMARY: \w+Sanitizer[^\n]*)", text)
    if san:
        res["sanitizer"] = san.group(1)
    rej = fixture_reject(text)
    pan = re.search(r"^panic: ([^\n]*)", text, re.M)
    if exit_code != 0 or rej or pan:
        res["result"] = "rejected"
        res["detail"] = rej or (pan.group(1) if pan else "exit %d" % exit_code)
        return res, lines
    diffs = compare_end(ex, nodes, last_out)
    if diffs:
        res["result"] = "different-end-state"
        res["detail"] = "; ".join(diffs[:6])
    else:
        res["result"] = "reached"
        res["detail"] = "all %d steps replayed; end state of s1,s2,s3 and the last outbox equal the search's" % steps
    return res, lines


def build_c_trace(ctx, meta):
    src = meta.get("c_source")
    if not src:
        return None, "no C source in meta.json"
    hdr = os.path.join(ROOT, meta.get("c_header_dir") or "c1")
    exe = ctx.path("trace_c")
    base = ["clang", "-std=c11", "-Wall", "-Wextra", "-pedantic", "-g", "-fsanitize=address,undefined",
            "-fno-sanitize-recover=undefined", "-DINJECT_TRACE", "-I", hdr, os.path.join(ROOT, src),
            os.path.join(hdr, "hash.c"), os.path.join(ROOT, "tests", "trace_format.c"),
            os.path.join(ROOT, "tests", "trace.c"), DUMP_C, "-o", exe]
    rec, text = run(ctx, "clang trace (-Werror)", base[:4] + ["-Werror"] + base[4:], ROOT, {}, ctx.path("trace_c_build.log"), False)
    note = "built with -Werror as verify/reference/replay.sh, plus -DINJECT_TRACE and m6/inject_dump.c"
    if rec["exit"] != 0:
        rec, text = run(ctx, "clang trace", base, ROOT, {}, ctx.path("trace_c_build_nowerror.log"), False)
        note = "-Werror build failed (see trace_c_build.log); built without -Werror"
        if rec["exit"] != 0:
            return None, "C trace build failed (see trace_c_build_nowerror.log)"
    return exe, note


def replay_examples(ctx, meta, examples, server_src):
    if not examples:
        return
    ov_var = ctx.path("overlay_replay_variant.json")
    ov_base = ctx.path("overlay_replay_base.json")
    write_overlay(ov_var, replay_overlay(server_src))
    write_overlay(ov_base, replay_overlay(None))
    c_exe, c_note = build_c_trace(ctx, meta)
    for i, ex in enumerate(examples):
        tag = "ex%d_%s_%s" % (i + 1, ex["scenario"], ex["kind"])
        fx = ctx.path(tag + ".fixture.txt")
        # tests/trace.c reads lines into a 192-byte buffer: keep every comment line short.
        com = ["M6 example %s: %s in scenario %s (variant %s)" % (tag, ex["kind"], ex["scenario"], ctx.vid)]
        if ex["prefix"]:
            com.append("S0 prefix to the S1c root: %s" % ex["prefix"])
        com.append("path: %s" % ex["path"])
        if ex.get("drops_left_out"):
            com.append("%d drop(s) left out: a dropped message is never delivered" % ex["drops_left_out"])
        com.append("Format: see the header of tests/scenarios.txt.")
        with open(fx, "w") as f:
            for c in com:
                for w in textwrap.wrap(c, 120):
                    f.write("# " + w + "\n")
            f.write("\n".join(ex["fixture"]) + "\n")
        ex["fixture_file"] = os.path.relpath(fx, ROOT)
        nsteps = len(ex["fixture"]) - 1
        ex["replay"] = {}
        # Go, variant
        hit = ctx.path(tag + ".go.hit")
        if os.path.exists(hit):
            os.remove(hit)
        rec, text = go_test(ctx, "replay go variant " + tag, ov_var, "TestPaxosTranslationTrace",
                            {"PAXOS_TRACE_FIXTURE": fx, "INJECT_TRACE_FILE": hit}, ctx.path(tag + ".go.log"))
        res, lines = classify_replay(ex, text, rec["exit"], nsteps)
        open(ctx.path(tag + ".go.trace"), "w").write("\n".join("PAXOS_TRACE " + l for l in lines) + "\n")
        res["marker_fired"] = os.path.exists(hit) if meta.get("go_marker") else None
        ex["replay"]["go_variant"] = res
        go_lines = lines
        # Go, unmodified (contrast)
        rec, text = go_test(ctx, "replay go BASE " + tag, ov_base, "TestPaxosTranslationTrace",
                            {"PAXOS_TRACE_FIXTURE": fx}, ctx.path(tag + ".go_base.log"))
        res, _ = classify_replay(ex, text, rec["exit"], nsteps)
        ex["replay"]["go_base"] = res
        # C, variant (ASan + UBSan)
        if c_exe:
            hit = ctx.path(tag + ".c.hit")
            if os.path.exists(hit):
                os.remove(hit)
            rec, text = run(ctx, "replay c variant " + tag, [c_exe, fx], ROOT,
                            {"PAXOS_TRACE_FIXTURE": fx, "INJECT_TRACE_FILE": hit}, ctx.path(tag + ".c.log"), False)
            res, lines = classify_replay(ex, text, rec["exit"], nsteps)
            open(ctx.path(tag + ".c.trace"), "w").write("\n".join("PAXOS_TRACE " + l for l in lines) + "\n")
            res["build"] = c_note
            if meta.get("c_marker") and os.path.exists(hit):
                res["marker_hits"] = num(open(hit).read().strip())
            res["identical_to_go_trace"] = lines == go_lines
            ex["replay"]["c_variant"] = res
        else:
            ex["replay"]["c_variant"] = {"result": "not-run", "detail": c_note}
        gv, cv = ex["replay"]["go_variant"]["result"], ex["replay"]["c_variant"]["result"]
        ex["L1"] = gv == "reached" and cv == "reached"
        ctx.log("replay %s: Go variant %s, C variant %s, Go BASE %s" % (tag, gv, cv, ex["replay"]["go_base"]["result"]))


# ---------------------------------------------------------------------------
# decision

def decide_scenario(s, r, base, ref_dead):
    flags = []
    if r.get("alarm_edges"):
        props = set(r["alarm_props"])
        real = props - {"monitor-input"}
        if real & SAFETY:
            flags.append("safety-alarm")
        if real & DIAGNOSTIC:
            flags.append("diagnostic-alarm")
        if "monitor-input" in props:
            r["monitor_input_alarm"] = True
    pl = []
    g = r.get("goal")
    if g is not None:
        base_reach = (base["s1s2_states"] > 0) if s in S3FAM else (base["terminals"][3] > 0)
        if base_reach and g["goal_states"] == 0:
            pl.append("goal %s unreachable: 0 goal states (BASE: %s)" % (
                g["name"], ("%d states with s1 and s2 learned" % base["s1s2_states"]) if s in S3FAM
                else ("%d terminal states with all three learned" % base["terminals"][3])))
    if r.get("deficit"):
        lv = [k for k in range(4) if k < base["min_learners"] and r["terminals"][k] > 0]
        pl.append("%d terminal state(s) with fewer learners (%s) than every BASE terminal state (BASE minimum %d)"
                  % (r["deficit"], ",".join(map(str, lv)), base["min_learners"]))
    diag = []
    if r.get("new_deficient"):
        cls = [c for c, v in r["classes"].items() if v["new_deficient"]]
        diag.append("diagnostic only: %d terminal state(s) below the BASE maximum (%d learners) in %d class(es) absent on BASE, e.g. '%s'"
                    % (r["new_deficient"], base["max_learners"], len(cls), cls[0] if cls else "?"))
    r["diagnostics"] = diag
    d = r.get("dead")
    if d and d.get("dead_live_on_base"):
        pl.append("%d dead state(s) (%d protocol configurations) whose configuration is live on BASE (goal %s)"
                  % (d["dead_live_on_base"], d["dead_live_on_base_protocol_keys"], d["goal"]))
    if pl:
        flags.append("progress-loss")
    r["progress_loss"] = pl
    r["flags"] = flags
    # comparison with the baseline log, recorded for every scenario
    cmp_ = {}
    if r.get("terminals") is not None:
        cmp_["terminals_by_learned"] = {"variant": r["terminals"], "base": base["terminals"]}
    if g is not None:
        cmp_["goal_states"] = {"variant": g["goal_states"],
                               "base": base["s1s2_states"] if s in S3FAM else ref_dead.get(s, {}).get("goal_states"),
                               "base_source": "baseline log (W9)" if s in S3FAM else "m6/base_ref manifest (lean: not available)"}
        cmp_["s1s2_states"] = {"variant": g["s1s2_states"], "base": base["s1s2_states"]}
    if d:
        cmp_["dead_states"] = {"variant": d.get("dead_states"),
                               "base": base.get("dead_states") if s in S3FAM else ref_dead.get(s, {}).get("dead_states")}
    if r.get("states") is not None:
        cmp_["with_history_states_edges"] = {"variant": [r.get("states"), r.get("edges")], "base": [base["states"], base["edges"]]}
    r["vs_base"] = cmp_


def base_calibration(results, texts, baselines, ref_dead, scen):
    """BASE only: compare every count with the baseline logs and with RESULTS.md section 3/6/7."""
    out, ok = [], True
    for s in SMALL + LARGE:
        r = results.get(s)
        if s not in scen:
            out.append("%s: not run in this invocation (M6_SCENARIOS)" % s)
            continue
        if not r or not r.get("done"):
            out.append("%s: not finished" % s)
            ok = False
            continue
        e = RESULTS_MD[s]
        chk = []
        chk.append(("protocol states/edges", (r["protocol_states"], r["protocol_edges"]), e["proto"]))
        chk.append(("with-history states/edges", (r["states"], r["edges"]), e["hist"]))
        chk.append(("max depth", r["max_depth"], e["depth"]))
        chk.append(("terminals by learned", tuple(r["terminals"]), e["term"]))
        chk.append(("alarm edges", r["alarm_edges"], 0))
        if s in RESULTS_MD_DEAD:
            gs = [l for l in r["progress_lines"] if l.startswith("PROGRESS goal=")]
            d = kv(gs[0].split(":", 1)[1]) if gs else {}
            chk.append(("goal/dead states", (num(d.get("goal_states")), num(d.get("dead_states"))), RESULTS_MD_DEAD[s]))
        bad = [c for c in chk if c[1] != c[2]]
        same_log = normalized_mon_lines(texts[s], s) == normalized_mon_lines(open(os.path.join(BASELINE_OUT, "scn_%s.log" % s), errors="replace").read(), s)
        if bad or not same_log:
            ok = False
        out.append("%s: %s; MON lines %s the baseline log" % (
            s, "all counts equal RESULTS.md" if not bad else "DIFFER: " + "; ".join("%s %s vs %s" % c for c in bad),
            "identical to" if same_log else "DIFFER from"))
    return ok, out


def first_evidence(results, order):
    """The alarm evidence to report: the replayed (L1) example with the fewest events, else any."""
    cands = []
    for s in order:
        r = results.get(s)
        if not r:
            continue
        for ex in r.get("examples", []):
            if ex["kind"] == "alarm":
                cands.append((0 if ex.get("L1") else 1, ex["prefix_events"] + ex["events"], order.index(s), ex))
    cands.sort(key=lambda c: c[:3])
    return cands[0][3] if cands else None


def describe_alarm_example(ex):
    rp = ex.get("replay", {})
    return ("%s event %d: %s; path: %s%s; fixture %s; replay: Go variant %s, C variant %s, Go BASE %s" % (
        ex["scenario"], ex["events"], ex["note"], ("[S0 prefix of %d events] " % ex["prefix_events"]) if ex["prefix_events"] else "",
        ex["path"], ex.get("fixture_file", "?"),
        rp.get("go_variant", {}).get("result", "not-run"), rp.get("c_variant", {}).get("result", "not-run"),
        rp.get("go_base", {}).get("result", "not-run")))


# ---------------------------------------------------------------------------

def load_meta(vid):
    if vid == "BASE":
        return {"id": "BASE", "group": "baseline", "c_source": "c1/paxos.c", "c_header_dir": "c1", "go_source": None,
                "go_marker": False, "c_marker": False, "description": "unmodified c1/ and go_original/", "scored": False}
    p = os.path.join(FAULTS, vid, "meta.json")
    if not os.path.exists(p):
        return None
    return json.load(open(p))


def write_verdict(ctx, v):
    v.setdefault("method", "M6")
    v.setdefault("variant", ctx.vid)
    v["wall_s"] = round(time.time() - ctx.t0 + sum(r.get("wall_s", 0) for r in ctx.runs if r.get("reused")), 1)
    peaks = [r.get("peak_mb") for r in ctx.runs if r.get("peak_mb") is not None]
    v.setdefault("peak_mb", max(peaks) if peaks else None)
    v.setdefault("dnf_runs", [])
    keys = ["method", "variant", "outcome", "activated", "activation_detail", "evidence_kind", "evidence", "detections",
            "population", "wall_s", "peak_mb", "dnf_runs", "notes"]
    out = {k: v.get(k) for k in keys}
    with open(ctx.path("verdict.json"), "w") as f:
        json.dump(out, f, indent=2)
        f.write("\n")
    with open(ctx.path("runs.json"), "w") as f:
        json.dump(ctx.runs, f, indent=1)
    ctx.log("verdict: %s (%s)" % (out["outcome"], out["evidence"][:160] if out["evidence"] else ""))


def main():
    if len(sys.argv) != 2:
        print("usage: sh verify/inject/methods/M6.sh <ID>", file=sys.stderr)
        return 2
    vid = sys.argv[1]
    if not os.path.exists(os.path.join(GO, "go.mod")):
        print("run from the repository root", file=sys.stderr)
        return 2
    meta = load_meta(vid)
    if meta is None:
        print("M6: no meta.json for variant %s under %s" % (vid, FAULTS), file=sys.stderr)
        return 2
    ctx = Ctx(vid)
    resume = os.environ.get("M6_RESUME") == "1"
    defer = set(os.environ.get("M6_DEFER", "").split())
    if os.path.isdir(ctx.out) and not resume:
        shutil.rmtree(ctx.out)
    os.makedirs(ctx.out, exist_ok=True)
    if resume:
        # keep scenario and hunt logs with their fingerprints; everything derived is rebuilt
        for f in os.listdir(ctx.out):
            if f.startswith("ex") or f in ("verdict.json", "runs.json", "scenarios.json") or f.startswith("trace_c"):
                pth = ctx.path(f)
                shutil.rmtree(pth) if os.path.isdir(pth) else os.remove(pth)
    ctx.log("variant %s (%s): go_source=%s c_source=%s" % (vid, meta.get("group"), meta.get("go_source"), meta.get("c_source")))

    if vid != "BASE" and not meta.get("go_source"):
        write_verdict(ctx, {"outcome": "N/A", "activated": None,
                            "activation_detail": "not observed: the variant changes only C, and M6 observes the Go code only",
                            "evidence_kind": "none", "evidence": "", "detections": 0, "population": 0,
                            "peak_mb": None, "notes": "N/A by design (EXPECTATIONS.md section 4): no run was started."})
        return 0

    server_src = os.path.join(ROOT, meta["go_source"]) if meta.get("go_source") else None
    if server_src and not os.path.exists(server_src):
        print("M6: go_source %s does not exist" % server_src, file=sys.stderr)
        return 2
    go_marker = bool(meta.get("go_marker"))
    scen = os.environ.get("M6_SCENARIOS", " ".join(SMALL + LARGE)).split()
    hunt_mode = os.environ.get("M6_HUNT", "needed")  # needed | all | none

    # environment record
    env = {"date_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
           "go": subprocess.run(["go", "version"], capture_output=True, text=True).stdout.strip(),
           "commit": subprocess.run(["git", "rev-parse", "HEAD"], capture_output=True, text=True, cwd=ROOT).stdout.strip(),
           "frozen_dirs_dirty": subprocess.run(["git", "status", "--porcelain", "--", "go_original", "c0", "c1", "fuzzing", "tests", "results"],
                                               capture_output=True, text=True, cwd=ROOT).stdout.strip(),
           "sha256": {"driver search_driver_m6.go": sha(DRIVER), "monitor.go": sha(MONITOR),
                      "server.go used": sha(server_src or SERVER_GO), "go_original server.go": sha(SERVER_GO),
                      "tests/go_oracle_test.go": sha(ORACLE)},
           "meta": meta, "scenarios": scen, "hunt_mode": hunt_mode}
    json.dump(env, open(ctx.path("env.json"), "w"), indent=1)

    ov = ctx.path("overlay_search.json")
    write_overlay(ov, search_overlay(server_src))

    # compile once (also warms the build cache, so the capped runs time the search, not the build)
    rec, text = run(ctx, "compile check", ["go", "test", "-vet=off", "-overlay", ov, "./pkg/paxos", "-run", "^$", "-count=1"],
                    GO, {}, ctx.path("compile.log"), False)
    if rec["exit"] != 0:
        write_verdict(ctx, {"outcome": "ERROR", "activated": None, "activation_detail": "not run",
                            "evidence_kind": "none", "evidence": "", "detections": 0, "population": 0,
                            "notes": "the variant's Go code does not compile with the M6 driver; see compile.log"})
        return 3

    # BASE reference for the dead-state comparison
    ref_dead = {}
    if vid != "BASE":
        if not ensure_ref(ctx):
            write_verdict(ctx, {"outcome": "ERROR", "activated": None, "activation_detail": "not run",
                                "evidence_kind": "none", "evidence": "", "detections": 0, "population": 0,
                                "notes": "the BASE reference could not be generated; see driver.log"})
            return 1
        ref_dead = json.load(open(os.path.join(BASE_REF, "manifest.json")))["dead"]
    else:
        os.makedirs(ctx.path("base_ref_new"), exist_ok=True)

    baselines = {s: parse_baseline(s) for s in SMALL + LARGE}
    results, texts = {}, {}
    pending = []
    for s in scen:
        b = baselines[s]
        cls_file = ctx.path("base_classes_%s.txt" % s)
        open(cls_file, "w").write("\n".join(b["classes"]) + "\n")
        envx = {"MON_SCENARIOS": s, "M6_BASE_CLASSES": cls_file, "M6_BASE_MAXLEARN": str(b["max_learners"]),
                "M6_BASE_MINLEARN": str(b["min_learners"])}
        hit = ctx.path("act_%s.hit" % s)
        if go_marker:
            envx["INJECT_TRACE_FILE"] = hit
        if s in SMALL:
            if vid == "BASE":
                envx["M6_REF_OUT"] = ctx.path("base_ref_new", "%s.ref" % s)
            else:
                envx["M6_REF_IN"] = os.path.join(BASE_REF, "%s.ref" % s)
        log = ctx.path("scn_%s.log" % s)
        fp = fingerprint("scenario", s, server_src, {
            "classes": b["classes"], "max_learners": b["max_learners"], "min_learners": b["min_learners"], "go_marker": go_marker,
            "ref": json.load(open(os.path.join(BASE_REF, "manifest.json")))["hashes"] if (s in SMALL and vid != "BASE") else None,
            "ref_out": vid == "BASE" and s in SMALL})
        cached = load_cached(ctx, "scn_%s" % s, fp) if resume else None
        if cached:
            rec, text, runlabel = cached
            ctx.log("scenario %s: reused from an earlier invocation (same inputs)" % s)
            r = parse_scenario_log(s, text)
            r["run"] = runlabel + " (reused)"
        elif s in defer or ctx.over_budget(reserve=20.0):
            pending.append(s)
            ctx.log("scenario %s: deferred (%s)" % (s, "M6_DEFER" if s in defer else "M6_CALL_BUDGET_S reached"))
            continue
        else:
            if os.path.exists(hit):
                os.remove(hit)
            ctx.log("scenario %s: %s" % (s, "direct" if s in SMALL else "capped %d GB / %d s, lean" % (CAP_GB, CAP_S)))
            if s in SMALL:
                rec, text = go_test(ctx, "scenario %s" % s, ov, "TestM6Search", dict(envx, M6_SELF_LIMIT_MB=str(SELF_LIMIT_MB)), log)
                r = parse_scenario_log(s, text)
                r["run"] = "direct"
                if r.get("self_guard"):
                    ctx.log("scenario %s exceeded the %d MB light budget; re-running it through run_capped" % (s, SELF_LIMIT_MB))
                    os.replace(log, ctx.path("scn_%s.selfguard.log" % s))
                    if os.path.exists(hit):
                        os.remove(hit)
                    rec, text = go_test(ctx, "scenario %s (capped after self guard)" % s, ov, "TestM6Search", envx, log, capped=True)
                    r = parse_scenario_log(s, text)
                    r["run"] = "capped after the %d MB self guard" % SELF_LIMIT_MB
            else:
                rec, text = go_test(ctx, "scenario %s" % s, ov, "TestM6Search", envx, log, capped=True)
                r = parse_scenario_log(s, text)
                r["run"] = "capped"
            if rec.get("interrupted"):
                pending.append(s)
                ctx.log("scenario %s: interrupted by M6_CALL_BUDGET_S (not a DNF; resume to run it again)" % s)
                continue
            final = bool(rec.get("dnf")) or (r.get("done") and rec["exit"] == 0)
            if final:
                save_cached(ctx, "scn_%s" % s, fp, rec, r["run"])
        r["exit"] = rec["exit"]
        r["wall_s"] = rec["wall_s"]
        r["peak_mb"] = rec.get("peak_mb")
        if rec.get("queue_wait_s"):
            r["queue_wait_s"] = rec["queue_wait_s"]
        if rec.get("dnf"):
            r["status"] = "DNF"
            r["dnf"] = rec["dnf"]
        elif r.get("done") and rec["exit"] == 0:
            r["status"] = "finished"
        else:
            r["status"] = "ERROR"
            r["error"] = r.get("panic") or "exit %d without M6 SCENARIO_DONE" % rec["exit"]
        r["activated"] = os.path.exists(hit) if go_marker else None
        results[s], texts[s] = r, text
        if r["status"] == "finished":
            decide_scenario(s, r, b, ref_dead)
        ctx.log("scenario %s: %s, alarm edges %s, flags %s, activated %s" % (
            s, r["status"], r.get("alarm_edges"), r.get("flags"), r["activated"]))
    if pending or "hunts" in defer:
        json.dump({"variant": vid, "pending": pending, "hunts_deferred": "hunts" in defer,
                   "done": [x for x in scen if x in results]}, open(ctx.path("incomplete.json"), "w"), indent=1)
        json.dump(ctx.runs, open(ctx.path("runs_partial_%d.json" % int(time.time())), "w"), indent=1)
        ctx.log("incomplete: %s deferred; no verdict written. Re-run with M6_RESUME=1 to continue." % (" ".join(pending) or "hunts"))
        return 75
    if os.path.exists(ctx.path("incomplete.json")):
        os.remove(ctx.path("incomplete.json"))

    # hunts for example paths in the lean scenarios
    have_alarm_ex = any(ex["kind"] == "alarm" for r in results.values() for ex in r.get("examples", []))
    have_prog_ex = any(ex["kind"].startswith("progress") for r in results.values() for ex in r.get("examples", []))
    hunts_pending = []
    for s in [x for x in scen if x in LARGE]:
        r = results[s]
        if r["status"] != "finished" or hunt_mode == "none":
            continue
        what = None
        if "safety-alarm" in r["flags"] or "diagnostic-alarm" in r["flags"]:
            if hunt_mode == "all" or not have_alarm_ex:
                what = "alarm"
            else:
                r["example_note"] = "path not extracted (M6_HUNT=needed): a replayable alarm example exists in a smaller scenario"
        elif "progress-loss" in r["flags"] and r.get("deficit"):
            if hunt_mode == "all" or not (have_alarm_ex or have_prog_ex):
                what = "deficit"
            else:
                r["example_note"] = "path not extracted (M6_HUNT=needed): another example exists"
        if what is None:
            continue
        envx = {"MON_HUNT": "%s:%s" % (s, what), "M6_BASE_CLASSES": ctx.path("base_classes_%s.txt" % s),
                "M6_BASE_MAXLEARN": str(baselines[s]["max_learners"]), "M6_BASE_MINLEARN": str(baselines[s]["min_learners"])}
        log = ctx.path("hunt_%s_%s.log" % (s, what))
        fp = fingerprint("hunt:" + what, s, server_src, {"classes": baselines[s]["classes"], "max_learners": baselines[s]["max_learners"],
                                                         "min_learners": baselines[s]["min_learners"]})
        cached = load_cached(ctx, "hunt_%s_%s" % (s, what), fp) if resume else None
        if cached:
            rec, text, _ = cached
            ctx.log("hunt %s:%s reused from an earlier invocation (same inputs)" % (s, what))
        elif ctx.over_budget(reserve=20.0):
            hunts_pending.append("%s:%s" % (s, what))
            continue
        else:
            ctx.log("hunt %s:%s (capped)" % (s, what))
            rec, text = go_test(ctx, "hunt %s:%s" % (s, what), ov, "TestM6Search", envx, log, capped=True)
            if rec.get("interrupted"):
                hunts_pending.append("%s:%s" % (s, what))
                continue
            if rec.get("dnf") or ("M6 HUNT_DONE" in text and rec["exit"] == 0):
                save_cached(ctx, "hunt_%s_%s" % (s, what), fp, rec, "capped")
        h = {"what": what, "exit": rec["exit"], "wall_s": rec["wall_s"], "peak_mb": rec.get("peak_mb"), "log": rec["log"]}
        if rec.get("dnf"):
            h["status"] = "DNF"
            h["dnf"] = rec["dnf"]
        elif "M6 HUNT_DONE" in text and rec["exit"] == 0:
            h["status"] = "finished"
            m = re.search(r"^M6 HUNT \S+ \S+ hit=(\S+) states=(\d+)", text, re.M)
            h["hit"], h["states"] = (m.group(1), int(m.group(2))) if m else (None, None)
            exs = parse_examples(text)
            r["examples"].extend(exs)
            if what == "alarm" and exs:
                have_alarm_ex = True
            if what == "deficit" and exs:
                have_prog_ex = True
        else:
            h["status"] = "ERROR"
        r["hunt"] = h

    if hunts_pending:
        json.dump({"variant": vid, "pending": [], "hunts_pending": hunts_pending, "done": scen},
                  open(ctx.path("incomplete.json"), "w"), indent=1)
        ctx.log("incomplete: hunts %s not run within M6_CALL_BUDGET_S; no verdict written. Re-run with M6_RESUME=1." % hunts_pending)
        return 75

    # replays of every example (fixture on the variant's Go and C, and on unmodified Go)
    all_ex = [ex for s in scen for ex in results[s].get("examples", [])]
    replay_examples(ctx, meta, all_ex, server_src)

    # BASE: install the reference, calibrate
    notes = []
    if vid == "BASE":
        if all(results.get(s, {}).get("status") == "finished" for s in SMALL if s in scen) and all(s in scen for s in SMALL):
            install_ref(ctx.path("base_ref_new"), {s: results[s]["dead"] for s in SMALL}, "M6.sh BASE")
            notes.append("BASE reference written to %s" % os.path.relpath(BASE_REF, ROOT))
        cal_ok, cal = base_calibration(results, texts, baselines, ref_dead, scen)
        notes.append("calibration against verify/monitor/RESULTS.md sections 3, 6, 7 and the baseline logs, over the %d scenarios run: %s" % (
            len(scen), "PASS" if cal_ok else "FAIL"))
        notes.extend(cal)

    # verdict
    finished = [s for s in scen if results[s]["status"] == "finished"]
    flagged = [s for s in finished if results[s]["flags"]]
    dnf = [s for s in scen if results[s]["status"] == "DNF"]
    err = [s for s in scen if results[s]["status"] == "ERROR"]
    dnf_runs = dnf + ["hunt:%s:%s" % (s, results[s]["hunt"]["what"]) for s in scen
                      if results[s].get("hunt", {}).get("status") == "DNF"]
    act = [s for s in scen if results[s].get("activated")]
    if go_marker:
        activated = bool(act)
        act_detail = "Go marker (INJECT_TRACE_FILE) fired in %d of %d scenario processes: %s; not in: %s" % (
            len(act), len(scen), ",".join(act) or "-", ",".join(s for s in scen if not results[s].get("activated")) or "-")
    else:
        activated = None
        act_detail = "no Go activation marker in this variant" if vid != "BASE" else "BASE: no marker"
    alarm_ex = first_evidence(results, scen)
    v = {"activated": activated, "activation_detail": act_detail, "dnf_runs": dnf_runs,
         "detections": len(flagged), "population": len(scen)}
    alarm_scen = [s for s in flagged if {"safety-alarm", "diagnostic-alarm"} & set(results[s]["flags"])]
    prog_scen = [s for s in flagged if "progress-loss" in results[s]["flags"]]
    if flagged:
        v["outcome"] = "DET"
        if alarm_scen:
            v["evidence_kind"] = "counterexample"
            if alarm_ex:
                v["evidence"] = describe_alarm_example(alarm_ex)
            else:
                s = alarm_scen[0]
                fa = results[s]["first_alarm"]
                v["evidence"] = "%s event %d: %s (no path extracted)" % (s, fa["depth"], " | ".join(fa["text"]))
        else:
            v["evidence_kind"] = "progress-loss"
            s = prog_scen[0]
            pex = [ex for x in prog_scen for ex in results[x].get("examples", []) if ex["kind"].startswith("progress")]
            v["evidence"] = "%s: %s" % (s, "; ".join(results[s]["progress_loss"]))
            if pex:
                ex = pex[0]
                v["evidence"] += "; example (%s, %s): %s; fixture %s; replay Go variant %s, C variant %s" % (
                    ex["scenario"], ex["kind"], ex["path"], ex.get("fixture_file"),
                    ex["replay"]["go_variant"]["result"], ex["replay"]["c_variant"]["result"])
    elif dnf:
        v["outcome"], v["evidence_kind"], v["evidence"] = "DNF", "none", ""
    elif err:
        v["outcome"], v["evidence_kind"], v["evidence"] = "ERROR", "none", ""
    elif vid == "BASE" or meta.get("group") == "control":
        # BASE, and a control with nothing flagged: the expected result, not a miss.
        v["outcome"], v["evidence_kind"], v["evidence"] = "CLEAN", "none", ""
    elif go_marker:
        v["outcome"] = "MISS-ACT" if activated else "NOT-ACT"
        v["evidence_kind"], v["evidence"] = "none", ""
    else:
        v["outcome"], v["evidence_kind"], v["evidence"] = "MISS", "none", ""
    # notes: one line per scenario
    for s in scen:
        r = results[s]
        if r["status"] != "finished":
            notes.append("%s: %s (%s)" % (s, r["status"], r.get("dnf") or r.get("error")))
            continue
        bits = ["alarms %d%s" % (r["alarm_edges"], (" " + ",".join("%s:%d" % kv_ for kv_ in sorted(r["alarm_props"].items()))) if r["alarm_edges"] else "")]
        if r.get("first_alarm"):
            bits.append("first alarm %s at event %d" % (",".join(r["first_alarm"]["props"]), r["first_alarm"]["depth"]))
        g = r.get("goal", {})
        bits.append("goal %s states %s" % (g.get("name"), g.get("goal_states")))
        bits.append("terminals by learners %s (BASE %s)" % (r["terminals"], baselines[s]["terminals"]))
        if r.get("dead"):
            bits.append("dead %s (live on BASE %s)" % (r["dead"]["dead_states"], r["dead"]["dead_live_on_base"]))
        if r["progress_loss"]:
            bits.append("PROGRESS LOSS: " + "; ".join(r["progress_loss"]))
        if r.get("diagnostics"):
            bits.extend(r["diagnostics"])
        bits.append("activated %s" % r["activated"])
        notes.append("%s: %s" % (s, ", ".join(bits)))
    if meta.get("group") == "control" and flagged:
        notes.append("control variant: any flag here is a false positive (EXPECTATIONS.md FP)")
    if set(scen) != set(SMALL + LARGE):
        notes.append("restricted run: only %s (M6_SCENARIOS)" % " ".join(scen))
    v["notes"] = " | ".join(notes)
    # full per-scenario record
    with open(ctx.path("scenarios.json"), "w") as f:
        json.dump({"variant": vid, "meta": meta, "results": results,
                   "baseline": {s: {k: baselines[s][k] for k in ("log", "terminals", "s1s2_states", "states", "edges", "max_learners", "progress") if k in baselines[s]} for s in scen}},
                  f, indent=1, default=str)
    write_verdict(ctx, v)
    return 0


if __name__ == "__main__":
    sys.exit(main())
