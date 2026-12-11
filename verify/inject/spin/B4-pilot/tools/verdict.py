#!/usr/bin/env python3
"""M7 / B4: build verify/inject/spin/B4-pilot/out/pilot-verdict/verdict.json from the logs in verify/inject/spin/B4-pilot/out/.

Reads logs only (no run).  Outcome rules (verify/inject/EXPECTATIONS.md section 4, task of M7):
  INEXP  conformance with the faulty Go code fails (S0, S1c, S3, S3r)
  DNF    a decisive run hit a cap and nothing failed
  DET    an R51 assertion fails or the R52 row D+Q+W fails on the variant; the first trail must
         replay on the faulty Go code (L1); otherwise the outcome is reported with a note
  NOT-ACT no run failed and the activation probe found no activating transition
  MISS-ACT / MISS  no run failed although the probe shows activation
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "out")
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", "..", ".."))
RES = os.path.join(HERE, "out", "pilot-verdict")


def read(name):
    p = os.path.join(OUT, name)
    return open(p, errors="replace").read() if os.path.exists(p) else None


def grab(pat, text, default=None):
    m = re.search(pat, text or "", re.M)
    return m.group(1) if m else default


def pan(name):
    t = read(name + ".log")
    if t is None:
        return None
    return dict(
        name=name,
        errors=int(grab(r"errors: (\d+)", t, "-1")),
        finished="run_capped: finished" in t,
        capped=bool(re.search(r"run_capped: (MEMORY-LIMIT|TIME-LIMIT|CANCELLED)", t)),
        truncated="max search depth too small" in t,
        stored=grab(r"^\s*([\d.e+]+) states, stored", t, "?"),
        trans=grab(r"^\s*([\d.e+]+) transitions \(", t, "?"),
        depth=grab(r"depth reached (\d+)", t, "?"),
        wall=float(grab(r"run_capped: \S+ wall=([\d.]+)s", t, "0")),
        peak=float(grab(r"peak_rss=([\d.]+)GB", t, "0")) * 1024,
        assertion=grab(r"^pan:\d+: (assertion violated .*)$", t, ""),
    )


def main():
    import glob
    walls, peaks = 0.0, 0.0
    dnf = []
    for p in sorted(glob.glob(os.path.join(OUT, "*.log"))):
        t = open(p, errors="replace").read()
        w = grab(r"run_capped: \S+ wall=([\d.]+)s", t)
        if w:
            walls += float(w)
            peaks = max(peaks, float(grab(r"peak_rss=([\d.]+)GB", t, "0")) * 1024)
        if re.search(r"run_capped: (MEMORY-LIMIT|TIME-LIMIT|CANCELLED)", t):
            dnf.append(os.path.basename(p)[:-4])
    for p in glob.glob(os.path.join(OUT, "*_go_search.log")):
        m = grab(r"^\s*(\d+)\s+maximum resident set size", open(p).read())
        if m:
            peaks = max(peaks, int(m) / 1024 / 1024)

    # conformance
    conf = {}
    for s in ("S0", "S1C", "S3", "S3R"):
        t = read(f"c_{s}.conf.txt") or ""
        conf[s] = "ALL CHECKS PASSED" in t
    conf_ok = all(conf.values())

    # activation probe
    probe = {}
    for s in ("S0", "S1C", "S2A", "S3R", "S1B", "S2C", "LIVE_r2_Q"):
        r = pan("probe_" + s)
        probe[s] = r
    act_runs = {s: r["errors"] for s, r in probe.items() if r and r["finished"]}

    # R51
    scen = ("S0", "S1C", "S2A", "S3R", "S1B", "S2C")
    r51 = {s: pan(f"r51_{s}_all") for s in scen}
    r51_fail = [s for s in scen if r51[s] and r51[s]["errors"] > 0]
    r51_pass = [s for s in scen if r51[s] and r51[s]["finished"] and r51[s]["errors"] == 0]
    perprop = {}
    for s in ("S3R", "S1B"):
        for p in range(1, 7):
            r = pan(f"r51_{s}_p{p}")
            if r:
                perprop[f"{s}_p{p}"] = r["errors"]

    # R52
    row = read("r52_r2_DQW.row.txt") or ""
    base_row = read("base_r52_r2_DQW.row.txt") or ""
    r52 = grab(r"^<> \(learned1 && learned2\): (\S+(?: \S+ \S+)?) \(", row, "not run")
    r52_base = grab(r"^<> \(learned1 && learned2\): (\S+(?: \S+ \S+)?) \(", base_row, "not run")

    # Go replays of the trails
    replays = {}
    for n in ("r51_S3R_p6_shortest", "r51_S3R_p5_shortest", "r51_S1B_p6_shortest", "r51_S1B_p5_shortest",
              "r51_S3R_all", "r51_S1B_all"):
        for code in ("B4", "BASE"):
            t = read(f"{n}.{code}.go.txt")
            if t is not None:
                replays[f"{n}.{code}"] = dict(
                    reproduced="RESULT: path reproduced" in t,
                    marker="injectHit(): FIRED" in t,
                    first_diff=grab(r"(first at step \d+)", t, ""),
                )

    population = sum(1 for s in scen if r51[s]) + (1 if row else 0)
    detections = len(r51_fail) + (1 if r52 == "FAILS" else 0)
    first = None
    for s in scen:
        if s in r51_fail:
            first = s
            break

    notes = []
    activated = None
    act_detail = "probe not run"
    if act_runs:
        fired = {s: n for s, n in act_runs.items() if n > 0}
        activated = bool(fired)
        act_detail = ("model activation probe (-DACTPROBE, pan -c0; assertion at the Go marker condition: accept phase "
                      "and AcceptResponse.SessionId != proposer SessionId), activating transitions per run: "
                      + ", ".join(f"{s}={n}" for s, n in act_runs.items()))
    gomark = [k for k, v in replays.items() if k.endswith(".B4") and v["marker"]]
    if gomark:
        act_detail += "; Go marker injectHit() fired in the Go replays of " + ", ".join(k[:-3] for k in gomark)
        activated = True
    s3r_go = read("S3r_go_search.log") or ""
    if "GO_MARKER S3r FIRED" in s3r_go:
        act_detail += "; Go marker fired in the faulty-Go S3r export search"

    evidence, kind = "", "none"
    if not conf_ok:
        outcome = "INEXP"
        evidence = "conformance with the faulty Go failed: " + ", ".join(s for s, ok in conf.items() if not ok)
    elif detections:
        outcome = "DET"
        kind = "counterexample"
        sh = "r51_S3R_p6_shortest" if f"r51_S3R_p6_shortest.B4" in replays else None
        tr = read((sh or f"r51_{first}_all") + ".trace.txt") or ""
        evs = [l.strip() for l in tr.splitlines() if re.match(r"^\s*\d+\. ", l)]
        stale = next((l for l in evs if "AcceptResponse" in l and "counted" in l and "sid=1" in l), "")
        r = r51[first] if first else None
        evidence = (f"R51 -DHIST on {first}: pan '{r['assertion']}' (first error of run r51_{first}_all). "
                    if r else "")
        if sh:
            evidence += (f"Shortest trail ({sh}, {len(evs)} events): " + " | ".join(evs) + ". ")
            rp = replays.get(sh + ".B4")
            rb = replays.get(sh + ".BASE")
            evidence += (f"Replay on faulty Go: {'reproduced at every step' if rp and rp['reproduced'] else 'NOT reproduced'}"
                         f"{', marker fired' if rp and rp['marker'] else ''}; on BASE Go: "
                         f"{'reproduced' if rb and rb['reproduced'] else 'not reproduced (' + (rb['first_diff'] if rb else '?') + ')'}.")
        if stale:
            notes.append("stale reply step: " + stale)
    elif dnf:
        outcome = "DNF"
    elif activated is False:
        outcome = "NOT-ACT"
    elif activated:
        outcome = "MISS-ACT"
    else:
        outcome = "MISS"

    notes.append("conformance (faulty Go exports vs model -DFAULT_B4): " + ", ".join(f"{s}={'match' if ok else 'MISMATCH'}" for s, ok in conf.items()))
    notes.append("R51 (all six assertions): " + ", ".join(
        f"{s}={'FAIL' if s in r51_fail else ('holds' if s in r51_pass else ('DNF' if r51[s] and r51[s]['capped'] else 'not run'))}"
        + (f" ({r51[s]['stored']} states)" if r51[s] else "") for s in scen))
    if perprop:
        notes.append("R51 per-property violating transitions (-c0): " + ", ".join(f"{k}={v}" for k, v in perprop.items()))
    notes.append(f"R52 row D+Q+W, RETRIES=2: B4 {r52}; unmodified model (calibration) {r52_base}")
    notes.append("Go replays: " + ", ".join(f"{k}={'reproduced' if v['reproduced'] else 'not reproduced'}{'+marker' if v['marker'] else ''}" for k, v in replays.items()))

    verdict = dict(method="M7", variant="B4", outcome=outcome, activated=activated, activation_detail=act_detail,
                   evidence_kind=kind, evidence=evidence, detections=detections, population=population,
                   wall_s=round(walls, 1), peak_mb=round(peaks, 1) if peaks else None, dnf_runs=dnf,
                   notes="; ".join(notes))
    os.makedirs(RES, exist_ok=True)
    with open(os.path.join(RES, "verdict.json"), "w") as fh:
        json.dump(verdict, fh, indent=2)
        fh.write("\n")
    print(json.dumps(verdict, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
