#include "harness.h"

static void deliver_if_sent(World *w, PaxosMessageKind kind, int from, int to,
                            PaxosInt session, int pick)
{
    if (find_msg(w, kind, from, to, session) < 0) {
        printf("  absent %s s%d->s%d session=%" PRId64 "\n",
               kname(kind), from + 1, to + 1, session);
        return;
    }
    deliver_s(w, kind, from, to, session, pick);
}
