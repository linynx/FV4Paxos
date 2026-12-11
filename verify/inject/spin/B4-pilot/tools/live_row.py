#!/usr/bin/env python3
"""M7 / B4: one row of the R52 liveness matrix (tools/live_matrix.py), with extra model defines.

  live_row.py PREFIX RETRIES "EXTRA SPIN DEFINES"

Row D+Q+W: -DLIVE -DDUMP -DRETRIES=n -DONLYQUIET -DPREM_A3, pan -a -f, depth bounds 24/36/52/100000
exactly as verify/spin/tools/live_matrix.py.  When the property fails, the same row is rerun with the
weaker goal -DGOAL_EXH (<> (done || retries exhausted)).  Prints one line per verdict and writes
out/PREFIX.row.txt.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import live_matrix as lm  # noqa: E402


def main():
    prefix, retries, extra = sys.argv[1], sys.argv[2], sys.argv[3]
    base = f"-DLIVE -DDUMP -DRETRIES={retries} -DONLYQUIET -DPREM_A3 {extra}".strip()
    lines = [f"row D+Q+W, retries {retries}, spin defines: {base}, pan -a -f"]
    verdict, info, decided = lm.verify(prefix, base, True)
    lines.append(f"<> (learned1 && learned2): {verdict} (deciding run {decided}; stored {info['stored']}, "
                 f"transitions {info['trans']}, depth {info['depth']})")
    if verdict == "FAILS":
        kind, desc, in_cycle = lm.classify(decided, base)
        lines.append(f"why: {kind}. {desc} [cycle contains {in_cycle} protocol events]")
        v2, info2, decided2 = lm.verify(prefix + "_exh", base + " -DGOAL_EXH", True)
        lines.append(f"<> (done || retries exhausted): {v2} (deciding run {decided2}; stored {info2['stored']}, "
                     f"transitions {info2['trans']}, depth {info2['depth']})")
    text = "\n".join(lines) + "\n"
    open(os.path.join(lm.OUT, prefix + ".row.txt"), "w").write(text)
    print(text, end="")


if __name__ == "__main__":
    main()
