// SPDX-License-Identifier: MIT
/* Native tests for the modules that need no game: values, scene, store, ttl layouts. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/x_fit.h"
#include "../src/x_scene.h"
#include "../src/x_store.h"
#include "../src/x_ttl.h"
#include "../src/x_value.h"

static int g_failed, g_checks;
#define CHECK(cond) do { g_checks++; if (!(cond)) { g_failed++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define NEAR(a, b) (fabs((double)(a) - (double)(b)) < 1e-4)

static dltbx_value map1(x_arena *a, const char *k, dltbx_value v) {
    xv_builder b; xv_map_begin(&b, a, 1); xv_map_put(&b, k, v); return xv_end(&b);
}

static void test_values(void) {
    x_arena a = {0};
    xv_builder b, l;
    dltbx_value m, v;
    float f[4];
    int i;
    xv_map_begin(&b, &a, 2);
    xv_map_put(&b, "n", xv_num(1.5));
    xv_map_put(&b, "i", xv_int(-7));
    xv_map_put(&b, "s", xv_str(&a, "hello"));
    xv_map_put(&b, "t", xv_bool(1));
    xv_list_begin(&l, &a, 1);
    for (i = 0; i < 100; ++i) xv_list_push(&l, xv_int(i)); /* forces growth */
    xv_map_put(&b, "l", xv_end(&l));
    m = xv_end(&b);
    CHECK(m.type == DLTBX_MAP && m.count == 5);
    CHECK(xv_to_num(xv_get(&m, "n"), 0) == 1.5);
    CHECK(xv_to_int(xv_get(&m, "i"), 0) == -7);
    CHECK(xv_to_int(xv_get(&m, "n"), 0) == 1);
    CHECK(!strcmp(xv_to_str(xv_get(&m, "s"), ""), "hello"));
    CHECK(xv_to_bool(xv_get(&m, "t"), 0) == 1);
    CHECK(xv_get(&m, "missing") == NULL);
    CHECK(xv_to_num(xv_get(&m, "s"), 9) == 9);
    CHECK(xv_get(&m, "l")->count == 100 && xv_to_int(xv_at(xv_get(&m, "l"), 99), 0) == 99);
    CHECK(xv_at(xv_get(&m, "l"), 100) == NULL);
    CHECK(xv_to_vec(xv_get(&m, "l"), f, 3) == 3 && f[2] == 2.0f);
    xv_map_begin(&b, &a, 3);
    xv_map_put(&b, "x", xv_num(1)); xv_map_put(&b, "y", xv_num(2)); xv_map_put(&b, "z", xv_num(3));
    v = xv_end(&b);
    CHECK(xv_to_vec(&v, f, 3) == 3 && f[0] == 1 && f[2] == 3);
    CHECK(xv_to_vec(&v, f, 4) == 3);
    CHECK(xv_to_vec(NULL, f, 3) == 0);
    /* the limit is a refusal, not a crash */
    { x_arena small = {0}; small.limit = 1024; CHECK(xa_alloc(&small, 4096) == NULL); CHECK(xa_alloc(&small, 512) != NULL); xa_free(&small); }
    xa_reset(&a);
    CHECK(a.used == 0);
    CHECK(xa_alloc(&a, 16) != NULL);
    xa_free(&a);
}

