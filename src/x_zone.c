// SPDX-License-Identifier: MIT
#include "x_zone.h"
#include "x_log.h"
#include "x_ttl.h"
#include "x_world.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/* The game's own code, as bytes: "??" where the build decides (addresses, call targets). The number is where build
   26402545 has it, tried first; otherwise the code section is searched. Each comment says what the piece vouches for. */
typedef struct signature { const char *name; uint32_t rva; const char *bytes; } signature;
static const signature g_signatures[] = {
    /* the session global; local player = [[session + 0x138] + 0x15b0] */
    {"ctx", 0x15bdcc0,
     "40 53 48 83 ec 20 48 8b 1d ?? ?? ?? ?? 48 8b cb 48 8b 03 ff 90 50 08 00 00 84 c0 74 14 48 8b 83 38 01 00 00 "
     "48 8b 80 b0 15 00 00"},
    /* spawn system = [local player + 0x29e0] */
    {"spawner", 0x15c33e0,
     "40 53 48 83 ec 20 48 8b 89 e0 29 00 00 8b da 48 85 c9 74 14 e8 ?? ?? ?? ?? 8b d3 48 8b c8"},
    /* square grid = spawn system + 0x88 */
    {"grid", 0x39f680,
     "48 8d 81 88 00 00 00 c3"},
    /* records at set + 0x58, 0x100 bytes each; origin bytes at + 0x88 and + 0x8a, squares at + 0xa0, 20 bytes each; the square size */
    {"square", 0x21469e5,
     "48 8b 7a 58 4c 8b d1 41 8b f0 4c 8b fa 49 b8 ff ff ff ff ff ff 00 00 8b c6 48 c1 e0 08 49 23 f8 48 03 f8 41 "
     "0f b6 e9 0f be 81 8a 00 00 00 f2 0f 10 1f f3 0f 10 4f 08 f3 0f 59 0d ?? ?? ?? ?? 66 0f 6e c0 0f 5b c0 f2 0f "
     "11 5c 24 30 f3 0f 59 1d ?? ?? ?? ?? f3 0f 5c c8 f3 0f 2c c1 0f b6 d0 0f be 81 88 00 00 00 66 0f 6e c0 0f 5b "
     "c0 f3 0f 5c d8 f3 0f 2c c3 0f b6 c8 49 8b 82 a0 00 00 00 48 c1 e1 08 49 23 c0 48 0b d1 48 8d 0c 92 80 7c 88 "
     "04 00 48 8d 1c 88"},
    /* square: region id at + 0, in use at + 4 */
    {"cell", 0x2146a81,
     "49 8d 8a c0 00 00 00 48 8b d3 e8 ?? ?? ?? ?? 80 7b 04 00 0f 84 ?? ?? ?? ?? 41 80 bf 1c 01 00 00 00"},
    /* square: alive now + 0xe, most alive + 0xa, dead now + 0x10; record: dead + 0xf7, alive + 0xf8 */
    {"flags", 0x2146ac3,
     "0f 84 ?? ?? ?? ?? 80 bf f8 00 00 00 00 75 48 66 ff 43 0e b9 0a 00 00 00 0f b7 43 0e ba 0e 00 00 00 66 39 43 "
     "0a 0f 42 ca 0f b7 04 19 66 89 43 0a 80 bf f7 00 00 00 00 c6 87 f8 00 00 00 01 74 17 0f b7 43 10 66 85 c0 74 "
     "07 66 ff c8 66 89 43 10 c6 87 f7 00 00 00 00"},
    /* regions at grid + 0x28, 40 bytes each; their squares at + 0x18 */
    {"regions", 0x2147240,
     "48 89 5c 24 18 89 54 24 10 55 56 57 48 83 ec 20 48 8d 59 28 41 0f b6 f0 48 8b f9 4c 8d 44 24 48 48 8b cb 48 "
     "8d 54 24 40 e8 ?? ?? ?? ?? 0f b6 43 07 84 c0 75 05 8b 43 08 eb 05 fe c8 0f b6 c0 48 8d 0c 80 48 bd ff ff ff "
     "ff ff ff 00 00 48 8b 03 48 23 c5 48 8d 0c c8 48 8b 44 24 40 48 3b c1 0f 84 ?? ?? ?? ?? 33 c9 89 48 08 48 8b "
     "50 18 48 8b ca 48 c1 ea 30 66 c1 ea 08 48 23 cd 84 d2 75 05 8b 50 20 eb 05 fe ca 0f b6 d2 48 8d 14 51 48 3b "
     "ca 0f 84 ?? ?? ?? ??"},
    /* square: state + 8, most dead + 0xc; share needed at grid + 0x48; region: visited + 8, cleared + 0xa */
    {"update", 0x21472e0,
     "0f b7 19 4c 8b 4f 18 44 8b d3 4c 23 cd 4c 8d 1c 9b 43 80 7c 99 04 00 0f 84 ?? ?? ?? ?? 43 80 7c 99 08 00 74 "
     "45 40 84 f6 74 30 47 0f b7 44 99 0c 66 41 0f 6e c8 47 0f b7 44 99 0a 0f 5b c9 66 41 0f 6e c0 0f 5b c0 f3 0f "
     "59 47 48 0f 2f c8 41 0f 92 c0 41 fe c0 47 88 44 99 08 66 ff 40 08 43 80 7c 99 08 01 75 04 66 ff 40 0a"},
    /* region: squares in all + 0xc, share cleared + 0x10 */
    {"ratio", 0x214739a,
     "0f b7 50 0c 66 85 d2 74 3b 66 83 78 08 00 76 34 0f b7 48 0a f3 0f 10 50 10 66 0f 6e c2 0f 5b c0 66 0f 6e c9 "
     "0f 5b c9 f3 0f 5e c8 0f 2e d1 f3 0f 11 48 10"},
    /* record sets: a tree rooted at spawn system + 0x60 */
    {"sets", 0x2134237,
     "49 8b 75 60 48 8d 8d 28 01 00 00 49 23 c6"},
    /* a set starts 0x128 before its tree node; record count at + 0x5f / + 0x60 */
    {"sets2", 0x2134310,
     "4c 8d be d8 fe ff ff 41 0f b6 47 5f 49 8d 7f 60 48 89 7d 88 84 c0 75 04 8b 07 eb 09 fe c8 48 89 7d 88 0f b6 "
     "c0"},
    /* counting is on at spawn system + 0xd5 */
    {"enabled", 0x2134c97,
     "45 88 88 f6 00 00 00 45 38 ae d5 00 00 00 74 71 48 8b 8d b0 0d 00 00 48 8b 01"},
    /* threat levels = [session + 0xe40] */
    {"threatsys", 0x1837350,
     "40 53 48 83 ec 20 48 8b d9 e8 ?? ?? ?? ?? 48 8b 5b 60 48 8b 88 40 0e 00 00 48 85 c9 74 13"},
    /* their table at + 0x40, 0x20 bytes each: address of the name, five limits from + 8, level at + 0x1c */
    {"threat", 0x14d2acf,
     "48 8b 41 40 48 8b f1 48 8b d8 48 b9 ff ff ff ff ff ff 00 00 48 c1 e8 30 48 23 d9 66 c1 e8 08 84 c0 75 05 8b "
     "46 48 eb 05 fe c8 0f b6 c0 8b f8 48 c1 e7 05 48 03 fb 48 3b df 74 49 0f 29 74 24 20 0f 57 f6 48 8b 13 48 8b "
     "ce e8 ?? ?? ?? ?? 0f 2f c6 72 16 33 c0 48 8d 4b 08 0f 2f 01 76 10 ff c0 48 83 c1 04 83 f8 05 72 f0 b8 ff ff "
     "ff ff 3b 43 1c 74 03 89 43 1c"},
    /* region names = [session + 0xe38] */
    {"names", 0x14ba93d,
     "e8 ?? ?? ?? ?? 48 8b f8 48 85 c0 0f 84 ?? ?? ?? ?? 4c 8b 80 38 0e 00 00 4d 85 c0 0f 84 ?? ?? ?? ?? 48 8b 0b"},
    /* their list at + 0x138 */
    {"names2", 0x14ba99e,
     "49 8b 88 38 01 00 00 48 85 c9 74 0f 4c 8b c3 48 8d 54 24 40"},
    /* address of the region's name + 0x30 to its id + 0x28: a tree of lists */
    {"walk", 0x1aaeaa0,
     "48 8b 01 4c 8b d2 48 85 c0 0f 84 ?? ?? ?? ?? 4c 8b 08 4d 85 c9 74 17 66 0f 1f 84 00 00 00 00 00 49 8b 09 49 "
     "8b c1 4c 8b c9 48 85 c9 75 f2 48 85 c0 0f 84 ?? ?? ?? ?? 49 bb ff ff ff ff ff ff 00 00 48 8b 50 e0 48 8b ca "
     "48 c1 ea 30 66 c1 ea 08 49 23 cb 84 d2 75 05 8b 50 e8 eb 05 fe ca 0f b6 d2 48 8d 14 d1 48 3b ca 74 18 66 0f "
     "1f 44 00 00 4c 8b 09 4d 39 41 30 74 6d 48 83 c1 08 48 3b ca 75 ee 48 8b 50 10 48 8b c8 48 85 d2 74 22 48 8b "
     "0a 48 8b c2 48 85 c9 74 39 0f 1f 80 00 00 00 00 48 8b 11 48 8b c1 48 8b ca 48 85 d2 75 f2 eb 22 48 8b 40 08 "
     "49 23 c3 74 19 0f 1f 80 00 00 00 00 48 3b 48 10 75 0c 48 8b c8 48 8b 40 08 49 23 c3 75 ee 48 85 c0 0f 85 ?? "
     "?? ?? ?? 41 c7 02 ff ff ff ff 49 8b c2 c3 41 8b 41 28 41 89 02 49 8b c2 c3"},
    /* an infected's type */
    {"type", 0xdd1ba0,
     "48 83 ec 28 48 81 c1 e8 05 00 00 e8 ?? ?? ?? ?? 0f b6 15 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 85 c0 74 10 "
     "48 8d 48 70 48 8b 40 70 48 83 c4 28 48 ff 60 50 48 83 c4 28 c3"},
};
enum { SIGNATURES = sizeof g_signatures / sizeof g_signatures[0], MAX_BYTES = 320 };

