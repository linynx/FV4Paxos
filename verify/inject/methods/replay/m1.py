#!/usr/bin/env python3
"""Drivers M1 and M1s: replay the 5,123 saved inputs through a C fuzz target.

  python3 verify/inject/methods/replay/m1.py M1  <ID>
  python3 verify/inject/methods/replay/m1.py M1s <ID>

M1  = fuzzing/fuzz.c (unchanged) + fuzzing/schedule.c + the variant's paxos.c
      and hash.c, ASan + UBSan, driven by replay_main.c.
M1s = the same with replay/snapshot_target.c as the fuzz target (snapshot API).

The build runs directly (light). The replay itself runs through
verify/tools/run_capped.py (8 GB, 600 s) as the inner command
    m1.py --inner <results dir>
which replays all inputs in one process and, after a crash, continues with the
next input in a fresh process. Results: verify/inject/results/<M>/<ID>/.
"""
import csv
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import common as C  # noqa: E402

KEEP_CRASH_REPORTS = 20


# ----------------------------------------------------------------------------
# build

def build(method, meta, work, log):
    source, header_dir, hash_c = C.c_paths(meta)
    fuzzing = C.REPO / "fuzzing"
    flags = C.SAN_FLAGS_M1 + ["-DINJECT_TRACE", "-I", str(header_dir), "-I", str(fuzzing)]
    api = ["-DSNAPSHOT_API_C0"] if meta["c_header_dir"] == "c0" else []
    objects = {
        "paxos": (source, []),
        "hash": (hash_c, []),
        "schedule": (fuzzing / "schedule.c", []),
        "replay_main": (C.HERE / "replay_main.c", []),
    }
    if method == "M1":
        objects["target"] = (fuzzing / "fuzz.c", [])
        # Twin of fuzz.c with step tracking, used only to describe the first crash.
        objects["diag_target"] = (C.HERE / "snapshot_target.c", ["-DREPLAY_SNAPSHOTS=0"] + api)
    else:
        objects["target"] = (C.HERE / "snapshot_target.c", api)
    for name, (src, extra) in objects.items():
        C.clang(flags + extra + ["-c", src, "-o", work / f"{name}.o"], log)
    common_objs = [work / f"{n}.o" for n in ("paxos", "hash", "schedule", "replay_main")]
    C.clang(C.SAN_FLAGS_M1 + common_objs + [work / "target.o", "-o", work / "replay"], log)
    if method == "M1":
        C.clang(C.SAN_FLAGS_M1 + common_objs + [work / "diag_target.o", "-o", work / "diag"], log)
    harness = [work / "target.o", work / "schedule.o", work / "replay_main.o"]
    refs = C.undefined_symbols(harness, log)
    return {"snapshot_api_referenced": "_paxos_server_attribute" in refs}


# ----------------------------------------------------------------------------
# inner run (under run_capped)

def parse_log_line(line):
    parts = line.split()
    record = {"tag": parts[0]}
    if len(parts) > 1 and parts[1].lstrip("-").isdigit():
        record["index"] = int(parts[1])
    for part in parts[2:]:
        if "=" in part:
            key, value = part.split("=", 1)
            record[key] = value
    if "reason=" in line:
        record["reason"] = line.split("reason=", 1)[1].strip()
    return record


