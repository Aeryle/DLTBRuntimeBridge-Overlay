// SPDX-License-Identifier: MIT
#include "x_world.h"
#include "x_rtti.h"
#include "x_ttl.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define XW_WORLDS 64          /* cbs::WorldIndex is refused by the engine from 64 up */
#define XW_MAX_CLASSES 16
#define XW_MAX_FIELDS 16
#define XW_MAX_MATCHES 16384  /* the nearest are not preferred beyond this: ask for a smaller radius */
#define XW_MAX_KINDS 256      /* distinct matching classes in one scan */
#define XW_SLOTS 4096         /* distinct classes in the loaded world; a power of two */

int xw_ready(void) { return g_eng.group_ok[XG_WORLD] && g_eng.group_ok[XG_RTTI]; }

static void *level_at(int index) {
    void *level;
    /* before a game exists the engine's own global is still NULL and the call faults */
    __try { level = ((void *(*)(int))XE(cbs_get_level))(index); } __except (EXCEPTION_EXECUTE_HANDLER) { level = NULL; }
    return level;
}

int xw_each(const x_vec3 *centre, float radius, xw_visit_fn visit, void *context, const char **error) {
    /* The engine's own vector, kept for the life of the module: the engine allocates its buffer, empties it at the start
       of each search and grows it when it must. A buffer of ours would be handed to its allocator when it is too small. */
    static x_ttl_vec found;
    int world, levels = 0, total = 0;
    if (!xw_ready()) { *error = "this game build does not offer the world search"; return -1; }
    for (world = 0; world < XW_WORLDS; ++world) {
        void *level = level_at(world), **items;
        uint32_t n, i;
        if (!level) continue;
        levels++;
        /* (this, out, centre, radius, class or NULL, exact class, collision filter or NULL) */
        ((unsigned char (*)(void *, x_ttl_vec *, const x_vec3 *, float, const void *, unsigned char, int *))XE(level_find_in_radius))(
            level, &found, centre, radius, NULL, 0, NULL);
        n = x_ttl_vec_size(&found);
        items = (void **)x_ttl_vec_data(&found);
        for (i = 0; i < n; ++i) {
            const float *m;
            x_vec3 position;
            if (!items[i]) continue;
            m = ((const float *(*)(void *))XE(control_get_world_xform))(items[i]);
            if (!m) continue;
            position.x = m[3]; position.y = m[7]; position.z = m[11];
            visit(items[i], &position, context);
        }
        total += (int)n;
    }
    if (!levels) { *error = "no level is loaded"; return -1; }
    return total;
}

typedef struct kind {
    const char *class_name;
    int match; /* index into the requested classes */
    const void *field[XW_MAX_FIELDS];
    unsigned type[XW_MAX_FIELDS];
    dltbx_value class_value, match_value;
} kind;

typedef struct match { void *object; x_vec3 at; float distance; int kind; } match;

typedef struct scan {
    const char *classes[XW_MAX_CLASSES], *fields[XW_MAX_FIELDS];
    int class_count, field_count, kind_count;
    x_vec3 centre;
    uint32_t matched, kept;
    x_arena *a;
} scan;

/* class description -> kind index + 1, 0 = not seen yet, -1 = not wanted. Filled anew by each scan: a few hundred
   distinct classes stand around the player, against thousands of objects. */
static struct { const void *rtti; int verdict; } g_slots[XW_SLOTS];
static kind g_kinds[XW_MAX_KINDS];
static match g_matches[XW_MAX_MATCHES];

static int judge(scan *s, const void *rtti) {
    const char *name = xe_rtti_class_name(rtti);
    kind *k;
    int i, best = -1;
    if (!name) return -1;
    for (i = 0; i < s->class_count && best < 0; ++i) if (!strcmp(name, s->classes[i])) best = i;
    for (i = 0; i < s->class_count && best < 0; ++i) if (xe_rtti_from_class(rtti, s->classes[i])) best = i;
    if (best < 0 || s->kind_count >= XW_MAX_KINDS) return -1;
    k = &g_kinds[s->kind_count++];
    memset(k, 0, sizeof *k);
    k->class_name = name;
    k->match = best;
    k->class_value = xv_str(s->a, name);
    k->match_value = xv_str(s->a, s->classes[best]);
    for (i = 0; i < s->field_count; ++i) {
        k->field[i] = xe_rtti_find_field(rtti, s->fields[i]);
        if (k->field[i]) k->type[i] = xe_field_type(k->field[i]);
    }
    return s->kind_count;
}

