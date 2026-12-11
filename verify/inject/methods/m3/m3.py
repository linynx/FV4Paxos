#!/usr/bin/env python3
"""M3 driver: Clang Static Analyzer on one fault-injection variant.

Run through ../M3.sh from the repository root:

  sh verify/inject/methods/M3.sh <ID>         ID = BASE or a directory in verify/inject/faults/
  sh verify/inject/methods/M3.sh --selftest   synthetic checks of this driver (results/M3/_selftest/)
  sh verify/inject/methods/M3.sh --probe      Part B's single-TU snapshot probes (results/M3/_probe/)

Method (see ../M3.md): clang --analyze -std=c11 with checker groups
core,unix,security,deadcode on the variant's paxos.c and on hash.c, headers from
meta.c_header_dir. Diagnostics are normalized to (file, checker, enclosing
function, message), without line numbers, and compared as a multiset with the
same analysis of BASE (c1/paxos.c, c1/hash.c), which is re-run in every
evaluation. A diagnostic absent from BASE whose location or bug path touches the
changed code is a detection (DET); new diagnostics without such a link are
listed for review in notes; no new diagnostic is MISS.

Only the Python standard library is used. Every analyzer process runs on its
own, one after another, with a time limit and a polled memory guard.
"""
import argparse
import collections
import datetime
import difflib
import hashlib
import json
import os
import plistlib
import re
import resource
import shlex
import shutil
import signal
import subprocess
import sys
import time
import traceback
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[3]
METHOD = "M3"

CHECKERS = "core,unix,security,deadcode"
# Darwin's <string.h>/<stdio.h> default to _FORTIFY_SOURCE=2, which rewrites
# memcpy/memset/snprintf into __builtin___*_chk calls that the insecureAPI
# checker does not recognise. Part B ran on MinGW headers without fortify; this
# flag restores the same view of the libc calls (C1 then gives Part B's six
# advisories). It changes no code in paxos.c or hash.c.
COMMON_FLAGS = ["--analyze", "-std=c11", "-D_FORTIFY_SOURCE=0"]
TIME_BUDGET_S = 300.0     # EXPECTATIONS.md section 3, per analysed side
MEM_GUARD_MB = 1024       # light-command rule; exceeding it is DNF
NEAR_LINES = 3            # "next to the changed code"
POLL_S = 0.1

FAULTS_DIR = REPO / "verify" / "inject" / "faults"
RESULTS_DIR = REPO / "verify" / "inject" / "results" / METHOD

BASE_META = {
    "id": "BASE",
    "group": "base",
    "c_source": "c1/paxos.c",
    "c_header_dir": "c1",
    "go_source": None,
    "description": "unmodified c1/ and go_original/",
    "scored": False,
}

LOCATED = ("in-change", "near-change", "in-changed-function")
PATH_LINKED = ("path-executes-changed-line", "path-calls-changed-function")
STRENGTH = {"in-change": 5, "near-change": 4, "in-changed-function": 3,
            "path-executes-changed-line": 2, "path-calls-changed-function": 1}


class Fatal(Exception):
    """The variant cannot be evaluated at all (no verdict is written)."""


# --------------------------------------------------------------------------- utilities

def rel(path):
    path = Path(path)
    try:
        return str(path.resolve().relative_to(REPO))
    except ValueError:
        return str(path)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 16), b""):
            h.update(chunk)
    return h.hexdigest()


def read_lines(path):
    with open(path, encoding="utf-8", errors="replace") as fh:
        return fh.read().splitlines()


def now_utc():
    return datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def find_clang():
    clang = os.environ.get("M3_CLANG") or shutil.which("clang")
    if not clang:
        raise Fatal("clang not found on PATH")
    return clang


def clang_version(clang):
    out = subprocess.run([clang, "--version"], capture_output=True, text=True).stdout
    return "\n".join(l for l in out.splitlines() if not l.startswith("InstalledDir"))


def children_maxrss_mb():
    r = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
    return r / (1024 * 1024) if sys.platform == "darwin" else r / 1024


def group_rss_bytes(pgid):
    out = subprocess.run(["ps", "-axo", "pgid=,rss="], capture_output=True, text=True).stdout
    total = 0
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] == str(pgid):
            total += int(parts[1]) * 1024
    return total


def kill_group(pgid):
    for sig in (signal.SIGTERM, signal.SIGKILL):
        try:
            os.killpg(pgid, sig)
        except (ProcessLookupError, PermissionError):
            return
        time.sleep(0.3)