static uintptr_t g_at[SIGNATURES];
static int g_ready;
static char g_reason[160] = "not started";
static void **g_session;                       /* the game's global */
static void *(*g_local_player)(void);            /* NULL while no session is being played */
static int (*g_type_of)(void *human_ai);
static float g_squares_per_metre;

int xz_ready(void) { return g_ready; }
const char *xz_unavailable_reason(void) { return g_ready ? "" : g_reason; }
unsigned xz_signature_count(void) { return SIGNATURES; }
uintptr_t xz_signature(unsigned index, const char **name) {
    if (index >= SIGNATURES) return 0;
    if (name) *name = g_signatures[index].name;
    return g_at[index];
}

static unsigned parse(const char *text, unsigned char *value, unsigned char *fixed) {
    unsigned n = 0;
    while (*text && n < MAX_BYTES) {
        unsigned byte = 0, i;
        fixed[n] = *text != '?';
        for (i = 0; i < 2; ++i, ++text) {
            char ch = *text;
            byte = byte << 4 | (unsigned)(ch >= 'a' ? ch - 'a' + 10 : ch >= '0' && ch <= '9' ? ch - '0' : 0);
        }
        value[n++] = (unsigned char)byte;
        while (*text == ' ') ++text;
    }
    return n;
}

static int matches(const unsigned char *at, const unsigned char *value, const unsigned char *fixed, unsigned n) {
    unsigned i;
    for (i = 0; i < n; ++i) if (fixed[i] && at[i] != value[i]) return 0;
    return 1;
}

