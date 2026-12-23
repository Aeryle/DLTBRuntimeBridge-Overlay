// SPDX-License-Identifier: MIT
#include "x_store.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

typedef struct xst_entry {
    char *key;       /* NULL: never used; tombstone: key == TOMB */
    char *text;      /* string payload */
    uint32_t hash, text_len;
    uint8_t type;    /* dltbx_type: BOOL, INT, NUM or STR */
    union { int64_t i; double n; } num;
} xst_entry;

struct xst_store {
    char name[64];
    xst_entry *slots;
    uint32_t cap, count, used; /* used counts tombstones too */
    int dirty;
    double dirty_since;
};

static char TOMB_KEY[1];
#define TOMB (TOMB_KEY)

static xst_store g_stores[XST_MAX_STORES];
static char g_dir[1024];

void xst_set_dir(const char *dir_utf8) {
    size_t n = dir_utf8 ? strlen(dir_utf8) : 0;
    if (n >= sizeof g_dir) n = sizeof g_dir - 1;
    memcpy(g_dir, dir_utf8, n);
    g_dir[n] = 0;
}

static uint32_t hash_key(const char *s) {
    uint32_t h = 2166136261u;
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
    return h ? h : 1;
}

static int name_ok(const char *name) {
    size_t n, i;
    if (!name) return 0;
    n = strlen(name);
    if (!n || n > 48) return 0;
    for (i = 0; i < n; ++i) {
        char c = name[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return 0;
    }
    return 1;
}

static int key_ok(const char *key) {
    size_t n, i;
    if (!key) return 0;
    n = strlen(key);
    if (!n || n > XST_KEY_MAX) return 0;
    for (i = 0; i < n; ++i) if ((unsigned char)key[i] < 0x20) return 0;
    return 1;
}

static xst_entry *lookup(xst_store *s, const char *key, uint32_t h, int for_insert) {
    uint32_t mask, i;
    xst_entry *tomb = NULL;
    if (!s->cap) return NULL;
    mask = s->cap - 1;
    for (i = h & mask;; i = (i + 1) & mask) {
        xst_entry *e = &s->slots[i];
        if (!e->key) return for_insert ? (tomb ? tomb : e) : NULL;
        if (e->key == TOMB) { if (!tomb) tomb = e; continue; }
        if (e->hash == h && strcmp(e->key, key) == 0) return e;
    }
}

static int grow(xst_store *s) {
    uint32_t cap = s->cap ? s->cap : 64, i;
    xst_entry *old = s->slots, *fresh;
    uint32_t old_cap = s->cap;
    while ((uint64_t)(s->count + 1) * 4 > (uint64_t)cap * 3) cap *= 2;
    fresh = (xst_entry *)calloc(cap, sizeof(xst_entry));
    if (!fresh) return 0;
    s->slots = fresh; s->cap = cap; s->used = 0;
    for (i = 0; i < old_cap; ++i) {
        xst_entry *e = &old[i];
        if (e->key && e->key != TOMB) {
            xst_entry *dst = lookup(s, e->key, e->hash, 1);
            *dst = *e;
            s->used++;
        }
    }
    free(old);
    return 1;
}

static void entry_free(xst_entry *e) {
    if (e->key && e->key != TOMB) free(e->key);
    free(e->text);
    e->text = NULL;
}

static int put(xst_store *s, const char *key, uint8_t type, int64_t i, double n, const char *text, uint32_t text_len) {
    uint32_t h = hash_key(key);
    xst_entry *e = lookup(s, key, h, 0);
    char *copy = NULL;
    if (type == DLTBX_STR) {
        copy = (char *)malloc((size_t)text_len + 1);
        if (!copy) return 0;
        memcpy(copy, text, text_len);
        copy[text_len] = 0;
    }
    if (!e) {
        char *k;
        size_t kn = strlen(key);
        if (s->count >= XST_MAX_KEYS) { free(copy); return 0; }
        if (!s->cap || (uint64_t)(s->used + 1) * 4 > (uint64_t)s->cap * 3) {
            if (!grow(s)) { free(copy); return 0; }
        }
        k = (char *)malloc(kn + 1);
        if (!k) { free(copy); return 0; }
        memcpy(k, key, kn + 1);
        e = lookup(s, key, h, 1);
        if (!e->key) s->used++;
        memset(e, 0, sizeof *e);
        e->key = k; e->hash = h;
        s->count++;
    } else {
        free(e->text);
        e->text = NULL;
    }
    e->type = type;
    e->text = copy;
    e->text_len = text_len;
    if (type == DLTBX_NUM) e->num.n = n; else e->num.i = i;
    return 1;
}

static int erase(xst_store *s, const char *key) {
    xst_entry *e = lookup(s, key, hash_key(key), 0);
    if (!e) return 0;
    entry_free(e);
    memset(e, 0, sizeof *e);
    e->key = TOMB;
    s->count--;
    return 1;
}

/* ---- file format -------------------------------------------------------
 * line 1: "DLTBXSTORE 1"
 * then one entry per line: <type char> TAB <key> TAB <value>
 *   b 0|1      i <decimal int64>      n <%.17g>      s <escaped text>
 * Escapes in key and string value: \\ \t \n \r. Unknown lines are skipped, so
 * a newer writer's additions do not make an older reader drop the whole file.
 */
static void write_escaped(FILE *f, const char *s, size_t n) {
    size_t i;
    for (i = 0; i < n; ++i) {
        char c = s[i];
        if (c == '\\') fputs("\\\\", f);
        else if (c == '\t') fputs("\\t", f);
        else if (c == '\n') fputs("\\n", f);
        else if (c == '\r') fputs("\\r", f);
        else fputc(c, f);
    }
}

static size_t unescape(char *s, size_t n) {
    size_t r = 0, w = 0;
    while (r < n) {
        char c = s[r++];
        if (c == '\\' && r < n) {
            char d = s[r++];
            c = d == 't' ? '\t' : d == 'n' ? '\n' : d == 'r' ? '\r' : d;
        }
        s[w++] = c;
    }
    s[w] = 0;
    return w;
}

#ifdef _WIN32
static int widen(const char *utf8, wchar_t *out, int cap) {
    return MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, cap) > 0;
}
#endif

