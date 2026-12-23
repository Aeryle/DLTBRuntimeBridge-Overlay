// SPDX-License-Identifier: MIT
/*
 * Offline check against a real game build, without running the game.
 *
 *     harness.exe "<game>\ph_ft\work\bin\x64"
 *
 * Maps the engine DLLs as images only (no DllMain, no imports resolved, so no
 * game code runs and nothing is written), then runs the module's own start-up
 * checks against them: every export binding, and the two places where a
 * virtual slot is read off the engine's code rather than assumed.
 * Exit code 0 when the overlay renderer and the reflection reader would start.
 */
#include "../src/x_engine.h"
#include "../src/x_log.h"
#include "../src/x_overlay.h"
#include "../src/x_rtti.h"
#include <stdio.h>

static void print_line(int line_class, const char *message) { printf("  [%d] %s\n", line_class, message); }

static HMODULE map_image(const wchar_t *dir, const wchar_t *name) {
    wchar_t path[1000];
    HMODULE module;
    _snwprintf_s(path, 1000, _TRUNCATE, L"%s\\%s", dir, name);
    module = LoadLibraryExW(path, NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (!module) wprintf(L"cannot map %s (error %lu)\n", path, GetLastError());
    return module;
}

int wmain(int argc, wchar_t **argv) {
    unsigned i, missing_required = 0;
    int overlay, reflection;
    if (argc < 2) { puts("usage: harness <directory holding engine_x64_rwdi.dll>"); return 2; }
    if (!map_image(argv[1], L"engine_core_x64_rwdi.dll") || !map_image(argv[1], L"engine_x64_rwdi.dll")) return 2;
    xl_set_sink(print_line);
    if (!xe_bind()) { puts("engine modules not bound"); return 1; }
    printf("exports: %u bound, %u missing\n", (unsigned)XB_COUNT - g_eng.missing, g_eng.missing);
    for (i = 0; i < XB_COUNT; ++i)
        if (!g_eng.fn[i]) { printf("  missing (%s): %s\n", xe_group_name(xe_group(i)), xe_symbol(i)); missing_required++; }
    for (i = 0; i < XG_COUNT; ++i) printf("group %-24s %s\n", xe_group_name((int)i), g_eng.group_ok[i] ? "ok" : "OFF");
    xr_init();
    reflection = xr_ready();
    overlay = xo_init();
    printf("reflection reader: %s (field range slot %d)\n", reflection ? "ok" : "OFF", xr_range_slot());
    printf("overlay renderer:  %s%s%s (draw slot %d)\n", overlay ? "ok" : "OFF", overlay ? "" : ": ", overlay ? "" : xo_unavailable_reason(), xo_draw_slot());
    return overlay && reflection && xr_range_slot() >= 0 ? 0 : 1;
}
