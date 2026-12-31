/* Exercise what transparent groups, blend modes and shadows leave behind on a surface. */
#include "host.c"
#include <assert.h>
enum { N = 120 };
static int failures;
#define CHECK(ok, ...) do { if (!(ok)) { failures++; printf("line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)
static void begin_sized(int w, int h) {
    screen_cr = cairo_create(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h));
    cairo_surface_destroy(cairo_get_target(cr));
}
static void begin_data(uint32_t *px, int w, int h, int stride) {
    cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, w, h, stride * 4);
    screen_cr = cairo_create(s);
    cairo_surface_destroy(s);
}
static void begin(uint32_t page) {
    begin_sized(N, N);
    cairo_set_source_rgb(cr, (page >> 16 & 255) / 255., (page >> 8 & 255) / 255., (page & 255) / 255.);
    cairo_paint(cr);
}
static void clip_rect(double x, double y, double w, double h) {
    cairo_rectangle(cr, x, y, w, h);
    cairo_clip(cr);
}
static void end(void) {
    cairo_surface_flush(cairo_get_target(cr));
    CHECK(!cairo_status(cr), "%s", cairo_status_to_string(cairo_status(cr)));
    cairo_destroy(cr);
    screen_cr = NULL;
}
static int max_rgb_delta(uint32_t a, uint32_t b) {
    int m = 0;
    for (int sh = 0; sh < 24; sh += 8) {
        int d = abs((int)((a >> sh) & 255) - (int)((b >> sh) & 255));
        if (d > m) m = d;
    }
    return m;
}
static int max_argb_delta(uint32_t a, uint32_t b) {
    int m = max_rgb_delta(a, b);
    int d = abs((int)(a >> 24) - (int)(b >> 24));
    return d > m ? d : m;
}
static uint32_t at(int x, int y) {
    cairo_surface_t *s = cairo_get_group_target(cr);
    double ox, oy; cairo_surface_get_device_offset(s, &ox, &oy);
    int w, h, stride; const uint32_t *px = surface_argb(s, &w, &h, &stride);
    return px[(size_t)(y + (int)oy) * stride + x + (int)ox];
}
static const uint32_t pages[] = { 0xffffffff, 0xff00ff00, 0xff40c002, 0xff000000 };
static const int levels[] = { 103, 40, 200 };                    /* red, green, blue */
static const double ink[] = { 103 / 255., 40 / 255., 200 / 255., 1 };

/* A one-colour bitmap through a soft clip has the same coverage as paint
   through that clip. Include a nonzero group offset, a template, source
   alpha and a partial repaint. A second clip squares edge coverage. */
static void clipped_bitmaps(void) {
    static const double tint[] = { 0, 0, 1, .5 };
    uint32_t white[] = { 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu };
    int hd = isim_image_create_bgra(2, 2);
    CHECK(hd > 0, "bitmap handle");
    if (!hd) return;
    for (int opaque = 0; opaque <= 1; opaque++) {
        uint32_t px[4];
        for (int i = 0; i < 4; i++) px[i] = opaque ? white[i] : 0x80808080;
        isim_image_update_bgra(hd, (unsigned char *)px, 2, 2);
        for (int colored = 0; colored <= 1; colored++) for (int part = 0; part <= 1; part++) {
            double strength = part ? .75 : 1;
            uint32_t expected[N * N];
            int edges = 0, worst = 0;
            for (int image = 0; image <= 1; image++) {
                begin(0);
                clip_rect(part ? 44 : 4, 8, part ? 23 : 109, N - 12);
                cairo_push_group(cr);
                cairo_arc(cr, 57.25, 51.125, 39.25, 0, 2 * M_PI);
                cairo_clip(cr);
                if (image) isim_image_draw(hd, 11, 9, 98, 94, colored ? tint : NULL, strength);
                else {
                    double alpha = (opaque ? 1 : 128 / 255.) * (colored ? .5 : 1) * strength;
                    cairo_set_source_rgba(cr, !colored, !colored, 1, alpha);
                    cairo_paint(cr);
                }
                cairo_pop_group_to_source(cr);
                cairo_paint(cr);
                for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
                    uint32_t v = at(x, y);
                    if (!image) {
                        expected[y * N + x] = v;
                        if ((v & 255) > 0 && (v & 255) < 255) edges++;
                    } else {
                        int d = max_rgb_delta(v, expected[y * N + x]);
                        if (d > worst) worst = d;
                    }
                }
                end();
            }
            CHECK(edges && worst <= 1, "bitmap clip opaque=%d tint=%d partial=%d error=%d", opaque, colored, part, worst);
        }
    }
    /* The padded source stays inside the destination rectangle even
       under Copy, which can otherwise clear unrelated pixels. */
    begin(0xff428160);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_translate(cr, 13, 17);
    cairo_scale(cr, 2, 3);
    isim_image_draw(hd, 2, 4, 15, 10, NULL, 1);
    CHECK(at(16, 29) == 0xff428160 && at(17, 29) == 0xffffffff && at(46, 58) == 0xffffffff &&
          at(47, 58) == 0xff428160 && at(17, 59) == 0xff428160, "scaled bitmap bounds");
    end();
    isim_image_free(hd);
}

/* Red rises horizontally while blue falls. Green rises vertically.
   Compare the enlarged texture with the continuous bilinear ramps. */
static void enlarged_bitmap(void) {
    uint32_t samples[4] = { 0xff0000ff, 0xffff0000, 0xff00ffff, 0xffffff00 };
    int hd = isim_image_create_bgra(2, 2);
    CHECK(hd > 0, "enlarged bitmap handle");
    if (!hd) return;
    isim_image_update_bgra(hd, (unsigned char *)samples, 2, 2);
    begin(0);
    isim_image_draw(hd, 7, 13, 106, 94, NULL, 1);
    int worst = 0;
    for (int y = 0; y < 94; y++) for (int x = 0; x < 106; x++) {
        double u = fmin(1, fmax(0, (x + .5) / 53 - .5));
        double v = fmin(1, fmax(0, (y + .5) / 47 - .5));
        int ideal[] = { (int)round(255 * (1 - u)), (int)round(255 * v), (int)round(255 * u) };
        uint32_t p = at(7 + x, 13 + y);
        for (int k = 0; k < 3; k++) {
            int error = abs((int)((p >> (8 * k)) & 255) - ideal[k]);
            if (error > worst) worst = error;
        }
    }
    CHECK(worst <= 2, "enlarged bitmap interpolation error %d", worst);
    end();
    isim_image_free(hd);
}

/* Sample a fractional origin at 2x. Rotating or reversing a ramp must not
   change its colours. An obscured strip must match the full repaint. */
