// SPDX-License-Identifier: MIT
#include "x_value.h"
#include <stdlib.h>
#include <string.h>

struct x_chunk {
    x_chunk *next;
    size_t cap, used;
    /* payload follows */
};
#define X_CHUNK_MIN ((size_t)64 * 1024)
#define X_ARENA_DEFAULT_LIMIT ((size_t)8 * 1024 * 1024)

static void *chunk_data(x_chunk *c) { return (void *)(c + 1); }

void *xa_alloc(x_arena *a, size_t bytes) {
    size_t need = (bytes + 7u) & ~(size_t)7u;
    size_t limit = a->limit ? a->limit : X_ARENA_DEFAULT_LIMIT;
    x_chunk *c = a->head;
    void *p;
    if (need < bytes || a->used + need > limit) return NULL;
    if (!c || c->cap - c->used < need) {
        size_t cap = need > X_CHUNK_MIN ? need : X_CHUNK_MIN;
        c = (x_chunk *)malloc(sizeof(x_chunk) + cap);
        if (!c) return NULL;
        c->next = a->head; c->cap = cap; c->used = 0;
        a->head = c;
    }
    p = (char *)chunk_data(c) + c->used;
    c->used += need;
    a->used += need;
    memset(p, 0, need);
    return p;
}

void xa_reset(x_arena *a) {
    x_chunk *c = a->head, *keep = NULL;
    while (c) {
        x_chunk *next = c->next;
        /* keep the largest chunk so a steady workload stops allocating */
        if (!keep || c->cap > keep->cap) { if (keep) free(keep); keep = c; }
        else free(c);
        c = next;
    }
    if (keep) { keep->next = NULL; keep->used = 0; }
    a->head = keep;
    a->used = 0;
}

void xa_free(x_arena *a) {
    x_chunk *c = a->head;
    while (c) { x_chunk *next = c->next; free(c); c = next; }
    a->head = NULL; a->used = 0;
}

char *xa_strn(x_arena *a, const char *s, size_t n) {
    char *p = (char *)xa_alloc(a, n + 1);
    if (!p) return NULL;
    if (n) memcpy(p, s, n);
    p[n] = 0;
    return p;
}

dltbx_value xv_nil(void) { dltbx_value v; memset(&v, 0, sizeof v); return v; }
dltbx_value xv_bool(int b) { dltbx_value v = xv_nil(); v.type = DLTBX_BOOL; v.v.i = b ? 1 : 0; return v; }
dltbx_value xv_int(int64_t i) { dltbx_value v = xv_nil(); v.type = DLTBX_INT; v.v.i = i; return v; }
dltbx_value xv_num(double n) { dltbx_value v = xv_nil(); v.type = DLTBX_NUM; v.v.n = n; return v; }
dltbx_value xv_strn(x_arena *a, const char *s, size_t n) {
    dltbx_value v = xv_nil();
    char *p;
    if (!s) return v;
    if (n > 0x7fffffffu) n = 0x7fffffffu;
    p = xa_strn(a, s, n);
    if (!p) return v;
    v.type = DLTBX_STR; v.count = (uint32_t)n; v.v.s = p;
    return v;
}
dltbx_value xv_str(x_arena *a, const char *s) { return s ? xv_strn(a, s, strlen(s)) : xv_nil(); }

