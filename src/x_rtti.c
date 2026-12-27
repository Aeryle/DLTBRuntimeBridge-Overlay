// SPDX-License-Identifier: MIT
#include "x_rtti.h"
#include "x_log.h"
#include <string.h>

#define XR_MAX_HANDLES 16384
#define XR_MAX_LIST 8192

/* ERTTIType, as far as CRTTIField::GetValue distinguishes them. The numbering
   is the engine's; the names are ours, inferred from how many bytes GetValue
   copies for each and from the order of CRTTIField::Variant's constructors. */
enum {
    XT_I8 = 0x01, XT_U8 = 0x02, XT_I16 = 0x03, XT_U16 = 0x04, XT_I32 = 0x05, XT_U32 = 0x06, XT_I64 = 0x07, XT_U64 = 0x08,
    XT_FLOAT = 0x09, XT_DOUBLE = 0x0a, XT_BOOL = 0x0b, XT_STRING = 0x0c, XT_VEC2 = 0x0d, XT_VEC3 = 0x0e, XT_VEC4 = 0x0f,
    XT_ENUM_A = 0x14, XT_ENUM_B = 0x15, XT_QUAT = 0x1d, XT_MTX34 = 0x20, XT_MTX44 = 0x21, XT_AABB = 0x45,
    XT_BLOB16 = 0x53, XT_PSTRING = 0x54
};

static void *g_handles[XR_MAX_HANDLES];
static uint32_t g_handle_count, g_tick;
static int g_range_slot = -1; /* vtable index of CRTTIField::GetDataRange */

int xr_ready(void) { return g_eng.group_ok[XG_RTTI]; }
int xr_range_slot(void) { return g_range_slot; }

int xr_init(void) {
    /* CRTTI::FindFieldAtOffset asks each field for its data range through a
       virtual call: "call qword ptr [rax + disp]". That displacement is the slot. */
    const unsigned char *code = (const unsigned char *)XE(crtti_find_field_at_offset);
    unsigned i;
    g_range_slot = -1;
    if (!xr_ready() || !code || !xe_readable(code, 0x100)) return 0;
    for (i = 0; i + 6 < 0x100; ++i) {
        if (code[i] == 0xFF && code[i + 1] == 0x90) {
            uint32_t disp;
            memcpy(&disp, code + i + 2, 4);
            if (disp && disp % 8 == 0 && disp < 0x400) { g_range_slot = (int)(disp / 8); break; }
        }
        if (code[i] == 0xFF && code[i + 1] == 0x50 && code[i + 2] % 8 == 0 && code[i + 2] >= 0x20 && code[i + 2] < 0x80) {
            g_range_slot = code[i + 2] / 8; break;
        }
    }
    if (g_range_slot < 0) xl_log(XL_WARN, "reflection: field range call not recognised; object and list fields are unavailable, plain values still read");
    else xl_log(XL_DEBUG, "reflection: field range is virtual slot %d", g_range_slot);
    return 1;
}

void xr_begin_tick(uint32_t tick) { g_tick = tick; g_handle_count = 0; }

uint64_t xr_handle(void *object) {
    uint32_t i;
    if (!xe_plausible_object(object)) return 0;
    for (i = 0; i < g_handle_count; ++i) if (g_handles[i] == object) return ((uint64_t)g_tick << 16) | (i + 1);
    if (g_handle_count >= XR_MAX_HANDLES) return 0;
    g_handles[g_handle_count++] = object;
    return ((uint64_t)g_tick << 16) | g_handle_count;
}

void *xr_object(uint64_t handle) {
    uint32_t index = (uint32_t)(handle & 0xffff);
    if ((uint32_t)(handle >> 16) != g_tick || !index || index > g_handle_count) return NULL;
    return g_handles[index - 1];
}

static const void *class_of(void *object) {
    const void *rtti;
    if (!xe_plausible_object(object)) return NULL;
    rtti = xe_rtti_of(object);
    if (!rtti || !xe_readable(rtti, 0x40)) return NULL;
    return rtti;
}

const char *xr_class_name(void *object) {
    const void *rtti = class_of(object);
    const char *name = rtti ? xe_rtti_class_name(rtti) : NULL;
    return (name && xe_readable(name, 2)) ? name : NULL;
}