static void long_gradient(void) {
    enum { Length = 768, Pixels = Length + 7 };
    uint32_t same[Pixels];
    const double t[] = { 0, .5, 1 }, rgba[] = { .9, .4, .15, 1, -.06, .75, .41, 1, .25, .126, 1.125, 1 };
    for (int vertical = 0; vertical < 2; vertical++) for (int reverse = 0; reverse < 2; reverse++)
        for (int part = 0; part < 2; part++) {
            begin_sized(vertical ? 3 : Pixels, vertical ? Pixels : 3);
            if (part) clip_rect(vertical ? 0 : 27, vertical ? 27 : 0, vertical ? 3 : Pixels - 54, vertical ? Pixels - 54 : 3);
            cairo_scale(cr, 2, 2);
            cairo_translate(cr, .25, .25);
            double a = 1.5, b = a + Length / 2;
            if (reverse) { double z = a; a = b; b = z; }
            double g[] = { vertical ? 0 : a, vertical ? a : 0, vertical ? 0 : b, vertical ? b : 0 };
            isim_path_gradient(2, 0, g, 3, t, rgba, 1, 0, NULL);
            for (int i = 0; i < Pixels; i++) {
                uint32_t got = vertical ? at(1, i) : at(i, 1);
                if (part && (i < 27 || i >= Pixels - 27)) { CHECK(!got, "gradient clip %d", i); continue; }
                int x = reverse ? Pixels - 1 - i : i;
                if (!part && !vertical && !reverse) same[x] = got;
                CHECK(got == same[x], "gradient direction %d/%d/%d at %d", vertical, reverse, part, i);
            }
            end();
        }
    /* A smooth wide ramp must stay between the adjacent sRGB codes,
       including in the presence of opposing P3 components. */
    for (int i = 0; i <= Length; i++) {
        int j = i < Length / 2 ? 0 : 4;
        double u = (double)i / (Length / 2) - (j ? 1 : 0);
        for (int k = 0; k < 3; k++) {
            double v = 255 * clamp01(rgba[j + k] + u * (rgba[j + k + 4] - rgba[j + k]));
            int code = (same[3 + i] >> (8 * (2 - k))) & 255;
            CHECK(code >= floor(v + 1e-9) && code <= ceil(v - 1e-9),
                  "wide channel %d at %d: %d vs %.5f", k, i, code, v);
        }
    }
    CHECK(same[0] == same[3] && same[Pixels - 1] == same[Length + 3], "gradient end padding");
    /* At 1/16 the red channel (.78 * 255 = 198.9) must not overshoot
       to 200 when converted back from 8-bit Display P3.
       At the centre red is negative and must clip without lifting black. */
    CHECK(same[3 + Length / 16] == 0xffc7712e, "wide interior %08x", same[3 + Length / 16]);
    CHECK(same[3 + Length / 2] == 0xff00c068, "wide centre %08x", same[3 + Length / 2]);
}

/* A tagged texture can pass outside sRGB between otherwise ordinary
   stops. Resolving it to a narrow strip must neither amplify a weak
   channel nor turn a monotone segment backwards. */
static void perceptual_axis(void) {
    enum { Length = 2048, Span = Length / 4 };
    const double t[] = {0, .25, .5, .75, 1};
    const double rgba[] = {.15, -.03, .32, 1, 1.21, .1, .125, 1, .53, .94, -.018, 1,
                           -.02, .92, .739, 1, .023, .46, .6, 1};
    begin_sized(Length + 1, 1);
    isim_path_gradient(2, 0, (double[]){.5, 0, Length + .5, 0}, 5, t, rgba, 5, 0, NULL);
    uint32_t previous = at(0, 0);
    for (int i = 1; i <= Length; i++) {
        uint32_t pixel = at(i, 0);
        int segment = (i - 1) / Span;
        const double *a = rgba + 4 * segment;
        double u = (double)i / Span - segment;
        for (int k = 0; k < 3; k++) {
            int code = (pixel >> (8 * (2 - k))) & 255;
            int last = (previous >> (8 * (2 - k))) & 255;
            double delta = a[k + 4] - a[k], v = 255 * clamp01(a[k] + u * delta);
            CHECK(code >= floor(v + 1e-9) && code <= ceil(v - 1e-9),
                  "perceptual channel %d at %d: %d vs %.5f", k, i, code, v);
            CHECK((code - last) * delta >= 0, "reversed perceptual channel %d at %d", k, i);
        }
        previous = pixel;
    }
    /* Blue stays constant while green crosses the gamut boundary.
       It must also match in the texels that supply the repeated pad. */
    const double held[] = {.30, .75, .82, 1, .9, -.04, .82, 1, .30, .75, .82, 1};
    isim_path_gradient(2, 0, (double[]){8.5, 0, Length - 7.5, 0}, 3,
                       (double[]){0, .5, 1}, held, 5, 0, NULL);
    int blue = at(Length / 2, 0) & 255;
    for (int i = 0; i <= Length; i++)
        CHECK((int)(at(i, 0) & 255) == blue, "constant blue changed at %d", i);
    end();
}

/* The red and green channels enter sRGB one fifth of the way in. Both
   the sampled ramp and the vector fallback must clip after interpolation.
   A translucent fill reveals the original colour, including at the crossing. */
static void gradient_crossing(void) {
    const double rgba[] = { -.2, 1.2, 0, 1, .8, .2, 0, 1 }, locs[] = { 0, 1 };
    const double identity[] = { 1, 0, 0, 1, 0, 0 };
    const int tenths[] = { 1, 2, 5 };
    for (int length = 510; length <= 520; length += 10) for (int matrix = 0; matrix < 2; matrix++) {
        begin_sized(length + 1, 1);
        const double g[] = { .5, 0, .5 + length, 0 };
        isim_path_gradient(2, 0, g, 2, locs, rgba, 1, 0, matrix ? identity : NULL);
        for (int over = 0; over <= 1; over++) {
            if (over) isim_gfx_fill_rounded(0, 0, length + 1, 1, 0, (double[]){ 1, 0, 0, .5 });
            for (int i = 0; i < 3; i++) {
                int x = length * tenths[i] / 10;
                double red = tenths[i] / 10. - .2;
                int want = (int)lround(255 * (over ? (.5 + .5 * red) : clamp01(red)));
                uint32_t v = at(x, 0);
                CHECK(abs((int)(v >> 16 & 255) - want) <= 1 && abs((int)(v >> 8 & 255) - (255 - want)) <= 1,
                      "ramp %d matrix %d over %d at %d: %08x", length, matrix, over, x, v);
            }
        }
        end();
    }
}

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
    /* The gap between close buttons fills in only when the spacing allows it. */
    const double buttons[] = { 14, 38, 44, 44, 22, 62, 38, 44, 44, 22 };
    for (int join = 0; join <= 1; join++) {
        begin(0xffffffff);
        isim_gfx_push_group();
        isim_gfx_glass_shapes(2, buttons, NULL, NULL, join ? 22 : 0, 4);
        CHECK((at(60, 60) >> 24) == (join ? 255 : 0), "glass gap with join %d: %08x", join, at(60, 60));
        isim_gfx_pop_group(1);
        end();
    }

    enum { W = 700, H = 700 };
    uint32_t *px[2] = { malloc(sizeof **px * W * H), malloc(sizeof **px * W * H) };
    assert(px[0] && px[1]);
    for (int gap = 0; gap < 5; gap += 2) for (int side = 0; side < 2; side++) {
        for (int k = 0; k < 2; k++) {
            for (int i = 0; i < W * H; i++) px[k][i] = i / W / 8 % 2 ? 0xff2060f0 : 0xfff0a030;
            begin_data(px[k], W, H, W);
            const double a[] = { 20, 20, 540, 300, 150 }, b[] = { 120, 321 + gap, 540, 300, 150 };
            double two[10];
            memcpy(two + (k ? 5 : 0), a, sizeof a); memcpy(two + (k ? 0 : 5), b, sizeof b);
            if (side) for (int i = 0; i < 10; i += 5) { double t = two[i]; two[i] = two[i + 1]; two[i + 1] = t; t = two[i + 2]; two[i + 2] = two[i + 3]; two[i + 3] = t; }
            isim_gfx_glass_shapes(2, two, NULL, NULL, 1 + gap, 4);
            end();
        }
        int differ = 0, worst = 0;
        for (int i = 0; i < W * H; i++) {
            int d = max_rgb_delta(px[0][i], px[1][i]);
            differ += d > 0;
            worst = MAX(worst, d);
        }
        CHECK(worst <= 1, "capsules %d apart, side %d: the order changes %d pixels, up to %d", 1 + gap, side, differ, worst);
    }
    free(px[0]); free(px[1]);
}