static uintptr_t locate(const unsigned char *code, size_t size, const signature *s, uintptr_t base, unsigned *hits) {
    unsigned char value[MAX_BYTES], fixed[MAX_BYTES];
    unsigned n = parse(s->bytes, value, fixed);
    const unsigned char *hint = (const unsigned char *)base + s->rva, *p = code, *end = code + size - n, *found = NULL;
    *hits = 0;
    if (hint >= code && hint <= end && matches(hint, value, fixed, n)) { *hits = 1; return (uintptr_t)hint; }
    while (p <= end && (p = (const unsigned char *)memchr(p, value[0], (size_t)(end - p) + 1)) != NULL) {
        if (matches(p, value, fixed, n)) { found = p; if (++*hits > 1) return 0; }
        ++p;
    }
    return (uintptr_t)found;
}

static const unsigned char *at(const char *name) {
    unsigned i;
    for (i = 0; i < SIGNATURES; ++i) if (!strcmp(g_signatures[i].name, name)) return (const unsigned char *)g_at[i];
    return NULL;
}

/* The address an instruction names relative to its own end: the 4 bytes at `offset`, the instruction ending with them. */
static const void *relative(const unsigned char *code, unsigned offset) {
    int32_t displacement;
    memcpy(&displacement, code + offset, 4);
    return code + offset + 4 + displacement;
}

