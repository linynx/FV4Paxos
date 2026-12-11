#!/usr/bin/env python3
"""M7/C1: read the logs of verify/inject/spin/C1-pilot/run.sh and write verify/inject/spin/C1-pilot/out/pilot-verdict/verdict.json.

Decision (EXPECTATIONS.md section 4, task text for M7):
  INEXP   a conformance check of the -DFAULT_C1 model against the faulty Go export failed
  DET     an R51 assertion failed or the R52 row D+Q+W failed on the variant (the trail replay on the
          faulty Go is reported; DET is kept even if another run did not finish)
  DNF     no failure found and some required run hit a cap
  NOT-ACT all hold and the C1 activation condition never occurs in the model runs
  MISS    all hold
  ERROR   a required log is missing
The BASE runs of this copy (base_*) must be clean; the result is reported in notes.
"""
import glob
import json
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", "..", ".."))
OUT = os.path.join(HERE, "out")
RES = os.path.join(HERE, "out", "pilot-verdict")


def read(p):
    try:
        return open(p, errors="replace").read()
    except OSError:
        return None


def run(name):
    log = read(os.path.join(OUT, name + ".log"))
    if log is None:
        return None
    m = re.search(r"errors: (\d+)", log)
    w = re.search(r"run_capped: finished wall=([\d.]+)s peak_rss=([\d.]+)GB", log)
    st = re.search(r"^\s*([\d.e+]+) states, stored", log, re.M)
    return dict(name=name, errors=int(m.group(1)) if m else None, finished=w is not None,
                wall=float(w.group(1)) if w else None, peak_mb=float(w.group(2)) * 1024 if w else None,
                stored=st.group(1) if st else "?", truncated="max search depth too small" in log)


def matrix(prefix):
    md = read(os.path.join(OUT, f"{prefix}_matrix_r2.md"))
    rows = {}
    if md is None:
        return rows
    for line in md.splitlines():
        c = [x.strip() for x in line.strip().strip("|").split("|")]
        if len(c) < 9 or c[4].strip("*") not in ("holds", "FAILS", "DID NOT FINISH"):
            continue
        tag = "".join(l for l, v in zip("DTQW", c[:4]) if v == "yes") or "none"
        rows[tag] = dict(verdict=c[4].strip("*"), run=c[5], counts=c[6], why=c[7], exh=c[8])
    return rows