int xr_is_a(void *object, const char *class_name) {
    const void *rtti = class_of(object);
    return rtti ? xe_rtti_from_class(rtti, class_name) : 0;
}

const char *xr_type_name(unsigned type) {
    switch (type) {
    case XT_I8: return "int8"; case XT_U8: return "uint8"; case XT_I16: return "int16"; case XT_U16: return "uint16";
    case XT_I32: return "int32"; case XT_U32: return "uint32"; case XT_I64: return "int64"; case XT_U64: return "uint64";
    case XT_FLOAT: return "float"; case XT_DOUBLE: return "double"; case XT_BOOL: return "bool"; case XT_STRING: return "string";
    case XT_VEC2: return "vec2"; case XT_VEC3: return "vec3"; case XT_VEC4: return "vec4"; case XT_QUAT: return "quat";
    case XT_MTX34: return "mtx34"; case XT_MTX44: return "mtx44"; case XT_AABB: return "aabb";
    case XT_ENUM_A: case XT_ENUM_B: return "enum"; case XT_PSTRING: return "pstring"; case XT_BLOB16: return "blob16";
    default: return "other";
    }
}

static int field_range(const void *field, uint32_t *offset, uint32_t *size) {
    void **vtable;
    if (g_range_slot < 0) return 0;
    vtable = *(void ***)field;
    if (!xe_readable(vtable, (size_t)(g_range_slot + 1) * sizeof(void *))) return 0;
    *offset = 0; *size = 0;
    return ((unsigned char (*)(const void *, uint32_t *, uint32_t *))vtable[g_range_slot])(field, offset, size) != 0;
}

static dltbx_value floats(const float *f, int n, x_arena *a) {
    xv_builder b;
    int i;
    xv_list_begin(&b, a, (uint32_t)n);
    for (i = 0; i < n; ++i) xv_list_push(&b, xv_num(f[i]));
    return xv_end(&b);
}

dltbx_value xr_fields(void *object, x_arena *a) {
    xv_builder list;
    const void *rtti = class_of(object);
    const x_ttl_vec *fields;
    const void **data;
    uint32_t n, i;
    xv_list_begin(&list, a, 32);
    if (!rtti) return xv_end(&list);
    fields = xe_rtti_fields(rtti);
    n = x_ttl_vec_size(fields);
    data = (const void **)x_ttl_vec_data(fields);
    if (n > 4096 || (n && !xe_readable(data, (size_t)n * sizeof(void *)))) return xv_end(&list);
    for (i = 0; i < n; ++i) {
        const void *field = data[i];
        xv_builder m;
        const char *name;
        unsigned type;
        uint32_t offset = 0, size = 0;
        if (!field || !xe_readable(field, 0x20)) continue;
        name = xe_field_name(field);
        type = xe_field_type(field);
        xv_map_begin(&m, a, 5);
        xv_map_put(&m, "name", xv_str(a, (name && xe_readable(name, 1)) ? name : "?"));
        xv_map_put(&m, "type", xv_str(a, xr_type_name(type)));
        xv_map_put(&m, "type_id", xv_int(type));
        if (field_range(field, &offset, &size)) {
            xv_map_put(&m, "offset", xv_int(offset));
            xv_map_put(&m, "size", xv_int(size));
        }
        xv_list_push(&list, xv_end(&m));
    }
    return xv_end(&list);
}