int xz_init(HMODULE gamedll) {
    const unsigned char *base = (const unsigned char *)gamedll;
    const IMAGE_NT_HEADERS *nt;
    const IMAGE_SECTION_HEADER *section;
    const unsigned char *code = NULL;
    size_t size = 0;
    unsigned i, offset;
    g_ready = 0;
    if (!base) { strcpy_s(g_reason, sizeof g_reason, "the game module is not loaded"); return 0; }
    nt = (const IMAGE_NT_HEADERS *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    section = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section)
        if (!memcmp(section->Name, ".text", 6)) { code = base + section->VirtualAddress; size = section->Misc.VirtualSize; }
    if (!code || size < MAX_BYTES) { strcpy_s(g_reason, sizeof g_reason, "the game module has no code section"); return 0; }
    for (i = 0; i < SIGNATURES; ++i) {
        unsigned hits;
        g_at[i] = locate(code, size, &g_signatures[i], (uintptr_t)base, &hits);
        if (!g_at[i]) {
            _snprintf_s(g_reason, sizeof g_reason, _TRUNCATE, "this game build is not known (code piece '%s' %s)", g_signatures[i].name,
                        hits ? "is there twice" : "is missing");
            return 0;
        }
    }
    g_session = (void **)relative(at("ctx"), 9);              /* mov rbx, [rip + d] at + 6 */
    g_local_player = (void *(*)(void))at("ctx");
    g_type_of = (int (*)(void *))at("type");
    /* the size of a square: the first mulss xmm1, [rip + d] in "square" */
    for (offset = 0; offset < 120; ++offset) if (!memcmp(at("square") + offset, "\xf3\x0f\x59\x0d", 4)) break;
    if (offset == 120) { strcpy_s(g_reason, sizeof g_reason, "the size of a square was not found"); return 0; }
    g_squares_per_metre = *(const float *)relative(at("square"), offset + 4);
    if (!(g_squares_per_metre > 0.01f && g_squares_per_metre < 1.0f)) { strcpy_s(g_reason, sizeof g_reason, "the size of a square makes no sense"); return 0; }
    g_ready = 1;
    return 1;
}

/* ---- the live structures -------------------------------------------------- */

typedef unsigned char u8;
#define AT(type, base, offset) (*(type const *)((const u8 *)(base) + (offset)))
#define LOW48(value) ((const u8 *)(uintptr_t)((value) & 0x0000FFFFFFFFFFFFull))
#define SQUARES 65536u