def main():
    os.makedirs(RES, exist_ok=True)
    notes = []
    dnf = []
    runs_all = []

    # ---- conformance
    conf = {}
    for s in ["S0", "S1C", "S3", "S3R", "S2A"]:
        t = read(os.path.join(OUT, f"c1_conf_{s}.conf.txt"))
        conf[s] = None if t is None else ("RESULT: ALL CHECKS PASSED" in t)
    sens = {}
    for k in ["sensitivity_BASEmodel_vs_C1go_S0", "sensitivity_C1model_vs_BASEgo_S0"]:
        t = read(os.path.join(OUT, k + ".conf.txt"))
        sens[k] = None if t is None else ("identical to the Go export (states, events, successor sets, ordered outboxes): True" in t)
    act = read(os.path.join(OUT, "c1_conf_activation.txt")) or ""
    act_counts = {os.path.basename(os.path.dirname(m.group(1))): int(m.group(2))
                  for m in re.finditer(r"^(\S+): events printed \d+; C1 activation events (\d+)", act, re.M)}
    for s in ["S0", "S1C", "S3", "S3R", "S2A"]:
        r = run(f"c1_conf_{s}")
        if r:
            runs_all.append(r)

    # ---- R51
    r51 = {}
    for s in ["S0", "S1C", "S2A", "S3R", "S1B", "S2C"]:
        r = run(f"c1_r51_{s}")
        r51[s] = r
        if r:
            runs_all.append(r)
            if not r["finished"]:
                dnf.append(r["name"])
    # ---- R52
    rows = matrix("c1_r52")
    for tag, row in rows.items():
        for n in glob.glob(os.path.join(OUT, f"c1_r52_r2_{tag}*.log")):
            r = run(os.path.basename(n)[:-4])
            if r:
                runs_all.append(r)
                if not r["finished"]:
                    dnf.append(r["name"])
    # ---- BASE
    base51 = {s: run(f"base_r51_{s}") for s in ["S0", "S1C", "S2A", "S3R", "S1B", "S2C"]}
    brows = matrix("base_r52")
    base_clean = all(r and r["finished"] and r["errors"] == 0 for r in base51.values()) and \
        brows.get("DQW", {}).get("verdict") == "holds"

    outcome, evidence, kind, detections, population, activated, act_detail = None, "", "none", 0, 0, None, ""
    required51 = [s for s in ["S0", "S1C", "S2A", "S3R"]] + ([s for s in ["S1B", "S2C"] if r51.get(s)])
    population = len(required51) + (1 if "DQW" in rows else 0)

    if any(v is None for v in conf.values()) or "DQW" not in rows or any(r51.get(s) is None for s in ["S0", "S1C", "S2A", "S3R"]):
        outcome = "ERROR"
        notes.append("required log missing: conformance %s, r52 rows %s, r51 %s" % (conf, list(rows), {k: bool(v) for k, v in r51.items()}))
    elif not all(conf.values()):
        outcome = "INEXP"
        evidence = "conformance of the -DFAULT_C1 model with the faulty Go failed on " + ",".join(k for k, v in conf.items() if not v)
    else:
        failing51 = [s for s in required51 if r51[s]["finished"] and (r51[s]["errors"] or 0) > 0]
        dqw = rows["DQW"]
        detections = len(failing51) + (1 if dqw["verdict"] == "FAILS" else 0)
        if detections:
            outcome = "DET"
            kind = "counterexample"
            if dqw["verdict"] == "FAILS":
                trail = dqw["run"]
                tr = read(os.path.join(OUT, trail + ".trace.txt")) or ""
                g1 = read(os.path.join(OUT, trail + ".go_C1.txt")) or ""
                g0 = read(os.path.join(OUT, trail + ".go_BASE.txt")) or ""
                ta = read(os.path.join(OUT, trail + ".activation.txt")) or ""
                rep1 = re.search(r"^RESULT: (.*)$", g1, re.M)
                rep0 = re.search(r"^RESULT: (.*)$", g0, re.M)
                diff0 = re.search(r"steps whose Go successor state differs from the model: (\d+)", g0)
                evidence = (f"R52 row D+Q+W (-DLIVE -DRETRIES=2 -DONLYQUIET -DPREM_A3 -DFAULT_C1, pan -a -f), "
                            f"property <> (agreed[s1] != nil && agreed[s2] != nil) FAILS, deciding run {trail}: "
                            f"{dqw['why']}. Weaker goal <> (done || retries exhausted): {dqw['exh']}. "
                            f"Replay on the faulty Go (overlay server.go -> faults/C1/server.go): "
                            f"{rep1.group(1) if rep1 else 'not run'}; "
                            f"Go marker: {'fired' if 'fired during this replay: yes' in g1 else 'not fired'}. "
                            f"Control replay on the unmodified Go: {rep0.group(1) if rep0 else 'not run'}"
                            f"{' (' + diff0.group(1) + ' steps differ)' if diff0 else ''}.")
                m = re.search(r"C1 activation events (\d+)", ta)
                activated = True if (m and int(m.group(1)) > 0) or 'fired during this replay: yes' in g1 else activated
            if failing51:
                evidence += (" " if evidence else "") + "R51 assertion violations on " + ",".join(failing51)
        elif dnf:
            outcome = "DNF"
        else:
            outcome = "MISS"
    if activated is None and act_counts:
        activated = any(v > 0 for v in act_counts.values())
    act_detail = ("C1 activation condition (counted reply leaving success count == 2 of 3, where the original "
                  "advances) in the model dumps of the conformance runs: " +
                  ", ".join(f"{k.replace('c1_conf_', '')}={v}" for k, v in act_counts.items()))
    tr_act = read(os.path.join(OUT, rows.get("DQW", {}).get("run", "x") + ".activation.txt")) if rows.get("DQW") else None
    if tr_act:
        m = re.search(r"C1 activation events (\d+)", tr_act)
        act_detail += f"; in the R52 D+Q+W trail: {m.group(1) if m else '?'} events"
    act_detail += "; Go marker fired in the faulty-Go exports of S0 S1c S3 S3r S2a: " + ", ".join(
        f"{s}={'yes' if os.path.exists(os.path.join(OUT, f'go_{s}_C1.inject_hit')) else 'no'}" for s in ["S0", "S1c", "S3", "S3r", "S2a"])
    if outcome == "NOT-ACT":
        pass
    if outcome == "MISS" and activated is False:
        outcome = "NOT-ACT"

    def fmt51(d):
        return ", ".join(f"{s}: {'DNF' if not r['finished'] else str(r['errors']) + ' errors'} ({r['stored']} states)"
                         for s, r in d.items() if r)
    notes.append("Model edit: -DFAULT_C1 defines MAJ 3 (identical to the existing -DMAJ=3); nothing else changed.")
    notes.append("Conformance (-DFAULT_C1 model vs faulty-Go export; states, edges, depth, terminals, two-successor "
                 "deliveries, local transition relation): " + ", ".join(f"{k}={'pass' if v else 'FAIL'}" for k, v in conf.items()))
    notes.append("Sensitivity (must be False): unmodified model identical to C1 export on S0: "
                 f"{sens['sensitivity_BASEmodel_vs_C1go_S0']}; C1 model identical to BASE export on S0: {sens['sensitivity_C1model_vs_BASEgo_S0']}")
    notes.append("R51 with -DFAULT_C1: " + fmt51(r51))
    notes.append("R52 with -DFAULT_C1: " + "; ".join(f"{t}: {r['verdict']} ({r['run']}, {r['counts']}), weaker goal: {r['exh'] or 'not run (row holds)'}" for t, r in rows.items()))
    notes.append("BASE calibration of this copy: R51 " + fmt51(base51) + "; R52 " +
                 "; ".join(f"{t}: {r['verdict']} ({r['run']}, {r['counts']}){', weaker goal: ' + r['exh'] if r['exh'] else ''}" for t, r in brows.items()) +
                 f"; BASE clean (all R51 hold and D+Q+W holds): {base_clean}")
    fin = [r for r in runs_all if r["finished"]]
    verdict = {
        "method": "M7", "variant": "C1", "outcome": outcome,
        "activated": activated, "activation_detail": act_detail,
        "evidence_kind": kind, "evidence": evidence,
        "detections": detections, "population": population,
        "wall_s": round(sum(r["wall"] for r in fin), 1),
        "peak_mb": round(max((r["peak_mb"] for r in fin), default=0.0), 1) if fin else None,
        "dnf_runs": dnf,
        "notes": " | ".join(notes),
    }
    with open(os.path.join(RES, "verdict.json"), "w") as fh:
        json.dump(verdict, fh, indent=2)
        fh.write("\n")
    print(json.dumps(verdict, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