def run_guarded(cmd, log_path, time_limit, cwd):
    """Run one analyzer process with a wall-clock limit and a polled memory guard."""
    start = time.monotonic()
    peak = 0
    cap = "finished"
    with open(log_path, "wb") as log:
        proc = subprocess.Popen(cmd, cwd=cwd, stdout=log, stderr=subprocess.STDOUT,
                                stdin=subprocess.DEVNULL, start_new_session=True)
        while True:
            try:
                proc.wait(timeout=POLL_S)
                break
            except subprocess.TimeoutExpired:
                pass
            rss = group_rss_bytes(proc.pid)
            peak = max(peak, rss)
            if rss > MEM_GUARD_MB * 1024 * 1024:
                cap = "MEMORY-LIMIT"
            elif time.monotonic() - start > time_limit:
                cap = "TIME-LIMIT"
            if cap != "finished":
                kill_group(proc.pid)
                proc.wait()
                break
    return {"rc": proc.returncode, "cap": cap, "wall_s": round(time.monotonic() - start, 3),
            "polled_peak_mb": round(peak / (1024 * 1024), 1)}


# --------------------------------------------------------------------------- variant

def load_variant(vid, faults_dir):
    if vid == "BASE":
        return dict(BASE_META)
    if not re.fullmatch(r"[A-Za-z0-9_-]+", vid):
        raise Fatal(f"bad variant id {vid!r}")
    meta_path = faults_dir / vid / "meta.json"
    if not meta_path.is_file():
        raise Fatal(f"variant {vid} not found: {rel(meta_path)} does not exist")
    with open(meta_path) as fh:
        meta = json.load(fh)
    if meta.get("id") not in (None, vid):
        raise Fatal(f"{rel(meta_path)} has id {meta.get('id')!r}, expected {vid!r}")
    meta["id"] = vid
    return meta


def resolve(p):
    p = Path(p)
    return p if p.is_absolute() else REPO / p


def inputs_for(meta):
    """Return the paxos.c, hash.c and include directory to analyse for this meta."""
    hdr = meta.get("c_header_dir") or "c1"
    paxos = meta.get("c_source")
    return {
        "include": resolve(hdr),
        "files": {"paxos.c": resolve(paxos) if paxos else None, "hash.c": resolve(hdr) / "hash.c",
                  "paxos.h": resolve(hdr) / "paxos.h"},
    }


# --------------------------------------------------------------------------- analysis

def analyzer_cmd(clang, src, include, mode, plist=None):
    cmd = [clang] + COMMON_FLAGS + ["-I", rel(include)]
    if mode == "text":
        cmd += ["-Xanalyzer", "-analyzer-output=text"]
    else:
        cmd += ["--analyzer-output", "plist-multi-file", "-o", str(plist)]
    cmd += ["-Xanalyzer", f"-analyzer-checker={CHECKERS}", rel(src)]
    return cmd


def norm_message(msg):
    msg = re.sub(r"\s+", " ", msg).strip()
    return re.sub(r"\bline \d+\b", "line N", msg)


CALL_RE = re.compile(r"^Calling '([^']+)'")


def parse_plist(path):
    with open(path, "rb") as fh:
        data = plistlib.load(fh)
    files = data.get("files", [])

    def role_of(idx):
        return os.path.basename(files[idx]) if 0 <= idx < len(files) else "?"

    diags = []
    for d in data.get("diagnostics", []):
        loc = d.get("location", {})
        kind = d.get("issue_context_kind", "function")
        ctx = d.get("issue_context", "")
        function = ctx if kind == "function" else f"{kind}:{ctx}"
        events, path_lines, calls = [], collections.defaultdict(set), []
        for piece in d.get("path", []):
            k = piece.get("kind")
            if k in ("event", "pop-up", "macro_expansion") and "location" in piece:
                l = piece["location"]
                path_lines[role_of(l["file"])].add(l["line"])
                msg = piece.get("message", "")
                if k != "macro_expansion":
                    events.append({"role": role_of(l["file"]), "line": l["line"], "message": msg})
                m = CALL_RE.match(msg)
                if m:
                    calls.append(m.group(1))
            elif k == "control":
                for edge in piece.get("edges", []):
                    for l in edge.get("start", []) + edge.get("end", []):
                        path_lines[role_of(l["file"])].add(l["line"])
        for idx, lines in (d.get("ExecutedLines") or {}).items():
            path_lines[role_of(int(idx))].update(lines)
        role = role_of(loc.get("file", -1))
        rec = {
            "role": role,
            "file": files[loc["file"]] if loc.get("file") is not None and loc["file"] < len(files) else "?",
            "line": loc.get("line"),
            "col": loc.get("col"),
            "checker": d.get("check_name", ""),
            "message": norm_message(d.get("description", "")),
            "function": function,
            "category": d.get("category", ""),
            "issue_hash": d.get("issue_hash_content_of_line_in_context", ""),
            "function_offset": d.get("issue_hash_function_offset"),
            "events": events,
            "path_lines": {r: sorted(v) for r, v in path_lines.items()},
            "calls": calls,
        }
        rec["key"] = "|".join([rec["role"], rec["checker"], rec["function"], rec["message"]])
        diags.append(rec)
    return diags


