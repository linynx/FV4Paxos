#!/usr/bin/env python3
"""Driver M2: Part A's paired Go/C trace replay of the 5,123 saved inputs.

  python3 verify/inject/methods/replay/m2.py M2 <ID>

Go side: go_original with the overlay that tests/compare.ps1 uses in corpus
mode (tests/go_oracle_test.go as translation_trace_test.go and
tests/go_corpus_test.go as translation_corpus_test.go), plus the variant's
server.go when it has one, running TestPaxosCorpusTrace with
PAXOS_TRACE_FIXTURE=<inputs> and PAXOS_CORPUS_TRACE=<trace>. Only when that run
fails is it repeated with replay/inject_isolated_test.go (one subtest per case)
to isolate the failing cases.

C side: tests/corpus.c + fuzzing/schedule.c + tests/trace_format.c + the
variant's paxos.c and hash.c, ASan + UBSan, run as ./corpus <inputs> <trace>.
corpus.c stops at the first failing case, so after a failure the remaining
inputs are replayed in a fresh process; replay/corpus_hook.c names the case in
which a process stopped and counts the activation marker per case.

Comparison: compare.ps1's ordinal line-by-line comparison, done per input
instead of stopping at the first difference. Retained and random inputs are
separate batches, as in Part A.

The build runs directly (light); the Go runs, C runs and comparison run as the
inner command "m2.py --inner <results dir>" through verify/tools/run_capped.py
(8 GB, 600 s). Results: verify/inject/results/M2/<ID>/.
"""
import csv
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import common as C  # noqa: E402

KEEP_EXCERPTS = 3
KEEP_CRASH_REPORTS = 10
CASE_RE = re.compile(r"^PAXOS_TRACE CASE (\d+) ")
STEP_RE = re.compile(r"^PAXOS_TRACE STEP (\d+) opcode=\d+ selector=\d+ kind=([0-5]) ")
BRANCH_RE = re.compile(r"^PAXOS_TRACE SUCCESSORS 2/false chosen=([01])$")
SUCC_RE = re.compile(r"^PAXOS_TRACE SUCCESSORS (\d+)/(true|false) chosen=(\d+)$")
OUT_RE = re.compile(r"^PAXOS_TRACE OUT (\d+)$")
REPLAY_FAILED_RE = re.compile(r"case (\d+), step (\d+): replay failed")
EVENTS = ["deliver", "duplicate", "drop", "timeout", "propose-v1", "propose-v2"]


# ----------------------------------------------------------------------------
# build (outer, direct)

def build(meta, work, log):
    source, header_dir, hash_c = C.c_paths(meta)
    flags = C.SAN_FLAGS_M2 + ["-DINJECT_TRACE", "-I", str(header_dir)]
    units = [
        ("paxos", source, []),
        ("hash", hash_c, []),
        ("trace_format", C.REPO / "tests" / "trace_format.c", []),
        ("schedule", C.REPO / "fuzzing" / "schedule.c", []),
        ("corpus", C.REPO / "tests" / "corpus.c", ["-Dpaxos_schedule_init=inject_schedule_init_hook"]),
        ("corpus_hook", C.HERE / "corpus_hook.c", ["-I", str(C.REPO / "fuzzing")]),
    ]
    for name, src, extra in units:
        C.clang(flags + extra + ["-c", src, "-o", work / f"{name}.o"], log)
    C.clang(C.SAN_FLAGS_M2 + [work / f"{name}.o" for name, _, _ in units] + ["-o", work / "corpus"], log)
    refs = C.undefined_symbols([work / n for n in ("corpus.o", "schedule.o", "trace_format.o",
                                                   "corpus_hook.o")], log)
    warnings = sum(1 for line in Path(log).read_text().splitlines() if "warning:" in line)

    go_pkg = C.REPO / "go_original" / "pkg" / "paxos"
    replace = {
        str(go_pkg / "translation_trace_test.go"): str(C.REPO / "tests" / "go_oracle_test.go"),
        str(go_pkg / "translation_corpus_test.go"): str(C.REPO / "tests" / "go_corpus_test.go"),
    }
    if meta.get("go_source"):
        replace[str(go_pkg / "server.go")] = str(C.REPO / meta["go_source"])
    C.write_json(work / "overlay.json", {"Replace": replace})
    fallback = dict(replace)
    fallback[str(go_pkg / "inject_isolated_test.go")] = str(C.HERE / "inject_isolated_test.go")
    C.write_json(work / "overlay_fallback.json", {"Replace": fallback})
    return {"snapshot_api_referenced": "_paxos_server_attribute" in refs, "warnings": warnings}