static void visit(void *object, const x_vec3 *at, void *context) {
    scan *s = (scan *)context;
    const void *rtti = xe_rtti_of(object);
    uint32_t slot, tries;
    match *m;
    float dx, dy, dz;
    if (!rtti) return;
    slot = (uint32_t)(((uintptr_t)rtti >> 4) * 2654435761u) & (XW_SLOTS - 1);
    for (tries = 0; tries < XW_SLOTS && g_slots[slot].rtti && g_slots[slot].rtti != rtti; ++tries) slot = (slot + 1) & (XW_SLOTS - 1);
    if (tries == XW_SLOTS) return;
    if (!g_slots[slot].rtti) { g_slots[slot].rtti = rtti; g_slots[slot].verdict = judge(s, rtti); }
    if (g_slots[slot].verdict < 0) return;
    s->matched++;
    if (s->kept >= XW_MAX_MATCHES) return;
    m = &g_matches[s->kept++];
    dx = at->x - s->centre.x; dy = at->y - s->centre.y; dz = at->z - s->centre.z;
    m->object = object;
    m->at = *at;
    m->distance = sqrtf(dx * dx + dy * dy + dz * dz);
    m->kind = g_slots[slot].verdict - 1;
}

static int nearer(const void *left, const void *right) {
    float a = ((const match *)left)->distance, b = ((const match *)right)->distance;
    return a < b ? -1 : a > b;
}

static int names(const dltbx_value *list, const char **out, int cap) {
    int n = 0;
    uint32_t i;
    if (!list || list->type != DLTBX_LIST) return 0;
    for (i = 0; i < list->count; ++i) {
        const char *text = xv_to_str(&list->v.items[i], NULL);
        if (!text || n >= cap) return -1;
        out[n++] = text;
    }
    return n;
}

/* The last scan's rows, all of them: values, not objects, so they can be handed out over several ticks. */
static x_arena g_rows_arena;
static dltbx_value g_rows; /* a list */
static uint32_t g_scan_id;

static dltbx_value page(uint32_t skip, uint32_t limit) {
    dltbx_value part = g_rows;
    if (part.type != DLTBX_LIST) return part;
    if (skip > part.count) skip = part.count;
    part.v.items += skip;
    part.count = part.count - skip < limit ? part.count - skip : limit;
    return part;
}

int xw_scan_more(uint32_t id, uint32_t skip, uint32_t limit, dltbx_value *out, const char **error) {
    if (!id || id != g_scan_id) { *error = "that scan has been replaced by a newer one"; return 0; }
    *out = page(skip, limit);
    return 1;
}

int xw_scan(const x_vec3 *centre, const dltbx_value *classes, float radius, const dltbx_value *fields, uint32_t limit,
            dltbx_value *out, x_arena *a, const char **error) {
    scan s;
    xv_builder list, wrapper;
    uint32_t i;
    int seen, f;
    g_rows = xv_nil();
    xa_reset(&g_rows_arena);
    g_rows_arena.limit = 32u * 1024u * 1024u;
    memset(&s, 0, sizeof s);
    memset(g_slots, 0, sizeof g_slots);
    s.centre = *centre;
    s.a = &g_rows_arena;
    s.class_count = names(classes, s.classes, XW_MAX_CLASSES);
    s.field_count = names(fields, s.fields, XW_MAX_FIELDS);
    if (s.class_count <= 0) { *error = "expects a list of 1 to 16 class names"; return 0; }
    if (s.field_count < 0) { *error = "expects a list of at most 16 field names"; return 0; }
    seen = xw_each(centre, radius, visit, &s, error);
    if (seen < 0) return 0;
    qsort(g_matches, s.kept, sizeof g_matches[0], nearer);
    xv_list_begin(&list, s.a, s.kept);
    for (i = 0; i < s.kept; ++i) {
        const match *m = &g_matches[i];
        const kind *k = &g_kinds[m->kind];
        xv_builder row;
        xv_map_begin(&row, s.a, 6 + (uint32_t)s.field_count);
        xv_map_put(&row, "class", k->class_value);
        xv_map_put(&row, "match", k->match_value);
        xv_map_put(&row, "x", xv_num(m->at.x));
        xv_map_put(&row, "y", xv_num(m->at.y));
        xv_map_put(&row, "z", xv_num(m->at.z));
        xv_map_put(&row, "distance", xv_num(m->distance));
        for (f = 0; f < s.field_count; ++f) {
            const char *ignored = NULL;
            dltbx_value v;
            if (k->field[f] && xr_read_field(m->object, k->field[f], k->type[f], &v, s.a, &ignored) && v.type != DLTBX_NIL)
                xv_map_put(&row, s.fields[f], v);
        }
        xv_list_push(&list, xv_end(&row));
    }
    g_rows = xv_end(&list);
    if (!++g_scan_id) ++g_scan_id;
    xv_map_begin(&wrapper, a, 4);
    xv_map_put(&wrapper, "id", xv_int(g_scan_id));
    xv_map_put(&wrapper, "objects", page(0, limit));
    xv_map_put(&wrapper, "matched", xv_int(s.matched));
    xv_map_put(&wrapper, "seen", xv_int(seen));
    *out = xv_end(&wrapper);
    return 1;
}
