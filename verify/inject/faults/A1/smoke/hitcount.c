#include <stdio.h>
#include <stdlib.h>

__attribute__((weak)) unsigned long inject_hit_count;

__attribute__((destructor)) static void write_inject_hit_count(void)
{
    const char *path = getenv("INJECT_TRACE_FILE");
    if (path == NULL || path[0] == '\0') {
        return;
    }
    FILE *file = fopen(path, "w");
    if (file != NULL) {
        fprintf(file, "%lu\n", inject_hit_count);
        fclose(file);
    }
}