# ----------------------------------------------------------------------------
# inner: Go side

def run_go(work, spec, logdir):
    """Go trace of one input set. Returns (trace path, per-case status dict, hit, notes)."""
    name = spec["name"]
    trace = work / f"go_{name}.trace"
    hit_file = work / f"go_hit_{name}"
    for path in (trace, hit_file):
        if path.exists():
            path.unlink()
    env = dict(os.environ, PAXOS_TRACE_FIXTURE=str(spec["path"]), PAXOS_CORPUS_TRACE=str(trace),
               INJECT_TRACE_FILE=str(hit_file), GOTOOLCHAIN="local")
    cmd = ["go", "test", "-overlay", str(work / "overlay.json"), "./pkg/paxos",
           "-run", "^TestPaxosCorpusTrace$", "-count=1", "-timeout", "0", "-v"]
    status = C.run_logged(cmd, logdir / f"go_{name}.log", cwd=C.REPO / "go_original", env=env)
    if status == 0:
        return trace, {}, hit_file.exists(), ""
    # Fallback: isolate the failing cases.
    status_file = work / f"go_status_{name}"
    env["INJECT_GO_STATUS"] = str(status_file)
    cmd = ["go", "test", "-overlay", str(work / "overlay_fallback.json"), "./pkg/paxos",
           "-run", "^TestInjectCorpusIsolated$", "-count=1", "-timeout", "0", "-v"]
    C.run_logged(cmd, logdir / f"go_{name}_isolated.log", cwd=C.REPO / "go_original", env=env)
    statuses = {}
    panics = {}
    if status_file.exists():
        for line in status_file.read_text(errors="replace").splitlines():
            if line.startswith("CASE "):
                parts = line.split()
                statuses[int(parts[1])] = parts[2] == "ok=true"
            elif line.startswith("PANIC "):
                parts = line.split(" ", 2)
                panics[int(parts[1])] = parts[2] if len(parts) > 2 else ""
    if len(statuses) != spec["inputs"]:
        tail = (logdir / f"go_{name}.log").read_text(errors="replace")[-800:]
        raise C.EvaluationError(f"Go side of {name} failed and the isolated rerun covered "
                                f"{len(statuses)} of {spec['inputs']} cases; go_{name}.log ends: {tail}")
    failed = {k: ("go-panic: " + panics[k][:200]) if k in panics else "go-test-failure"
              for k, ok in statuses.items() if not ok}
    note = (f"TestPaxosCorpusTrace failed on {name}; isolated rerun: {len(failed)} failing case(s)")
    return trace, failed, hit_file.exists(), note


# ----------------------------------------------------------------------------
# inner: C side

def parse_case_log(path):
    begins, ends, died = [], {}, None
    exited = False
    if path.exists():
        for line in path.read_text(errors="replace").splitlines():
            parts = line.split()
            if not parts:
                continue
            if parts[0] == "BEGIN":
                begins.append(int(parts[1]))
            elif parts[0] == "END":
                ends[int(parts[1])] = int(parts[2].split("=", 1)[1])
            elif parts[0] == "DIED":
                died = {"case": int(parts[1]), "hits": int(parts[2].split("=", 1)[1]),
                        "sanitizer": parts[3] == "sanitizer=1"}
            elif parts[0] == "EXIT":
                exited = True
    return begins, ends, died, exited


