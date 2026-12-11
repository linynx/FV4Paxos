#!/usr/bin/env python3
"""M7/B2: read the logs of run.sh and write verify/inject/spin/B2-pilot/out/pilot-verdict/verdict.json (+ evidence copies).

Outcome rules (task of M7, EXPECTATIONS.md section 4):
  INEXP  the model edit does not conform with the faulty Go on S0, S1c, S3 (and S3r, extra)
  DET    one of the R51 runs (S0 S1C S2A S3R, then S1B S2C) or the R52 row D+Q+W fails on -DFAULT_B2
  DNF    nothing failed and some run hit a cap
  NOT-ACT nothing failed and the changed model branch is never executed (activation.py on dumps/trails)
  MISS   all hold
"""
import glob
import json
import os
import re
import shutil
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", "..", ".."))
OUT = os.path.join(HERE, "out")
RES = os.path.join(HERE, "out", "pilot-verdict")
sys.path.insert(0, os.path.join(HERE, "tools"))
import activation  # noqa: E402


def read(name):
    p = os.path.join(OUT, name)
    return open(p, errors="replace").read() if os.path.exists(p) else None


def run_info(name):
    log = read(name + ".log")
    if log is None:
        return None
    m = re.search(r"errors: (\d+)", log)
    w = re.search(r"run_capped: (\S+) wall=([\d.]+)s peak_rss=([\d.]+)GB", log)
    st = re.search(r"^\s*([\d.e+]+) states, stored", log, re.M)
    return dict(name=name, errors=int(m.group(1)) if m else None, finished="run_capped: finished" in log,
                wall=float(w.group(2)) if w else 0.0, peak_gb=float(w.group(3)) if w else None,
                stored=st.group(1) if st else None)


