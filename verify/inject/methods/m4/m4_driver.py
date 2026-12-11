#!/usr/bin/env python3
"""M4 driver: the CBMC handler contracts of verify/cbmc against one variant.

    sh verify/inject/methods/M4.sh <ID>          (the entry point; calls this file)
    python3 verify/inject/methods/m4/m4_driver.py <ID> [--no-probe] [--meta FILE --out DIR]

Runs, one after another, each through verify/tools/run_capped.py:
  15 contract runs  R21, R23a, R23b, R24, R24+invariants, R25 start, R25 trigger
                    (allocation may fail / cannot fail) at 4 GB / 300 s, and
                    R22 K=1 (r22_sliced_k1, sched_small) at 8 GB / 600 s;
  trace reruns      every failing run again with --compact-trace (same caps);
  probes            only for variants with a C activation marker: is an
                    INJECT_HIT() reachable in each harness (never scored).

The command lines are those of verify/cbmc/run.sh with c1/paxos.c replaced by
the variant's paxos.c and -I c1 by -I <c_header_dir>.  Writes
verify/inject/results/M4/<ID>/ (verdict.json, runs.tsv, runs.json, per-run
.cmd/.log/.time, counterexample.txt) and nothing else.

--meta/--out exist only to test the driver on a variant outside
verify/inject/faults; they are not used by the evaluation.
"""
import argparse
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", ".."))
METHOD = "M4"
WRAPPER = "verify/tools/run_capped.py"
PROBE_C = "verify/inject/methods/m4/m4_probe.c"
PROBE_PROPERTY = "m4_inject_probe.assertion.1"
BASELINE_SUMMARY = "verify/cbmc/logs_capped/summary.tsv"

# ---- flags, verbatim from verify/cbmc/run.sh --------------------------------
CHECKS = ["--bounds-check", "--pointer-check", "--pointer-primitive-check", "--pointer-overflow-check",
          "--signed-overflow-check", "--div-by-zero-check", "--undefined-shift-check",
          "--memory-leak-check", "--memory-cleanup-check", "--unwinding-assertions"]
COMMON = ["--drop-unused-functions", "--verbosity", "8"]
MAYFAIL = ["--malloc-may-fail", "--malloc-fail-null"]
NOFAIL = ["--no-malloc-may-fail"]
FAST = ["--slice-formula", "--symex-cache-dereferences"]
CAP_CONTRACT = (4, 300)
CAP_R22 = (8, 600)

# R22 with K = 1 (run.sh function r22): pool loops 3K+1 = 4, harness loops max(7, 3K+1) = 7
R22_K1_UNWINDSET = ("paxos_schedule_decode.0:4,paxos_schedule_decode.1:4,paxos_schedule_consistent.2:4,"
                    "main.0:2,r22_step.0:7,r22_step.1:7,r22_step.2:7,r22_step.3:7")
R22_K1_DEFS = ["-DR22_STEPS=1", "-DR22_SPLIT=1", "-DR22_SCHEDULE_STEPS=1"]

# (short name, harness file, extra defines, run.sh base name)
CONTRACTS = [
    ("r23a", "r23a_accept.c", [], "r23a_accept"),
    ("r23b", "r23b_decide.c", [], "r23b_decide"),
    ("r24", "r24_reply.c", [], "r24_reply"),
    ("r24inv", "r24_reply.c", ["-DR24_INVARIANTS", "-DR24_NARRATIVE"], "r24_reply_inv"),
    ("r25start", "r25_propose.c", [], "r25_start"),
    ("r25trigger", "r25_propose.c", ["-DR25_TRIGGER"], "r25_trigger"),
]

HANDLER_CALLS = {"paxos_message_handler", "paxos_start_propose", "paxos_trigger_timer", "paxos_schedule_step"}
DNF_VERDICTS = {"MEMORY-LIMIT", "TIME-LIMIT"}
MSG_MEMBER = {
    "PAXOS_PROPOSE_REQUEST": "propose_request",
    "PAXOS_PROPOSE_RESPONSE": "propose_response",
    "PAXOS_ACCEPT_REQUEST": "accept_request",
    "PAXOS_ACCEPT_RESPONSE": "accept_response",
    "PAXOS_DECIDE_REQUEST": "decide_request",
    "PAXOS_DECIDE_RESPONSE": "decide_response",
}


