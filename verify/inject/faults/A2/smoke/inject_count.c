#include <stdio.h>
#include <stdlib.h>

__attribute__((weak)) unsigned long inject_hit_count;

__attribute__((destructor)) static void inject_count_report(void)
{
    const char *path = getenv("INJECT_TRACE_FILE");
    if (path == NULL || path[0] == '\0') {
        return;
    }
    FILE *file = fopen(path, "w");
    if (file == NULL) {
        return;
    }
    fprintf(file, "%lu\n", inject_hit_count);
    fclose(file);
}
