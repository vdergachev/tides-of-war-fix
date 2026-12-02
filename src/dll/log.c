#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <io.h>
#include <stdint.h>
#include <string.h>
#include "log.h"

static FILE *g_log;
static HANDLE g_exit_log;
static SRWLOCK g_log_lock = SRWLOCK_INIT;

int log_open(const char *path)
{
    if (fopen_s(&g_log, path, "w") != 0) {
        return 0;
    }
    /* Keep a Win32 handle valid even if CRT shutdown closes the FILE. */
    HANDLE process = GetCurrentProcess();
    HANDLE file = (HANDLE)(intptr_t)_get_osfhandle(_fileno(g_log));
    if (!DuplicateHandle(process, file, process, &g_exit_log, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        fclose(g_log);
        g_log = NULL;
        return 0;
    }
    return 1;
}

/* Preformatted shutdown message: no FILE/CRT or logger locks on the watchdog. */
void log_exit_line(const char *line)
{
    if (!g_exit_log) {
        return;
    }
    DWORD written;
    WriteFile(g_exit_log, line, (DWORD)strlen(line), &written, NULL);
    FlushFileBuffers(g_exit_log);
}

void log_line(const char *format, ...)
{
    if (!g_log) {
        return;
    }
    AcquireSRWLockExclusive(&g_log_lock);
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(g_log, "[%02u:%02u:%02u.%03u] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list args;
    va_start(args, format);
    vfprintf(g_log, format, args);
    va_end(args);
    fputc('\n', g_log);
    fflush(g_log);
    ReleaseSRWLockExclusive(&g_log_lock);
}
