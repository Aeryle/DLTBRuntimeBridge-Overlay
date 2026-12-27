// SPDX-License-Identifier: MIT
#include "x_script.h"
#include "x_version.h"
#include "x_engine.h"
#include "x_gui.h"
#include "x_log.h"
#include "x_map.h"
#include "x_overlay.h"
#include "x_rtti.h"
#include "x_store.h"
#include "x_world.h"
#include "x_zone.h"
#include "../third_party/DLTBRuntimeBridgeAPI3.h"
#include <stdio.h>
#include <string.h>


static const dltb_api *g_bridge;
static dltb_client g_client;
static wchar_t g_module_dir[600];
static x_arena g_arena;
static uint32_t g_tick;
static double g_seconds;
static dltbx_tick_fn g_tick_fn;
static void *g_tick_context;
static char g_error[256];

/* the map configuration in force, kept so a script can change one part of it */
static float g_map_extents[4] = {-1100.0f, -1200.0f, 1600.0f, 1500.0f}, g_map_rotation = -90.0f, g_map_icon_scale = 0.0f;
void xsc_map_config(const float extents[4], float rotation, float icon_scale) {
    memcpy(g_map_extents, extents, sizeof g_map_extents);
    g_map_rotation = rotation;
    g_map_icon_scale = icon_scale;
    xm_configure(g_map_extents, g_map_rotation, g_map_icon_scale);
}

typedef struct op_ctx {
    uint64_t owner;
    const dltbx_value *args;
    uint32_t nargs;
    x_arena *a;
    dltbx_value result;
    const char *error;
    int gui_locked;
} op_ctx;

#define ARG(i) ((uint32_t)(i) < c->nargs ? &c->args[i] : NULL)
#define FAIL(message) do { c->error = (message); return 0; } while (0)

/* One lock for everything that touches the module's state: a script operation, the per-update
   tick, and the background tick that stands in for it while the game's update phase is idle. */
static CRITICAL_SECTION g_state_lock;
static LARGE_INTEGER g_clock_frequency, g_clock_start;
void xsc_init(void) {
    InitializeCriticalSection(&g_state_lock);
    QueryPerformanceFrequency(&g_clock_frequency);
    QueryPerformanceCounter(&g_clock_start);
}
/* Seconds since the module started. The one clock: ticks, timers and store flushes all read it. */
double xsc_clock(void) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (double)(now.QuadPart - g_clock_start.QuadPart) / (double)g_clock_frequency.QuadPart;
}
void xsc_enter(void) { EnterCriticalSection(&g_state_lock); }
void xsc_leave(void) { LeaveCriticalSection(&g_state_lock); }

void xsc_set_bridge(const void *api, uint64_t client_id) { g_bridge = (const dltb_api *)api; g_client.id = client_id; }
void xsc_set_paths(const wchar_t *module_dir) { wcsncpy_s(g_module_dir, 600, module_dir, _TRUNCATE); }

static int need_gui(op_ctx *c) {
    if (!xg_ready()) FAIL("the game's GUI is not available yet");
    if (!xg_lock()) FAIL("the game's GUI is busy this frame; try again on the next tick");
    c->gui_locked = 1;
    return 1;
}

/* ---- ext ---------------------------------------------------------------- */

static int op_info(op_ctx *c) {
    xv_builder m;
    xs_scene *scene = xo_scene_begin();
    unsigned i, layers = 0, items = 0;
    for (i = 0; i < XS_MAX_LAYERS; ++i) if (scene->layers[i].id) { layers++; items += scene->layers[i].count; }
    xo_scene_end();
    xv_map_begin(&m, c->a, 12);
    xv_map_put(&m, "version", xv_str(c->a, XO_VERSION));
    xv_map_put(&m, "layers", xv_int(layers));
    xv_map_put(&m, "items", xv_int(items));
    xv_map_put(&m, "abi", xv_int(DLTBX_SCRIPT_ABI));
    xv_map_put(&m, "overlay", xv_bool(xo_available()));
    if (!xo_available()) xv_map_put(&m, "overlay_reason", xv_str(c->a, xo_unavailable_reason()));
    xv_map_put(&m, "gui", xv_bool(g_eng.group_ok[XG_GUI]));
    xv_map_put(&m, "reflection", xv_bool(xr_ready()));
    xv_map_put(&m, "world_search", xv_bool(xw_ready()));
    xv_map_put(&m, "zone_progress", xv_bool(xz_ready()));
    if (!xz_ready()) xv_map_put(&m, "zone_progress_reason", xv_str(c->a, xz_unavailable_reason()));
    xv_map_put(&m, "bridge", xv_bool(g_bridge != NULL));
    xv_map_put(&m, "missing_exports", xv_int(g_eng.missing));
    xv_map_put(&m, "tick", xv_int(g_tick));
    xv_map_put(&m, "time", xv_num(g_seconds));
    c->result = xv_end(&m);
    return 1;
}

/* ---- overlay ------------------------------------------------------------ */

static xs_layer *layer_arg(op_ctx *c, xs_scene *s, uint32_t index) {
    const dltbx_value *v = ARG(index);
    xs_layer *l = xv_is_number(v) ? xs_layer_find(s, c->owner, (uint32_t)xv_to_int(v, 0)) : NULL;
    if (!l) c->error = "no such layer (it was destroyed, or belongs to another script)";
    return l;
}

static int layer_options(xs_layer *l, const dltbx_value *opts, const char **error) {
    const dltbx_value *v;
    if (!opts || opts->type != DLTBX_MAP) return 1;
    if ((v = xv_get(opts, "order")) != NULL) { if (!xv_is_number(v)) { *error = "order expects a number"; return 0; } l->order = (int32_t)xv_to_int(v, 0); }
    if ((v = xv_get(opts, "visible")) != NULL) l->visible = (uint8_t)xv_to_bool(v, 1);
    if ((v = xv_get(opts, "opacity")) != NULL) {
        double o = xv_to_num(v, 1.0);
        if (!xv_is_number(v)) { *error = "opacity expects a number"; return 0; }
        l->opacity = (float)(o < 0 ? 0 : (o > 1 ? 1 : o));
    }
    return 1;
}

