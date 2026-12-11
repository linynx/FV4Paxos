#include <sanitizer/common_interface_defs.h>
#include <stdio.h>
#include <stdlib.h>

__attribute__((weak)) unsigned long inject_hit_count;

static void write_hits(void)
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

__attribute__((constructor)) static void install_hits(void)
{
    __sanitizer_set_death_callback(write_hits);
}

__attribute__((destructor)) static void finish_hits(void)
{
    write_hits();
}