class Run:
    def __init__(self, name, contract, alloc, harness, args, cap, base_name):
        self.name = name
        self.contract = contract
        self.alloc = alloc
        self.harness = harness
        self.args = args
        self.cap = cap
        self.base_name = base_name


def build_runs(src, hdr):
    runs = []
    r21 = ["-I", hdr, "verify/cbmc/r21_prepare.c", src]
    runs.append(Run("r21_mayfail", "R21", "mayfail", "verify/cbmc/r21_prepare.c",
                    r21 + CHECKS + MAYFAIL + COMMON, CAP_CONTRACT, "r21_orig_mayfail"))
    runs.append(Run("r21_nofail", "R21", "nofail", "verify/cbmc/r21_prepare.c",
                    ["-DR21_NO_ALLOC_FAIL"] + r21 + CHECKS + NOFAIL + COMMON, CAP_CONTRACT, "r21_orig_nofail"))
    for short, harness, defs, base in CONTRACTS:
        h = "verify/cbmc/" + harness
        label = {"r23a": "R23a", "r23b": "R23b", "r24": "R24", "r24inv": "R24 inv",
                 "r25start": "R25 start", "r25trigger": "R25 trigger"}[short]
        runs.append(Run(short + "_mayfail", label, "mayfail", h,
                        defs + ["-I", hdr, h, src] + CHECKS + MAYFAIL + COMMON + ["--unwind", "4"],
                        CAP_CONTRACT, base + "_mayfail"))
        runs.append(Run(short + "_nofail", label, "nofail", h,
                        defs + ["-DCONTRACT_NO_ALLOC_FAIL", "-I", hdr, h, src] + CHECKS + NOFAIL + COMMON
                        + ["--unwind", "4"], CAP_CONTRACT, base + "_nofail"))
    runs.append(Run("r22_sliced_k1", "R22 K=1", "nofail", "verify/cbmc/r22_schedule.c",
                    R22_K1_DEFS + ["-I", hdr, "-I", "verify/cbmc/sched_small", "verify/cbmc/r22_schedule.c",
                                   "verify/cbmc/sched_small/schedule.c", src]
                    + NOFAIL + COMMON + ["--object-bits", "16", "--unwind", "4", "--unwindset", R22_K1_UNWINDSET]
                    + CHECKS + FAST, CAP_R22, "r22_sliced_k1"))
    return runs


def build_probes(src, hdr):
    """One reachability probe per harness, in the most permissive configuration."""
    marker = ["-DINJECT_TRACE", "-Dinject_hit_count=(*m4_inject_probe())"]
    prop = ["--property", PROBE_PROPERTY]
    probes = [Run("probe_r21", "R21", "mayfail", "verify/cbmc/r21_prepare.c",
                  marker + ["-I", hdr, "verify/cbmc/r21_prepare.c", src, PROBE_C] + MAYFAIL + COMMON + prop,
                  CAP_CONTRACT, None)]
    for short, harness, defs, _ in CONTRACTS:
        if short == "r24inv":
            continue  # R24 without the invariants is the larger state set
        h = "verify/cbmc/" + harness
        probes.append(Run("probe_" + short, short, "mayfail", h,
                          marker + defs + ["-I", hdr, h, src, PROBE_C] + MAYFAIL + COMMON + ["--unwind", "4"] + prop,
                          CAP_CONTRACT, None))
    probes.append(Run("probe_r22_k1", "R22 K=1", "nofail", "verify/cbmc/r22_schedule.c",
                      marker + R22_K1_DEFS + ["-I", hdr, "-I", "verify/cbmc/sched_small", "verify/cbmc/r22_schedule.c",
                                              "verify/cbmc/sched_small/schedule.c", src, PROBE_C]
                      + NOFAIL + COMMON + ["--object-bits", "16", "--unwind", "4", "--unwindset", R22_K1_UNWINDSET]
                      + FAST + prop, CAP_R22, None))
    return probes


# ---- execution ----------------------------------------------------------------
def log(outdir, text):
    line = time.strftime("%H:%M:%S ") + text
    print(line, flush=True)
    with open(os.path.join(outdir, "driver.log"), "a") as f:
        f.write(line + "\n")