static void builder_begin(xv_builder *b, x_arena *a, uint32_t hint, int is_map) {
    memset(b, 0, sizeof *b);
    b->a = a; b->is_map = is_map;
    b->cap = hint ? hint : 8;
    if (is_map) b->cap *= 2;
    b->items = (dltbx_value *)xa_alloc(a, (size_t)b->cap * sizeof(dltbx_value));
    if (!b->items) b->failed = 1;
}
static int builder_room(xv_builder *b, uint32_t more) {
    if (b->failed) return 0;
    if (b->count + more > b->cap) {
        uint32_t cap = b->cap * 2 + more;
        dltbx_value *n = (dltbx_value *)xa_alloc(b->a, (size_t)cap * sizeof(dltbx_value));
        if (!n) { b->failed = 1; return 0; }
        memcpy(n, b->items, (size_t)b->count * sizeof(dltbx_value));
        b->items = n; b->cap = cap;
    }
    return 1;
}
void xv_list_begin(xv_builder *b, x_arena *a, uint32_t hint) { builder_begin(b, a, hint, 0); }
void xv_map_begin(xv_builder *b, x_arena *a, uint32_t hint) { builder_begin(b, a, hint, 1); }
void xv_list_push(xv_builder *b, dltbx_value v) {
    if (!builder_room(b, 1)) return;
    b->items[b->count++] = v;
}
void xv_map_put(xv_builder *b, const char *key, dltbx_value v) {
    dltbx_value k;
    if (!builder_room(b, 2)) return;
    k = xv_str(b->a, key);
    if (k.type != DLTBX_STR) { b->failed = 1; return; }
    b->items[b->count++] = k;
    b->items[b->count++] = v;
}
dltbx_value xv_end(xv_builder *b) {
    dltbx_value v = xv_nil();
    if (b->failed) return v;
    v.type = b->is_map ? DLTBX_MAP : DLTBX_LIST;
    v.count = b->is_map ? b->count / 2 : b->count;
    v.v.items = b->items;
    return v;
}

const dltbx_value *xv_get(const dltbx_value *map, const char *key) {
    uint32_t i;
    if (!map || map->type != DLTBX_MAP || !key) return NULL;
    for (i = 0; i < map->count; ++i) {
        const dltbx_value *k = &map->v.items[2 * i];
        if (k->type == DLTBX_STR && k->v.s && strcmp(k->v.s, key) == 0) return &map->v.items[2 * i + 1];
    }
    return NULL;
}
const dltbx_value *xv_at(const dltbx_value *list, uint32_t index) {
    if (!list || list->type != DLTBX_LIST || index >= list->count) return NULL;
    return &list->v.items[index];
}
int xv_is_number(const dltbx_value *v) { return v && (v->type == DLTBX_INT || v->type == DLTBX_NUM); }
double xv_to_num(const dltbx_value *v, double fallback) {
    if (!v) return fallback;
    if (v->type == DLTBX_NUM) return v->v.n;
    if (v->type == DLTBX_INT) return (double)v->v.i;
    return fallback;
}
int64_t xv_to_int(const dltbx_value *v, int64_t fallback) {
    if (!v) return fallback;
    if (v->type == DLTBX_INT) return v->v.i;
    if (v->type == DLTBX_NUM) {
        double n = v->v.n;
        if (n != n || n > 9.2e18 || n < -9.2e18) return fallback;
        return (int64_t)n;
    }
    return fallback;
}
int xv_to_bool(const dltbx_value *v, int fallback) {
    if (!v) return fallback;
    if (v->type == DLTBX_BOOL || v->type == DLTBX_INT) return v->v.i != 0;
    if (v->type == DLTBX_NUM) return v->v.n != 0.0;
    return fallback;
}
const char *xv_to_str(const dltbx_value *v, const char *fallback) {
    return (v && v->type == DLTBX_STR && v->v.s) ? v->v.s : fallback;
}
int xv_to_vec(const dltbx_value *v, float *out, int n) {
    static const char *const names[2][4] = {{"x", "y", "z", "w"}, {"r", "g", "b", "a"}};
    int i, got = 0;
    if (!v || n < 1 || n > 4) return 0;
    if (v->type == DLTBX_LIST) {
        for (i = 0; i < n && (uint32_t)i < v->count; ++i) {
            if (!xv_is_number(&v->v.items[i])) break;
            out[i] = (float)xv_to_num(&v->v.items[i], 0.0); got++;
        }
        return got;
    }
    if (v->type == DLTBX_MAP) {
        int set;
        for (set = 0; set < 2 && !got; ++set)
            for (i = 0; i < n; ++i) {
                const dltbx_value *c = xv_get(v, names[set][i]);
                if (!xv_is_number(c)) break;
                out[i] = (float)xv_to_num(c, 0.0); got++;
            }
    }
    return got;
}
