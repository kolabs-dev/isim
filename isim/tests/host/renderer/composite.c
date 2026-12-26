/* Exercise what transparent groups, blend modes and shadows leave behind on a surface. */
#include "host.c"
enum { N = 120 };
static int failures;
#define CHECK(ok, ...) do { if (!(ok)) { failures++; printf("line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)
static void begin(uint32_t page) {
    screen_cr = cairo_create(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, N, N));
    cairo_surface_destroy(cairo_get_target(cr));
    cairo_set_source_rgb(cr, (page >> 16 & 255) / 255., (page >> 8 & 255) / 255., (page & 255) / 255.);
    cairo_paint(cr);
}
static void end(void) { CHECK(!cairo_status(cr), "%s", cairo_status_to_string(cairo_status(cr))); cairo_destroy(cr); screen_cr = NULL; }
static uint32_t at(int x, int y) {
    cairo_surface_t *s = cairo_get_group_target(cr);
    double ox, oy; cairo_surface_get_device_offset(s, &ox, &oy);
    int w, h, stride; const uint32_t *px = surface_argb(s, &w, &h, &stride);
    return px[(size_t)(y + (int)oy) * stride + x + (int)ox];
}
static const uint32_t pages[] = { 0xffffffff, 0xff00ff00, 0xffffff00, 0xff40c002, 0xff202020, 0xff000000 };
static const int levels[] = { 103, 40, 200 };                    /* red, green, blue */
static const double ink[] = { 103 / 255., 40 / 255., 200 / 255., 1 };

/* Mode 6 takes colours away but never past black, for fills and groups; mode 2 is a difference, as it always was. */
static void blends(void) {
    for (size_t p = 0; p < sizeof pages / sizeof *pages; p++) for (int mode = 2; mode <= 6; mode += 4) for (int group = 0; group < 2; group++)
        for (int half = 0; half <= group; half++) for (int round = 0; round < 2; round++) {
            begin(pages[p]);
            if (round) { cairo_arc(cr, 60, 60, 40, 0, 2 * M_PI); cairo_clip(cr); }
            isim_gfx_set_blend(mode);
            if (group) { isim_gfx_push_group(); isim_gfx_set_blend(0); }
            isim_gfx_fill_rounded(20.5, 20, 80, 80, 0, ink);
            cairo_rectangle(cr, 1, 2, 3, 4);
            if (group) isim_gfx_pop_group(half ? .5 : 1);
            double x0, y0, x1, y1; cairo_path_extents(cr, &x0, &y0, &x1, &y1);
            CHECK(x0 == 1 && y0 == 2 && x1 == 4 && y1 == 6, "mode %d, group %d: the path is gone", mode, group);
            uint32_t in = at(60, 60), edge = at(20, 60);
            for (int c = 0; c < 3; c++) {
                int d = pages[p] >> (16 - 8 * c) & 255, s = half ? (levels[c] + 1) / 2 : levels[c];
                int want = mode == 6 ? MAX(0, d - s) : half ? -1 : abs(d - s), got = in >> (16 - 8 * c) & 255;
                CHECK(want < 0 || abs(got - want) <= 1, "mode %d, group %d, half %d, page %08x: %08x", mode, group, half, pages[p], in);
                CHECK(mode == 2 || (int)(edge >> (16 - 8 * c) & 255) <= d, "a half covered edge got brighter: %08x on %08x", edge, pages[p]);
            }
            CHECK(in >> 24 == 255 && at(10, 60) == pages[p] && (!round || at(22, 22) == pages[p]), "mode %d changes its surroundings", mode);
            end();
        }
    /* in a transparent group it darkens whatever the group is over */
    for (size_t p = 0; p < sizeof pages / sizeof *pages; p++) for (int group = 0; group < 2; group++) {
        const double grey[] = { 103 / 255., 103 / 255., 103 / 255., 1 };
        begin(pages[p]);
        isim_gfx_push_group();
        isim_gfx_set_blend(6);
        if (group) { isim_gfx_push_group(); isim_gfx_set_blend(0); }
        isim_gfx_fill_rounded(20, 20, 80, 80, 12, grey);
        if (group) isim_gfx_pop_group(1);
        isim_gfx_set_blend(0);
        isim_gfx_pop_group(1);
        for (int c = 0; c < 24; c += 8) {
            int d = pages[p] >> c & 255, got = at(60, 60) >> c & 255;
            CHECK(abs(got - d * 152 / 255) <= 1, "taken from a transparent group (%d) over %08x: %08x", group, pages[p], at(60, 60));
        }
        CHECK(at(10, 10) == pages[p], "beside it: %08x", at(10, 10));
        end();
    }
}

/* A shadow leaves the caller's path alone, and is not cut by it; its colour is limited as any other. */
static void shadows(void) {
    const double colours[][4] = { { 0, 0, 0, .5 }, { 1.4, -.3, .5, .8 }, { 1, 0, .5, .8 }, { .2, .4, 3, 1.7 }, { .2, .4, 1, 1 } };
    uint32_t seen[5] = { 0 };
    for (int k = 0; k < 5; k++) for (int radius = 0; radius < 9; radius += 8) {
        begin(0xffc08040);
        if (!radius) cairo_rectangle(cr, 100, 20, -80, 80);      /* the other way round */
        isim_gfx_push_group();
        cairo_path_t *path = cairo_copy_path(cr);
        cairo_new_path(cr); cairo_rectangle(cr, 20, 20, 80, 80); cairo_set_source_rgb(cr, 0, 0, 0); cairo_fill(cr);
        cairo_append_path(cr, path); cairo_path_destroy(path);
        isim_gfx_pop_group_shadow(colours[k], radius, 0, 0);
        double x0, y0, x1, y1; cairo_path_extents(cr, &x0, &y0, &x1, &y1);
        CHECK(radius || (x0 == 20 && y0 == 20 && x1 == 100 && y1 == 100), "a shadow took the path");
        seen[k] = at(60, 60);
        CHECK(seen[k] != 0xffc08040, "a shadow was cut by the caller's path");
        end();
    }
    CHECK(seen[1] == seen[2] && seen[3] == seen[4], "colours out of range: %08x %08x, %08x %08x", seen[1], seen[2], seen[3], seen[4]);
}

