// SPDX-License-Identifier: MIT
#ifndef X_TTL_H
#define X_TTL_H
/*
 * Layouts of the engine's own containers (Techland "ttl"), as read from the
 * game's code. Header only and free of Windows types so the decoders can be
 * unit tested natively against hand-built bytes.
 *
 * ttl::string / ttl::string_const<char>: one 8-byte value.
 *   top nibble 0   inline text in bytes 0..6, byte 7 = 7 - length
 *   top nibble 1   low 56 bits point at NUL-terminated text (a view)
 *   otherwise      low 56 bits point at text whose length is the u32 at ptr - 8
 * The engine itself turns an inline string into a view with
 *   (address & 0x00FFFFFFFFFFFFFF) | 0x1100000000000000
 * which is what x_ttl_view() builds for text we pass in.
 *
 * ttl::vector<T>: 16 bytes. Low 48 bits of the first word are the data pointer
 * in both modes; byte 7 is size + 1 while the elements sit in the inline slot,
 * and 0 once they are on the heap, when size and capacity are the two u32s
 * that follow.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define X_TTL_PTR_MASK 0x00FFFFFFFFFFFFFFull
#define X_TTL_VIEW_TAG 0x1100000000000000ull
#define X_TTL_EMPTY 0x0700000000000000ull
#define X_TTL_MAX_TEXT 65536u

static inline uint64_t x_ttl_view(const char *nul_terminated) {
    return ((uint64_t)(uintptr_t)nul_terminated & X_TTL_PTR_MASK) | X_TTL_VIEW_TAG;
}

/* Text of the string stored at `storage`. Returns NULL for an empty or
   implausible value. The pointer is into engine memory (or into the storage
   itself for the inline form): copy it before the owner can change. */
static inline const char *x_ttl_text(const void *storage, size_t *len_out) {
    uint64_t v;
    const char *p;
    size_t n;
    memcpy(&v, storage, 8);
    if ((v >> 60) == 0) {
        unsigned left = (unsigned)((v >> 56) & 0xf);
        if (left > 7) return NULL;
        n = 7u - left;
        if (!n) return NULL;
        if (len_out) *len_out = n;
        return (const char *)storage;
    }
    p = (const char *)(uintptr_t)(v & X_TTL_PTR_MASK);
    if (!p) return NULL;
    if ((v >> 60) == 1) {
        n = 0;
        while (n < X_TTL_MAX_TEXT && p[n]) n++;
    } else {
        uint32_t stored;
        memcpy(&stored, p - 8, 4);
        n = stored;
    }
    if (!n || n > X_TTL_MAX_TEXT) return NULL;
    if (len_out) *len_out = n;
    return p;
}

/* Copies the text into out (always terminated). Returns the bytes copied. */
static inline size_t x_ttl_copy(const void *storage, char *out, size_t cap) {
    size_t n = 0;
    const char *p = x_ttl_text(storage, &n);
    if (!cap) return 0;
    if (!p) { out[0] = 0; return 0; }
    if (n >= cap) n = cap - 1;
    memcpy(out, p, n);
    out[n] = 0;
    return n;
}

typedef struct x_ttl_vec {
    uint64_t head;
    uint32_t size, cap;
} x_ttl_vec;

static inline void *x_ttl_vec_data(const x_ttl_vec *v) { return (void *)(uintptr_t)(v->head & 0x0000FFFFFFFFFFFFull); }
static inline uint32_t x_ttl_vec_size(const x_ttl_vec *v) {
    unsigned small = (unsigned)(v->head >> 56);
    return small ? small - 1u : v->size;
}
/* A heap-mode vector over a buffer we own. The engine appends in place while
   size < cap and never frees what it did not allocate, so handing this to a
   function that fills a vector costs no engine allocation. */
static inline void x_ttl_vec_fixed(x_ttl_vec *v, void *buffer, uint32_t cap) {
    v->head = (uint64_t)(uintptr_t)buffer & 0x0000FFFFFFFFFFFFull;
    v->size = 0;
    v->cap = cap;
}

/* ttl::span as returned through a hidden pointer. */
typedef struct x_ttl_span {
    void *data;
    uint32_t count;
} x_ttl_span;

#endif
