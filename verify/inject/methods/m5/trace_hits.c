/*
 * M5 activation counter, linked only into the INJECT_TRACE build of the C
 * evaluator (verify/equiv/equiv_c.c + the variant's paxos.c, compiled with
 * -DINJECT_TRACE and without sanitizers). The sanitized evaluator, whose
 * stderr is the sanitizer evidence, never contains this file.
 *
 * A variant with a C marker defines `unsigned long inject_hit_count;` and
 * increments it where its activation condition holds. Here the same name is a
 * weak definition, so a variant without a marker still links and reads 0.
 *
 * The count is written to the file named by INJECT_TRACE_FILE:
 *   - at normal exit (destructor; equiv_c.c returns from main or calls exit),
 *   - on a fatal signal (SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGFPE, SIGTRAP),
 *     with async-signal-safe calls only, followed by " signal=<n>"; the
 *     process then ends with _exit(128 + n), so no crash report is written.
 * Format: one line, "<count>\n" or "<count> signal=<n>\n".
 */
#define _POSIX_C_SOURCE 200809L

#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

__attribute__((weak)) unsigned long inject_hit_count;

static char m5_path[4096];
static volatile sig_atomic_t m5_written;

static size_t m5_format(char *buffer, unsigned long value)
{
    char digits[32];
    size_t n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value != 0 && n < sizeof(digits));
    for (size_t i = 0; i < n; ++i) {
        buffer[i] = digits[n - 1 - i];
    }
    return n;
}

static void m5_write(int signal_number)
{
    if (m5_path[0] == '\0' || m5_written) {
        return;
    }
    m5_written = 1;
    char line[96];
    size_t length = m5_format(line, inject_hit_count);
    if (signal_number != 0) {
        static const char tag[] = " signal=";
        memcpy(line + length, tag, sizeof(tag) - 1);
        length += sizeof(tag) - 1;
        length += m5_format(line + length, (unsigned long)signal_number);
    }
    line[length++] = '\n';
    int fd = open(m5_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        ssize_t ignored = write(fd, line, length);
        (void)ignored;
        close(fd);
    }
}

static void m5_on_signal(int signal_number)
{
    m5_write(signal_number);
    _exit(128 + signal_number);
}

__attribute__((constructor)) static void m5_start(void)
{
    const char *path = getenv("INJECT_TRACE_FILE");
    if (path == NULL || strlen(path) >= sizeof(m5_path)) {
        return;
    }
    strcpy(m5_path, path);
    static const int fatal[] = {SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGFPE, SIGTRAP};
    for (size_t i = 0; i < sizeof(fatal) / sizeof(fatal[0]); ++i) {
        signal(fatal[i], m5_on_signal);
    }
}

__attribute__((destructor)) static void m5_stop(void)
{
    m5_write(0);
}
