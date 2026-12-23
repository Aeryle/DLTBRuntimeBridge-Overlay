// SPDX-License-Identifier: MIT
#include "x_map.h"
#include "x_gui.h"
#include "x_log.h"
#include "x_rtti.h"
#include <math.h>
#include <string.h>

#define XM_LAYER_REFIT_TICKS 30
#define XM_RESOLVE_TICKS 30
#define XM_POKE_TICKS 180
#define XM_MAX_SAMPLES 384

static struct {
    float extents[4];
    float rotation, icon_scale_override;
    char source[XG_SPEC_MAX];
    x_mtx34 rot;
    int rot_valid;
    float rot_built_for;
    xg_ref icons;
    int icons_resolved;
    uint32_t tick, next_resolve_tick, next_layer_tick, poked_until;
    xf_line fx, fz;
    int extents_from_icons, announced;
    float buffer_w, buffer_h;
    unsigned sampled;
    xm_projection work;
} g_map = {{-1100.0f, -1200.0f, 1600.0f, 1500.0f}, -90.0f, 0.0f, "Menu3dMapLayer/locations"};

static SRWLOCK g_publish_lock = SRWLOCK_INIT;
static xm_projection g_published;

void xm_configure(const float extents[4], float rotation, float icon_scale) {
    memcpy(g_map.extents, extents, sizeof g_map.extents);
    g_map.rotation = rotation;
    g_map.icon_scale_override = icon_scale;
    g_map.rot_valid = 0;
    g_map.next_layer_tick = 0;
    g_map.announced = 0;
}

void xm_set_source(const char *spec) {
    if (spec && spec[0] && strlen(spec) < sizeof g_map.source) strcpy_s(g_map.source, sizeof g_map.source, spec);
    g_map.icons_resolved = 0;
    g_map.next_resolve_tick = 0;
}

void xm_poke(void) { g_map.poked_until = g_map.tick + XM_POKE_TICKS; }
int xm_wanted(void) { return g_map.tick < g_map.poked_until; }

static void publish(void) {
    AcquireSRWLockExclusive(&g_publish_lock);
    g_published = g_map.work;
    ReleaseSRWLockExclusive(&g_publish_lock);
}

void xm_snapshot(xm_projection *out) {
    AcquireSRWLockShared(&g_publish_lock);
    *out = g_published;
    ReleaseSRWLockShared(&g_publish_lock);
}

static void to_map_space(const xm_projection *p, const float world[3], float *wx, float *wz) {
    float dx = world[0] - p->cx, dz = world[2] - p->cz;
    *wx = p->cx + p->r00 * dx + p->r02 * dz;
    *wz = p->cz + p->r20 * dx + p->r22 * dz;
}

/* The inverse of to_map_space: the rotation is orthonormal, so its transpose undoes it. */
void xm_from_map_space(const xm_projection *p, const float map[3], float world[3]) {
    float dx = map[0] - p->cx, dz = map[2] - p->cz;
    world[0] = p->cx + p->r00 * dx + p->r20 * dz;
    world[1] = map[1];
    world[2] = p->cz + p->r02 * dx + p->r22 * dz;
}

int xm_to_layer(const xm_projection *p, const float world[3], float local[2]) {
    float wx, wz;
    if (!p->layer_valid) return 0;
    to_map_space(p, world, &wx, &wz);
    local[0] = p->ax * wx + p->bx;
    local[1] = p->az * wz + p->bz;
    return local[0] == local[0] && local[1] == local[1];
}

int xm_to_screen(const xm_projection *p, const float world[3], float screen[2]) {
    float wx, wz;
    double u, v;
    if (!p->screen_valid) return 0;
    to_map_space(p, world, &wx, &wz);
    if (!xf_apply_homography(&p->screen, wx, wz, &u, &v)) return 0;
    screen[0] = (float)u; screen[1] = (float)v;
    return 1;
}

