#!/usr/bin/env python3
"""M7 (SPIN) for fault-injection variant B1, or the same pipeline on BASE as calibration.

  python3 verify/inject/spin/B1-pilot/tools/m7_b1.py B1      # historical run, writes out/B1_summary.json
  python3 verify/inject/spin/B1-pilot/tools/m7_b1.py BASE    # calibration, writes out/BASE_summary.json only

Strictly sequential.  Every pan run goes through tools/one.sh (spin -o2 -a; cc -DMEMLIM=4096;
python3 verify/tools/run_capped.py --mem-gb 6 --time-s 600).  The Go searches of the small scenarios
go through the same wrapper with --mem-gb 2 --time-s 600 (they need well under 1 GB).

Steps
  0  environment, hashes, frozen directories clean
  1  model identity: without -DFAULT_B1 the preprocessed model equals verify/spin/paxos.pml
  2  Go exports of the variant's Go code (equiv test binary built with an overlay that maps
     server.go to the variant) for S0, S1c, S3, S2a, S3r, with the Go activation marker
     (INJECT_TRACE_FILE); S1a (the pre-registered trigger, outside the model) for the marker only
  3  conformance of the faulty model with those exports (states, edges, local transitions)
  4  R51 safety with history, all six assertions: S0, S1C, S2A, S3R, then S1B, S2C
  5  R52 liveness row D+Q+W, RETRIES=2 (-DLIVE -DRETRIES=2 -DONLYQUIET -DPREM_A3, pan -a -f;
     depth bounds 24, 36, 52 for a short trail, verdict from the unbounded run), weaker goal if it fails
  6  activation of the model fault (-DB1TRAP: assertion where the faulty handler departs from the
     original) on every graph explored in steps 4 and 5, plus the positive control -DB1TRAP_SELFTEST
"""
import json
import os
import re
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))          # verify/inject/spin/B1-pilot
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", "..", ".."))
OUT = os.path.join(HERE, "out")
BUILD = os.path.join(HERE, "build")
CAP = [sys.executable, os.path.join(ROOT, "verify", "tools", "run_capped.py")]
ORIG_PML = os.path.join(ROOT, "verify", "spin", "paxos.pml")
MY_PML = os.path.join(HERE, "paxos.pml")

VARIANT = sys.argv[1] if len(sys.argv) > 1 else "B1"
assert VARIANT in ("B1", "BASE"), "usage: m7_b1.py B1|BASE"
FAULT = "-DFAULT_B1" if VARIANT == "B1" else ""
P = VARIANT + "_"          # prefix of every run name
LOG = []


def say(msg=""):
    print(msg, flush=True)
    LOG.append(msg)


def sh(cmd, **kw):
    return subprocess.run(cmd, cwd=kw.pop("cwd", ROOT), capture_output=True, text=True, **kw)


# ---------------------------------------------------------------- pan runs
def one(name, sflags, cflags, panargs, env_extra=None):
    env = dict(os.environ)
    env.update(env_extra or {})
    subprocess.run(["sh", os.path.join(HERE, "tools", "one.sh"), name, sflags, cflags] + panargs,
                   check=True, stdout=subprocess.DEVNULL, env=env)
    log = open(os.path.join(OUT, name + ".log"), errors="replace").read()
    m = re.search(r"errors: (\d+)", log)
    fin = re.search(r"run_capped: finished wall=([\d.]+)s peak_rss=([\d.]+)GB", log)
    stored = re.search(r"^\s*([\d.e+]+) states, stored", log, re.M)
    trans = re.search(r"^\s*([\d.e+]+) transitions \(", log, re.M)
    depth = re.search(r"depth reached (\d+)", log)
    asserts = re.findall(r"pan:\d+: (assertion violated [^\n]*)", log)
    res = dict(name=name, sflags=sflags, cflags=cflags, panargs=" ".join(panargs),
                errors=int(m.group(1)) if m else None, finished=bool(fin) and m is not None,
                wall_s=float(fin.group(1)) if fin else None, peak_gb=float(fin.group(2)) if fin else None,
                truncated="max search depth too small" in log,
                stored=stored.group(1) if stored else None, trans=trans.group(1) if trans else None,
                depth=depth.group(1) if depth else None, assertion=asserts[0] if asserts else "",
                capped=bool(re.search(r"run_capped: (MEMORY-LIMIT|TIME-LIMIT|CANCELLED)", log))
                or "out of memory" in log or "reached -DMEMLIM" in log)
    if res["capped"]:
        res["finished"] = False
    return res