static int op_layer(op_ctx *c) {
    const dltbx_value *opts = ARG(0);
    const char *anchor = opts && opts->type == DLTBX_STR ? opts->v.s : xv_to_str(xv_get(opts, "anchor"), NULL);
    xs_scene *s;
    xs_layer *l;
    int ok;
    if (!anchor) FAIL("overlay.layer expects { anchor = \"map\", ... } or an anchor name");
    s = xo_scene_begin();
    l = xs_layer_create(s, c->owner, anchor, 0, &c->error);
    ok = l != NULL && layer_options(l, opts, &c->error);
    if (l && !ok) xs_layer_destroy(s, l);
    if (ok) { s->revision++; c->result = xv_int(l->id); }
    xo_scene_end();
    return ok;
}

static int op_layer_set(op_ctx *c) {
    xs_scene *s = xo_scene_begin();
    xs_layer *l = layer_arg(c, s, 0);
    int ok = l != NULL && layer_options(l, ARG(1), &c->error);
    if (ok) s->revision++;
    xo_scene_end();
    return ok;
}

static int op_layer_destroy(op_ctx *c) {
    xs_scene *s = xo_scene_begin();
    xs_layer *l = layer_arg(c, s, 0);
    if (l) xs_layer_destroy(s, l);
    xo_scene_end();
    return l != NULL;
}

static int op_clear(op_ctx *c) {
    xs_scene *s = xo_scene_begin();
    xs_layer *l = layer_arg(c, s, 0);
    if (l) xs_layer_clear(s, l);
    xo_scene_end();
    return l != NULL;
}

static int op_add(op_ctx *c) {
    xs_scene *s = xo_scene_begin();
    xs_layer *l = layer_arg(c, s, 0);
    int kind = xs_kind_from_name(xv_to_str(ARG(1), NULL)), ok = 0;
    if (l && !kind) c->error = "kind must be text, image, rect or marker";
    if (l && kind) {
        xs_item *it = xs_item_add(s, l, (xs_kind)kind, &c->error);
        if (it) {
            uint32_t id = it->id;
            ok = xs_item_apply(s, it, ARG(2), &c->error);
            if (ok) c->result = xv_int(id); else xs_item_remove(s, l, id);
        }
    }
    xo_scene_end();
    return ok;
}

static int op_add_many(op_ctx *c) {
    const dltbx_value *list = ARG(2);
    xs_scene *s;
    xs_layer *l;
    int kind = xs_kind_from_name(xv_to_str(ARG(1), NULL)), ok = 1;
    uint32_t i, first_count;
    xv_builder ids;
    if (list && list->type == DLTBX_MAP && list->count == 0) { xv_list_begin(&ids, c->a, 0); c->result = xv_end(&ids); return 1; } /* an empty table */
    if (!list || list->type != DLTBX_LIST) FAIL("overlay.add_many expects a list of property tables");
    if (!kind) FAIL("kind must be text, image, rect or marker");
    s = xo_scene_begin();
    l = layer_arg(c, s, 0);
    if (!l) { xo_scene_end(); return 0; }
    first_count = l->count;
    xv_list_begin(&ids, c->a, list->count);
    for (i = 0; i < list->count && ok; ++i) {
        xs_item *it = xs_item_add(s, l, (xs_kind)kind, &c->error);
        if (!it) { ok = 0; break; }
        xv_list_push(&ids, xv_int(it->id));
        ok = xs_item_apply(s, it, &list->v.items[i], &c->error);
    }
    if (!ok) { l->count = first_count; s->revision++; } /* all or nothing */
    else c->result = xv_end(&ids);
    xo_scene_end();
    return ok;
}

static int op_set(op_ctx *c) {
    xs_scene *s = xo_scene_begin();
    xs_layer *l = layer_arg(c, s, 0);
    xs_item *it = l ? xs_item_find(l, (uint32_t)xv_to_int(ARG(1), 0)) : NULL;
    int ok = 0;
    if (l && !it) c->error = "no such item";
    if (it) ok = xs_item_apply(s, it, ARG(2), &c->error);
    xo_scene_end();
    return ok;
}

static int op_remove(op_ctx *c) {
    xs_scene *s = xo_scene_begin();
    xs_layer *l = layer_arg(c, s, 0);
    int ok = l != NULL;
    if (l) c->result = xv_bool(xs_item_remove(s, l, (uint32_t)xv_to_int(ARG(1), 0)));
    xo_scene_end();
    return ok;
}

static int op_get(op_ctx *c) {
    xs_scene *s = xo_scene_begin();
    xs_layer *l = layer_arg(c, s, 0);
    xs_item *it = l ? xs_item_find(l, (uint32_t)xv_to_int(ARG(1), 0)) : NULL;
    if (it) c->result = xs_item_describe(it, c->a);
    xo_scene_end();
    return l != NULL;
}

static int op_count(op_ctx *c) {
    xs_scene *s = xo_scene_begin();
    xs_layer *l = layer_arg(c, s, 0);
    if (l) c->result = xv_int(l->count);
    xo_scene_end();
    return l != NULL;
}

static int op_anchors(op_ctx *c) { c->result = xo_status(c->a); return 1; }