static void test_scene(void) {
    xs_scene *s = (xs_scene *)calloc(1, sizeof *s);
    x_arena a = {0};
    const char *err = NULL;
    xs_layer *l1, *l2, *l3, *sorted[8];
    xs_item *it;
    xs_color c;
    dltbx_value v, d;
    xv_builder b;
    uint32_t ids[5], i;
    xs_init(s);
    CHECK(xs_layer_create(s, 1, "", 0, &err) == NULL && err);
    l1 = xs_layer_create(s, 1, "map", 5, &err);
    l2 = xs_layer_create(s, 2, "map", -1, &err);
    l3 = xs_layer_create(s, 1, "hud", 0, &err);
    CHECK(l1 && l2 && l3 && l1->id != l2->id);
    CHECK(xs_layer_find(s, 1, l1->id) == l1);
    CHECK(xs_layer_find(s, 2, l1->id) == NULL); /* another owner cannot see it */
    CHECK(xs_layers_for_anchor(s, "map", sorted, 8) == 2 && sorted[0] == l2 && sorted[1] == l1);
    CHECK(xs_layers_for_anchor(s, "nothing", sorted, 8) == 0);

    it = xs_item_add(s, l1, XS_MARKER, &err);
    CHECK(it && it->id == 1 && it->visible && it->align_x == XS_ALIGN_CENTER);
    xv_map_begin(&b, &a, 8);
    { xv_builder w; xv_list_begin(&w, &a, 3); xv_list_push(&w, xv_num(10)); xv_list_push(&w, xv_num(20)); xv_list_push(&w, xv_num(30)); xv_map_put(&b, "world", xv_end(&w)); }
    xv_map_put(&b, "icon", xv_str(&a, "map_icon_addon_finished"));
    xv_map_put(&b, "color", xv_str(&a, "#ffb90b"));
    xv_map_put(&b, "text_color", xv_str(&a, "menu_white"));
    xv_map_put(&b, "label", xv_str(&a, "3/5"));
    xv_map_put(&b, "size", xv_num(24));
    xv_map_put(&b, "outline", xv_num(2));
    v = xv_end(&b);
    CHECK(xs_item_apply(s, it, &v, &err));
    CHECK(it->space == XS_WORLD && it->world[1] == 20.0f && it->w == 24.0f && it->h == 24.0f);
    CHECK(!strcmp(it->image, "map_icon_addon_finished") && !strcmp(it->text, "3/5"));
    CHECK(NEAR(it->color.rgba[0], 1.0) && NEAR(it->color.rgba[1], 185.0 / 255.0) && NEAR(it->color.rgba[3], 1.0));
    CHECK(!strcmp(it->text_color.name, "menu_white"));
    CHECK(it->outline == 1 && it->outline_size == 2.0f);

    /* a bad field leaves the item untouched and names the field */
    xv_map_begin(&b, &a, 2);
    xv_map_put(&b, "x", xv_num(99));
    xv_map_put(&b, "colour", xv_str(&a, "#fff"));
    v = xv_end(&b);
    err = NULL;
    CHECK(!xs_item_apply(s, it, &v, &err) && err && strstr(err, "colour") && it->x == 0.0f);
    v = map1(&a, "x", xv_str(&a, "nope"));
    CHECK(!xs_item_apply(s, it, &v, &err));
    v = map1(&a, "space", xv_str(&a, "sideways"));
    CHECK(!xs_item_apply(s, it, &v, &err));
    v = map1(&a, "opacity", xv_num(7));
    CHECK(xs_item_apply(s, it, &v, &err) && it->opacity == 1.0f);

    /* what describe returns can be applied again */
    d = xs_item_describe(it, &a);
    CHECK(d.type == DLTBX_MAP && !strcmp(xv_to_str(xv_get(&d, "kind"), ""), "marker"));
    CHECK(!strcmp(xv_to_str(xv_get(&d, "space"), ""), "world"));

    v = xv_str(&a, "#0f08"); CHECK(xs_parse_color(&v, &c) && NEAR(c.rgba[1], 1.0) && NEAR(c.rgba[3], 136.0 / 255.0));
    v = xv_str(&a, "#11223344"); CHECK(xs_parse_color(&v, &c) && NEAR(c.rgba[2], 0x33 / 255.0));
    v = xv_str(&a, "#12"); CHECK(!xs_parse_color(&v, &c));
    v = xv_str(&a, "#gggggg"); CHECK(!xs_parse_color(&v, &c));
    v = xv_str(&a, "not a name!"); CHECK(!xs_parse_color(&v, &c));
    { xv_builder w; xv_list_begin(&w, &a, 3); xv_list_push(&w, xv_num(0.25)); xv_list_push(&w, xv_num(0.5)); xv_list_push(&w, xv_num(1)); v = xv_end(&w); }
    CHECK(xs_parse_color(&v, &c) && NEAR(c.rgba[0], 0.25) && NEAR(c.rgba[3], 1.0));

    for (i = 0; i < 5; ++i) ids[i] = xs_item_add(s, l1, XS_TEXT, &err)->id;
    CHECK(l1->count == 6);
    CHECK(xs_item_remove(s, l1, ids[2]) && !xs_item_remove(s, l1, ids[2]));
    CHECK(xs_item_find(l1, ids[4]) && xs_item_find(l1, ids[4])->id == ids[4]);
    CHECK(xs_item_find(l1, ids[2]) == NULL && l1->count == 5);
    CHECK(xs_kind_from_name("rect") == XS_RECT && xs_kind_from_name("blob") == 0);
    CHECK(xs_item_add(s, l1, (xs_kind)9, &err) == NULL);

    { uint64_t before = s->revision; xs_layer_clear(s, l1); CHECK(l1->count == 0 && s->revision > before); }
    CHECK(xs_release_owner(s, 1) == 2);
    CHECK(xs_layer_find(s, 2, l2->id) == l2);
    CHECK(xs_layers_for_anchor(s, "map", sorted, 8) == 1);
    /* capacity is a refusal */
    for (i = 0; i < XS_MAX_LAYERS + 4; ++i) xs_layer_create(s, 3, "x", 0, &err);
    CHECK(xs_layer_create(s, 3, "x", 0, &err) == NULL);
    xs_free(s);
    free(s);
    xa_free(&a);
}

