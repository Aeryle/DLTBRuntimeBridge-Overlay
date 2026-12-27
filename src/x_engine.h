// SPDX-License-Identifier: MIT
#ifndef X_ENGINE_H
#define X_ENGINE_H
/*
 * The engine, as far as the extension touches it: a table of exported functions
 * resolved by name, and thin typed wrappers that spell out the calling
 * convention of each (MSVC x64: `this` in RCX; a member function returning a
 * class type takes a hidden result pointer in RDX; a ttl::string_const "by
 * value" argument is in fact a pointer to its 8 bytes).
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include "x_ttl.h"

enum { XG_GUI = 0, XG_IM = 1, XG_RTTI = 2, XG_MAP = 3, XG_WORLD = 4, XG_COUNT = 5 };

enum {
#define X(group, name, symbol) XB_##name,
#define XCORE(group, name, symbol) XB_##name,
#include "x_bindings.def"
#undef X
#undef XCORE
    XB_COUNT
};

typedef struct x_engine {
    HMODULE engine, core;
    void *fn[XB_COUNT];
    int group_ok[XG_COUNT];
    unsigned missing; /* exports that did not resolve */
    uintptr_t engine_lo, engine_hi; /* image range, for pointer plausibility checks */
} x_engine;

extern x_engine g_eng;

/* Resolves everything it can. Returns 1 once the engine module is loaded
   (whether or not every group resolved), 0 while it is not there yet. */
int xe_bind(void);
const char *xe_symbol(int index);
const char *xe_name(int index);
int xe_group(int index);
const char *xe_group_name(int group);

/* 1 when [p, p+bytes) is committed, readable memory. Slow (a syscall): use it
   on pointers that came from the game before the first dereference, not per item. */
int xe_readable(const void *p, size_t bytes);
/* 1 when p is an object whose first word points into a loaded game module. */
int xe_plausible_object(const void *p);

typedef struct x_vec2 { float x, y; } x_vec2;
typedef struct x_vec3 { float x, y, z; } x_vec3;
typedef __declspec(align(16)) struct x_vec4 { float x, y, z, w; } x_vec4;

#define XE(name) (g_eng.fn[XB_##name])
typedef uint64_t x_cstr; /* a ttl::string_const<char> value */

/* ---- gui::CManager ---- */
static __inline void *xe_cmgr(void) { return ((void *(*)(void))XE(cmgr_get_instance))(); }
static __inline void xe_cmgr_all_display_lists(void *m, x_ttl_vec *out) { ((void (*)(void *, x_ttl_vec *))XE(cmgr_get_all_display_lists))(m, out); }
static __inline void *xe_cmgr_update_lock(void *m) { return ((void *(*)(void *))XE(cmgr_get_update_lock))(m); }
static __inline x_vec2 xe_cmgr_world_to_screen(void *m, const x_vec3 *world, int window) {
    x_vec2 r = {0, 0};
    ((x_vec2 *(*)(void *, x_vec2 *, const x_vec3 *, int))XE(cmgr_world_to_screen))(m, &r, world, window);
    return r;
}
static __inline const float *xe_cmgr_alt_camera_mtx(void *m) { return ((const float *(*)(void *))XE(cmgr_alt_camera_mtx))(m); }
static __inline int xe_cmgr_screen_width(void *m, int window) { return ((int (*)(void *, int))XE(cmgr_screen_width))(m, window); }
static __inline int xe_cmgr_screen_height(void *m, int window) { return ((int (*)(void *, int))XE(cmgr_screen_height))(m, window); }
static __inline void *xe_cmgr_game_data(void *m) { return ((void *(*)(void *))XE(cmgr_get_game_data))(m); }

/* ---- gui::CDisplayList ---- */
static __inline size_t xe_dl_name(void *dl, char *out, size_t cap) {
    x_cstr s = X_TTL_EMPTY;
    ((x_cstr *(*)(void *, x_cstr *))XE(dl_get_name))(dl, &s);
    return x_ttl_copy(&s, out, cap);
}
static __inline int xe_dl_is_active(void *dl) { return ((unsigned char (*)(void *))XE(dl_is_active))(dl) != 0; }
static __inline int xe_dl_is_in_scene(void *dl) { return ((unsigned char (*)(void *))XE(dl_is_in_scene))(dl) != 0; }
static __inline int xe_dl_layer(void *dl) { return ((short (*)(void *))XE(dl_get_layer))(dl); }
static __inline int xe_dl_window_type(void *dl) { return ((int (*)(void *))XE(dl_get_window_type))(dl); }
static __inline void *xe_dl_canvas(void *dl) { return ((void *(*)(void *))XE(dl_get_canvas))(dl); }