static int op_define_anchor(op_ctx *c) {
    const char *name = xv_to_str(ARG(0), NULL), *spec = xv_to_str(ARG(1), NULL), *projection = xv_to_str(ARG(2), "camera");
    const char *effect = xv_to_str(ARG(3), NULL), *text_effect = xv_to_str(ARG(4), NULL);
    int mode = xo_projection_from_name(projection), ok;
    if (!name || !spec) FAIL("overlay.define_anchor expects (name, element_path [, projection [, effect [, text_effect]]])");
    if (mode < 0) FAIL("projection must be camera, map, map_screen or none");
    xo_scene_begin();
    ok = xo_define_anchor(name, spec, mode, effect, text_effect);
    xo_scene_end();
    if (!ok) FAIL("anchor name, element path or effect name is too long, or there are too many anchors");
    return 1;
}

static int op_project(op_ctx *c) {
    const char *anchor = xv_to_str(ARG(0), NULL);
    float world[3], screen[2];
    if (!anchor || xv_to_vec(ARG(1), world, 3) != 3) FAIL("overlay.project expects (anchor, {x, y, z})");
    if (xo_project(anchor, world, screen)) {
        xv_builder m;
        xv_map_begin(&m, c->a, 2);
        xv_map_put(&m, "x", xv_num(screen[0]));
        xv_map_put(&m, "y", xv_num(screen[1]));
        c->result = xv_end(&m);
    }
    return 1;
}

/* ---- gui ---------------------------------------------------------------- */

static dltbx_value read_fields(void *object, const dltbx_value *names, x_arena *a);

static int op_gui_lists(op_ctx *c) {
    static xg_list_info lists[512];
    xv_builder out;
    unsigned n, i;
    if (!need_gui(c)) return 0;
    n = xg_lists(lists, 512);
    xv_list_begin(&out, c->a, n);
    for (i = 0; i < n; ++i) {
        xv_builder m;
        xv_map_begin(&m, c->a, 5);
        xv_map_put(&m, "name", xv_str(c->a, lists[i].name));
        xv_map_put(&m, "active", xv_bool(lists[i].active));
        xv_map_put(&m, "layer", xv_int(lists[i].layer));
        xv_map_put(&m, "window", xv_int(lists[i].window));
        xv_map_put(&m, "in_scene", xv_bool(lists[i].in_scene));
        xv_list_push(&out, xv_end(&m));
    }
    c->result = xv_end(&out);
    return 1;
}

static int op_gui_find(op_ctx *c) {
    const char *spec = xv_to_str(ARG(0), NULL);
    xg_ref ref;
    xg_element_info info;
    xv_builder m;
    char list_name[96];
    if (!spec) FAIL("gui.find expects an element path such as \"MenuStash\"");
    if (!need_gui(c)) return 0;
    if (!xg_resolve(spec, &ref) || !xg_describe(&ref, &info)) return 1; /* nil: not on screen */
    xe_dl_name(ref.display_list, list_name, sizeof list_name);
    xv_map_begin(&m, c->a, 14);
    xv_map_put(&m, "id", xv_str(c->a, info.id));
    xv_map_put(&m, "class", xv_str(c->a, info.class_name));
    xv_map_put(&m, "display_list", xv_str(c->a, list_name));
    xv_map_put(&m, "visible", xv_bool(info.actually_visible));
    xv_map_put(&m, "w", xv_num(info.size[0]));
    xv_map_put(&m, "h", xv_num(info.size[1]));
    xv_map_put(&m, "x", xv_num(info.pos[0]));
    xv_map_put(&m, "y", xv_num(info.pos[1]));
    xv_map_put(&m, "children", xv_int(info.children));
    xv_map_put(&m, "components", xv_int(info.components));
    if (info.context) {
        uint64_t handle = xr_handle(info.context);
        if (handle) {
            xv_map_put(&m, "context", xv_int((int64_t)handle));
            xv_map_put(&m, "context_class", xv_str(c->a, info.context_class));
        }
    }
    c->result = xv_end(&m);
    return 1;
}

/* The data objects behind an element's children: a generated list (map icons, inventory rows)
   has one child per row, each bound to the game object it shows. */
static int op_gui_contexts(op_ctx *c) {
    const char *spec = xv_to_str(ARG(0), NULL);
    const dltbx_value *names = ARG(1);
    uint32_t limit = (uint32_t)xv_to_int(ARG(2), 2000), i;
    xg_ref ref;
    x_ttl_span span = {0, 0};
    void **kids;
    xv_builder rows;
    if (!spec || !names || names->type != DLTBX_LIST) FAIL("gui.contexts expects (element_path, { field names } [, limit])");
    if (!xr_ready()) FAIL("reflection is unavailable in this game build");
    if (!need_gui(c)) return 0;
    if (!xg_resolve(spec, &ref)) return 1; /* nil: not on screen */
    xe_cel_children(ref.engine_element, &span);
    kids = (void **)span.data;
    if (span.count > 20000 || (span.count && (!kids || !xe_readable(kids, (size_t)span.count * sizeof(void *))))) span.count = 0;
    if (limit > 8000) limit = 8000;
    xv_list_begin(&rows, c->a, span.count < limit ? span.count : limit);
    for (i = 0; i < span.count && rows.count < limit; ++i) {
        void *iel, *context;
        const char *cls;
        dltbx_value m;
        xv_builder row;
        uint32_t k;
        uint64_t handle;
        if (!kids[i] || !xe_readable(kids[i], 0x140)) continue;
        iel = xe_cel_to_i(kids[i]);
        if (!iel || !xe_readable(iel, 0x48)) continue;
        context = xe_iel_data_context(iel);
        cls = context ? xr_class_name(context) : NULL;
        if (!cls) continue;
        m = read_fields(context, names, c->a);
        xv_map_begin(&row, c->a, m.count + 2);
        for (k = 0; k < m.count; ++k) xv_map_put(&row, m.v.items[2 * k].v.s, m.v.items[2 * k + 1]);
        xv_map_put(&row, "_class", xv_str(c->a, cls));
        handle = xr_handle(context);
        if (handle) xv_map_put(&row, "_handle", xv_int((int64_t)handle));
        xv_list_push(&rows, xv_end(&row));
    }
    c->result = xv_end(&rows);
    return 1;
}