def execute(run, outdir, stem, extra=()):
    """Run cbmc through the wrapper; return a dict with the raw measurements."""
    args = list(run.args) + list(extra)
    rel = os.path.relpath(outdir, REPO)
    cmd_file = os.path.join(outdir, stem + ".cmd")
    log_file = os.path.join(outdir, stem + ".log")
    time_file = os.path.join(rel, stem + ".time")
    mem, limit = run.cap
    with open(cmd_file, "w") as f:
        f.write("# run from the repository root, through: python3 %s --mem-gb %g --time-s %g -- "
                "/usr/bin/time -l -o %s\n" % (WRAPPER, mem, limit, time_file))
        f.write(shlex.join(["cbmc"] + args) + "\n")
    full = [sys.executable, WRAPPER, "--mem-gb", str(mem), "--time-s", str(limit), "--",
            "/usr/bin/time", "-l", "-o", time_file, "cbmc"] + args
    open(os.path.join(REPO, time_file), "w").close()
    start = time.time()
    with open(log_file, "w") as f:
        rc = subprocess.run(full, stdout=f, stderr=subprocess.STDOUT, cwd=REPO).returncode
    elapsed = time.time() - start
    with open(log_file, errors="replace") as f:
        text = f.read()
    with open(os.path.join(REPO, time_file), errors="replace") as f:
        ttext = f.read()
    wall = rss = None
    m = re.search(r"^\s*([\d.]+) real", ttext, re.M)
    if m:
        wall = float(m.group(1))
    m = re.search(r"^\s*(\d+)\s+maximum resident set size", ttext, re.M)
    if m:
        rss = int(m.group(1)) / 1048576.0
    capline = re.search(r"^run_capped: (\S+) wall=([\d.]+)s peak_rss=([\d.]+)GB", text, re.M)
    if capline:
        if wall is None:
            wall = float(capline.group(2))
        if rss is None:
            rss = float(capline.group(3)) * 1024
    if wall is None:
        wall = elapsed
    return {"rc": rc, "log": text, "wall_s": round(wall, 2), "peak_mb": None if rss is None else round(rss),
            "elapsed_s": round(elapsed, 2), "log_file": os.path.relpath(log_file, REPO)}


def classify_property(pid):
    if ".no-body." in pid:
        return "no-body"
    if ".unwind." in pid:
        return "unwind"
    if ".assertion." in pid:
        return "clause"
    return "builtin"


def judge(raw):
    """Verdict of one cbmc run, following run.sh, plus the failed properties."""
    text, rc = raw["log"], raw["rc"]
    failed = []
    for m in re.finditer(r"^\[([^\]]+)\] (.*): FAILURE$", text, re.M):
        failed.append({"id": m.group(1), "text": m.group(2), "class": classify_property(m.group(1))})
    m = re.findall(r"^\*\* (\d+) of (\d+) failed", text, re.M)
    counts = (int(m[-1][0]), int(m[-1][1])) if m else None
    phase = re.findall(r"^(Starting Bounded|converting SSA|Running propositional|Runtime|Passing problem).*$",
                       text, re.M)
    if rc == 137:
        verdict, detail = "MEMORY-LIMIT", "killed at the memory cap; last phase: %s" % (phase[-1] if phase else "?")
    elif rc == 124:
        verdict, detail = "TIME-LIMIT", "killed at the time limit; last phase: %s" % (phase[-1] if phase else "?")
    elif rc == 143:
        verdict, detail = "CANCELLED", "cancelled"
    elif re.search(r"^VERIFICATION SUCCESSFUL", text, re.M):
        verdict, detail = "PASS", ""
    elif re.search(r"^VERIFICATION FAILED", text, re.M):
        real = [p for p in failed if p["class"] in ("clause", "builtin")]
        if real:
            verdict = "FAIL"
        elif any(p["class"] == "unwind" for p in failed):
            verdict = "UNWIND"  # bound too small for the variant: not a detection
        else:
            verdict = "NO-BODY"  # a callee without body (not linked): harness problem
        detail = "; ".join("[%s] %s" % (p["id"], p["text"]) for p in failed)
    else:
        lines = [l for l in text.splitlines() if l.strip() and not l.startswith("run_capped:")]
        verdict, detail = "ERROR", "exit %d: %s" % (rc, lines[-1] if lines else "")
    stats = {}
    for key, rx in (("program_steps", r"^size of program expression: (\d+) steps"),
                    ("variables", r"^(\d+) variables, \d+ clauses"),
                    ("clauses", r"^\d+ variables, (\d+) clauses")):
        found = re.findall(rx, text, re.M)
        stats[key] = int(found[-1]) if found else None
    return verdict, detail, failed, counts, stats