extern void isim_gfx_push_shadow_group(double radius, double dx, double dy);
extern void isim_gfx_pop_shadow_group(const double *rgba, double radius, double dx, double dy);
extern void isim_gfx_pop_group_filtered(const double *v, double alpha, double x, double y, double w, double h);
extern void isim_gfx_pop_group_tinted(const double *rgba, double alpha);
extern void isim_image_draw_quad(int handle, const double *quad, double alpha);
extern int isim_image_from_surface(cairo_surface_t *src);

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
    const double radii[] = { 2, 24, 210 };
    for (size_t ri = 0; ri < sizeof radii / sizeof *radii; ri++) {
        double rad = radii[ri];
        int sz = rad > 100 ? 64 : N;
        uint32_t *a = malloc(sizeof *a * (size_t)sz * sz), *b = malloc(sizeof *b * (size_t)sz * sz);
        for (int pass = 0; pass < 2; pass++) {
            begin_data(pass ? b : a, sz, sz, sz);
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
            end();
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
    /* Nested shadow groups (depth 2) do not clobber outer pool. */
    begin(0xfff0f0f0);
    isim_gfx_push_shadow_group(8, 0, 2);
    cairo_rectangle(cr, 20, 20, 60, 60); cairo_set_source_rgba(cr, 0, 0, 0, 1); cairo_fill(cr);
    isim_gfx_push_shadow_group(4, 1, 1);
    cairo_rectangle(cr, 35, 35, 30, 30); cairo_set_source_rgba(cr, 0, 0, 0, 1); cairo_fill(cr);
    isim_gfx_pop_shadow_group(shade, 4, 1, 1);
    isim_gfx_pop_shadow_group(shade, 8, 0, 2);
    CHECK(at(50, 50) != 0xfff0f0f0 && at(2, 2) == 0xfff0f0f0, "nested shadow group failed");
    end();
    /* Fractional clip and translucent target respect clip/alpha (fallback from direct in-place shade_exact). */
    begin(0xffffffff);
    clip_rect(20.5, 20.5, 40, 40);
    cairo_push_group(cr);
    cairo_rectangle(cr, 10, 10, 80, 80); cairo_set_source_rgba(cr, 0, 0, 0, 1); cairo_fill(cr);
    isim_gfx_pop_group_shadow((double[]){ 0, 0, 0, 0.5 }, 4, 0, 0);
    uint32_t edge = at(20, 40), inside = at(40, 40), outside = at(19, 40);
    CHECK(outside == 0xffffffff && edge > inside && edge < 0xffffffff,
          "fractional clip shadow edge wrong: out=%08x edge=%08x in=%08x", outside, edge, inside);
    end();
    begin_sized(N, N);
    cairo_push_group(cr);
    cairo_rectangle(cr, 30, 30, 40, 40); cairo_set_source_rgba(cr, 0, 0, 0, 1); cairo_fill(cr);
    isim_gfx_pop_group_shadow((double[]){ 0, 0, 0, 0.5 }, 4, 0, 0);
    CHECK((at(50, 50) >> 24) > 100 && (at(50, 50) >> 24) < 160 && at(2, 2) == 0,
          "translucent shadow alpha wrong: center=%08x corner=%08x", at(50, 50), at(2, 2));
    end();
}

/* A large opacity group holding only a narrow strip. Compare the optimized
   paint with Cairo through flat and curved clips, preserving an existing path. */
static void clipped_group_ink(void) {
    enum { W = 311, H = 243, PITCH = W + 2 };
    uint32_t image[2][H * PITCH];
    for (int clip = 0; clip < 3; clip++) for (int path = 0; path < 2; path++) {
        for (int k = 0; k < 2; k++) {
            uint32_t *data = image[k];
            for (int i = 0; i < H * PITCH; i++) data[i] = 0xff000000u | ((i * 372711u) & 0xffffff);
            cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)data, CAIRO_FORMAT_ARGB32, W, H, 4 * PITCH);
            cairo_surface_set_device_offset(s, -3, -7);
            screen_cr = cairo_create(s);
            if (clip == 1) cairo_rectangle(cr, 5, 9, W - 14, H - 25);
            if (clip == 2) cairo_arc(cr, W / 2., H / 2., 115, 0, 2 * M_PI);
            if (clip) cairo_clip(cr);
            cairo_translate(cr, 2.5, -3.7);
            isim_gfx_push_group();
            cairo_set_source_rgba(cr, .12, .5, .73, .53);
            cairo_rectangle(cr, .42 * W, -3, W / 4., H + 16);
            cairo_fill(cr);
            if (path) { cairo_rectangle(cr, 77, 50, 39, 21); cairo_new_sub_path(cr); }
            if (k) isim_gfx_pop_group(.73);
            else { cairo_pop_group_to_source(cr); cairo_paint_with_alpha(cr, .73); }
            cairo_set_source_rgb(cr, 0, .3, 1); cairo_fill(cr);
            CHECK(!cairo_status(cr), "opacity group failed");
            cairo_surface_flush(s); cairo_destroy(cr); screen_cr = NULL; cairo_surface_destroy(s);
        }
        CHECK(!memcmp(image[0], image[1], sizeof image[0]), "sparse group clip %d, path %d", clip, path);
    }
}

/* A rectangle has a separable, analytically computable drop shadow.
   Use the normalized discrete Gaussian over six sigma in each direction,
   independent of the runtime implementation and the underlying colours. */
