// SPDX-License-Identifier: MIT
/*
 * DLTBRuntimeBridge-Overlay: an overlay renderer and a game-reading API for script
 * hosts, as a companion module to DLTBRuntimeBridge.
 *
 * It patches nothing. It binds to functions the game's engine exports by name,
 * registers with the Bridge as an ordinary client to get a turn on the game's
 * update phase, and offers one exported function a script host binds to.
 */
#include "x_engine.h"
#include "x_gui.h"
#include "x_log.h"
#include "x_map.h"
#include "x_overlay.h"
#include "x_rtti.h"
#include "x_script.h"
#include "x_store.h"
#include "x_version.h"
#include "x_world.h"
#include "x_zone.h"
#include "../include/DLTBOverlayAPI.h"
#include "../third_party/DLTBRuntimeBridgeAPI3.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EXT_CLIENT_VERSION (XO_VERSION_MAJOR * 10000 + XO_VERSION_MINOR * 100 + XO_VERSION_PATCH)
#define EXT_STALL_MS 2000      /* a scheduled update that has not run for this long is asked for again */
#define EXT_IDLE_MS 300        /* no update for this long: the background tick keeps overlays attached */
#define EXT_BACKGROUND_MS 33

static HMODULE g_module;
static HANDLE g_stop;
static wchar_t g_dir[600], g_ini[700];
static const dltb_api *g_api;
static dltb_client g_client;
static dltb_task g_task;
static volatile LONG g_chain, g_ready;
static volatile LONG64 g_last_update_ms;
static uint32_t g_tick;
static int g_background_tick = 1, g_dump_key, g_dump_key_down;

static void bridge_sink(int line_class, const char *message) {
    if (g_api && g_client.id && g_api->log && g_api->log->write) g_api->log->write(g_client, (dltb_log_class)line_class, message);
}

/* ---- configuration ------------------------------------------------------ */

static void ini_text(const wchar_t *section, const wchar_t *key, const char *fallback, char *out, int cap) {
    wchar_t wide[400], wfallback[200];
    MultiByteToWideChar(CP_UTF8, 0, fallback, -1, wfallback, 200);
    GetPrivateProfileStringW(section, key, wfallback, wide, 400, g_ini);
    if (!WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, cap, NULL, NULL)) strncpy_s(out, (size_t)cap, fallback, _TRUNCATE);
}

static void trim(char *s) {
    size_t n = strlen(s), start = 0;
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r')) s[--n] = 0;
    while (s[start] == ' ' || s[start] == '\t') start++;
    if (start) memmove(s, s + start, n - start + 1);
}