static void build_rotation(void) {
    if (g_map.rot_valid && g_map.rot_built_for == g_map.rotation) return;
    memset(&g_map.rot, 0, sizeof g_map.rot);
    g_map.rot.m[0] = g_map.rot.m[5] = g_map.rot.m[10] = 1.0f;
    /* as the game does it: an identity matrix, then rotation_xyz(0, angle, 0) */
    if (g_map.rotation != 0.0f) xe_mtx34_rotation_xyz(&g_map.rot, 0.0f, g_map.rotation, 0.0f);
    g_map.rot_built_for = g_map.rotation;
    g_map.rot_valid = 1;
}

const char *xm_source(void) { return g_map.source; }

/* Module state lock held. The world-to-map-space part of the projection alone, which does not need
   the icons: as fitted when the map has been sampled, else from the configured extents and angle. */
int xm_frame(xm_projection *out) {
    *out = g_map.work;
    if (out->r00 == 0.0f && out->r02 == 0.0f && out->r20 == 0.0f && out->r22 == 0.0f) {
        if (!g_eng.group_ok[XG_MAP]) return 0;
        build_rotation();
        out->cx = 0.5f * (g_map.extents[0] + g_map.extents[2]);
        out->cz = 0.5f * (g_map.extents[1] + g_map.extents[3]);
        out->r00 = g_map.rot.m[0]; out->r02 = g_map.rot.m[2];
        out->r20 = g_map.rot.m[8]; out->r22 = g_map.rot.m[10];
    }
    return 1;
}

static int read_floats(void *object, const char *field, float *out, int n, x_arena *a) {
    dltbx_value v;
    const char *error = NULL;
    if (!xr_read(object, field, &v, a, &error)) return 0;
    if (n == 1) { if (!xv_is_number(&v)) return 0; out[0] = (float)xv_to_num(&v, 0); return 1; }
    return xv_to_vec(&v, out, n) == n;
}

static void fit_layer(void) {
    xm_projection *p = &g_map.work;
    float xmin = g_map.extents[0], zmin = g_map.extents[1], xmax = g_map.extents[2], zmax = g_map.extents[3];
    g_map.extents_from_icons = 0;
    p->layer_valid = 0;
    if (g_map.fx.valid && g_map.fz.valid) {
        double fit_xmax = -g_map.fx.offset / g_map.fx.slope, fit_zmax = -g_map.fz.offset / g_map.fz.slope;
        int agrees = fabs(fit_xmax - xmax) <= 0.01 * fabs(xmax - xmin) + 1.0 && fabs(fit_zmax - zmax) <= 0.01 * fabs(zmax - zmin) + 1.0;
        if (!agrees && g_map.buffer_w > 0 && g_map.buffer_h > 0) {
            /* this level's map covers other ground than configured: the far edges are where the
               game's own icons reach zero, the near edges one layer size further on */
            xmax = (float)fit_xmax; zmax = (float)fit_zmax;
            xmin = xmax + (float)(g_map.buffer_w / g_map.fx.slope);
            zmin = zmax + (float)(g_map.buffer_h / g_map.fz.slope);
            g_map.extents_from_icons = 1;
        }
        p->ax = (float)g_map.fx.slope; p->bx = (float)g_map.fx.offset;
        p->az = (float)g_map.fz.slope; p->bz = (float)g_map.fz.offset;
        p->layer_valid = 1;
    } else if (g_map.buffer_w > 0 && g_map.buffer_h > 0 && xmax != xmin && zmax != zmin) {
        /* fewer than two icons to read: the game's formula with the configured extents */
        p->ax = -g_map.buffer_w / (xmax - xmin); p->bx = -p->ax * xmax;
        p->az = -g_map.buffer_h / (zmax - zmin); p->bz = -p->az * zmax;
        p->layer_valid = 1;
    }
    build_rotation();
    p->cx = 0.5f * (xmin + xmax);
    p->cz = 0.5f * (zmin + zmax);
    p->r00 = g_map.rot.m[0]; p->r02 = g_map.rot.m[2];
    p->r20 = g_map.rot.m[8]; p->r22 = g_map.rot.m[10];
}