/* Glass and materials fill their shape in a group, also where they look just like what is behind them. */
static void covers(void) {
    const double same[] = { 0, 1, 0, 0, 0 };
    enum { BLUR, TONE, GLASS, JOINED, TURNED, BLUR_TURNED, KINDS };
    for (int kind = 0; kind < KINDS; kind++) for (int round = 0; round < 2; round++) for (int nested = 0; nested < 2; nested++) {
        begin(0xffffffff);
        if (round) { cairo_arc(cr, 60, 60, 25, 0, 2 * M_PI); cairo_clip(cr); }
        if (nested) isim_gfx_push_group();
        isim_gfx_push_group();
        isim_gfx_save();
        if (kind == TURNED || kind == BLUR_TURNED) { cairo_translate(cr, 60, 60); cairo_rotate(cr, .3); cairo_translate(cr, -60, -60); }
        cairo_rectangle(cr, 1, 2, 3, 4);
        const double two[] = { 20, 30, 38, 60, 12, 62, 30, 38, 60, 12 };
        if (kind == BLUR || kind == BLUR_TURNED) isim_gfx_backdrop_blur(20, 30, 80, 60, 12, 4);
        else if (kind == TONE) isim_gfx_backdrop_tone(20, 30, 80, 60, 12, 4, same);
        else isim_gfx_glass_shapes(kind == JOINED ? 2 : 1, kind == JOINED ? two : (double[]){ 20, 30, 80, 60, 12 }, NULL, NULL, 12, 4);
        isim_gfx_restore();
        int holes = 0, spilled = 0, partial = 0;
        for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
            double u = x + .5 - 60, v = y + .5 - 60, c = cos(.3), s = sin(.3), clip = hypot(u, v);
            if (kind == TURNED || kind == BLUR_TURNED) { double t = c * u + s * v; v = c * v - s * u; u = t; }
            int in = fabs(u) < 38 && fabs(v) < 28 && fabs(u) + fabs(v) < 56 && (!round || clip < 24), out = fabs(u) > 43 || fabs(v) > 33 || (round && clip > 26);
            if (round && clip > 24 && !in && !out) continue;
            double cx0, cy0, cx1, cy1; cairo_clip_extents(cr, &cx0, &cy0, &cx1, &cy1);
            uint32_t p = x >= cx0 && x < cx1 && y >= cy0 && y < cy1 ? at(x, y) : 0;
            partial += (p >> 24) > 0 && (p >> 24) < 255;
            holes += in && p >> 24 != 255; spilled += out && p >> 24;
        }
        if (!round && (kind == BLUR || kind == TONE || kind == BLUR_TURNED))
            CHECK(partial > 0, "kind %d: no partial alpha on a rounded material", kind);
        CHECK(!holes && !spilled, "kind %d, round %d, nested %d: %d holes, %d spilled", kind, round, nested, holes, spilled);
        isim_gfx_pop_group(1); if (nested) isim_gfx_pop_group(1);
        end();
    }
    /* what draws nothing covers nothing */
    begin(0xffffffff);
    isim_gfx_push_group();
    isim_gfx_backdrop_blur(20, 30, 80, 60, 12, INFINITY);
    isim_gfx_backdrop_tone(20, 30, 80, 60, 12, 0, same);
    isim_gfx_glass(20, 30, 80, 60, 12, NULL, 2 | 4 | 16);        /* a lens that is not lifted */
    cairo_rotate(cr, .1); isim_gfx_glass(20, 30, 80, 60, 12, NULL, 2 | 4 | 16);
    CHECK(!at(60, 60), "nothing drawn, but %08x", at(60, 60));
    isim_gfx_pop_group(1);
    end();
}

/* Large capsules that start to join do so alike in either order, also where only one of them eases into its end. */
static void joined(void) {
    enum { W = 700, H = 700 };
    uint32_t *px[2];
    for (int gap = 0; gap < 5; gap++) for (int side = 0; side < 2; side++) {
        for (int k = 0; k < 2; k++) {
            px[k] = malloc(sizeof **px * W * H);
            for (int i = 0; i < W * H; i++) px[k][i] = i / W / 8 % 2 ? 0xff2060f0 : 0xfff0a030;
            cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px[k], CAIRO_FORMAT_ARGB32, W, H, W * 4);
            screen_cr = cairo_create(s);
            const double a[] = { 20, 20, 540, 300, 150 }, b[] = { 120, 321 + gap, 540, 300, 150 };
            double two[10];
            memcpy(two + (k ? 5 : 0), a, sizeof a); memcpy(two + (k ? 0 : 5), b, sizeof b);
            if (side) for (int i = 0; i < 10; i += 5) { double t = two[i]; two[i] = two[i + 1]; two[i + 1] = t; t = two[i + 2]; two[i + 2] = two[i + 3]; two[i + 3] = t; }
            isim_gfx_glass_shapes(2, two, NULL, NULL, 1 + gap, 4);
            end(); cairo_surface_destroy(s);
        }
        int differ = 0, worst = 0;
        for (int i = 0; i < W * H; i++) for (int c = 0; c < 24; c += 8) { int d = abs((int)(px[0][i] >> c & 255) - (int)(px[1][i] >> c & 255)); differ += d > 0; worst = MAX(worst, d); }
        CHECK(worst <= 1, "capsules %d apart, side %d: the order changes %d channels, up to %d", 1 + gap, side, differ, worst);
        free(px[0]); free(px[1]);
    }
}


extern void isim_gfx_push_shadow_group(double radius, double dx, double dy);
extern void isim_gfx_pop_shadow_group(const double *rgba, double radius, double dx, double dy);
extern void isim_gfx_pop_group_filtered(const double *v, double alpha, double x, double y, double w, double h);

/* Naive 1D reference blur for premultiplied ARGB (matches blur_argb truncation sum/win). */
static void ref_blur_argb_3pass(uint32_t *px, int w, int h, int stride, int r, int pad) {
    if (r < 1 || w < 1 || h < 1) return;
    uint32_t *tmp = malloc(sizeof *tmp * (size_t)(w > h ? w : h));
    long win = 2L * r + 1L;
    for (int pass = 0; pass < 3; pass++) {
        for (int horizontal = 1; horizontal >= 0; horizontal--) {
            int n = horizontal ? w : h, lines = horizontal ? h : w;
            for (int l = 0; l < lines; l++) {
                for (int i = 0; i < n; i++) tmp[i] = horizontal ? px[(size_t)l * stride + i] : px[(size_t)i * stride + l];
                for (int i = 0; i < n; i++) {
                    long sum[4] = { 0 };
                    for (int k = i - r; k <= i + r; k++) {
                        uint32_t v = k < 0 ? (pad ? tmp[0] : 0u) : k >= n ? (pad ? tmp[n - 1] : 0u) : tmp[k];
                        for (int c = 0; c < 4; c++) sum[c] += (long)((v >> (8 * c)) & 255u);
                    }
                    uint32_t o = 0;
                    for (int c = 0; c < 4; c++) o |= (uint32_t)(sum[c] / win) << (8 * c);
                    if (horizontal) px[(size_t)l * stride + i] = o;
                    else px[(size_t)i * stride + l] = o;
                }
            }
        }
    }
    free(tmp);
}

