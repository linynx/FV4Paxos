/*
 * M4 activation-reachability probe (not a contract, never scored).
 *
 * The driver compiles a variant with
 *     -DINJECT_TRACE '-Dinject_hit_count=(*m4_inject_probe())'
 * so the variant's marker block
 *     unsigned long inject_hit_count;            -> declares this function
 *     #define INJECT_HIT() ((void)++inject_hit_count)
 * turns every INJECT_HIT() into a call of the function below.  CBMC is then
 * asked about this one assertion only (--property m4_inject_probe.assertion.1):
 * FAILURE means some INJECT_HIT() is reachable in the harness under its
 * assumptions and bounds; SUCCESS means none is.  Nothing in the variant, the
 * harness or c1/ is edited.
 */
unsigned long *m4_inject_probe(void)
{
    static unsigned long m4_inject_count;
    __CPROVER_assert(0, "M4 probe: an INJECT_HIT() activation point is reached");
    return &m4_inject_count;
}