static void store_path(const xst_store *s, const char *suffix, char *out, size_t cap) {
    snprintf(out, cap, "%s%s%s.store%s", g_dir, g_dir[0] ? "/" : "", s->name, suffix);
}

static FILE *open_file(const char *path, const char *mode) {
#ifdef _WIN32
    wchar_t wpath[1200], wmode[8];
    if (!widen(path, wpath, 1200) || !widen(mode, wmode, 8)) return NULL;
    return _wfopen(wpath, wmode);
#else
    return fopen(path, mode);
#endif
}

static void make_dir(void) {
    if (!g_dir[0]) return;
#ifdef _WIN32
    {
        wchar_t wdir[1200];
        if (widen(g_dir, wdir, 1200)) CreateDirectoryW(wdir, NULL);
    }
#else
    mkdir(g_dir, 0755);
#endif
}

static int replace_file(const char *from, const char *to) {
#ifdef _WIN32
    wchar_t wfrom[1200], wto[1200];
    if (!widen(from, wfrom, 1200) || !widen(to, wto, 1200)) return 0;
    return MoveFileExW(wfrom, wto, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    return rename(from, to) == 0;
#endif
}

static void load(xst_store *s) {
    char path[1100];
    FILE *f;
    char *line;
    size_t cap = XST_KEY_MAX * 2 + XST_VALUE_MAX * 2 + 64;
    store_path(s, "", path, sizeof path);
    f = open_file(path, "rb");
    if (!f) return;
    line = (char *)malloc(cap);
    if (!line) { fclose(f); return; }
    if (fgets(line, (int)cap, f) && strncmp(line, "DLTBXSTORE 1", 12) == 0) {
        while (fgets(line, (int)cap, f)) {
            size_t n = strlen(line);
            char *key, *value, *tab;
            size_t klen, vlen;
            while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
            if (n < 4 || line[1] != '\t') continue;
            key = line + 2;
            tab = strchr(key, '\t');
            if (!tab) continue;
            *tab = 0;
            value = tab + 1;
            klen = unescape(key, (size_t)(tab - key));
            vlen = (size_t)(line + n - value);
            if (!klen || klen > XST_KEY_MAX) continue;
            switch (line[0]) {
            case 'b': put(s, key, DLTBX_BOOL, value[0] == '1', 0, NULL, 0); break;
            case 'i': put(s, key, DLTBX_INT, strtoll(value, NULL, 10), 0, NULL, 0); break;
            case 'n': put(s, key, DLTBX_NUM, 0, strtod(value, NULL), NULL, 0); break;
            case 's': vlen = unescape(value, vlen); if (vlen <= XST_VALUE_MAX) put(s, key, DLTBX_STR, 0, 0, value, (uint32_t)vlen); break;
            default: break;
            }
        }
    }
    free(line);
    fclose(f);
}

xst_store *xst_find(const char *name) {
    unsigned i;
    if (!name) return NULL;
    for (i = 0; i < XST_MAX_STORES; ++i)
        if (g_stores[i].name[0] && strcmp(g_stores[i].name, name) == 0) return &g_stores[i];
    return NULL;
}

xst_store *xst_open(const char *name, const char **error) {
    unsigned i;
    xst_store *s;
    if (!name_ok(name)) { if (error) *error = "store name must be 1-48 characters of A-Z a-z 0-9 _ -"; return NULL; }
    s = xst_find(name);
    if (s) return s;
    for (i = 0; i < XST_MAX_STORES; ++i) {
        if (g_stores[i].name[0]) continue;
        s = &g_stores[i];
        memset(s, 0, sizeof *s);
        memcpy(s->name, name, strlen(name) + 1);
        load(s);
        s->dirty = 0;
        return s;
    }
    if (error) *error = "too many open stores";
    return NULL;
}

int xst_get(xst_store *s, const char *key, dltbx_value *out, x_arena *a) {
    xst_entry *e;
    if (!key_ok(key)) return 0;
    e = lookup(s, key, hash_key(key), 0);
    if (!e) return 0;
    switch (e->type) {
    case DLTBX_BOOL: *out = xv_bool(e->num.i != 0); break;
    case DLTBX_INT: *out = xv_int(e->num.i); break;
    case DLTBX_NUM: *out = xv_num(e->num.n); break;
    case DLTBX_STR: *out = xv_strn(a, e->text ? e->text : "", e->text_len); break;
    default: return 0;
    }
    return 1;
}

int xst_set(xst_store *s, const char *key, const dltbx_value *v, const char **error) {
    int ok;
    if (!key_ok(key)) { if (error) *error = "key must be 1-160 printable characters"; return 0; }
    if (!v || v->type == DLTBX_NIL) {
        if (erase(s, key)) { if (!s->dirty) s->dirty = 1; }
        return 1;
    }
    switch (v->type) {
    case DLTBX_BOOL: ok = put(s, key, DLTBX_BOOL, v->v.i != 0, 0, NULL, 0); break;
    case DLTBX_INT: ok = put(s, key, DLTBX_INT, v->v.i, 0, NULL, 0); break;
    case DLTBX_NUM:
        if (v->v.n != v->v.n) { if (error) *error = "NaN cannot be stored"; return 0; }
        ok = put(s, key, DLTBX_NUM, 0, v->v.n, NULL, 0); break;
    case DLTBX_STR:
    {
        /* measured here rather than taken from v->count: a host that leaves the count unset
           must not turn every string into an empty one */
        const char *text = v->v.s ? v->v.s : "";
        size_t length = strlen(text);
        if (length > XST_VALUE_MAX) { if (error) *error = "string value too long"; return 0; }
        ok = put(s, key, DLTBX_STR, 0, 0, text, (uint32_t)length); break;
    }
    default:
        if (error) *error = "only booleans, numbers and strings can be stored";
        return 0;
    }
    if (!ok) { if (error) *error = "store is full or out of memory"; return 0; }
    if (!s->dirty) s->dirty = 1;
    return 1;
}

uint32_t xst_count(const xst_store *s) { return s->count; }
int xst_dirty(const xst_store *s) { return s->dirty; }

dltbx_value xst_keys(xst_store *s, const char *prefix, uint32_t limit, x_arena *a) {
    xv_builder b;
    uint32_t i, n = 0;
    size_t plen = prefix ? strlen(prefix) : 0;
    xv_list_begin(&b, a, s->count < limit ? s->count : limit);
    for (i = 0; i < s->cap && n < limit; ++i) {
        xst_entry *e = &s->slots[i];
        if (!e->key || e->key == TOMB) continue;
        if (plen && strncmp(e->key, prefix, plen) != 0) continue;
        xv_list_push(&b, xv_str(a, e->key));
        n++;
    }
    return xv_end(&b);
}

/* A page of the store as one map: { items = { key = value, ... }, count = n, more = bool }.
   Pages are stable only while the store is not written to between them. */
dltbx_value xst_items(xst_store *s, const char *prefix, uint32_t limit, uint32_t offset, x_arena *a) {
    xv_builder items, page;
    uint32_t i, n = 0, skipped = 0;
    int more = 0;
    size_t plen = prefix ? strlen(prefix) : 0;
    xv_map_begin(&items, a, s->count < limit ? s->count : limit);
    for (i = 0; i < s->cap; ++i) {
        xst_entry *e = &s->slots[i];
        if (!e->key || e->key == TOMB) continue;
        if (plen && strncmp(e->key, prefix, plen) != 0) continue;
        if (skipped < offset) { skipped++; continue; }
        if (n >= limit) { more = 1; break; }
        switch (e->type) {
        case DLTBX_BOOL: xv_map_put(&items, e->key, xv_bool(e->num.i != 0)); break;
        case DLTBX_INT: xv_map_put(&items, e->key, xv_int(e->num.i)); break;
        case DLTBX_NUM: xv_map_put(&items, e->key, xv_num(e->num.n)); break;
        case DLTBX_STR: xv_map_put(&items, e->key, xv_strn(a, e->text ? e->text : "", e->text_len)); break;
        default: continue;
        }
        n++;
    }
    xv_map_begin(&page, a, 3);
    xv_map_put(&page, "items", xv_end(&items));
    xv_map_put(&page, "count", xv_int(n));
    xv_map_put(&page, "more", xv_bool(more));
    return xv_end(&page);
}

static void drop_entries(xst_store *s) {
    uint32_t i;
    for (i = 0; i < s->cap; ++i) entry_free(&s->slots[i]);
    free(s->slots);
    s->slots = NULL; s->cap = s->count = s->used = 0;
}

int xst_clear(xst_store *s) {
    if (s->count) { drop_entries(s); s->dirty = 1; }
    return 1;
}

int xst_flush(xst_store *s, const char **error) {
    char path[1100], tmp[1100];
    FILE *f;
    uint32_t i;
    int failed;
    if (!s->dirty) return 1;
    make_dir();
    store_path(s, "", path, sizeof path);
    store_path(s, ".tmp", tmp, sizeof tmp);
    f = open_file(tmp, "wb");
    if (!f) { if (error) *error = "cannot write the store file"; return 0; }
    fputs("DLTBXSTORE 1\n", f);
    for (i = 0; i < s->cap; ++i) {
        xst_entry *e = &s->slots[i];
        if (!e->key || e->key == TOMB) continue;
        fputc(e->type == DLTBX_BOOL ? 'b' : e->type == DLTBX_INT ? 'i' : e->type == DLTBX_NUM ? 'n' : 's', f);
        fputc('\t', f);
        write_escaped(f, e->key, strlen(e->key));
        fputc('\t', f);
        if (e->type == DLTBX_BOOL) fputc(e->num.i ? '1' : '0', f);
        else if (e->type == DLTBX_INT) fprintf(f, "%lld", (long long)e->num.i);
        else if (e->type == DLTBX_NUM) fprintf(f, "%.17g", e->num.n);
        else write_escaped(f, e->text ? e->text : "", e->text_len);
        fputc('\n', f);
    }
    failed = ferror(f);
    if (fclose(f) != 0) failed = 1;
    if (failed || !replace_file(tmp, path)) { if (error) *error = "cannot replace the store file"; return 0; }
    s->dirty = 0;
    s->dirty_since = 0;
    return 1;
}

unsigned xst_flush_due(double now, double min_age) {
    unsigned i, n = 0;
    for (i = 0; i < XST_MAX_STORES; ++i) {
        xst_store *s = &g_stores[i];
        if (!s->name[0] || !s->dirty) continue;
        if (s->dirty_since == 0) { s->dirty_since = now > 0 ? now : 1e-9; if (min_age > 0) continue; }
        if (now - s->dirty_since >= min_age && xst_flush(s, NULL)) n++;
    }
    return n;
}

void xst_close_all(void) {
    unsigned i;
    for (i = 0; i < XST_MAX_STORES; ++i) {
        xst_store *s = &g_stores[i];
        if (!s->name[0]) continue;
        xst_flush(s, NULL);
        drop_entries(s);
        memset(s, 0, sizeof *s);
    }
}
