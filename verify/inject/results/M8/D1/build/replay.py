"""Build and run the copied review scenarios sequentially on Darwin."""
import json
import os
from pathlib import Path
import subprocess
import sys
import time

build = Path(__file__).resolve().parent
result = build.parent
repo = result.parents[4]
reviewed = Path(sys.argv[1]).resolve(strict=True)
tmp = build / "tmp"
tmp.mkdir(exist_ok=True)

scenarios = [
    (1, "safety", "timer-clears"),
    (2, "safety", "command-clears"),
    (3, "progress", "optional-quorum"),
    (4, "progress", "isolated-learner"),
    (5, "progress", "timer-preempts"),
    (6, "progress", "competing-proposers"),
    (7, "progress", "negative-before-positive"),
    (8, "safety", "collision"),
    (9, "safety", "delayed-decide"),
    (10, "safety", "validity"),
    (11, "safety", "broadcast-certificate"),
    (12, "safety", "learning-certificate"),
    (13, "progress", "empty-pool"),
    (14, "safety", "branch-memory"),
    (15, "safety", "wrap-fixture"),
    (15, "safety", "wrap-collision-fixture"),
]
env = os.environ.copy()
env.update(TMPDIR=str(tmp), ASAN_OPTIONS="hard_rss_limit_mb=950", LC_ALL="C")
env.pop("UBSAN_OPTIONS", None)


def run(command, log, **metadata):
    with log.with_suffix(".stdout").open("wb") as stdout, log.with_suffix(".stderr").open("wb") as stderr:
        process = subprocess.Popen(command, cwd=repo, env=env, stdout=stdout, stderr=stderr)
        deadline = time.monotonic() + 30
        while True:
            pid, status, usage = os.wait4(process.pid, os.WNOHANG)
            if pid:
                break
            if time.monotonic() >= deadline:
                process.kill()
                _, status, usage = os.wait4(process.pid, 0)
                process.returncode = os.waitstatus_to_exitcode(status)
                raise TimeoutError(command)
            time.sleep(0.01)
        process.returncode = os.waitstatus_to_exitcode(status)
    record = dict(metadata, command=command, exit_code=process.returncode,
                  peak_rss_bytes=usage.ru_maxrss,
                  stdout=str(log.with_suffix(".stdout").relative_to(result)),
                  stderr=str(log.with_suffix(".stderr").relative_to(result)))
    return record


started = time.monotonic()
records = []
for name, sources in [("reviewed", reviewed), ("c1", repo / "c1")]:
    side = build / name
    tests = side / "output" / "tests"
    tests.mkdir(parents=True, exist_ok=True)
    include = side / "input"
    if not include.is_symlink():
        include.symlink_to(sources, target_is_directory=True)
    assert include.resolve() == sources
    for fixture in (result / "review" / "tests").iterdir():
        (tests / fixture.name).write_bytes(fixture.read_bytes())
    # The original assertions expect the defect. Also run the same schedules
    # with the Q4 expectation that each starting node still holds v1.
    preserved = (tests / "safety.c").read_text()
    for node in ("S1", "S3"):
        before = f"assert(s.node[{node}].attribute.agreed_value.kind == PAXOS_VALUE_NIL);"
        assert preserved.count(before) == 1
        preserved = preserved.replace(before, f"assert(learned(&s, {node}) == 1);")
    preserved = preserved.replace(
        "s1 learned v1, then its timer cleared the decision and queued 3 prepares",
        "s1 retained v1 and queued 3 prepares after its timer",
    ).replace(
        "s3 learned v1 without proposing, then its v2 command cleared the decision",
        "s3 retained v1 and queued 3 prepares after its v2 command",
    )
    (tests / "safety-q4").with_suffix(".c").write_text(preserved)
    for suite in ("safety", "progress", "safety-q4"):
        command = [
            "clang", "-std=c11", "-g", "-fsanitize=address,undefined",
            "-fno-sanitize-recover=undefined", str(tests / f"{suite}.c"),
            str(sources / "paxos.c"), str(sources / "hash.c"),
            "-o", str(side / suite),
        ]
        record = run(command, side / f"build-{suite}", side=name, suite=suite)
        records.append(record)
        if record["exit_code"] != 0:
            print((result / record["stderr"]).read_text(), file=sys.stderr)
            sys.exit(record["exit_code"])
    for number, suite, scenario in scenarios:
        records.append(run([str(side / suite), scenario], side / scenario,
                           side=name, hypothesis=number, scenario=scenario))
    for number, _, scenario in scenarios[:2]:
        records.append(run([str(side / "safety-q4"), scenario], side / f"q4-{scenario}",
                           side=name, hypothesis=number, scenario=scenario, supplemental=True))

summary = {"wall_s": round(time.monotonic() - started, 3), "runs": records}
(build / "status.json").write_text(json.dumps(summary, indent=2) + "\n")
print(f"Paired build and replay: {summary['wall_s']} s")
for record in records:
    print(record["side"], record.get("scenario", record.get("suite")),
          record["exit_code"], record["peak_rss_bytes"],
          (result / record["stdout"]).read_text().strip())
