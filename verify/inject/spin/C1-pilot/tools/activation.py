#!/usr/bin/env python3
"""M7/C1: count model events in which the C1 activation condition holds.

  activation.py FILE [FILE ...]

FILE is a pan dump (`spin -DDUMP`, `cc -DPRINTF`, one `X|...` line per executed transition) or the
`spin -t` replay of a trail (same lines, indented by the simulator).

C1 activation condition (verify/inject/faults/C1/meta.json, "activation"): a counted reply
(ProposeResponse while the node is in phase propose, or AcceptResponse while it is in phase accept;
same session; reply bit of the sender not yet set) leaves the success count at a majority or more but
below total, i.e. with 3 peers: success count after the reply == 2.  This is exactly the case in which
the model's test `succ >= MAJ` gives a different answer with -DFAULT_C1 (MAJ = 3) than without it
(MAJ = 2): the original advances (and offers the keep-waiting successor), the variant only keeps
waiting.  The condition is evaluated on the printed handling-node state before the event and on the
delivered message, so it does not depend on which MAJ the dump was built with.

For every file: the number of such events, the number of distinct (node state, message) pairs, and
the first one.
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
            if p[3] == "T" or p[3].startswith("T"):
                continue
            try:
                pre = ints(p[2])
                m = ints(p[3])
            except ValueError:
                continue
            ty, frm, to, sid, n, ok, np_, na, v = m
            t, n_p, n_a, v_a, agreed, pN, phase, mx, pV, succ, resp, bits, nsid = pre
            counted = ((ty == 2 and phase == 1) or (ty == 4 and phase == 2)) and sid == nsid and not (bits >> frm) & 1
            if counted and 2 <= succ + ok < 3:
                hits += 1
                local.add((pre, m))
                if first is None:
                    first = (total, pre, m)
    return hits, local, first, total


def main():
    for path in sys.argv[1:]:
        hits, local, first, total = scan(path)
        print(f"{path}: events printed {total}; C1 activation events {hits}; distinct (node state, message) {len(local)}")
        if first:
            n, pre, m = first
            kind = {2: "ProposeResponse", 4: "AcceptResponse"}[m[0]]
            print(f"  first at printed event {n}: node s{pre[0] + 1} (phase={pre[6]} n={pre[5]} session={pre[12]} "
                  f"succ={pre[9]} resp={pre[10]} bits={pre[11]}) receives {kind} s{m[1] + 1}->s{m[2] + 1} "
                  f"session={m[3]} ok={m[5]}: success count becomes {pre[9] + m[5]} of 3")
    return 0


if __name__ == "__main__":
    sys.exit(main())