static void test_store(const char *dir) {
    x_arena a = {0};
    const char *err = NULL;
    xst_store *s;
    dltbx_value v, out;
    char key[64];
    int i;
    xst_set_dir(dir);
    CHECK(xst_open("bad name", &err) == NULL && err);
    CHECK(xst_open("../evil", &err) == NULL);
    s = xst_open("tracker", &err);
    CHECK(s && xst_open("tracker", &err) == s && xst_count(s) == 0);
    {
        dltbx_value page;
        v = xv_int(1); CHECK(xst_set(s, "p/a", &v, &err));
        v = xv_int(2); CHECK(xst_set(s, "p/b", &v, &err));
        v = xv_int(3); CHECK(xst_set(s, "q/c", &v, &err));
        page = xst_items(s, "p/", 1, 0, &a);
        CHECK(xv_to_int(xv_get(&page, "count"), 0) == 1 && xv_to_bool(xv_get(&page, "more"), 0) == 1);
        page = xst_items(s, "p/", 5, 1, &a);
        CHECK(xv_to_int(xv_get(&page, "count"), 0) == 1 && xv_to_bool(xv_get(&page, "more"), 1) == 0);
        page = xst_items(s, NULL, 100, 0, &a);
        CHECK(xv_to_int(xv_get(&page, "count"), 0) == 3 && xv_to_int(xv_get(xv_get(&page, "items"), "q/c"), 0) == 3);
        CHECK(xst_clear(s) && xst_count(s) == 0);
    }
    /* a string whose count a host left unset is still the whole string */
    memset(&v, 0, sizeof v); v.type = DLTBX_STR; v.v.s = "count left unset";
    CHECK(xst_set(s, "host", &v, &err) && xst_get(s, "host", &out, &a) && out.type == DLTBX_STR && !strcmp(out.v.s, "count left unset"));
    memset(&v, 0, sizeof v); CHECK(xst_set(s, "host", &v, &err) && !xst_get(s, "host", &out, &a) && xst_count(s) == 0);
    v = xv_bool(1); CHECK(xst_set(s, "loot:1234", &v, &err));
    v = xv_int(-42); CHECK(xst_set(s, "count", &v, &err));
    v = xv_num(0.1); CHECK(xst_set(s, "ratio", &v, &err));
    v = xv_str(&a, "tab\there\nnew\\slash"); CHECK(xst_set(s, "text with spaces", &v, &err));
    v = xv_str(&a, ""); CHECK(xst_set(s, "empty", &v, &err));
    CHECK(!xst_set(s, "", &v, &err));
    CHECK(!xst_set(s, "bad\nkey", &v, &err));
    { xv_builder b; xv_list_begin(&b, &a, 1); v = xv_end(&b); CHECK(!xst_set(s, "list", &v, &err)); }
    for (i = 0; i < 5000; ++i) { snprintf(key, sizeof key, "k%d", i); v = xv_int(i); CHECK(xst_set(s, key, &v, &err)); }
    for (i = 0; i < 5000; i += 2) { snprintf(key, sizeof key, "k%d", i); CHECK(xst_set(s, key, NULL, &err)); }
    CHECK(xst_count(s) == 5 + 2500);
    CHECK(xst_get(s, "k4999", &out, &a) && out.v.i == 4999);
    CHECK(!xst_get(s, "k4998", &out, &a));
    CHECK(xst_dirty(s));
    CHECK(xst_flush_due(100.0, 5.0) == 0); /* first sighting only starts the clock */
    CHECK(xst_flush_due(102.0, 5.0) == 0);
    CHECK(xst_flush_due(106.0, 5.0) == 1 && !xst_dirty(s));
    xst_close_all();
    CHECK(xst_find("tracker") == NULL);

    s = xst_open("tracker", &err);
    CHECK(s && xst_count(s) == 5 + 2500);
    CHECK(xst_get(s, "loot:1234", &out, &a) && out.type == DLTBX_BOOL && out.v.i == 1);
    CHECK(xst_get(s, "count", &out, &a) && out.type == DLTBX_INT && out.v.i == -42);
    CHECK(xst_get(s, "ratio", &out, &a) && out.type == DLTBX_NUM && out.v.n == 0.1);
    CHECK(xst_get(s, "text with spaces", &out, &a) && !strcmp(out.v.s, "tab\there\nnew\\slash"));
    CHECK(xst_get(s, "empty", &out, &a) && out.type == DLTBX_STR && out.count == 0);
    CHECK(xst_get(s, "k1", &out, &a) && out.v.i == 1);
    v = xst_keys(s, "loot:", 100, &a);
    CHECK(v.type == DLTBX_LIST && v.count == 1 && !strcmp(v.v.items[0].v.s, "loot:1234"));
    v = xst_keys(s, NULL, 10, &a);
    CHECK(v.count == 10);
    CHECK(xst_clear(s) && xst_count(s) == 0 && xst_flush(s, &err));
    xst_close_all();
    s = xst_open("tracker", &err);
    CHECK(s && xst_count(s) == 0);
    xst_close_all();
    xa_free(&a);
}