def inner(outdir):
    outdir = Path(outdir)
    work = outdir / "build"
    plan = json.loads((work / "plan.json").read_text())
    total = plan["inputs"]
    log_path = outdir / "replay.log"
    crash_dir = outdir / "crashes"
    env = dict(os.environ, **C.SANITIZER_ENV_FAST)
    results = {}
    crashes = []
    segments = 0
    offset = 0
    start = 0
    started = time.time()
    while start < total:
        segments += 1
        err_path = work / "segment.stderr"
        with open(err_path, "w") as err:
            proc = subprocess.run([plan["binary"], plan["fixture"], str(start), str(log_path)],
                                  stdout=subprocess.DEVNULL, stderr=err, env=env)
        with open(log_path) as handle:
            handle.seek(offset)
            new = handle.read()
            offset = handle.tell()
        open_index = None
        died = None
        exited = False
        for line in new.splitlines():
            rec = parse_log_line(line)
            if rec["tag"] == "BEGIN":
                open_index = rec["index"]
            elif rec["tag"] == "END":
                results[rec["index"]] = {"status": "ok", "hits": int(rec["hits"]), "step": "",
                                         "snaps": int(rec["snaps"]), "stale": int(rec["stale"])}
                open_index = None
            elif rec["tag"] == "DIED":
                died = rec
            elif rec["tag"] == "EXIT":
                exited = True
        if proc.returncode == 0 and exited:
            break
        if open_index is None:
            if all(i in results for i in range(total)):
                crashes.append({"index": None, "exit": proc.returncode,
                                "kind": f"process exited with status {proc.returncode} after the last input"})
                break
            raise C.EvaluationError(f"replay process exited with {proc.returncode} outside any input "
                                    f"(segment from {start}); stderr in {C.rel(err_path)}")
        stderr_text = err_path.read_text(errors="replace")
        summary = C.sanitizer_summary(stderr_text)
        if summary is None:
            if died is not None and died.get("sanitizer") == "0":
                reason = died.get("reason") or "abort() in the fuzz target"
                summary = f"fuzz target abort ({reason})"
            else:
                summary = f"process died with exit status {proc.returncode}"
        record = {"status": "crash", "kind": summary, "exit": proc.returncode,
                  "hits": int(died["hits"]) if died else 0,
                  "step": died.get("step", "") if died else "",
                  "snaps": int(died["snaps"]) if died else 0,
                  "stale": int(died["stale"]) if died else 0}
        results[open_index] = record
        crashes.append(dict(record, index=open_index))
        if len(crashes) <= KEEP_CRASH_REPORTS:
            crash_dir.mkdir(exist_ok=True)
            shutil.copyfile(err_path, crash_dir / f"input{open_index:04d}.stderr.txt")
        start = open_index + 1
    missing = [i for i in range(total) if i not in results]
    if missing:
        raise C.EvaluationError(f"{len(missing)} inputs have no result, first {missing[0]}")
    C.write_json(work / "run_result.json", {
        "results": {str(k): v for k, v in sorted(results.items())},
        "segments": segments, "seconds": round(time.time() - started, 2),
        "trailing": [c for c in crashes if c["index"] is None],
    })
    return 0


# ----------------------------------------------------------------------------
# outer driver

def progress_from_log(log_path, total):
    """Inputs completed before a cap (from the unbuffered replay log)."""
    done = set()
    if log_path.exists():
        for line in log_path.read_text(errors="replace").splitlines():
            rec = parse_log_line(line)
            if rec["tag"] in ("END", "DIED") and "index" in rec:
                done.add(rec["index"])
    return len(done), (max(done) + 1 if done else 0), total


def _rerun(binary, work, name, hex_line, symbolized):
    single = work / f"{name}.hex"
    single.write_text(hex_line + "\n")
    log = work / f"{name}.log"
    if log.exists():
        log.unlink()
    env = dict(os.environ, **(C.SANITIZER_ENV_SYMBOLIZED if symbolized else C.SANITIZER_ENV_FAST))
    try:
        proc = subprocess.run([str(binary), str(single), "0", str(log)], stdout=subprocess.DEVNULL,
                              stderr=subprocess.PIPE, text=True, env=env, timeout=120)
    except subprocess.TimeoutExpired:
        return None, None, ""
    died = None
    if log.exists():
        for line in log.read_text().splitlines():
            if line.startswith("DIED"):
                died = parse_log_line(line)
    return proc.returncode, died, proc.stderr


def describe_first_crash(method, work, outdir, fixture_lines, index):
    """Rerun the first crashing input alone: the real binary, symbolized, for the
    report; for M1 also the fuzz.c twin (diag) for the step and the failed check.
    Returns (step, reason, report detail, note)."""
    code, died, report = _rerun(work / "replay", work, "first_crash", fixture_lines[index], True)
    (outdir / "first_crash_symbolized.txt").write_text(
        f"# input {index} replayed alone on the {method} binary, symbolized; exit {code}\n" + report)
    detail = C.sanitizer_detail(report)
    note = "" if died is not None else "the symbolized single-input rerun did not die"
    step = (died or {}).get("step", "")
    reason = (died or {}).get("reason", "")
    if method == "M1":
        _, twin, twin_report = _rerun(work / "diag", work, "first_crash_twin", fixture_lines[index], False)
        if twin is None:
            note = (note + "; " if note else "") + "the fuzz.c twin did not die on this input"
        else:
            step, reason = twin.get("step", ""), twin.get("reason", "")
            same = (C.sanitizer_summary(twin_report) or "") == (C.sanitizer_summary(report) or "")
            if not same:
                note = (note + "; " if note else "") + "the fuzz.c twin died differently"
    return step, reason, detail, note