WARN_RE = re.compile(r"^(?P<file>.+?):(?P<line>\d+):(?P<col>\d+): warning: (?P<msg>.*?)(?: \[(?P<checker>[^\]]+)\])?$")
ERR_RE = re.compile(r"^.*?:\d+:\d+: (?:fatal )?error: .*$|^(?:clang|error): .*error.*$")


def parse_text_log(path):
    warnings, errors = [], []
    for line in read_lines(path):
        m = WARN_RE.match(line)
        if m:
            warnings.append(line)
        elif ERR_RE.match(line):
            errors.append(line)
    return warnings, errors


def analyse_side(clang, label, inputs, outdir, budget_s, commands):
    """Analyse paxos.c and hash.c of one side; return diagnostics and run records."""
    side_dir = outdir / label
    side_dir.mkdir(parents=True, exist_ok=True)
    runs, diags, errors, dnf, notes = [], [], [], [], []
    started = time.monotonic()
    for role in ("paxos.c", "hash.c"):
        src = inputs["files"][role]
        if src is None:
            continue
        if not src.is_file():
            errors.append(f"{label}: missing source {rel(src)}")
            continue
        stem = role.replace(".c", "")
        plist = side_dir / f"{stem}.plist"
        for mode in ("plist", "text"):
            remaining = budget_s - (time.monotonic() - started)
            name = f"{label}/{role}/{mode}"
            if remaining <= 0:
                dnf.append(f"{name} (not started: time budget spent)")
                continue
            cmd = analyzer_cmd(clang, src, inputs["include"], mode, plist)
            log = side_dir / f"{stem}.{mode}.log"
            commands.append(f"(cd {shlex.quote(str(REPO))} && {shlex.join(cmd)}) > {rel(log)} 2>&1")
            rec = run_guarded(cmd, log, remaining, REPO)
            rec.update({"name": name, "log": rel(log)})
            runs.append(rec)
            if rec["cap"] != "finished":
                dnf.append(f"{name} ({rec['cap']})")
                continue
            warns, errs = parse_text_log(log)
            if rec["rc"] != 0 or errs:
                errors.append(f"{name}: exit {rec['rc']}: " + (errs[0] if errs else "no error line"))
                continue
            if mode == "plist":
                if not plist.is_file():
                    errors.append(f"{name}: no plist written")
                    continue
                file_diags = parse_plist(plist)
                diags.extend(file_diags)
                rec["diagnostics"] = len(file_diags)
            else:
                # clang --analyze passes -w to cc1, so every warning here is an analyzer one.
                rec["warnings"] = len(warns)
                plist_count = next((r.get("diagnostics") for r in runs
                                    if r["name"] == f"{label}/{role}/plist"), None)
                if plist_count is not None and plist_count != len(warns):
                    notes.append(f"{label}/{role}: text output has {len(warns)} warnings, "
                                 f"plist {plist_count}")
    return {"diagnostics": diags, "runs": runs, "errors": errors, "dnf": dnf, "notes": notes,
            "wall_s": round(time.monotonic() - started, 3)}


# --------------------------------------------------------------------------- change map

def marker_lines(lines):
    """Lines that belong to the activation marker (never counted as changed code)."""
    out, inside = set(), False
    for i, line in enumerate(lines, 1):
        s = line.strip()
        if s.startswith("#ifdef INJECT_TRACE") or s.startswith("#if defined(INJECT_TRACE)"):
            inside = True
        if inside or "INJECT_HIT" in line or "inject_hit_count" in line:
            out.add(i)
        if inside and s.startswith("#endif"):
            inside = False
    return out


FUNC_HEAD_RE = re.compile(r"(\w+)\s*\(")


def function_ranges(lines):
    """(name, first line, last line) of every top-level function definition (1-based)."""
    ranges = []
    n = len(lines)
    for i, line in enumerate(lines):
        same_line = re.match(r"^[A-Za-z_].*\)\s*\{\s*$", line) and not re.match(
            r"^(struct|union|enum|typedef|if|for|while|switch)\b", line)
        if line.rstrip() != "{" and not same_line:
            continue
        j = i if same_line else i - 1
        while j > 0 and (lines[j].startswith((" ", "\t")) or not lines[j].strip()):
            j -= 1
        header = " ".join(lines[j:i + 1])
        m = FUNC_HEAD_RE.search(header)
        if not m or m.group(1) in ("if", "for", "while", "switch", "sizeof"):
            continue
        k = i + 1
        while k < n and lines[k].rstrip() != "}":
            k += 1
        ranges.append((m.group(1), j + 1, min(k, n - 1) + 1))
    return ranges