# ---- counterexample extraction ------------------------------------------------
def harness_functions(harness):
    names = set()
    for path in (harness, "verify/cbmc/contract.h"):
        try:
            with open(os.path.join(REPO, path)) as f:
                for line in f:
                    if line.rstrip().endswith(";"):
                        continue
                    m = re.match(r"^(?:static\s+)?(?:inline\s+)?(?:const\s+)?[A-Za-z_]\w*(?:\s+|\s*\*+\s*)"
                                 r"([A-Za-z_]\w*)\s*\(", line)
                    if m:
                        names.add(m.group(1))
        except OSError:
            pass
    return names


def clean_value(v):
    v = v.replace("/*enum*/", "").strip()
    m = re.match(r"^(-?\d+)(?:ul|l|u)?$", v)
    return m.group(1) if m else v


ASSIGN_RX = re.compile(r"^\s+(\d+): ([^=]+)=(.*) \(([01{}, ]+)\)$")
CALL_RX = re.compile(r"^↳ (\S+):(\d+) ([A-Za-z_$][\w$]*)\(")
SKIP_ATTR = re.compile(r"^server\.attribute\.(peers|peer_count|timeout|proposer\.responses(_count)?)$|"
                       r"\$pad|\.data\.(integer|boolean)$|\.length$")


def parse_traces(text, harness):
    """Per failed property: pre-state at the handler call, status, allocation failures, violation."""
    hfuncs = harness_functions(harness)
    traces = []
    lines = text.splitlines()
    i = 0
    while i < len(lines):
        m = re.match(r"^Trace for (\S+):$", lines[i])
        if not m:
            i += 1
            continue
        tr = {"property": m.group(1), "pre": {}, "harness_vars": {}, "status": None,
              "malloc_fail_in": [], "violation": None}
        stack, called = [], False
        i += 1
        while i < len(lines):
            line = lines[i]
            if line.startswith("Trace for "):
                break
            if line.startswith("Violated property:"):
                loc = lines[i + 1].strip() if i + 1 < len(lines) else ""
                desc = lines[i + 2].strip() if i + 2 < len(lines) else ""
                expr = lines[i + 3].strip() if i + 3 < len(lines) else ""
                tr["violation"] = {"location": loc, "description": desc, "expression": expr}
                i += 4
                break
            c = CALL_RX.match(line)
            if c:
                stack.append(c.group(3))
                if c.group(3) in HANDLER_CALLS and not called:
                    called = True
                    tr["handler"] = c.group(3)
                i += 1
                continue
            if line.startswith("↵"):
                if stack:
                    stack.pop()
                i += 1
                continue
            a = ASSIGN_RX.match(line)
            if a:
                lhs, val = a.group(2).strip(), a.group(3).strip()
                frame = stack[-1] if stack else ""
                in_harness = frame in hfuncs
                if re.match(r"^should_malloc_fail(\$\d+)?$", lhs) and val == "TRUE":
                    caller = stack[-2] if len(stack) >= 2 else frame
                    tr["malloc_fail_in"].append(caller)
                elif not called:
                    if (lhs.startswith("server.attribute.") or lhs.startswith("msg.")) and not val.startswith("{"):
                        if not SKIP_ATTR.search(lhs):
                            tr["pre"][lhs] = clean_value(val)
                    elif in_harness:
                        b = re.match(r"^byte_extract_little_endian\(dynamic_object(?:\$\d+)?\[(\d+)l?\], 0l?, _Bool\)$",
                                     lhs)
                        if b:
                            tr["pre"]["bits[%s]" % b.group(1)] = clean_value(val)
                        elif lhs in ("me", "sender", "preparing", "ok", "reply_n_a", "opcode", "selector"):
                            tr["harness_vars"][lhs] = clean_value(val)
                elif in_harness and lhs == "status":
                    tr["status"] = clean_value(val)
            i += 1
        traces.append(tr)
    return traces