/* offsets within a square */
enum { SQ_BYTES = 20, SQ_REGION = 0, SQ_USED = 4, SQ_STATE = 8, SQ_PEAK_ALIVE = 0xa, SQ_PEAK_DEAD = 0xc, SQ_ALIVE = 0xe, SQ_DEAD = 0x10 };
/* offsets within a spawn record */
enum { RECORD_BYTES = 0x100, RECORD_POSITION = 0xc, RECORD_DEAD = 0xf7, RECORD_ALIVE = 0xf8 };

typedef struct zone_view { const u8 *session, *spawner, *squares; float share; } zone_view;

static int look(zone_view *v, const char **error) {
    const u8 *player;
    memset(v, 0, sizeof *v);
    if (!g_ready) { *error = g_reason; return 0; }
    v->session = (const u8 *)*g_session;
    player = v->session ? (const u8 *)g_local_player() : NULL;
    v->spawner = player ? AT(const u8 *, player, 0x29e0) : NULL;
    if (!v->spawner) { *error = "no session is being played"; return 0; }
    v->squares = LOW48(AT(uint64_t, v->spawner, 0xa0));
    v->share = AT(float, v->spawner, 0xd0);
    if (!AT(u8, v->spawner, 0xd5) || !v->squares) { *error = "zones are not counted here (only Restored Land counts them)"; return 0; }
    if (!(v->share > 0.0f && v->share <= 1.0f)) { *error = "the zone data does not look as expected"; return 0; }
    return 1;
}

/* the game's own arithmetic, truncations included */
static uint32_t square_index(const zone_view *v, float x, float z) {
    uint32_t cx = (u8)(int)(x * g_squares_per_metre - (float)AT(int8_t, v->spawner, 0x88));
    uint32_t cz = (u8)(int)(z * g_squares_per_metre - (float)AT(int8_t, v->spawner, 0x8a));
    return cz | cx << 8;
}

static const u8 *square(const zone_view *v, uint32_t index) { return v->squares + (size_t)index * SQ_BYTES; }

/* the least whole number of dead that clears a square with this many infected */
static int dead_needed(int peak, float share) {
    int n = 0;
    while (n < peak && (float)n < (float)peak * share) ++n;
    return n;
}

/* Region id -> the game's name for it, NULL when unknown. The game keeps one copy of each name and compares addresses. */
static const void *region_name(const zone_view *v, int32_t id) {
    const u8 *names = AT(const u8 *, v->session, 0xe38), *list = names ? AT(const u8 *, names, 0x138) : NULL;
    const u8 *stack[64], *node = list ? AT(const u8 *, list, 0) : NULL;
    int depth = 0, visited = 0;
    while ((node || depth) && visited < 1024) {
        x_ttl_vec items;
        const u8 *const *data;
        uint32_t n, i;
        if (node) {
            if (depth >= 64) return NULL;
            stack[depth++] = node;
            node = AT(const u8 *, node, 0);
            continue;
        }
        node = stack[--depth];
        ++visited;
        memcpy(&items, node - 0x20, sizeof items);
        data = (const u8 *const *)x_ttl_vec_data(&items);
        n = x_ttl_vec_size(&items);
        for (i = 0; i < n && i < 4096; ++i) if (data[i] && AT(int32_t, data[i], 0x28) == id) return AT(const void *, data[i], 0x30);
        node = AT(const u8 *, node, 0x10);
    }
    return NULL;
}

static const u8 *region_record(const zone_view *v, int32_t id) {
    x_ttl_vec regions;
    uint32_t n, i;
    memcpy(&regions, v->spawner + 0xb0, sizeof regions);
    n = x_ttl_vec_size(&regions);
    for (i = 0; i < n && i < 256; ++i) {
        const u8 *r = (const u8 *)x_ttl_vec_data(&regions) + (size_t)i * 40;
        if (AT(int32_t, r, 0) == id) return r;
    }
    return NULL;
}