def change_map(base_inputs, var_inputs):
    """Per file role: changed variant lines, marker lines, hunks and changed functions."""
    out = {}
    for role in ("paxos.c", "hash.c", "paxos.h"):
        b, v = base_inputs["files"].get(role), var_inputs["files"].get(role)
        if b is None or v is None or not b.is_file() or not v.is_file():
            continue
        a_lines, b_lines = read_lines(b), read_lines(v)
        markers = marker_lines(b_lines)
        changed, hunks = set(), []
        sm = difflib.SequenceMatcher(None, a_lines, b_lines, autojunk=False)
        for tag, i1, i2, j1, j2 in sm.get_opcodes():
            if tag == "equal":
                continue
            if j2 > j1:
                lines = set(range(j1 + 1, j2 + 1))
            else:  # pure deletion: the lines on both sides of the cut
                lines = {x for x in (j1, j1 + 1) if 1 <= x <= len(b_lines)}
            only_marker = bool(lines) and lines <= markers and j2 > j1
            hunks.append({"tag": tag, "base_lines": [i1 + 1, i2], "variant_lines": [j1 + 1, j2],
                          "marker_only": only_marker})
            blank = {x for x in lines if x <= len(b_lines) and not b_lines[x - 1].strip()}
            changed |= (lines - markers - blank)
        funcs = sorted({name for name, s, e in function_ranges(b_lines)
                        if any(s <= c <= e for c in changed)})
        out[role] = {"lines": changed, "markers": markers, "hunks": hunks, "functions": funcs}
    return out


def links_for(diag, changes):
    links = []
    ch = changes.get(diag["role"])
    if ch and ch["lines"] and diag["line"] is not None:
        if diag["line"] in ch["lines"]:
            links.append("in-change")
        elif min(abs(diag["line"] - c) for c in ch["lines"]) <= NEAR_LINES:
            links.append("near-change")
        if diag["function"] in ch["functions"]:
            links.append("in-changed-function")
    for role, lines in diag["path_lines"].items():
        chr_ = changes.get(role)
        if chr_ and set(lines) & chr_["lines"]:
            links.append("path-executes-changed-line")
            break
    changed_funcs = set().union(*[set(c["functions"]) for c in changes.values()] or [set()])
    if any(c in changed_funcs for c in diag["calls"]):
        links.append("path-calls-changed-function")
    return links


def strength(links):
    return max((STRENGTH[l] for l in links), default=0)


def compare(var_diags, base_diags, changes):
    vc = collections.Counter(d["key"] for d in var_diags)
    bc = collections.Counter(d["key"] for d in base_diags)
    new, gone = [], []
    for key, count in vc.items():
        extra = count - bc.get(key, 0)
        if extra <= 0:
            continue
        cands = [dict(d, links=links_for(d, changes)) for d in var_diags if d["key"] == key]
        cands.sort(key=lambda d: (-strength(d["links"]), d["line"] or 0))
        new.extend(cands[:extra])
    for key, count in bc.items():
        missing = count - vc.get(key, 0)
        if missing > 0:
            gone.extend([d for d in base_diags if d["key"] == key][:missing])
    new.sort(key=lambda d: (-strength(d["links"]), d["role"], d["line"] or 0))
    return new, gone


# --------------------------------------------------------------------------- reporting

def clip(text, n=90):
    return text if len(text) <= n else text[:n - 3] + "..."


def short(d, with_links=True):
    s = f"{d['role']}:{d['line']}:{d['col']} [{d['checker']}] {clip(d['message'])} (in {d['function']}())"
    if with_links and d.get("links") is not None:
        s += f" link: {', '.join(d['links']) or 'none'}"
    return s


def path_summary(d, limit=8):
    ev = [f"{e['role']}:{e['line']} {e['message']}" for e in d["events"]]
    if len(ev) > limit:
        ev = ev[:2] + ["..."] + ev[-(limit - 3):]
    return " > ".join(ev)


def histogram(diags):
    return dict(sorted(collections.Counter(d["checker"] for d in diags).items()))


def strip_internal(d):
    out = {k: v for k, v in d.items() if k not in ("path_lines",)}
    out["path_lines"] = {r: (len(v)) for r, v in d.get("path_lines", {}).items()}
    return out


def write_json(path, obj):
    with open(path, "w") as fh:
        json.dump(obj, fh, indent=2, sort_keys=False)
        fh.write("\n")


# --------------------------------------------------------------------------- evaluation