/* Pooled shadow groups (reuse, empty draw, nested depth, varying radii including r > 100)
   and shade_exact direct vs fractional/rounded/translucent fallbacks. */
static void shadow_paths(void) {
    const double shade[4] = { 0.1, 0.2, 0.3, 0.4 };
    /* 1. Pooled shadow group matches cairo_push_group shadow on interior shapes across varying radii */
    const double radii[] = { 2, 10, 24, 60, 210 };
    for (size_t ri = 0; ri < sizeof radii / sizeof *radii; ri++) {
        double rad = radii[ri];
        int sz = rad > 100 ? 64 : N;
        uint32_t *a = malloc(sizeof *a * (size_t)sz * sz), *b = malloc(sizeof *b * (size_t)sz * sz);
        for (int pass = 0; pass < 2; pass++) {
            cairo_surface_t *sf = cairo_image_surface_create_for_data((unsigned char *)(pass ? b : a), CAIRO_FORMAT_ARGB32, sz, sz, sz * 4);
            screen_cr = cairo_create(sf);
            cairo_set_source_rgb(cr, 0.9, 0.85, 0.8); cairo_paint(cr);
            if (pass) {
                /* Exercise pool reuse: draw an earlier shadow, then an empty shadow, then the target shadow */
                isim_gfx_push_shadow_group(16, 0, 2);
                cairo_rectangle(cr, 2, 2, 20, 20); cairo_set_source_rgba(cr, 0, 0, 0, 1); cairo_fill(cr);
                isim_gfx_pop_shadow_group((double[]){ 0, 0, 0, 0 }, 16, 0, 2);
                isim_gfx_push_shadow_group(rad, 0, 0);
                isim_gfx_pop_shadow_group(shade, rad, 0, 0);
                cairo_set_source_rgb(cr, 0.9, 0.85, 0.8); cairo_paint(cr);
                isim_gfx_push_shadow_group(rad, 2, 3);
            } else {
                cairo_push_group(cr);
            }
            cairo_rectangle(cr, 20, 20, 24, 20); cairo_set_source_rgba(cr, 0, 0, 0, 1); cairo_fill(cr);
            if (pass) isim_gfx_pop_shadow_group(shade, rad, 2, 3);
            else isim_gfx_pop_group_shadow(shade, rad, 2, 3);
            cairo_surface_flush(sf);
            cairo_destroy(cr); screen_cr = NULL; cairo_surface_destroy(sf);
        }
        int diffs = 0;
        for (int i = 0; i < sz * sz; i++) diffs += a[i] != b[i];
        CHECK(diffs == 0, "pooled shadow radius %.0f: %d differing pixels", rad, diffs);
        free(a); free(b);
    }
    /* A half-pixel offset splits coverage at both edges, even on an opaque target. */
    begin(0xffffffff);
    isim_gfx_push_shadow_group(0, .5, 0);
    cairo_rectangle(cr, 20, 20, 40, 40); cairo_fill(cr);
    isim_gfx_pop_shadow_group((double[]){ 0, 0, 0, 1 }, 0, .5, 0);
    CHECK(!thread_cr, "shadow pinned the current screen as a thread override");
    CHECK(abs((int)(at(20, 40) & 255) - 127) <= 1 && abs((int)(at(60, 40) & 255) - 127) <= 1,
          "fractional shadow offset snapped: %08x %08x", at(20, 40), at(60, 40));
    end();
    /* A retained surface must keep its pixels when a later shadow reuses the same dimensions. */
    begin(0xffffffff);
    isim_gfx_push_shadow_group(8, 0, 2);
    cairo_set_source_rgb(cr, 1, 0, 0);
    cairo_paint(cr);
    cairo_surface_t *retained = cairo_surface_reference(cairo_get_target(cr));
    isim_gfx_pop_shadow_group(shade, 8, 0, 2);
    for (int i = 0; i < 2; ++i) {
        isim_gfx_push_shadow_group(8, 0, 2);
        CHECK(cairo_get_target(cr) != retained, "reused a retained shadow");
        cairo_set_source_rgb(cr, 0, 1, 0);
        cairo_paint(cr);
        isim_gfx_pop_shadow_group(shade, 8, 0, 2);
    }
    cairo_surface_flush(retained);
    CHECK(*(uint32_t *)cairo_image_surface_get_data(retained) == 0xffff0000u, "retained shadow changed");
    cairo_surface_destroy(retained);
    end();
    /* 2. Nested shadow groups (depth 2) do not clobber outer pool */
    begin(0xfff0f0f0);
    isim_gfx_push_shadow_group(8, 0, 2);
    cairo_rectangle(cr, 20, 20, 60, 60); cairo_set_source_rgba(cr, 0, 0, 0, 1); cairo_fill(cr);
    isim_gfx_push_shadow_group(4, 1, 1);
    cairo_rectangle(cr, 35, 35, 30, 30); cairo_set_source_rgba(cr, 0, 0, 0, 1); cairo_fill(cr);
    isim_gfx_pop_shadow_group(shade, 4, 1, 1);
    isim_gfx_pop_shadow_group(shade, 8, 0, 2);
    CHECK(at(50, 50) != 0xfff0f0f0 && at(2, 2) == 0xfff0f0f0, "nested shadow group failed");
    end();
    /* 3. Fractional clip and translucent target respect clip/alpha (fallback from direct in-place shade_exact) */
    begin(0xffffffff);
    cairo_rectangle(cr, 20.5, 20.5, 40, 40); cairo_clip(cr);
    cairo_push_group(cr);
    cairo_rectangle(cr, 10, 10, 80, 80); cairo_set_source_rgba(cr, 0, 0, 0, 1); cairo_fill(cr);
    isim_gfx_pop_group_shadow((double[]){ 0, 0, 0, 0.5 }, 4, 0, 0);
    uint32_t edge = at(20, 40), inside = at(40, 40), outside = at(19, 40);
    CHECK(outside == 0xffffffff && edge > inside && edge < 0xffffffff,
          "fractional clip shadow edge wrong: out=%08x edge=%08x in=%08x", outside, edge, inside);
    end();
    /* Translucent target */
    screen_cr = cairo_create(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, N, N));
    cairo_surface_destroy(cairo_get_target(cr));
    cairo_push_group(cr);
    cairo_rectangle(cr, 30, 30, 40, 40); cairo_set_source_rgba(cr, 0, 0, 0, 1); cairo_fill(cr);
    isim_gfx_pop_group_shadow((double[]){ 0, 0, 0, 0.5 }, 4, 0, 0);
    CHECK((at(50, 50) >> 24) > 100 && (at(50, 50) >> 24) < 160 && at(2, 2) == 0,
          "translucent shadow alpha wrong: center=%08x corner=%08x", at(50, 50), at(2, 2));
    end();
}

