#!/usr/bin/env python3
"""M7/B2: count model events in which the B2 activation condition holds.

  activation.py FILE [FILE ...]

FILE is a pan dump (`spin -DDUMP`, `cc -DPRINTF`, one `X|...` line per executed transition) or the
`spin -t` replay of a trail (same lines, indented by the simulator).  The B2 activation condition
(verify/inject/faults/B2/meta.json, "activation") is evaluated on the printed handling-node state
before the event and the delivered message:

  ProposeResponse, node in phase propose, same session, reply bit of the sender not yet set,
  Ok, and N_a > N_a_max

which is exactly the guard of the branch that -DFAULT_B2 changes in paxos.pml (the `skip` branch).
For every file: the number of such events (transitions; in a dump a transition of the state graph
is printed once per execution by pan), the number of distinct (node state, message) pairs, and the
first one.
"""
import sys


def ints(t):
    return tuple(int(x) for x in t.split(","))


def scan(path):
    hits = 0
    local = set()
    first = None
    total = 0
    with open(path, errors="replace") as fh:
        for raw in fh:
            line = raw.replace(" ", "").replace("\t", "")
            if "X|" not in line:
                continue
            p = line[line.index("X|"):].strip().split("|")
            if len(p) < 8:
                continue
            total += 1
            if p[3] == "T":
                continue
            pre = ints(p[2])
            m = ints(p[3])
            ty, frm, to, sid, n, ok, np_, na, v = m
            t, n_p, n_a, v_a, agreed, pN, phase, mx, pV, succ, resp, bits, nsid = pre
            if ty == 2 and phase == 1 and sid == nsid and not (bits >> frm) & 1 and ok == 1 and na > mx:
                hits += 1
                local.add((pre, m))
                if first is None:
                    first = (total, pre, m)
    return hits, local, first, total


def main():
    for path in sys.argv[1:]:
        hits, local, first, total = scan(path)
        print(f"{path}: events printed {total}; B2 activation events {hits}; distinct (node state, message) {len(local)}")
        if first:
            n, pre, m = first
            print(f"  first at printed event {n}: node s{pre[0] + 1} (np={pre[1]} na={pre[2]} va={pre[3]} n={pre[5]} "
                  f"max={pre[7]} value={pre[8]} session={pre[12]}) receives ProposeResponse s{m[1] + 1}->s{m[2] + 1} "
                  f"session={m[3]} ok={m[5]} n_a={m[7]} v_a={m[8]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