def evaluate(vid, faults_dir, results_dir, quiet=False):
    meta = load_variant(vid, faults_dir)
    clang = find_clang()
    results_dir.mkdir(parents=True, exist_ok=True)
    tmp = results_dir / f".{vid}.tmp-{os.getpid()}"
    if tmp.exists():
        shutil.rmtree(tmp)
    tmp.mkdir(parents=True)
    t0 = time.monotonic()
    try:
        verdict, details, summary = _evaluate(meta, clang, tmp, t0)
        details["finished_utc"] = now_utc()
        write_json(tmp / "verdict.json", verdict)
        write_json(tmp / "diagnostics.json", details)
        with open(tmp / "summary.txt", "w") as fh:
            fh.write(summary)
        final = results_dir / vid
        # Logged paths name the temporary directory; point them at the final one.
        for name in ("commands.txt", "diagnostics.json", "summary.txt"):
            p = tmp / name
            p.write_text(p.read_text().replace(tmp.name, final.name))
        if final.exists():
            shutil.rmtree(final)
        os.rename(tmp, final)
    except BaseException:
        shutil.rmtree(tmp, ignore_errors=True)
        raise
    if not quiet:
        print(f"M3 {vid}: {verdict['outcome']} | {verdict['evidence'][:160]}")
        print(f"   -> {rel(final / 'verdict.json')}")
    return verdict, details


def _evaluate(meta, clang, out, t0):
    vid = meta["id"]
    version = clang_version(clang)
    (out / "clang-version.txt").write_text(version + "\n")
    commands = []
    base_inputs = inputs_for(BASE_META)
    var_inputs = inputs_for(meta)

    verdict = {
        "method": METHOD, "variant": vid, "outcome": None,
        "activated": None,
        "activation_detail": "static analysis: no execution, so no activation marker can fire "
                             "(EXPECTATIONS.md section 4: a non-detection by M3 is MISS)",
        "evidence_kind": "none", "evidence": "", "detections": 0, "population": 0,
        "wall_s": 0.0, "peak_mb": None, "dnf_runs": [], "notes": "",
    }
    details = {
        "method": METHOD, "variant": vid, "meta": meta, "started_utc": now_utc(),
        "repo_head": subprocess.run(["git", "-C", str(REPO), "rev-parse", "HEAD"],
                                    capture_output=True, text=True).stdout.strip(),
        "clang": clang, "clang_version": version, "flags": COMMON_FLAGS,
        "checkers": CHECKERS, "time_budget_s_per_side": TIME_BUDGET_S,
        "memory_guard_mb": MEM_GUARD_MB, "near_lines": NEAR_LINES,
    }

    # Go-only variant: the C side is BASE, which M3 has already analysed.
    if not meta.get("c_source"):
        verdict.update(outcome="N/A", evidence="C side identical to BASE (meta.c_source is null)",
                       notes="variant leaves C unchanged; M3 observes C only")
        details["inputs"] = {}
        return finish(verdict, details, commands, out, t0, None, None)

    # The checker list actually enabled by the driver (defaults plus the four groups).
    lst = out / "enabled-checkers.txt"
    cmd = [clang] + COMMON_FLAGS + ["-I", str(base_inputs["include"]), "-Xanalyzer",
                                    f"-analyzer-checker={CHECKERS}", "-Xanalyzer",
                                    "-analyzer-list-enabled-checkers",
                                    str(base_inputs["files"]["hash.c"])]
    commands.append(f"(cd <results dir> && {shlex.join(cmd)}) > enabled-checkers.txt")
    with open(lst, "w") as fh:
        subprocess.run(cmd, cwd=out, stdout=fh, stderr=subprocess.STDOUT, timeout=60)

    details["inputs"] = {
        side: {role: ({"path": rel(p), "sha256": sha256(p)} if p is not None and p.is_file() else None)
               for role, p in inp["files"].items()} | {"include": rel(inp["include"])}
        for side, inp in (("variant", var_inputs), ("base", base_inputs))
    }

    is_base = vid == "BASE"
    var_side = analyse_side(clang, "variant" if not is_base else "run1", var_inputs, out,
                            TIME_BUDGET_S, commands)
    base_side = analyse_side(clang, "base" if not is_base else "run2", base_inputs, out,
                             TIME_BUDGET_S, commands)
    changes = change_map(base_inputs, var_inputs)
    return finish(verdict, details, commands, out, t0, var_side, base_side, changes,
                  is_base=is_base)


