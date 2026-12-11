/* M6 helper, linked into the C replay binary (tests/trace.c) of a variant.
 *
 * A variant compiled with -DINJECT_TRACE defines `unsigned long
 * inject_hit_count` and increments it where its activation condition holds.
 * This file declares the counter weak, so a variant without a marker still
 * links (the counter then stays 0), and writes its final value to the file
 * named by INJECT_TRACE_FILE when the process exits. */
#include <stdio.h>
#include <stdlib.h>

__attribute__((weak)) unsigned long inject_hit_count;

__attribute__((destructor)) static void m6_inject_dump(void)
{
    const char *path = getenv("INJECT_TRACE_FILE");
    if (path == NULL || *path == '\0') {
        return;
    }
    FILE *f = fopen(path, "w");
    if (f == NULL) {
        return;
    }
    fprintf(f, "%lu\n", inject_hit_count);
    fclose(f);
}