/* A field GetValue does not handle: an object pointer or a vector of them. */
static int read_reference(void *object, const void *field, dltbx_value *out, x_arena *a, const char **error) {
    uint32_t offset = 0, size = 0;
    const unsigned char *at;
    if (!field_range(field, &offset, &size) || !size || offset > 0x100000) { *error = "this field's type cannot be read"; return 0; }
    at = (const unsigned char *)object + offset;
    if (!xe_readable(at, size)) { *error = "field is outside the object"; return 0; }
    if (size == sizeof(void *)) {
        void *target;
        memcpy(&target, at, sizeof target);
        if (!target) { *out = xv_nil(); return 1; }
        {
            uint64_t handle = xr_handle(target);
            if (!handle) { *error = "this field's type cannot be read"; return 0; }
            *out = xv_int((int64_t)handle);
            return 1;
        }
    }
    if (size == sizeof(x_ttl_vec)) {
        x_ttl_vec vec;
        void **items;
        uint32_t n, i;
        xv_builder list;
        memcpy(&vec, at, sizeof vec);
        n = x_ttl_vec_size(&vec);
        items = (void **)x_ttl_vec_data(&vec);
        if (n > XR_MAX_LIST) { *error = "list is implausibly long"; return 0; }
        if (n && !xe_readable(items, (size_t)n * sizeof(void *))) { *error = "this field's type cannot be read"; return 0; }
        xv_list_begin(&list, a, n);
        for (i = 0; i < n; ++i) {
            uint64_t handle = items[i] ? xr_handle(items[i]) : 0;
            /* one element that is not an object means this is not a list of objects at all */
            if (items[i] && !handle) { *error = "this field's type cannot be read"; return 0; }
            xv_list_push(&list, handle ? xv_int((int64_t)handle) : xv_nil());
        }
        *out = xv_end(&list);
        return 1;
    }
    *error = "this field's type cannot be read";
    return 0;
}

int xr_read(void *object, const char *name, dltbx_value *out, x_arena *a, const char **error) {
    const void *rtti = class_of(object), *field;
    *out = xv_nil();
    if (!rtti) { *error = "not a reflected object"; return 0; }
    field = xe_rtti_find_field(rtti, name);
    if (!field || !xe_readable(field, 0x20)) { *error = "no such field"; return 0; }
    return xr_read_field(object, field, xe_field_type(field), out, a, error);
}

int xr_read_field(void *object, const void *field, unsigned type, dltbx_value *out, x_arena *a, const char **error) {
    __declspec(align(16)) unsigned char variant[0x80];
    *out = xv_nil();
    memset(variant, 0, sizeof variant);
    xe_variant_init(variant);
    if (!xe_field_value(field, object, variant)) return read_reference(object, field, out, a, error);
    switch (type) {
    case XT_BOOL: *out = xv_bool(variant[0] != 0); break;
    case XT_I8: *out = xv_int((int8_t)variant[0]); break;
    case XT_U8: *out = xv_int(variant[0]); break;
    case XT_I16: { int16_t v; memcpy(&v, variant, 2); *out = xv_int(v); break; }
    case XT_U16: { uint16_t v; memcpy(&v, variant, 2); *out = xv_int(v); break; }
    case XT_I32: case XT_ENUM_A: case XT_ENUM_B: { int32_t v; memcpy(&v, variant, 4); *out = xv_int(v); break; }
    case XT_U32: { uint32_t v; memcpy(&v, variant, 4); *out = xv_int(v); break; }
    case XT_I64: case XT_U64: { int64_t v; memcpy(&v, variant, 8); *out = xv_int(v); break; }
    case XT_FLOAT: { float v; memcpy(&v, variant, 4); *out = xv_num(v); break; }
    case XT_DOUBLE: { double v; memcpy(&v, variant, 8); *out = xv_num(v); break; }
    case XT_VEC2: *out = floats((const float *)variant, 2, a); break;
    case XT_VEC3: *out = floats((const float *)variant, 3, a); break;
    case XT_VEC4: case XT_QUAT: *out = floats((const float *)variant, 4, a); break;
    case XT_MTX34: *out = floats((const float *)variant, 12, a); break;
    case XT_MTX44: *out = floats((const float *)variant, 16, a); break;
    case XT_AABB: *out = floats((const float *)variant, 6, a); break;
    case XT_STRING: {
        size_t n = 0;
        const char *text = x_ttl_text(variant, &n);
        *out = (text && xe_readable(text, n)) ? xv_strn(a, text, n) : xv_strn(a, "", 0);
        break;
    }
    default: {
        /* let the engine print it: right for any type it knows, whatever we call it */
        x_cstr text_value = X_TTL_EMPTY;
        size_t n = 0;
        const char *text;
        xe_variant_to_string(variant, &text_value, field);
        text = x_ttl_text(&text_value, &n);
        *out = (text && xe_readable(text, n)) ? xv_strn(a, text, n) : xv_strn(a, "", 0);
        xe_string_destroy(&text_value);
        break;
    }
    }
    xe_variant_release(variant, type);
    return 1;
}