def run_c(work, spec, lines, outdir, crash_counter):
    """C trace segments of one input set, restarting after each failing case.
    Returns (segments [(start, trace path)], c_status {case: text}, c_hits {case: n},
             stderr reports {case: text})."""
    name = spec["name"]
    total = spec["inputs"]
    env_base = dict(os.environ, **C.SANITIZER_ENV_FAST)
    segments, c_status, c_hits, reports = [], {}, {}, {}
    start = 0
    while start < total:
        seg = len(segments)
        if start == 0:
            fixture = spec["path"]
        else:
            fixture = work / f"c_{name}_rest.hex"
            fixture.write_text("\n".join(lines[start:]) + "\n")
        trace = work / f"c_{name}_{seg:05d}.trace"
        case_log = work / f"c_{name}_{seg:05d}.cases"
        err_path = work / "c_segment.stderr"
        for path in (trace, case_log):
            if path.exists():
                path.unlink()
        env = dict(env_base, INJECT_CASE_LOG=str(case_log))
        with open(err_path, "w") as err:
            proc = subprocess.run([str(work / "corpus"), str(fixture), str(trace)],
                                  stdout=subprocess.DEVNULL, stderr=err, env=env)
        segments.append((start, trace))
        begins, ends, died, exited = parse_case_log(case_log)
        for rel_case, hits in ends.items():
            c_hits[start + rel_case] = hits
        if proc.returncode == 0:
            if len(ends) != total - start:
                raise C.EvaluationError(f"C replay of {name} from {start} exited 0 after "
                                        f"{len(ends)} of {total - start} cases")
            break
        if not begins:
            raise C.EvaluationError(f"C replay of {name} from {start} failed (exit {proc.returncode}) "
                                    f"before its first case; stderr: {err_path.read_text()[-400:]}")
        rel_case = begins[-1]
        case = start + rel_case
        stderr_text = err_path.read_text(errors="replace")
        summary = C.sanitizer_summary(stderr_text)
        if died is not None:
            c_hits[case] = died["hits"]
        if summary is not None:
            c_status[case] = "sanitizer: " + summary
        elif died is not None and not died["sanitizer"]:
            c_status[case] = "abort (SIGABRT in the C replay)"
        else:
            found = REPLAY_FAILED_RE.search(stderr_text)
            if found and int(found.group(1)) == rel_case:
                c_status[case] = f"replay-failed at step {found.group(2)} (step status or schedule consistency)"
            else:
                c_status[case] = f"died with exit status {proc.returncode}"
        reports[case] = stderr_text
        slot = 0 if summary is not None else 1
        crash_counter[slot] += 1
        if crash_counter[slot] <= KEEP_CRASH_REPORTS:
            crash_dir = outdir / "c_failures"
            crash_dir.mkdir(exist_ok=True)
            (crash_dir / f"{name}_line{case + 1:04d}.stderr.txt").write_text(stderr_text)
        start = case + 1
    return segments, c_status, c_hits, reports


# ----------------------------------------------------------------------------
# inner: comparison

def go_cases(path):
    """(case index, first trace line number (1-based), lines) per case of a Go trace."""
    lines, index, first, number = [], None, 0, 0
    with open(path, errors="replace") as handle:
        for raw in handle:
            number += 1
            line = raw.rstrip("\n")
            found = CASE_RE.match(line)
            if found:
                if index is not None:
                    yield index, first, lines
                index, first, lines = int(found.group(1)), number, []
            lines.append(line)
    if index is not None:
        yield index, first, lines


def c_cases(segments):
    """(absolute case index, lines) over the C segments, CASE lines renumbered."""
    for start, trace in segments:
        if not trace.exists():
            continue
        lines, index = [], None
        with open(trace, errors="replace") as handle:
            for raw in handle:
                line = raw.rstrip("\n")
                found = CASE_RE.match(line)
                if found:
                    if index is not None:
                        yield index, lines
                    index = start + int(found.group(1))
                    line = f"PAXOS_TRACE CASE {index} " + line[found.end():]
                    lines = []
                lines.append(line)
        if index is not None:
            yield index, lines


def successor_block(lines, header):
    found = SUCC_RE.match(lines[header])
    if not found:
        return None
    entries, i = [], header + 1
    for _ in range(int(found.group(1))):
        if i >= len(lines) or not lines[i].startswith("PAXOS_TRACE SUCCESSOR "):
            return None
        entry = [lines[i]]
        i += 1
        out = OUT_RE.match(lines[i]) if i < len(lines) else None
        if not out:
            return None
        count = int(out.group(1))
        entry += lines[i:i + 1 + count]
        i += 1 + count
        entries.append(tuple(entry))
    return lines[header], entries, i


def order_only(go, c, d):
    """True when the first difference (index d) lies inside a SUCCESSORS block whose
    successors are the same multiset in Go and C, listed in a different order."""
    header = None
    for j in range(d, -1, -1):
        if go[j].startswith("PAXOS_TRACE STEP "):
            break
        if go[j].startswith("PAXOS_TRACE SUCCESSORS "):
            header = j
            break
    if header is None or header >= len(c):
        return False
    gb, cb = successor_block(go, header), successor_block(c, header)
    if gb is None or cb is None or gb[0] != cb[0] or d >= gb[2]:
        return False
    return gb[1] != cb[1] and sorted(gb[1]) == sorted(cb[1])


