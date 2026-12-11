/*
 * Case-boundary hook for the C side of M2 (tests/corpus.c, unchanged).
 *
 * The driver compiles tests/corpus.c with
 *     -Dpaxos_schedule_init=inject_schedule_init_hook
 * so its single per-case call to paxos_schedule_init (run_case) lands here.
 * This file is compiled without that definition and calls the real function.
 * The hook changes no trace line. It
 *   - flushes stdout (the trace file), so every earlier case is on disk before
 *     the next case starts, even if a later case dies in a sanitizer report;
 *   - records per case how often the variant's activation marker fired
 *     (inject_hit_count exists only in variants built with -DINJECT_TRACE;
 *     the weak definition keeps the others linkable);
 *   - names the case in which the process died.
 *
 * The log is the file named by INJECT_CASE_LOG (appended, write(2) only):
 *   BEGIN <k>             k counts cases from 0 within this process
 *   END <k> hits=<h>
 *   DIED <k> hits=<h> sanitizer=<0|1>
 *   EXIT
 */
#include "schedule.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sanitizer/common_interface_defs.h>

__attribute__((weak)) unsigned long inject_hit_count;

PaxosStatus inject_schedule_init_hook(PaxosSchedule *schedule);

static int log_fd = -1;
static long case_number = -1;
static unsigned long case_start_hits;
static volatile sig_atomic_t death_reported;

static void put(const char *text)
{
    if (log_fd < 0) {
        return;
    }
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

static void put_case(const char *tag)
{
    put(tag);
    put_unsigned((unsigned long)case_number);
    put(" hits=");
    put_unsigned(inject_hit_count - case_start_hits);
}

static void finish_case(void)
{
    if (case_number >= 0 && !death_reported) {
        put_case("END ");
        put("\n");
    }
}

static void report_death(int sanitizer)
{
    if (death_reported || case_number < 0) {
        return;
    }
    put_case("DIED ");
    put(sanitizer ? " sanitizer=1\n" : " sanitizer=0\n");
    death_reported = 1;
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

__attribute__((constructor)) static void hook_start(void)
{
    const char *path = getenv("INJECT_CASE_LOG");
    if (path != NULL && *path != '\0') {
        log_fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    }
    __sanitizer_set_death_callback(on_sanitizer_death);
    signal(SIGABRT, on_abort);
}

__attribute__((destructor)) static void hook_stop(void)
{
    finish_case();
    put("EXIT\n");
}

PaxosStatus inject_schedule_init_hook(PaxosSchedule *schedule)
{
    fflush(stdout);
    finish_case();
    ++case_number;
    case_start_hits = inject_hit_count;
    put("BEGIN ");
    put_unsigned((unsigned long)case_number);
    put("\n");
    return paxos_schedule_init(schedule);
}