static void load_configuration(void) {
    char text[400], map_effect[64], map_text_effect[64];
    float extents[4] = {-1100.0f, -1200.0f, 1600.0f, 1500.0f}, rotation = -90.0f, icon_scale = 0.0f;
    static wchar_t section[8192];
    const wchar_t *entry;
    /* the shipped map; a level that states other values needs them here (see docs) */
    ini_text(L"map", L"extents", "", text, sizeof text);
    if (text[0] && sscanf_s(text, "%f , %f , %f , %f", &extents[0], &extents[1], &extents[2], &extents[3]) != 4)
        xl_log(XL_WARN, "ini: [map] extents needs four numbers (xmin, zmin, xmax, zmax); keeping the default");
    ini_text(L"map", L"rotation", "", text, sizeof text);
    if (text[0]) rotation = (float)atof(text);
    ini_text(L"map", L"icon_scale", "auto", text, sizeof text);
    if (text[0] && strcmp(text, "auto") != 0) icon_scale = (float)atof(text);
    if (!(extents[2] > extents[0]) || !(extents[3] > extents[1])) {
        xl_log(XL_WARN, "ini: [map] extents must have max above min; keeping the default");
        extents[0] = -1100.0f; extents[1] = -1200.0f; extents[2] = 1600.0f; extents[3] = 1500.0f;
    }
    xsc_map_config(extents, rotation, icon_scale);
    ini_text(L"map", L"icons_element", "Menu3dMapLayer/locations", text, sizeof text);
    xm_set_source(text);

    /* What the game itself draws its map with: icons with "mapicon", the names printed on the map with
       "mapicon2" (gui/materials/effects). Both put what they draw into the texture the 3D map wears. */
    ini_text(L"map", L"effect", "mapicon", map_effect, sizeof map_effect);
    ini_text(L"map", L"text_effect", "mapicon2", map_text_effect, sizeof map_text_effect);
    if (strcmp(map_effect, "none") == 0) map_effect[0] = 0;
    if (strcmp(map_text_effect, "none") == 0) map_text_effect[0] = 0;
    if (!xo_define_anchor("map", text, XO_PROJECT_MAP, map_effect, map_text_effect)) {
        xl_log(XL_WARN, "ini: [map] icons_element, effect or text_effect is too long; using the defaults");
        xo_define_anchor("map", "Menu3dMapLayer/locations", XO_PROJECT_MAP, "mapicon", "mapicon2");
    }
    xo_define_anchor("map_screen", "Menu3dMap", XO_PROJECT_MAP_SCREEN, NULL, NULL);
    xo_define_anchor("map_ui", "Menu3dMap", XO_PROJECT_NONE, NULL, NULL);
    xo_define_anchor("inventory", "MenuInventory", XO_PROJECT_NONE, NULL, NULL);
    xo_define_anchor("stash", "MenuStash", XO_PROJECT_NONE, NULL, NULL);
    xo_define_anchor("collectables", "MenuCollectables", XO_PROJECT_NONE, NULL, NULL);
    xo_define_anchor("hud", "hud_screen", XO_PROJECT_CAMERA, NULL, NULL);
    /* [anchors]  name = element path [, projection [, effect [, text effect]]] */
    if (GetPrivateProfileSectionW(L"anchors", section, 8192, g_ini)) {
        for (entry = section; *entry; entry += wcslen(entry) + 1) {
            char line[400], *value, *projection, *effect = NULL, *text_effect = NULL;
            int mode = XO_PROJECT_NONE;
            if (!WideCharToMultiByte(CP_UTF8, 0, entry, -1, line, sizeof line, NULL, NULL)) continue;
            value = strchr(line, '=');
            if (!value || line[0] == ';' || line[0] == '#') continue;
            *value++ = 0;
            projection = strchr(value, ',');
            if (projection) {
                *projection++ = 0;
                effect = strchr(projection, ',');
                if (effect) {
                    *effect++ = 0;
                    text_effect = strchr(effect, ',');
                    if (text_effect) { *text_effect++ = 0; trim(text_effect); }
                    trim(effect);
                }
                trim(projection);
                mode = xo_projection_from_name(projection);
            }
            trim(line); trim(value);
            if (mode < 0 || !xo_define_anchor(line, value, mode, effect, text_effect)) xl_log(XL_WARN, "ini: [anchors] %s is not a usable anchor", line);
            else xl_log(XL_INFO, "anchor %s = %s (%s%s%s)", line, value, xo_projection_name(mode), effect && effect[0] ? ", effect " : "", effect ? effect : "");
        }
    }
    g_background_tick = (int)GetPrivateProfileIntW(L"overlay", L"background_tick", 1, g_ini);
    g_dump_key = (int)GetPrivateProfileIntW(L"debug", L"dump_key", 0, g_ini);
}

/* ---- ticking ------------------------------------------------------------ */

static void inspector_key(void) {
    int down;
    if (!g_dump_key) return;
    down = (GetAsyncKeyState(g_dump_key) & 0x8000) != 0;
    if (down && !g_dump_key_down && xg_ready() && xg_lock()) {
        wchar_t path[700];
        int nodes;
        _snwprintf_s(path, 700, _TRUNCATE, L"%s\\DLTBRuntimeBridge-Overlay.gui.txt", g_dir);
        __try { nodes = xg_dump(path, NULL, 6); } __except (EXCEPTION_EXECUTE_HANDLER) { nodes = -1; }
        xg_unlock();
        xl_log(nodes >= 0 ? XL_INFO : XL_WARN, nodes >= 0 ? "inspector: wrote %d element(s) to DLTBRuntimeBridge-Overlay.gui.txt" : "inspector: the dump failed (%d)", nodes);
    }
    g_dump_key_down = down;
}

/* The update-phase tick does everything; the background tick only keeps
   overlays attached and the map projection current, and runs no script. */
static void ext_tick(int in_update_phase) {
    double now = xsc_clock();
    xsc_enter();
    g_tick++;
    if (in_update_phase) xr_begin_tick(g_tick);
    inspector_key();
    xo_tick(g_tick);
    xst_flush_due(now, 5.0);
    xsc_leave();
    /* Outside the lock: the host takes its own lock before running a script, and a script
       calling back in takes ours. One order only, host then module. */
    if (in_update_phase) xsc_tick(g_tick, now);
}