def step_of(lines, d):
    for j in range(min(d, len(lines) - 1), -1, -1):
        found = STEP_RE.match(lines[j])
        if found:
            return found.group(1)
    return "initial"


def compare_set(spec, go_trace, go_failed, segments, c_status, inputs_of_set, outdir, excerpt_counter):
    """Per-input comparison of one set. Returns (per-case rows, totals)."""
    totals = {"cases": 0, "steps": 0, "go_lines": 0, "c_lines": 0, "compared_lines": 0,
              "events": [0] * 6, "branches": [0, 0]}
    rows = {}
    c_iter = c_cases(segments)
    c_next = next(c_iter, None)
    for case, first_line, go in go_cases(go_trace):
        totals["cases"] += 1
        totals["go_lines"] += len(go)
        for line in go:
            found = STEP_RE.match(line)
            if found:
                totals["steps"] += 1
                totals["events"][int(found.group(2))] += 1
            branch = BRANCH_RE.match(line)
            if branch:
                totals["branches"][int(branch.group(1))] += 1
        while c_next is not None and c_next[0] < case:
            c_next = next(c_iter, None)
        c = c_next[1] if c_next is not None and c_next[0] == case else []
        totals["c_lines"] += len(c)
        totals["compared_lines"] += max(len(go), len(c))
        go_state = go_failed.get(case, "ok")
        c_state = c_status.get(case, "ok")
        row = {"go": go_state, "c": c_state, "result": "match", "line": "", "step": "",
               "go_line": "", "c_line": ""}
        if c_state.startswith("sanitizer"):
            row["result"] = "sanitizer"
            row["step"] = step_of(c, len(c) - 1) if c else "initial"
        elif go == c:
            if go_state != "ok" and c_state != "ok":
                row["result"] = "both-failed"
            elif go_state != "ok" or c_state != "ok":
                row["result"] = "one-sided-failure"
            if row["result"] != "match":
                row["step"] = step_of(go, len(go) - 1) if go else "initial"
        else:
            d = next((i for i in range(min(len(go), len(c))) if go[i] != c[i]), min(len(go), len(c)))
            row["result"] = "differ-order" if order_only(go, c, d) else "differ"
            row["line"] = first_line + d
            row["step"] = step_of(go, d)
            row["go_line"] = go[d] if d < len(go) else "(end of trace)"
            row["c_line"] = c[d] if d < len(c) else "(end of trace)"
            if excerpt_counter[0] < KEEP_EXCERPTS:
                excerpt_counter[0] += 1
                exdir = outdir / "diff_excerpts"
                exdir.mkdir(exist_ok=True)
                stem = f"{spec['name']}_line{case + 1:04d}"
                (exdir / f"{stem}.go.txt").write_text("\n".join(go) + "\n")
                (exdir / f"{stem}.c.txt").write_text("\n".join(c) + "\n")
        rows[case] = row
    if totals["cases"] != spec["inputs"]:
        raise C.EvaluationError(f"the Go trace of {spec['name']} contains {totals['cases']} cases, "
                                f"expected {spec['inputs']}")
    return rows, totals


# ----------------------------------------------------------------------------
# inner driver

