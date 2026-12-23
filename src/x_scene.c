// SPDX-License-Identifier: MIT
#include "x_scene.h"
#include <stdlib.h>
#include <string.h>

static void copy_text(char *dst, size_t cap, const char *src) {
    size_t n = src ? strlen(src) : 0;
    if (n >= cap) n = cap - 1;
    if (n) memcpy(dst, src, n);
    dst[n] = 0;
}

void xs_init(xs_scene *s) { memset(s, 0, sizeof *s); s->next_layer_id = 1; }

void xs_free(xs_scene *s) {
    unsigned i;
    for (i = 0; i < XS_MAX_LAYERS; ++i) free(s->layers[i].items);
    memset(s, 0, sizeof *s);
    s->next_layer_id = 1;
}

static int anchor_ok(const char *anchor) {
    size_t n, i;
    if (!anchor) return 0;
    n = strlen(anchor);
    if (!n || n >= XS_ANCHOR_MAX) return 0;
    for (i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)anchor[i];
        if (c < 0x20 || c == 0x7f) return 0;
    }
    return 1;
}

xs_layer *xs_layer_create(xs_scene *s, uint64_t owner, const char *anchor, int32_t order, const char **error) {
    unsigned i;
    if (!anchor_ok(anchor)) { if (error) *error = "anchor must be a short printable name"; return NULL; }
    for (i = 0; i < XS_MAX_LAYERS; ++i) {
        xs_layer *l = &s->layers[i];
        if (l->id) continue;
        memset(l, 0, sizeof *l);
        l->id = s->next_layer_id++;
        if (!s->next_layer_id) s->next_layer_id = 1;
        l->owner = owner;
        copy_text(l->anchor, sizeof l->anchor, anchor);
        l->order = order;
        l->visible = 1;
        l->opacity = 1.0f;
        l->next_item_id = 1;
        s->revision++;
        return l;
    }
    if (error) *error = "layer capacity exhausted";
    return NULL;
}

xs_layer *xs_layer_find(xs_scene *s, uint64_t owner, uint32_t id) {
    unsigned i;
    if (!id) return NULL;
    for (i = 0; i < XS_MAX_LAYERS; ++i)
        if (s->layers[i].id == id && s->layers[i].owner == owner) return &s->layers[i];
    return NULL;
}

void xs_layer_destroy(xs_scene *s, xs_layer *layer) {
    free(layer->items);
    memset(layer, 0, sizeof *layer);
    s->revision++;
}

void xs_layer_clear(xs_scene *s, xs_layer *layer) {
    layer->count = 0;
    s->revision++;
}

unsigned xs_release_owner(xs_scene *s, uint64_t owner) {
    unsigned i, n = 0;
    for (i = 0; i < XS_MAX_LAYERS; ++i)
        if (s->layers[i].id && s->layers[i].owner == owner) { xs_layer_destroy(s, &s->layers[i]); n++; }
    return n;
}

static void set_rgba(xs_color *c, float r, float g, float b, float a) {
    c->rgba[0] = r; c->rgba[1] = g; c->rgba[2] = b; c->rgba[3] = a; c->name[0] = 0;
}

