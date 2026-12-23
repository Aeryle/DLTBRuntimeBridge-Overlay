// SPDX-License-Identifier: MIT
#ifndef DLTB_OVERLAY_API_H
#define DLTB_OVERLAY_API_H

/*
 * DLTBRuntimeBridge-Overlay -- script host contract.
 *
 * The extension (overlay renderer, game reading, store) is a separate ASI. A
 * script host such as Crane reaches it through this one table, obtained with
 *
 *     GetModuleHandleW(DLTBX_MODULE_NAME_W)
 *     GetProcAddress(module, DLTBX_GET_SCRIPT_API_EXPORT)
 *
 * Everything crosses the boundary as plain values. No Lua state, no C runtime
 * object and no longjmp ever crosses it, so the two modules may be built with
 * different compilers.
 *
 * Threading: every entry below is called on the game update thread, inside the
 * Bridge update scope. The extension calls the tick handler from there too.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DLTBX_SCRIPT_ABI 1U
#define DLTBX_MODULE_NAME_W L"DLTBRuntimeBridge-Overlay.asi"
#define DLTBX_GET_SCRIPT_API_EXPORT "DLTBOverlayGetScriptAPI"

typedef enum dltbx_type {
    DLTBX_NIL = 0,
    DLTBX_BOOL = 1, /* v.i, 0 or 1 */
    DLTBX_INT = 2,  /* v.i */
    DLTBX_NUM = 3,  /* v.n */
    DLTBX_STR = 4,  /* v.s, count bytes, always NUL terminated as well */
    DLTBX_LIST = 5, /* v.items[0 .. count) */
    DLTBX_MAP = 6   /* count pairs: v.items[2k] is a STR key, v.items[2k+1] its value */
} dltbx_type;

typedef struct dltbx_value {
    uint32_t type;
    uint32_t count;
    union {
        int64_t i;
        double n;
        const char *s;
        struct dltbx_value *items;
    } v;
} dltbx_value;

/* Called once per game update with a monotonic clock in seconds. */
typedef void (*dltbx_tick_fn)(void *context, double seconds);

typedef struct dltbx_script_api {
    uint32_t struct_bytes;
    uint32_t abi;
    const char *version;

    /* Lua source that turns ext.call into the overlay / game / store tables. */
    const char *(*prelude)(size_t *bytes_out);

    /*
     * Runs one operation for `owner` (the host's script identity; resources
     * created by the call belong to it). Returns 1 and fills *result_out, or
     * returns 0 and points *error_out at a message. Both stay valid until the
     * next invoke.
     */
    int (*invoke)(uint64_t owner, const char *op, const dltbx_value *args,
                  uint32_t arg_count, dltbx_value *result_out,
                  const char **error_out);

    /* Drops everything `owner` created: layers, handles. Stores stay on disk. */
    void (*release_owner)(uint64_t owner);

    /* One handler; NULL clears it. */
    void (*set_tick)(dltbx_tick_fn fn, void *context);

    /* The clock the tick handler's `seconds` is read from, readable at any time. */
    double (*now)(void);
} dltbx_script_api;

typedef const dltbx_script_api *(*dltbx_get_script_api_fn)(uint32_t abi);

#ifdef __cplusplus
}
#endif
#endif