/* Filtered group blur (opaque edge-clamped and transparent zero-padded) matches direct 3-pass reference. */
static void filtered_blurs(void) {
    const double radii[] = { 2, 9, 111, 112 };
    for (size_t ri = 0; ri < sizeof radii / sizeof *radii; ri++) for (int opq = 0; opq < 2; opq++) {
        int W = 73, H = 59;
        uint32_t *got = calloc((size_t)W * H, sizeof *got);
        uint32_t *ref = calloc((size_t)W * H, sizeof *ref);
        cairo_surface_t *sg = cairo_image_surface_create_for_data((unsigned char *)got, CAIRO_FORMAT_ARGB32, W, H, W * 4);
        screen_cr = cairo_create(sg);
        cairo_push_group(cr);
        cairo_set_source_rgba(cr, 0.8, 0.3, 0.1, 1); cairo_rectangle(cr, 18, 15, 21, 19); cairo_fill(cr);
        cairo_set_source_rgba(cr, 0.1, 0.6, 0.9, 0.7); cairo_rectangle(cr, 31, 21, 17, 23); cairo_fill(cr);
        double v[30] = { 0 };
        v[20] = radii[ri];
        v[29] = opq ? 4 : 0;
        isim_gfx_pop_group_filtered(v, 1.0, 18, 15, 30, 29);
        cairo_surface_flush(sg);
        cairo_destroy(cr); screen_cr = NULL; cairo_surface_destroy(sg);

        cairo_surface_t *sr = cairo_image_surface_create_for_data((unsigned char *)ref, CAIRO_FORMAT_ARGB32, W, H, W * 4);
        cairo_t *rc = cairo_create(sr);
        cairo_set_source_rgba(rc, 0.8, 0.3, 0.1, 1); cairo_rectangle(rc, 18, 15, 21, 19); cairo_fill(rc);
        cairo_set_source_rgba(rc, 0.1, 0.6, 0.9, 0.7); cairo_rectangle(rc, 31, 21, 17, 23); cairo_fill(rc);
        cairo_surface_flush(sr);
        int br = (int)lround(radii[ri] * 0.9);
        if (opq) {
            ref_blur_argb_3pass(ref + 15 * W + 18, 30, 29, W, br, 1);
        } else {
            double margin = 3 * radii[ri] + 2;
            int x0 = MAX(0, (int)floor(18 - margin)), y0 = MAX(0, (int)floor(15 - margin));
            int x1 = MIN(W, (int)ceil(48 + margin)), y1 = MIN(H, (int)ceil(44 + margin));
            ref_blur_argb_3pass(ref + y0 * W + x0, x1 - x0, y1 - y0, W, br, 0);
        }
        int diffs = 0;
        for (int i = 0; i < W * H; i++) diffs += got[i] != ref[i];
        CHECK(diffs == 0, "filtered blur r=%.0f opq=%d: %d differing pixels", radii[ri], opq, diffs);
        cairo_destroy(rc); cairo_surface_destroy(sr);
        free(got); free(ref);
    }
}

/* soften() matches direct edge-clamped 6-pass box averages, including when r >= w or r >= h. */
static void soften_exact(void) {
    const struct { int w, h, r; } cases[] = { { 5, 7, 17 }, { 41, 23, 3 }, { 41, 23, 17 }, { 1, 9, 4 } };
    srand(42);
    for (size_t ci = 0; ci < sizeof cases / sizeof *cases; ci++) {
        int w = cases[ci].w, h = cases[ci].h, r = cases[ci].r;
        size_t n = (size_t)w * (size_t)h;
        float (*got)[3] = malloc(sizeof *got * n), (*ref)[3] = malloc(sizeof *ref * n), (*tmp)[3] = malloc(sizeof *tmp * n);
        for (size_t i = 0; i < n; i++) for (int c = 0; c < 3; c++) got[i][c] = ref[i][c] = (float)(rand() % 256);
        soften(got, w, h, r);
        double part = 1. / (2 * r + 1);
        for (int pass = 0; pass < 6; pass++) {
            memcpy(tmp, ref, sizeof *ref * n);
            if (pass & 1) {
                for (int i = 0; i < w; i++) for (int j = 0; j < h; j++) {
                    double s[3] = { 0 };
                    for (int k = j - r; k <= j + r; k++) for (int c = 0; c < 3; c++) s[c] += tmp[(size_t)MIN(h - 1, MAX(0, k)) * w + i][c];
                    for (int c = 0; c < 3; c++) ref[(size_t)j * w + i][c] = (float)(s[c] * part);
                }
            } else {
                for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
                    double s[3] = { 0 };
                    for (int k = i - r; k <= i + r; k++) for (int c = 0; c < 3; c++) s[c] += tmp[(size_t)j * w + MIN(w - 1, MAX(0, k))][c];
                    for (int c = 0; c < 3; c++) ref[(size_t)j * w + i][c] = (float)(s[c] * part);
                }
            }
        }
        float max_diff = 0;
        for (size_t i = 0; i < n; i++) for (int c = 0; c < 3; c++) {
            float d = fabsf(got[i][c] - ref[i][c]);
            if (d > max_diff) max_diff = d;
        }
        CHECK(max_diff < 1e-4f, "soften %dx%d r=%d: max_diff=%.6g", w, h, r, max_diff);
        free(got); free(ref); free(tmp);
    }
}

extern void isim_gfx_pop_group_tinted(const double *rgba, double alpha);
extern void isim_image_draw_quad(int handle, const double *quad, double alpha);
extern int isim_image_from_surface(cairo_surface_t *src);

/* Direct 3-pass zero-padded rounded box blur on A8 (reference for blur_a8_3pass / blur_a8_large). */
static void ref_blur_a8_3pass(uint8_t *px, int w, int h, int stride, int r) {
    if (r < 1 || w < 1 || h < 1) return;
    uint8_t *tmp = malloc((size_t)(w > h ? w : h));
    long win = 2L * r + 1L;
    for (int pass = 0; pass < 3; pass++) {
        for (int horizontal = 1; horizontal >= 0; horizontal--) {
            int n = horizontal ? w : h, lines = horizontal ? h : w;
            for (int l = 0; l < lines; l++) {
                for (int i = 0; i < n; i++) tmp[i] = horizontal ? px[(size_t)l * stride + i] : px[(size_t)i * stride + l];
                for (int i = 0; i < n; i++) {
                    long sum = 0;
                    for (int k = i - r; k <= i + r; k++) sum += k >= 0 && k < n ? tmp[k] : 0L;
                    uint8_t o = (uint8_t)((sum + r) / win);
                    if (horizontal) px[(size_t)l * stride + i] = o;
                    else px[(size_t)i * stride + l] = o;
                }
            }
        }
    }
    free(tmp);
}

