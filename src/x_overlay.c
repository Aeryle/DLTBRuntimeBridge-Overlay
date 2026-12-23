// SPDX-License-Identifier: MIT
#include "x_overlay.h"
#include "x_gui.h"
#include "x_log.h"
#include "x_map.h"
#include <math.h>
#include <string.h>

#define XO_VT_SLOTS 192
#define XO_IMAGE_CACHE 24
#define XO_RETRY_TICKS 30
#define XO_FAIL_RETRY_TICKS 600
#define XO_EFFECT_MAX 40

typedef struct xo_anchor {
    char name[XS_ANCHOR_MAX];
    char spec[XG_SPEC_MAX];
    int projection;
    /* The GUI effects its images and its text are drawn with ("" = the plain GUI material). The map
       needs them: the game draws its map layer into a texture that it then wraps onto the 3D map,
       and only what is drawn with the map's effects goes into that texture. */
    char effect[XO_EFFECT_MAX], text_effect[XO_EFFECT_MAX];
    int in_use;       /* some layer names it this tick */
    int resolved;     /* host is known and was valid at the last tick */
    int attached;
    int announced;    /* the last state written to the log, to report edges only */
    uint32_t next_search_tick;
    xg_ref host;
    char host_list[96];
    volatile LONG draws, items;
    /* A private copy of gui::IIMComponent's vtable with Draw replaced. Slot 0
       of the block is the RTTI locator word that precedes every MSVC vtable. */
    void *vtable[XO_VT_SLOTS + 1];
} xo_anchor;

static xo_anchor g_anchors[XO_MAX_ANCHORS];
static unsigned g_anchor_count;
static xs_scene g_scene;
static SRWLOCK g_scene_lock = SRWLOCK_INIT;
static int g_available;
static const char *g_reason = "not initialised";
static int g_draw_slot = -1;
static unsigned g_vtable_slots;
static volatile LONG g_faulted;
static int g_fault_reported;
static uint32_t g_tick;

int xo_available(void) { return g_available && !g_faulted; }
int xo_draw_slot(void) { return g_draw_slot; }
const char *xo_unavailable_reason(void) { return g_faulted ? "drawing faulted and was switched off for this session" : g_reason; }

/* ---- finding the Draw slot --------------------------------------------- */

/* The engine's component driver does
 *     call gui::ImmediateContext::Clear
 *     ...
 *     call qword ptr [rax + SLOT]      ; IIMComponent::Draw, virtual
 *     ...
 *     call gui::ImmediateContext::OnDrawEnd
 * and both ends are exported by name. So the slot is read off the engine's own
 * call site rather than assumed: if an update reorders the class's virtuals,
 * this follows, and if the pattern is gone the overlay declines to start.
 */