static double shadow_profile(int p, int start, int end, double sigma) {
    if (!sigma) return p >= start && p < end;
    int r = (int)ceil(6 * sigma);
    double sum = 0, inside = 0;
    for (int i = -r; i <= r; i++) {
        double g = exp(-.5 * i * i / (sigma * sigma));
        if (p - i >= start && p - i < end) inside += g;
        sum += g;
    }
    return inside / sum;
}
static void filtered_shadows(void) {
    const double radii[] = { 0, .6, 2.6, 11.2, 29.5, 164 };
    for (size_t n = 0; n < sizeof radii / sizeof *radii; n++) {
        double sigma = radii[n], scale = 1 + n % 3;
        double spec[32] = { [22] = 1, [23] = .5, [25] = 1, [26] = sigma / scale, [27] = 52 / scale, [28] = -7 / scale };
        begin(0xff000000);
        int mirror = n % 2;
        if (mirror) { cairo_translate(cr, N, N); cairo_scale(cr, -1, -1); }
        clip_rect(7, 4, N - 12, N - 13);
        cairo_scale(cr, scale, scale);
        isim_gfx_push_group();
        cairo_rectangle(cr, 18 / scale, 31 / scale, 35 / scale, 65 / scale);
        cairo_set_source_rgb(cr, 0, 0, 1);
        cairo_fill(cr);
        isim_gfx_pop_group_filtered(spec, 1, 18 / scale, 31 / scale, 35 / scale, 65 / scale);
        int worst = 0;
        double horizontal[N];
        for (int x = 7; x < N - 5; x++) horizontal[x] = shadow_profile(x, 70, 105, sigma);
        for (int y = 4; y < N - 9; y++) {
            double vertical = shadow_profile(y, 24, 89, sigma);
            for (int x = 7; x < N - 5; x++) {
                int source = x >= 18 && x < 53 && y >= 31 && y < 96;
                double coverage = source ? 0 : vertical * horizontal[x];
                uint32_t pixel = mirror ? at(N - 1 - x, N - 1 - y) : at(x, y);
                int red = pixel >> 16 & 255, green = pixel >> 8 & 255;
                worst = MAX(worst, abs(red - (int)lround(255 * coverage)));
                worst = MAX(worst, abs(green - (int)lround(127.5 * coverage)));
                if ((pixel & 255) != (source ? 255u : 0u) || pixel >> 24 != 255) worst = 255;
            }
        }
        CHECK(worst <= 1, "filtered shadow sigma %.2f at %.0fx: max error %d", sigma, scale, worst);
        CHECK(at(mirror ? 4 : N - 5, 55) == 0xff000000 && at(87, mirror ? N - 4 : 3) == 0xff000000,
              "shadow escaped the clip");
        end();
    }
}

/* The outer shadow sees the combined alpha of both the object and its
   inner shadow. Independent reference convolution of the intermediate
   silhouette, with a final group opacity and a translucent inner colour. */
static void stacked_shadows(void) {
    const double inner[32] = { [23] = 1, [25] = .7, [26] = 2.3, [27] = -9, [28] = 4 };
    const double outer[32] = { [24] = 1, [25] = 1, [26] = 5.4, [27] = 13, [28] = -6 };
    const double opacity = .8;
    begin(0xff000000);
    isim_gfx_push_group();
    isim_gfx_push_group();
    cairo_rectangle(cr, 39, 36, 37, 49);
    cairo_set_source_rgb(cr, 1, 0, 0);
    cairo_fill(cr);
    isim_gfx_pop_group_filtered(inner, 1, 39, 36, 37, 49);
    isim_gfx_pop_group_filtered(outer, opacity, 39, 36, 37, 49);
    double silhouette[N][N], g[N], sum = 0;
    for (int y = 0; y < N; y++) {
        double py = shadow_profile(y, 40, 89, inner[26]);
        for (int x = 0; x < N; x++) {
            int red = x >= 39 && x < 76 && y >= 36 && y < 85;
            silhouette[y][x] = red ? 1 : inner[25] * py * shadow_profile(x, 30, 67, inner[26]);
        }
        g[y] = exp(-.5 * y * y / (outer[26] * outer[26]));
        sum += (y ? 2 : 1) * g[y];
    }
    int worst = 0;
    for (int y = 16; y < 106; y += 5) for (int x = 19; x < 114; x += 4) {
        double shadow = 0;
        for (int j = 0; j < N; j++) for (int i = 0; i < N; i++)
            shadow += g[abs(x - 13 - i)] * g[abs(y + 6 - j)] * silhouette[j][i];
        int red = x >= 39 && x < 76 && y >= 36 && y < 85;
        double green = silhouette[y][x] - red;
        double blue = (1 - silhouette[y][x]) * shadow / (sum * sum);
        uint32_t got = at(x, y);
        worst = MAX(worst, abs((int)(got >> 16 & 255) - (int)lround(255 * opacity * red)));
        worst = MAX(worst, abs((int)(got >> 8 & 255) - (int)lround(255 * opacity * green)));
        worst = MAX(worst, abs((int)(got & 255) - (int)lround(255 * opacity * blue)));
    }
    CHECK(worst <= 2, "stacked shadows: max error %d", worst);
    end();
}