def main():
    os.makedirs(RES, exist_ok=True)
    for p in glob.glob(os.path.join(RES, "*")):      # replace only this pair's earlier results (M7.md is kept)
        if os.path.isfile(p) and os.path.basename(p) != "M7.md":
            os.remove(p)
    notes = []
    # ---------------- conformance
    conf = {}
    for s in ("S0", "S1C", "S3", "S3R"):
        t = read(f"b2_conf_{s}.conf.txt")
        conf[s] = bool(t and "RESULT: ALL CHECKS PASSED" in t)
    sens = [read("sensitivity_BASEmodel_vs_B2go_S1C.conf.txt"), read("sensitivity_B2model_vs_BASEgo_S1C.conf.txt")]
    sens_ok = all(t and "SOME CHECK FAILED" in t for t in sens)
    # ---------------- all pan runs of this method on the variant
    logs = sorted(os.path.basename(p)[:-4] for p in glob.glob(os.path.join(OUT, "b2_*.log")))
    infos = [i for i in (run_info(n) for n in logs) if i]
    dnf = [i["name"] for i in infos if not i["finished"]]
    wall = round(sum(i["wall"] for i in infos), 1)
    peaks = [i["peak_gb"] for i in infos if i["peak_gb"] is not None]
    peak_mb = round(max(peaks) * 1024) if peaks else None
    # ---------------- property runs
    r51 = [f"b2_r51_{s}" for s in ("S0", "S1C", "S2A", "S3R", "S1B", "S2C")]
    main_runs = []
    for n in r51:
        i = run_info(n)
        if i:
            main_runs.append(i)
    mat = read("b2_r52_matrix_r2.md") or ""
    row = [l for l in mat.splitlines() if l.startswith("| yes | - | yes | yes |")]
    r52 = None
    if row:
        cells = [c.strip() for c in row[0].strip("|").split("|")]
        r52 = dict(verdict=cells[4].strip("*"), run=cells[5], info=cells[6], why=cells[7], weak=cells[8])
        main_runs.append(dict(name="b2_r52_r2_DQW", errors=0 if r52["verdict"] == "holds" else (1 if r52["verdict"] == "FAILS" else None),
                              finished=r52["verdict"] != "DID NOT FINISH"))
    failing = [r for r in main_runs if r["errors"]]
    # ---------------- activation
    act_files = [os.path.join(HERE, "build", f"b2_conf_{s}", "dump.txt") for s in ("S0", "S1C", "S3", "S3R")]
    act = {}
    for p in act_files:
        if os.path.exists(p):
            h, loc, first, tot = activation.scan(p)
            act[os.path.basename(os.path.dirname(p))] = (h, len(loc))
    trail_act = {}
    for p in sorted(glob.glob(os.path.join(OUT, "b2_r51_*.replay.txt"))):
        h, loc, first, tot = activation.scan(p)
        trail_act[os.path.basename(p)[:-11]] = (h, tot)
    go_hit = {s: os.path.exists(os.path.join(OUT, f"go_{s}_B2.inject_hit")) for s in ("S0", "S1c", "S3", "S3r")}
    activated_any = any(h for h, _ in act.values()) or any(h for h, _ in trail_act.values())
    act_detail = ("model branch changed by -DFAULT_B2 (Ok ProposeResponse of the current session, fresh sender, N_a > N_a_max) "
                  "counted on the printed transitions of the conformance dumps: "
                  + ", ".join(f"{k} {v[0]} events/{v[1]} distinct" for k, v in act.items())
                  + "; Go marker injectHit fired in the Go exports: " + ", ".join(f"{k} {'yes' if v else 'no'}" for k, v in go_hit.items()))
    if trail_act:
        act_detail += "; in counterexample trails: " + ", ".join(f"{k} {v[0]} of {v[1]} events" for k, v in trail_act.items())
    act_detail += (". The R51/R52 verifier runs themselves are built without printing, and pan's unreached-code report does not "
                   "resolve statements inside a d_step, so activation inside those runs is shown only through the trails.")

    # ---------------- outcome
    evidence, kind = "", "none"
    if not all(conf.values()):
        outcome = "INEXP"
        evidence = "conformance with the faulty Go failed: " + ", ".join(f"{k}={'pass' if v else 'FAIL'}" for k, v in conf.items())
    elif failing:
        outcome = "DET"
        kind = "counterexample"
        f = failing[0]
        if f["name"].startswith("b2_r51_"):
            s = f["name"][len("b2_r51_"):]
            props = []
            for p in range(1, 7):
                i = run_info(f"b2_r51_{s}_p{p}")
                if i and i["errors"]:
                    props.append((p, i["errors"]))
            short = []
            for p, _ in props:
                tr = read(f"b2_r51_{s}_p{p}_shortest.trace.txt") or ""
                m = re.search(r"^events: (\d+)", tr, re.M)
                gb2 = read(f"b2_r51_{s}_p{p}_shortest.go_B2.txt") or ""
                gbase = read(f"b2_r51_{s}_p{p}_shortest.go_BASE.txt") or ""
                short.append((p, m.group(1) if m else "?", gb2.strip().splitlines()[-2:] if gb2 else [], gbase))
            pname = {1: "chosen agreement", 2: "learned agreement", 3: "validity", 4: "decision stability",
                     5: "learning certificate", 6: "broadcast certificate"}
            first_go = read(f"{f['name']}.go_B2.txt") or ""
            evidence = (f"R51 {s} with -DFAULT_B2: pan errors: {f['errors']} (first trail: out/{f['name']}.trace.txt; "
                        f"replay on faulty Go: {[l for l in first_go.splitlines() if l.startswith('RESULT')][:1]}). "
                        "Violations per property (-c0): " + ", ".join(f"{p} {pname[p]} {e}" for p, e in props) + ". ")
            for p, n, gl, gbase in short:
                evidence += (f"Shortest counterexample for property {p} ({pname[p]}): {n} events; replay on faulty Go: "
                             + " ".join(l for l in gl if l.startswith("RESULT")) + "; ")
                trtxt = read(f"b2_r51_{s}_p{p}_shortest.trace.txt") or ""
                evidence_tr = trtxt
            # the readable shortest trace of property 1 (or the first violated property) goes into the evidence
            pick = 1 if any(p == 1 for p, _ in props) else (props[0][0] if props else None)
            if pick:
                tr = read(f"b2_r51_{s}_p{pick}_shortest.trace.txt") or ""
                steps = [l.strip() for l in tr.splitlines() if re.match(r"^\s*\d+\. ", l)]
                evidence += f"Property {pick} trace: " + " | ".join(steps)
        else:
            evidence = f"R52 D+Q+W fails: {r52}"
    elif dnf:
        outcome = "DNF"
    elif not activated_any:
        outcome = "NOT-ACT"
    else:
        outcome = "MISS"

    v = {
        "method": "M7", "variant": "B2", "outcome": outcome,
        "activated": True if activated_any else (False if outcome != "DNF" else None),
        "activation_detail": act_detail,
        "evidence_kind": kind, "evidence": evidence,
        "detections": len(failing), "population": len(main_runs),
        "wall_s": wall, "peak_mb": peak_mb, "dnf_runs": dnf,
        "notes": "",
    }
    notes.append("conformance with the faulty Go (states, edges, depth, terminals, two-successor deliveries, local transition "
                 "relation): " + ", ".join(f"{k} {'match' if c else 'MISMATCH'}" for k, c in conf.items())
                 + f"; sensitivity (unmodified model vs B2 export and B2 model vs BASE export on S1c both fail): {sens_ok}")
    notes.append("property runs (detections/population): " + "; ".join(
        f"{r['name']} {'errors=' + str(r['errors']) if r['errors'] is not None else 'did not finish'}" for r in main_runs))
    if r52:
        notes.append(f"R52 D+Q+W RETRIES=2 with -DFAULT_B2: {r52['verdict']} (deciding run {r52['run']}, {r52['info']})")
    base = []
    for s in ("S0", "S1C", "S2A", "S3R", "S1B", "S2C"):
        i = run_info(f"base_r51_{s}")
        if i:
            base.append(f"{s} errors={i['errors']}")
    bm = read("base_r52_matrix_r2.md") or ""
    brow = [l for l in bm.splitlines() if l.startswith("| yes | - | yes | yes |")]
    if base or brow:
        notes.append("BASE calibration with this copy (no -DFAULT_B2): R51 " + ", ".join(base)
                     + ("; R52 D+Q+W " + brow[0].split("|")[5].strip() if brow else ""))
    notes.append("pre-registered trigger S2b is not a scenario of the SPIN model (not run); the counterexample comes from S2c, "
                 "which contains the S2b situation (s2 starts after s1's value is accepted by two acceptors)")
    notes.append("wall_s / peak_mb: sum of wrapper wall times / max wrapper peak RSS over all pan runs of this variant (b2_*), "
                 "queueing behind other heavy runs not included; Go exports and builds run directly (each < 150 MB)")
    v["notes"] = ". ".join(notes)
    with open(os.path.join(RES, "verdict.json"), "w") as fh:
        json.dump(v, fh, indent=1)
        fh.write("\n")
    # evidence copies
    keep = []
    for pat in ("b2_conf_*.conf.txt", "b2_conf_activation.txt", "sensitivity_*.txt", "b2_r51_*.log", "b2_r51_*.trace.txt",
                "b2_r51_*.go_B2.txt", "b2_r51_*.go_BASE.txt", "b2_r51_*.fixture.txt", "b2_r51_*.trail", "b2_r52*.md",
                "b2_r52*.log", "b2_r52*.trace.txt", "base_r51_*.log", "base_r52*.md", "go_*_B2.search.log", "go_build.log",
                "run_stdout.txt", "env_*.txt"):
        for p in glob.glob(os.path.join(OUT, pat)):
            shutil.copy(p, os.path.join(RES, os.path.basename(p)))
            keep.append(os.path.basename(p))
    print(json.dumps(v, indent=1))
    print(f"copied {len(keep)} evidence files to {RES}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