static void announce(void) {
    const xm_projection *p = &g_map.work;
    int state = !p->layer_valid ? 0 : ((g_map.fx.valid && g_map.fz.valid) ? (g_map.extents_from_icons ? 3 : 2) : 1);
    if (state == g_map.announced) return;
    g_map.announced = state;
    if (state == 2)
        xl_log(XL_INFO, "map: icon layer mapping read from %u of the game's own icons (error %.2f / %.2f units); it agrees with the configured extents", g_map.fx.used,
               g_map.fx.rms, g_map.fz.rms);
    else if (state == 3)
        xl_log(XL_WARN, "map: the game's icons place the map's far corner at (%.0f, %.0f), not the configured (%.0f, %.0f); using what the icons say. "
                        "If markers sit rotated or shifted, set extents and rotation under [map] in the INI",
               -g_map.fx.offset / g_map.fx.slope, -g_map.fz.offset / g_map.fz.slope, g_map.extents[2], g_map.extents[3]);
    else if (state == 1)
        xl_log(XL_INFO, "map: too few icons to read the layer mapping from; using the configured extents");
}

void xm_tick(uint32_t tick, int want_layer, int want_screen) {
    static double wx[XM_MAX_SAMPLES], wz[XM_MAX_SAMPLES], bx[XM_MAX_SAMPLES], by[XM_MAX_SAMPLES];
    static double sx[XM_MAX_SAMPLES], sz[XM_MAX_SAMPLES], su[XM_MAX_SAMPLES], sv[XM_MAX_SAMPLES];
    static float scales[XM_MAX_SAMPLES], aspects[XM_MAX_SAMPLES];
    static x_arena arena;
    x_ttl_span span = {0, 0};
    void **kids, *manager;
    unsigned n = 0, ns = 0, nscale = 0, naspect = 0, i, step;
    int refit_layer;
    g_map.tick = tick;
    if (tick <= g_map.poked_until) want_layer = want_screen = 1;
    if (!g_eng.group_ok[XG_MAP] || (!want_layer && !want_screen)) return;
    if (g_map.icons_resolved && !xg_still_valid(&g_map.icons)) g_map.icons_resolved = 0;
    if (!g_map.icons_resolved) {
        if (g_map.work.screen_valid) { g_map.work.screen_valid = 0; publish(); }
        if (tick < g_map.next_resolve_tick) return;
        g_map.next_resolve_tick = tick + XM_RESOLVE_TICKS;
        if (!xg_resolve(g_map.source, &g_map.icons)) return;
        g_map.icons_resolved = 1;
        g_map.next_layer_tick = 0;
    }
    refit_layer = !g_map.work.layer_valid || tick >= g_map.next_layer_tick;
    if (!refit_layer && !want_screen) return;
    manager = xe_cmgr();
    if (manager) {
        g_map.buffer_w = (float)xe_cmgr_screen_width(manager, 0);
        g_map.buffer_h = (float)xe_cmgr_screen_height(manager, 0);
    }
    xe_cel_children(g_map.icons.engine_element, &span);
    kids = (void **)span.data;
    if (!span.count || span.count > 20000 || !kids || !xe_readable(kids, (size_t)span.count * sizeof(void *))) span.count = 0;
    /* a crowded map: read an even spread of icons rather than the first few hundred */
    step = span.count > XM_MAX_SAMPLES ? (span.count + XM_MAX_SAMPLES - 1) / XM_MAX_SAMPLES : 1;
    for (i = 0; i < span.count && n < XM_MAX_SAMPLES; i += step) {
        void *iel, *context;
        float world[3], buffer[2], screen[2], value;
        if (!kids[i] || !xe_readable(kids[i], 0x140)) continue;
        iel = xe_cel_to_i(kids[i]);
        if (!iel || !xe_readable(iel, 0x48)) continue;
        context = xe_iel_data_context(iel);
        if (!context || !xr_is_a(context, "Gui3dMapLocationData")) continue;
        xa_reset(&arena);
        if (!read_floats(context, "m_WorldPos", world, 3, &arena)) continue;
        if (refit_layer && read_floats(context, "m_BufferPos", buffer, 2, &arena)) {
            wx[n] = world[0]; wz[n] = world[2]; bx[n] = buffer[0]; by[n] = buffer[1];
            n++;
        }
        /* (-1000, -1000) is what the game stores for an icon behind the camera */
        if (want_screen && read_floats(context, "m_ScreenPos", screen, 2, &arena) && screen[0] > -999.0f && screen[1] > -999.0f) {
            sx[ns] = world[0]; sz[ns] = world[2]; su[ns] = screen[0]; sv[ns] = screen[1];
            ns++;
        }
        if (read_floats(context, "m_Scale", &value, 1, &arena) && value > 0.001f && value < 1000.0f) {
            float aspect = 1.0f;
            scales[nscale++] = value;
            if (read_floats(context, "m_IconAspect", &aspect, 1, &arena) && aspect > 0.01f && aspect < 100.0f) aspects[naspect++] = aspect;
        }
    }
    g_map.sampled = span.count ? (n > ns ? n : ns) : 0;
    if (refit_layer) {
        xf_fit_line(wx, bx, n, 1.0, &g_map.fx);
        xf_fit_line(wz, by, n, 1.0, &g_map.fz);
        fit_layer();
        g_map.next_layer_tick = tick + XM_LAYER_REFIT_TICKS;
        announce();
    }
    if (g_map.icon_scale_override > 0.0f) g_map.work.icon_sx = g_map.work.icon_sy = g_map.icon_scale_override;
    else if (nscale) {
        float scale = xf_median(scales, nscale), aspect = naspect ? xf_median(aspects, naspect) : 1.0f;
        g_map.work.icon_sx = scale;
        g_map.work.icon_sy = scale * aspect;
    } else if (!(g_map.work.icon_sx > 0.0f)) g_map.work.icon_sx = g_map.work.icon_sy = 1.0f;
    if (want_screen) {
        xf_homography fit;
        if (xf_fit_homography(sx, sz, su, sv, ns, 2.0, &fit)) { g_map.work.screen = fit; g_map.work.screen_valid = 1; }
        else g_map.work.screen_valid = 0;
    } else g_map.work.screen_valid = 0;
    publish();
}