/* ---- gui::CElement (engine side) and gui::IElement (script side) ---- */
static __inline void xe_cel_children(void *cel, x_ttl_span *out) { ((x_ttl_span *(*)(void *, x_ttl_span *))XE(cel_get_children_vec))(cel, out); }
static __inline void *xe_cel_to_i(void *cel) { return ((void *(*)(void *))XE(cel_to_ielement))(cel); }
static __inline void *xe_cel_from_i(void *iel) { return ((void *(*)(void *))XE(cel_from_ielement))(iel); }
static __inline size_t xe_iobj_id(void *iobj, char *out, size_t cap) {
    x_cstr s = X_TTL_EMPTY;
    ((x_cstr *(*)(void *, x_cstr *))XE(iobj_get_id))(iobj, &s);
    return x_ttl_copy(&s, out, cap);
}
static __inline int xe_iobj_is_destroyed(void *iobj) { return ((unsigned char (*)(void *))XE(iobj_is_destroyed))(iobj) != 0; }
static __inline void *xe_iel_parent(void *iel) { return ((void *(*)(void *))XE(iel_get_parent))(iel); }
static __inline int xe_iel_visible(void *iel) { return ((unsigned char (*)(void *))XE(iel_get_visible))(iel) != 0; }
static __inline int xe_iel_actually_visible(void *iel) { return ((unsigned char (*)(void *))XE(iel_is_actually_visible))(iel) != 0; }
static __inline const x_vec3 *xe_iel_actual_size(void *iel) { return ((const x_vec3 *(*)(void *))XE(iel_get_actual_size))(iel); }
static __inline const x_vec3 *xe_iel_actual_pos(void *iel) { return ((const x_vec3 *(*)(void *))XE(iel_get_actual_pos))(iel); }
static __inline void *xe_iel_data_context(void *iel) { return ((void *(*)(void *))XE(iel_get_actual_data_context))(iel); }
static __inline x_vec3 xe_iel_map_to_world(void *iel, const x_vec3 *p) {
    x_vec3 r = {0, 0, 0};
    ((x_vec3 *(*)(void *, x_vec3 *, const x_vec3 *))XE(iel_map_to_world))(iel, &r, p);
    return r;
}

/* ---- components ---- */
static __inline void *xe_icomp_create(void *iel, const void *rtti) { return ((void *(*)(void *, const void *))XE(icomp_create_component))(iel, rtti); }
static __inline unsigned xe_icomp_count(void *iel) { return ((unsigned (*)(void *))XE(icomp_get_components_count))(iel); }
static __inline void *xe_icomp_get(void *iel, unsigned index) { return ((void *(*)(void *, unsigned))XE(icomp_get_component))(iel, index); }
static __inline void xe_icomp_destroy(void *iel, void *component) { ((void (*)(void *, void *))XE(icomp_destroy_component))(iel, component); }
static __inline void *xe_icmp_element(void *component) { return ((void *(*)(void *))XE(icmp_get_element))(component); }
static __inline void *xe_iim_stti(void) { return ((void *(*)(void))XE(iim_get_stti))(); }