xs_item *xs_item_add(xs_scene *s, xs_layer *layer, xs_kind kind, const char **error) {
    xs_item *it;
    if (kind < XS_TEXT || kind > XS_MARKER) { if (error) *error = "unknown item kind"; return NULL; }
    if (layer->count >= XS_MAX_ITEMS_PER_LAYER) { if (error) *error = "layer is full"; return NULL; }
    if (layer->count == layer->cap) {
        uint32_t cap = layer->cap ? layer->cap * 2 : 32;
        xs_item *n;
        if (cap > XS_MAX_ITEMS_PER_LAYER) cap = XS_MAX_ITEMS_PER_LAYER;
        n = (xs_item *)realloc(layer->items, (size_t)cap * sizeof(xs_item));
        if (!n) { if (error) *error = "out of memory"; return NULL; }
        layer->items = n; layer->cap = cap;
    }
    it = &layer->items[layer->count++];
    memset(it, 0, sizeof *it);
    it->id = layer->next_item_id++;
    if (!layer->next_item_id) layer->next_item_id = 1;
    it->kind = (uint8_t)kind;
    it->visible = 1;
    it->scale = 1.0f;
    it->opacity = 1.0f;
    set_rgba(&it->color, 1, 1, 1, 1);
    set_rgba(&it->text_color, 1, 1, 1, 1);
    set_rgba(&it->outline_color, 0, 0, 0, 1);
    it->font_size = 20.0f;
    it->outline_size = 1.0f;
    copy_text(it->font, sizeof it->font, "Rajdhani");
    copy_text(it->style, sizeof it->style, "Bold");
    if (kind == XS_RECT) copy_text(it->image, sizeof it->image, "white");
    if (kind == XS_MARKER) {
        it->w = it->h = 32.0f;
        it->align_x = it->align_y = XS_ALIGN_CENTER;
        it->label_dy = 22.0f;
        it->font_size = 16.0f;
        it->outline = 1;
    }
    if (kind == XS_IMAGE) it->align_x = it->align_y = XS_ALIGN_START;
    s->revision++;
    return it;
}

xs_item *xs_item_find(xs_layer *layer, uint32_t id) {
    uint32_t i;
    /* ids are handed out in order and removal keeps order, so this is a binary search */
    uint32_t lo = 0, hi = layer->count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (layer->items[mid].id < id) lo = mid + 1; else hi = mid;
    }
    if (lo < layer->count && layer->items[lo].id == id) return &layer->items[lo];
    /* an id counter that wrapped breaks the ordering; fall back to a scan */
    for (i = 0; i < layer->count; ++i) if (layer->items[i].id == id) return &layer->items[i];
    return NULL;
}

int xs_item_remove(xs_scene *s, xs_layer *layer, uint32_t id) {
    xs_item *it = xs_item_find(layer, id);
    size_t index;
    if (!it) return 0;
    index = (size_t)(it - layer->items);
    memmove(it, it + 1, (layer->count - index - 1) * sizeof(xs_item));
    layer->count--;
    s->revision++;
    return 1;
}

static const char *const kind_names[] = {"", "text", "image", "rect", "marker"};
int xs_kind_from_name(const char *name) {
    int i;
    if (!name) return 0;
    for (i = 1; i <= 4; ++i) if (strcmp(name, kind_names[i]) == 0) return i;
    return 0;
}
const char *xs_kind_name(int kind) { return (kind >= 1 && kind <= 4) ? kind_names[kind] : "?"; }

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int xs_parse_color(const dltbx_value *v, xs_color *out) {
    if (!v) return 0;
    if (v->type == DLTBX_STR && v->v.s) {
        const char *s = v->v.s;
        size_t n = strlen(s);
        if (s[0] == '#') {
            int d[8], i;
            size_t digits = n - 1;
            if (digits != 3 && digits != 4 && digits != 6 && digits != 8) return 0;
            for (i = 0; i < (int)digits; ++i) { d[i] = hex_digit(s[1 + i]); if (d[i] < 0) return 0; }
            if (digits <= 4) {
                float a = digits == 4 ? (float)(d[3] * 17) / 255.0f : 1.0f;
                set_rgba(out, (float)(d[0] * 17) / 255.0f, (float)(d[1] * 17) / 255.0f, (float)(d[2] * 17) / 255.0f, a);
            } else {
                float a = digits == 8 ? (float)(d[6] * 16 + d[7]) / 255.0f : 1.0f;
                set_rgba(out, (float)(d[0] * 16 + d[1]) / 255.0f, (float)(d[2] * 16 + d[3]) / 255.0f,
                         (float)(d[4] * 16 + d[5]) / 255.0f, a);
            }
            return 1;
        }
        if (!n || n >= sizeof out->name) return 0;
        {
            size_t i;
            for (i = 0; i < n; ++i) {
                char c = s[i];
                int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
                if (!ok) return 0;
            }
        }
        set_rgba(out, 1, 1, 1, 1);
        copy_text(out->name, sizeof out->name, s);
        return 1;
    }
    {
        float c[4] = {1, 1, 1, 1};
        int got = xv_to_vec(v, c, 4);
        if (got < 3) return 0;
        set_rgba(out, c[0], c[1], c[2], got >= 4 ? c[3] : 1.0f);
        return 1;
    }
}