def finish(verdict, details, commands, out, t0, var_side, base_side, changes=None, is_base=False):
    with open(out / "commands.txt", "w") as fh:
        fh.write("# exact commands, in the order they ran\n" + "\n".join(commands) + "\n")
    verdict["wall_s"] = round(time.monotonic() - t0, 2)
    verdict["peak_mb"] = round(children_maxrss_mb(), 1)
    if not var_side:  # N/A
        details["verdict"] = verdict
        return verdict, details, f"M3 {verdict['variant']}: {verdict['outcome']}\n{verdict['notes']}\n"

    notes = []
    var_d, base_d = var_side["diagnostics"], base_side["diagnostics"]
    details.update({
        "runs": var_side["runs"] + base_side["runs"],
        "variant_diagnostics": [strip_internal(d) for d in var_d],
        "base_diagnostics": [strip_internal(d) for d in base_d],
        "changes": {r: {"changed_lines": sorted(c["lines"]), "marker_lines": sorted(c["markers"]),
                        "hunks": c["hunks"], "changed_functions": c["functions"]}
                    for r, c in (changes or {}).items()},
    })
    verdict["dnf_runs"] = var_side["dnf"] + base_side["dnf"]
    errors = var_side["errors"] + base_side["errors"]
    notes += var_side["notes"] + base_side["notes"]
    verdict["population"] = len(var_d)

    def tail():
        notes.append(f"Apple/LLVM clang: {details['clang_version'].splitlines()[0]}; "
                     f"flags {' '.join(COMMON_FLAGS)} -Xanalyzer -analyzer-checker={CHECKERS}; "
                     f"BASE re-analysed in this run; wall {verdict['wall_s']} s "
                     f"(variant {var_side['wall_s']} s, base {base_side['wall_s']} s)")
        verdict["notes"] = " | ".join(notes)
        details["verdict"] = verdict

    if errors:
        verdict.update(outcome="ERROR", evidence=errors[0])
        notes.append("analyzer errors: " + "; ".join(errors))
        tail()
        return verdict, details, render_summary(verdict, details, [], [], var_d, base_d)
    if verdict["dnf_runs"]:
        verdict.update(outcome="DNF", evidence="cap hit: " + ", ".join(verdict["dnf_runs"]))
        tail()
        return verdict, details, render_summary(verdict, details, [], [], var_d, base_d)

    new, gone = compare(var_d, base_d, changes or {})
    related = [d for d in new if d["links"]]
    unrelated = [d for d in new if not d["links"]]
    details["new"] = [strip_internal(d) for d in new]
    details["disappeared"] = [strip_internal(d) for d in gone]

    if is_base:
        if new or gone:
            verdict.update(outcome="ERROR", evidence="analyzer output differs between two runs of "
                           f"BASE: {len(new)} extra, {len(gone)} missing")
        else:
            verdict.update(outcome="CLEAN", evidence=f"two runs of BASE agree: {len(var_d)} "
                           "diagnostics, none new")
            notes.append("baseline: " + "; ".join(short(d, False) for d in var_d))
    elif related:
        best = related[0]
        tier = "located" if any(l in LOCATED for l in best["links"]) else "path-linked"
        assert tier == "located" or any(l in PATH_LINKED for l in best["links"])
        details["det_tier"] = tier
        verdict.update(outcome="DET", evidence_kind="static-diagnostic",
                       evidence=f"{short(best)}; tier {tier}; path: {path_summary(best)}",
                       detections=len(related))
        notes.append(f"{len(related)} new diagnostic(s) linked to the change: " +
                     "; ".join(short(d) for d in related))
        if meta_group(details) == "control":
            notes.append("CONTROL variant: any DET here is a false positive (FP, EXPECTATIONS.md s.4)")
    else:
        verdict.update(outcome="MISS", evidence="no diagnostic absent from BASE is linked to the "
                       "changed code" + (f" ({len(unrelated)} unlinked new, see notes)"
                                         if unrelated else ""))
    if unrelated:
        notes.append(f"REVIEW: {len(unrelated)} new diagnostic(s) with no location or path link to "
                     "the changed code (judged not a detection; possible analyzer budget effect): " +
                     "; ".join(short(d) for d in unrelated))
    if gone:
        notes.append(f"{len(gone)} BASE diagnostic(s) absent on the variant (not a detection): " +
                     "; ".join(short(d, False) for d in gone))
    if not is_base:
        notes.append(f"variant {len(var_d)} diagnostics {histogram(var_d)}; BASE {len(base_d)} "
                     f"{histogram(base_d)}; new {len(new)}")
        uaf = [d for d in var_d if d["checker"] == "unix.Malloc" and "after it is" in d["message"]]
        notes.append(f"use-after-free diagnostics on the variant: {len(uaf)}")
        ch = details["changes"].get("paxos.c", {})
        notes.append("changed functions (paxos.c): " + (", ".join(ch.get("changed_functions", []))
                                                        or "none"))
    tail()
    return verdict, details, render_summary(verdict, details, new, gone, var_d, base_d)


def meta_group(details):
    return (details.get("meta") or {}).get("group")