static void test_ttl(void) {
    uint64_t inl = 0;
    char buf[32];
    size_t n = 0;
    struct { uint32_t len, cap; char text[16]; } heap = {5, 16, "abcde"};
    uint64_t v;
    x_ttl_vec vec;
    void *slots[4];
    /* inline: "map", byte 7 = 7 - 3 */
    memcpy(&inl, "map", 3); ((unsigned char *)&inl)[7] = 4;
    CHECK(x_ttl_copy(&inl, buf, sizeof buf) == 3 && !strcmp(buf, "map"));
    inl = X_TTL_EMPTY; CHECK(x_ttl_text(&inl, &n) == NULL);
    inl = 0; memcpy(&inl, "1234567", 7); /* seven characters leave byte 7 zero */
    CHECK(x_ttl_copy(&inl, buf, sizeof buf) == 7 && !strcmp(buf, "1234567"));
    v = x_ttl_view("Menu3dMapLayer");
    CHECK((v >> 60) == 1 && x_ttl_copy(&v, buf, sizeof buf) == 14 && !strcmp(buf, "Menu3dMapLayer"));
    CHECK(x_ttl_copy(&v, buf, 5) == 4 && !strcmp(buf, "Menu"));
    v = x_ttl_view(""); CHECK(x_ttl_text(&v, &n) == NULL);
    v = ((uint64_t)(uintptr_t)heap.text & X_TTL_PTR_MASK) | 0x2000000000000000ull;
    CHECK(x_ttl_copy(&v, buf, sizeof buf) == 5 && !strcmp(buf, "abcde"));
    v = X_TTL_VIEW_TAG; CHECK(x_ttl_text(&v, &n) == NULL); /* null pointer */
    x_ttl_vec_fixed(&vec, slots, 4);
    CHECK(x_ttl_vec_size(&vec) == 0 && x_ttl_vec_data(&vec) == (void *)slots);
    vec.size = 3; CHECK(x_ttl_vec_size(&vec) == 3);
    vec.head = ((uint64_t)3 << 56) | ((uint64_t)(uintptr_t)slots & 0x0000FFFFFFFFFFFFull); /* inline mode, size 2 */
    CHECK(x_ttl_vec_size(&vec) == 2 && x_ttl_vec_data(&vec) == (void *)slots);
    CHECK(sizeof(x_ttl_vec) == 16);
}

