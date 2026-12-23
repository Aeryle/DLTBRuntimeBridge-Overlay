// SPDX-License-Identifier: MIT
#ifndef X_OVERLAY_H
#define X_OVERLAY_H
/*
 * The overlay renderer.
 *
 * It does not hook the graphics API and draws nothing of its own. It asks the
 * game's GUI for an immediate-mode component (gui::IIMComponent, the class the
 * game's own HUD widgets derive from), attaches it to an existing element, and
 * answers that component's Draw call. So text is set in the game's fonts,
 * images come from the game's atlases, colours from its palette, and the
 * result is composited, scaled and hidden with the element it is attached to:
 * a layer anchored to the map screen exists exactly while the map is open.
 */
#include "x_scene.h"

#define XO_MAX_ANCHORS 24

/* How an anchor places items given in world coordinates.
   CAMERA: through the GUI camera of the host's window.
   MAP: the host is the map's icon layer; a world position is a fixed place in it
        and the game itself moves, zooms and tilts the layer.
   MAP_SCREEN: the host is drawn over the screen; positions come from the
        projection fitted to the game's own icons each frame. */
enum { XO_PROJECT_NONE = 0, XO_PROJECT_CAMERA = 1, XO_PROJECT_MAP = 2, XO_PROJECT_MAP_SCREEN = 3 };
const char *xo_projection_name(int projection);
int xo_projection_from_name(const char *name);

/* Derives the draw slot and builds the component vtables. Returns 0 (and
   logs why) when the engine does not look the way the renderer needs. */
int xo_init(void);
int xo_available(void);
/* The virtual slot Draw was found in, or -1. For diagnostics. */
int xo_draw_slot(void);
const char *xo_unavailable_reason(void);

/* Names an element spec ("Menu3dMapLayer", "MenuStash/list") so layers can say
   anchor = "map". Redefining replaces. */
/* effect / text_effect: the game GUI effects the anchor's images and text are drawn with; NULL or ""
   for none, and a NULL text_effect means the same as effect. */
int xo_define_anchor(const char *name, const char *spec, int projection, const char *effect, const char *text_effect);

/* Game update thread, once per update: find host elements, attach components. */
void xo_tick(uint32_t tick);

/* The scene, locked for a script operation. */
xs_scene *xo_scene_begin(void);
void xo_scene_end(void);

dltbx_value xo_status(x_arena *a);
/* World position through an anchor's projection: screen pixels, or for a MAP
   anchor the position inside the icon layer. 0 when it is behind the camera or
   the projection is unavailable. */
int xo_project(const char *anchor, const float world[3], float screen[2]);

#endif