/* Direct scalar reference for perspective quad mapping (unit square -> quad, bilinear ARGB). */
static void ref_draw_quad(cairo_t *rc, cairo_surface_t *src, const double q[8], double alpha) {
    cairo_surface_flush(src);
    int sw = cairo_image_surface_get_width(src), sh = cairo_image_surface_get_height(src), ss = cairo_image_surface_get_stride(src) / 4;
    const uint32_t *spx = (const uint32_t *)cairo_image_surface_get_data(src);
    double d[8];
    for (int i = 0; i < 4; i++) { d[2 * i] = q[2 * i]; d[2 * i + 1] = q[2 * i + 1]; cairo_user_to_device(rc, &d[2 * i], &d[2 * i + 1]); }
    double x0 = d[0], y0 = d[1], x1 = d[2], y1 = d[3], x2 = d[4], y2 = d[5], x3 = d[6], y3 = d[7];
    double dx1 = x1 - x2, dx2 = x3 - x2, dy1 = y1 - y2, dy2 = y3 - y2;
    double sx = x0 - x1 + x2 - x3, sy = y0 - y1 + y2 - y3, g = 0, h = 0;
    if (fabs(sx) > 1e-9 || fabs(sy) > 1e-9) {
        double den = dx1 * dy2 - dx2 * dy1;
        if (!(fabs(den) >= 1e-12)) return;
        g = (sx * dy2 - dx2 * sy) / den; h = (dx1 * sy - sx * dy1) / den;
    }
    double H[9] = { x1 - x0 + g * x1, x3 - x0 + h * x3, x0, y1 - y0 + g * y1, y3 - y0 + h * y3, y0, g, h, 1 };
    double det = H[0] * (H[4] * H[8] - H[5] * H[7]) - H[1] * (H[3] * H[8] - H[5] * H[6]) + H[2] * (H[3] * H[7] - H[4] * H[6]);
    if (!(fabs(det) >= 1e-15)) return;
    double Hi[9] = {
        (H[4] * H[8] - H[5] * H[7]) / det, (H[2] * H[7] - H[1] * H[8]) / det, (H[1] * H[5] - H[2] * H[4]) / det,
        (H[5] * H[6] - H[3] * H[8]) / det, (H[0] * H[8] - H[2] * H[6]) / det, (H[2] * H[3] - H[0] * H[5]) / det,
        (H[3] * H[7] - H[4] * H[6]) / det, (H[1] * H[6] - H[0] * H[7]) / det, (H[0] * H[4] - H[1] * H[3]) / det
    };
    double bx0 = d[0], by0 = d[1], bx1 = d[0], by1 = d[1], cx0, cy0, cx1, cy1;
    for (int i = 1; i < 4; i++) { bx0 = fmin(bx0, d[2 * i]); bx1 = fmax(bx1, d[2 * i]); by0 = fmin(by0, d[2 * i + 1]); by1 = fmax(by1, d[2 * i + 1]); }
    cairo_save(rc); cairo_identity_matrix(rc); cairo_clip_extents(rc, &cx0, &cy0, &cx1, &cy1); cairo_restore(rc);
    int X0 = (int)floor(fmax(bx0, cx0)), Y0 = (int)floor(fmax(by0, cy0)), X1 = (int)ceil(fmin(bx1, cx1)), Y1 = (int)ceil(fmin(by1, cy1));
    if (X1 <= X0 || Y1 <= Y0) return;
    cairo_surface_t *dst = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, X1 - X0, Y1 - Y0);
    uint32_t *dpx = (uint32_t *)cairo_image_surface_get_data(dst); int ds = cairo_image_surface_get_stride(dst) / 4;
    for (int y = 0; y < Y1 - Y0; y++) for (int x = 0; x < X1 - X0; x++) {
        double px = X0 + x + 0.5, py = Y0 + y + 0.5, wn = Hi[6] * px + Hi[7] * py + Hi[8];
        if (fabs(wn) < 1e-12) { dpx[(size_t)y * ds + x] = 0; continue; }
        double u = (Hi[0] * px + Hi[1] * py + Hi[2]) / wn, v = (Hi[3] * px + Hi[4] * py + Hi[5]) / wn;
        if (!(u >= 0 && u <= 1 && v >= 0 && v <= 1)) { dpx[(size_t)y * ds + x] = 0; continue; }
        double fx = u * sw - 0.5, fy = v * sh - 0.5;
        int ix = (int)floor(fx), iy = (int)floor(fy); double ax = fx - ix, ay = fy - iy;
        int ux0 = CLAMP(ix, 0, sw - 1), ux1 = CLAMP(ix + 1, 0, sw - 1), uy0 = CLAMP(iy, 0, sh - 1), uy1 = CLAMP(iy + 1, 0, sh - 1);
        uint32_t p00 = spx[(size_t)uy0 * ss + ux0], p10 = spx[(size_t)uy0 * ss + ux1], p01 = spx[(size_t)uy1 * ss + ux0], p11 = spx[(size_t)uy1 * ss + ux1], o = 0;
        for (int c = 0; c < 32; c += 8) {
            double v00 = p00 >> c & 255, v10 = p10 >> c & 255, v01 = p01 >> c & 255, v11 = p11 >> c & 255;
            o |= (uint32_t)lround((v00 * (1 - ax) + v10 * ax) * (1 - ay) + (v01 * (1 - ax) + v11 * ax) * ay) << c;
        }
        dpx[(size_t)y * ds + x] = o;
    }
    cairo_surface_mark_dirty(dst);
    cairo_save(rc); cairo_identity_matrix(rc); cairo_set_source_surface(rc, dst, X0, Y0);
    if (alpha >= 0.999) cairo_paint(rc); else cairo_paint_with_alpha(rc, alpha);
    cairo_restore(rc); cairo_surface_destroy(dst);
}

static void paint_tint_sample(cairo_t *ctx, int sz) {
    if (sz == 67) cairo_translate(ctx, 64, 0);    /* only the tail of a sparse row is painted */
    cairo_set_source_rgba(ctx, 0.25, 0.65, 0.9, 1.0);
    cairo_rectangle(ctx, 1, 1, sz / 2, sz / 2);
    cairo_fill(ctx);
    cairo_set_source_rgba(ctx, 0.85, 0.2, 0.4, 0.5);
    cairo_rectangle(ctx, sz / 3, sz / 3, sz / 2, sz / 2);
    cairo_fill(ctx);
    cairo_identity_matrix(ctx);
}