def compress_prestate(tr):
    """Pre-state in trace order; a value X.kind/X.data.text.data becomes X=nil or X="v1"."""
    pre = tr["pre"]
    out = dict(tr["harness_vars"])
    member = MSG_MEMBER.get(pre.get("msg.kind", ""))
    value_bases = {k[:-5] for k in pre if k.endswith(".kind") and k != "msg.kind"}
    for k, v in pre.items():
        base = next((b for b in value_bases if k.startswith(b + ".")), None)
        if base is not None:
            if k != base + ".kind":
                continue
            text = pre.get(base + ".data.text.data")
            v = "nil" if v.endswith("NIL") else (text if text is not None else v)
            k = base
        if k.startswith("msg.data.") and (member is None or k.split(".")[2] != member):
            continue
        short = k.replace("server.attribute.proposer.", "proposer.").replace("server.attribute.", "")
        short = re.sub(r"^msg\.data\.\w+\.", "msg.", short)
        short = re.sub(r"^msg\.(from|to)\.data$", r"msg.\1", short)
        out.setdefault(short, v)
    return out


def describe_trace(tr):
    kv = compress_prestate(tr)
    parts = ["%s=%s" % (k, v) for k, v in kv.items()]
    s = "pre-state and input: " + (", ".join(parts) if parts else "(none recorded)")
    if tr["malloc_fail_in"]:
        s += "; allocation fails in " + ", ".join(tr["malloc_fail_in"])
    if tr["status"] is not None:
        s += "; handler status " + tr["status"]
    v = tr["violation"]
    if v:
        s += "; violated: %s (%s; %s)" % (v["description"], v["location"].replace(" thread 0", ""), v["expression"])
    return s


# ---- baseline -----------------------------------------------------------------
def load_baseline(variant_id):
    """Verdict per run.sh base name of the unmodified c1.  Prefer this driver's own BASE run."""
    own = os.path.join(REPO, "verify/inject/results/M4/BASE/runs.json")
    if variant_id != "BASE" and os.path.exists(own):
        with open(own) as f:
            data = json.load(f)
        return {r["base_name"]: r["verdict"] for r in data["runs"]}, "verify/inject/results/M4/BASE/runs.json"
    ref = {}
    with open(os.path.join(REPO, BASELINE_SUMMARY)) as f:
        for line in f.read().splitlines()[1:]:
            cols = line.split("\t")
            if len(cols) > 1:
                ref[cols[0]] = cols[1]  # last row of a name wins, as in RESULTS.md
    return ref, BASELINE_SUMMARY


# ---- main ---------------------------------------------------------------------
def load_meta(variant_id, meta_path):
    if variant_id == "BASE" and meta_path is None:
        return {"id": "BASE", "group": "baseline", "c_source": "c1/paxos.c", "c_header_dir": "c1",
                "c_marker": False, "description": "unmodified c1/ and go_original/"}
    path = meta_path or os.path.join(REPO, "verify/inject/faults", variant_id, "meta.json")
    if not os.path.exists(path):
        raise FileNotFoundError("no meta.json for variant %s (%s)" % (variant_id, path))
    with open(path) as f:
        return json.load(f)