def stutter_only(name):
    """as verify/spin/tools/live_matrix.py: the cycle of the trail contains only never-claim steps"""
    steps = [l.split(":") for l in open(os.path.join(BUILD, name, "paxos.pml.trail")).read().split()]
    seen = False
    for st in steps:
        if st[0] == "-1":
            seen = True
        elif seen and st[1] != "0":
            return False
    return True


def live(name, sflags):
    """as verify/spin/tools/live_matrix.py verify(): depth bounds 24, 36, 52, then unbounded"""
    first = None
    runs = []
    for d in ["24", "36", "52", "100000"]:
        n = name if d == "100000" else f"{name}_m{d}"
        r = one(n, sflags, "", ["-a", "-f", "-m" + d], {"REUSE_FROM": first} if first else None)
        runs.append(r)
        first = first or n
        if not r["finished"]:
            return "DNF", r, runs
        if r["errors"] > 0:
            if stutter_only(n):
                continue
            return "FAILS", r, runs
        if not r["truncated"]:
            return "holds", r, runs
    return "DNF", r, runs


def replay(name, sflags):
    subprocess.run(["sh", os.path.join(HERE, "tools", "replay.sh"), name, sflags], stdout=subprocess.DEVNULL)
    p = os.path.join(OUT, name + ".trace.txt")
    return open(p).read() if os.path.exists(p) else ""


# ---------------------------------------------------------------- Go side
def go_build():
    b = os.path.join(BUILD, "go")
    os.makedirs(b, exist_ok=True)
    rep = {
        f"{ROOT}/go_original/pkg/paxos/zz_equiv_s0_test.go": f"{ROOT}/verify/equiv/equiv_s0_test.go",
        f"{ROOT}/go_original/pkg/paxos/zz_equiv_scen_test.go": f"{ROOT}/verify/equiv/equiv_scen_test.go",
    }
    if VARIANT != "BASE":
        rep[f"{ROOT}/go_original/pkg/paxos/server.go"] = f"{ROOT}/verify/inject/faults/{VARIANT}/server.go"
    ov = os.path.join(b, f"overlay_{VARIANT}.json")
    json.dump({"Replace": rep}, open(ov, "w"), indent=1)
    exe = os.path.join(b, f"equiv_{VARIANT}.test")
    r = sh(["go", "test", "-c", "-overlay", ov, "-o", exe, "./pkg/paxos"], cwd=os.path.join(ROOT, "go_original"))
    open(os.path.join(OUT, f"{P}go_build.log"), "w").write(r.stdout + r.stderr)
    if r.returncode != 0:
        say(f"Go build FAILED: {r.stderr[:400]}")
        sys.exit(2)
    say(f"Go test binary: {os.path.relpath(exe, ROOT)} (overlay {os.path.relpath(ov, ROOT)})")
    return exe


