// SPDX-License-Identifier: MIT
#ifndef X_STORE_H
#define X_STORE_H
/*
 * Small persistent key/value stores for scripts. Crane gives Lua no io library,
 * so a tracker has nowhere to keep "this container was looted" between sessions;
 * this is that place. Pure C apart from the file calls, unit tested natively.
 *
 * One store is one text file, rewritten whole and swapped in atomically, so a
 * crash mid-write leaves the previous file intact.
 */
#include "x_value.h"

#define XST_MAX_STORES 16
#define XST_MAX_KEYS 200000
#define XST_KEY_MAX 160
#define XST_VALUE_MAX 8192

typedef struct xst_store xst_store;

/* Directory the files live in, UTF-8. Created on first save. */
void xst_set_dir(const char *dir_utf8);
/* Opens (loading the file when it exists) or returns the already open store. */
xst_store *xst_open(const char *name, const char **error);
xst_store *xst_find(const char *name);
/* 1 when found. Strings are copied into the arena. */
int xst_get(xst_store *s, const char *key, dltbx_value *out, x_arena *a);
/* nil deletes. Accepts bool, int, number and string. */
int xst_set(xst_store *s, const char *key, const dltbx_value *v, const char **error);
uint32_t xst_count(const xst_store *s);
/* Keys starting with prefix (NULL for all), at most limit, unordered. */
dltbx_value xst_keys(xst_store *s, const char *prefix, uint32_t limit, x_arena *a);
dltbx_value xst_items(xst_store *s, const char *prefix, uint32_t limit, uint32_t offset, x_arena *a);
int xst_clear(xst_store *s);
int xst_dirty(const xst_store *s);
int xst_flush(xst_store *s, const char **error);
/* Flushes stores that have been dirty for at least min_age seconds. Returns how many were written. */
unsigned xst_flush_due(double now, double min_age);
void xst_close_all(void);

#endif