/* Filtered group blur (opaque edge-clamped and transparent zero-padded) matches direct 3-pass reference. */
static void filtered_blurs(void) {
    const double radii[] = { 2, 9, 111, 112 };
    for (size_t ri = 0; ri < sizeof radii / sizeof *radii; ri++) for (int opq = 0; opq < 2; opq++) {
        int W = 73, H = 59;
        uint32_t *got = calloc((size_t)W * H, sizeof *got);
        uint32_t *ref = calloc((size_t)W * H, sizeof *ref);
        begin_data(got, W, H, W);
        cairo_push_group(cr);
        cairo_set_source_rgba(cr, 0.8, 0.3, 0.1, 1); cairo_rectangle(cr, 18, 15, 21, 19); cairo_fill(cr);
        cairo_set_source_rgba(cr, 0.1, 0.6, 0.9, 0.7); cairo_rectangle(cr, 31, 21, 17, 23); cairo_fill(cr);
        double v[30] = { 0 };
        v[20] = radii[ri];
        v[29] = opq ? 4 : 0;
        isim_gfx_pop_group_filtered(v, 1.0, 18, 15, 30, 29);
        end();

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
        { 0.9, 0.4, 0.2, 0.85 }, { 1.5, -0.2, 0.7, 0.6 }, { 1.0, 1.0, 1.0, 1.0 }
    };
    const struct { int sz; int empty; double alpha; } shapes[] = {
        { 15, 0, 1.0 }, { 16, 0, 1.0 }, { 64, 1, 1.0 }, { 67, 0, 1.0 }, { 32, 0, 0.5 }
    };
    for (size_t si = 0; si < sizeof shapes / sizeof *shapes; si++) {
        int sz = shapes[si].sz;
        uint32_t *got = calloc((size_t)sz * sz, sizeof *got), *ref = calloc((size_t)sz * sz, sizeof *ref);
        for (size_t ti = 0; ti < sizeof tints / sizeof *tints; ti++) {
            memset(got, 0, (size_t)sz * sz * sizeof *got);
            memset(ref, 0, (size_t)sz * sz * sizeof *ref);
            begin_data(got, sz, sz, sz);
            cairo_push_group(cr);
            if (!shapes[si].empty) paint_tint_sample(cr, sz);
            isim_gfx_pop_group_tinted(tints[ti], shapes[si].alpha);
            end();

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
            worst = MAX(worst, max_argb_delta(got[i], ref[i]));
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
        uint32_t want = 0xff000000u;
        for (int k = 0; k < 3; k++) {
            double c = had_past
                ? ((before >> 8 * k & 255) / 255. + off0[k]) * (1 - tint[3]) + tint[3] * tint[2 - k]
                : (before >> 8 * k & 255) / 255. * half_float(1 - half_float(tint[3])) + half_float(half_float(tint[2 - k]) * half_float(tint[3]));
            want |= (uint32_t)lround(255 * fmin(1, fmax(0, c))) << 8 * k;
        }
        int worst = max_rgb_delta(after, want);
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
        begin_data(got, sz, sz, sz);
        cairo_push_group(cr);
        cairo_rectangle(cr, 12, 11, rw, rh); cairo_set_source_rgba(cr, 0, 0, 0, 1); cairo_fill(cr);
        isim_gfx_pop_group_shadow((double[]){ 0, 0, 0, 1.0 }, rad, 0, 0);
        end();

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
        begin_data(got, W, H, W);
        cairo_push_group(cr);
        cairo_set_source_rgba(cr, 0.9, 0.3, 0.2, 1.0); cairo_rectangle(cr, 12, 10, 20, 18); cairo_fill(cr);
        cairo_set_source_rgba(cr, 0.2, 0.7, 0.95, 0.55); cairo_rectangle(cr, 24, 18, 22, 20); cairo_fill(cr);
        isim_gfx_pop_group_filtered(v, 1.0, 12, 10, 34, 28);
        end();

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

/* A transparent neighbour must not change the rounding on an opaque pixel. Exercise both
   the in-place rectangle and the temporary surface through a path, including vector tails. */
static void translucent_fills(void) {
    enum { W = 263, H = 8, S = W + 3 };
    uint32_t px[H][S], before[H][S];
    const double colours[][4] = {{.12, .61, .93, .3}, {1, .5, 0, .17}, {0, .75, 1, .5}, {.8, 0, .9, .9999}, {1, 1, 1, .0001}};
    /* Include a one-pixel fill, short vector tails and long scanlines. */
    const int ends[] = {3, 4, 5, 6, 7, W - 3, W - 2, W - 1, W};
    for (int hole = 0; hole < 2; hole++) for (size_t slot = 0; slot < sizeof ends / sizeof *ends; slot++)
        for (size_t c = 0; c < sizeof colours / sizeof *colours; c++) {
            int width = ends[slot];
            for (int y = 0; y < H; y++) for (int x = 0; x < S; x++) {
                unsigned a = y == 1 ? 0 : y == 2 ? 105 : y == 3 ? 255 : x % 256;
                unsigned r = y == 2 ? 37 : (x * 131 + y) % (a + 1);
                px[y][x] = a << 24 | r << 16 | (a - r) << 8 | a;
            }
            px[5][width - 1] = px[5][2];
            memcpy(before, px, sizeof px);
            begin_data(&px[0][0], W, H, S);
            clip_rect(2, 1, width - 2, H - 2);
            const double *rgba = colours[c];
            if (hole) {
                cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
                isim_path_rect(2, 1, width - 2, H - 2, 0);
                isim_path_rect(51, 4, 8, 2, 0);
                isim_path_fill(rgba);
                CHECK(cairo_has_current_point(cr), "lost the preserved path");
            } else isim_gfx_fill_rounded(2, 1, width - 2, H - 2, 0, rgba);
            end();
            double part = half_float(rgba[3]), rest = half_float(1 - part);
            int diffs = 0;
            for (int y = 0; y < H; y++) for (int x = 0; x < S; x++) {
                uint32_t v = px[y][x];
                if (x < 2 || x >= width || y < 1 || y >= H - 1 || (hole && x >= 51 && x < 59 && y >= 4 && y < 6)) {
                    diffs += v != before[y][x];
                    continue;
                }
                for (int k = 0; k < 4; k++) {
                    unsigned got = v >> (8 * k) & 255;
                    diffs += got > (v >> 24);
                    double src = k == 3 ? part : half_float(half_float(rgba[2 - k]) * part);
                    unsigned dst = before[y][x] >> (8 * k) & 255;
                    diffs += got != (unsigned)lround(dst * rest + 255 * src);
                }
            }
            CHECK(!diffs, "translucent fill %zu, hole %d, width %d: %d errors", c, hole, width, diffs);
        }
}

/* Surface scale is independent of the drawing matrix. On transparent
   targets a raw write in device coordinates would miss the intended box. */
static void scaled_surface_fill(void) {
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 24, 24);
    cairo_surface_set_device_scale(s, 2, 2);
    screen_cr = cairo_create(s);
    cairo_surface_destroy(s);
    isim_gfx_fill_rounded(4, 4, 4, 4, 0, (double[]){ 1, 0, 0, .5 });
    CHECK(!at(6, 6) && at(12, 12) == 0x80800000, "scaled fill %08x/%08x", at(6, 6), at(12, 12));
    end();
}

/* A signed component can come back into gamut over the actual backdrop.
   Exercise both directions in a clipped group, including the padded ends,
   a non-opaque backdrop and the bounds of a partial repaint. */
static void translucent_gradient(void) {
    const double locs[] = { 0, .5, 1 };
    const double stops[] = { -.25, 1.25, .25, .75, 0, 1, .75, .5, .25, .75, .25, .25 };
    const uint32_t bg[] = { 0xffffffff, 0xff808080, 0xff000000, 0x80602040, 0 };
    for (int vertical = 0; vertical < 2; vertical++) for (int whole = 0; whole < 2; whole++) for (int split = 0; split < 2; split++) {
        begin(0xff123456);
        clip_rect(5, 7, 44, 40);
        cairo_push_group(cr);
        cairo_surface_t *group = cairo_get_group_target(cr);
        int w, h, stride;
        uint32_t *px = surface_argb(group, &w, &h, &stride);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) px[j * stride + i] = bg[(i + j) % 5];
        cairo_surface_mark_dirty(group);
        if (split) {
            cairo_rectangle(cr, 5, 7, 17, 19);
            cairo_rectangle(cr, 25, 27, 24, 20);
            cairo_clip(cr);
        }
        cairo_scale(cr, 2, 2);
        cairo_translate(cr, .25, .25);
        cairo_rectangle(cr, 4.75, 5.75, 17, 15);
        const double g[] = { vertical ? 0 : 8, vertical ? 16 : 0, vertical ? 0 : 16, vertical ? 8 : 0 };
        isim_path_gradient(whole ? 2 : 0, 0, g, 3, locs, stops, 1, 0, NULL);
        CHECK(cairo_has_current_point(cr), "gradient lost the path");
        cairo_surface_flush(group);
        int diffs = 0;
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
            int x = i + 5, y = j + 7;
            uint32_t dst = bg[(i + j) % 5], got = px[j * stride + i];
            if (split && !((x < 22 && y < 26) || (x >= 25 && y >= 27))) { diffs += got != dst; continue; }
            if (!whole && (x < 10 || x >= 44 || y < 12 || y >= 42)) { diffs += got != dst; continue; }
            double u = clamp01((vertical ? 32 - y : x - 16) / 16.);
            double c[] = { -.25 + .5 * u, 1.25 - .5 * u, .75 - fabs(u - .5) };
            double a = .75 - .5 * u;
            unsigned alpha = (unsigned)lround(255 * a + (dst >> 24) * (1 - a));
            diffs += (got >> 24) != alpha;
            for (int k = 0; k < 3; k++) {
                int shift = 16 - 8 * k;
                double v = 255 * c[k] * a + (dst >> shift & 255) * (1 - a);
                diffs += (got >> shift & 255) != (unsigned)lround(fmin(alpha, fmax(0, v)));
            }
        }
        CHECK(!diffs, "signed gradient vertical %d whole %d split %d: %d errors", vertical, whole, split, diffs);
        cairo_pattern_destroy(cairo_pop_group(cr));
        CHECK(at(20, 20) == 0xff123456, "gradient escaped its group");
        end();
    }
    const double g[] = { .5, .5, 32.5, .5 };
    begin(0xff808080);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    isim_path_gradient(2, 0, g, 3, locs, stops, 1, 0, NULL);
    CHECK((at(16, 8) >> 24) == 128, "gradient ignored SOURCE");
    end();

    begin(0xff808080);
    cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
    cairo_rectangle(cr, 0, 0, N, N);
    cairo_rectangle(cr, 12, 12, 8, 8);
    isim_path_gradient(0, 0, g, 3, locs, stops, 1, 0, NULL);
    CHECK(at(2, 8) == 0xff00ff5d && at(16, 16) == 0xff808080, "gradient around hole %08x", at(2, 8));
    end();

    begin(0xff808080);
    const double fade[] = { -.25, 0, 0, 1, -.25, 0, 0, 0, 0, 1.25, 0, 0, 0, 1.25, 0, 1 };
    isim_path_gradient(2, 0, g, 4, (double[]){ 0, .5, .5, 1 }, fade, 1, 0, NULL);
    CHECK(at(8, 1) == 0xff204040 && at(16, 1) == 0xff808080 && at(24, 1) == 0xff40df40, "clear gradient stop");
    end();
}