def inner(outdir):
    outdir = Path(outdir)
    work = outdir / "build"
    inputs = C.load_inputs()
    result = {"sets": {}, "rows": {}, "go_hit": {}, "c_hits": {}, "notes": []}
    crash_counter, excerpt_counter = [0, 0], [0]
    progress = work / "progress.json"
    t0 = time.time()
    for spec in C.INPUT_SETS:
        name = spec["name"]
        items = [i for i in inputs if i["set"] == name]
        lines = [i["hex"] for i in items]
        base = items[0]["index"]
        C.write_json(progress, {"set": name, "phase": "go", "elapsed": round(time.time() - t0, 1)})
        tg = time.time()
        go_trace, go_failed, go_hit, go_note = run_go(work, spec, outdir)
        go_s = time.time() - tg
        if go_note:
            result["notes"].append(go_note)
        C.write_json(progress, {"set": name, "phase": "c", "elapsed": round(time.time() - t0, 1)})
        tc = time.time()
        segments, c_status, c_hits, _ = run_c(work, spec, lines, outdir, crash_counter)
        c_s = time.time() - tc
        C.write_json(progress, {"set": name, "phase": "compare", "elapsed": round(time.time() - t0, 1)})
        tk = time.time()
        rows, totals = compare_set(spec, go_trace, go_failed, segments, c_status, items, outdir,
                                   excerpt_counter)
        totals.update({"go_s": round(go_s, 2), "c_s": round(c_s, 2), "compare_s": round(time.time() - tk, 2),
                       "c_processes": len(segments)})
        result["sets"][name] = totals
        result["go_hit"][name] = go_hit
        for case, row in rows.items():
            result["rows"][str(base + case)] = row
        for case, hits in c_hits.items():
            result["c_hits"][str(base + case)] = hits
        # Traces are large (about 280 MB per side for the random set): drop them.
        for path in list(work.glob(f"go_{name}.trace")) + list(work.glob(f"c_{name}_*")):
            path.unlink()
    result["seconds"] = round(time.time() - t0, 2)
    C.write_json(work / "run_result.json", result)
    return 0


# ----------------------------------------------------------------------------
# outer driver

def symbolized_rerun(work, outdir, item):
    """Replay one input alone on the C replay binary with symbolization (light)."""
    single = work / "first_sanitizer.hex"
    single.write_text(item["hex"] + "\n")
    env = dict(os.environ, **C.SANITIZER_ENV_SYMBOLIZED)
    try:
        proc = subprocess.run([str(work / "corpus"), str(single), str(work / "first_sanitizer.trace")],
                              stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, env=env,
                              timeout=120)
    except subprocess.TimeoutExpired:
        return ""
    (outdir / "first_sanitizer_symbolized.txt").write_text(
        f"# input {C.input_name(item)} replayed alone on ./corpus, symbolized; exit {proc.returncode}\n"
        + proc.stderr)
    return C.sanitizer_detail(proc.stderr)