def render_summary(verdict, details, new, gone, var_d, base_d):
    L = [f"M3 (Clang Static Analyzer) on {verdict['variant']}: {verdict['outcome']}",
         f"started {details.get('started_utc')}  repo HEAD {details.get('repo_head')}",
         details.get("clang_version", "").splitlines()[0] if details.get("clang_version") else "",
         f"checkers {CHECKERS}; flags {' '.join(COMMON_FLAGS)}", ""]
    for side, info in (details.get("inputs") or {}).items():
        L.append(f"{side}: " + ", ".join(f"{r}={v['path']} ({v['sha256'][:12]})"
                                         for r, v in info.items() if isinstance(v, dict)))
    L.append("")
    for side, ds in (("variant", var_d), ("BASE", base_d)):
        L.append(f"{side}: {len(ds)} diagnostics")
        for d in ds:
            L.append("  " + short(d, False))
    L.append("")
    for role, c in (details.get("changes") or {}).items():
        if c["hunks"]:
            L.append(f"changed in {role}: {len(c['hunks'])} hunk(s); functions: "
                     f"{', '.join(c['changed_functions']) or 'none'}")
            for h in c["hunks"]:
                L.append(f"  {h['tag']}: base {h['base_lines']} -> variant {h['variant_lines']}"
                         + (" (marker only)" if h["marker_only"] else ""))
    L.append("")
    L.append(f"new diagnostics (absent from BASE): {len(new)}")
    for d in new:
        L.append("  " + short(d))
        for e in d["events"]:
            L.append(f"      {e['role']}:{e['line']}: {e['message']}")
    L.append(f"disappeared (in BASE, not in variant): {len(gone)}")
    for d in gone:
        L.append("  " + short(d, False))
    L.append("")
    L.append("verdict: " + json.dumps(verdict, indent=2))
    return "\n".join(L) + "\n"


# --------------------------------------------------------------------------- self-test

SELFTESTS = [
    {
        "id": "S-LEAK", "expect": "DET", "tier": "located",
        "description": "omitted free(responses) on the out-of-memory path of paxos_start_propose",
        "old": "    if (status == PAXOS_NO_MEMORY) {\n        free(responses);\n        return status;\n    }\n",
        "new": "    if (status == PAXOS_NO_MEMORY) {\n        return status;\n    }\n",
    },
    {
        "id": "S-UNINIT", "expect": "DET", "tier": "path-linked",
        "description": "new_responses uses malloc instead of calloc (bitmap not zeroed); the "
                       "garbage read is reported in handle_reply, away from the change",
        "old": "    return calloc(count == 0 ? 1 : count, sizeof(bool));",
        "new": "    return malloc((count == 0 ? 1 : count) * sizeof(bool));",
    },
    {
        "id": "S-SHIFT", "expect": "MISS", "tier": None,
        "description": "five comment lines inserted before the first include: every line number "
                       "shifts, behaviour is unchanged",
        "old": '#include "paxos.h"\n',
        "new": "/* M3 self-test\n * line shift\n * line shift\n * line shift\n */\n#include \"paxos.h\"\n",
    },
    {
        "id": "S-MARK", "expect": "MISS", "tier": None,
        "description": "activation-marker scaffolding only (INJECT_HIT block and a call), no "
                       "behaviour change: checks that marker lines are ignored",
        "old": "static bool text_equals(PaxosString left, PaxosString right)\n{\n",
        "new": "#ifdef INJECT_TRACE\nunsigned long inject_hit_count;\n#define INJECT_HIT() "
               "((void)++inject_hit_count)\n#else\n#define INJECT_HIT() ((void)0)\n#endif\n\n"
               "static bool text_equals(PaxosString left, PaxosString right)\n{\n    INJECT_HIT();\n",
    },
]


def selftest():
    root = RESULTS_DIR / "_selftest"
    faults, results = root / "faults", root / "results"
    if root.exists():
        shutil.rmtree(root)
    faults.mkdir(parents=True)
    src_path = REPO / "c1" / "paxos.c"
    src = src_path.read_text()
    rows, ok = [], True
    for t in SELFTESTS:
        if src.count(t["old"]) != 1:
            raise Fatal(f"self-test {t['id']}: anchor not found exactly once in c1/paxos.c")
        d = faults / t["id"]
        d.mkdir()
        mutated = src.replace(t["old"], t["new"])
        (d / "paxos.c").write_text(mutated)
        diff = difflib.unified_diff(src.splitlines(True), mutated.splitlines(True),
                                    "c1/paxos.c", rel(d / "paxos.c"))
        (d / "c.diff").write_text("".join(diff))
        write_json(d / "meta.json", {
            "id": t["id"], "group": "selftest", "c_source": rel(d / "paxos.c"),
            "c_header_dir": "c1", "go_source": None, "description": t["description"],
            "activation": None, "c_marker": t["id"] == "S-MARK", "go_marker": False,
            "scored": False})
        v, det = evaluate(t["id"], faults, results, quiet=True)
        tier = det.get("det_tier")
        match = v["outcome"] == t["expect"] and tier == t["tier"]
        ok &= match
        rows.append({"id": t["id"], "expect": t["expect"], "expect_tier": t["tier"],
                     "outcome": v["outcome"], "tier": tier, "match": match,
                     "detections": v["detections"], "population": v["population"],
                     "wall_s": v["wall_s"], "evidence": v["evidence"]})
        print(f"{t['id']:9} expect {t['expect']:4}/{t['tier']}  got {v['outcome']:4}/{tier}  "
              f"{'ok' if match else 'MISMATCH'}  {v['wall_s']} s  {v['evidence'][:110]}")
    write_json(root / "selftest.json", {"finished_utc": now_utc(), "all_match": ok, "rows": rows})
    print(f"self-test {'passed' if ok else 'FAILED'}: {rel(root / 'selftest.json')}")
    return 0 if ok else 1