/* Only opaque parts of sampled diagonals or masked ramps cover glass
   and retained wide backgrounds. Identical clipped RGB cannot tell us. */
static void sampled_gradient_cover(void) {
    const double loc[] = {0, 1}, fade[] = {0, 0, 0, 1, -.2, 0, 0, 0};
    const double black[] = {-.2, 0, 0, 1, -.2, 0, 0, 1};
    for (int pane = 0; pane < 2; pane++) for (int shape = 0; shape < 4; shape++) {
        begin(0xff000000);
        double g[] = {45, 60, 645, shape == 1 ? 60 : 120};
        if (pane) isim_gfx_glass_ground(0, 0, N, N, 0, (float[]){0, 0, -.2f}, 1, 1);
        else {
            clip_rect(7, 11, 106, 96);
            cairo_push_group(cr);
            isim_path_gradient(2, 0, g, 2, loc, black, 1, 0, NULL);
        }
        cairo_save(cr);
        cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
        /* The smaller masked diagonal visits fewer pixels than phases.
           Include an opaque padded start, a hole and a translucent tail. */
        cairo_rectangle(cr, shape ? 10.25 : 10, 18, shape == 3 ? 60 : 100, shape == 3 ? 60 : 82);
        if (shape) {
            cairo_new_sub_path(cr);
            cairo_arc(cr, 29, 60, 8, 0, 2 * M_PI);
        }
        cairo_pattern_t *source = cairo_pattern_reference(cairo_get_source(cr));
        isim_path_gradient(0, 0, g, 2, loc, fade, 5, 0, NULL);
        CHECK(cairo_get_source(cr) == source, "sampled gradient changed Cairo source");
        cairo_pattern_destroy(source);
        cairo_new_path(cr);
        cairo_restore(cr);
        if (pane) {
            CHECK(!isim_host_on_glass(14, 58, 3, 4) && isim_host_on_glass(shape == 3 ? 56 : 82, 58, 3, 4),
                  "sampled cover %d", shape);
            CHECK(!shape || (isim_host_on_glass(10, 60, 1, 1) && isim_host_on_glass(27, 58, 4, 4)),
                  "masked hole or fractional edge covered %d", shape);
        }
        isim_gfx_fill_rounded(8, 32, 100, 56, 0, (double[]){1, 1, 1, .5});
        CHECK((at(16, 60) >> 16 & 255) == 128 && (at(28, 60) >> 16 & 255) == (shape ? 102 : 128),
              "covered, hole on %d shape %d: %08x %08x", pane, shape, at(16, 60), at(28, 60));
        if (!pane) cairo_pattern_destroy(cairo_pop_group(cr));
        glass_ground_clear();
        end();
    }
}

/* A secondary label is a coverage mask, including in a translucent group.
   Invert the backdrop so an unfiltered label is always distinguishable.
   Intrinsic colour, opaque artwork and an actually transparent destination
   are the unfiltered controls. */
static void material_ink(void) {
    const uint32_t sky = 0xff3478c0;
    double v[32] = { 0 };
    v[0] = v[6] = v[12] = -1;
    v[4] = v[9] = v[14] = 1;
    v[18] = 1 / .6;
    v[29] = 2;
    for (int wash = 0; wash < 3; wash++) for (int fade = 0; fade < 2; fade++) {
        uint32_t ref[3];
        for (int nested = 0; nested <= 1; nested++) {
            begin(sky);
            clip_rect(7, 8, 103, 99);
            if (nested) isim_gfx_push_group();
            if (wash) {
                cairo_set_source_rgba(cr, .93, .37, .09, wash == 1 ? .4 : 1);
                cairo_paint(cr);
            }
            cairo_set_source_rgb(cr, .24, .57, .31);
            cairo_rectangle(cr, 55, 27, 17, 30); cairo_fill(cr);
            clip_rect(23, 12, 76, 75);
            if (nested) isim_gfx_push_group();
            clip_rect(31, 23, 52, 39);
            uint32_t before = at(32, 24);
            if (!nested) {
                ref[0] = 0xff000000u | (~before & 0xffffff);
                ref[1] = before;
                ref[2] = 0xff000000u | (~at(64, 29) & 0xffffff);
            }
            isim_gfx_push_group();
            cairo_set_source_rgba(cr, 60 / 255., 60 / 255., 67 / 255., .6);
            cairo_rectangle(cr, 37, 27, 36, 30);
            cairo_fill(cr);
            isim_gfx_pop_group_filtered(v, 1, 37, 27, 36, 30);
            CHECK(at(32, 24) == before, "backdrop leaked into a blank part of the group");
            CHECK(at(64, 29) == ref[2], "a run must follow the local backdrop");
            if (nested) {
                CHECK(at(38, 29) == ref[0], "group wash=%d got %08x expected %08x", wash, at(38, 29), ref[0]);
                isim_gfx_pop_group(1);
                isim_gfx_pop_group(fade ? .99 : 1);
                for (int k = 0; k < 2; k++) {
                    uint32_t got = at(k ? 32 : 38, k ? 24 : 29);
                    for (int c = 0; c < 32; c += 8) {
                        int want = (int)(ref[k] >> c & 255);
                        if (fade) want = (int)lround(.99 * want + .01 * (sky >> c & 255));
                        CHECK(abs((int)(got >> c & 255) - want) <= 1,
                              "wash=%d fade=%d sample=%d channel=%d got %08x expected %d", wash, fade, k, c, got, want);
                    }
                }
            } else CHECK(at(38, 29) == ref[0], "opaque backdrop wash=%d", wash);
            end();
        }
    }
    begin(sky);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    isim_gfx_push_group();
    cairo_set_source_rgba(cr, .2, .2, .2, .6);
    cairo_paint(cr);
    uint32_t original = at(50, 50);
    isim_gfx_pop_group_filtered(v, 1, 0, 0, N, N);
    CHECK(at(50, 50) == original, "no opaque backdrop, preserve source ink");
    end();
}

