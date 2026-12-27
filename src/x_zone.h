// SPDX-License-Identifier: MIT
#ifndef X_ZONE_H
#define X_ZONE_H
/*
 * Restored Land's clearing progress: which squares of a zone are cleared, how many infected a square still needs, and
 * which infected are alive.
 *
 * THE ONE PART OF THIS MODULE THAT KNOWS PRIVATE LAYOUTS. The game exports nothing about this, so x_zone.c reads
 * structures of gamedll_ph_x64_rwdi.dll at offsets taken from its code. To keep that honest, every offset it uses is
 * spelled out in a piece of the game's own code that must be found, exactly once, in the loaded DLL. If one piece is
 * missing (any game update that touches this code) the whole part stays off and says so. It only reads; the two game
 * functions it calls (the local player, an infected's type) are getters.
 */
#include "x_engine.h"
#include "x_value.h"

int xz_init(HMODULE gamedll);         /* 1 when every signature was found; safe on an image that never ran */
int xz_ready(void);
const char *xz_unavailable_reason(void);
unsigned xz_signature_count(void);
/* For the harness: where a signature was found, 0 when it was not. */
uintptr_t xz_signature(unsigned index, const char **name);

/* The zone and the square at a position. *out is nil outside every zone. */
int xz_progress(const x_vec3 *at, dltbx_value *out, x_arena *a, const char **error);
/* The infected within radius that count towards clearing and are alive, plus those of the square at `at` the game
   counts but has not put into the world: {{type, kind, here, x, y, z, distance}, ...} */
int xz_enemies(const x_vec3 *at, float radius, dltbx_value *out, x_arena *a, const char **error);

#endif
