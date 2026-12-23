// SPDX-License-Identifier: MIT
#include "x_gui.h"
#include "x_log.h"
#include <stdio.h>
#include <string.h>

#define XG_MAX_LISTS 512
#define XG_MAX_CHILDREN 20000
#define XG_SEARCH_NODES 60000
#define XG_SEARCH_DEPTH 12

typedef struct xg_spinlock { volatile LONG owner; LONG recursion; } xg_spinlock;
static xg_spinlock *g_held;

int xg_ready(void) { return g_eng.group_ok[XG_GUI] && xe_cmgr() != NULL; }

int xg_lock(void) {
    void *manager = xe_cmgr();
    xg_spinlock *lock;
    LONG tid = (LONG)GetCurrentThreadId();
    unsigned spins = 0;
    if (!manager) return 0;
    lock = (xg_spinlock *)xe_cmgr_update_lock(manager);
    if (!lock) return 0;
    if (lock->owner != tid) {
        for (;;) {
            if (lock->owner == -1 && InterlockedCompareExchange(&lock->owner, tid, -1) == -1) break;
            if (++spins > 4000) return 0;
            if (spins & 0x1f) YieldProcessor(); else SwitchToThread();
        }
    }
    lock->recursion++;
    g_held = lock;
    return 1;
}

void xg_unlock(void) {
    xg_spinlock *lock = g_held;
    if (!lock) return;
    if (--lock->recursion == 0) { g_held = NULL; lock->owner = -1; }
}

const char *xg_object_class(void *object) {
    const char *name;
    if (!xe_plausible_object(object)) return NULL;
    name = ((const char *(*)(void *))XE(crttiobj_get_class_name))(object);
    if (!name || !xe_readable(name, 2)) return NULL;
    return name;
}

static unsigned raw_lists(void **out, unsigned cap) {
    x_ttl_vec vec;
    void *manager = xe_cmgr();
    if (!manager) return 0;
    x_ttl_vec_fixed(&vec, out, cap);
    xe_cmgr_all_display_lists(manager, &vec);
    /* had the engine outgrown our buffer it would have moved the data; treat that as nothing */
    if (x_ttl_vec_data(&vec) != (void *)out) return 0;
    return x_ttl_vec_size(&vec) <= cap ? x_ttl_vec_size(&vec) : 0;
}

unsigned xg_lists(xg_list_info *out, unsigned cap) {
    static void *lists[XG_MAX_LISTS];
    unsigned n = raw_lists(lists, XG_MAX_LISTS - 1), i, w = 0;
    for (i = 0; i < n && w < cap; ++i) {
        void *dl = lists[i];
        if (!dl || !xe_readable(dl, 0x140)) continue;
        memset(&out[w], 0, sizeof out[w]);
        out[w].display_list = dl;
        xe_dl_name(dl, out[w].name, sizeof out[w].name);
        out[w].active = xe_dl_is_active(dl);
        out[w].in_scene = xe_dl_is_in_scene(dl);
        out[w].layer = xe_dl_layer(dl);
        out[w].window = xe_dl_window_type(dl);
        w++;
    }
    return w;
}

/* Children of an engine element, validated before anyone walks them. */
static unsigned children_of(void *cel, void ***data_out) {
    x_ttl_span span = {0, 0};
    xe_cel_children(cel, &span);
    if (!span.count || span.count > XG_MAX_CHILDREN || !span.data) return 0;
    if (!xe_readable(span.data, (size_t)span.count * sizeof(void *))) return 0;
    *data_out = (void **)span.data;
    return span.count;
}

static int id_of(void *cel, char *out, size_t cap) {
    void *iel;
    out[0] = 0;
    if (!cel || !xe_readable(cel, 0x140)) return 0;
    iel = xe_cel_to_i(cel);
    if (!iel || !xe_readable(iel, 0x48)) return 0;
    xe_iobj_id(iel, out, cap);
    return 1;
}

/* Splits "A/B/C" in place into segments. Returns the segment count. */
static unsigned split_spec(char *spec, char **segments, unsigned cap) {
    unsigned n = 0;
    char *p = spec;
    while (*p && n < cap) {
        segments[n++] = p;
        while (*p && *p != '/') p++;
        if (*p) *p++ = 0;
    }
    return n;
}

/* The nearest element below `cel` with this Id: its own children first, so an exact path
   stays exact, then deeper, so "Menu3dMapLayer/locations" needs no name for what lies between. */