def go_export(exe, scen):
    o = os.path.join(OUT, f"{P}go_{scen}.txt")
    mk = os.path.join(OUT, f"{P}go_{scen}.marker")
    if os.path.exists(mk):
        os.remove(mk)
    log = os.path.join(OUT, f"{P}go_{scen}_search.log")
    env = dict(os.environ, INJECT_TRACE_FILE=mk, EQUIV_SCENARIO=scen, EQUIV_MODE="full", EQUIV_OUT=o)
    with open(log, "w") as fh:
        rc = subprocess.run(CAP + ["--mem-gb", "2", "--time-s", "600", "--", exe, "-test.run", "^TestEquivScenario$",
                                   "-test.count=1", "-test.timeout=20m"], cwd=ROOT, env=env, stdout=fh,
                            stderr=subprocess.STDOUT).returncode
    text = open(log).read()
    m = re.search(r"^EQUIV_SCN .*$", text, re.M)
    line = m.group(0) if m else ""
    f = dict(re.findall(r"(\w+)=(\S+)", line))
    fin = re.search(r"run_capped: finished wall=([\d.]+)s peak_rss=([\d.]+)GB", text)
    base = os.path.join(ROOT, "verify", "equiv", "out", "scen", f"{scen}_go.txt")
    same = None
    if os.path.exists(base) and os.path.exists(o):
        same = open(base, "rb").read() == open(o, "rb").read()
    res = dict(scen=scen, rc=rc, finished=f.get("finished") == "true", states=int(f.get("states", -1)),
               edges=int(f.get("edges", -1)), local=int(f.get("distinct_local", -1)),
               marker=os.path.exists(mk), same_as_base_export=same, line=line,
               peak_gb=float(fin.group(2)) if fin else None, wall_s=float(fin.group(1)) if fin else None)
    say(f"Go {VARIANT} {scen}: states={res['states']} edges={res['edges']} local={res['local']} finished={res['finished']} "
        f"Go marker {'FIRED' if res['marker'] else 'silent'}; export byte-identical to verify/equiv BASE export: {same}")
    return res