static void schedule_update(LONG chain);

static void on_update(dltb_scope scope, void *context) {
    LONG chain = (LONG)(intptr_t)context;
    (void)scope;
    InterlockedExchange64(&g_last_update_ms, (LONG64)GetTickCount64());
    ext_tick(1);
    /* one live chain: a task from a chain the watchdog has since replaced ends here */
    if (chain == g_chain && WaitForSingleObject(g_stop, 0) == WAIT_TIMEOUT) schedule_update(chain);
}

static void schedule_update(LONG chain) {
    dltb_task task;
    task.id = 0;
    if (g_api->scope->schedule(g_client, on_update, (void *)(intptr_t)chain, &task) == DLTB_OK) g_task = task;
}

static int connect_to_bridge(void) {
    static const char *const required[] = {"operation:client.unregister_client", "operation:client.report_loaded", "operation:log.write",
                                           "operation:scope.schedule", NULL};
    HMODULE bridge = GetModuleHandleW(L"DLTBRuntimeBridge.asi");
    dltb_get_api3_fn get_api;
    dltb_manifest manifest;
    const dltb_api *api;
    if (!bridge) return 0;
    get_api = (dltb_get_api3_fn)(void *)GetProcAddress(bridge, "DLTBBridgeGetAPI3");
    if (!get_api || !(api = get_api(DLTB_API3_ABI)) || !api->build || !api->build->verified || !api->client || !api->scope || !api->log) return 0;
    memset(&manifest, 0, sizeof manifest);
    manifest.struct_bytes = sizeof manifest;
    manifest.name = "DLTBRuntimeBridgeOverlay"; /* no hyphen: every client the Bridge is known to accept has a plain name */
    manifest.client_version = EXT_CLIENT_VERSION;
    manifest.min_abi = DLTB_API3_ABI;
    manifest.requires = required;
    if (api->client->register_client(&manifest, &g_client) != DLTB_OK) return 0;
    g_api = api;
    return 1;
}

