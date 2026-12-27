// SPDX-License-Identifier: MIT
#include "x_engine.h"

x_engine g_eng;

typedef struct binding { const char *name, *symbol; unsigned char group, core; } binding;
static const binding g_bindings[XB_COUNT] = {
#define X(group, name, symbol) {#name, symbol, XG_##group, 0},
#define XCORE(group, name, symbol) {#name, symbol, XG_##group, 1},
#include "x_bindings.def"
#undef X
#undef XCORE
};

const char *xe_symbol(int index) { return g_bindings[index].symbol; }
const char *xe_name(int index) { return g_bindings[index].name; }
int xe_group(int index) { return g_bindings[index].group; }
const char *xe_group_name(int group) {
    static const char *const names[XG_COUNT] = {"gui", "immediate-mode drawing", "reflection", "map", "world search"};
    return (group >= 0 && group < XG_COUNT) ? names[group] : "?";
}

static void image_range(HMODULE module, uintptr_t *lo, uintptr_t *hi) {
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)module;
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)((const char *)module + dos->e_lfanew);
    *lo = (uintptr_t)module;
    *hi = *lo + nt->OptionalHeader.SizeOfImage;
}

int xe_bind(void) {
    int i, g;
    HMODULE engine = GetModuleHandleW(L"engine_x64_rwdi.dll");
    HMODULE core = GetModuleHandleW(L"engine_core_x64_rwdi.dll");
    if (!engine || !core) return 0;
    g_eng.engine = engine;
    g_eng.core = core;
    image_range(engine, &g_eng.engine_lo, &g_eng.engine_hi);
    for (g = 0; g < XG_COUNT; ++g) g_eng.group_ok[g] = 1;
    g_eng.missing = 0;
    for (i = 0; i < XB_COUNT; ++i) {
        g_eng.fn[i] = (void *)GetProcAddress(g_bindings[i].core ? core : engine, g_bindings[i].symbol);
        if (!g_eng.fn[i]) {
            g_eng.group_ok[g_bindings[i].group] = 0;
            g_eng.missing++;
        }
    }
    /* drawing sits on top of the GUI tree; without the tree there is nothing to attach to */
    if (!g_eng.group_ok[XG_GUI]) g_eng.group_ok[XG_IM] = 0;
    /* the map projection is calibrated by reading the game's own markers */
    if (!g_eng.group_ok[XG_GUI] || !g_eng.group_ok[XG_RTTI]) g_eng.group_ok[XG_MAP] = 0;
    return 1;
}

int xe_readable(const void *p, size_t bytes) {
    MEMORY_BASIC_INFORMATION mbi;
    const char *at = (const char *)p, *end = at + bytes;
    if (!p || (uintptr_t)p < 0x10000 || end < at) return 0;
    while (at < end) {
        if (!VirtualQuery(at, &mbi, sizeof mbi)) return 0;
        if (mbi.State != MEM_COMMIT) return 0;
        if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
        if (!(mbi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) return 0;
        at = (const char *)mbi.BaseAddress + mbi.RegionSize;
    }
    return 1;
}

int xe_plausible_object(const void *p) {
    void *vtable;
    HMODULE owner = NULL;
    if (((uintptr_t)p & 7) || !xe_readable(p, sizeof(void *))) return 0;
    vtable = *(void *const *)p;
    if (((uintptr_t)vtable & 7) || !xe_readable(vtable, 4 * sizeof(void *))) return 0;
    /* a vtable lives in some module's image, never on the heap */
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)vtable, &owner)) return 0;
    return owner != NULL;
}
