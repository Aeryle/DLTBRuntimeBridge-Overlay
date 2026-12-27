// SPDX-License-Identifier: MIT
/*
 * Offline check against a real game build, without running the game.
 *
 *     harness.exe "<game>\ph_ft\work\bin\x64"
 *
 * Maps the engine and game DLLs as images only (no DllMain, no imports resolved, so no
 * game code runs and nothing is written), then runs the module's own start-up
 * checks against them: every export binding, the two places where a virtual
 * slot is read off the engine's code rather than assumed, and the pieces of
 * game code that vouch for the zone data (x_zone.c).
 * Exit code 0 when every part of the module would start.
 */
#include "../src/x_engine.h"
#include "../src/x_log.h"
#include "../src/x_overlay.h"
#include "../src/x_rtti.h"
#include "../src/x_world.h"
#include "../src/x_zone.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_line(int line_class, const char *message) { printf("  [%d] %s\n", line_class, message); }

static HMODULE map_image(const wchar_t *dir, const wchar_t *name) {
    wchar_t path[1000];
    HMODULE module;
    _snwprintf_s(path, 1000, _TRUNCATE, L"%s\\%s", dir, name);
    module = LoadLibraryExW(path, NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (!module) wprintf(L"cannot map %s (error %lu)\n", path, GetLastError());
    return module;
}

/* ---- the zone reader, against a zone of ours -----------------------------------------------------------------
   The game's code is mapped but no session exists, so this lays one out in memory the way that code reads it, points
   the game's global at it, and checks what x_zone.c makes of it. The game's own getter and its own region lookup run
   against the same memory, so the layout is not only ours to believe in. */

static int g_bad;
#define EXPECT(condition) do { if (!(condition)) { printf("  zone test failed, line %d: %s\n", __LINE__, #condition); g_bad++; } } while (0)
#define PUT(type, base, offset, value) (*(type *)((char *)(base) + (offset)) = (value))

static unsigned char yes(void) { return 1; }
static void *block(size_t bytes) { void *p = calloc(1, bytes); if (!p) exit(3); return p; }
static void vec(void *at, const void *data, uint32_t count) {
    PUT(uint64_t, at, 0, (uint64_t)(uintptr_t)data); PUT(uint32_t, at, 8, count); PUT(uint32_t, at, 12, count);
}
static const uint64_t *pooled(const char *text) { uint64_t *p = block(8); *p = x_ttl_view(text); return p; }

static int64_t whole(const dltbx_value *map, const char *key) { return xv_to_int(xv_get(map, key), -999); }

static int zone_test(HMODULE gamedll) {
    static void *vtable[0x120];
    char *session = block(0x2000), *actors = block(0x2000), *player = block(0x3000), *spawner = block(0x1000), *names = block(0x400);
    char *threat = block(0x100), *squares = block(65536 * 20), *levels = block(2 * 0x20), *regions = block(2 * 40);
    char *sets[3], *records = block(4 * 0x100);
    void *list[1], *items[3][2];
    char *nodes[3], *entries[3];
    uint16_t *members = block(100 * 2);
    const char *name, *error = NULL;
    const x_vec3 here = {37.0f, 5.0f, -40.0f}, roof = {67.0f, 5.0f, -40.0f}, nowhere = {900.0f, 0.0f, 900.0f};
    const uint32_t own = 97u | 102u << 8;
    uintptr_t walk = 0, ctx = 0, recount = 0;
    dltbx_value v;
    const dltbx_value *q;
    x_arena arena;
    int32_t displacement, id = 0;
    unsigned i, k;
    memset(&arena, 0, sizeof arena);
    for (i = 0; i < xz_signature_count(); ++i) {
        uintptr_t found = xz_signature(i, &name);
        if (!strcmp(name, "walk")) walk = found;
        if (!strcmp(name, "ctx")) ctx = found;
        if (!strcmp(name, "regions")) recount = found;
    }
    (void)gamedll;
    EXPECT(!xz_progress(&here, &v, &arena, &error) && error && strstr(error, "no session"));
    for (i = 0; i < 0x120; ++i) vtable[i] = (void *)(uintptr_t)yes;
    PUT(void *, session, 0, vtable); PUT(void *, session, 0x138, actors); PUT(void *, actors, 0x15b0, player);
    PUT(void *, player, 0x29e0, spawner); PUT(void *, session, 0xe38, names); PUT(void *, session, 0xe40, threat);
    memcpy(&displacement, (void *)(ctx + 9), 4);
    *(void **)(ctx + 13 + displacement) = session;

    /* region ids 7, 8, 9 in a tree of lists */
    for (i = 0; i < 3; ++i) {
        entries[i] = block(0x40);
        PUT(int32_t, entries[i], 0x28, 7 + (int)i);
        PUT(const void *, entries[i], 0x30, pooled(i == 0 ? "Region_Farmlands" : i == 1 ? "Region_Old_Town" : "Region_Asylum"));
        nodes[i] = (char *)block(0x60) + 0x20;
        items[i][0] = entries[i];
        vec(nodes[i] - 0x20, items[i], 1);
    }
    PUT(void *, nodes[1], 0, nodes[0]); PUT(void *, nodes[1], 0x10, nodes[2]);
    PUT(void *, nodes[0], 8, nodes[1]); PUT(void *, nodes[2], 8, nodes[1]);
    list[0] = nodes[1];
    PUT(void *, names, 0x138, list);
    for (i = 0; i < 3; ++i) {
        /* the game's own lookup finds each name in what was just laid out */
        ((int32_t *(*)(void *, int32_t *, const void *))walk)(list, &id, *(void **)(entries[i] + 0x30));
        EXPECT(id == 7 + (int)i);
    }

    /* Old Town is region 8: 100 squares, 40 cleared, reclaimed above 0.44 */
    PUT(int32_t, regions, 0, 7);
    PUT(int32_t, regions + 40, 0, 8); PUT(uint16_t, regions + 40, 8, 60); PUT(uint16_t, regions + 40, 0xa, 40); PUT(uint16_t, regions + 40, 0xc, 100);
    vec(regions + 40 + 0x18, members, 100);
    vec(spawner + 0xb0, regions, 2);
    PUT(uint64_t, levels, 0, *(uint64_t *)(entries[0] + 0x30));
    PUT(uint64_t, levels + 0x20, 0, *(uint64_t *)(entries[1] + 0x30));
    PUT(float, levels + 0x20, 8, 0.11f); PUT(float, levels + 0x20, 12, 0.22f); PUT(float, levels + 0x20, 16, 0.33f); PUT(float, levels + 0x20, 20, 0.44f);
    PUT(float, levels + 0x20, 24, 1.0f); PUT(int32_t, levels + 0x20, 0x1c, 3);
    vec(threat + 0x40, levels, 2);

    /* the square at `here`: 10 alive at most, 3 dead, 7 alive; 0.75 of them must die, so 8, so 5 more */
    PUT(int8_t, spawner, 0x88, -100); PUT(int8_t, spawner, 0x8a, -100); PUT(void *, spawner, 0xa0, squares);
    PUT(float, spawner, 0xd0, 0.75f); PUT(char, spawner, 0xd5, 1);
    PUT(int32_t, squares + own * 20, 0, 8); PUT(char, squares + own * 20, 4, 1); PUT(char, squares + own * 20, 8, 2);
    PUT(uint16_t, squares + own * 20, 0xa, 10); PUT(uint16_t, squares + own * 20, 0xc, 3);
    PUT(uint16_t, squares + own * 20, 0xe, 7); PUT(uint16_t, squares + own * 20, 0x10, 3);

    /* two sets of records: one alive here, one dead here, one alive 45 m away, one not in the world */
    sets[0] = block(0x200); sets[1] = block(0x200); sets[2] = block(0x200);
    for (k = 0; k < 4; ++k) {
        char *r = records + k * 0x100;
        x_vec3 at = here;
        if (k == 2) at.x += 45.0f;
        *(x_vec3 *)r = at; at.x += 1.0f; *(x_vec3 *)(r + 0xc) = at;
        r[0xf8] = (char)(k == 0 || k == 2);
        r[0xf7] = (char)(k == 1);
    }
    PUT(void *, sets[0], 0x58, records); PUT(uint32_t, sets[0], 0x60, 2);
    PUT(uint64_t, sets[2], 0x58, (uint64_t)(uintptr_t)(records + 0x200) | 3ull << 56); /* a count in the pointer's top byte */
    PUT(void *, sets[1] + 0x128, 0, sets[0] + 0x128); PUT(void *, sets[1] + 0x128, 0x10, sets[2] + 0x128);
    PUT(void *, spawner, 0x60, sets[1] + 0x128);

    EXPECT(xz_progress(&here, &v, &arena, &error));
    EXPECT(!strcmp(xv_to_str(xv_get(&v, "region"), ""), "Region_Old_Town"));
    EXPECT(whole(&v, "squares") == 100 && whole(&v, "cleared") == 40 && whole(&v, "visited") == 60 && whole(&v, "level") == 3);
    EXPECT(whole(&v, "squares_left") == 5 && !xv_to_bool(xv_get(&v, "reclaimed"), 1) && whole(&v, "kills") == 0);
    q = xv_get(&v, "square");
    EXPECT(q && whole(q, "id") == own && whole(q, "most") == 10 && whole(q, "killed") == 3 && whole(q, "alive") == 7 && whole(q, "kills_left") == 5);

    /* two die */
    PUT(uint16_t, squares + own * 20, 0x10, 5); PUT(uint16_t, squares + own * 20, 0xc, 5); PUT(uint16_t, squares + own * 20, 0xe, 5);
    EXPECT(xz_progress(&here, &v, &arena, &error) && whole(&v, "kills") == 2 && whole(xv_get(&v, "square"), "kills_left") == 3);
    /* two squares on, where nothing is counted: still the same zone, no square, and walking there is not a kill */
    EXPECT(xz_progress(&roof, &v, &arena, &error) && whole(&v, "squares") == 100 && !xv_get(&v, "square") && whole(&v, "kills") == 2);
    EXPECT(xz_progress(&nowhere, &v, &arena, &error) && v.type == DLTBX_NIL);

    /* The enemies need the world search for what is in the world; with no level that fails, and says so. */
    EXPECT(!xz_enemies(&here, 20.0f, &v, &arena, &error) && error && strstr(error, "no level"));

    /* The game's own recount of a zone, on the same memory: 45 of its squares have nobody left alive, and the first
       flips to cleared exactly when the number of dead we ask for is reached. */
    PUT(void *, spawner, 0x90, block(65536 / 8)); /* the recount also keeps a bit per square */
    for (i = 0; i < 100; ++i) {
        char *s = squares + (own + i) * 20;
        members[i] = (uint16_t)(own + i);
        PUT(int32_t, s, 0, 8); PUT(char, s, 4, 1); PUT(char, s, 8, 2);
        PUT(uint16_t, s, 0xa, 10); PUT(uint16_t, s, 0xc, i && i < 45 ? 10 : 0);
    }
    for (k = 0; k <= 10; ++k) {
        int left;
        PUT(uint16_t, squares + own * 20, 0xc, (uint16_t)k);
        PUT(char, squares + own * 20, 8, 2);
        EXPECT(xz_progress(&here, &v, &arena, &error));
        left = (int)whole(xv_get(&v, "square"), "kills_left");
        ((void (*)(void *, int32_t, unsigned char))recount)(spawner + 0x88, 8, 1);
        EXPECT(xz_progress(&here, &v, &arena, &error));
        EXPECT(whole(&v, "visited") == 100 && whole(&v, "cleared") == (left ? 44 : 45));
        EXPECT(!strcmp(xv_to_str(xv_get(xv_get(&v, "square"), "state"), ""), left ? "active" : "cleared"));
        EXPECT(*(float *)(regions + 40 + 0x10) == (float)(left ? 44 : 45) / 100.0f);
    }

    /* a zone whose numbers do not add up is refused, not shown */
    PUT(uint16_t, regions + 40, 0xc, 99);
    EXPECT(!xz_progress(&here, &v, &arena, &error) && error && strstr(error, "as expected"));
    PUT(char, spawner, 0xd5, 0);
    EXPECT(!xz_progress(&here, &v, &arena, &error) && error && strstr(error, "only Restored Land"));
    *(void **)(ctx + 13 + displacement) = NULL;
    xa_free(&arena);
    printf("zone arithmetic:   %s\n", g_bad ? "WRONG" : "ok");
    return !g_bad;
}

int wmain(int argc, wchar_t **argv) {
    unsigned i, missing_required = 0;
    int overlay, reflection, zones;
    HMODULE gamedll;
    setvbuf(stdout, NULL, _IONBF, 0); /* a crash must not swallow what led to it */
    if (argc < 2) { puts("usage: harness <directory holding engine_x64_rwdi.dll>"); return 2; }
    if (!map_image(argv[1], L"engine_core_x64_rwdi.dll") || !map_image(argv[1], L"engine_x64_rwdi.dll")) return 2;
    if (!(gamedll = map_image(argv[1], L"gamedll_ph_x64_rwdi.dll"))) return 2;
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
    zones = xz_init(gamedll);
    for (i = 0; i < xz_signature_count(); ++i) {
        const char *name;
        uintptr_t found = xz_signature(i, &name);
        if (found) printf("  zone code %-10s at 0x%llx\n", name, (unsigned long long)(found - (uintptr_t)gamedll));
    }
    printf("world search:      %s\n", xw_ready() ? "ok" : "OFF");
    printf("zone progress:     %s%s%s\n", zones ? "ok" : "OFF", zones ? "" : ": ", xz_unavailable_reason());
    if (zones) zones = zone_test(gamedll);
    return overlay && reflection && xr_range_slot() >= 0 && xw_ready() && zones ? 0 : 1;
}
