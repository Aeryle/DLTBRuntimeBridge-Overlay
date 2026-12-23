// SPDX-License-Identifier: MIT
#ifndef X_SCRIPT_H
#define X_SCRIPT_H
/* The operations scripts can invoke, and the table a script host binds to. */
#include "x_value.h"

struct dltb_api;
/* The module's state lock (see x_script.c). xsc_init once, before anything else. */
void xsc_init(void);
void xsc_enter(void);
void xsc_leave(void);
double xsc_clock(void);
/* The Bridge table and our client id, once registered; ops that read the world
   and the inventory go through them. */
void xsc_set_bridge(const void *api, uint64_t client_id);
void xsc_set_paths(const wchar_t *module_dir);
/* Game update thread, once per update, after the overlay tick. Runs the host's
   tick handler (the script timers). */
void xsc_tick(uint32_t tick, double seconds);
const dltbx_script_api *xsc_api(void);

/* Sets the map's extents (xmin, zmin, xmax, zmax), rotation and icon scale (0 = follow the game's icons). */
void xsc_map_config(const float extents[4], float rotation, float icon_scale);

#endif