/* Compare both tint paths with direct channel multiplication, including the 256-pixel boundary. */
static void tinted_groups(void) {
    const double tints[][4] = {
        { 0.9, 0.4, 0.2, 0.85 }, { 1.5, -0.2, 0.7, 0.6 }, { 0.3, 0.8, 0.5, 1.0 }, { 1.0, 1.0, 1.0, 1.0 }
    };
    const struct { int sz; int empty; double alpha; } shapes[] = {
        { 15, 0, 1.0 }, { 16, 0, 1.0 }, { 64, 0, 1.0 }, { 64, 1, 1.0 }, { 67, 0, 1.0 }, { 32, 0, 0.5 }
    };
    for (size_t si = 0; si < sizeof shapes / sizeof *shapes; si++) {
        int sz = shapes[si].sz;
        uint32_t *got = calloc((size_t)sz * sz, sizeof *got), *ref = calloc((size_t)sz * sz, sizeof *ref);
        for (size_t ti = 0; ti < sizeof tints / sizeof *tints; ti++) {
            memset(got, 0, (size_t)sz * sz * sizeof *got);
            memset(ref, 0, (size_t)sz * sz * sizeof *ref);
            cairo_surface_t *sg = cairo_image_surface_create_for_data((unsigned char *)got, CAIRO_FORMAT_ARGB32, sz, sz, sz * 4);
            screen_cr = cairo_create(sg);
            cairo_push_group(cr);
            if (!shapes[si].empty) paint_tint_sample(cr, sz);
            isim_gfx_pop_group_tinted(tints[ti], shapes[si].alpha);
            cairo_surface_flush(sg);
            cairo_destroy(cr); screen_cr = NULL; cairo_surface_destroy(sg);

            cairo_surface_t *sr = cairo_image_surface_create_for_data((unsigned char *)ref, CAIRO_FORMAT_ARGB32, sz, sz, sz * 4);
            cairo_t *rc = cairo_create(sr);
            cairo_push_group(rc);
            if (!shapes[si].empty) paint_tint_sample(rc, sz);
            cairo_pattern_t *pat = cairo_pop_group(rc);
            cairo_surface_t *ps = NULL;
            cairo_pattern_get_surface(pat, &ps);
            cairo_surface_flush(ps);
            uint32_t *ppx = (uint32_t *)cairo_image_surface_get_data(ps);
            int pw = cairo_image_surface_get_width(ps), ph = cairo_image_surface_get_height(ps), pst = cairo_image_surface_get_stride(ps) / 4;
            double m[4] = { tints[ti][2] * tints[ti][3], tints[ti][1] * tints[ti][3], tints[ti][0] * tints[ti][3], tints[ti][3] };
            for (int y = 0; y < ph; y++) for (int x = 0; x < pw; x++) {
                uint32_t v = ppx[(size_t)y * pst + x], o = 0;
                if (!v) continue;
                for (int c = 0; c < 4; c++) o |= (uint32_t)lround(((v >> (8 * c)) & 255) * fmin(1, fmax(0, m[c]))) << (8 * c);
                ppx[(size_t)y * pst + x] = o;
            }
            cairo_surface_mark_dirty(ps);
            cairo_set_source(rc, pat);
            if (shapes[si].alpha >= 0.999) cairo_paint(rc); else cairo_paint_with_alpha(rc, shapes[si].alpha);
            cairo_pattern_destroy(pat);
            cairo_surface_flush(sr);
            int diffs = 0;
            for (int i = 0; i < sz * sz; i++) diffs += got[i] != ref[i];
            CHECK(diffs == 0, "pop_group_tinted sz=%d empty=%d a=%.1f case %zu: %d differing pixels",
                  sz, shapes[si].empty, shapes[si].alpha, ti, diffs);
            cairo_destroy(rc); cairo_surface_destroy(sr);
        }
        free(got); free(ref);
    }
}

static void perspective_quads(void) {
    cairo_surface_t *img = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 24, 20);
    cairo_t *ic = cairo_create(img);
    for (int y = 0; y < 20; y++) for (int x = 0; x < 24; x++) {
        cairo_set_source_rgba(ic, x / 23.0, y / 19.0, 1.0 - x / 23.0, (x + y) % 3 == 0 ? 0.6 : 1.0);
        cairo_rectangle(ic, x, y, 1, 1); cairo_fill(ic);
    }
    cairo_destroy(ic);
    int hd = isim_image_from_surface(img);
    const struct { double q[8]; int clip; double alpha; } qcases[] = {
        { { 20, 20, 100, 28, 92, 104, 16, 96 }, 0, 1.0 },
        { { 12, 14, 108, 34, 86, 110, 24, 88 }, 1, 0.6 },
    };
    for (size_t qi = 0; qi < sizeof qcases / sizeof *qcases; qi++) {
        uint32_t got[N * N], ref[N * N];
        for (int pass = 0; pass < 2; pass++) {
            uint32_t *buf = pass ? ref : got;
            for (int i = 0; i < N * N; i++) buf[i] = 0xff223344u;
            cairo_surface_t *sf = cairo_image_surface_create_for_data((unsigned char *)buf, CAIRO_FORMAT_ARGB32, N, N, N * 4);
            cairo_t *tc = cairo_create(sf);
            if (qcases[qi].clip) { cairo_rectangle(tc, 30, 30, 56, 62); cairo_clip(tc); }
            if (!pass) { screen_cr = tc; isim_image_draw_quad(hd, qcases[qi].q, qcases[qi].alpha); screen_cr = NULL; }
            else ref_draw_quad(tc, img, qcases[qi].q, qcases[qi].alpha);
            cairo_surface_flush(sf); cairo_destroy(tc); cairo_surface_destroy(sf);
        }
        int diffs = 0, worst = 0;
        for (int i = 0; i < N * N; i++) if (got[i] != ref[i]) {
            diffs++;
            for (int c = 0; c < 32; c += 8) worst = MAX(worst, abs((int)(got[i] >> c & 255) - (int)(ref[i] >> c & 255)));
        }
        CHECK(diffs == 0, "draw_quad case %zu: %d differing pixels (max ch diff %d)", qi, diffs, worst);
    }
    /* Degenerate, collinear, non-finite quads and non-positive/NaN alpha must be safe no-ops. */
    const double bad_quads[][8] = {
        { 10, 10, 50, 10, 90, 10, 110, 10 },
        { 20, 20, 20, 20, 20, 20, 20, 20 },
        { NAN, 10, 80, 10, 80, 80, 10, 80 },
        { 10, 10, INFINITY, 10, 80, 80, 10, 80 },
    };
    begin(0xff334455u);
    for (size_t bi = 0; bi < sizeof bad_quads / sizeof *bad_quads; bi++) isim_image_draw_quad(hd, bad_quads[bi], 1.0);
    isim_image_draw_quad(hd, qcases[0].q, 0.0);
    isim_image_draw_quad(hd, qcases[0].q, -0.5);
    isim_image_draw_quad(hd, qcases[0].q, NAN);
    int bad_touched = 0;
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) bad_touched += at(x, y) != 0xff334455u;
    CHECK(bad_touched == 0, "draw_quad degenerate/NaN touched %d pixels", bad_touched);
    end();
    cairo_surface_destroy(img);
}