static int op_gui_dump(op_ctx *c) {
    const char *spec = xv_to_str(ARG(0), NULL);
    int depth = (int)xv_to_int(ARG(1), spec ? 12 : 4), nodes;
    wchar_t path[700];
    char utf8[1400];
    xv_builder m;
    if (!need_gui(c)) return 0;
    _snwprintf_s(path, 700, _TRUNCATE, L"%s\\DLTBRuntimeBridge-Overlay.gui.txt", g_module_dir);
    nodes = xg_dump(path, spec, depth);
    if (nodes < 0) FAIL("cannot write DLTBRuntimeBridge-Overlay.gui.txt");
    WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8, sizeof utf8, NULL, NULL);
    xv_map_begin(&m, c->a, 2);
    xv_map_put(&m, "path", xv_str(c->a, utf8));
    xv_map_put(&m, "nodes", xv_int(nodes));
    c->result = xv_end(&m);
    xl_log(XL_INFO, "gui: wrote %d element(s) to DLTBRuntimeBridge-Overlay.gui.txt", nodes);
    return 1;
}

/* ---- game (reflection) -------------------------------------------------- */

static void *object_arg(op_ctx *c, uint32_t index) {
    const dltbx_value *v = ARG(index);
    void *object = (v && v->type == DLTBX_INT) ? xr_object((uint64_t)v->v.i) : NULL;
    if (!object) c->error = "stale or invalid object handle (handles last for one tick; fetch the object again)";
    return object;
}

static int op_game_context(op_ctx *c) {
    const char *spec = xv_to_str(ARG(0), NULL);
    xg_ref ref;
    xg_element_info info;
    if (!spec) FAIL("game.context expects an element path such as \"MenuStash\"");
    if (!xr_ready()) FAIL("reflection is unavailable in this game build");
    if (!need_gui(c)) return 0;
    if (!xg_resolve(spec, &ref) || !xg_describe(&ref, &info) || !info.context) return 1; /* nil: screen not open */
    {
        uint64_t handle = xr_handle(info.context);
        if (handle) c->result = xv_int((int64_t)handle);
    }
    return 1;
}

static int op_game_root(op_ctx *c) {
    void *manager, *data;
    uint64_t handle;
    if (!xr_ready()) FAIL("reflection is unavailable in this game build");
    if (!need_gui(c)) return 0;
    manager = xe_cmgr();
    data = manager ? xe_cmgr_game_data(manager) : NULL;
    handle = data ? xr_handle(data) : 0;
    if (handle) c->result = xv_int((int64_t)handle);
    return 1;
}

static int op_game_class(op_ctx *c) {
    void *object;
    const char *name;
    if (!need_gui(c)) return 0;
    object = object_arg(c, 0);
    if (!object) return 0;
    name = xr_class_name(object);
    if (name) c->result = xv_str(c->a, name);
    return 1;
}

static int op_game_is_a(op_ctx *c) {
    void *object;
    const char *name = xv_to_str(ARG(1), NULL);
    if (!name) FAIL("game.is_a expects (object, class_name)");
    if (!need_gui(c)) return 0;
    object = object_arg(c, 0);
    if (!object) return 0;
    c->result = xv_bool(xr_is_a(object, name));
    return 1;
}

static int op_game_fields(op_ctx *c) {
    void *object;
    if (!need_gui(c)) return 0;
    object = object_arg(c, 0);
    if (!object) return 0;
    c->result = xr_fields(object, c->a);
    return 1;
}

static int op_game_read(op_ctx *c) {
    void *object;
    const char *field = xv_to_str(ARG(1), NULL);
    if (!field) FAIL("game.read expects (object, field_name)");
    if (!need_gui(c)) return 0;
    object = object_arg(c, 0);
    if (!object) return 0;
    return xr_read(object, field, &c->result, c->a, &c->error);
}

static dltbx_value read_fields(void *object, const dltbx_value *names, x_arena *a) {
    xv_builder m;
    uint32_t i;
    xv_map_begin(&m, a, names->count + 1);
    for (i = 0; i < names->count; ++i) {
        const char *field = xv_to_str(&names->v.items[i], NULL), *ignored = NULL;
        dltbx_value v;
        if (field && xr_read(object, field, &v, a, &ignored) && v.type != DLTBX_NIL) xv_map_put(&m, field, v);
    }
    return xv_end(&m);
}

static int op_game_read_many(op_ctx *c) {
    void *object;
    const dltbx_value *names = ARG(1);
    if (!names || names->type != DLTBX_LIST) FAIL("game.read_many expects (object, { field names })");
    if (!need_gui(c)) return 0;
    object = object_arg(c, 0);
    if (!object) return 0;
    c->result = read_fields(object, names, c->a);
    return 1;
}

/* One call for "this list field, these columns": a whole stash in one entry,
   which matters under the script host's per-entry instruction budget. */
static int op_game_rows(op_ctx *c) {
    void *object;
    const char *field = xv_to_str(ARG(1), NULL);
    const dltbx_value *names = ARG(2);
    dltbx_value list;
    xv_builder rows;
    uint32_t i;
    if (!field || !names || names->type != DLTBX_LIST) FAIL("game.rows expects (object, list_field, { field names })");
    if (!need_gui(c)) return 0;
    object = object_arg(c, 0);
    if (!object) return 0;
    if (!xr_read(object, field, &list, c->a, &c->error)) return 0;
    if (list.type != DLTBX_LIST) FAIL("that field is not a list of objects");
    xv_list_begin(&rows, c->a, list.count);
    for (i = 0; i < list.count; ++i) {
        void *row = list.v.items[i].type == DLTBX_INT ? xr_object((uint64_t)list.v.items[i].v.i) : NULL;
        if (!row) continue;
        {
            dltbx_value m = read_fields(row, names, c->a);
            xv_builder with_handle;
            uint32_t k;
            /* keep the row's own handle and class so a script can dig further */
            xv_map_begin(&with_handle, c->a, m.count + 2);
            for (k = 0; k < m.count; ++k) xv_map_put(&with_handle, m.v.items[2 * k].v.s, m.v.items[2 * k + 1]);
            xv_map_put(&with_handle, "_handle", list.v.items[i]);
            { const char *cls = xr_class_name(row); if (cls) xv_map_put(&with_handle, "_class", xv_str(c->a, cls)); }
            xv_list_push(&rows, xv_end(&with_handle));
        }
    }
    c->result = xv_end(&rows);
    return 1;
}