dltbx_value xm_state(x_arena *a) {
    const xm_projection *p = &g_map.work;
    xv_builder m, e;
    xv_map_begin(&m, a, 16);
    xv_map_put(&m, "open", xv_bool(g_map.icons_resolved));
    xv_map_put(&m, "ready", xv_bool(p->layer_valid));
    xv_map_put(&m, "fitted", xv_bool(g_map.fx.valid && g_map.fz.valid));
    xv_map_put(&m, "icons", xv_int(g_map.sampled));
    xv_map_put(&m, "error", xv_num(g_map.fx.rms > g_map.fz.rms ? g_map.fx.rms : g_map.fz.rms));
    xv_map_put(&m, "screen_ready", xv_bool(p->screen_valid));
    xv_map_put(&m, "screen_error", xv_num(p->screen_valid ? p->screen.rms : 0.0));
    xv_map_put(&m, "screen_icons", xv_int(p->screen_valid ? p->screen.used : 0));
    xv_map_put(&m, "rotation", xv_num(g_map.rotation));
    xv_map_put(&m, "icon_scale_x", xv_num(p->icon_sx));
    xv_map_put(&m, "icon_scale_y", xv_num(p->icon_sy));
    xv_map_put(&m, "layer_w", xv_num(g_map.buffer_w));
    xv_map_put(&m, "layer_h", xv_num(g_map.buffer_h));
    xv_map_put(&m, "extents_from_icons", xv_bool(g_map.extents_from_icons));
    xv_list_begin(&e, a, 4);
    if (g_map.extents_from_icons && p->layer_valid) {
        float xmax = -p->bx / p->ax, zmax = -p->bz / p->az;
        xv_list_push(&e, xv_num(2 * p->cx - xmax)); xv_list_push(&e, xv_num(2 * p->cz - zmax));
        xv_list_push(&e, xv_num(xmax)); xv_list_push(&e, xv_num(zmax));
    } else {
        for (int i = 0; i < 4; ++i) xv_list_push(&e, xv_num(g_map.extents[i]));
    }
    xv_map_put(&m, "extents", xv_end(&e));
    return xv_end(&m);
}