static void *find_below(void *cel, const char *wanted, xg_ref *ref, unsigned levels, unsigned *visited) {
    void **kids;
    unsigned n = children_of(cel, &kids), i;
    char id[96];
    if (!n || ref->depth >= XG_PATH_MAX) return NULL;
    for (i = 0; i < n && i <= 0xffff; ++i) {
        if (!id_of(kids[i], id, sizeof id)) continue;
        if (strcmp(id, wanted) == 0) { ref->path[ref->depth++] = (uint16_t)i; return kids[i]; }
    }
    if (!levels) return NULL;
    for (i = 0; i < n && i <= 0xffff; ++i) {
        void *found;
        if (!kids[i] || !xe_readable(kids[i], 0x140)) continue;
        if ((*visited)++ >= 4000) return NULL;
        ref->path[ref->depth++] = (uint16_t)i;
        found = find_below(kids[i], wanted, ref, levels - 1, visited);
        if (found) return found;
        ref->depth--;
    }
    return NULL;
}

static int descend(void *cel, char **segments, unsigned count, xg_ref *ref) {
    unsigned s;
    for (s = 0; s < count; ++s) {
        unsigned visited = 0;
        cel = find_below(cel, segments[s], ref, 4, &visited);
        if (!cel) return 0;
    }
    ref->engine_element = cel;
    ref->element = xe_cel_to_i(cel);
    return ref->element != NULL;
}

typedef struct search_state {
    char **segments;
    unsigned count, visited;
    void *display_list;
    uint16_t path[XG_PATH_MAX];
    xg_ref *out;
} search_state;

/* Depth-first, so the walk needs no queue and a big screen cannot overflow one. */
static int search_node(search_state *st, void *cel, unsigned depth) {
    char id[96];
    void **kids;
    unsigned n, i;
    if (st->visited++ >= XG_SEARCH_NODES) return 0;
    if (id_of(cel, id, sizeof id) && strcmp(id, st->segments[0]) == 0) {
        xg_ref ref;
        memset(&ref, 0, sizeof ref);
        ref.display_list = st->display_list;
        memcpy(ref.path, st->path, sizeof ref.path);
        ref.depth = (uint8_t)depth;
        if (descend(cel, st->segments + 1, st->count - 1, &ref)) { *st->out = ref; return 1; }
    }
    if (depth >= XG_SEARCH_DEPTH || depth >= XG_PATH_MAX) return 0;
    n = children_of(cel, &kids);
    for (i = 0; i < n && i <= 0xffff; ++i) {
        if (!kids[i]) continue;
        st->path[depth] = (uint16_t)i;
        if (search_node(st, kids[i], depth + 1)) return 1;
    }
    return 0;
}

static int search_list(void *dl, char **segments, unsigned count, xg_ref *out) {
    search_state st;
    void *canvas = xe_dl_canvas(dl);
    if (!canvas || !xe_readable(canvas, 0x140)) return 0;
    memset(&st, 0, sizeof st);
    st.segments = segments; st.count = count; st.display_list = dl; st.out = out;
    return search_node(&st, canvas, 0);
}

int xg_resolve(const char *spec, xg_ref *out) {
    static xg_list_info lists[XG_MAX_LISTS];
    char copy[XG_SPEC_MAX];
    char *segments[XG_PATH_MAX];
    unsigned count, n, i, pass;
    if (!spec || !spec[0] || strlen(spec) >= sizeof copy) return 0;
    strcpy_s(copy, sizeof copy, spec);
    count = split_spec(copy, segments, XG_PATH_MAX);
    if (!count) return 0;
    n = xg_lists(lists, XG_MAX_LISTS);
    /* active lists first: a screen that is open wins over a cached, hidden copy */
    for (pass = 0; pass < 2; ++pass)
        for (i = 0; i < n; ++i) {
            if ((lists[i].active != 0) != (pass == 0)) continue;
            if (search_list(lists[i].display_list, segments, count, out)) return 1;
        }
    return 0;
}

int xg_still_valid(const xg_ref *ref) {
    static void *lists[XG_MAX_LISTS];
    unsigned n = raw_lists(lists, XG_MAX_LISTS - 1), i, d;
    void *cel;
    int found = 0;
    if (!ref->display_list || !ref->engine_element) return 0;
    for (i = 0; i < n; ++i) if (lists[i] == ref->display_list) { found = 1; break; }
    if (!found || !xe_readable(ref->display_list, 0x140)) return 0;
    cel = xe_dl_canvas(ref->display_list);
    if (!cel || !xe_readable(cel, 0x140)) return 0;
    /* walk down from the canvas: only live objects are ever dereferenced */
    for (d = 0; d < ref->depth; ++d) {
        void **kids;
        unsigned count = children_of(cel, &kids);
        if (ref->path[d] >= count) return 0;
        cel = kids[ref->path[d]];
        if (!cel || !xe_readable(cel, 0x140)) return 0;
    }
    return cel == ref->engine_element && xe_cel_to_i(cel) == ref->element;
}

