#include "exit_guard.h"
#include <windows.h>
#include <stdio.h>
#include "iat.h"
#include "patch.h"
#include "log.h"

/* 0x483820: sound manager atexit handler, registered only by 0x483800. */
#define SOUND_ATEXIT_HANDLER 0x483820

/* Entire first instruction: mov cl, byte ptr [0x4cff38]. */
static const uint8_t SOUND_ATEXIT_BYTES[] = {0x8a, 0x0d, 0x38, 0xff, 0x4c, 0x00};
static const uint8_t SOUND_ATEXIT_RETURN[] = {0xc3, 0x90, 0x90, 0x90, 0x90, 0x90};

typedef void(__cdecl *exit_fn)(int code);

static exit_fn g_exit;
static exit_fn g_quick_exit;
static DWORD g_watchdog_ms;
static volatile LONG g_watchdog_started;
static char g_timeout_line[128];

static DWORD WINAPI exit_watchdog(void *parameter)
{
    DWORD code = (DWORD)(uintptr_t)parameter;
    Sleep(g_watchdog_ms);
    log_exit_line(g_timeout_line);
    TerminateProcess(GetCurrentProcess(), code);
    return 0;
}

static void start_watchdog(int code)
{
    if (InterlockedCompareExchange(&g_watchdog_started, 1, 0)) {
        return;
    }

    HANDLE thread = CreateThread(NULL, 0, exit_watchdog, (void *)(uintptr_t)(unsigned)code, 0, NULL);
    if (!thread) {
        log_line("exit_guard: watchdog thread creation failed (error %lu); continuing exit", GetLastError());
        return;
    }
    /* No join or CRT cleanup: ExitProcess kills this thread on normal exit. */
    CloseHandle(thread);
}

/* CRT cdecl: one int argument, caller owns stack cleanup; preserve the exit code. */
static void __cdecl guarded_exit(int code)
{
    start_watchdog(code);
    g_exit(code);
}

static void __cdecl guarded_quick_exit(int code)
{
    start_watchdog(code);
    g_quick_exit(code);
}

static int hook_exit_import(const char *name, exit_fn replacement, exit_fn *original)
{
    DWORD *slot = iat_find_slot("MSVCRT.dll", name);
    if (!slot || !*slot) {
        log_line("exit_guard: watchdog import %s unavailable", name);
        return 0;
    }

    /* Chain to the current slot, including any previously installed hook. */
    *original = (exit_fn)(uintptr_t)*slot;
    int result = iat_replace(slot, (void *)*original, (void *)replacement);
    if (result != IAT_OK) {
        log_line("exit_guard: watchdog import %s hook failed (%d)", name, result);
        return 0;
    }
    return 1;
}

static void install_watchdog(unsigned watchdog_ms)
{
    if (!watchdog_ms) {
        log_line("exit_guard: watchdog=0 disabled");
        return;
    }
    if (watchdog_ms == INFINITE) {
        log_line("exit_guard: invalid watchdog_ms; using 5000 ms");
        watchdog_ms = 5000;
    }
    g_watchdog_ms = watchdog_ms;
    sprintf_s(g_timeout_line, sizeof(g_timeout_line),
              "exit_guard: exit did not finish in %lu ms; terminating\r\n", g_watchdog_ms);

    int installed = hook_exit_import("exit", guarded_exit, &g_exit);
    /* start also calls _exit on its exception path; _cexit is not imported. */
    int quick_installed = hook_exit_import("_exit", guarded_quick_exit, &g_quick_exit);
    if (installed && quick_installed) {
        log_line("exit_guard: watchdog=%lu ms installed", g_watchdog_ms);
    } else {
        log_line("exit_guard: watchdog=%lu ms %s (exit=%d _exit=%d)", g_watchdog_ms,
                 installed || quick_installed ? "partially installed" : "not installed", installed,
                 quick_installed);
    }
}

static void skip_sound_cleanup(int skip_sound_release)
{
    if (!skip_sound_release) {
        log_line("exit_guard: skip_sound_release=0 original cleanup");
        return;
    }

    /* Skip both the sound-thread completion wait and DirectSound releases.
     * CRT calls this cdecl handler without arguments; RET leaves ESP balanced. */
    if (!patch_write((void *)SOUND_ATEXIT_HANDLER, SOUND_ATEXIT_BYTES, SOUND_ATEXIT_RETURN,
                     sizeof(SOUND_ATEXIT_BYTES))) {
        log_line("exit_guard: skip_sound_release=1 skipped (unexpected bytes or patch write failed)");
        return;
    }

    log_line("exit_guard: skip_sound_release=1 patched");
}

/* Called only after main.c accepts the original or CD-patched .text SHA-256. */
void exit_guard_apply(int skip_sound_release, unsigned watchdog_ms)
{
    skip_sound_cleanup(skip_sound_release);
    install_watchdog(watchdog_ms);
}
