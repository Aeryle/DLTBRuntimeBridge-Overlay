// SPDX-License-Identifier: MIT
#ifndef X_SCENE_H
#define X_SCENE_H
/*
 * The retained overlay scene: layers of items that scripts declare once and the
 * renderer draws every frame. Pure C, no engine types, unit tested natively.
 *
 * Retained on purpose. A Lua entry has an instruction budget, so a script could
 * never re-issue a few hundred map markers per frame; it states what exists and
 * the native side keeps drawing it, re-projecting as the host element moves.
 */
#include "x_value.h"

#define XS_MAX_LAYERS 64
#define XS_MAX_ITEMS_PER_LAYER 8192
#define XS_ANCHOR_MAX 96

typedef enum xs_kind { XS_TEXT = 1, XS_IMAGE = 2, XS_RECT = 3, XS_MARKER = 4 } xs_kind;

/* Where an item's x,y live. */
typedef enum xs_space {
    XS_LOCAL = 0,  /* units of the host element (the game's 1920x1080 layout space) */
    XS_NORM = 1,   /* 0..1 across the host element */
    XS_SCREEN = 2, /* screen position, mapped into the host element each frame */
    XS_WORLD = 3   /* world position, projected through the host's camera each frame */
} xs_space;

typedef enum xs_align { XS_ALIGN_START = 0, XS_ALIGN_CENTER = 1, XS_ALIGN_END = 2 } xs_align;

typedef struct xs_color {
    float rgba[4];
    char name[32]; /* a game palette name such as "menu_white"; wins over rgba when set */
} xs_color;

typedef struct xs_item {
    uint32_t id;
    uint8_t kind, space, visible, align_x, align_y;
    uint8_t outline, shadow, uppercase, clamp_to_edge;
    float x, y, w, h;
    float world[3];
    float rotation; /* degrees, about the item's centre */
    float scale, opacity;
    float min_zoom, max_zoom; /* reserved for map zoom gating; 0,0 means always */
    xs_color color;      /* image / rect tint, or the text colour of a text item */
    xs_color text_color; /* label colour of a marker */
    xs_color outline_color;
    float font_size, outline_size;
    float label_dx, label_dy; /* marker label offset from the icon centre */
    char font[24], style[24];
    char image[64];
    char text[128];
    char tag[32]; /* free text for the script's own bookkeeping */
} xs_item;

typedef struct xs_layer {
    uint32_t id; /* 0 means the slot is free */
    uint64_t owner;
    char anchor[XS_ANCHOR_MAX];
    int32_t order;
    uint8_t visible;
    float opacity;
    xs_item *items;
    uint32_t count, cap, next_item_id;
} xs_layer;

typedef struct xs_scene {
    xs_layer layers[XS_MAX_LAYERS];
    uint32_t next_layer_id;
    uint64_t revision; /* bumped by every change; lets the renderer cache */
} xs_scene;

void xs_init(xs_scene *s);
void xs_free(xs_scene *s);

/* Returns the new layer or NULL (no free slot, or a bad anchor); *error says why. */
xs_layer *xs_layer_create(xs_scene *s, uint64_t owner, const char *anchor, int32_t order, const char **error);
/* Only the owner sees its layers; another owner's id reads as missing. */
xs_layer *xs_layer_find(xs_scene *s, uint64_t owner, uint32_t id);
void xs_layer_destroy(xs_scene *s, xs_layer *layer);
void xs_layer_clear(xs_scene *s, xs_layer *layer);
unsigned xs_release_owner(xs_scene *s, uint64_t owner);

xs_item *xs_item_add(xs_scene *s, xs_layer *layer, xs_kind kind, const char **error);
xs_item *xs_item_find(xs_layer *layer, uint32_t id);
int xs_item_remove(xs_scene *s, xs_layer *layer, uint32_t id);

/* Applies a property map to an item. Unknown keys are an error, so a typo is
   reported instead of silently drawing the default. Returns 1, or 0 with *error. */
int xs_item_apply(xs_scene *s, xs_item *item, const dltbx_value *props, const char **error);
/* The same properties, read back. */
dltbx_value xs_item_describe(const xs_item *item, x_arena *a);

int xs_kind_from_name(const char *name);
const char *xs_kind_name(int kind);

/* "#RGB", "#RRGGBB", "#RRGGBBAA", {r,g,b[,a]} in 0..1, or a palette name. */
int xs_parse_color(const dltbx_value *v, xs_color *out);
/* Layers of one anchor in draw order. Fills out[] with pointers, returns the count. */
unsigned xs_layers_for_anchor(xs_scene *s, const char *anchor, xs_layer **out, unsigned cap);

#endif