/* ---- world and inventory (through the Bridge) ---------------------------- */

static int need_bridge(op_ctx *c, int has_member) {
    if (!g_bridge) FAIL("the Bridge is not connected");
    if (!has_member) FAIL("this Bridge build does not offer that operation");
    return 1;
}

static const char *status_text(dltb_status status) {
    static char text[48];
    _snprintf_s(text, sizeof text, _TRUNCATE, "the Bridge answered %s", dltb_status_text(status));
    return text;
}

static int op_world_find(op_ctx *c) {
    static dltb_world_object found[2048];
    const char *class_name = xv_to_str(ARG(0), NULL);
    float radius = (float)xv_to_num(ARG(1), 100.0);
    uint32_t limit = (uint32_t)xv_to_int(ARG(2), 512), count = 0, matched = 0, i;
    dltb_status status;
    xv_builder out, wrapper;
    if (!class_name) FAIL("world.find expects (class_name [, radius_m [, limit]])");
    if (!need_bridge(c, DLTB_API3_ROOT_HAS(g_bridge, world) && g_bridge->world && DLTB_API3_DOMAIN_HAS(g_bridge->world, dltb_ns_world, find))) return 0;
    if (limit > 2048) limit = 2048;
    for (i = 0; i < limit; ++i) found[i].struct_bytes = sizeof found[i];
    status = g_bridge->world->find(g_client, class_name, radius, found, sizeof found[0], limit, &count, &matched);
    /* NO_CAPACITY: more matched than fit; the buffer is filled all the same */
    if (status != DLTB_OK && status != DLTB_TRUNCATED && status != DLTB_PARTIAL && status != DLTB_NO_CAPACITY) FAIL(status_text(status));
    if (count > limit) count = limit;
    xv_list_begin(&out, c->a, count);
    for (i = 0; i < count; ++i) {
        xv_builder m;
        xv_map_begin(&m, c->a, 5);
        xv_map_put(&m, "handle", xv_int((int64_t)found[i].handle));
        xv_map_put(&m, "x", xv_num(found[i].position[0]));
        xv_map_put(&m, "y", xv_num(found[i].position[1]));
        xv_map_put(&m, "z", xv_num(found[i].position[2]));
        xv_map_put(&m, "distance", xv_num(found[i].distance_m));
        xv_list_push(&out, xv_end(&m));
    }
    xv_map_begin(&wrapper, c->a, 2);
    xv_map_put(&wrapper, "objects", xv_end(&out));
    xv_map_put(&wrapper, "matched", xv_int(matched));
    c->result = xv_end(&wrapper);
    return 1;
}

static int op_world_read(op_ctx *c) {
    const dltbx_value *handle = ARG(0);
    const char *field = xv_to_str(ARG(1), NULL), *type = xv_to_str(ARG(2), "float");
    dltb_value value;
    dltb_status status;
    if (!handle || handle->type != DLTBX_INT || !field) FAIL("world.read expects (handle, field_name [, \"bool\"|\"int\"|\"float\"])");
    if (!need_bridge(c, DLTB_API3_ROOT_HAS(g_bridge, world) && g_bridge->world && DLTB_API3_DOMAIN_HAS(g_bridge->world, dltb_ns_world, read_field))) return 0;
    memset(&value, 0, sizeof value);
    value.struct_bytes = sizeof value;
    value.type = !strcmp(type, "bool") ? DLTB_T_BOOL : (!strcmp(type, "int") ? DLTB_T_I32 : DLTB_T_F32);
    status = g_bridge->world->read_field(g_client, (uint64_t)handle->v.i, field, &value);
    if (status != DLTB_OK) FAIL(status_text(status));
    if (value.type == DLTB_T_BOOL) c->result = xv_bool(value.num.boolean != 0);
    else if (value.type == DLTB_T_I32 || value.type == DLTB_T_ENUM) c->result = xv_int(value.num.i32);
    else if (value.type == DLTB_T_F32) c->result = xv_num(value.num.f32);
    else if (value.type == DLTB_T_STRING) c->result = xv_str(c->a, value.text);
    return 1;
}

static int op_world_class(op_ctx *c) {
    const dltbx_value *handle = ARG(0);
    char name[160];
    dltb_status status;
    if (!handle || handle->type != DLTBX_INT) FAIL("world.class expects a handle from world.find");
    if (!need_bridge(c, DLTB_API3_ROOT_HAS(g_bridge, world) && g_bridge->world && DLTB_API3_DOMAIN_HAS(g_bridge->world, dltb_ns_world, object_class_name))) return 0;
    name[0] = 0;
    status = g_bridge->world->object_class_name(g_client, (uint64_t)handle->v.i, name, sizeof name);
    if (status != DLTB_OK && status != DLTB_TRUNCATED) FAIL(status_text(status));
    c->result = xv_str(c->a, name);
    return 1;
}

