"""Order-compensated replay for X2.

usage: python3 verify/inject/faults/X2/order_check.py <fixture> <go trace> <C trace binary> <output dir>

The plain replay stops at the first step where Go returns two successors,
because the fixture's chosen index then names the other successor in C. This
script flips the chosen index (0 <-> 1) at exactly those steps, replays the C
binary on the flipped fixture, and compares the traces with the successors of
each step treated as a multiset. Output: counts of two-successor steps, of
steps whose successor order differs, and whether the traces are otherwise
identical.
"""

import os
import subprocess
import sys


def split_steps(lines):
    blocks = []
    current = []
    for line in lines:
        if line.startswith("PAXOS_TRACE STEP ") or line.startswith("PAXOS_TRACE CASE "):
            blocks.append(current)
            current = []
        current.append(line)
    blocks.append(current)
    return blocks


def successor_groups(block):
    head = []
    groups = []
    for line in block:
        if line.startswith("PAXOS_TRACE SUCCESSOR "):
            groups.append([line])
        elif groups:
            groups[-1].append(line)
        else:
            head.append(line)
    return head, groups


def two_successor_steps(go_lines):
    steps = set()
    case = None
    step = None
    for line in go_lines:
        fields = line.split()
        if line.startswith("PAXOS_TRACE CASE "):
            case = fields[2]
        elif line.startswith("PAXOS_TRACE STEP "):
            step = fields[3]
        elif line == "PAXOS_TRACE SUCCESSORS 2":
            steps.add((case, step))
    return steps


def flip_fixture(fixture_lines, flips):
    out = []
    case = None
    flipped = 0
    for line in fixture_lines:
        fields = line.split()
        if fields and fields[0] == "init":
            case = fields[1]
        if fields and fields[0] in ("timer", "deliver", "duplicate") and (case, fields[1]) in flips:
            fields[-1] = {"0": "1", "1": "0"}[fields[-1]]
            line = " ".join(fields)
            flipped += 1
        out.append(line)
    return out, flipped


def normalize_step_line(line, flips, case):
    fields = line.split()
    if (case, fields[3]) in flips:
        fields[-1] = {"0": "1", "1": "0"}[fields[-1]]
    return " ".join(fields)


def main():
    fixture, go_trace, c_binary, out_dir = sys.argv[1:5]
    with open(go_trace) as f:
        go_lines = f.read().splitlines()
    with open(fixture) as f:
        fixture_lines = f.read().splitlines()
    flips = two_successor_steps(go_lines)
    flipped_lines, flipped = flip_fixture(fixture_lines, flips)
    flipped_path = os.path.join(out_dir, "flipped_fixture.txt")
    with open(flipped_path, "w") as f:
        f.write("\n".join(flipped_lines) + "\n")
    env = dict(os.environ, PAXOS_TRACE_FIXTURE=flipped_path)
    proc = subprocess.run([c_binary, flipped_path], capture_output=True, text=True, env=env)
    c_lines = [l for l in proc.stdout.splitlines() if l.startswith("PAXOS_TRACE")]
    with open(os.path.join(out_dir, "flipped.c.trace"), "w") as f:
        f.write("\n".join(c_lines) + "\n")
    with open(os.path.join(out_dir, "flipped.c.stderr"), "w") as f:
        f.write(proc.stderr)
    sanitizer = any(k in proc.stderr for k in ("AddressSanitizer", "UndefinedBehaviorSanitizer", "runtime error", "LeakSanitizer"))

    go_blocks = split_steps(go_lines)
    c_blocks = split_steps(c_lines)
    two = 0
    order_differs = 0
    set_equal_two = 0
    other_mismatch = []
    case = None
    if len(go_blocks) != len(c_blocks):
        other_mismatch.append(f"block count go={len(go_blocks)} c={len(c_blocks)}")
    for index, (gb, cb) in enumerate(zip(go_blocks, c_blocks)):
        if gb and gb[0].startswith("PAXOS_TRACE CASE "):
            case = gb[0].split()[2]
        if cb and cb[0].startswith("PAXOS_TRACE STEP "):
            cb = [normalize_step_line(cb[0], flips, case)] + cb[1:]
        g_head, g_groups = successor_groups(gb)
        c_head, c_groups = successor_groups(cb)
        if len(g_groups) == 2:
            two += 1
            if g_groups != c_groups:
                order_differs += 1
            if g_head == c_head and sorted(map(tuple, g_groups)) == sorted(map(tuple, c_groups)):
                set_equal_two += 1
            else:
                other_mismatch.append(f"block {index}: two-successor step not set-equal")
        elif gb != cb:
            other_mismatch.append(f"block {index}: {gb[:1]} vs {cb[:1]}")
    print(
        f"flipped_fixture_lines={flipped} c_rc={proc.returncode} c_lines={len(c_lines)} go_lines={len(go_lines)} "
        f"two_successor_steps={two} order_differs={order_differs} set_equal={set_equal_two} "
        f"other_mismatches={len(other_mismatch)} sanitizer={'REPORT' if sanitizer else 'clean'}"
    )
    for m in other_mismatch[:10]:
        print("  " + m)
    return 0


if __name__ == "__main__":
    sys.exit(main())
