// SPDX-License-Identifier: MIT
#ifndef X_WORLD_H
#define X_WORLD_H
/*
 * Looking for objects in the loaded world, many classes in one pass.
 *
 * The Bridge's world.find answers for one class at a time and checks every object the engine returns with system
 * calls; four classes every couple of seconds is a visible stutter. This asks the engine once and recognises an
 * object by the address of its class description, which is a table lookup.
 */
#include "x_engine.h"
#include "x_value.h"

int xw_ready(void);

/* Calls visit(object, position, context) for every object whose bounds touch the sphere. Returns how many the engine
   returned, or -1 with *error. The objects are the engine's own answer to this call: good until the caller returns. */
typedef void (*xw_visit_fn)(void *object, const x_vec3 *position, void *context);
int xw_each(const x_vec3 *centre, float radius, xw_visit_fn visit, void *context, const char **error);

/* {objects = {{class, match, x, y, z, distance, <fields>}, ...}, matched, seen, id}, nearest first, at most `limit`. The rest
   of the same answer is kept until the next scan: ask for it by id, some at a time, without searching again. */
int xw_scan(const x_vec3 *centre, const dltbx_value *classes, float radius, const dltbx_value *fields, uint32_t limit,
            dltbx_value *out, x_arena *a, const char **error);
int xw_scan_more(uint32_t id, uint32_t skip, uint32_t limit, dltbx_value *out, const char **error);

#endif
