// SPDX-License-Identifier: MIT
#ifndef X_VALUE_H
#define X_VALUE_H
/* Values and the arena they live in. Pure C, no Windows, unit tested natively. */
#include <stddef.h>
#include <stdint.h>
#include "../include/DLTBOverlayAPI.h"

typedef struct x_chunk x_chunk;
typedef struct x_arena {
    x_chunk *head;
    size_t used;  /* bytes handed out since the last reset */
    size_t limit; /* refuse beyond this; 0 means 8 MiB */
} x_arena;

void *xa_alloc(x_arena *a, size_t bytes); /* zeroed, 8-byte aligned, NULL when over the limit */
void xa_reset(x_arena *a);                /* keeps one chunk for reuse */
void xa_free(x_arena *a);
char *xa_strn(x_arena *a, const char *s, size_t n);

dltbx_value xv_nil(void);
dltbx_value xv_bool(int b);
dltbx_value xv_int(int64_t i);
dltbx_value xv_num(double n);
dltbx_value xv_strn(x_arena *a, const char *s, size_t n);
dltbx_value xv_str(x_arena *a, const char *s);

/* Growable list and map builders. A failed allocation turns the result into nil. */
typedef struct xv_builder {
    x_arena *a;
    dltbx_value *items;
    uint32_t count, cap;
    int is_map, failed;
} xv_builder;
void xv_list_begin(xv_builder *b, x_arena *a, uint32_t hint);
void xv_list_push(xv_builder *b, dltbx_value v);
void xv_map_begin(xv_builder *b, x_arena *a, uint32_t hint);
void xv_map_put(xv_builder *b, const char *key, dltbx_value v);
dltbx_value xv_end(xv_builder *b);

/* Readers. Every one tolerates NULL and the wrong type. */
const dltbx_value *xv_get(const dltbx_value *map, const char *key);
const dltbx_value *xv_at(const dltbx_value *list, uint32_t index);
int xv_is_number(const dltbx_value *v);
double xv_to_num(const dltbx_value *v, double fallback);
int64_t xv_to_int(const dltbx_value *v, int64_t fallback);
int xv_to_bool(const dltbx_value *v, int fallback);
const char *xv_to_str(const dltbx_value *v, const char *fallback);
/* Fills out[0..n) from a list of numbers or from a map keyed x,y,z,w / r,g,b,a.
   Returns how many components were present. */
int xv_to_vec(const dltbx_value *v, float *out, int n);

#endif