static const u8 *threat_entry(const zone_view *v, const void *name) {
    const u8 *threat = AT(const u8 *, v->session, 0xe40);
    x_ttl_vec table;
    uint32_t n, i;
    if (!threat || !name) return NULL;
    memcpy(&table, threat + 0x40, sizeof table);
    n = x_ttl_vec_size(&table);
    for (i = 0; i < n && i < 256; ++i) {
        const u8 *e = (const u8 *)x_ttl_vec_data(&table) + (size_t)i * 0x20;
        if (AT(const void *, e, 0) == name) return e;
    }
    return NULL;
}

/* Kills near the player, told from the squares' own count of the dead going up between two looks. A square seen for the
   first time counts for nothing, so walking into a half cleared street is not a kill. */
enum { WATCH = 5, WATCH_SIDE = 2 * WATCH + 1 };
static int64_t watch_kills(const zone_view *v, uint32_t centre) {
    static const u8 *watched_squares;
    static uint16_t dead[WATCH_SIDE * WATCH_SIDE], index[WATCH_SIDE * WATCH_SIDE];
    static int64_t kills;
    uint16_t dead_now[WATCH_SIDE * WATCH_SIDE], index_now[WATCH_SIDE * WATCH_SIDE];
    int cx = (int)(centre >> 8), cz = (int)(centre & 0xff), x, z, n = 0, i, k;
    for (x = cx - WATCH; x <= cx + WATCH; ++x)
        for (z = cz - WATCH; z <= cz + WATCH; ++z, ++n) {
            index_now[n] = (uint16_t)((uint32_t)(u8)z | (uint32_t)(u8)x << 8);
            dead_now[n] = AT(uint16_t, square(v, index_now[n]), SQ_DEAD);
        }
    if (watched_squares == v->squares) {
        for (i = 0; i < n; ++i)
            for (k = 0; k < n; ++k)
                if (index[k] == index_now[i]) { if (dead_now[i] > dead[k]) kills += dead_now[i] - dead[k]; break; }
    }
    watched_squares = v->squares;
    memcpy(dead, dead_now, sizeof dead);
    memcpy(index, index_now, sizeof index);
    return kills;
}

int xz_progress(const x_vec3 *position, dltbx_value *out, x_arena *a, const char **error) {
    static const char *const states[] = {"new", "cleared", "active"};
    zone_view v;
    uint32_t here, near_index;
    const u8 *own, *region, *entry;
    const void *name;
    int64_t kills;
    int32_t id;
    char text[96];
    int total, cleared, ring, dx, dz, found;
    xv_builder m, q;
    if (!look(&v, error)) return 0;
    here = near_index = square_index(&v, position->x, position->z);
    kills = watch_kills(&v, here);
    own = square(&v, here);
    /* a square with nothing to clear (a safe zone, a roof) belongs to no region: take the nearest that does */
    found = AT(u8, own, SQ_USED) != 0;
    for (ring = 1; ring <= 6 && !found; ++ring)
        for (dx = -ring; dx <= ring && !found; ++dx)
            for (dz = -ring; dz <= ring && !found; ++dz) {
                uint32_t index = (uint32_t)(u8)((here & 0xff) + (uint32_t)dz) | (uint32_t)(u8)((here >> 8) + (uint32_t)dx) << 8;
                if ((dx == -ring || dx == ring || dz == -ring || dz == ring) && AT(u8, square(&v, index), SQ_USED)) { near_index = index; found = 1; }
            }
    if (!found) { *out = xv_nil(); return 1; }
    id = AT(int32_t, square(&v, near_index), SQ_REGION);
    region = region_record(&v, id);
    name = region_name(&v, id);
    entry = threat_entry(&v, name);
    if (!region) { *out = xv_nil(); return 1; }
    total = AT(uint16_t, region, 0xc);
    cleared = AT(uint16_t, region, 0xa);
    {
        x_ttl_vec members;
        memcpy(&members, region + 0x18, sizeof members);
        if (cleared > total || x_ttl_vec_size(&members) != (uint32_t)total) { *error = "the zone data does not look as expected"; return 0; }
    }
    xv_map_begin(&m, a, 12);
    text[0] = 0;
    if (name) x_ttl_copy(name, text, sizeof text);
    xv_map_put(&m, "region", xv_str(a, text));
    xv_map_put(&m, "kills", xv_int(kills));
    xv_map_put(&m, "squares", xv_int(total));
    xv_map_put(&m, "cleared", xv_int(cleared));
    xv_map_put(&m, "visited", xv_int(AT(uint16_t, region, 8)));
    if (entry) {
        float limit = AT(float, entry, 8 + 3 * 4);
        int level = AT(int32_t, entry, 0x1c), need = cleared;
        while (need < total && !((float)need / (float)total > limit)) ++need;
        xv_map_put(&m, "level", xv_int(level));
        xv_map_put(&m, "reclaimed", xv_bool(level >= 4));
        xv_map_put(&m, "squares_left", xv_int(level >= 4 ? 0 : need - cleared));
    }
    if (AT(u8, own, SQ_USED)) {
        int peak = AT(uint16_t, own, SQ_PEAK_ALIVE), dead = AT(uint16_t, own, SQ_PEAK_DEAD), state = AT(u8, own, SQ_STATE);
        int need = dead_needed(peak, v.share);
        xv_map_begin(&q, a, 6);
        xv_map_put(&q, "id", xv_int(here));
        xv_map_put(&q, "state", xv_str(a, state < 3 ? states[state] : "?"));
        xv_map_put(&q, "most", xv_int(peak));
        xv_map_put(&q, "killed", xv_int(dead));
        xv_map_put(&q, "alive", xv_int(AT(uint16_t, own, SQ_ALIVE)));
        xv_map_put(&q, "kills_left", xv_int(state == 1 || dead >= need ? 0 : need - dead));
        xv_map_put(&m, "square", xv_end(&q));
    }
    *out = xv_end(&m);
    return 1;
}