# --------------------------------------------------------------------------- Part B probe

# Part B's single-translation-unit probes (origin/shurong/part-b-analysis 2f64598,
# part_b/static/c{0,1}_snapshot.c), with the include rewritten to use -I.
PROBE_C0 = """#include "paxos.c"

int main(void)
{
    const PaxosAddress peers[] = {
        paxos_text("s1"), paxos_text("s2"), paxos_text("s3")
    };
    PaxosServer server;
    if (paxos_new_server(&server, peers, 3, 0,
                         paxos_string(paxos_text("v1"))) != PAXOS_OK) {
        return 0;
    }
    if (paxos_start_propose(&server) != PAXOS_OK) {
        paxos_server_free(&server);
        return 0;
    }

    PaxosServerAttribute snapshot = paxos_server_attribute(&server);
    paxos_server_free(&server);

    /* C0 returns a shallow copy, so the server free invalidates this pointer. */
    return snapshot.proposer.responses[0] ? 0 : 1;
}
"""

PROBE_C1 = """#include "paxos.c"

int main(void)
{
    const PaxosAddress peers[] = {
        paxos_text("s1"), paxos_text("s2"), paxos_text("s3")
    };
    PaxosServer server;
    if (paxos_new_server(&server, peers, 3, 0,
                         paxos_string(paxos_text("v1"))) != PAXOS_OK) {
        return 0;
    }
    if (paxos_start_propose(&server) != PAXOS_OK) {
        paxos_server_free(&server);
        return 0;
    }

    PaxosServerAttribute snapshot;
    if (paxos_server_attribute(&server, &snapshot) != PAXOS_OK) {
        paxos_server_free(&server);
        return 0;
    }
    paxos_server_free(&server);

    /* C1 owns an independent reply bitmap until the matching free call. */
    int result = snapshot.proposer.responses[0] ? 0 : 1;
    paxos_server_attribute_free(&snapshot);
    return result;
}
"""


def probe():
    """Context for N1 only, not part of the M3 verdict: the same analyzer with a client in the TU."""
    clang = find_clang()
    root = RESULTS_DIR / "_probe"
    if root.exists():
        shutil.rmtree(root)
    root.mkdir(parents=True)
    rows, commands = [], []
    for name, text, inc in (("c0_snapshot", PROBE_C0, "c0"), ("c1_snapshot", PROBE_C1, "c1")):
        src = root / f"{name}.c"
        src.write_text(text)
        cmd = [clang] + COMMON_FLAGS + ["-I", inc, "-Xanalyzer", "-analyzer-output=text",
                                        "-Xanalyzer", f"-analyzer-checker={CHECKERS}", rel(src)]
        log = root / f"{name}.log"
        commands.append(f"(cd {shlex.quote(str(REPO))} && {shlex.join(cmd)}) > {rel(log)} 2>&1")
        rec = run_guarded(cmd, log, TIME_BUDGET_S, REPO)
        warns, errs = parse_text_log(log)
        uaf = [w for w in warns if "Use of memory after it is" in w]
        rows.append({"probe": name, "include": inc, "rc": rec["rc"], "cap": rec["cap"],
                     "wall_s": rec["wall_s"], "warnings": len(warns), "use_after_free": len(uaf),
                     "first_uaf": uaf[0] if uaf else None, "errors": errs[:3], "log": rel(log)})
        print(f"{name}: exit {rec['rc']} warnings {len(warns)} use-after-free {len(uaf)} "
              f"{rec['wall_s']} s")
    (root / "commands.txt").write_text("\n".join(commands) + "\n")
    (root / "clang-version.txt").write_text(clang_version(clang) + "\n")
    write_json(root / "probe.json", {"finished_utc": now_utc(), "rows": rows,
                                     "note": "context for N1 only; the M3 verdict never uses a probe"})
    return 0


# --------------------------------------------------------------------------- main

def main(argv):
    ap = argparse.ArgumentParser(description="M3: Clang Static Analyzer driver")
    ap.add_argument("variant", nargs="?", help="variant id (BASE, N1, A1, ...)")
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--probe", action="store_true")
    args = ap.parse_args(argv)
    try:
        if args.selftest:
            return selftest()
        if args.probe:
            return probe()
        if not args.variant:
            ap.error("give a variant id, --selftest or --probe")
        evaluate(args.variant, FAULTS_DIR, RESULTS_DIR)
        return 0
    except Fatal as exc:
        print(f"M3: cannot evaluate: {exc}", file=sys.stderr)
        return 2
    except Exception:
        traceback.print_exc()
        print("M3: internal error, no verdict written", file=sys.stderr)
        return 3


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
