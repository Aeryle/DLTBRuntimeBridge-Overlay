// SPDX-License-Identifier: MIT
/*
 * Offline simulation: the real DLTBRuntimeBridge-Overlay.asi and the real patched
 * DLTBRuntimeCrane.asi, run against a mock Bridge and a scripted Lua test,
 * with no game.
 *
 *     sim.exe "<game>\ph_ft\work\bin\x64" "<directory holding the three .asi and scripts\startup.lua>"
 *
 * The engine DLLs are mapped as images only, so the extension can bind its
 * exports and run its start-up checks; no game code is initialised. What this
 * proves is the plumbing: module start-up, Bridge registration, the update
 * tick, the script ABI in both directions, the Lua library, timers, hot reload
 * and release. What it cannot prove is anything that needs a live GUI.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

typedef unsigned (*pump_fn)(void);
typedef void (*playable_fn)(int);
typedef void (*results_fn)(int *, int *, int *, int *);

static HMODULE load(const wchar_t *dir, const wchar_t *name, DWORD flags) {
    wchar_t path[1000];
    HMODULE module;
    _snwprintf_s(path, 1000, _TRUNCATE, L"%s\\%s", dir, name);
    module = LoadLibraryExW(path, NULL, flags);
    if (!module) wprintf(L"cannot load %s (error %lu)\n", path, GetLastError());
    return module;
}

static void touch(const wchar_t *dir) {
    wchar_t path[1000];
    static const char line[] = "\n-- touched by the simulation to force a reload\n";
    HANDLE file;
    DWORD written;
    _snwprintf_s(path, 1000, _TRUNCATE, L"%s\\scripts\\startup.lua", dir);
    file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return;
    WriteFile(file, line, (DWORD)(sizeof line - 1), &written, NULL);
    CloseHandle(file);
}

int wmain(int argc, wchar_t **argv) {
    HMODULE bridge;
    pump_fn pump;
    playable_fn set_playable;
    results_fn results;
    int pass = 0, fail = 0, check_failures = 0, errors = 0, stage = 0, i;
    if (argc < 3) { puts("usage: sim <game bin dir> <sim dir>"); return 2; }
    if (!load(argv[1], L"engine_core_x64_rwdi.dll", DONT_RESOLVE_DLL_REFERENCES) || !load(argv[1], L"engine_x64_rwdi.dll", DONT_RESOLVE_DLL_REFERENCES) ||
        !load(argv[1], L"gamedll_ph_x64_rwdi.dll", DONT_RESOLVE_DLL_REFERENCES))
        return 2;
    bridge = load(argv[2], L"DLTBRuntimeBridge.asi", 0);
    if (!bridge) return 2;
    pump = (pump_fn)(void *)GetProcAddress(bridge, "MockPump");
    set_playable = (playable_fn)(void *)GetProcAddress(bridge, "MockSetPlayable");
    results = (results_fn)(void *)GetProcAddress(bridge, "MockResults");
    if (!load(argv[2], L"DLTBRuntimeBridge-Overlay.asi", 0) || !load(argv[2], L"DLTBRuntimeCrane.asi", 0)) return 2;
    set_playable(1);
    if (argc > 3) {
        /* example mode: scripts\startup.lua is a shipped example; let it run for a while, end the session, and
           report whether anything logged an error. What it stored is checked by the caller. */
        for (i = 0; i < 470; ++i) { pump(); Sleep(16); }
        set_playable(0);
        for (i = 0; i < 90; ++i) { pump(); Sleep(16); }
        results(&pass, &fail, &check_failures, &errors);
        printf("[sim] example ran; error lines %d\n", errors);
        fflush(stdout);
        TerminateProcess(GetCurrentProcess(), errors ? 1u : 0u);
    }
    for (i = 0; i < 1500; ++i) { /* about 24 seconds at most */
        pump();
        Sleep(16);
        results(&pass, &fail, &check_failures, &errors);
        if (fail || check_failures || errors) break;
        if (stage == 0 && pass == 1) { puts("[sim] first run passed; touching the script to force a hot reload"); touch(argv[2]); stage = 1; }
        if (stage == 1 && pass == 2) { puts("[sim] reload passed; ending the session"); set_playable(0); stage = 2; i = 1500 - 90; }
    }
    results(&pass, &fail, &check_failures, &errors);
    printf("[sim] passes %d, failures %d, failed checks %d, error lines %d\n", pass, fail, check_failures, errors);
    fflush(stdout);
    /* the modules' threads are still running; leave without unloading them */
    TerminateProcess(GetCurrentProcess(), (pass == 2 && !fail && !check_failures && !errors) ? 0 : 1);
    return 1;
}