/* Intrinsic art can happen to be exactly the tint, including on glyph
   edges. The two rectangles intentionally have identical premultiplied
   pixels but only the first is ink. Keep unrelated groups unmarked. */
static void material_intrinsic(void) {
    double v[32] = { 0 };
    v[4] = 1; v[18] = 1 / .6; v[29] = 2; v[30] = 0x013c3c43;
    for (int offset = 0; offset <= 1; offset++) {
        begin(0xff004080);
        if (offset) {
            clip_rect(8, 7, N - 14, N - 22);
            cairo_translate(cr, 17, 19);
        }
        isim_gfx_push_group();
        isim_gfx_push_group();
        mark_intrinsic();
        CHECK(!isim_host_intrinsic_mask(cairo_get_group_target(cr)), "plain drawing must not allocate a mask");
        int prior = isim_gfx_vibrant_text(1);
        CHECK(!prior && isim_gfx_vibrant_text(1) == 1, "vibrant scope saves the previous state");
        CHECK(!isim_host_intrinsic_mask(cairo_get_group_target(cr)), "no mask for plain foreground");
        cairo_set_source_rgba(cr, 60 / 255., 60 / 255., 67 / 255., .6);
        cairo_rectangle(cr, 10, 10, 15, 15);
        cairo_fill(cr);
        cairo_save(cr);
        cairo_rectangle(cr, 27, 10, 15, 15);
        cairo_clip(cr);
        cairo_push_group(cr);
        cairo_set_source_rgb(cr, 60 / 255., 60 / 255., 67 / 255.);
        cairo_paint(cr);
        cairo_pop_group_to_source(cr);
        mark_intrinsic();
        cairo_paint_with_alpha(cr, .6);
        cairo_restore(cr);
        CHECK(isim_gfx_vibrant_text(prior) == 1, "restore ordinary text");
        int x = 16 + offset * 17, y = 15 + offset * 19;
        uint32_t original = at(x + 17, y);
        CHECK(original == at(x, y), "control must have the same pixels");
        isim_gfx_pop_group_filtered(v, 1, 10, 10, 32, 15);
        CHECK(at(x, y) == 0xffff0000 && at(x + 17, y) == original, "colour glyph collision (offset %d)", offset);
        CHECK(!isim_host_intrinsic_mask(cairo_get_group_target(cr)), "mark escaped its layer");
        isim_gfx_pop_group(1);
        end();
    }
}

/* The private bridge appends the unsampled stops to the vector fallback.
   Round the texture at its own sample centres, even in a transformed group
   or when only a fragment of the affected rectangle is being repainted. */
static void perceptual_texture(void) {
    if (isim_os_version() < 260000) return;
    const double stops[] = {0, .5, 1, 0, 1};
    const double colors[] = { .04, .91, .18, 1, -.22, .65, .77, 1, .08, .06, .98, 1,
                              .04, .91, .18, 1, .08, .06, .98, 1 };
    const double map[] = { .875, .125, -.0625, 1.25, 2.375, -7.5 };
    const double geom[][6] = { { 10, 8, 115, 88 }, { 38, 62, 7, 38, 62, 66 },
                               { 49, 57, -1.27, 3.41 }, { 4, 0, 110, 0 } };
    uint32_t full[N * N];
    for (int g = 0; g < 4; g++) for (int clip = 0; clip < 2; clip++) {
        int kind = g == 3 ? 0 : g;
        begin(0xff203040);
        if (clip) {
            clip_rect(21, 13, 77, 96);
            cairo_push_group(cr);
        }
        cairo_translate(cr, -.375, 4.125);
        cairo_scale(cr, 1.125, .875);
        isim_path_gradient(2, kind, geom[g], 5, stops, colors, 5 | (2 << 3), 0, g == 3 ? NULL : map);
        const struct wide_list *history = cairo_surface_get_user_data(cairo_get_group_target(cr), &wide_key);
        const struct wide_gradient *ramp = history && history->n ? &history->at[history->n - 1] : NULL;
        double rgb[3];
        int ok = ramp && isim_host_gradient_sample(ramp->shown, 60, 50, rgb, 1);
        CHECK(ok && isfinite(rgb[0]) && isfinite(rgb[1]) && isfinite(rgb[2]), "missing gradient source %d", g);
        if (clip) {
            cairo_pop_group_to_source(cr);
            cairo_paint(cr);
        }
        int errors = 0;
        for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
            if (!clip) full[y*N+x] = at(x, y);
            else {
                int inside = x >= 21 && x < 98 && y >= 13 && y < 109;
                if (at(x,y) != (inside ? full[y*N+x] : 0xff203040)) errors++;
            }
        }
        CHECK(!errors && full[12*N+16] != full[94*N+90], "partial gradient %d: %d changed", g, errors);
        end();
    }

    /* A pair of coincident stops in the middle changes color across a single texel.
       Reversing the axis reverses the sample positions. */
    const double edge_t[] = {0, .5, 1, 0, .5, .5, 1};
    const double edge_c[] = {0, .9, .1, 1, -.1, .6, .7, 1, 0, .05, 1, 1,
                             0, .9, .1, 1, 0, .9, .1, 1, 0, .05, 1, 1, 0, .05, 1, 1};
    for (int back = 0; back < 2; back++) {
        begin(0);
        double axis[] = {back ? 108 : 12, 0, back ? 12 : 108, 0};
        isim_path_gradient(2, 0, axis, 7, edge_t, edge_c, 5 | (4 << 3), 0, NULL);
        int errors = 0;
        for (int i = 0; i < N; i++) {
            uint32_t px = at(back ? N-1-i : i, 50);
            if (!back) full[i] = px;
            else if (px != full[i]) errors++;
        }
        CHECK(!errors && full[0] == full[59] && full[60] == full[N - 1] &&
              (full[0] >> 8 & 255) > 210 && (full[60] & 255) > 245, "hard stop or padding, %d differences", errors);
        end();
    }

    /* A degenerate axis, unsupported stops or a short span must fall
       back without interpreting the appended stops as part of the paint. */
    for (int mode = 0; mode < 4; mode++) for (int tagged = 0; tagged < 2; tagged++) {
        double loc[5], c[20];
        memcpy(loc, stops, sizeof loc);
        memcpy(c, colors, sizeof c);
        if (mode == 1) c[15] = .5;
        if (mode == 2) loc[3] = .2;
        if (mode == 3) c[12] = NAN;
        begin(0xff140612);
        const double axis[] = {0, 0, mode == 0 ? 10 : 112, 0};
        isim_path_gradient(2, 0, axis, tagged ? 5 : 3, loc, c, tagged ? 5 | (2 << 3) : 5, 0, NULL);
        int errors = 0;
        for (int i = 0; i < N; i++) {
            if (!tagged) full[i] = at(i, 12);
            else if (full[i] != at(i, 12)) errors++;
        }
        CHECK(!errors, "texture fallback %d, %d changes", mode, errors);
        end();
    }
}

/* A clipped or mirrored angular stroke must put the seam on the same
   side of each pixel as the full sweep. Use integer edges so coverage
   is exact, including the outer half of the stroke. */