int xg_describe(const xg_ref *ref, xg_element_info *out) {
    void *iel = ref->element, **kids;
    const char *name;
    const x_vec3 *v;
    memset(out, 0, sizeof *out);
    if (!iel) return 0;
    xe_iobj_id(iel, out->id, sizeof out->id);
    name = xg_object_class(iel);
    if (name) strncpy_s(out->class_name, sizeof out->class_name, name, _TRUNCATE);
    out->visible = xe_iel_visible(iel);
    out->actually_visible = xe_iel_actually_visible(iel);
    v = xe_iel_actual_size(iel);
    if (v) memcpy(out->size, v, sizeof out->size);
    v = xe_iel_actual_pos(iel);
    if (v) memcpy(out->pos, v, sizeof out->pos);
    out->children = children_of(ref->engine_element, &kids);
    out->components = xe_icomp_count(iel);
    out->context = xe_iel_data_context(iel);
    if (out->context) {
        name = xg_object_class(out->context);
        if (name) strncpy_s(out->context_class, sizeof out->context_class, name, _TRUNCATE);
        else out->context = NULL;
    }
    return 1;
}

/* ---- the inspector ------------------------------------------------------ */

typedef struct dump_state { FILE *file; int max_depth; int nodes; int budget; } dump_state;

static void dump_node(dump_state *st, void *cel, int depth) {
    xg_ref ref;
    xg_element_info info;
    void **kids;
    unsigned n, i, c;
    if (st->nodes >= st->budget) return;
    if (!cel || !xe_readable(cel, 0x140)) return;
    memset(&ref, 0, sizeof ref);
    ref.engine_element = cel;
    ref.element = xe_cel_to_i(cel);
    if (!ref.element || !xe_readable(ref.element, 0x48)) return;
    if (!xg_describe(&ref, &info)) return;
    st->nodes++;
    fprintf(st->file, "%*s%s (%s)%s size=%.0fx%.0f pos=%.0f,%.0f", depth * 2, "", info.id[0] ? info.id : "-",
            info.class_name[0] ? info.class_name : "?", info.actually_visible ? "" : (info.visible ? " [hidden by parent]" : " [hidden]"),
            info.size[0], info.size[1], info.pos[0], info.pos[1]);
    if (info.context_class[0]) fprintf(st->file, " ctx=%s", info.context_class);
    if (info.components && info.components < 64) {
        fputs(" comps=[", st->file);
        for (c = 0; c < info.components; ++c) {
            void *comp = xe_icomp_get(ref.element, c);
            const char *name = comp ? xg_object_class(comp) : NULL;
            fprintf(st->file, "%s%s", c ? "," : "", name ? name : "?");
        }
        fputc(']', st->file);
    }
    fputc('\n', st->file);
    if (depth >= st->max_depth) {
        if (info.children) fprintf(st->file, "%*s... %u children\n", depth * 2 + 2, "", info.children);
        return;
    }
    n = children_of(cel, &kids);
    for (i = 0; i < n; ++i) dump_node(st, kids[i], depth + 1);
}

int xg_dump(const wchar_t *path, const char *spec, int max_depth) {
    static xg_list_info lists[XG_MAX_LISTS];
    dump_state st;
    FILE *file = NULL;
    unsigned n, i;
    void *manager = xe_cmgr();
    if (!manager || _wfopen_s(&file, path, L"wb") != 0 || !file) return -1;
    st.file = file; st.max_depth = max_depth < 0 ? 0 : (max_depth > 40 ? 40 : max_depth); st.nodes = 0; st.budget = 200000;
    fprintf(file, "DLTBRuntimeBridge-Overlay GUI dump\nscreen %dx%d\n", xe_cmgr_screen_width(manager, 0), xe_cmgr_screen_height(manager, 0));
    if (spec && spec[0]) {
        xg_ref ref;
        if (xg_resolve(spec, &ref)) {
            char name[96];
            xe_dl_name(ref.display_list, name, sizeof name);
            fprintf(file, "\nelement %s in display list \"%s\"\n", spec, name);
            dump_node(&st, ref.engine_element, 0);
        } else fprintf(file, "\nelement %s: not found in any display list\n", spec);
    } else {
        n = xg_lists(lists, XG_MAX_LISTS);
        fprintf(file, "%u display lists\n", n);
        for (i = 0; i < n; ++i)
            fprintf(file, "  %-48s active=%d layer=%d window=%d in_scene=%d\n", lists[i].name, lists[i].active, lists[i].layer,
                    lists[i].window, lists[i].in_scene);
        for (i = 0; i < n; ++i) {
            if (!lists[i].active) continue;
            fprintf(file, "\n== display list \"%s\" (layer %d)\n", lists[i].name, lists[i].layer);
            dump_node(&st, xe_dl_canvas(lists[i].display_list), 0);
        }
    }
    fclose(file);
    return st.nodes;
}
