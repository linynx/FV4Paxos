/*
 * Standalone replay main for methods M1 and M1s (verify/inject/methods/).
 *
 * libFuzzer is not available with Apple clang, so the saved corpus is replayed
 * by this main instead of a fuzzing campaign. It links with exactly one fuzz
 * target that defines LLVMFuzzerTestOneInput: fuzzing/fuzz.c (M1, unchanged)
 * or replay/snapshot_target.c (M1s).
 *
 *   replay_main <hex batch> <first index> <log file>
 *
 * The batch holds one input per line in hex (a blank line is an empty input).
 * Inputs before <first index> are skipped, so a driver can continue after a
 * crash in a fresh process. For every input the log receives, written with
 * write(2) and never buffered:
 *
 *   BEGIN <i>
 *   END <i> hits=<h> step=<s> snaps=<n> stale=<k>
 *
 * or, when the process dies inside the input (sanitizer report or abort):
 *
 *   DIED <i> hits=<h> step=<s> snaps=<n> stale=<k> sanitizer=<0|1> reason=<text>
 *
 * hits is the variant's activation marker count for this input (the variant
 * defines inject_hit_count only when built with -DINJECT_TRACE; the weak
 * definition below keeps variants without a marker linkable). step, snaps,
 * stale and reason come from snapshot_target.c and are -1/0/empty for fuzz.c.
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sanitizer/common_interface_defs.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

__attribute__((weak)) unsigned long inject_hit_count;
__attribute__((weak)) long replay_current_step = -1;
__attribute__((weak)) unsigned long replay_snapshot_count;
__attribute__((weak)) unsigned long replay_stale_snapshot_count;
__attribute__((weak)) const char *replay_fail_reason;

enum { MAX_BYTES = 128, LINE_CAPACITY = 2 * MAX_BYTES + 3 };

static int log_fd = -1;
static long current_index = -1;
static volatile sig_atomic_t death_reported;

/* Async-signal-safe output helpers. */
static void put(const char *text)
{
    size_t length = strlen(text);
    while (length != 0) {
        ssize_t written = write(log_fd, text, length);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return;
        }
        text += written;
        length -= (size_t)written;
    }
}

static void put_signed(long value)
{
    char buffer[32];
    size_t at = sizeof buffer;
    buffer[--at] = '\0';
    unsigned long magnitude = value < 0 ? 0UL - (unsigned long)value : (unsigned long)value;
    do {
        buffer[--at] = (char)('0' + magnitude % 10);
        magnitude /= 10;
    } while (magnitude != 0);
    if (value < 0) {
        buffer[--at] = '-';
    }
    put(&buffer[at]);
}

static void put_unsigned(unsigned long value)
{
    char buffer[32];
    size_t at = sizeof buffer;
    buffer[--at] = '\0';
    do {
        buffer[--at] = (char)('0' + value % 10);
        value /= 10;
    } while (value != 0);
    put(&buffer[at]);
}

static void put_counters(void)
{
    put(" hits=");
    put_unsigned(inject_hit_count);
    put(" step=");
    put_signed(replay_current_step);
    put(" snaps=");
    put_unsigned(replay_snapshot_count);
    put(" stale=");
    put_unsigned(replay_stale_snapshot_count);
}

static void report_death(int sanitizer)
{
    if (death_reported || current_index < 0) {
        return;
    }
    death_reported = 1;
    put("DIED ");
    put_signed(current_index);
    put_counters();
    put(sanitizer ? " sanitizer=1 reason=" : " sanitizer=0 reason=");
    if (replay_fail_reason != NULL) {
        put(replay_fail_reason);
    }
    put("\n");
}

static void on_sanitizer_death(void)
{
    report_death(1);
}

/* Like libFuzzer's -handle_abrt: report, then leave with _exit so that macOS
 * does not write a crash report for every aborted input. */
static void on_abort(int signal_number)
{
    report_death(0);
    _exit(128 + signal_number);
}

static int hex_digit(char digit)
{
    if (digit >= '0' && digit <= '9') {
        return digit - '0';
    }
    if (digit >= 'a' && digit <= 'f') {
        return digit - 'a' + 10;
    }
    if (digit >= 'A' && digit <= 'F') {
        return digit - 'A' + 10;
    }
    return -1;
}

static int parse_input(const char *line, uint8_t *data, size_t *size)
{
    size_t length = strcspn(line, "\r\n");
    if (length > 2 * MAX_BYTES || length % 2 != 0) {
        return 0;
    }
    for (size_t i = 0; i < length; i += 2) {
        int high = hex_digit(line[i]);
        int low = hex_digit(line[i + 1]);
        if (high < 0 || low < 0) {
            return 0;
        }
        data[i / 2] = (uint8_t)(16 * high + low);
    }
    *size = length / 2;
    return 1;
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: replay_main <hex batch> <first index> <log file>\n");
        return 2;
    }
    char *end = NULL;
    long first = strtol(argv[2], &end, 10);
    if (end == argv[2] || *end != '\0' || first < 0) {
        fprintf(stderr, "replay_main: bad first index %s\n", argv[2]);
        return 2;
    }
    FILE *input = fopen(argv[1], "r");
    if (input == NULL) {
        perror(argv[1]);
        return 2;
    }
    log_fd = open(argv[3], O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (log_fd < 0) {
        perror(argv[3]);
        return 2;
    }
    __sanitizer_set_death_callback(on_sanitizer_death);
    signal(SIGABRT, on_abort);

    char line[LINE_CAPACITY];
    for (long index = 0; fgets(line, sizeof line, input) != NULL; ++index) {
        if (strchr(line, '\n') == NULL && !feof(input)) {
            fprintf(stderr, "replay_main: input %ld is too long\n", index);
            return 2;
        }
        if (index < first) {
            continue;
        }
        uint8_t data[MAX_BYTES];
        size_t size = 0;
        if (!parse_input(line, data, &size)) {
            fprintf(stderr, "replay_main: input %ld is not valid hex\n", index);
            return 2;
        }
        current_index = index;
        inject_hit_count = 0;
        replay_current_step = -1;
        replay_snapshot_count = 0;
        replay_stale_snapshot_count = 0;
        replay_fail_reason = NULL;
        put("BEGIN ");
        put_signed(index);
        put("\n");
        LLVMFuzzerTestOneInput(data, size);
        put("END ");
        put_signed(index);
        put_counters();
        put("\n");
        current_index = -1;
    }
    if (ferror(input)) {
        perror(argv[1]);
        return 2;
    }
    fclose(input);
    put("EXIT\n");
    close(log_fd);
    return 0;
}