static void sweep_stroke(void) {
    const double loc[] = {0, 1}, rgba[] = {1, 0, 0, 1, 0, 0, 1, 1};
    for (int angle = 0; angle < 2; angle++) {
        double start = angle ? M_PI / 6 : -M_PI / 2;
        double g[] = {0, 0, start, start + 2 * M_PI};
        uint32_t full[N][N];
        begin(0xff00ff00);
        cairo_translate(cr, 60, 60);
        isim_path_gradient(2, 2, g, 2, loc, rgba, 1, 0, NULL);
        for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) full[y][x] = at(x, y);
        CHECK(full[10][60] != full[110][60], "empty reference sweep");
        end();
        for (int pass = 0; pass < 4; pass++) {
            int part = pass & 1, mirror = pass & 2, errors = 0, peak = 0;
            begin(0xff00ff00);
            if (part) clip_rect(22, 14, 91, 97);
            cairo_push_group(cr);
            cairo_translate(cr, 60, 60);
            if (mirror) cairo_scale(cr, -1, 1);
            cairo_rectangle(cr, -45, -45, 90, 90);
            isim_path_gradient(1, 2, g, 2, loc, rgba, 1, 14, NULL);
            cairo_pop_group_to_source(cr);
            cairo_paint(cr);
            for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
                double r = fmax(fabs(x + .5 - 60), fabs(y + .5 - 60));
                int visible = !part || (x >= 22 && x < 113 && y >= 14 && y < 111);
                uint32_t expected = visible && r >= 38 && r < 52 ? full[y][mirror ? N-1-x : x] : 0xff00ff00;
                int d = max_rgb_delta(at(x, y), expected);
                if (d) errors++;
                if (d > peak) peak = d;
            }
            CHECK(!errors, "angular stroke %d/%d: %d mismatches, peak %d", angle, pass, errors, peak);
            end();
        }
    }
}

/* A shape with fractional edges has the same interior as the unmasked
   ramp. Cover a patterned translucent backing in an offset group. */
static void masked_opacity(void) {
    const double loc[] = { 0, .5, 1 };
    const double ramp[] = { -.2, .8, .4, .91, -.15, .5, .8, .8, .05, .24, 1.18, .97 };
    const uint32_t bg[] = { 0xffffffff, 0xff404040, 0x80504010, 0 };
    enum { L=7, T=13, W=100, H=90 };
    uint32_t full[W*H], coverage[W*H];
    for (int direction = 0; direction < 3; direction++) {
        double g[] = { 0, 0, N, 0 };
        if (direction == 1) { g[2] = 0; g[1] = N; }
        if (direction == 2) { g[0] = -215; g[1] = -215; g[2] = 370; g[3] = 370; }
        for (int pass = 0; pass < 4; pass++) {
            begin(0x123456);
            clip_rect(L, T, W, H);
            cairo_push_group(cr);
            cairo_surface_t *s = cairo_get_group_target(cr);
            int w,h,stride;
            uint32_t *px = surface_argb(s, &w, &h, &stride);
            if (!px || w != W || h != H) {
                CHECK(0, "no isolated gradient group");
                cairo_pattern_destroy(cairo_pop_group(cr));
                end();
                return;
            }
            if (pass != 1) {
                for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
                    px[y*stride+x] = bg[(x+y)&3];
                cairo_surface_mark_dirty(s);
            }
            if (pass == 3) clip_rect(21, 16, 41, 59);
            cairo_scale(cr, 2, 2);
            cairo_arc(cr, 28.25, 28.75, 20.375, 0, 2*M_PI);
            if (pass == 1) { cairo_set_source_rgb(cr, 1,1,1); cairo_fill(cr); }
            else isim_path_gradient(pass ? 0 : 2, 0, g, 3, loc, ramp, 5, 0, NULL);
            cairo_surface_flush(s);
            int errors=0, edges=0, full_area=0;
            for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
                uint32_t p = px[y*stride+x], at = y*W+x;
                if (!pass) full[at] = p;
                else if (pass == 1) coverage[at] = p>>24;
                else {
                    unsigned a = coverage[at];
                    if (pass == 3 && (x+L<21 || x+L>=62 || y+T<16 || y+T>=75)) a = 0;
                    edges += a>0 && a<255;
                    full_area += a==255;
                    for (int k = 0; k <= 24; k += 8) {
                        unsigned dst = bg[(x+y)&3] >> k & 255, src = full[at] >> k & 255;
                        int want = (dst*(255-a) + src*a + 127) / 255;
                        errors += abs((int)(p>>k&255) - want) > (a>0 && a<255);
                    }
                }
            }
            if (pass >= 2) CHECK(!errors && edges && full_area, "masked gradient %d pass %d: %d errors", direction, pass, errors);
            cairo_pattern_destroy(cairo_pop_group(cr));
            CHECK(at(55, 56) == 0xff123456, "gradient escaped group");
            end();
        }
    }
}

/* Turn a translucent wide gradient around a pixel centre. Resolve the
   signed red channel in user space, then composite it over white. */
static void transformed_card(void) {
    if (isim_os_version() < 260000) return;
    const double loc[] = {0, .5, 1};
    const double colors[] = {0, .75, .35, .7, -.2, .56, .75, .7, .1, .2, 1, .7};
    const double angles[] = {0, .00001, .4, M_PI_2};
    for (int axis = 0; axis < 3; axis++) for (int i = 0; i < 4; i++) {
        double dx = axis == 0 ? 0 : 40, dy = axis == 1 ? 0 : 40;
        const double g[] = {-dx, -dy, dx, dy};
        begin(0xffffffff);
        cairo_translate(cr, 60.5, 60.5);
        cairo_rotate(cr, angles[i]);
        if (i == 2) {
            cairo_matrix_t skew = {1.27, .1, -.16, .89, 0, 0};
            cairo_transform(cr, &skew);
        }
        rounded(-49, -49, 98, 98, 10);
        isim_path_gradient(0, 0, g, 3, loc, colors, 5, 0, NULL);
        int worst = 0;
        for (int y = 44; y <= 76; y++) for (int x = 44; x <= 76; x++) {
            double u = x + .5, v = y + .5;
            cairo_device_to_user(cr, &u, &v);
            double phase = (u * dx + v * dy) / (dx * dx + dy * dy);
            double red = -.2 + fabs(phase) * (phase < 0 ? .2 : .3);
            int delta = abs((int)(at(x, y) >> 16 & 255) - (int)lround(255 * (.3 + .7 * red)));
            if (delta > worst) worst = delta;
        }
        CHECK(worst <= 1, "transformed gradient %d at %.5f differs by %d", axis, angles[i], worst);
        end();
    }
}

int main(void) {
    transformed_card();
    sweep_stroke();
    masked_opacity();
    perceptual_texture();
    material_ink();
    material_intrinsic();
    clipped_bitmaps();
    enlarged_bitmap();
    translucent_gradient();
    sampled_gradient_cover();
    translucent_fills();
    scaled_surface_fill();
    blends();
    shadows();
    covers();
    joined();
    long_gradient();
    perceptual_axis();
    gradient_crossing();
    shadow_paths();
    clipped_group_ink();
    filtered_shadows();
    stacked_shadows();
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
