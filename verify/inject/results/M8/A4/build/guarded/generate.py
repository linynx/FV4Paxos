"""Guard the deliveries that depend on a second successful prepare quorum."""
from pathlib import Path
import re

out = Path(__file__).resolve().parent
review = out.parents[1] / "review" / "tests"
shared = """#include "harness.h"

static void deliver_if_sent(World *w, PaxosMessageKind kind, int from, int to,
                            PaxosInt session, int pick)
{
    if (find_msg(w, kind, from, to, session) < 0) {
        printf("  absent %s s%d->s%d session=%" PRId64 "\\n",
               kname(kind), from + 1, to + 1, session);
        return;
    }
    deliver_s(w, kind, from, to, session, pick);
}
"""
(out / "guard.h").write_text(shared)

header = (review / "scenario_collision.h").read_text().replace('#include "harness.h"', '#include "guard.h"')
header, count = re.subn(
    r"deliver\(w, (PAXOS_ACCEPT_REQUEST, S2, S[23]|PAXOS_ACCEPT_RESPONSE, S[23], S2), 0\)",
    r"deliver_if_sent(w, \1, -1, 0)", header)
assert count == 4
(out / "scenario_collision.h").write_text(header)
for test in sorted(review.glob("h0[1-4]_*.c")):
    content = test.read_text()
    if test.name.startswith(("h02_", "h03_")):
        content, count = re.subn(r"deliver\(w, (PAXOS_DECIDE_REQUEST, S2, S3), 0\)",
                                 r"deliver_if_sent(w, \1, -1, 0)", content)
        assert count == 1
    elif test.name.startswith("h04_"):
        content = content.replace('#include "harness.h"', '#include "guard.h"')
        content, count = re.subn(r"deliver_s\(w, (PAXOS_ACCEPT_REQUEST, S1, S[23], 2, 0)\)",
                                 r"deliver_if_sent(w, \1)", content)
        assert count == 2
    (out / test.name).write_text(content)
