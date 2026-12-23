// SPDX-License-Identifier: MIT
#include "x_log.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

static CRITICAL_SECTION g_lock;
static int g_lock_ready;
static HANDLE g_file = INVALID_HANDLE_VALUE;
static xl_sink_fn g_sink;
static char g_once[64][48];
static unsigned g_once_count;

static void ensure_lock(void) {
    /* called first from the single worker thread, before anything else can log */
    if (!g_lock_ready) { InitializeCriticalSection(&g_lock); g_lock_ready = 1; }
}

/* More than one process can load this module at the same time and from the same folder (the game starts a
   second process of itself seconds after the first). They share the file: it is opened for appending only,
   which makes every line land whole at the end whichever process writes it, and every line names its
   process. A file nobody has written to for a minute belongs to an earlier run and is started over. */
void xl_open(const wchar_t *path) {
    const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    WIN32_FILE_ATTRIBUTE_DATA info;
    int stale = 1;
    ensure_lock();
    EnterCriticalSection(&g_lock);
    if (g_file != INVALID_HANDLE_VALUE) CloseHandle(g_file);
    if (GetFileAttributesExW(path, GetFileExInfoStandard, &info)) {
        FILETIME now;
        ULARGE_INTEGER a, b;
        GetSystemTimeAsFileTime(&now);
        a.LowPart = now.dwLowDateTime; a.HighPart = now.dwHighDateTime;
        b.LowPart = info.ftLastWriteTime.dwLowDateTime; b.HighPart = info.ftLastWriteTime.dwHighDateTime;
        stale = a.QuadPart > b.QuadPart && a.QuadPart - b.QuadPart > 60ull * 10000000ull;
    }
    if (stale) {
        HANDLE fresh = CreateFileW(path, GENERIC_WRITE, share, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (fresh != INVALID_HANDLE_VALUE) CloseHandle(fresh);
    }
    g_file = CreateFileW(path, FILE_APPEND_DATA, share, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    LeaveCriticalSection(&g_lock);
}

void xl_set_sink(xl_sink_fn sink) { g_sink = sink; }

static void emit(int line_class, const char *message) {
    static const char *const tags[] = {"?", "INFO ", "DEBUG", "TRACE", "WARN ", "ERROR"};
    char line[1200];
    SYSTEMTIME now;
    DWORD written;
    int n;
    xl_sink_fn sink = g_sink;
    GetLocalTime(&now);
    n = _snprintf_s(line, sizeof line, _TRUNCATE, "%02u:%02u:%02u.%03u %5lu %s %s\r\n", now.wHour, now.wMinute, now.wSecond,
                    now.wMilliseconds, (unsigned long)GetCurrentProcessId(), tags[(line_class >= 1 && line_class <= 5) ? line_class : 0], message);
    if (n < 0) n = (int)strlen(line);
    ensure_lock();
    EnterCriticalSection(&g_lock);
    if (g_file != INVALID_HANDLE_VALUE) WriteFile(g_file, line, (DWORD)n, &written, NULL);
    LeaveCriticalSection(&g_lock);
    if (sink && (line_class == XL_INFO || line_class == XL_WARN || line_class == XL_ERROR)) sink(line_class, message);
}

void xl_log(int line_class, const char *format, ...) {
    char message[1024];
    va_list args;
    va_start(args, format);
    _vsnprintf_s(message, sizeof message, _TRUNCATE, format, args);
    va_end(args);
    emit(line_class, message);
}

void xl_once(int line_class, const char *key, const char *format, ...) {
    char message[1024];
    va_list args;
    unsigned i;
    int seen = 0;
    ensure_lock();
    EnterCriticalSection(&g_lock);
    for (i = 0; i < g_once_count; ++i) if (strncmp(g_once[i], key, sizeof g_once[0] - 1) == 0) { seen = 1; break; }
    if (!seen && g_once_count < 64) strncpy_s(g_once[g_once_count++], sizeof g_once[0], key, _TRUNCATE);
    else if (!seen) seen = 1; /* table full: stay quiet rather than flood */
    LeaveCriticalSection(&g_lock);
    if (seen) return;
    va_start(args, format);
    _vsnprintf_s(message, sizeof message, _TRUNCATE, format, args);
    va_end(args);
    emit(line_class, message);
}