def main_outer(vid):
    method = "M2"
    t0 = time.time()
    outdir = C.RESULTS_DIR / method / vid
    try:
        meta = C.load_variant(vid)
    except C.EvaluationError as exc:
        C.reset_dir(outdir)
        C.write_verdict(outdir, method, vid, "ERROR", None, "", "none", "", 0, C.POPULATION,
                        time.time() - t0, None, [], f"could not load the variant: {exc}")
        print(f"{method} {vid}: ERROR {exc}", file=sys.stderr)
        return 2
    outdir = C.reset_dir(outdir)
    work = outdir / "build"
    work.mkdir()
    log = outdir / "build.log"
    population = C.POPULATION
    try:
        inputs = C.load_inputs()
        info = build(meta, work, log)
    except C.EvaluationError as exc:
        C.write_verdict(outdir, method, vid, "ERROR", None, "", "none", "", 0, population,
                        time.time() - t0, None, [], f"build or input error: {exc}")
        print(f"{method} {vid}: ERROR {exc}", file=sys.stderr)
        _cleanup(work)
        return 2
    build_s = time.time() - t0

    run_log = outdir / "run.log"
    capped = C.run_capped([sys.executable, str(Path(__file__).resolve()), "--inner", str(outdir)], run_log)
    status, capped_wall, peak_mb, word = capped["status"], capped["wall"], capped["peak_mb"], capped["word"]
    result_path = work / "run_result.json"
    if status in (124, 137) or word in ("TIME-LIMIT", "MEMORY-LIMIT"):
        where = {}
        if (work / "progress.json").exists():
            where = json.loads((work / "progress.json").read_text())
        cap = f"time limit {C.CAP_TIME_S} s" if status == 124 else f"memory cap {C.CAP_MEM_GB} GB"
        C.write_verdict(outdir, method, vid, "DNF", None, "not determined (run did not finish)", "none", "",
                        0, population, time.time() - t0 - capped["wait"], peak_mb, [f"M2:{vid}:replay"],
                        f"run_capped stopped the run at the {cap}, in set {where.get('set')} phase "
                        f"{where.get('phase')} ({where.get('elapsed')} s into the run). Queued "
                        f"{capped['wait']:.1f} s for the run_capped lock (not in wall_s).")
        _cleanup(work, all_files=True)
        return 0
    if status != 0 or not result_path.exists():
        tail = run_log.read_text(errors="replace")[-800:]
        C.write_verdict(outdir, method, vid, "ERROR", None, "", "none", "", 0, population,
                        time.time() - t0 - capped["wait"], peak_mb, [],
                        f"inner run failed with status {status}; tail of run.log: {tail}")
        print(f"{method} {vid}: ERROR inner run status {status}", file=sys.stderr)
        _cleanup(work, all_files=True)
        return 2

    run = json.loads(result_path.read_text())
    rows = {int(k): v for k, v in run["rows"].items()}
    c_hits = {int(k): v for k, v in run["c_hits"].items()}
    # both-failed is flagged as well: C's replay failed on the input (as M1 flags the
    # same PAXOS_PANIC as a counterexample, and compare.ps1 fails on any Go or C
    # failure), although the traces agree.
    flagged_kinds = ("sanitizer", "differ", "differ-order", "one-sided-failure", "both-failed")
    flagged = [i for i in sorted(rows) if rows[i]["result"] in flagged_kinds]
    by_result = {}
    for row in rows.values():
        by_result[row["result"]] = by_result.get(row["result"], 0) + 1

    with open(outdir / "per_input.csv", "w", newline="") as handle:
        writer = csv.writer(handle)
        writer.writerow(["index", "set", "line", "result", "go", "c", "c_hits", "first_diff_trace_line",
                         "step", "go_line", "c_line"])
        for item in inputs:
            r = rows[item["index"]]
            writer.writerow([item["index"], item["set"], item["line"], r["result"], r["go"], r["c"],
                             c_hits.get(item["index"], 0), r["line"], r["step"],
                             r["go_line"][:400], r["c_line"][:400]])

    # Evidence: the earliest flagged input that is not order-only; otherwise the
    # earliest order-only one.
    evidence, evidence_kind = "", "none"
    content = [i for i in flagged if rows[i]["result"] != "differ-order"]
    order = [i for i in flagged if rows[i]["result"] == "differ-order"]
    pick = content[0] if content else (order[0] if order else None)
    if pick is not None:
        r = rows[pick]
        where = f"input {C.input_name(inputs[pick])} (global index {pick})"
        if r["result"] == "sanitizer":
            evidence_kind = "sanitizer"
            evidence = f"{where}, C side, step {r['step']}: {r['c']}"
            detail = symbolized_rerun(work, outdir, inputs[pick])
            if detail:
                evidence += f"; symbolized rerun: {detail}"
        elif r["result"] == "differ-order":
            evidence_kind = "trace-difference"
            evidence = (f"order-only: {where}, step {r['step']}, trace line {r['line']}: the successors are "
                        f"the same multiset in Go and C, listed in a different order. Go: {r['go_line'][:240]} "
                        f"| C: {r['c_line'][:240]}")
        elif r["result"] == "both-failed":
            evidence_kind = "counterexample"
            evidence = (f"{where}, step {r['step']}: both sides failed at the same point with identical traces (not a Go/C "
                        f"difference). Go: {r['go']}; C: {r['c']}")
        else:
            evidence_kind = "trace-difference"
            what = "one side failed" if r["result"] == "one-sided-failure" else "trace differs"
            evidence = (f"{where}, step {r['step']}, trace line {r['line']}: {what}. Go: {r['go_line'][:240]} "
                        f"| C: {r['c_line'][:240]}")
            if r["go"] != "ok" or r["c"] != "ok":
                evidence += f" (Go status: {r['go']}; C status: {r['c']})"

    # Activation.
    go_hit_any = any(run["go_hit"].values())
    c_hit_inputs = [i for i in sorted(c_hits) if c_hits[i] > 0]
    parts = []
    if meta.get("c_marker"):
        parts.append(f"C marker fired on {len(c_hit_inputs)} of {population} inputs in the C replay")
    if meta.get("go_marker"):
        parts.append("Go marker fired (INJECT_TRACE_FILE written) in the "
                     + (", ".join(k for k, v in run["go_hit"].items() if v) or "no") + " run(s)")
    if meta.get("c_marker") or meta.get("go_marker"):
        activated = (bool(c_hit_inputs) and bool(meta.get("c_marker"))) or (go_hit_any and bool(meta.get("go_marker")))
        activation_detail = "; ".join(parts)
    elif C.snapshot_activation(meta):
        activated = False if not info["snapshot_api_referenced"] else None
        activation_detail = ("no marker; activation is the snapshot-lifetime condition. The C replay harness "
                             "objects (corpus.o, schedule.o, trace_format.o, corpus_hook.o) do not reference "
                             "paxos_server_attribute (nm -u), so no snapshot is taken and the condition cannot occur")
    else:
        activated = None
        activation_detail = "no activation marker in this variant"

    detections = len(flagged)
    if vid == "BASE":
        outcome = "CLEAN" if detections == 0 else "DET"
    elif detections:
        outcome = "DET"
    elif meta.get("group") == "control":
        outcome = "CLEAN"
    elif activated is True:
        outcome = "MISS-ACT"
    elif activated is False:
        outcome = "NOT-ACT"
    else:
        outcome = "MISS"

    notes = []
    for name, t in run["sets"].items():
        spec = next(s for s in C.INPUT_SETS if s["name"] == name)
        same = (t["cases"], t["steps"], t["go_lines"]) == (spec["inputs"], spec["steps"], spec["lines"])
        notes.append(f"{name}: Go trace {t['cases']} inputs, {t['steps']} steps, {t['go_lines']} lines "
                     f"({'equal to' if same else 'differs from'} Part A's {spec['inputs']}/{spec['steps']}/"
                     f"{spec['lines']}); C trace {t['c_lines']} lines; events " + ", ".join(f"{e}={n}" for e, n in zip(EVENTS, t["events"]))
                     + f"; two-successor choices first={t['branches'][0]}, second={t['branches'][1]}; "
                     f"Go {t['go_s']} s, C {t['c_s']} s in {t['c_processes']} process(es), compare {t['compare_s']} s.")
    notes.append("Per-input results: " + ", ".join(f"{k} {v}" for k, v in sorted(by_result.items())) + ".")
    if order:
        notes.append(f"Order-only differences (successors listed in another order at the first divergence; "
                     f"later lines then differ because the scheduler picks successors by index): {len(order)}; "
                     f"other differences or failures: {len(content)}.")
    notes.extend(n + "." for n in run.get("notes", []))
    if meta.get("c_marker"):
        notes.append(f"Marker-firing inputs that were flagged: {len(set(c_hit_inputs) & set(flagged))}. C marker "
                     "counts include the extra handler call that corpus.c makes to trace all branches.")
    if meta.get("group") == "reference":
        notes.append("Reference fault: Go and C are changed identically, so a Go/C comparison can only report a "
                     "difference if the injection is not identical (decided by construction).")
    if meta.get("group") == "control" and detections:
        notes.append("Control variant flagged: a scorer must decide between FP and an expected order-only flag.")
    if info["warnings"]:
        notes.append(f"Compiler warnings in the C build: {info['warnings']} (see build.log; -Werror is not used).")
    notes.append(f"Build {build_s:.1f} s; capped run wall {capped_wall} s (run_capped, 8 GB / 600 s); queued "
                 f"{capped['wait']:.1f} s for the run_capped lock (not in wall_s); C built with "
                 f"{' '.join(C.SAN_FLAGS_M2)}; LeakSanitizer is not supported on this platform.")
    wall = time.time() - t0 - capped["wait"]
    C.write_verdict(outdir, method, vid, outcome, activated, activation_detail, evidence_kind, evidence,
                    detections, population, wall, peak_mb, [], " ".join(notes))
    C.write_json(outdir / "totals.json", {"sets": run["sets"], "by_result": by_result,
                                          "go_hit": run["go_hit"]})
    _cleanup(work)
    print(f"M2 {vid}: {outcome} detections={detections}/{population} activated={activated} wall={wall:.1f}s")
    return 0


def _cleanup(work, all_files=False):
    """Keep the JSON files (plan, overlays, progress, run_result); drop objects,
    binaries, fixtures and traces."""
    del all_files
    if not work.exists():
        return
    for path in work.iterdir():
        if path.is_dir():
            shutil.rmtree(path)
        elif path.suffix != ".json":
            path.unlink()


def main(argv):
    if len(argv) == 3 and argv[1] == "--inner":
        try:
            return inner(argv[2])
        except C.EvaluationError as exc:
            print(f"inner: {exc}", file=sys.stderr)
            return 3
    if len(argv) != 3 or argv[1] != "M2":
        print("usage: m2.py M2 <variant id>", file=sys.stderr)
        return 2
    return main_outer(argv[2])


if __name__ == "__main__":
    sys.exit(main(sys.argv))