/* Translucent, tiny, out-of-gamut, additive, and covered fills over glass (zero and non-zero `past` history). */
static void fill_exact_over_glass(void) {
    /* 1. Full and tiny (cells > mw*mh) in-gamut OVER fills on neutral (zero past) and saturated (non-zero past) glass */
    const uint32_t bgs[2] = { 0xff808080u, 0xff00ff00u };
    const double tint[4] = { 0.1, 0.2, 0.3, 0.4 };
    for (int bi = 0; bi < 2; bi++) for (int tiny = 0; tiny < 2; tiny++) {
        begin(bgs[bi]);
        glass_ground_clear();
        isim_gfx_glass(10, 10, 100, 100, 20, NULL, 4);
        int on = glass_pane_at(10, 10, 100, 100);
        const struct glass_past *past = glass_past_of(on);
        double off0[3] = { 0 };
        int had_past = past && glass_past_at(past, 60, 60, off0);
        CHECK(bi == 0 ? !had_past : had_past, "bg=%d tiny=%d: unexpected initial past=%d", bi, tiny, had_past);
        uint32_t before = at(60, 60), beside = at(25, 25);
        if (tiny) isim_gfx_fill_rounded(54, 54, 12, 12, 2, tint);
        else isim_gfx_fill_rounded(10, 10, 100, 100, 20, tint);
        uint32_t after = at(60, 60);
        /* Verify interior pixel matches exact formula (including off0 when non-zero) and exterior is untouched. */
        uint32_t want = 0xff000000u;
        for (int k = 0; k < 3; k++) {
            double c = had_past
                ? ((before >> 8 * k & 255) / 255. + off0[k]) * (1 - tint[3]) + tint[3] * tint[2 - k]
                : (before >> 8 * k & 255) / 255. * half_float(1 - half_float(tint[3])) + half_float(half_float(tint[2 - k]) * half_float(tint[3]));
            want |= (uint32_t)lround(255 * fmin(1, fmax(0, c))) << 8 * k;
        }
        int worst = 0;
        for (int k = 0; k < 3; k++) worst = MAX(worst, abs((int)(after >> 8 * k & 255) - (int)(want >> 8 * k & 255)));
        CHECK(worst <= 1 && (after >> 24) == 255 && at(2, 2) == bgs[bi] && (!tiny || at(25, 25) == beside),
              "fill_exact bg=%d tiny=%d: got=%08x want=%08x corner=%08x", bi, tiny, after, want, at(2, 2));
        end();
    }

    /* 2. Out-of-gamut OVER and additive fills over zero-past glass must record excess in past->at */
    for (int mode = 0; mode < 2; mode++) {
        begin(0xff808080u);
        glass_ground_clear();
        isim_gfx_glass(10, 10, 100, 100, 20, NULL, 4);
        int on = glass_pane_at(10, 10, 100, 100);
        const struct glass_past *past = glass_past_of(on);
        double off[3] = { 0 };
        CHECK(past && !glass_past_at(past, 60, 60, off), "mode=%d: grey glass should start with zero past", mode);
        if (mode == 0) {
            isim_gfx_fill_rounded(10, 10, 100, 100, 20, (double[]){ 1.8, -0.3, 0.5, 0.5 });
        } else {
            isim_gfx_set_blend(1); /* ADD */
            isim_gfx_fill_rounded(10, 10, 100, 100, 20, (double[]){ 0.7, 0.7, 0.7, 1.0 });
            isim_gfx_set_blend(0);
        }
        int recorded = glass_past_at(past, 60, 60, off);
        CHECK(recorded && off[2] > 0.05, "mode=%d: excess not recorded in past (recorded=%d off_r=%.3f)", mode, recorded, off[2]);
        /* A subsequent darkening fill must reveal the stored >1 red excess (brighter than darkening plain white). */
        isim_gfx_fill_rounded(10, 10, 100, 100, 20, (double[]){ 0, 0, 0, 0.5 });
        int red = at(60, 60) >> 16 & 255;
        CHECK(red > 130, "mode=%d: stored red excess lost on follow-up fill (red=%d)", mode, red);
        end();
    }

    /* 3. Opaque cover hides glass past underneath it while uncovered side keeps glass past */
    begin(0xff00ff00u);
    glass_ground_clear();
    isim_gfx_glass(10, 10, 100, 100, 20, NULL, 4);
    int on = glass_pane_at(10, 10, 100, 100);
    const struct glass_past *past = glass_past_of(on);
    double off_uncov[3] = { 0 };
    CHECK(past && glass_past_at(past, 80, 60, off_uncov) && off_uncov[1] > 0, "expected positive green excess on saturated glass");
    uint32_t gpx = at(80, 60);
    /* Paint opaque cover matching gpx on the left half of the pane, then translucent black over both halves. */
    isim_gfx_fill_rounded(10, 10, 50, 100, 0, (double[]){ (gpx >> 16 & 255) / 255., (gpx >> 8 & 255) / 255., (gpx & 255) / 255., 1.0 });
    isim_gfx_fill_rounded(20, 20, 80, 80, 0, (double[]){ 0, 0, 0, 0.5 });
    int covered_g = at(35, 60) >> 8 & 255, uncovered_g = at(80, 60) >> 8 & 255;
    int want_cov = (int)lround((gpx >> 8 & 255) * 0.5);
    int want_uncov = (int)lround(255 * fmin(1, fmax(0, ((gpx >> 8 & 255) / 255. + off_uncov[1]) * 0.5)));
    CHECK(abs(covered_g - want_cov) <= 1 && abs(uncovered_g - want_uncov) <= 1 && uncovered_g > covered_g,
          "hidden cover should ignore glass past: covered_g=%d (want %d) uncovered_g=%d (want %d)",
          covered_g, want_cov, uncovered_g, want_uncov);
    end();
}