static int parse_align(const dltbx_value *v, uint8_t *out) {
    const char *s = xv_to_str(v, NULL);
    if (!s) return 0;
    if (!strcmp(s, "left") || !strcmp(s, "top") || !strcmp(s, "start")) { *out = XS_ALIGN_START; return 1; }
    if (!strcmp(s, "center") || !strcmp(s, "middle")) { *out = XS_ALIGN_CENTER; return 1; }
    if (!strcmp(s, "right") || !strcmp(s, "bottom") || !strcmp(s, "end")) { *out = XS_ALIGN_END; return 1; }
    return 0;
}

static int parse_space(const dltbx_value *v, uint8_t *out) {
    const char *s = xv_to_str(v, NULL);
    if (!s) return 0;
    if (!strcmp(s, "local")) { *out = XS_LOCAL; return 1; }
    if (!strcmp(s, "normalized")) { *out = XS_NORM; return 1; }
    if (!strcmp(s, "screen")) { *out = XS_SCREEN; return 1; }
    if (!strcmp(s, "world")) { *out = XS_WORLD; return 1; }
    return 0;
}

static int finite_f(double n) { return n == n && n < 1e30 && n > -1e30; }

/* One property. Returns 1 when applied, 0 with *error otherwise. */
static int apply_one(xs_item *it, const char *key, const dltbx_value *v, const char **error) {
#define NUM(field) do { double n = xv_to_num(v, 0.0); if (!xv_is_number(v) || !finite_f(n)) { *error = "expected a finite number"; return 0; } it->field = (float)n; return 1; } while (0)
#define TEXT(field) do { const char *s = xv_to_str(v, NULL); if (!s) { *error = "expected a string"; return 0; } copy_text(it->field, sizeof it->field, s); return 1; } while (0)
#define FLAG(field) do { if (!v || (v->type != DLTBX_BOOL && !xv_is_number(v))) { *error = "expected a boolean"; return 0; } it->field = (uint8_t)xv_to_bool(v, 0); return 1; } while (0)
    if (!strcmp(key, "x")) NUM(x);
    if (!strcmp(key, "y")) NUM(y);
    if (!strcmp(key, "w") || !strcmp(key, "width")) NUM(w);
    if (!strcmp(key, "h") || !strcmp(key, "height")) NUM(h);
    if (!strcmp(key, "pos")) {
        float p[2];
        if (xv_to_vec(v, p, 2) != 2) { *error = "pos expects {x, y}"; return 0; }
        it->x = p[0]; it->y = p[1]; return 1;
    }
    if (!strcmp(key, "size")) {
        float p[2];
        if (xv_is_number(v)) { it->w = it->h = (float)xv_to_num(v, 0.0); return 1; }
        if (xv_to_vec(v, p, 2) != 2) { *error = "size expects a number or {w, h}"; return 0; }
        it->w = p[0]; it->h = p[1]; return 1;
    }
    if (!strcmp(key, "world")) {
        float p[3];
        if (xv_to_vec(v, p, 3) != 3) { *error = "world expects {x, y, z}"; return 0; }
        memcpy(it->world, p, sizeof p);
        it->space = XS_WORLD;
        return 1;
    }
    if (!strcmp(key, "space")) { if (!parse_space(v, &it->space)) { *error = "space expects local, normalized, screen or world"; return 0; } return 1; }
    if (!strcmp(key, "visible")) FLAG(visible);
    if (!strcmp(key, "opacity")) NUM(opacity);
    if (!strcmp(key, "rotation")) NUM(rotation);
    if (!strcmp(key, "scale")) NUM(scale);
    if (!strcmp(key, "min_zoom")) NUM(min_zoom);
    if (!strcmp(key, "max_zoom")) NUM(max_zoom);
    if (!strcmp(key, "clamp")) FLAG(clamp_to_edge);
    if (!strcmp(key, "image") || !strcmp(key, "icon")) TEXT(image);
    if (!strcmp(key, "text") || !strcmp(key, "label")) TEXT(text);
    if (!strcmp(key, "tag")) TEXT(tag);
    if (!strcmp(key, "font")) TEXT(font);
    if (!strcmp(key, "style")) TEXT(style);
    if (!strcmp(key, "font_size")) NUM(font_size);
    if (!strcmp(key, "label_dx")) NUM(label_dx);
    if (!strcmp(key, "label_dy")) NUM(label_dy);
    if (!strcmp(key, "uppercase")) FLAG(uppercase);
    if (!strcmp(key, "shadow")) FLAG(shadow);
    if (!strcmp(key, "outline")) {
        if (xv_is_number(v)) { it->outline_size = (float)xv_to_num(v, 1.0); it->outline = it->outline_size > 0.0f; return 1; }
        FLAG(outline);
    }
    if (!strcmp(key, "color")) { if (!xs_parse_color(v, &it->color)) { *error = "color expects #RRGGBB[AA], {r,g,b[,a]} or a palette name"; return 0; } return 1; }
    if (!strcmp(key, "text_color")) { if (!xs_parse_color(v, &it->text_color)) { *error = "text_color expects #RRGGBB[AA], {r,g,b[,a]} or a palette name"; return 0; } return 1; }
    if (!strcmp(key, "outline_color")) { if (!xs_parse_color(v, &it->outline_color)) { *error = "outline_color expects #RRGGBB[AA], {r,g,b[,a]} or a palette name"; return 0; } return 1; }
    if (!strcmp(key, "align")) { if (!parse_align(v, &it->align_x)) { *error = "align expects left, center or right"; return 0; } return 1; }
    if (!strcmp(key, "valign")) { if (!parse_align(v, &it->align_y)) { *error = "valign expects top, middle or bottom"; return 0; } return 1; }
    if (!strcmp(key, "kind")) return 1; /* accepted so a described item can be fed back */
    *error = "unknown property";
    return 0;
#undef NUM
#undef TEXT
#undef FLAG
}