/* ---- gui::ImmediateContext ---- */
static __inline void xe_ic_set_cursor(void *c, float x, float y) { ((void (*)(void *, float, float))XE(ic_set_cursor_xy))(c, x, y); }
static __inline void xe_ic_set_pivot(void *c, const x_vec2 *p) { ((void (*)(void *, const x_vec2 *))XE(ic_set_pivot_v2))(c, p); }
static __inline void xe_ic_set_scale(void *c, float x, float y) { ((void (*)(void *, float, float))XE(ic_set_scale_xy))(c, x, y); }
static __inline void xe_ic_clear_scale(void *c) { ((void (*)(void *))XE(ic_clear_scale))(c); }
static __inline void xe_ic_set_rotation_z(void *c, float r) { ((void (*)(void *, float))XE(ic_set_rotation_z))(c, r); }
static __inline void xe_ic_clear_rotation(void *c) { ((void (*)(void *))XE(ic_clear_rotation))(c); }
static __inline void xe_ic_push_transform(void *c) { ((void (*)(void *))XE(ic_push_transform))(c); }
static __inline void xe_ic_pop_transform(void *c) { ((void (*)(void *))XE(ic_pop_transform))(c); }
static __inline void xe_ic_set_color(void *c, const x_vec4 *rgba) { ((void (*)(void *, const x_vec4 *))XE(ic_set_color_v4))(c, rgba); }
static __inline void xe_ic_set_color_name(void *c, const char *name) { x_cstr s = x_ttl_view(name); ((void (*)(void *, x_cstr *))XE(ic_set_color_name))(c, &s); }
static __inline void xe_ic_set_opacity(void *c, float o) { ((void (*)(void *, float))XE(ic_set_opacity))(c, o); }
static __inline void xe_ic_set_font_family(void *c, const char *name) { x_cstr s = x_ttl_view(name); ((void (*)(void *, x_cstr *))XE(ic_set_font_family))(c, &s); }
static __inline void xe_ic_set_font_style(void *c, const char *name) { x_cstr s = x_ttl_view(name); ((void (*)(void *, x_cstr *))XE(ic_set_font_style))(c, &s); }
static __inline void xe_ic_set_font_size(void *c, float size) { ((void (*)(void *, float))XE(ic_set_font_size))(c, size); }
static __inline void xe_ic_set_text_align_x(void *c, unsigned char a) { ((void (*)(void *, unsigned char))XE(ic_set_text_align_x))(c, a); }
static __inline void xe_ic_set_text_align_y(void *c, unsigned char a) { ((void (*)(void *, unsigned char))XE(ic_set_text_align_y))(c, a); }
static __inline void xe_ic_set_text_outline(void *c, int on, float size) { ((void (*)(void *, unsigned char, float))XE(ic_set_text_outline))(c, (unsigned char)(on != 0), size); }
static __inline void xe_ic_set_text_outline_color(void *c, const x_vec4 *rgba) { ((void (*)(void *, const x_vec4 *))XE(ic_set_text_outline_color))(c, rgba); }
static __inline void xe_ic_set_text_shadow(void *c, int on, float dx, float dy) { ((void (*)(void *, unsigned char, float, float))XE(ic_set_text_shadow))(c, (unsigned char)(on != 0), dx, dy); }
static __inline void xe_ic_set_text_uppercase(void *c, int on) { ((void (*)(void *, unsigned char))XE(ic_set_text_uppercase))(c, (unsigned char)(on != 0)); }
static __inline void xe_ic_clear_text_params(void *c) { ((void (*)(void *))XE(ic_clear_text_params))(c); }
static __inline void xe_ic_draw_text(void *c, const char *text) { x_cstr s = x_ttl_view(text); ((void (*)(void *, x_cstr *))XE(ic_draw_text_simple))(c, &s); }
static __inline void xe_ic_draw_text_box(void *c, const char *text, const x_vec2 *box, int flag) {
    x_cstr s = x_ttl_view(text);
    ((void (*)(void *, x_cstr *, const x_vec2 *, unsigned char))XE(ic_draw_text))(c, &s, box, (unsigned char)(flag != 0));
}
static __inline x_vec2 xe_ic_text_extents(void *c, const char *text, const x_vec2 *box, int flag) {
    x_vec2 r = {0, 0};
    x_cstr s = x_ttl_view(text);
    ((x_vec2 *(*)(void *, x_vec2 *, x_cstr *, const x_vec2 *, unsigned char))XE(ic_get_text_extents))(c, &r, &s, box, (unsigned char)(flag != 0));
    return r;
}
/* gui::ImageProxy is one pointer (a texture rectangle), zero when unset. */
typedef struct x_image { void *texture; } x_image;
static __inline int xe_img_set(x_image *img, const char *name, void *c) {
    x_cstr s = x_ttl_view(name);
    return ((unsigned char (*)(x_image *, x_cstr *, void *))XE(img_set))(img, &s, c) != 0;
}
static __inline const x_vec2 *xe_img_size(const x_image *img) { return ((const x_vec2 *(*)(const x_image *))XE(img_get_size))(img); }
static __inline void xe_ic_draw_image(void *c, x_image *img, const x_vec2 *size) {
    ((void (*)(void *, x_image *, const x_vec2 *, unsigned char, unsigned char, unsigned char))XE(ic_draw_image))(c, img, size, 0, 0, 0);
}
/* gui::EffectProxy is one pointer too (a material effect, by the name the game's effect list gives it).
   A primitive is drawn with the effect last begun, or with the plain GUI material when there is none:
   an immediate-mode component does not inherit the effect of the element it sits in. */
