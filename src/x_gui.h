// SPDX-License-Identifier: MIT
#ifndef X_GUI_H
#define X_GUI_H
/*
 * Access to the game's own GUI tree (the Chrome Engine gui:: library).
 *
 * The tree is: manager -> display lists -> canvas -> elements. Every element
 * has an Id (the name its .gui file gives it), and a screen such as the map is
 * an element whose Id is the symbol name ("Menu3dMap"). An element spec is a
 * path of Ids, "Root/child/child", matched anywhere in an active display list.
 *
 * Everything here must run on the game update thread with the GUI update lock
 * held (xg_lock), and every pointer it returns is only good until xg_unlock.
 */
#include "x_engine.h"

#define XG_PATH_MAX 16
#define XG_SPEC_MAX 160

typedef struct xg_ref {
    void *display_list; /* gui::CDisplayList* */
    void *element;      /* gui::IElement* (the script-side object; composite, reflected) */
    void *engine_element; /* gui::CElement* */
    uint16_t path[XG_PATH_MAX]; /* child indices from the canvas down, for cheap re-checks */
    uint8_t depth;
} xg_ref;

typedef struct xg_list_info {
    void *display_list;
    char name[96];
    int active, in_scene, layer, window;
} xg_list_info;

int xg_ready(void);
/* Takes the engine's GUI update lock the way the engine does. Gives up after a
   short spin and returns 0, so a caller skips a frame instead of stalling it. */
int xg_lock(void);
void xg_unlock(void);

unsigned xg_lists(xg_list_info *out, unsigned cap);
/* Finds the element a spec names. Searches active display lists first. */
int xg_resolve(const char *spec, xg_ref *out);
/* 1 when a previously resolved reference still names the same live element. */
int xg_still_valid(const xg_ref *ref);

typedef struct xg_element_info {
    char id[96];
    char class_name[96];
    char context_class[96];
    void *context; /* the element's data context: a reflected game object, or NULL */
    float size[3], pos[3];
    int visible, actually_visible;
    unsigned children, components;
} xg_element_info;
int xg_describe(const xg_ref *ref, xg_element_info *out);

/* Writes the tree to a text file. spec NULL dumps every display list to
   max_depth; a spec dumps that element's subtree. Returns nodes written, or -1. */
int xg_dump(const wchar_t *path, const char *spec, int max_depth);

const char *xg_object_class(void *reflected_object);

#endif
