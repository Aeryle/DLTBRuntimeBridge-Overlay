// SPDX-License-Identifier: MIT
#ifndef X_MAP_H
#define X_MAP_H
/*
 * Where a world position sits on the in-game map.
 *
 * The map screen keeps its icons in one layer and moves, zooms and re-projects
 * that whole layer itself. Inside the layer an icon sits at a fixed "buffer"
 * position that is a plain function of its world position:
 *
 *     map space  W = C + R (P - C)         R: the level's map rotation, C: centre of the map extents
 *     buffer.x   = (1 - (W.x - xmin) / (xmax - xmin)) * width
 *     buffer.y   = (1 - (W.z - zmin) / (zmax - zmin)) * height
 *
 * So an overlay drawn inside that layer, at buffer positions, follows the map
 * with nothing of ours in between: the "map" anchor.
 *
 * The last two lines are not taken on trust. While the map is open the module
 * reads the game's own icons (each exposes m_WorldPos and m_BufferPos by name)
 * and fits the two straight lines, so the scale and offset in use are the
 * game's. R is built by the same engine function the game calls, from the
 * level's rotation angle; that angle and the extents default to the shipped
 * map's values and can be set from the INI or by a script.
 *
 * A second route is fitted the same way for overlays drawn over the screen
 * rather than inside the layer ("map_screen"): every icon also exposes the
 * screen position the game computed for it, and positions on flat ground seen
 * through a perspective camera are related to the screen by one projective
 * mapping, which five icons pin down.
 */
#include "x_fit.h"
#include "x_value.h"
#include <stdint.h>

typedef struct xm_projection {
    int layer_valid, screen_valid;
    float cx, cz, r00, r02, r20, r22; /* world to map space */
    float ax, bx, az, bz;             /* map space to the icon layer */
    float icon_sx, icon_sy;           /* what the game scales its own icons by, so ours keep their size on screen */
    xf_homography screen;             /* map space to screen pixels */
} xm_projection;

/* extents = xmin, zmin, xmax, zmax in metres; rotation as the level states it; icon_scale 0 = follow the game's icons. */
void xm_configure(const float extents[4], float rotation, float icon_scale);
void xm_set_source(const char *element_spec);
/* A script asked about the map: keep sampling for a while even with no map layer in use. */
void xm_poke(void);
int xm_wanted(void);
/* Game thread, GUI lock held. Samples the game's icons and refits what is wanted. */
void xm_tick(uint32_t tick, int want_layer, int want_screen);
/* Any thread: the projection as of the last tick. */
void xm_snapshot(xm_projection *out);
int xm_to_layer(const xm_projection *p, const float world[3], float local[2]);
int xm_to_screen(const xm_projection *p, const float world[3], float screen[2]);
/* m_WorldPos of a map icon is in map space; this takes it back to the world. */
void xm_from_map_space(const xm_projection *p, const float map[3], float world[3]);
int xm_frame(xm_projection *out);
const char *xm_source(void);
dltbx_value xm_state(x_arena *a);

#endif