static int op_world_components(op_ctx *c) {
    const dltbx_value *handle = ARG(0);
    uint32_t count = 0, i;
    xv_builder out;
    if (!handle || handle->type != DLTBX_INT) FAIL("world.components expects a handle from world.find");
    if (!need_bridge(c, DLTB_API3_ROOT_HAS(g_bridge, world) && g_bridge->world && DLTB_API3_DOMAIN_HAS(g_bridge->world, dltb_ns_world, component_name))) return 0;
    if (g_bridge->world->component_count(g_client, (uint64_t)handle->v.i, &count) != DLTB_OK) return 1;
    if (count > 256) count = 256;
    xv_list_begin(&out, c->a, count);
    for (i = 0; i < count; ++i) {
        char name[160];
        name[0] = 0;
        if (g_bridge->world->component_name(g_client, (uint64_t)handle->v.i, i, name, sizeof name) == DLTB_OK) xv_list_push(&out, xv_str(c->a, name));
    }
    c->result = xv_end(&out);
    return 1;
}

/* Where the player looks from: the centre of everything asked about "around the player". */
static int view_position(op_ctx *c, x_vec3 *at) {
    float p[3] = {0, 0, 0};
    dltb_status status;
    if (!need_bridge(c, DLTB_API3_ROOT_HAS(g_bridge, world) && g_bridge->world && DLTB_API3_DOMAIN_HAS(g_bridge->world, dltb_ns_world, view_position))) return 0;
    status = g_bridge->world->view_position(g_client, p);
    if (status != DLTB_OK) FAIL(status_text(status));
    at->x = p[0]; at->y = p[1]; at->z = p[2];
    return 1;
}

static int op_world_position(op_ctx *c) {
    x_vec3 at;
    xv_builder m;
    if (!view_position(c, &at)) return 0;
    xv_map_begin(&m, c->a, 3);
    xv_map_put(&m, "x", xv_num(at.x)); xv_map_put(&m, "y", xv_num(at.y)); xv_map_put(&m, "z", xv_num(at.z));
    c->result = xv_end(&m);
    return 1;
}

static int op_world_scan(op_ctx *c) {
    x_vec3 at;
    double radius = xv_to_num(ARG(1), 100.0);
    int64_t limit = xv_to_int(ARG(3), 512);
    if (!ARG(0) || ARG(0)->type != DLTBX_LIST) FAIL("world.scan expects ({class names} [, radius_m [, {field names} [, limit]]])");
    if (!(radius > 0.0 && radius <= 5000.0)) FAIL("world.scan: the radius is 0 to 5000 metres");
    if (limit < 0) FAIL("world.scan: the limit cannot be negative");
    if (limit > 2048) limit = 2048;
    if (!xw_ready()) FAIL("this game build does not offer the world search");
    if (!view_position(c, &at)) return 0;
    return xw_scan(&at, ARG(0), (float)radius, ARG(2), (uint32_t)limit, &c->result, c->a, &c->error);
}

static int op_world_scan_more(op_ctx *c) {
    int64_t id = xv_to_int(ARG(0), 0), skip = xv_to_int(ARG(1), 0), limit = xv_to_int(ARG(2), 512);
    if (id <= 0 || skip < 0 || limit < 0) FAIL("world.scan_more expects (id of a scan, skip [, limit])");
    if (limit > 2048) limit = 2048;
    if (skip > 1000000) skip = 1000000;
    return xw_scan_more((uint32_t)id, (uint32_t)skip, (uint32_t)limit, &c->result, &c->error);
}

static int op_world_progress(op_ctx *c) {
    x_vec3 at;
    if (!xz_ready()) FAIL(xz_unavailable_reason());
    return view_position(c, &at) && xz_progress(&at, &c->result, c->a, &c->error);
}

static int op_world_enemies(op_ctx *c) {
    x_vec3 at;
    double radius = xv_to_num(ARG(0), 60.0);
    if (!(radius > 0.0 && radius <= 500.0)) FAIL("world.enemies: the radius is 0 to 500 metres");
    if (!xz_ready()) FAIL(xz_unavailable_reason());
    return view_position(c, &at) && xz_enemies(&at, (float)radius, &c->result, c->a, &c->error);
}

static int op_world_zone(op_ctx *c) {
    int32_t tier = 0;
    float progress = 0;
    uint64_t generation = 0;
    dltb_status status;
    xv_builder m;
    if (!need_bridge(c, DLTB_API3_ROOT_HAS(g_bridge, world) && g_bridge->world && DLTB_API3_DOMAIN_HAS(g_bridge->world, dltb_ns_world, read_zone_threat))) return 0;
    status = g_bridge->world->read_zone_threat(g_client, &tier, &progress, &generation);
    if (status != DLTB_OK) FAIL(status_text(status));
    xv_map_begin(&m, c->a, 3);
    xv_map_put(&m, "tier", xv_int(tier));
    xv_map_put(&m, "progress", xv_num(progress));
    xv_map_put(&m, "generation", xv_int((int64_t)generation));
    c->result = xv_end(&m);
    return 1;
}

static int op_inventory_list(op_ctx *c) {
    static dltb_item_info items[1024];
    uint32_t count = 0, i;
    dltb_status status;
    dltb_subject subject;
    xv_builder out;
    if (!need_bridge(c, DLTB_API3_ROOT_HAS(g_bridge, inventory) && g_bridge->inventory && DLTB_API3_DOMAIN_HAS(g_bridge->inventory, dltb_ns_inventory, enumerate))) return 0;
    subject.id = 0;
    for (i = 0; i < 1024; ++i) items[i].struct_bytes = sizeof items[i];
    status = g_bridge->inventory->enumerate(g_client, subject, items, sizeof items[0], 1024, &count);
    if (status != DLTB_OK && status != DLTB_TRUNCATED && status != DLTB_PARTIAL && status != DLTB_NO_CAPACITY) FAIL(status_text(status));
    if (count > 1024) count = 1024;
    xv_list_begin(&out, c->a, count);
    for (i = 0; i < count; ++i) {
        xv_builder m;
        xv_map_begin(&m, c->a, 4);
        xv_map_put(&m, "name", xv_str(c->a, items[i].name));
        xv_map_put(&m, "count", xv_int(items[i].count));
        xv_map_put(&m, "category", xv_int(items[i].category));
        xv_map_put(&m, "flags", xv_int(items[i].flags));
        xv_list_push(&out, xv_end(&m));
    }
    c->result = xv_end(&out);
    return 1;
}