typedef struct x_effect { void *effect; } x_effect;
static __inline int xe_fx_set(x_effect *fx, const char *name, void *c) {
    x_cstr s = x_ttl_view(name);
    return ((unsigned char (*)(x_effect *, x_cstr *, void *))XE(fx_set))(fx, &s, c) != 0;
}
static __inline void xe_ic_begin_effect(void *c, x_effect *fx) { ((void (*)(void *, x_effect *))XE(ic_begin_effect))(c, fx); }
static __inline void xe_ic_end_effect(void *c) { ((void (*)(void *))XE(ic_end_effect))(c); }
static __inline x_vec2 xe_ic_screen_to_local(void *c, x_vec2 screen) {
    x_vec2 r = {0, 0};
    uint64_t packed;
    memcpy(&packed, &screen, 8); /* vec2 by value travels in a register */
    ((x_vec2 *(*)(void *, x_vec2 *, uint64_t))XE(ic_map_screen_to_local))(c, &r, packed);
    return r;
}

/* ---- reflection ---- */
/* CRTTIObject::GetRTTI is the third virtual of the root class; the engine's own
   CRTTIObject::GetClassNameA reaches it the same way (call [vtable + 0x10]). */
static __inline void *xe_rtti_of(void *object) { return ((void *(*)(void *))(*(void ***)object)[2])(object); }
static __inline const char *xe_rtti_class_name(const void *rtti) { return ((const char *(*)(const void *))XE(crtti_get_class_name))(rtti); }
static __inline const void *xe_rtti_find_field(const void *rtti, const char *name) { return ((const void *(*)(const void *, const char *))XE(crtti_find_field))(rtti, name); }
static __inline const x_ttl_vec *xe_rtti_fields(const void *rtti) { return ((const x_ttl_vec *(*)(const void *))XE(crtti_get_fields))(rtti); }
static __inline int xe_rtti_from_class(const void *rtti, const char *name) { return ((unsigned char (*)(const void *, const char *))XE(crtti_from_class_by_name))(rtti, name) != 0; }
static __inline const char *xe_field_name(const void *field) { return ((const char *(*)(const void *))XE(crttifield_get_name))(field); }
static __inline unsigned xe_field_type(const void *field) { return ((unsigned (*)(const void *))XE(crttifield_get_type))(field) & 0xffffu; }
static __inline int xe_field_value(const void *field, const void *object, void *variant) { return ((unsigned char (*)(const void *, const void *, void *))XE(crttifield_get_value))(field, object, variant) != 0; }
static __inline void xe_variant_init(void *variant) { ((void *(*)(void *))XE(variant_ctor))(variant); }
static __inline void xe_variant_release(void *variant, unsigned type) { ((void (*)(void *, unsigned))XE(variant_release))(variant, type); }
static __inline void xe_variant_to_string(const void *variant, x_cstr *out, const void *field) { ((x_cstr *(*)(const void *, x_cstr *, const void *))XE(variant_to_string))(variant, out, field); }
static __inline void xe_string_destroy(x_cstr *s) { ((void (*)(x_cstr *, unsigned char))XE(ttl_string_destroy))(s, 0); }
static __inline const char *xe_object_class_name(void *object) { return ((const char *(*)(void *))XE(crttiobj_get_class_name))(object); }

/* ---- math ---- */
/* mtx34: three rows of four floats; row r gives out[r] = m[4r]*x + m[4r+1]*y + m[4r+2]*z + m[4r+3]. */
typedef __declspec(align(16)) struct x_mtx34 { float m[12]; } x_mtx34;
static __inline void xe_mtx34_rotation_xyz(x_mtx34 *out, float rx, float ry, float rz) { ((void (*)(x_mtx34 *, float, float, float))XE(mtx34_rotation_xyz))(out, rx, ry, rz); }

#endif