static DWORD WINAPI worker_thread(LPVOID unused) {
    char dir_utf8[1400], summary[128];
    wchar_t path[700];
    (void)unused;
    _snwprintf_s(path, 700, _TRUNCATE, L"%s\\DLTBRuntimeBridge-Overlay.log", g_dir);
    xl_open(path);
    {
        /* which program this is: the folder's modules are loaded by more than the game proper */
        wchar_t exe[600];
        char exe_utf8[700] = "?";
        DWORD got = GetModuleFileNameW(NULL, exe, 600);
        const wchar_t *name = exe;
        if (got && got < 600) {
            const wchar_t *slash = wcsrchr(exe, L'\\');
            if (slash) name = slash + 1;
            WideCharToMultiByte(CP_UTF8, 0, name, -1, exe_utf8, sizeof exe_utf8, NULL, NULL);
        }
        xl_log(XL_INFO, "DLTBRuntimeBridge-Overlay %s starting in %s", xsc_api()->version, exe_utf8);
    }
    _snwprintf_s(g_ini, 700, _TRUNCATE, L"%s\\DLTBRuntimeBridge-Overlay.ini", g_dir);
    if (!GetPrivateProfileIntW(L"overlay", L"enabled", 1, g_ini)) {
        xl_log(XL_INFO, "disabled in the INI ([overlay] enabled = 0); nothing is bound");
        return 0;
    }
    _snwprintf_s(path, 700, _TRUNCATE, L"%s\\DLTBRuntimeBridge-Overlay", g_dir);
    {
        /* up to 0.1.0 the module had another name; what scripts stored then moves along, once */
        wchar_t old_dir[700];
        _snwprintf_s(old_dir, 700, _TRUNCATE, L"%s\\DLTBRuntimeBridgeExt", g_dir);
        if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES && GetFileAttributesW(old_dir) != INVALID_FILE_ATTRIBUTES) {
            if (MoveFileW(old_dir, path)) xl_log(XL_INFO, "moved the stores of DLTBRuntimeBridgeExt to DLTBRuntimeBridge-Overlay");
            else xl_log(XL_WARN, "could not move the stores of DLTBRuntimeBridgeExt (error %lu)", GetLastError());
        }
    }
    CreateDirectoryW(path, NULL);
    WideCharToMultiByte(CP_UTF8, 0, path, -1, dir_utf8, sizeof dir_utf8, NULL, NULL);
    xst_set_dir(dir_utf8);
    xsc_set_paths(g_dir);

    /* the engine is loaded by the game after ASI modules are */
    while (!GetModuleHandleW(L"engine_x64_rwdi.dll") || !GetModuleHandleW(L"engine_core_x64_rwdi.dll") || !GetModuleHandleW(L"gamedll_ph_x64_rwdi.dll")) {
        if (WaitForSingleObject(g_stop, 250) != WAIT_TIMEOUT) return 0;
    }
    if (!xe_bind()) { xl_log(XL_ERROR, "the game's engine modules could not be bound; nothing is available"); return 0; }
    if (g_eng.missing) {
        unsigned i, said = 0;
        for (i = 0; i < XB_COUNT && said < 12; ++i)
            if (!g_eng.fn[i]) { xl_log(XL_WARN, "missing engine export (%s): %s", xe_group_name(xe_group(i)), xe_symbol(i)); said++; }
        xl_log(XL_WARN, "%u engine export(s) are missing in this game build; the parts that need them are switched off", g_eng.missing);
    }
    xr_init();
    if (!xz_init(GetModuleHandleW(L"gamedll_ph_x64_rwdi.dll"))) xl_log(XL_WARN, "zone progress is off: %s", xz_unavailable_reason());
    if (!xo_init()) xl_log(XL_WARN, "overlay renderer unavailable: %s", xo_unavailable_reason());
    load_configuration();
    InterlockedExchange(&g_ready, 1);
    xl_log(XL_INFO, "ready: overlay %s, gui %s, reflection %s, world search %s, zone progress %s", xo_available() ? "on" : "off", g_eng.group_ok[XG_GUI] ? "on" : "off",
           xr_ready() ? "on" : "off", xw_ready() ? "on" : "off", xz_ready() ? "on" : "off");

    while (!connect_to_bridge()) {
        if (WaitForSingleObject(g_stop, 500) != WAIT_TIMEOUT) return 0;
    }
    xsc_set_bridge(g_api, g_client.id);
    xl_set_sink(bridge_sink);
    _snprintf_s(summary, sizeof summary, _TRUNCATE, "overlay %s, game reading %s", xo_available() ? "on" : "off", xr_ready() ? "on" : "off");
    g_api->client->report_loaded(g_client, summary);
    xl_log(XL_INFO, "registered with DLTBRuntimeBridge %s (game %s)", g_api->build->bridge_version, g_api->build->game_version);

    InterlockedExchange64(&g_last_update_ms, (LONG64)GetTickCount64());
    schedule_update(g_chain);
    while (WaitForSingleObject(g_stop, EXT_BACKGROUND_MS) == WAIT_TIMEOUT) {
        LONG64 idle = (LONG64)GetTickCount64() - InterlockedCompareExchange64(&g_last_update_ms, 0, 0);
        static LONG64 last_ask;
        if (idle >= EXT_STALL_MS && (LONG64)GetTickCount64() - last_ask >= EXT_STALL_MS) {
            /* The Bridge drops a queued task across a level change and refuses one when its queue is
               full; either way nobody runs. Withdraw the old request and make a new one. */
            last_ask = (LONG64)GetTickCount64();
            if (g_task.id && g_api->scope->cancel) g_api->scope->cancel(g_client, g_task);
            schedule_update(InterlockedIncrement(&g_chain));
        }
        /* A paused game runs no update phase, and a pause is when the map is open. */
        if (idle >= EXT_IDLE_MS && g_background_tick) ext_tick(0);
    }
    return 0;
}

__declspec(dllexport) const dltbx_script_api *DLTBOverlayGetScriptAPI(uint32_t abi) {
    if (abi != DLTBX_SCRIPT_ABI || !InterlockedCompareExchange(&g_ready, 0, 0)) return NULL;
    return xsc_api();
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        wchar_t *slash;
        HANDLE thread;
        g_module = instance;
        DisableThreadLibraryCalls(instance);
        GetModuleFileNameW(instance, g_dir, 600);
        slash = wcsrchr(g_dir, L'\\');
        if (slash) *slash = 0;
        xsc_init();
        g_stop = CreateEventW(NULL, TRUE, FALSE, NULL);
        thread = CreateThread(NULL, 0, worker_thread, NULL, 0, NULL);
        if (thread) CloseHandle(thread);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_stop) SetEvent(g_stop);
    }
    return TRUE;
}