/* ---- map ---------------------------------------------------------------- */

static int op_map_state(op_ctx *c) {
    xm_poke();
    c->result = xm_state(c->a);
    return 1;
}

/* The game's own map icons, each with the world position it stands for. The game keeps an icon's
   position already turned into map space (m_WorldPos); `world` is that, turned back. */
static int op_map_icons(op_ctx *c) {
    static const char *const defaults[] = {"m_WorldPos", "m_FullTypeName", "m_LocationType", "m_Icon", "m_Visible", "m_VisibleByZoom"};
    const dltbx_value *given = ARG(0);
    dltbx_value args[3];
    op_ctx inner = *c;
    xm_projection frame;
    xv_builder names, rows;
    uint32_t i, k;
    int ok;
    xm_poke();
    args[0] = xv_str(c->a, xm_source());
    if (given && given->type == DLTBX_LIST && given->count) {
        args[1] = *given;
    } else {
        xv_list_begin(&names, c->a, 6);
        for (i = 0; i < 6; ++i) xv_list_push(&names, xv_str(c->a, defaults[i]));
        args[1] = xv_end(&names);
    }
    args[2] = ARG(1) ? *ARG(1) : xv_nil();
    inner.args = args; inner.nargs = 3;
    ok = op_gui_contexts(&inner);
    c->gui_locked = inner.gui_locked;
    c->error = inner.error;
    c->result = inner.result;
    if (!ok || inner.result.type != DLTBX_LIST || !xm_frame(&frame)) return ok;
    xv_list_begin(&rows, c->a, inner.result.count);
    for (i = 0; i < inner.result.count; ++i) {
        const dltbx_value *row = &inner.result.v.items[i];
        float map[3], world[3];
        xv_builder out, vec;
        if (row->type != DLTBX_MAP || xv_to_vec(xv_get(row, "m_WorldPos"), map, 3) != 3) { xv_list_push(&rows, *row); continue; }
        xm_from_map_space(&frame, map, world);
        xv_map_begin(&out, c->a, row->count + 1);
        for (k = 0; k < row->count; ++k) xv_map_put(&out, row->v.items[2 * k].v.s, row->v.items[2 * k + 1]);
        xv_map_begin(&vec, c->a, 3);
        xv_map_put(&vec, "x", xv_num(world[0])); xv_map_put(&vec, "y", xv_num(world[1])); xv_map_put(&vec, "z", xv_num(world[2]));
        xv_map_put(&out, "world", xv_end(&vec));
        xv_list_push(&rows, xv_end(&out));
    }
    c->result = xv_end(&rows);
    return 1;
}

static int op_map_configure(op_ctx *c) {
    const dltbx_value *o = ARG(0), *v;
    float extents[4], rotation = g_map_rotation, icon_scale = g_map_icon_scale;
    if (!o || o->type != DLTBX_MAP) FAIL("map.configure expects { extents = {xmin, zmin, xmax, zmax}, rotation = angle, icon_scale = number }");
    memcpy(extents, g_map_extents, sizeof extents);
    if ((v = xv_get(o, "extents")) != NULL && xv_to_vec(v, extents, 4) != 4) FAIL("extents expects {xmin, zmin, xmax, zmax}");
    if ((v = xv_get(o, "rotation")) != NULL) { if (!xv_is_number(v)) FAIL("rotation expects a number"); rotation = (float)xv_to_num(v, 0.0); }
    if ((v = xv_get(o, "icon_scale")) != NULL) icon_scale = xv_is_number(v) ? (float)xv_to_num(v, 0.0) : 0.0f;
    if (!(extents[2] > extents[0]) || !(extents[3] > extents[1])) FAIL("extents must be {xmin, zmin, xmax, zmax} with max above min");
    xsc_map_config(extents, rotation, icon_scale);
    return 1;
}

/* ---- store -------------------------------------------------------------- */

static xst_store *store_arg(op_ctx *c) {
    const char *name = xv_to_str(ARG(0), NULL);
    if (!name) { c->error = "expected a store name"; return NULL; }
    return xst_open(name, &c->error);
}

static int op_store_get(op_ctx *c) {
    xst_store *s = store_arg(c);
    const char *key = xv_to_str(ARG(1), NULL);
    if (!s) return 0;
    if (!key) FAIL("store.get expects (store, key)");
    xst_get(s, key, &c->result, c->a);
    return 1;
}

static int op_store_set(op_ctx *c) {
    xst_store *s = store_arg(c);
    const char *key = xv_to_str(ARG(1), NULL);
    if (!s) return 0;
    if (!key) FAIL("store.set expects (store, key, value)");
    return xst_set(s, key, ARG(2), &c->error);
}

static int op_store_set_many(op_ctx *c) {
    xst_store *s = store_arg(c);
    const dltbx_value *map = ARG(1);
    uint32_t i;
    if (!s) return 0;
    if (!map || map->type != DLTBX_MAP) FAIL("store.set_many expects (store, { key = value, ... })");
    for (i = 0; i < map->count; ++i)
        if (!xst_set(s, xv_to_str(&map->v.items[2 * i], ""), &map->v.items[2 * i + 1], &c->error)) return 0;
    return 1;
}

static int op_store_keys(op_ctx *c) {
    xst_store *s = store_arg(c);
    if (!s) return 0;
    c->result = xst_keys(s, xv_to_str(ARG(1), NULL), (uint32_t)xv_to_int(ARG(2), 10000), c->a);
    return 1;
}