int xs_item_apply(xs_scene *s, xs_item *item, const dltbx_value *props, const char **error) {
    static char message[96];
    xs_item scratch;
    uint32_t i;
    const char *why = NULL;
    if (!props || props->type == DLTBX_NIL) return 1;
    if (props->type == DLTBX_LIST && props->count == 0) return 1; /* an empty Lua table */
    if (props->type != DLTBX_MAP) { if (error) *error = "properties must be a table with named fields"; return 0; }
    /* all or nothing: a bad field must not leave the item half updated */
    scratch = *item;
    for (i = 0; i < props->count; ++i) {
        const dltbx_value *k = &props->v.items[2 * i];
        const char *key = xv_to_str(k, NULL);
        if (!key) { if (error) *error = "property names must be strings"; return 0; }
        if (!apply_one(&scratch, key, &props->v.items[2 * i + 1], &why)) {
            if (error) {
                size_t kn = strlen(key), wn = strlen(why);
                if (kn > 40) kn = 40;
                if (wn > 50) wn = 50;
                memcpy(message, key, kn);
                memcpy(message + kn, ": ", 2);
                memcpy(message + kn + 2, why, wn);
                message[kn + 2 + wn] = 0;
                *error = message;
            }
            return 0;
        }
    }
    if (scratch.opacity < 0.0f) scratch.opacity = 0.0f;
    if (scratch.opacity > 1.0f) scratch.opacity = 1.0f;
    *item = scratch;
    s->revision++;
    return 1;
}

