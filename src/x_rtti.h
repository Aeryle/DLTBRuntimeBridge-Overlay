// SPDX-License-Identifier: MIT
#ifndef X_RTTI_H
#define X_RTTI_H
/*
 * Reading game objects through the engine's own reflection (CRTTI).
 *
 * Every gameplay and GUI data class registers its fields by name, and the
 * engine exports the functions that look a field up and fetch its value. So a
 * read here is "class X, field m_Y" resolved by the game itself: no offsets of
 * ours, nothing to re-find after a game update.
 *
 * Objects are handed to scripts as handles that live for one update tick. A
 * script holds no pointer across frames, so it cannot read an object the game
 * has since freed.
 */
#include "x_engine.h"
#include "x_value.h"

int xr_ready(void);
/* Finds the virtual slots the reader needs by looking at how the engine's own
   exported code calls them. Returns 1; pointer and list fields stay unavailable
   when the pattern is not found, scalar reads are unaffected. */
int xr_init(void);
/* The virtual slot found for a field's data range, or -1. For diagnostics. */
int xr_range_slot(void);

void xr_begin_tick(uint32_t tick);
uint64_t xr_handle(void *object);      /* 0 when the object is not a plausible reflected object */
void *xr_object(uint64_t handle);      /* NULL when stale or unknown */

const char *xr_class_name(void *object);
int xr_is_a(void *object, const char *class_name);
/* List of {name, type, kind} for the object's class, base classes included when the engine lists them. */
dltbx_value xr_fields(void *object, x_arena *a);
/* Reads one field. Scalars, strings and vectors come back as values; a field
   holding an object comes back as a handle, a field holding objects as a list
   of handles. Returns 0 with *error when the field does not exist or cannot be read. */
int xr_read(void *object, const char *field, dltbx_value *out, x_arena *a, const char **error);
/* The same for a field already looked up in the object's class, with none of the checks that the object is one: for
   objects the engine itself has just handed out, many at a time. */
int xr_read_field(void *object, const void *field, unsigned type, dltbx_value *out, x_arena *a, const char **error);
const char *xr_type_name(unsigned type);

#endif