# ---------------------------------------------------------------- main
def main():
    os.makedirs(OUT, exist_ok=True)
    os.makedirs(BUILD, exist_ok=True)
    t0 = time.time()
    summary = dict(variant=VARIANT, started=time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()))

    # 0 environment
    env_lines = [sh(["spin", "-V"]).stdout.strip(), sh(["cc", "--version"]).stdout.splitlines()[0],
                 sh(["go", "version"]).stdout.strip(), sh(["python3", "--version"]).stdout.strip(),
                 "git HEAD " + sh(["git", "rev-parse", "HEAD"]).stdout.strip(),
                 "frozen dirs porcelain: [" + sh(["git", "status", "--porcelain", "--", "go_original", "c0", "c1",
                                                   "fuzzing", "tests", "results"]).stdout.strip() + "]"]
    files = ["go_original/pkg/paxos/server.go", "verify/spin/paxos.pml", os.path.relpath(MY_PML, ROOT)]
    if VARIANT != "BASE":
        files += [f"verify/inject/faults/{VARIANT}/server.go", f"verify/inject/faults/{VARIANT}/go.diff"]
    env_lines += [sh(["shasum", "-a", "256", f]).stdout.strip() for f in files]
    open(os.path.join(OUT, f"{P}env.txt"), "w").write("\n".join(env_lines) + "\n")
    summary["env"] = env_lines
    say("== 0 environment\n" + "\n".join(env_lines))

    # 1 model identity without the fault flag
    say("\n== 1 model identity: preprocessed text without -DFAULT_B1 equals verify/spin/paxos.pml")
    ident = {}
    for fl in ["-DS0", "-DS1C", "-DS3", "-DS2A", "-DS3R", "-DS1B", "-DS2C", "-DS0 -DHIST", "-DS1B -DHIST",
               "-DS2C -DHIST", "-DS0 -DDUMP", "-DLIVE -DDUMP -DRETRIES=2 -DONLYQUIET -DPREM_A3"]:
        a = sh(["clang", "-E", "-P", "-x", "c"] + fl.split() + [ORIG_PML]).stdout
        b = sh(["clang", "-E", "-P", "-x", "c"] + fl.split() + [MY_PML]).stdout
        strip = lambda t: "\n".join(l for l in t.splitlines() if l.strip())
        ident[fl] = strip(a) == strip(b)
    say("identical for every flag set: " + str(all(ident.values())) + "  " + json.dumps(ident))
    summary["model_identity_without_fault"] = ident
    d = subprocess.run(["diff", "-u", ORIG_PML, MY_PML], capture_output=True, text=True).stdout
    open(os.path.join(HERE, "model.diff"), "w").write(d.replace(ROOT + "/", ""))

    # 2 Go exports
    say(f"\n== 2 Go exports of the {VARIANT} Go code")
    exe = go_build()
    gos = {}
    for scen in ["S0", "S1c", "S3", "S2a", "S3r", "S1a"]:
        gos[scen] = go_export(exe, scen)
    summary["go"] = gos

    # 3 conformance
    say(f"\n== 3 conformance of the model ({FAULT or 'no fault flag'}) with the {VARIANT} Go exports")
    conf = {}
    for scen, flag, iv1 in [("S0", "-DS0", "-"), ("S1c", "-DS1C", "-"), ("S3", "-DS3", "-")]:
        name = f"{P}conf_{scen}_dump"
        r = one(name, f"{flag} {FAULT} -DDUMP".strip(), "-DSAFETY -DPRINTF", ["-m10000"], {"DUMP": "1"})
        g = gos[scen]
        args = [sys.executable, os.path.join(HERE, "tools", "conformance.py"), os.path.join(BUILD, name, "dump.txt"),
                "--go", os.path.join(OUT, f"{P}go_{scen}.txt"), "--iv1", iv1,
                "--expect-states", str(g["states"]), "--expect-edges", str(g["edges"]),
                "--expect-local", str(g["local"]), "--list-terminals"]
        if scen == "S1c":
            args += ["--root-equals-terminal-of", os.path.join(BUILD, f"{P}conf_S0_dump", "dump.txt")]
        c = sh(args)
        open(os.path.join(OUT, f"{name}.conf.txt"), "w").write(c.stdout + c.stderr)
        ok = c.returncode == 0 and "ALL CHECKS PASSED" in c.stdout
        conf[scen] = dict(ok=ok, pan_stored=r["stored"], pan_trans=r["trans"], go_states=g["states"],
                          go_edges=g["edges"], go_local=g["local"],
                          lines=[l for l in c.stdout.splitlines() if "MATCH" in l or "identical" in l or "only in" in l])
        say(f"{scen}: pan stored {r['stored']} / transitions {r['trans']}; " + "; ".join(conf[scen]["lines"]) + f" -> {'PASS' if ok else 'FAIL'}")
    for scen, flag, iv1 in [("S2a", "-DS2A", "v2"), ("S3r", "-DS3R", "-")]:
        name = f"{P}conf_{scen}_local"
        g = gos[scen]
        stream = f"--go {os.path.relpath(os.path.join(OUT, f'{P}go_{scen}.txt'), ROOT)} --iv1 {iv1} --expect-edges {g['edges']} --expect-local {g['local']}"
        r = one(name, f"{flag} {FAULT}".strip(), "-DSAFETY -DPRINTF", ["-m10000"], {"STREAM": stream})
        txt = open(os.path.join(OUT, f"{name}.conf.txt")).read()
        ok = "ALL CHECKS PASSED" in txt
        conf[scen] = dict(ok=ok, pan_stored=r["stored"], pan_trans=r["trans"], go_states=g["states"],
                          go_edges=g["edges"], go_local=g["local"],
                          lines=[l for l in txt.splitlines() if "MATCH" in l or "identical" in l or "only in" in l])
        say(f"{scen}: pan stored {r['stored']} / transitions {r['trans']}; " + "; ".join(conf[scen]["lines"]) + f" -> {'PASS' if ok else 'FAIL'}")
    summary["conformance"] = conf
    conform_ok = all(v["ok"] for v in conf.values())
    say("conformance: " + ("PASS on S0, S1c, S3, S2a, S3r" if conform_ok else "FAIL"))

    # 4 R51
    say(f"\n== 4 R51 safety with history, all six assertions ({FAULT or 'no fault flag'})")
    r51 = {}
    for scen in ["S0", "S1C", "S2A", "S3R", "S1B", "S2C"]:
        if scen in ("S1B", "S2C") and not all(r51[s]["finished"] and r51[s]["errors"] == 0 for s in r51):
            say(f"{scen}: not run (an earlier R51 run failed or did not finish)")
            continue
        r = one(f"{P}r51_{scen}", f"-D{scen} -DHIST {FAULT}".strip(), "-DSAFETY", ["-m10000"])
        if r["errors"]:
            r["trace"] = replay(r["name"], r["sflags"])
        r51[scen] = r
        say(f"{scen}: errors {r['errors']}, stored {r['stored']}, transitions {r['trans']}, depth {r['depth']}, "
            f"wall {r['wall_s']} s, peak {r['peak_gb']} GB {r['assertion']}")
    summary["r51"] = r51

    # 5 R52 D+Q+W
    say(f"\n== 5 R52 D+Q+W, RETRIES=2 ({FAULT or 'no fault flag'})")
    lflags = f"-DLIVE -DDUMP -DRETRIES=2 -DONLYQUIET -DPREM_A3 {FAULT}".strip()
    verdict, r, runs = live(f"{P}r52_r2_DQW", lflags)
    r52 = dict(verdict=verdict, deciding=r, runs=runs)
    say(f"D+Q+W: {verdict} (deciding run {r['name']}: stored {r['stored']}, transitions {r['trans']}, depth {r['depth']}, errors {r['errors']})")
    if verdict == "FAILS":
        r52["trace"] = replay(r["name"], lflags)
        v2, r2, runs2 = live(f"{P}r52_r2_DQW_exh", lflags + " -DGOAL_EXH")
        r52["weaker_goal"] = dict(verdict=v2, deciding=r2, runs=runs2)
        say(f"weaker goal <> (done || exhausted): {v2} ({r2['name']})")
    summary["r52"] = r52

    # 6 activation
    act = {}
    if VARIANT == "B1":
        say("\n== 6 activation of the model fault (-DB1TRAP) on the graphs of steps 4 and 5")
        for scen in r51:
            a = one(f"{P}act_{scen}", f"-D{scen} -DHIST -DFAULT_B1 -DB1TRAP", "-DSAFETY", ["-m10000"])
            act[scen] = a
            say(f"{scen}: trap errors {a['errors']} (stored {a['stored']}, same as R51 {a['stored'] == r51[scen]['stored']}) {a['assertion']}")
        a = one(f"{P}act_LIVE_DQ", "-DLIVE -DRETRIES=2 -DONLYQUIET -DPREM_A3 -DFAULT_B1 -DB1TRAP", "-DSAFETY -DNOCLAIM", ["-m100000"])
        act["LIVE_DQ"] = a
        say(f"LIVE (RETRIES=2, ONLYQUIET, never claim off: every reachable model state): trap errors {a['errors']} (stored {a['stored']}) {a['assertion']}")
        a = one(f"{P}act_selftest_S0", "-DS0 -DHIST -DFAULT_B1 -DB1TRAP_SELFTEST", "-DSAFETY", ["-m10000"])
        if a["errors"]:
            a["trace"] = replay(a["name"], "-DS0 -DHIST -DFAULT_B1 -DB1TRAP_SELFTEST")
        act["selftest_S0"] = a
        say(f"positive control (-DB1TRAP_SELFTEST, S0): errors {a['errors']} {a['assertion']}")
    summary["activation"] = act
    summary["wall_s"] = round(time.time() - t0, 1)
    peaks = [x["peak_gb"] for x in list(r51.values()) + runs + list(act.values()) if x.get("peak_gb") is not None]
    peaks += [g["peak_gb"] for g in gos.values() if g.get("peak_gb") is not None]
    summary["peak_mb"] = round(max(peaks) * 1024) if peaks else None
    summary["log"] = LOG
    json.dump(summary, open(os.path.join(OUT, f"{P}summary.json"), "w"), indent=1, default=str)
    say(f"\nsummary: {os.path.relpath(os.path.join(OUT, P + 'summary.json'), ROOT)}  (wall {summary['wall_s']} s)")


if __name__ == "__main__":
    main()
