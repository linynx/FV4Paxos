#!/usr/bin/env python3
"""Compare a trail of the Promela model with a replay of the same events on the real Go handlers.

  go_replay_check.py REPLAY.txt GO_LOG UNROLL [--safety]

M7/B2 copy of verify/spin/tools/go_replay_check.py.  Added: --safety (for a safety counterexample of
R51).  Then "nobody learned" is not required; instead the Go side is checked independently of the model:
every accepted (n, v) is read off the Go steps whose input is an AcceptRequest that the Go acceptor took
(its n_a/v_a after the step equal the request), a value is "chosen" when two distinct acceptors accepted
the same (n, v), and the learned values are read off the Go agreedValue fields.

REPLAY.txt: `spin -t` output of the model (see pretty.py).  GO_LOG: output of
tests/go_oracle_test.go (TestPaxosTranslationTrace) on the fixture written by `pretty.py --fixture`.
For every step the handling node's state after the step, as printed by Go, must equal the model's
state (shifted back to concrete ballots / session ids; for the k-th repetition of the cycle the
per-cycle shift is added k times).
"""
import re
import sys

sys.path.insert(0, __import__("os").path.dirname(__file__))
import pretty  # noqa: E402

PH = {"": 0, "propose": 1, "accept": 2, "decide": 3}
VAL = {"nil": 0, "s:v1": 1, "s:v2": 2}


def go_node(line):
    f = dict(kv.split("=", 1) for kv in line.split() if "=" in kv)
    bits = sum(1 << i for i, c in enumerate(f["bits"]) if c == "1")
    return [int(f["me"]), int(f["np"]), int(f["na"]), VAL[f["va"]], VAL[f["agreed"]], int(f["n"]), PH[f["phase"]],
            int(f["max"]), VAL[f["value"]], int(f["success"]), int(f["responses"]), bits, int(f["session"])]


def go_safety(steps):
    """Independent safety read-out of the Go replay: chosen values and learned values."""
    voted = {}
    learned = {}
    first_two_chosen = None
    first_two_learned = None
    for i, st in enumerate(steps):
        head = st.split("\n", 1)[0].split()
        branch = int(head[-1])
        inp = re.findall(r"^PAXOS_TRACE INPUT (.*)$", st, flags=re.M)
        succ = re.findall(r"^PAXOS_TRACE SUCCESSOR (.*)$", st, flags=re.M)
        if len(succ) <= branch:
            continue
        node = go_node(succ[branch])
        if inp and inp[0].startswith("ARQ "):
            _, frm, to, sid, n, v = inp[0].split()[:6]
            if node[2] == int(n) and node[3] == VAL[v]:
                voted.setdefault((int(n), VAL[v]), set()).add(node[0])
        if node[4]:
            learned[node[0]] = node[4]
        chosen = sorted({v for (n, v), acc in voted.items() if len(acc) >= 2})
        if len(chosen) >= 2 and first_two_chosen is None:
            first_two_chosen = i
        if len(set(learned.values())) >= 2 and first_two_learned is None:
            first_two_learned = i
    names = {0: "nil", 1: "v1", 2: "v2"}
    return dict(voted={f"({n},{names[v]})": sorted(f"s{a + 1}" for a in acc) for (n, v), acc in sorted(voted.items())},
                chosen=sorted({names[v] for (n, v), acc in voted.items() if len(acc) >= 2}),
                learned={f"s{k + 1}": names[v] for k, v in sorted(learned.items())},
                first_two_chosen=first_two_chosen, first_two_learned=first_two_learned)


def main():
    replay, golog, unroll = sys.argv[1], sys.argv[2], int(sys.argv[3])
    safety = "--safety" in sys.argv[4:]
    events, cycle_at, off = pretty.parse(replay)
    evs = [e for e in events if e["kind"] == "ev"]
    n_prefix = sum(1 for e in events[:cycle_at] if e["kind"] == "ev") if cycle_at is not None else len(evs)
    start = events[cycle_at]["off"] if cycle_at is not None and cycle_at < len(events) else off
    delta = tuple(a - b for a, b in zip(off, start))
    expected = [e["post"] for e in evs[:n_prefix]]
    for k in range(unroll):
        shift = tuple(k * d for d in delta)
        expected += [pretty.conc_node(e["post"], shift) for e in evs[n_prefix:]]

    text = open(golog, errors="replace").read()
    steps = re.split(r"^PAXOS_TRACE STEP ", text, flags=re.M)[1:]
    got = []
    learned = 0
    for st in steps:
        head = st.split("\n", 1)[0].split()
        branch = int(head[-1])
        succ = re.findall(r"^PAXOS_TRACE SUCCESSOR (.*)$", st, flags=re.M)
        if len(succ) <= branch:
            got.append(None)
            continue
        node = go_node(succ[branch])
        learned += node[4] != 0
        got.append(node)
    ok = bool(re.search(r"^ok\s", text, flags=re.M)) and not re.search(r"^(FAIL|panic)", text, flags=re.M)
    mism = [i for i, (a, b) in enumerate(zip(expected, got)) if a != b]
    print(f"model steps expected: {len(expected)} (prefix {n_prefix} + {unroll} x cycle {len(evs) - n_prefix}); Go steps replayed: {len(got)}")
    print(f"go test verdict line present ('ok'): {ok}")
    print(f"steps whose Go successor state differs from the model: {len(mism)}" + (f" (first at step {mism[0]}: model {expected[mism[0]]} go {got[mism[0]]})" if mism else ""))
    print(f"Go successor states with agreedValue != nil: {learned}")
    if cycle_at is not None:
        print(f"per-cycle shift taken from the model: ballots +{delta[0]}, s1 sessions +{delta[1]}, s2 sessions +{delta[2]}")
    if safety:
        sf = go_safety(steps)
        print(f"Go: accepted (ballot, value) -> acceptors: {sf['voted']}")
        print(f"Go: values chosen (accepted by two acceptors at one ballot): {sf['chosen']}"
              + (f"; two different values chosen from Go step {sf['first_two_chosen']} (0-based)" if sf['first_two_chosen'] is not None else ""))
        print(f"Go: learned values (agreedValue): {sf['learned']}"
              + (f"; two different values learned from Go step {sf['first_two_learned']} (0-based)" if sf['first_two_learned'] is not None else ""))
        good = ok and not mism and len(expected) == len(got)
        print("RESULT: " + ("path reproduced on the Go handlers for all replayed steps" if good else "MISMATCH")
              + ("; Go: TWO VALUES CHOSEN" if len(sf["chosen"]) >= 2 else "")
              + ("; Go: TWO VALUES LEARNED" if sf["first_two_learned"] is not None else ""))
        return 0 if good else 1
    good = ok and not mism and len(expected) == len(got) and learned == 0
    print("RESULT: " + ("path reproduced on the Go handlers for all replayed steps, nobody learned" if good else "MISMATCH"))
    return 0 if good else 1


if __name__ == "__main__":
    sys.exit(main())