static void shadow_blur_bounds(void) {
    const struct { double rad; int rw, rh; } scases[] = {
        { 2.0, 1, 1 },     /* r = 1, 1x1 shape */
        { 2.0, 1, 17 },    /* r = 1, 1px-wide strip */
        { 2.0, 17, 1 },    /* r = 1, 1px-tall strip */
        { 2.0, 13, 7 },    /* r = 1, odd dims */
        { 201.0, 5, 5 },   /* r = 100 (max u16 path) */
        { 203.0, 5, 5 },   /* r = 101 (min blur_a8_large path) */
    };
    for (size_t ci = 0; ci < sizeof scases / sizeof *scases; ci++) {
        double rad = scases[ci].rad;
        int rw = scases[ci].rw, rh = scases[ci].rh;
        int r = (int)lround((sqrt(rad * rad + 1) - 1) / 2);
        int pad = 3 * r + 2, sz = 40;
        uint32_t *got = calloc((size_t)sz * sz, sizeof *got);
        for (int i = 0; i < sz * sz; i++) got[i] = 0xffffffffu;
        cairo_surface_t *sf = cairo_image_surface_create_for_data((unsigned char *)got, CAIRO_FORMAT_ARGB32, sz, sz, sz * 4);
        screen_cr = cairo_create(sf);
        cairo_push_group(cr);
        cairo_rectangle(cr, 12, 11, rw, rh); cairo_set_source_rgba(cr, 0, 0, 0, 1); cairo_fill(cr);
        isim_gfx_pop_group_shadow((double[]){ 0, 0, 0, 1.0 }, rad, 0, 0);
        cairo_surface_flush(sf); cairo_destroy(cr); screen_cr = NULL; cairo_surface_destroy(sf);

        int W = rw + 2 * pad, H = rh + 2 * pad;
        uint8_t *a8 = calloc((size_t)W * H, 1);
        for (int y = 0; y < rh; y++) for (int x = 0; x < rw; x++) a8[(size_t)(y + pad) * W + (x + pad)] = 255;
        ref_blur_a8_3pass(a8, W, H, W, r);
        int diffs = 0;
        for (int y = 0; y < sz; y++) for (int x = 0; x < sz; x++) {
            int mx = x - (12 - pad), my = y - (11 - pad);
            unsigned m = mx >= 0 && mx < W && my >= 0 && my < H ? a8[(size_t)my * W + mx] : 0;
            uint8_t want_ch = (uint8_t)(255 - m);
            uint32_t want = 0xff000000u | ((uint32_t)want_ch << 16) | ((uint32_t)want_ch << 8) | want_ch;
            diffs += got[(size_t)y * sz + x] != want;
        }
        CHECK(diffs == 0, "blur_bounds case %zu (r=%d %dx%d): %d differing pixels", ci, r, rw, rh, diffs);
        free(a8); free(got);
    }
}

static void filtered_color_matrix(void) {
    for (int bias = 0; bias < 2; bias++) {
        int W = 67, H = 53;
        uint32_t *got = calloc((size_t)W * H, sizeof *got), *ref = calloc((size_t)W * H, sizeof *ref);
        double v[30] = { 0 };
        v[0] = 0.85; v[1] = 0.15; v[2] = -0.1; v[4] = 0.08;
        v[5] = 0.05; v[6] = 0.90; v[7] = 0.10; v[9] = -0.04;
        v[10] = -0.05; v[11] = 0.20; v[12] = 0.80; v[14] = 0.12;
        v[18] = 0.90; v[19] = bias ? 0.25 : 0.0;
        v[29] = 1;
        cairo_surface_t *sg = cairo_image_surface_create_for_data((unsigned char *)got, CAIRO_FORMAT_ARGB32, W, H, W * 4);
        screen_cr = cairo_create(sg);
        cairo_push_group(cr);
        cairo_set_source_rgba(cr, 0.9, 0.3, 0.2, 1.0); cairo_rectangle(cr, 12, 10, 20, 18); cairo_fill(cr);
        cairo_set_source_rgba(cr, 0.2, 0.7, 0.95, 0.55); cairo_rectangle(cr, 24, 18, 22, 20); cairo_fill(cr);
        isim_gfx_pop_group_filtered(v, 1.0, 12, 10, 34, 28);
        cairo_surface_flush(sg); cairo_destroy(cr); screen_cr = NULL; cairo_surface_destroy(sg);

        cairo_surface_t *sr = cairo_image_surface_create_for_data((unsigned char *)ref, CAIRO_FORMAT_ARGB32, W, H, W * 4);
        cairo_t *rc = cairo_create(sr);
        cairo_set_source_rgba(rc, 0.9, 0.3, 0.2, 1.0); cairo_rectangle(rc, 12, 10, 20, 18); cairo_fill(rc);
        cairo_set_source_rgba(rc, 0.2, 0.7, 0.95, 0.55); cairo_rectangle(rc, 24, 18, 22, 20); cairo_fill(rc);
        cairo_surface_flush(sr);
        int x0 = 10, y0 = 8, x1 = 48, y1 = 40; /* [12..46, 10..38] widened by margin = 2 */
        for (int yy = y0; yy < y1; yy++) for (int xx = x0; xx < x1; xx++) {
            uint32_t p = ref[(size_t)yy * W + xx];
            double a = (p >> 24) / 255.0, r0 = 0, g0 = 0, b0 = 0, o[4];
            if (a > 0) { r0 = ((p >> 16) & 255) / 255.0 / a; g0 = ((p >> 8) & 255) / 255.0 / a; b0 = (p & 255) / 255.0 / a; }
            for (int k = 0; k < 4; k++) {
                double val = v[5 * k] * r0 + v[5 * k + 1] * g0 + v[5 * k + 2] * b0 + v[5 * k + 3] * a + v[5 * k + 4];
                o[k] = val < 0 ? 0 : val > 1 ? 1 : val;
            }
            ref[(size_t)yy * W + xx] = ((uint32_t)lround(o[3] * 255) << 24) | ((uint32_t)lround(o[0] * o[3] * 255) << 16)
                                     | ((uint32_t)lround(o[1] * o[3] * 255) << 8) | (uint32_t)lround(o[2] * o[3] * 255);
        }
        int diffs = 0;
        for (int i = 0; i < W * H; i++) diffs += got[i] != ref[i];
        CHECK(diffs == 0, "filtered cmat bias=%d: %d differing pixels", bias, diffs);
        cairo_destroy(rc); cairo_surface_destroy(sr);
        free(got); free(ref);
    }
}

int main(void) {
    blends();
    shadows();
    covers();
    joined();
    shadow_paths();
    filtered_blurs();
    soften_exact();
    tinted_groups();
    perspective_quads();
    fill_exact_over_glass();
    shadow_blur_bounds();
    filtered_color_matrix();
    printf("composite: %d failures\n", failures);
    return failures != 0;
}