def write_json(path, obj):
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        json.dump(obj, f, indent=2)
        f.write("\n")
    os.replace(tmp, path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("variant")
    ap.add_argument("--no-probe", action="store_true", help="skip the activation-reachability probes")
    ap.add_argument("--meta", help=argparse.SUPPRESS)
    ap.add_argument("--out", help=argparse.SUPPRESS)
    args = ap.parse_args()
    vid = args.variant
    if not re.match(r"^[A-Za-z0-9_]+$", vid):
        print("M4: bad variant id %r" % vid, file=sys.stderr)
        return 2
    os.chdir(REPO)
    try:
        meta = load_meta(vid, args.meta)
    except (OSError, ValueError) as e:
        print("M4: cannot evaluate %s: %s" % (vid, e), file=sys.stderr)
        return 2

    outdir = os.path.abspath(args.out or os.path.join(REPO, "verify/inject/results", METHOD, vid))
    if os.path.isdir(outdir):
        shutil.rmtree(outdir)
    os.makedirs(outdir)
    t_start = time.time()

    src = meta.get("c_source")
    hdr = meta.get("c_header_dir") or "c1"
    base_verdict = {"method": METHOD, "variant": vid, "activated": None, "detections": 0, "population": 0,
                    "dnf_runs": [], "peak_mb": None}
    if not src:
        v = dict(base_verdict, outcome="N/A", activation_detail="variant changes no C code",
                 evidence_kind="none", evidence="", wall_s=0.0,
                 notes="M4 observes only the C translation; c_source is null in meta.json")
        write_json(os.path.join(outdir, "verdict.json"), v)
        log(outdir, "N/A: no C source")
        return 0
    for p in (src, hdr + "/paxos.h"):
        if not os.path.exists(os.path.join(REPO, p)):
            print("M4: cannot evaluate %s: %s missing" % (vid, p), file=sys.stderr)
            return 2

    baseline, baseline_src = (({}, None) if vid == "BASE" else load_baseline(vid))
    runs = build_runs(src, hdr)
    log(outdir, "M4 %s: c_source=%s header_dir=%s, %d runs" % (vid, src, hdr, len(runs)))

    # tool version, through the wrapper like every cbmc call
    ver = execute(Run("cbmc_version", "-", "-", "-", ["--version"], (1, 60), None), outdir, "cbmc_version")
    version = "CBMC " + (ver["log"].splitlines()[0].strip() if ver["log"] else "?")

    results = []
    for run in runs:
        raw = execute(run, outdir, run.name)
        verdict, detail, failed, counts, stats = judge(raw)
        ref = baseline.get(run.base_name) if baseline else None
        rec = {"name": run.name, "contract": run.contract, "alloc": run.alloc, "base_name": run.base_name,
               "cap_gb": run.cap[0], "cap_s": run.cap[1], "verdict": verdict, "exit": raw["rc"],
               "wall_s": raw["wall_s"], "peak_mb": raw["peak_mb"], "failed": failed,
               "failed_of": counts, "detail": detail, "baseline_verdict": ref, **stats}
        results.append(rec)
        log(outdir, "%-20s %-12s %7.2fs %6s MB  %s" % (run.name, verdict, raw["wall_s"], raw["peak_mb"],
                                                         detail[:160]))

    # counterexamples: rerun each failing run with --compact-trace
    # (one rerun per contract: the first failing allocation mode; enough for the evidence)
    traces = {}
    traced_contracts = set()
    for run, rec in zip(runs, results):
        if rec["verdict"] != "FAIL" or run.contract in traced_contracts:
            continue
        traced_contracts.add(run.contract)
        raw = execute(run, outdir, run.name + ".trace", extra=["--compact-trace"])
        tv, _, _, _, _ = judge(raw)
        rec["trace_rerun"] = {"verdict": tv, "wall_s": raw["wall_s"], "peak_mb": raw["peak_mb"],
                              "log": raw["log_file"]}
        traces[run.name] = parse_traces(raw["log"], run.harness) if tv == "FAIL" else []
        log(outdir, "%-20s trace rerun: %s, %d trace(s)" % (run.name, tv, len(traces[run.name])))

    # activation-reachability probes (never scored)
    probe_results = []
    marker_ok = False
    if meta.get("c_marker"):
        with open(os.path.join(REPO, src), errors="replace") as f:
            csrc = f.read()
        sites = len(re.findall(r"\bINJECT_HIT\(\)", csrc)) - len(re.findall(r"#\s*define\s+INJECT_HIT\(\)", csrc))
        marker_ok = bool(re.search(r"^\s*unsigned long inject_hit_count\s*;", csrc, re.M)) and sites > 0
        if not marker_ok:
            log(outdir, "c_marker is true but the marker block or an INJECT_HIT() site was not found: no probe")
    if marker_ok and not args.no_probe:
        for probe in build_probes(src, hdr):
            raw = execute(probe, outdir, probe.name)
            verdict, detail, failed, _, _ = judge(raw)
            if verdict == "FAIL" and any(p["id"] == PROBE_PROPERTY for p in failed):
                reach = "reachable"
            elif verdict == "PASS" and re.search(r"^\[%s\]" % re.escape(PROBE_PROPERTY), raw["log"], re.M):
                reach = "unreachable"
            elif re.search(r"^Reason: property %s unknown" % re.escape(PROBE_PROPERTY), raw["log"], re.M):
                # no INJECT_HIT() site survives --drop-unused-functions: the harness never calls it
                reach = "unreachable"
                detail = "probe dropped: no INJECT_HIT() site is in a function the harness calls"
            else:
                reach = "unknown (%s)" % verdict
            probe_results.append({"name": probe.name, "harness": probe.contract, "result": reach,
                                  "wall_s": raw["wall_s"], "peak_mb": raw["peak_mb"], "detail": detail[:300]})
            log(outdir, "%-20s %s %.2fs" % (probe.name, reach, raw["wall_s"]))

    # ---- outcome ----
    def counts_as_detection(rec):
        if rec["verdict"] != "FAIL":
            return False
        if vid == "BASE":
            return True
        return rec["baseline_verdict"] == "PASS"

    flagged = [r for r in results if counts_as_detection(r)]
    fail_not_new = [r for r in results if r["verdict"] == "FAIL" and r not in flagged]
    dnf = [r["name"] for r in results if r["verdict"] in DNF_VERDICTS]
    errors = [r for r in results if r["verdict"] not in ("PASS", "FAIL") and r["verdict"] not in DNF_VERDICTS]
    peak = max([r["peak_mb"] for r in results if r["peak_mb"] is not None] or [0]) or None

    evidence, evidence_kind = "", "none"
    if flagged:
        first = flagged[0]
        real = [p for p in first["failed"] if p["class"] in ("clause", "builtin")]
        evidence_kind = "contract-clause" if any(p["class"] == "clause" for p in real) else "counterexample"
        props = "; ".join("[%s] %s" % (p["id"], p["text"]) for p in real)
        of = first["failed_of"]
        evidence = "%s (%s, allocation %s): %s of %s properties failed: %s" % (
            first["name"], first["contract"], first["alloc"], of[0] if of else "?", of[1] if of else "?", props)
        trs = traces.get(first["name"]) or []
        if trs:
            evidence += ". Counterexample for %s: %s" % (trs[0]["property"], describe_trace(trs[0]))
        else:
            evidence += ". (no counterexample extracted from the --compact-trace rerun)"
        if len(flagged) > 1:
            evidence += ". Other failing runs: " + "; ".join(
                "%s [%s]" % (r["name"], ", ".join(p["id"] for p in r["failed"] if p["class"] in ("clause", "builtin")))
                for r in flagged[1:])

    if vid == "BASE":
        if flagged:
            outcome = "ERROR"
        elif dnf:
            outcome = "DNF"
        elif errors:
            outcome = "ERROR"
        else:
            outcome = "CLEAN"
    elif flagged:
        outcome = "DET"
    elif dnf:
        outcome = "DNF"
    elif errors:
        outcome = "ERROR"
    else:
        outcome = "MISS"

    if meta.get("c_marker"):
        if probe_results:
            reach = [p["name"][6:] for p in probe_results if p["result"] == "reachable"]
            unreach = [p["name"][6:] for p in probe_results if p["result"] == "unreachable"]
            other = ["%s: %s" % (p["name"][6:], p["result"]) for p in probe_results
                     if p["result"] not in ("reachable", "unreachable")]
            act = ("M4 has no execution, so no marker can fire (EXPECTATIONS.md section 4: non-detection is MISS). "
                   "Static probe (not scored): INJECT_HIT() reachable in [%s]; unreachable in [%s]%s"
                   % (", ".join(reach), ", ".join(unreach), ("; " + "; ".join(other)) if other else ""))
        elif not marker_ok:
            act = ("M4 has no execution, so no marker can fire (EXPECTATIONS.md section 4); probe not run: "
                   "meta.json says c_marker but the marker block or an INJECT_HIT() site is missing in the source")
        else:
            act = "M4 has no execution, so no marker can fire (EXPECTATIONS.md section 4); probe not run (--no-probe)"
    else:
        act = ("M4 has no execution, so no marker can fire (EXPECTATIONS.md section 4); "
               "the variant has no C activation marker")

    cbmc_s = sum(r["wall_s"] for r in results) + sum(r.get("trace_rerun", {}).get("wall_s", 0) for r in results) \
        + sum(p["wall_s"] for p in probe_results)
    elapsed = time.time() - t_start
    runline = "; ".join("%s %s %.1fs %sMB" % (r["name"], r["verdict"], r["wall_s"], r["peak_mb"]) for r in results)
    notes = ["%s." % version.rstrip("."),
             "Runs (verdict, wall, peak RSS): " + runline + ".",
             "Baseline for 'passes on BASE': %s." % (baseline_src or "none (this is BASE)"),
             "CBMC time %.1f s in %d main runs, %d trace reruns, %d probes; driver elapsed %.1f s "
             "(includes waiting for the machine-wide heavy-run lock)."
             % (cbmc_s, len(results), sum(1 for r in results if "trace_rerun" in r), len(probe_results), elapsed)]
    if fail_not_new:
        notes.append("Failing runs not counted because their BASE verdict is not PASS: "
                     + ", ".join("%s (BASE %s)" % (r["name"], r["baseline_verdict"]) for r in fail_not_new) + ".")
    bad_traces = [r for r in results if "trace_rerun" in r and r["trace_rerun"]["verdict"] != "FAIL"]
    if bad_traces:
        notes.append("Trace reruns that did not reproduce the failure: "
                     + ", ".join("%s (%s)" % (r["name"], r["trace_rerun"]["verdict"]) for r in bad_traces) + ".")
    if errors:
        notes.append("Runs without a verdict: " + "; ".join("%s %s: %s" % (r["name"], r["verdict"], r["detail"][:200])
                                                           for r in errors) + ".")
    if vid == "BASE" and flagged:
        notes.append("BASE is not clean: " + "; ".join(r["name"] for r in flagged) + ". The method cannot be scored.")

    verdict = dict(base_verdict, outcome=outcome, activation_detail=act, evidence_kind=evidence_kind,
                   evidence=evidence, detections=len(flagged), population=len(results),
                   wall_s=round(elapsed, 1), peak_mb=peak, dnf_runs=dnf, notes=" ".join(notes))

    # ---- files ----
    with open(os.path.join(outdir, "runs.tsv"), "w") as f:
        f.write("run\tcontract\talloc\tverdict\tbaseline\texit\twall_s\tpeak_mb\tcap\tprogram_steps\tvariables"
                "\tclauses\tfailed_of\tdetail\n")
        for r in results:
            f.write("\t".join(str(x) for x in (
                r["name"], r["contract"], r["alloc"], r["verdict"], r["baseline_verdict"] or "-", r["exit"], r["wall_s"],
                r["peak_mb"], "%gGB/%gs" % (r["cap_gb"], r["cap_s"]), r["program_steps"], r["variables"],
                r["clauses"], "%s of %s" % r["failed_of"] if r["failed_of"] else "NA",
                r["detail"].replace("\t", " "))) + "\n")
        for p in probe_results:
            f.write("\t".join(str(x) for x in (p["name"], p["harness"], "probe", p["result"], "", "", p["wall_s"],
                                               p["peak_mb"], "", "", "", "", "", p["detail"].replace("\t", " ")))
                    + "\n")
    write_json(os.path.join(outdir, "runs.json"), {"variant": vid, "c_source": src, "c_header_dir": hdr,
                                                   "cbmc": version, "runs": results, "probes": probe_results})
    if traces:
        with open(os.path.join(outdir, "counterexample.txt"), "w") as f:
            for name, trs in traces.items():
                for tr in trs:
                    f.write("%s / %s\n  %s\n\n" % (name, tr["property"], describe_trace(tr)))
    write_json(os.path.join(outdir, "verdict.json"), verdict)
    log(outdir, "outcome %s (%d of %d runs flagged), %.1f s" % (outcome, len(flagged), len(results), elapsed))
    return 0


if __name__ == "__main__":
    sys.exit(main())