static int op_store_items(op_ctx *c) {
    xst_store *s = store_arg(c);
    uint32_t limit = (uint32_t)xv_to_int(ARG(2), 1000);
    int64_t offset = xv_to_int(ARG(3), 0);
    if (!s) return 0;
    if (limit > 5000) limit = 5000;
    c->result = xst_items(s, xv_to_str(ARG(1), NULL), limit, offset > 0 ? (uint32_t)offset : 0, c->a);
    return 1;
}

static int op_store_count(op_ctx *c) {
    xst_store *s = store_arg(c);
    if (!s) return 0;
    c->result = xv_int(xst_count(s));
    return 1;
}

static int op_store_clear(op_ctx *c) {
    xst_store *s = store_arg(c);
    return s ? xst_clear(s) : 0;
}

static int op_store_flush(op_ctx *c) {
    xst_store *s = store_arg(c);
    return s ? xst_flush(s, &c->error) : 0;
}

/* ---- dispatch ----------------------------------------------------------- */

typedef struct op_entry { const char *name; int (*fn)(op_ctx *); } op_entry;
static const op_entry g_ops[] = {
    {"ext.info", op_info},
    {"overlay.layer", op_layer}, {"overlay.layer_set", op_layer_set}, {"overlay.layer_destroy", op_layer_destroy},
    {"overlay.clear", op_clear}, {"overlay.add", op_add}, {"overlay.add_many", op_add_many}, {"overlay.set", op_set},
    {"overlay.remove", op_remove}, {"overlay.get", op_get}, {"overlay.count", op_count}, {"overlay.anchors", op_anchors},
    {"overlay.define_anchor", op_define_anchor}, {"overlay.project", op_project},
    {"gui.lists", op_gui_lists}, {"gui.find", op_gui_find}, {"gui.dump", op_gui_dump}, {"gui.contexts", op_gui_contexts},
    {"game.context", op_game_context}, {"game.root", op_game_root}, {"game.class", op_game_class}, {"game.is_a", op_game_is_a},
    {"game.fields", op_game_fields}, {"game.read", op_game_read}, {"game.read_many", op_game_read_many}, {"game.rows", op_game_rows},
    {"world.find", op_world_find}, {"world.read", op_world_read}, {"world.class", op_world_class},
    {"world.components", op_world_components}, {"world.position", op_world_position}, {"world.zone", op_world_zone},
    {"world.scan", op_world_scan}, {"world.scan_more", op_world_scan_more},
    {"world.progress", op_world_progress}, {"world.enemies", op_world_enemies},
    {"inventory.list", op_inventory_list},
    {"map.state", op_map_state}, {"map.configure", op_map_configure}, {"map.icons", op_map_icons},
    {"store.get", op_store_get}, {"store.set", op_store_set}, {"store.set_many", op_store_set_many}, {"store.keys", op_store_keys}, {"store.items", op_store_items},
    {"store.count", op_store_count}, {"store.clear", op_store_clear}, {"store.flush", op_store_flush},
};

static int run_guarded(const op_entry *op, op_ctx *c) {
    int ok;
    __try {
        ok = op->fn(c);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
        c->error = "the game faulted while answering; nothing was changed";
    }
    return ok;
}

static int invoke(uint64_t owner, const char *op_name, const dltbx_value *args, uint32_t arg_count, dltbx_value *result_out, const char **error_out) {
    op_ctx c;
    unsigned i;
    int ok = 0;
    xsc_enter();
    xa_reset(&g_arena);
    memset(&c, 0, sizeof c);
    c.owner = owner; c.args = args; c.nargs = arg_count; c.a = &g_arena;
    c.result = xv_nil();
    if (!op_name) c.error = "no operation named";
    else {
        const op_entry *op = NULL;
        for (i = 0; i < sizeof g_ops / sizeof g_ops[0]; ++i) if (strcmp(g_ops[i].name, op_name) == 0) { op = &g_ops[i]; break; }
        if (!op) c.error = "unknown operation";
        else ok = run_guarded(op, &c);
    }
    if (c.gui_locked) xg_unlock();
    if (!ok) {
        _snprintf_s(g_error, sizeof g_error, _TRUNCATE, "%s: %s", op_name ? op_name : "?", c.error ? c.error : "failed");
        if (error_out) *error_out = g_error;
        if (result_out) *result_out = xv_nil();
    } else if (result_out) *result_out = c.result;
    /* the result lives in this module's arena until the same thread's next call */
    xsc_leave();
    return ok;
}

static void release_owner(uint64_t owner) {
    xs_scene *s;
    unsigned layers;
    xsc_enter();
    s = xo_scene_begin();
    layers = xs_release_owner(s, owner);
    xo_scene_end();
    xst_flush_due(g_seconds, 0.0);
    xsc_leave();
    if (layers) xl_log(XL_DEBUG, "released %u overlay layer(s) of script owner %llu", layers, (unsigned long long)owner);
}

static void set_tick(dltbx_tick_fn fn, void *context) { g_tick_context = context; g_tick_fn = fn; }

#include "x_prelude.inc"
static const char *prelude(size_t *bytes_out) {
    if (bytes_out) *bytes_out = sizeof x_prelude_lua - 1;
    return (const char *)x_prelude_lua;
}

void xsc_tick(uint32_t tick, double seconds) {
    dltbx_tick_fn fn = g_tick_fn;
    g_tick = tick;
    g_seconds = seconds;
    if (fn) fn(g_tick_context, seconds);
}

static const dltbx_script_api g_api = {sizeof(dltbx_script_api), DLTBX_SCRIPT_ABI, XO_VERSION, prelude, invoke, release_owner, set_tick, xsc_clock};
const dltbx_script_api *xsc_api(void) { return &g_api; }