def main_outer(method, vid):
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
    if not C.c_changed(meta) and vid != "BASE":
        C.write_verdict(outdir, method, vid, "N/A", None, "C is unchanged in this variant", "none", "",
                        0, population, time.time() - t0, None, [],
                        f"{method} observes only the C implementation; this variant changes only Go.")
        return 0
    try:
        inputs = C.load_inputs()
        fixture = work / "inputs.hex"
        fixture_lines = [item["hex"] for item in inputs]
        fixture.write_text("\n".join(fixture_lines) + "\n")
        info = build(method, meta, work, log)
        C.write_json(work / "plan.json", {"binary": str(work / "replay"), "fixture": str(fixture),
                                          "inputs": len(inputs)})
    except C.EvaluationError as exc:
        C.write_verdict(outdir, method, vid, "ERROR", None, "", "none", "", 0, population,
                        time.time() - t0, None, [], f"build or input error: {exc}")
        print(f"{method} {vid}: ERROR {exc}", file=sys.stderr)
        return 2
    build_s = time.time() - t0

    run_log = outdir / "run.log"
    capped = C.run_capped([sys.executable, str(Path(__file__).resolve()), "--inner", str(outdir)], run_log)
    status, capped_wall, peak_mb, word = capped["status"], capped["wall"], capped["peak_mb"], capped["word"]
    result_path = work / "run_result.json"
    if status in (124, 137) or word in ("TIME-LIMIT", "MEMORY-LIMIT"):
        done, reached, total = progress_from_log(outdir / "replay.log", population)
        cap = f"time limit {C.CAP_TIME_S} s" if status == 124 else f"memory cap {C.CAP_MEM_GB} GB"
        C.write_verdict(outdir, method, vid, "DNF", None, "not determined (run did not finish)", "none", "",
                        0, population, time.time() - t0 - capped["wait"], peak_mb, [f"{method}:{vid}:replay"],
                        f"run_capped stopped the replay at the {cap}; {done} of {total} inputs had "
                        f"completed (highest index reached {reached - 1}). Queued {capped['wait']:.1f} s "
                        "for the run_capped lock (not in wall_s).")
        _cleanup(work)
        return 0
    if status != 0 or not result_path.exists():
        tail = run_log.read_text(errors="replace")[-600:]
        C.write_verdict(outdir, method, vid, "ERROR", None, "", "none", "", 0, population,
                        time.time() - t0 - capped["wait"], peak_mb, [],
                        f"inner replay failed with status {status}; tail of run.log: {tail}")
        print(f"{method} {vid}: ERROR inner replay status {status}", file=sys.stderr)
        return 2

    run = json.loads(result_path.read_text())
    results = {int(k): v for k, v in run["results"].items()}
    crash_idx = [i for i in sorted(results) if results[i]["status"] == "crash"]
    hit_idx = [i for i in sorted(results) if results[i]["hits"] > 0]
    stale_idx = [i for i in sorted(results) if results[i]["stale"] > 0]
    snaps_total = sum(r["snaps"] for r in results.values())

    with open(outdir / "per_input.csv", "w", newline="") as handle:
        writer = csv.writer(handle)
        writer.writerow(["index", "set", "line", "status", "kind", "hits", "step", "snapshots", "stale"])
        for item in inputs:
            r = results[item["index"]]
            writer.writerow([item["index"], item["set"], item["line"], r["status"], r.get("kind", ""),
                             r["hits"], r.get("step", ""), r["snaps"], r["stale"]])

    # Kinds of crash, counted.
    kinds = {}
    for i in crash_idx:
        kinds[results[i]["kind"]] = kinds.get(results[i]["kind"], 0) + 1
    by_set = {s["name"]: sum(1 for i in crash_idx if inputs[i]["set"] == s["name"]) for s in C.INPUT_SETS}

    evidence = ""
    evidence_kind = "none"
    if crash_idx:
        first = crash_idx[0]
        r = results[first]
        step, reason, detail, rerun_note = describe_first_crash(method, work, outdir, fixture_lines, first)
        is_sanitizer = not r["kind"].startswith(("fuzz target abort", "process died"))
        evidence_kind = "sanitizer" if is_sanitizer else "counterexample"
        evidence = (f"input {C.input_name(inputs[first])} (global index {first}), "
                    f"{'step ' + str(step) if step not in ('', '-1', None) else 'step unknown'}: {r['kind']}")
        if not is_sanitizer and reason:
            evidence += f"; failed check: {reason}"
        if detail:
            evidence += f"; symbolized rerun: {detail}"
        if rerun_note:
            evidence += f"; {rerun_note}"

    # Activation.
    if meta.get("c_marker"):
        activated = bool(hit_idx)
        activation_detail = (f"C marker (INJECT_HIT, built with -DINJECT_TRACE) fired on {len(hit_idx)} of "
                             f"{population} inputs" + (f"; first {C.input_name(inputs[hit_idx[0]])}"
                                                       if hit_idx else ""))
    elif C.snapshot_activation(meta):
        if method == "M1":
            activated = False if not info["snapshot_api_referenced"] else None
            activation_detail = ("no marker; activation is the snapshot-lifetime condition. The M1 harness "
                                 "objects (fuzz.o, schedule.o, replay_main.o) do not reference "
                                 "paxos_server_attribute (nm -u), so no snapshot is ever taken and the "
                                 "condition cannot occur")
        else:
            activated = bool(stale_idx)
            activation_detail = (f"no marker; harness probe of the snapshot-lifetime condition (a snapshot "
                                 f"borrowing its node's live reply bitmap, which the step then released) held "
                                 f"on {len(stale_idx)} of {population} inputs, before the snapshot was read")
    elif meta.get("go_marker"):
        activated = None
        activation_detail = "only a Go marker exists; M1 does not run Go"
    else:
        activated = None
        activation_detail = "no activation marker in this variant"

    detections = len(crash_idx)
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

    notes = [f"Target {'fuzzing/fuzz.c' if method == 'M1' else 'replay/snapshot_target.c'}; variant "
             f"{C.rel(C.c_paths(meta)[0])} compiled against {meta['c_header_dir']}/paxos.h; {population} "
             f"inputs (retained 1,027 + random 4,096) replayed in {run['segments']} process(es)."]
    if crash_idx:
        notes.append("Crashing inputs by set: " + ", ".join(f"{k} {v}" for k, v in by_set.items())
                     + "; by kind: " + "; ".join(f"{k} x{v}" for k, v in sorted(kinds.items(), key=lambda x: -x[1])[:8])
                     + (f"; {len(kinds) - 8} more kinds in per_input.csv" if len(kinds) > 8 else "") + ".")
    if method == "M1s":
        notes.append(f"Snapshots taken: {snaps_total} (one per node before each step, read after it, then freed"
                     + ("; C0 API: returned by value, no free function)." if meta['c_header_dir'] == 'c0' else ")."))
    if meta.get("c_marker"):
        notes.append(f"Inputs on which the marker fired and that crashed: "
                     f"{len(set(hit_idx) & set(crash_idx))}.")
    if run.get("trailing"):
        notes.append("Anomaly: " + run["trailing"][0]["kind"] + ".")
    notes.append(f"Build {build_s:.1f} s; capped replay wall {capped_wall} s (run_capped, 8 GB / 600 s); "
                 f"queued {capped['wait']:.1f} s for the run_capped lock (not in wall_s). LeakSanitizer is not "
                 "supported on this platform, so leaks are not observed.")
    if meta.get("group") == "control" and detections:
        notes.append("Control variant flagged: a scorer should classify this as FP.")
    wall = time.time() - t0 - capped["wait"]
    C.write_verdict(outdir, method, vid, outcome, activated, activation_detail, evidence_kind, evidence,
                    detections, population, wall, peak_mb, [], " ".join(notes))
    _cleanup(work)
    print(f"{method} {vid}: {outcome} detections={detections}/{population} activated={activated} "
          f"wall={wall:.1f}s")
    return 0


def _cleanup(work):
    """Keep logs, drop objects, binaries and the copied fixture."""
    for path in work.iterdir():
        if path.suffix in (".o", ".hex", ".log") or path.name in ("replay", "diag", "segment.stderr"):
            path.unlink()
        elif path.is_dir() and path.name.endswith(".dSYM"):
            shutil.rmtree(path)


def main(argv):
    if len(argv) == 3 and argv[1] == "--inner":
        try:
            return inner(argv[2])
        except C.EvaluationError as exc:
            print(f"inner: {exc}", file=sys.stderr)
            return 3
    if len(argv) != 3 or argv[1] not in ("M1", "M1s"):
        print("usage: m1.py M1|M1s <variant id>", file=sys.stderr)
        return 2
    return main_outer(argv[1], argv[2])


if __name__ == "__main__":
    sys.exit(main(sys.argv))