static dltbx_value describe_color(const xs_color *c, x_arena *a) {
    xv_builder b;
    int i;
    if (c->name[0]) return xv_str(a, c->name);
    xv_list_begin(&b, a, 4);
    for (i = 0; i < 4; ++i) xv_list_push(&b, xv_num(c->rgba[i]));
    return xv_end(&b);
}

dltbx_value xs_item_describe(const xs_item *it, x_arena *a) {
    static const char *const spaces[] = {"local", "normalized", "screen", "world"};
    static const char *const aligns_x[] = {"left", "center", "right"};
    static const char *const aligns_y[] = {"top", "middle", "bottom"};
    xv_builder b, w;
    xv_map_begin(&b, a, 32);
    xv_map_put(&b, "id", xv_int(it->id));
    xv_map_put(&b, "kind", xv_str(a, xs_kind_name(it->kind)));
    xv_map_put(&b, "space", xv_str(a, spaces[it->space & 3]));
    xv_map_put(&b, "x", xv_num(it->x));
    xv_map_put(&b, "y", xv_num(it->y));
    xv_map_put(&b, "w", xv_num(it->w));
    xv_map_put(&b, "h", xv_num(it->h));
    if (it->space == XS_WORLD) {
        xv_list_begin(&w, a, 3);
        xv_list_push(&w, xv_num(it->world[0])); xv_list_push(&w, xv_num(it->world[1])); xv_list_push(&w, xv_num(it->world[2]));
        xv_map_put(&b, "world", xv_end(&w));
    }
    xv_map_put(&b, "visible", xv_bool(it->visible));
    xv_map_put(&b, "opacity", xv_num(it->opacity));
    xv_map_put(&b, "rotation", xv_num(it->rotation));
    xv_map_put(&b, "scale", xv_num(it->scale));
    xv_map_put(&b, "color", describe_color(&it->color, a));
    xv_map_put(&b, "text_color", describe_color(&it->text_color, a));
    xv_map_put(&b, "outline_color", describe_color(&it->outline_color, a));
    xv_map_put(&b, "image", xv_str(a, it->image));
    xv_map_put(&b, "text", xv_str(a, it->text));
    xv_map_put(&b, "tag", xv_str(a, it->tag));
    xv_map_put(&b, "font", xv_str(a, it->font));
    xv_map_put(&b, "style", xv_str(a, it->style));
    xv_map_put(&b, "font_size", xv_num(it->font_size));
    xv_map_put(&b, "align", xv_str(a, aligns_x[it->align_x % 3]));
    xv_map_put(&b, "valign", xv_str(a, aligns_y[it->align_y % 3]));
    xv_map_put(&b, "outline", it->outline ? xv_num(it->outline_size) : xv_bool(0));
    xv_map_put(&b, "shadow", xv_bool(it->shadow));
    xv_map_put(&b, "uppercase", xv_bool(it->uppercase));
    xv_map_put(&b, "clamp", xv_bool(it->clamp_to_edge));
    xv_map_put(&b, "label_dx", xv_num(it->label_dx));
    xv_map_put(&b, "label_dy", xv_num(it->label_dy));
    return xv_end(&b);
}

unsigned xs_layers_for_anchor(xs_scene *s, const char *anchor, xs_layer **out, unsigned cap) {
    unsigned i, n = 0, j;
    for (i = 0; i < XS_MAX_LAYERS && n < cap; ++i) {
        xs_layer *l = &s->layers[i];
        if (!l->id || strcmp(l->anchor, anchor) != 0) continue;
        /* insertion sort by (order, id): few layers, stable result */
        for (j = n; j > 0 && (out[j - 1]->order > l->order || (out[j - 1]->order == l->order && out[j - 1]->id > l->id)); --j)
            out[j] = out[j - 1];
        out[j] = l;
        n++;
    }
    return n;
}