static int find_draw_slot(void) {
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)g_eng.engine;
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)((const unsigned char *)dos + dos->e_lfanew);
    const IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    const unsigned char *clear_fn = (const unsigned char *)XE(ic_clear);
    const unsigned char *end_fn = (const unsigned char *)XE(ic_on_draw_end);
    int found = -1, conflicts = 0;
    unsigned s;
    for (s = 0; s < nt->FileHeader.NumberOfSections; ++s) {
        const unsigned char *text, *limit, *p;
        if (!(sec[s].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        text = (const unsigned char *)dos + sec[s].VirtualAddress;
        limit = text + sec[s].Misc.VirtualSize;
        if (limit - text < 64) continue;
        for (p = text; p + 64 < limit; ++p) {
            int32_t rel;
            const unsigned char *q, *stop;
            if (*p != 0xE8) continue;
            memcpy(&rel, p + 1, 4);
            if (p + 5 + rel != clear_fn) continue;
            stop = p + 5 + 40;
            for (q = p + 5; q < stop; ++q) {
                uint32_t disp;
                const unsigned char *r, *rstop;
                if (q[0] != 0xFF || q[1] != 0x90) continue;
                memcpy(&disp, q + 2, 4);
                if (!disp || disp % 8 || disp / 8 >= XO_VT_SLOTS) continue;
                rstop = q + 6 + 24;
                for (r = q + 6; r < rstop; ++r) {
                    if (*r != 0xE8) continue;
                    memcpy(&rel, r + 1, 4);
                    if (r + 5 + rel != end_fn) continue;
                    if (found < 0) found = (int)(disp / 8);
                    else if (found != (int)(disp / 8)) conflicts++;
                    break;
                }
                break;
            }
        }
    }
    return conflicts ? -1 : found;
}

static void xo_draw(void *self, void *context, float dt);

int xo_init(void) {
    void **original;
    unsigned i, slots;
    InterlockedExchange(&g_faulted, 0);
    g_available = 0;
    xs_init(&g_scene);
    if (!g_eng.group_ok[XG_GUI] || !g_eng.group_ok[XG_IM]) { g_reason = "the game no longer exports every GUI function the renderer uses"; return 0; }
    g_draw_slot = find_draw_slot();
    if (g_draw_slot < 0) { g_reason = "the engine's draw call site was not recognised"; return 0; }
    original = (void **)XE(iim_vftable);
    /* the base class's Draw is an exported, empty function: the slot must hold it */
    if (!xe_readable(original - 1, (size_t)(g_draw_slot + 2) * sizeof(void *)) || original[g_draw_slot] != XE(iim_draw)) {
        g_reason = "the draw slot does not hold IIMComponent::Draw";
        return 0;
    }
    /* copy as much of the table as is there; entries past its end are never called */
    slots = (unsigned)g_draw_slot + 1;
    while (slots < XO_VT_SLOTS && xe_readable(original + slots, sizeof(void *)) && original[slots] &&
           (uintptr_t)original[slots] >= g_eng.engine_lo && (uintptr_t)original[slots] < g_eng.engine_hi)
        slots++;
    g_vtable_slots = slots;
    for (i = 0; i < XO_MAX_ANCHORS; ++i) {
        memcpy(g_anchors[i].vtable, original - 1, (size_t)(slots + 1) * sizeof(void *));
        g_anchors[i].vtable[1 + g_draw_slot] = (void *)xo_draw;
    }
    g_available = 1;
    g_reason = "";
    xl_log(XL_DEBUG, "overlay: IIMComponent::Draw is virtual slot %d of %u", g_draw_slot, slots);
    return 1;
}

/* ---- anchors ------------------------------------------------------------ */

static xo_anchor *anchor_find(const char *name) {
    unsigned i;
    for (i = 0; i < g_anchor_count; ++i) if (strcmp(g_anchors[i].name, name) == 0) return &g_anchors[i];
    return NULL;
}

int xo_define_anchor(const char *name, const char *spec, int projection, const char *effect, const char *text_effect) {
    xo_anchor *a;
    if (!name || !name[0] || strlen(name) >= XS_ANCHOR_MAX || !spec || !spec[0] || strlen(spec) >= XG_SPEC_MAX) return 0;
    if (!effect) effect = "";
    if (!text_effect) text_effect = effect;
    if (strlen(effect) >= XO_EFFECT_MAX || strlen(text_effect) >= XO_EFFECT_MAX) return 0;
    a = anchor_find(name);
    if (!a) {
        if (g_anchor_count >= XO_MAX_ANCHORS) return 0;
        a = &g_anchors[g_anchor_count++];
        strcpy_s(a->name, sizeof a->name, name);
    }
    strcpy_s(a->spec, sizeof a->spec, spec);
    strcpy_s(a->effect, sizeof a->effect, effect);
    strcpy_s(a->text_effect, sizeof a->text_effect, text_effect);
    a->projection = projection;
    a->resolved = a->attached = 0;
    a->next_search_tick = 0;
    return 1;
}

/* A layer may name an anchor nobody defined: the name is then the element spec. */
static xo_anchor *anchor_for_layer(const char *name) {
    xo_anchor *a = anchor_find(name);
    if (a) return a;
    if (!xo_define_anchor(name, name, XO_PROJECT_CAMERA, NULL, NULL)) return NULL;
    return anchor_find(name);
}

static void ensure_component(xo_anchor *a) {
    void *element = a->host.element, *found = NULL, *created;
    unsigned n = xe_icomp_count(element), i;
    void *mine = &a->vtable[1];
    if (n > 256) return;
    for (i = 0; i < n; ++i) {
        void *c = xe_icomp_get(element, i);
        if (c && xe_readable(c, sizeof(void *)) && *(void **)c == mine) { found = c; break; }
    }
    if (found) { a->attached = 1; return; }
    created = xe_icomp_create(element, xe_iim_stti());
    if (!created || !xe_readable(created, 0x48)) {
        a->attached = 0;
        a->next_search_tick = g_tick + XO_FAIL_RETRY_TICKS;
        xl_once(XL_WARN, a->name, "overlay: the game refused a drawing component on %s", a->spec);
        return;
    }
    if (*(void **)created != XE(iim_vftable)) {
        /* not the class we asked for: leave the game's object exactly as it is */
        xe_icomp_destroy(element, created);
        a->attached = 0;
        a->next_search_tick = g_tick + XO_FAIL_RETRY_TICKS;
        xl_once(XL_WARN, a->name, "overlay: unexpected component type on %s; not drawing there", a->spec);
        return;
    }
    *(void **)created = mine;
    a->attached = 1;
}

const char *xo_projection_name(int projection) {
    return projection == XO_PROJECT_MAP ? "map" : (projection == XO_PROJECT_MAP_SCREEN ? "map_screen" : (projection == XO_PROJECT_CAMERA ? "camera" : "none"));
}
int xo_projection_from_name(const char *name) {
    if (!name || !strcmp(name, "camera")) return XO_PROJECT_CAMERA;
    if (!strcmp(name, "map")) return XO_PROJECT_MAP;
    if (!strcmp(name, "map_screen")) return XO_PROJECT_MAP_SCREEN;
    if (!strcmp(name, "none")) return XO_PROJECT_NONE;
    return -1;
}

static void tick_anchor(xo_anchor *a) {
    if (a->resolved && !xg_still_valid(&a->host)) { a->resolved = 0; a->attached = 0; }
    if (!a->resolved) {
        if (g_tick < a->next_search_tick) return;
        a->next_search_tick = g_tick + XO_RETRY_TICKS;
        if (!xg_resolve(a->spec, &a->host)) return;
        a->resolved = 1;
        xe_dl_name(a->host.display_list, a->host_list, sizeof a->host_list);
    }
    ensure_component(a);
}

static int tick_guarded(void) {
    unsigned i;
    int want_layer = 0, want_screen = 0;
    __try {
        for (i = 0; i < g_anchor_count; ++i) {
            if (!g_anchors[i].in_use) continue;
            tick_anchor(&g_anchors[i]);
            if (g_anchors[i].projection == XO_PROJECT_MAP) want_layer = 1;
            if (g_anchors[i].projection == XO_PROJECT_MAP_SCREEN) want_screen = 1;
        }
        xm_tick(g_tick, want_layer, want_screen);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return 1;
}

void xo_tick(uint32_t tick) {
    unsigned i, used = 0;
    g_tick = tick;
    if (!g_available) return;
    if (g_faulted) {
        if (!g_fault_reported) { g_fault_reported = 1; xl_log(XL_ERROR, "overlay: drawing faulted; the overlay is off until the game restarts"); }
        return;
    }
    for (i = 0; i < g_anchor_count; ++i) g_anchors[i].in_use = 0;
    AcquireSRWLockExclusive(&g_scene_lock);
    for (i = 0; i < XS_MAX_LAYERS; ++i) {
        xo_anchor *a;
        if (!g_scene.layers[i].id) continue;
        a = anchor_for_layer(g_scene.layers[i].anchor);
        if (a) { a->in_use = 1; used++; }
    }
    ReleaseSRWLockExclusive(&g_scene_lock);
    if (!xg_ready() || (!used && !xm_wanted())) return;
    if (!xg_lock()) return; /* the GUI is busy this frame; next frame is soon enough */
    if (!tick_guarded()) InterlockedExchange(&g_faulted, 1);
    xg_unlock();
    for (i = 0; i < g_anchor_count; ++i) {
        xo_anchor *a = &g_anchors[i];
        int state = a->in_use ? (a->attached ? 2 : 1) : 0;
        if (state == a->announced) continue;
        if (state == 2) xl_log(XL_INFO, "overlay: drawing on %s (%s, display list \"%s\")", a->name, a->spec, a->host_list);
        else if (a->announced == 2) xl_log(XL_DEBUG, "overlay: %s is gone (screen closed)", a->name);
        a->announced = state;
    }
}

xs_scene *xo_scene_begin(void) { AcquireSRWLockExclusive(&g_scene_lock); return &g_scene; }
void xo_scene_end(void) { ReleaseSRWLockExclusive(&g_scene_lock); }

/* ---- projection --------------------------------------------------------- */

/* The matrix gui::CManager::WorldToScreen itself multiplies by: the window's
   camera, asked through the same virtual call. Rows 0, 1 and 3 give x, y, w. */
static const float *camera_matrix(int window) {
    void *manager = xe_cmgr(), *camera;
    const float *m;
    void **vtable;
    if (!manager || !XE(cmgr_get_camera)) return NULL;
    camera = ((void *(*)(void *, int))XE(cmgr_get_camera))(manager, window);
    if (!camera) return NULL;
    vtable = *(void ***)camera;
    m = ((const float *(*)(void *))vtable[5])(camera);
    return m;
}

static int project_camera(int window, const float world[3], float screen[2]) {
    void *manager = xe_cmgr();
    const float *m = camera_matrix(window);
    x_vec3 p;
    x_vec2 s;
    if (!manager) return 0;
    if (m) {
        float w = m[12] * world[0] + m[13] * world[1] + m[14] * world[2] + m[15];
        if (!(w > 1e-4f)) return 0; /* behind the camera, or not a number */
    }
    p.x = world[0]; p.y = world[1]; p.z = world[2];
    s = xe_cmgr_world_to_screen(manager, &p, window);
    if (!(s.x == s.x) || !(s.y == s.y)) return 0;
    screen[0] = s.x; screen[1] = s.y;
    return 1;
}

static int project_for(const xo_anchor *a, const xm_projection *map, int window, const float world[3], float out[2]) {
    if (a->projection == XO_PROJECT_MAP) return xm_to_layer(map, world, out);
    if (a->projection == XO_PROJECT_MAP_SCREEN) return xm_to_screen(map, world, out);
    if (a->projection == XO_PROJECT_CAMERA) return project_camera(window, world, out);
    return 0;
}

int xo_project(const char *anchor, const float world[3], float screen[2]) {
    xo_anchor *a = anchor_find(anchor);
    int ok = 0;
    xm_projection map;
    if (!a || !g_available || g_faulted) return 0;
    xm_poke();
    xm_snapshot(&map);
    __try {
        ok = project_for(a, &map, 0, world, screen);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
    }
    return ok;
}

/* ---- drawing ------------------------------------------------------------ */

typedef struct draw_state {
    void *ic;
    const xo_anchor *anchor;
    float host_w, host_h;
    int window;
    float layer_opacity;
    struct { char name[64]; x_image image; int ok; } images[XO_IMAGE_CACHE];
    unsigned image_count;
    x_image spill; /* for an image that did not fit the cache */
    unsigned drawn;
    x_effect image_effect, text_effect; /* looked up once per draw call; null = none */
    int effects;
    xm_projection map;
    /* the item being drawn: the point it is pinned to and the scale applied about that point */
    float pin_x, pin_y, sx, sy;
    int transformed;
} draw_state;

/* The engine places a primitive with its top-left corner at the cursor, then
   rotates and scales it about the pivot, which is given relative to that corner
   (world = T(cursor + pivot) R S T(-pivot), read off ImmediateContext::GetWorldMtx).
   So "scale about the pin" is pivot = pin - corner. */
static void place(draw_state *st, float left, float top, float pivot_x, float pivot_y, float rotation) {
    xe_ic_set_cursor(st->ic, left, top);
    st->transformed = st->sx != 1.0f || st->sy != 1.0f || rotation != 0.0f;
    if (st->transformed) {
        x_vec2 pivot;
        pivot.x = pivot_x - left; pivot.y = pivot_y - top;
        xe_ic_set_pivot(st->ic, &pivot);
        xe_ic_set_scale(st->ic, st->sx, st->sy);
        if (rotation != 0.0f) xe_ic_set_rotation_z(st->ic, rotation);
    }
}

static void unplace(draw_state *st, float rotation) {
    x_vec2 zero = {0.0f, 0.0f};
    if (!st->transformed) return;
    if (rotation != 0.0f) xe_ic_clear_rotation(st->ic);
    xe_ic_clear_scale(st->ic);
    xe_ic_set_pivot(st->ic, &zero);
    st->transformed = 0;
}

static x_image *image_for(draw_state *st, const char *name) {
    unsigned i;
    if (!name[0]) return NULL;
    for (i = 0; i < st->image_count; ++i)
        if (strcmp(st->images[i].name, name) == 0) return st->images[i].ok ? &st->images[i].image : NULL;
    if (st->image_count >= XO_IMAGE_CACHE) {
        /* more distinct images than the cache holds: look this one up uncached */
        st->spill.texture = NULL;
        return xe_img_set(&st->spill, name, st->ic) ? &st->spill : NULL;
    }
    i = st->image_count++;
    strcpy_s(st->images[i].name, sizeof st->images[i].name, name);
    st->images[i].image.texture = NULL;
    st->images[i].ok = xe_img_set(&st->images[i].image, name, st->ic);
    if (!st->images[i].ok) xl_once(XL_WARN, name, "overlay: the game has no image named \"%s\"", name);
    return st->images[i].ok ? &st->images[i].image : NULL;
}

static void apply_color(draw_state *st, const xs_color *c) {
    if (c->name[0]) xe_ic_set_color_name(st->ic, c->name);
    else {
        x_vec4 v;
        v.x = c->rgba[0]; v.y = c->rgba[1]; v.z = c->rgba[2]; v.w = c->rgba[3];
        xe_ic_set_color(st->ic, &v);
    }
}

static float align_offset(uint8_t align, float extent) {
    return align == XS_ALIGN_CENTER ? -extent * 0.5f : (align == XS_ALIGN_END ? -extent : 0.0f);
}

static void draw_image(draw_state *st, const xs_item *it, float x, float y, uint8_t ax, uint8_t ay) {
    x_image *image = image_for(st, it->image);
    x_vec2 size;
    float w = it->w, h = it->h;
    if (!image) return;
    if (w <= 0.0f || h <= 0.0f) {
        const x_vec2 *natural = xe_img_size(image);
        if (natural) { if (w <= 0.0f) w = natural->x; if (h <= 0.0f) h = natural->y; }
    }
    w *= it->scale; h *= it->scale;
    if (!(w > 0.0f) || !(h > 0.0f)) return;
    {
        float left = x + align_offset(ax, w), top = y + align_offset(ay, h);
        /* a turned image turns about its own centre; otherwise it scales about the item's pin */
        if (it->rotation != 0.0f) place(st, left, top, left + w * 0.5f, top + h * 0.5f, it->rotation);
        else place(st, left, top, st->pin_x, st->pin_y, 0.0f);
    }
    apply_color(st, &it->color);
    size.x = w; size.y = h;
    if (st->effects) xe_ic_begin_effect(st->ic, &st->image_effect);
    xe_ic_draw_image(st->ic, image, &size);
    unplace(st, it->rotation);
    st->drawn++;
}

static void draw_text(draw_state *st, const xs_item *it, const xs_color *color, float x, float y, uint8_t ax, uint8_t ay) {
    x_vec2 zero = {0.0f, 0.0f}, extent;
    if (!it->text[0]) return;
    xe_ic_clear_text_params(st->ic);
    if (it->font[0]) xe_ic_set_font_family(st->ic, it->font);
    if (it->style[0]) xe_ic_set_font_style(st->ic, it->style);
    xe_ic_set_font_size(st->ic, it->font_size * it->scale);
    xe_ic_set_text_uppercase(st->ic, it->uppercase);
    xe_ic_set_text_outline(st->ic, it->outline, it->outline_size);
    if (it->outline) {
        x_vec4 oc;
        oc.x = it->outline_color.rgba[0]; oc.y = it->outline_color.rgba[1]; oc.z = it->outline_color.rgba[2]; oc.w = it->outline_color.rgba[3];
        xe_ic_set_text_outline_color(st->ic, &oc);
    }
    xe_ic_set_text_shadow(st->ic, it->shadow, 1.0f, 1.0f);
    apply_color(st, color);
    if (st->effects) xe_ic_begin_effect(st->ic, &st->text_effect);
    if (it->kind == XS_TEXT && it->w > 0.0f) {
        /* a box was given: let the engine lay the text out inside it */
        x_vec2 box;
        box.x = it->w; box.y = it->h;
        xe_ic_set_text_align_x(st->ic, it->align_x);
        xe_ic_set_text_align_y(st->ic, it->align_y);
        place(st, x, y, st->pin_x, st->pin_y, 0.0f);
        xe_ic_draw_text_box(st->ic, it->text, &box, 0);
    } else {
        extent = xe_ic_text_extents(st->ic, it->text, &zero, 0);
        place(st, x + align_offset(ax, extent.x), y + align_offset(ay, extent.y), st->pin_x, st->pin_y, 0.0f);
        xe_ic_draw_text(st->ic, it->text);
    }
    unplace(st, 0.0f);
    st->drawn++;
}

static void draw_item(draw_state *st, const xs_item *it) {
    float x = it->x, y = it->y;
    if (!it->visible) return;
    st->sx = st->sy = 1.0f;
    switch (it->space) {
    case XS_NORM: x *= st->host_w; y *= st->host_h; break;
    case XS_SCREEN: {
        x_vec2 s, l;
        s.x = x; s.y = y;
        l = xe_ic_screen_to_local(st->ic, s);
        x = l.x; y = l.y;
        break;
    }
    case XS_WORLD: {
        float at[2];
        if (!project_for(st->anchor, &st->map, st->window, it->world, at)) return;
        if (st->anchor->projection == XO_PROJECT_MAP) {
            /* already a position inside the host; the layer is stretched by the game, so
               the item is scaled back the way the game scales its own icons */
            st->sx = st->map.icon_sx; st->sy = st->map.icon_sy;
        } else {
            x_vec2 s, l;
            s.x = at[0]; s.y = at[1];
            l = xe_ic_screen_to_local(st->ic, s);
            at[0] = l.x; at[1] = l.y;
        }
        st->pin_x = at[0]; st->pin_y = at[1];
        /* x,y of a world item are an offset from the projected point, in layout units */
        x = at[0] + it->x; y = at[1] + it->y;
        break;
    }
    default: break;
    }
    if (!(x == x) || !(y == y)) return;
    if (it->space != XS_WORLD) { st->pin_x = x; st->pin_y = y; }
    xe_ic_set_opacity(st->ic, st->layer_opacity * it->opacity);
    switch (it->kind) {
    case XS_IMAGE: case XS_RECT: draw_image(st, it, x, y, it->align_x, it->align_y); break;
    case XS_TEXT: draw_text(st, it, &it->color, x, y, it->align_x, it->align_y); break;
    case XS_MARKER:
        if (it->image[0]) draw_image(st, it, x, y, XS_ALIGN_CENTER, XS_ALIGN_CENTER);
        if (it->text[0]) draw_text(st, it, &it->text_color, x + it->label_dx, y + it->label_dy, XS_ALIGN_CENTER, XS_ALIGN_START);
        break;
    default: break;
    }
}

static void draw_anchor(xo_anchor *a, void *self, void *ic) {
    draw_state st;
    xs_layer *layers[XS_MAX_LAYERS];
    unsigned n, i;
    void *element;
    const x_vec3 *size;
    n = xs_layers_for_anchor(&g_scene, a->name, layers, XS_MAX_LAYERS);
    if (!n) return;
    st.ic = ic; st.anchor = a; st.image_count = 0; st.drawn = 0;
    st.host_w = 1920.0f; st.host_h = 1080.0f; st.window = 0; st.layer_opacity = 1.0f;
    element = xe_icmp_element(self);
    if (element) {
        size = xe_iel_actual_size(element);
        if (size && size->x > 0.0f && size->y > 0.0f) { st.host_w = size->x; st.host_h = size->y; }
    }
    st.sx = st.sy = 1.0f; st.pin_x = st.pin_y = 0.0f; st.transformed = 0;
    memset(&st.map, 0, sizeof st.map);
    if (a->projection == XO_PROJECT_MAP || a->projection == XO_PROJECT_MAP_SCREEN) xm_snapshot(&st.map);
    st.image_effect.effect = st.text_effect.effect = NULL;
    st.effects = 0;
    if (a->effect[0] || a->text_effect[0]) {
        if (a->effect[0] && !xe_fx_set(&st.image_effect, a->effect, ic))
            xl_once(XL_WARN, a->effect, "overlay: the game has no GUI effect \"%s\" (anchor %s): its images are drawn without one", a->effect, a->name);
        if (a->text_effect[0] && !xe_fx_set(&st.text_effect, a->text_effect, ic))
            xl_once(XL_WARN, a->text_effect, "overlay: the game has no GUI effect \"%s\" (anchor %s): its text is drawn without one", a->text_effect, a->name);
        st.effects = 1;
    }
    for (i = 0; i < n; ++i) {
        xs_layer *l = layers[i];
        uint32_t k;
        if (!l->visible || !(l->opacity > 0.0f)) continue;
        st.layer_opacity = l->opacity;
        for (k = 0; k < l->count; ++k) draw_item(&st, &l->items[k]);
    }
    if (st.effects) xe_ic_end_effect(ic);
    xe_ic_set_opacity(ic, 1.0f);
    InterlockedIncrement(&a->draws);
    InterlockedExchange(&a->items, (LONG)st.drawn);
}

/* gui::IIMComponent::Draw(gui::ImmediateContext &, float), as the engine calls it. */
static void xo_draw(void *self, void *context, float dt) {
    void *vtable = *(void **)self;
    xo_anchor *a = NULL;
    unsigned i;
    (void)dt;
    if (g_faulted) return;
    for (i = 0; i < g_anchor_count; ++i) if (vtable == (void *)&g_anchors[i].vtable[1]) { a = &g_anchors[i]; break; }
    if (!a) return;
    AcquireSRWLockShared(&g_scene_lock);
    __try {
        draw_anchor(a, self, context);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedExchange(&g_faulted, 1);
    }
    ReleaseSRWLockShared(&g_scene_lock);
}

dltbx_value xo_status(x_arena *arena) {
    xv_builder list;
    unsigned i;
    xv_list_begin(&list, arena, g_anchor_count);
    for (i = 0; i < g_anchor_count; ++i) {
        const xo_anchor *a = &g_anchors[i];
        xv_builder m;
        xv_map_begin(&m, arena, 8);
        xv_map_put(&m, "name", xv_str(arena, a->name));
        xv_map_put(&m, "element", xv_str(arena, a->spec));
        xv_map_put(&m, "projection", xv_str(arena, xo_projection_name(a->projection)));
        xv_map_put(&m, "effect", xv_str(arena, a->effect));
        xv_map_put(&m, "text_effect", xv_str(arena, a->text_effect));
        xv_map_put(&m, "in_use", xv_bool(a->in_use));
        xv_map_put(&m, "open", xv_bool(a->resolved));
        xv_map_put(&m, "drawing", xv_bool(a->attached));
        xv_map_put(&m, "display_list", xv_str(arena, a->resolved ? a->host_list : ""));
        xv_map_put(&m, "draw_calls", xv_int(a->draws));
        xv_map_put(&m, "items_drawn", xv_int(a->items));
        xv_list_push(&list, xv_end(&m));
    }
    return xv_end(&list);
}