/* ---- who is alive ---------------------------------------------------------- */

typedef struct living { x_vec3 at; uint32_t square; int seen; } living;
enum { MAX_LIVING = 2048, MAX_ENEMIES = 512 };
static living g_living[MAX_LIVING];

static float distance(const x_vec3 *p, const x_vec3 *q) {
    float dx = p->x - q->x, dy = p->y - q->y, dz = p->z - q->z;
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

/* Every record the game counts as alive, within radius or in the square `here`. */
static int collect_living(const zone_view *v, const x_vec3 *centre, float radius, uint32_t here) {
    const u8 *stack[64], *node = AT(const u8 *, v->spawner, 0x60);
    int depth = 0, visited = 0, count = 0;
    while ((node || depth) && visited < 16384) {
        const u8 *set, *records;
        uint32_t n, i;
        if (node) {
            if (depth >= 64) return count;
            stack[depth++] = node;
            node = AT(const u8 *, node, 0);
            continue;
        }
        node = stack[--depth];
        ++visited;
        set = node - 0x128;
        node = AT(const u8 *, node, 0x10);
        records = LOW48(AT(uint64_t, set, 0x58));
        n = AT(u8, set, 0x5f) ? AT(u8, set, 0x5f) - 1u : AT(uint32_t, set, 0x60);
        if (!records || n > 65536) continue;
        for (i = 0; i < n && count < MAX_LIVING; ++i) {
            const u8 *r = records + (size_t)i * RECORD_BYTES;
            living *l = &g_living[count];
            if (!AT(u8, r, RECORD_ALIVE) || AT(u8, r, RECORD_DEAD)) continue;
            /* counted in the square of its spawn point (+ 0), wherever it has walked since (+ 0xc) */
            l->square = square_index(v, AT(float, r, 0), AT(float, r, 8));
            l->at = AT(x_vec3, r, RECORD_POSITION);
            l->seen = 0;
            if (l->square != here && distance(&l->at, centre) > radius) continue;
            ++count;
        }
    }
    return count;
}

/* The game's enemy types, in its order. Types 0 to 7 are people. */
static const struct { const char *type, *kind; } g_types[] = {
    {"Biter", "normal"}, {"Viral", "normal"}, {"Screamer", "special"}, {"Spitter", "special"}, {"Charger", "special"}, {"Bolter", "special"},
    {"Banshee", "special"}, {"Suicider", "special"}, {"Goon", "special"}, {"Demolisher", "special"}, {"Volatile", "volatile"},
    {"Corruptor", "special"}, {"Skullface", "special"},
};
static void type_names(int type, const char **name, const char **kind_name) {
    *name = "?"; *kind_name = "unknown";
    if (type >= 0 && type < 8) { *name = "Human"; *kind_name = "human"; }
    else if (type >= 8 && type < 8 + (int)(sizeof g_types / sizeof g_types[0])) { *name = g_types[type - 8].type; *kind_name = g_types[type - 8].kind; }
    else if (type >= 21 && type < 64) { *name = "Chimera"; *kind_name = "chimera"; }
}

typedef struct enemies {
    xv_builder list;
    x_arena *a;
    x_vec3 centre;
    uint32_t here;
    int living_count, count;
    const void *human_ai; /* the class description of HumanAI and of nothing else, once seen */
} enemies;

static void put_enemy(enemies *e, const char *name, const char *kind_name, const living *l, const x_vec3 *position) {
    xv_builder m;
    if (e->count++ >= MAX_ENEMIES) return;
    xv_map_begin(&m, e->a, 7);
    xv_map_put(&m, "type", xv_str(e->a, name));
    xv_map_put(&m, "kind", xv_str(e->a, kind_name));
    xv_map_put(&m, "here", xv_bool(l->square == e->here));
    xv_map_put(&m, "x", xv_num(position->x));
    xv_map_put(&m, "y", xv_num(position->y));
    xv_map_put(&m, "z", xv_num(position->z));
    xv_map_put(&m, "distance", xv_num(distance(position, &e->centre)));
    xv_list_push(&e->list, xv_end(&m));
}

static void visit_enemy(void *object, const x_vec3 *position, void *context) {
    enemies *e = (enemies *)context;
    const void *rtti = xe_rtti_of(object);
    const char *name, *kind_name;
    float best = 3.0f; /* metres; a record follows its infected, a tick or so behind */
    int i, type, chosen = -1;
    if (!rtti) return;
    if (rtti != e->human_ai) {
        const char *class_name;
        if (e->human_ai || !(class_name = xe_rtti_class_name(rtti)) || strcmp(class_name, "HumanAI")) return;
        e->human_ai = rtti;
    }
    /* A corpse is a HumanAI too. The records say who is alive: take the nearest living one not taken yet. */
    for (i = 0; i < e->living_count; ++i) {
        float d;
        if (g_living[i].seen) continue;
        d = distance(&g_living[i].at, position);
        if (d < best) { best = d; chosen = i; }
    }
    if (chosen < 0) return;
    __try { type = g_type_of(object); } __except (EXCEPTION_EXECUTE_HANDLER) { type = -1; }
    g_living[chosen].seen = 1;
    type_names(type, &name, &kind_name);
    put_enemy(e, name, kind_name, &g_living[chosen], position);
}

int xz_enemies(const x_vec3 *position, float radius, dltbx_value *out, x_arena *a, const char **error) {
    zone_view v;
    enemies e;
    int i;
    if (!look(&v, error)) return 0;
    memset(&e, 0, sizeof e);
    e.a = a;
    e.centre = *position;
    e.here = square_index(&v, position->x, position->z);
    e.living_count = collect_living(&v, position, radius, e.here);
    xv_list_begin(&e.list, a, 32);
    if (e.living_count && xw_each(position, radius, visit_enemy, &e, error) < 0) return 0;
    for (i = 0; i < e.living_count; ++i)
        if (!g_living[i].seen && g_living[i].square == e.here) put_enemy(&e, "?", "unseen", &g_living[i], &g_living[i].at);
    *out = xv_end(&e.list);
    return 1;
}