static void test_fit(void) {
    static double x[64], z[64], u[64], v[64];
    xf_line line;
    xf_homography h;
    unsigned i, n = 40;
    double pu, pv;
    float values[5] = {3, 1, 2, 5, 4}, pair[2] = {4, 2};
    CHECK(NEAR(xf_median(values, 5), 3) && NEAR(xf_median(pair, 2), 3) && NEAR(xf_median(values, 0), 0));
    /* the game's icon layer: buffer = (1 - (W - min) / (max - min)) * size */
    for (i = 0; i < n; ++i) { x[i] = -1100 + 67.5 * i; u[i] = (1 - (x[i] + 1100) / 2700.0) * 2560; }
    xf_fit_line(x, u, n, 0.5, &line);
    CHECK(line.valid && line.used == n && fabs(-line.offset / line.slope - 1600) < 1e-6 && fabs(line.slope + 2560 / 2700.0) < 1e-9);
    u[7] += 300; u[21] -= 90; /* two stale icons */
    xf_fit_line(x, u, n, 0.5, &line);
    CHECK(line.valid && line.used == n - 2 && fabs(-line.offset / line.slope - 1600) < 1e-6);
    for (i = 0; i < n; ++i) x[i] = 5 + 0.01 * i;
    xf_fit_line(x, u, n, 0.5, &line);
    CHECK(!line.valid); /* no spread: nothing to read a slope from */
    xf_fit_line(x, u, 1, 0.5, &line);
    CHECK(!line.valid);
    /* a tilted camera over the ground plane */
    n = 0;
    for (i = 0; i < 42; ++i) {
        double gx = -1000 + 400.0 * (i % 7), gz = -1000 + 460.0 * (i / 7), w = 0.0005 * gx + 0.0004 * gz + 1.0;
        x[n] = gx; z[n] = gz; u[n] = (1.2 * gx + 0.3 * gz + 900) / w; v[n] = (-0.2 * gx + 0.9 * gz + 500) / w; n++;
    }
    CHECK(xf_fit_homography(x, z, u, v, n, 1.0, &h) && h.used == n && h.rms < 1e-5);
    CHECK(xf_apply_homography(&h, 123.0, -456.0, &pu, &pv));
    { double w = 0.0005 * 123.0 + 0.0004 * -456.0 + 1.0;
      CHECK(fabs(pu - (1.2 * 123.0 + 0.3 * -456.0 + 900) / w) < 1e-4 && fabs(pv - (-0.2 * 123.0 + 0.9 * -456.0 + 500) / w) < 1e-4); }
    CHECK(!xf_apply_homography(&h, -3000.0, -3000.0, &pu, &pv)); /* behind the camera */
    u[3] = -1000; v[3] = -1000; u[17] += 80; v[30] -= 55; /* icons the game has not refreshed */
    CHECK(xf_fit_homography(x, z, u, v, n, 1.0, &h) && h.used == n - 3 && h.rms < 1e-4);
    CHECK(xf_apply_homography(&h, 800.0, 900.0, &pu, &pv));
    { double w = 0.0005 * 800.0 + 0.0004 * 900.0 + 1.0; CHECK(fabs(pu - (1.2 * 800.0 + 0.3 * 900.0 + 900) / w) < 1e-3); }
    for (i = 0; i < n; ++i) { x[i] = 10.0 * i; z[i] = 20.0 * i; u[i] = 3.0 * i; v[i] = 4.0 * i; } /* all on one line */
    CHECK(!xf_fit_homography(x, z, u, v, n, 1.0, &h) && !h.valid);
    CHECK(!xf_fit_homography(x, z, u, v, 4, 1.0, &h));
    CHECK(!xf_apply_homography(&h, 0, 0, &pu, &pv));
}

int main(int argc, char **argv) {
    test_fit();
    test_values();
    test_scene();
    test_store(argc > 1 ? argv[1] : ".");
    test_ttl();
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
