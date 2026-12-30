/* Exercise glass shapes with different clip regions, transforms and target surfaces. */
#include "host.c"
#include <assert.h>
#include <float.h>
#include <cairo-pdf.h>

static cairo_surface_t *begin_glass_image(int width, int height) {
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    screen_cr = cairo_create(s);
    return s;
}
static uint32_t *glass_pixels(cairo_surface_t *s) {
    cairo_surface_flush(s);
    return (uint32_t *)cairo_image_surface_get_data(s);
}
static void finish_glass_surface(cairo_surface_t *s) {
    cairo_destroy(cr);
    cairo_surface_destroy(s);
    screen_cr = NULL;
}

static int validate_clip(void) {
    int fail = 0;
    for (int kind = 0; kind < 4; kind++) {
        cairo_surface_t *s = begin_glass_image(160, 150);
        cairo_set_source_rgb(cr, .10, .40, .60);
        cairo_paint(cr);
        uint32_t *px = glass_pixels(s);
        uint32_t original = *px;
        cairo_save(cr);
        if (kind == 0)
            cairo_rectangle(cr, 40, 35, 80, 80);
        else if (kind == 1 || kind == 3)
            cairo_arc(cr, 80, 75, 40, 0, 2 * M_PI);
        else {
            cairo_rectangle(cr, 40, 35, 28, 80);
            cairo_rectangle(cr, 92, 35, 28, 80);
        }
        cairo_clip(cr);
        if (kind == 3) {
            cairo_push_group(cr);
            cairo_set_source_rgb(cr, .10, .40, .60);
            cairo_paint(cr);
        }
        isim_gfx_glass(16, 16, 126, 120, 12, NULL, 4);
        if (kind == 3) {
            cairo_pop_group_to_source(cr);
            cairo_paint(cr);
        }
        cairo_restore(cr);
        cairo_surface_flush(s);
        int changed = 0, bad = 0, center = 0;
        for (int i = 0; i < 150; i++)
            for (int j = 0; j < 160; j++) {
                double d = hypot(i - 74.5, j - 79.5);
                int outside = (kind == 1 || kind == 3) ? d > 41
                                                       : i < 35 || i >= 115 || j < 40 || j >= 120 ||
                                                             (kind == 2 && j >= 68 && j < 92);
                if (px[160 * i + j] != original) {
                    changed++;
                    if (outside)
                        bad++;
                    if (d < 4)
                        center++;
                }
            }
        printf("clip %d, changed %d, outside %d, center %d\n", kind, changed, bad, center);
        fail += !!bad || changed < 100 || (!center && kind != 2);
        finish_glass_surface(s);
    }
    return fail;
}
/* Non-finite spacing must not turn the blend between two lenses into NaN.
   Large finite values saturate at the extent of the image. */
static void spacing_bounds(void) {
    enum { w = 90, h = 50 };
    uint32_t result[w * h], reference[w * h];
    double shapes[] = {8, 9, 30, 28, 8, 47, 9, 30, 28, 8};
    double spacings[] = {0, -1, INFINITY, -INFINITY, NAN, w / 2., DBL_MAX};
    for (int i = 0; i < 7; i++) {
        for (size_t k = 0; k < w * h; k++)
            result[k] = 0xff334455;
        cairo_surface_t *s =
            cairo_image_surface_create_for_data((unsigned char *)result, CAIRO_FORMAT_ARGB32, w, h, w * 4);
        screen_cr = cairo_create(s);
        isim_gfx_glass_shapes(2, shapes, NULL, NULL, spacings[i], 0);
        cairo_surface_flush(s);
        assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
        finish_glass_surface(s);
        if (i == 0 || i == 5) {
            assert(result[20 * w + 20] != 0xff334455);
            memcpy(reference, result, sizeof result);
        } else {
            assert(!memcmp(reference, result, sizeof result));
        }
    }
    screen_cr = NULL;
}

/* Draw one 150 x 160 pt pane over a flat backdrop, optionally redrawing only part of it. A backdrop of 0 is colourful. */
enum { PANE_W = 480, PANE_H = 600 };
static uint32_t ground(uint32_t color, int i) {
    int x = i % PANE_W, y = i / PANE_W;
    return color ? color : 0xff000000u | (uint32_t)(x * 255 / PANE_W) << 16 | (uint32_t)(y * 255 / PANE_H) << 8 | (x / 24 + y / 24) % 2 * 200u;
}
static uint32_t *pane(uint32_t color, const double *tint, int flags, const double *clip) {
    uint32_t *px = malloc(PANE_W * PANE_H * sizeof *px);
    assert(px);
    for (int i = 0; i < PANE_W * PANE_H; i++)
        px[i] = ground(color, i);
    cairo_surface_t *s =
        cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, PANE_W, PANE_H, PANE_W * 4);
    screen_cr = cairo_create(s);
    if (clip) {
        cairo_rectangle(cr, clip[0], clip[1], clip[2], clip[3]);
        cairo_clip(cr);
    }
    cairo_scale(cr, 3, 3);
    isim_gfx_glass(5, 20, 150, 160, 22, tint, flags);
    cairo_surface_flush(s);
    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
    finish_glass_surface(s);
    return px;
}
static int channel(const uint32_t *px, int x, int y, int shift) { return px[y * PANE_W + x] >> shift & 255; }

/* the line at (x, y), left of a pane, against the colour a little further out, which has the pane's shadow as well */
static void deepened(const uint32_t *px, int x, int y, int darker) {
    double luma = (.2126 * channel(px, x - 4, y, 16) + .7152 * channel(px, x - 4, y, 8) + .0722 * channel(px, x - 4, y, 0)) / 255;
    double keep = darker && luma > .42 ? exp(-2.4 * (luma - .42)) : 1;
    for (int shift = 0; shift < 24; shift += 8) {
        double c = channel(px, x - 4, y, shift) / 255.;
        assert(fabs(channel(px, x, y, shift) - 255 * c * keep * (.095 + .605 * c)) <= 4);
    }
}

/* Light catches edges that face up or down. A large pane's upright sides are lit by what surrounds them, a little over an even
   colour in light mode and not at all in dark mode; a tint's are a twentieth brighter in light mode, as on an iPhone. */
static void edge_light(void) {
    enum { left = 15, top = 60, midx = 240, midy = 300 };
    const double tint[] = {.1, .5, .8, 1};
    for (int flags = 0; flags < 4; flags++) {
        int dark = flags & 1, clear = flags & 2;
        uint32_t *px = pane(0xff5a6478, NULL, flags, NULL);
        int body = channel(px, midx, midy, 8), side = channel(px, left, midy, 8), up = channel(px, midx, top, 8);
        assert(up > body + 20);
        assert(clear ? abs(side - body) <= 2 : dark ? abs(side - body) <= 4 : side > body + 2 && side < body + 15);
        free(px);
        /* On an iPhone the line beside a pane is (.095 + .605 c) c for each channel c of the colour it is on: orange stays
           orange and black stays black, where a grey line would only dim them. In dark mode it is darker over a bright colour, but not beside clear or tinted glass. */
        static const uint32_t behind[] = { 0xffff6744, 0xff0092f5, 0xff2033b6, 0xfff2f2f7 };
        for (int i = 0; i < 4; i++) {
            px = pane(behind[i], NULL, flags, NULL);
            deepened(px, left - 1, midy, dark && !clear);
            free(px);
        }

        px = pane(0xff5a6478, tint, flags, NULL);
        assert(channel(px, midx, top, 8) > channel(px, midx, midy, 8) + 20);
        { int more = channel(px, left, midy, 8) - channel(px, midx, midy, 8); assert(flags ? abs(more) <= 2 : more > 5 && more < 18); }
        /* The line outside takes the tint's hue in light mode; in the dark it deepens what it is on. */
        int red = channel(px, left - 1, midy, 16), blue = channel(px, left - 1, midy, 0);
        if (dark) deepened(px, left - 1, midy, 0); else assert(blue > 0x78 && red < 0x5a / 3);
        free(px);
    }
}

/* Largest difference between two panes in any channel. */
static int peak(const uint32_t *a, const uint32_t *b) {
    int most = 0;
    for (int i = 0; i < PANE_W * PANE_H; i++)
        for (int shift = 0; shift < 32; shift += 8)
            most = MAX(most, abs((int)(a[i] >> shift & 255) - (int)(b[i] >> shift & 255)));
    return most;
}

/* Fading a tint in or out must not make the edges jump at either end, or on the way. */
static void tint_fade(void) {
    const uint32_t backdrops[] = {0xff5a6478, 0xffe0c040, 0xff101820};
    for (int k = 0; k < 3; k++)
        for (int flags = 0; flags < 4; flags++) {
            double tint[] = {.1, .5, .8, 1e-6};
            uint32_t *last = pane(backdrops[k], NULL, flags, NULL), *next = pane(backdrops[k], tint, flags, NULL);
            assert(peak(last, next) <= 1);
            free(next);
            for (int step = 1; step <= 16; step++) {
                tint[3] = step / 16.;
                next = pane(backdrops[k], tint, flags, NULL);
                assert(peak(last, next) <= 2 * 256 / 16);      /* highlights amplify the change of colour */
                free(last);
                last = next;
            }
            tint[3] = 1 - 1e-6;
            next = pane(backdrops[k], tint, flags, NULL);
            assert(peak(last, next) <= 1);
            free(last);
            free(next);
        }
}

/* Redrawing part of the edge must match the same pixels of a full redraw. */
static void partial_redraw(void) {
    const double tint[] = {.9, .3, .1, .7};
    const double clips[][4] = {{0, 200, 40, 90}, {200, 40, 90, 40}, {10, 50, 60, 60}, {440, 300, 40, 9}, {14, 100, 1, 300}};
    for (int colourful = 0; colourful < 2; colourful++) for (int flags = 0; flags < 4; flags++)
        for (int tinted = 0; tinted < 2; tinted++) {
            uint32_t under = colourful ? 0 : 0xff406080, *full = pane(under, tinted ? tint : NULL, flags, NULL);
            for (size_t k = 0; k < sizeof clips / sizeof *clips; k++) {
                const double *c = clips[k];
                uint32_t *part = pane(under, tinted ? tint : NULL, flags, c);
                for (int y = 0; y < PANE_H; y++)
                    for (int x = 0; x < PANE_W; x++) {
                        int in = x >= c[0] && x < c[0] + c[2] && y >= c[1] && y < c[1] + c[3];
                        assert(part[y * PANE_W + x] == (in ? full[y * PANE_W + x] : ground(under, y * PANE_W + x)));
                    }
                free(part);
            }
            free(full);
        }
}

/* A lens over a grey field with a strip of another colour 7 points below it, clear of the glass and its blur. */
static uint32_t *above_strip(uint32_t strip, int flags, int clipped) {
    enum { W = 300, H = 420 };
    uint32_t *px = malloc(W * H * sizeof *px);
    assert(px);
    for (int i = 0; i < W * H; i++)
        px[i] = i / W >= 200 ? strip : 0xff5a6478;
    cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, W, H, W * 4);
    screen_cr = cairo_create(s);
    if (clipped) {      /* the strip is outside what is redrawn */
        cairo_rectangle(cr, 0, 0, W, 200);
        cairo_clip(cr);
    }
    cairo_scale(cr, 3, 3);
    isim_gfx_glass(20, 10, 60, 50, 25, NULL, flags);
    finish_glass_surface(s);
    return px;
}
/* The light on the edge of regular glass takes its colour from what lies beyond the edge; the light on clear glass is
   white, and Reduce Transparency lets no colour through. */
static void edge_colour(void) {
    enum { W = 300, H = 420, x = 150, bottom = 178, middle = 105 };
    for (int flags = 0; flags < 4; flags++)
        for (int reduce = 0; reduce < 2; reduce++) {
            setenv("ISIM_REDUCE_TRANSPARENCY", reduce ? "1" : "0", 1);
            uint32_t *grey = above_strip(0xff5a6478, flags, 0), *red = above_strip(0xffe02020, flags, 0),
                     *part = above_strip(0xffe02020, flags, 1);
            uint32_t a = grey[bottom * W + x], b = red[bottom * W + x];
            int more = (int)(b >> 16 & 255) - (int)(a >> 16 & 255), less = (int)(a & 255) - (int)(b & 255);
            if (flags < 2 && !reduce)
                assert(more > 15 && less > 4);
            else
                assert(a == b);
            assert(grey[middle * W + x] == red[middle * W + x]);
            for (int i = 0; i < W * 200; i++)
                assert(part[i] == red[i]);
            free(grey);
            free(red);
            free(part);
        }
    unsetenv("ISIM_REDUCE_TRANSPARENCY");
}

/* A pane of `side` points in the middle of the surface or at its left, over grey, with another colour around it. */
static uint32_t *beside_colour(uint32_t around, double side, int at_left, int flags) {
    enum { SIZE = 900 };
    uint32_t *px = malloc(SIZE * SIZE * sizeof *px);
    assert(px);
    double at = at_left ? 0 : .5 * (300 - side);
    for (int i = 0; i < SIZE * SIZE; i++) {
        double x = (i % SIZE + .5) / 3 - at, y = (i / SIZE + .5) / 3 - .5 * (300 - side);
        px[i] = x > -3 && y > -3 && x < side + 3 && y < side + 3 ? 0xff808080 : around;
    }
    cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, SIZE, SIZE, SIZE * 4);
    screen_cr = cairo_create(s);
    cairo_scale(cr, 3, 3);
    isim_gfx_glass(at, .5 * (300 - side), side, side, 20, NULL, flags);
    finish_glass_surface(s);
    return px;
}
/* A large pane takes some colour from well outside it, less the further in, and none where the lens ends; clear and small
   ones do not. Beyond the screen's edge it sees what is inside, not nothing. */
static void outer_lens(void) {
    for (int flags = 0; flags < 4; flags++)
        for (int large = 0; large < 2; large++) {
            double side = large ? 160 : 70;
            uint32_t *grey = beside_colour(0xff808080, side, 0, flags), *red = beside_colour(0xffff0000, side, 0, flags),
                     *left = beside_colour(0xff808080, side, 1, flags);
            int more[3], row = 450 * 900, first = (int)lround(3 * .5 * (300 - side));
            for (int i = 0; i < 3; i++) {
                uint32_t a = grey[row + first + (i == 2 ? 170 : 24 + 15 * i)], b = red[row + first + (i == 2 ? 170 : 24 + 15 * i)];
                more[i] = (int)(b >> 16 & 255) - (int)(b >> 8 & 255) - (int)(a >> 16 & 255) + (int)(a >> 8 & 255);
            }
            if (large && flags < 2) assert(more[0] >= 6 && more[1] >= 2 && more[1] < more[0] && !more[2]);
            else assert(!more[1] && (large || !more[2]));
            /* the edge light is another matter: from 12 points in */
            for (int x = 36; x < 3 * side / 2; x++) assert(left[row + x] == grey[row + first + x]);
            free(grey); free(red); free(left);
        }
}

/* Only the outer lens reaches the bright surround. One step up from
   transparent black must not turn its reflection into a clipped band. */
static void outer_lens_alpha(void) {
    enum { W = 720, L = 50 * 3, PAD = 12 * 3, N = 16 * 3 };
    const uint32_t surrounds[] = { 0xffffffff, 0xffff0000 };
    uint32_t reference[N];
    for (int i = 0; i < 2; i++) for (unsigned alpha = 0; alpha <= 1; alpha++) {
        cairo_surface_t *s = begin_glass_image(W, W);
        uint32_t *px = glass_pixels(s);
        for (int y = 0; y < W; y++) for (int x = 0; x < W; x++)
            px[y * W + x] = x < L - PAD || x >= W - L + PAD || y < L - PAD || y >= W - L + PAD
                              ? surrounds[i] : alpha << 24;
        cairo_surface_mark_dirty(s);
        cairo_rectangle(cr, L, W / 2, N, 1); cairo_clip(cr);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(50, 50, 140, 140, 20, NULL, 1);
        const uint32_t *row = glass_pixels(s) + W / 2 * W + L;
        if (!alpha) {
            assert((row[12] >> 16 & 255) > (row[N - 1] >> 16 & 255) + 5);
            memcpy(reference, row, sizeof reference);
        } else for (int x = 0; x < N; x++) for (int c = 0; c < 32; c += 8)
            assert(abs((int)(row[x] >> c & 255) - (int)(reference[x] >> c & 255)) <= 1);
        finish_glass_surface(s);
    }
}

/* A neutral surround takes colour out of a refracted stripe even
   when the straight-through backdrop is neutral too. At the same
   brightness the outer lens must not alter the stripe's luma. */
static void crossing_lenses(void) {
    const struct glass_shape pane = { .beside = 1 };
    for (int dark = 0; dark < 2; dark++) {
        double level = dark ? .25 : .75;
        const double outside[] = { level, level, level, 1 };
        double stripe[] = { .25, .5, .75, 1 };
        double before = glass_luma(stripe);
        glass_beside(stripe, level, outside, &pane, dark);
        double retained = (stripe[2] - stripe[0]) / .5;
        assert(retained > (dark ? .80 : .60) && retained < (dark ? .90 : .75));
        assert(fabs(glass_luma(stripe) - before) < 1e-9);
        assert(stripe[3] == 1);

        /* At a smaller aperture the same change of brightness
           should carry less of the neutral surround's colour. */
        struct glass_shape narrow = { .beside = .85 };
        double full[] = { .25, .5, .75, 1 }, partial[] = { .25, .5, .75, 1 };
        glass_beside(full, level * .75, outside, &narrow, dark);
        narrow.dispersion = .08;
        glass_beside(partial, level * .75, outside, &narrow, dark);
        assert(glass_luma(full) > before && fabs(glass_luma(full) - glass_luma(partial)) < 1e-9);
        assert(partial[2] - partial[0] > full[2] - full[0]);
        assert(partial[2] - partial[0] < .5 && partial[3] == 1);
    }
}

/* Glass and materials over a gradient through colours beyond sRGB see more than the screen shows, but only where that
   gradient is what they are over. Here is one pixel under either, after different drawings that look the same. */
enum wide_case { PLAIN, WIDE, SMALL_ON_TOP, MANY_CARDS, PART_COVERED, SEE_THROUGH, STRIP, SOLID_SIDE, IN_GROUP,
                 OFFSCREEN, CLIPPED, NARROW, TRIANGLE, COVERED, SOLID, SOLID_PATH, SOLID_COPY, SOLID_MIDDLE, COVERED_BY_COLOUR, NEXT_FRAME, POPPED_GROUP, WIDE_CASES };
static void wide_fill(const double *rgb, double alpha, double w, double h) {
    const double geom[] = {0, 0, 110, 0}, locs[] = {0, 1};
    const double stops[] = {rgb[0], rgb[1], rgb[2], alpha, rgb[0], rgb[1], rgb[2], alpha};
    cairo_rectangle(cr, 0, 0, w, h);
    isim_path_gradient(0, 0, geom, 2, locs, stops, 1, 0, NULL);
    cairo_new_path(cr);
}
/* What lets a gradient beyond sRGB through mixes with its own colours, as a fill and as a group, drawn whole or in part. */
static void through_wide(void) {
    const double wide[] = {-.2, .7, 1.2}, ink[] = {1, .5, .2, .5};
    enum { AT = 60 * 330 + 60, OUT = 60 * 330 + 270 };
    uint32_t seen[4];
    for (int how = 0; how < 4; how++) {      /* a fill, a group, a group at half alpha, a clipped fill */
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 330, 330);
        cairo_t *screen = screen_cr = cairo_create(s);
        isim_frame_begin();
        cairo_identity_matrix(cr);
        cairo_scale(cr, 3, 3);
        wide_fill(wide, 1, 110, 110);
        double full[] = {ink[0], ink[1], ink[2], 1};
        if (how == 1 || how == 2) isim_gfx_push_group();
        if (how == 3) { cairo_rectangle(cr, 0, 0, 40, 110); cairo_clip(cr); }
        cairo_rectangle(cr, 10, 10, 60, 60);
        fill_exact(how == 2 ? full : ink, 0);
        if (how == 1 || how == 2) isim_gfx_pop_group(how == 2 ? .5 : 1);
        cairo_surface_flush(s);
        const uint32_t *px = (const uint32_t *)cairo_image_surface_get_data(s);
        seen[how] = px[AT];
        assert(px[OUT] == 0xff00b3ff);
        assert(cairo_status(screen) == CAIRO_STATUS_SUCCESS);
        finish_glass_surface(s);
        for (int c = 0; c < 3; c++) {
            double is = .5 * ink[c] + .5 * wide[c];
            assert(abs((int)(seen[how] >> (16 - 8 * c) & 255) - (int)lround(255 * clamp01(is))) <= 1);
        }
    }
}

/* A solid can replace a wide colour without changing a displayed byte.
   A later translucent fill must see the replacement only inside the clip. */
static void clipped_solid(void) {
    enum { W = 240, H = 160, LEFT = 80 * W + 64, GAP = 80 * W + 120, RIGHT = 80 * W + 176, CORNER = 18 * W + 18 };
    for (int split = 0; split <= 2; split++) {
        cairo_surface_t *s = begin_glass_image(W, H);
        cairo_surface_set_device_offset(s, 7, -13);
        cairo_translate(cr, -7, 13);
        cairo_scale(cr, 2, 2);
        wide_fill((double[]){ -.2, .6, 1.2 }, 1, 120, 80);
        cairo_save(cr);
        if (split == 2) {
            isim_gfx_fill_rounded(8, 8, 48, 64, 24, (double[]){ 0, .6, 1, 1 });
        } else {
            isim_path_rect(8, 8, 48, 64, split ? 0 : 24);
            if (split) cairo_rectangle(cr, 64, 8, 48, 64);
            cairo_clip(cr);
            isim_gfx_fill_rounded(0, 0, 120, 80, 0, (double[]){ 0, .6, 1, 1 });
        }
        cairo_restore(cr);
        const uint32_t *px = glass_pixels(s);
        assert(px[LEFT] == px[GAP] && px[GAP] == px[RIGHT]);
        isim_gfx_fill_rounded(0, 0, 120, 80, 0, (double[]){ 1, 1, 1, .5 });
        px = glass_pixels(s);
        assert(px[LEFT] == 0xff80ccff && px[GAP] == 0xff66ccff);
        assert(px[RIGHT] == px[split == 1 ? LEFT : GAP] && px[CORNER] == px[split == 1 ? LEFT : GAP]);
        assert(!cairo_status(cr));
        finish_glass_surface(s);
    }
}

/* White over a ramp with zero displayed red makes the red byte a
   coverage mask. Only fully painted pixels lose the ramp's history. */
static void fractional_solid(void) {
    enum { W = 64, H = 48 };
    const double inset[] = { .25, .5, .75, 1. / 256 };
    for (int aliased = 0; aliased <= 1; aliased++) for (unsigned i = 0; i < G_N_ELEMENTS(inset); i++) {
        cairo_surface_t *s = begin_glass_image(W, H);
        wide_fill((double[]){ -.2, .6, 1.2 }, 1, W, H);
        if (aliased) cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
        double d = inset[i];
        isim_path_rect(8 + d, 8 + d, 40 - 2 * d, 32 - 2 * d, 0);
        isim_path_fill((double[]){ 1, 1, 1, 1 });
        const struct wide_list *list = cairo_surface_get_user_data(s, &wide_key);
        const uint32_t *px = glass_pixels(s);
        assert(list && !cairo_status(cr));
        assert((px[0] >> 16 & 255) == 0 && px[24 * W + 24] == 0xffffffff);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
            assert(gradient_wide_visible(list, x, y) == ((px[y * W + x] >> 16 & 255) != 255));
        finish_glass_surface(s);
    }
}

/* Cropping a group must preserve the unclamped gradient behind the pane,
   whether painted in the group itself or sampled from its parent. */
static uint32_t group_gradient(int crop, int parent, int turn, int wide) {
    cairo_surface_t *s = begin_glass_image(384, 320);
    isim_frame_begin();
    if (parent) wide_fill((double[]){1.09, -.15, .12}, 1, 384, 320);
    if (crop) { cairo_rectangle(cr, 16, 16, 352, 288); cairo_clip(cr); }
    isim_gfx_push_group();
    cairo_surface_t *g = cairo_get_group_target(cr);
    if (!parent) wide_fill((double[]){1.09, -.15, .12}, 1, 384, 320);
    if (!wide) isim_host_forget_gradients(parent ? s : g);
    cairo_rectangle(cr, 148, 128, 88, 64); cairo_clip(cr);
    cairo_translate(cr, 192, 160);
    if (turn) cairo_rotate(cr, M_PI / 2);
    isim_gfx_glass(-60, -48, 120, 96, 20, NULL, 0);
    double dx, dy;
    cairo_surface_get_device_offset(g, &dx, &dy);
    uint32_t px = glass_pixels(g)[(160 + (int)dy) * (cairo_image_surface_get_stride(g) / 4) + 192 + (int)dx];
    isim_gfx_pop_group(1);
    finish_glass_surface(s);
    return px;
}
static void cropped_gradient(void) {
    for (int parent = 0; parent < 2; parent++) for (int turn = 0; turn < 2; turn++) {
        uint32_t full = group_gradient(0, parent, turn, 1);
        assert(group_gradient(1, parent, turn, 0) != full);
        assert(group_gradient(1, parent, turn, 1) == full);
    }
}

static uint32_t wide_pixel(enum wide_case kind, int flags) {
    enum { SIZE = 330, AT = 165 * SIZE + 165 };
    const double wide[] = {-.2, .7, .9}, plain[] = {0, .7, .9}, tone[] = {.3, .6, .1, 0, 0};
    const double geom[] = {0, 0, 110, 0}, locs[] = {0, 1}, stops[] = {-.2, .7, .9, 1, -.2, .7, .9, 1};
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, SIZE, SIZE);
    cairo_t *screen = cairo_create(s);
    screen_cr = screen;
    isim_frame_begin();
    cairo_identity_matrix(cr);
    cairo_scale(cr, 3, 3);
    if (kind == IN_GROUP)
        cairo_push_group(cr);
    int under = (kind >= WIDE && kind <= IN_GROUP) || (kind >= COVERED && kind <= COVERED_BY_COLOUR) || kind == NEXT_FRAME;
    wide_fill(under ? wide : plain, 1, 110, 110);
    cairo_save(cr);
    switch (kind) {
    case MANY_CARDS:
        for (int i = 0; i < 5; i++) {
            cairo_save(cr);
            cairo_translate(cr, i * 20, 0);
            wide_fill(plain, 1, 12, 10);
            cairo_restore(cr);
        }
        break;
    case SMALL_ON_TOP: wide_fill(wide, 1, 12, 12); break;
    case PART_COVERED: wide_fill(plain, 1, 12, 110); break;
    case SEE_THROUGH: wide_fill(plain, 0, 110, 110); break;
    case OFFSCREEN: {
        cairo_surface_t *other = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, SIZE, SIZE);
        screen_cr = cairo_create(other);
        cairo_scale(cr, 3, 3);
        wide_fill(wide, 1, 110, 110);
        cairo_destroy(cr);
        cairo_surface_destroy(other);
        screen_cr = screen;
        break;
    }
    case CLIPPED:
        cairo_rectangle(cr, 0, 0, 12, 12);
        cairo_clip(cr);
        wide_fill(wide, 1, 110, 110);
        break;
    case NARROW: wide_fill(wide, 1, 10, 110); break;
    case TRIANGLE:
        cairo_move_to(cr, 0, 0);
        cairo_line_to(cr, 110, 0);
        cairo_line_to(cr, 0, 40);
        cairo_line_to(cr, 0, 110);
        isim_path_gradient(0, 0, geom, 2, locs, stops, 1, 0, NULL);
        cairo_new_path(cr);
        break;
    case STRIP: {      /* the clip spans the whole surface, the gradient does not */
        const double strip[] = {0, 0, 10, 0}, colours[] = {0, .7, .9, 1, 0, .7, .9, 1};
        isim_path_gradient(2, 0, strip, 2, locs, colours, 0, 0, NULL);
        break;
    }
    case SOLID_COPY: {
        const double rgb[] = {0, .7, .9, 1};
        cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
        isim_gfx_fill_rounded(0, 0, 110, 110, 0, rgb);
        break;
    }
    case SOLID: case SOLID_SIDE: case SOLID_PATH: case SOLID_MIDDLE: {
        const double rgb[] = {0, .7, .9, 1};      /* exactly the RGB that was already on screen */
        if (kind == SOLID_PATH) {
            cairo_rectangle(cr, 0, 0, 110, 110);
            isim_path_fill(rgb);
            cairo_new_path(cr);
        } else if (kind == SOLID_MIDDLE) isim_gfx_fill_rounded(4, 0, 102, 110, 0, rgb);
        else isim_gfx_fill_rounded(0, 0, kind == SOLID ? 110 : 10, 110, 0, rgb);
        break;
    }
    case COVERED: wide_fill(plain, 1, 110, 110); break;
    case COVERED_BY_COLOUR:      /* a solid colour a little different from the gradient's */
        cairo_set_source_rgb(cr, 0, .75, .9);
        cairo_paint(cr);
        break;
    case NEXT_FRAME:
        isim_frame_begin();
        cairo_identity_matrix(cr);
        cairo_scale(cr, 3, 3);
        wide_fill(plain, 1, 110, 110);
        break;
    case POPPED_GROUP:
        cairo_push_group(cr);
        wide_fill(wide, 1, 12, 12);
        cairo_pop_group_to_source(cr);
        cairo_paint(cr);
        break;
    default: break;
    }
    cairo_restore(cr);
    if (flags < 0)
        isim_gfx_backdrop_tone(10, 10, 90, 90, 20, 6, tone);
    else
        isim_gfx_glass(10, 10, 90, 90, 20, NULL, flags);
    if (kind == IN_GROUP) {
        cairo_pop_group_to_source(cr);
        cairo_paint(cr);
    }
    cairo_surface_flush(s);
    uint32_t px = ((uint32_t *)cairo_image_surface_get_data(s))[AT];
    assert(!cairo_status(cr));
    finish_glass_surface(s);
    return px;
}
static void wide_backdrop(void) {
    for (int flags = -1; flags < 4; flags++) {
        uint32_t plain = wide_pixel(PLAIN, flags), wide = wide_pixel(WIDE, flags);
        int red = (int)(plain >> 16 & 255) - (int)(wide >> 16 & 255), green = (int)(wide >> 8 & 255) - (int)(plain >> 8 & 255);
        assert(plain != wide && red >= 0 && (flags >= 0 && flags & 1 ? 1 : red > 15));
        if (flags >= 0)
            assert(green > 0);      /* a darker and more colourful backdrop */
        for (int kind = SMALL_ON_TOP; kind < WIDE_CASES; kind++) {
            if (kind == COVERED_BY_COLOUR)
                continue;
            /* A material holds wide colours with less precision, by up to a level. */
            uint32_t px = wide_pixel(kind, flags), want = kind <= IN_GROUP ? wide : plain;
            int most = 0;
            for (int shift = 0; shift < 32; shift += 8)
                most = MAX(most, abs((int)(px >> shift & 255) - (int)(want >> shift & 255)));
            if (most > (flags < 0))
                fprintf(stderr, "wide case %d, flags %d: %08x instead of %08x\n", kind, flags, px, want);
            assert(most <= (flags < 0));
        }
        /* no red comes off a different colour painted over it */
        assert((wide_pixel(COVERED_BY_COLOUR, flags) >> 16 & 255) + 6 >= (plain >> 16 & 255));
    }
}

/* A material's blur averages only what is behind it, also where its kernel reaches several widths past either end. */
static void material_edges(void) {
    enum { MOST = 13, LINES = 3 };
    const double sigmas[] = { .3, 1, 2.5, 6, 40, 500 };
    srand(5);
    for (int trial = 0; trial < 4 * MOST; trial++) {
        int n = 1 + trial % MOST;
        float last = (float)(1 + trial / MOST) / 4;
        for (int down = 0; down < 2; down++)
            for (size_t s = 0; s < sizeof sigmas / sizeof *sigmas; s++) {
                /* An unused point around every line, to notice a read or write past its ends. */
                float px[(MOST + 2) * (LINES + 2) * 4], was[sizeof px / sizeof *px];
                size_t across = down ? 4 * (LINES + 2) : 4, along = down ? 4 : 4 * (MOST + 2), first = across + along;
                for (size_t i = 0; i < sizeof px / sizeof *px; i++) px[i] = 1e6f;
                for (int j = 0; j < LINES; j++)
                    for (int i = 0; i < n; i++)
                        for (int c = 0; c < 4; c++)
                            px[first + (size_t)j * along + (size_t)i * across + (size_t)c] = c == 3 ? 1 : (float)(rand() % 256) / 255;
                memcpy(was, px, sizeof px);
                assert(gaussian_pass(px + first, n, LINES, across, along, sigmas[s], last));
                for (int j = 0; j < LINES; j++)
                    for (int i = 0; i < n; i++)
                        for (int c = 0; c < 4; c++) {
                            size_t at = first + (size_t)j * along + (size_t)i * across + (size_t)c;
                            double sum = 0, total = 0;
                            for (int k = 0; k < n; k++) {
                                double w = abs(k - i) > ceil(3.5 * sigmas[s]) ? 0 : exp(-.5 * pow((k - i) / sigmas[s], 2));
                                if (k == n - 1) w *= last;
                                sum += w * was[first + (size_t)j * along + (size_t)k * across + (size_t)c]; total += w;
                            }
                            assert(fabs(px[at] - sum / total) < 1e-5);
                            px[at] = was[at];
                        }
                assert(!memcmp(px, was, sizeof px));
            }
    }
}

/* An almost uniform blur of a small patch counts each pixel once. The last row and column
   must not get extra weight when the patch ends in the middle of a downsampled block. */
static void material_partial_blocks(void) {
    enum { N = 128 };
    const double same[] = { 0, 1, 0, 0, 0 };
    const int sizes[][2] = { { 1, 1 }, { 9, 7 }, { 13, 11 }, { 15, 17 } };
    uint32_t pixels[N][N];
    cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)pixels, CAIRO_FORMAT_ARGB32, N, N, N * 4);
    screen_cr = cairo_create(s);
    for (size_t k = 0; k < sizeof sizes / sizeof *sizes; k++) {
        int w = sizes[k][0], h = sizes[k][1];
        cairo_surface_flush(s);
        memset(pixels, 255, sizeof pixels);
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
            pixels[y][x] = 0xff000000u | (x == w - 1 ? 0xff0000 : 0) | (y == h - 1 ? 0xff00 : 0) | (x == w - 1 && y == h - 1 ? 0xff : 0);
        cairo_surface_mark_dirty(s);
        assert(isim_gfx_backdrop_tone(0, 0, w, h, 0, N, same));
        cairo_surface_flush(s);
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            uint32_t p = pixels[y][x];
            assert((p >> 24) == 255);
            assert(fabs((p >> 16 & 255) - 255. / w) <= 1);
            assert(fabs((p >> 8 & 255) - 255. / h) <= 1);
            assert(fabs((p & 255) - 255. / (w * h)) <= 1);
        }
        assert(pixels[h][w] == 0xffffffff);
    }
    finish_glass_surface(s);
}

/* Squaring the luma distinguishes the order of operations. Single-pixel stripes average to
   half grey before toning (a quarter afterwards). Wider stripes are toned before the wide blur. */
static void material_tone_order(void) {
    enum { N = 64 };
    const double square[] = { 0, 0, 0, 1, 0 };
    uint32_t pixels[N][N];
    cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)pixels, CAIRO_FORMAT_ARGB32, N, N, N * 4);
    screen_cr = cairo_create(s);
    for (int stripe = 1; stripe <= 4; stripe *= 4) {
        cairo_surface_flush(s);
        for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) pixels[y][x] = x / stripe % 2 ? 0xffffffff : 0xff000000;
        cairo_surface_mark_dirty(s);
        assert(isim_gfx_backdrop_tone(0, 0, N, N, 0, 48, square));
        cairo_surface_flush(s);
        for (int y = 0; y < N; y++) for (int x = 0; x < N; x++)
            assert(fabs((pixels[y][x] & 255) - (stripe == 1 ? 63.75 : 127.5)) <= 1);
    }
    finish_glass_surface(s);
}

/* The same through the whole material: a strip 6 pixels wide under a very wide blur, between two bright halves. */
static void narrow_material(void) {
    const double tone[5] = { 0, 1, 0, 0, 0 };
    for (int sigma = 1; sigma <= 64; sigma *= 4) {
        cairo_surface_t *s = begin_glass_image(60, 40);
        cairo_set_source_rgb(cr, 1, 1, 1); cairo_paint(cr);
        cairo_set_source_rgb(cr, .2, .4, .6); cairo_rectangle(cr, 27, 5, 6, 30); cairo_fill(cr);
        isim_gfx_backdrop_tone(27, 5, 6, 30, 0, sigma, tone);
        cairo_surface_flush(s);
        const uint32_t *px = (const uint32_t *)cairo_image_surface_get_data(s);
        for (int y = 0; y < 40; y++)
            for (int x = 0; x < 60; x++)
                assert(px[y * 60 + x] == (x >= 27 && x < 33 && y >= 5 && y < 35 ? 0xff336699 : 0xffffffff));
        finish_glass_surface(s);
    }
}

/* A small lens takes colour at its side, without clipping an
   out-of-gamut channel shared by the two samples. Its upper edge
   takes its light later, after the tone curve. */
static void glass_side_light(void) {
    const double orange[] = { 0, .4, .9 };
    for (int dark = 0; dark <= 1; dark++) {
        double first[4] = { -.14, .6, .2, 1 }, dim[4], brightest = 0;
        for (int i = 0; i <= 4; i++) {
            struct glass_shape s = { .centred = .25 * i };
            memcpy(dim, first, sizeof first);
            glass_side(dim, orange, &s, .25, 0, 1, dark);
            double half[4];
            for (int c = 0; c < 4; c++) half[c] = .5 * first[c];
            glass_side(half, orange, &s, .25, 0, 1, dark);
            for (int c = 0; c < 4; c++) assert(fabs(2 * half[c] - dim[c]) < 1e-9);
            assert(dim[0] == first[0] && dim[3] == 1);
            if (i == 0) assert(dim[1] < .6 && dim[2] > .4);
            else assert(dim[2] < brightest);
            brightest = dim[2];
        }
        assert(!memcmp(dim, first, sizeof first));
        struct glass_shape s = { 0 };
        glass_side(dim, orange, &s, .25, 1, 1, dark);
        glass_side(dim, orange, &s, 1.2, 0, 1, dark);
        glass_side(dim, orange, &s, .25, 0, 0, dark);
        s.tinted = 1;
        glass_side(dim, orange, &s, .25, 0, 1, dark);
        assert(!memcmp(dim, first, sizeof first));
    }
}

/* The glint grows towards the level edge without a step at
   either axis. A transparent surface carries the same glint in
   premultiplied form. */
static void glass_glint_angle(void) {
    const double sky[] = { .3, .45, .5 };
    const struct glass_style style = { 0 };
    for (int dark = 0; dark <= 1; dark++) {
        struct glass_shape s = { 0 };
        glass_tones(&s, 56, dark);
        double previous = 0, middle = 0;
        for (int i = 0; i <= 64; i++) {
            double v = i / 64., full[] = { .5, .4, .3, 1 }, half[] = { .25, .2, .15, .5 };
            glass_bevel(full, .4, v, 0, dark, &s, &style, sky, .4, 0, 1, 3, 0, 0);
            glass_bevel(half, .4, v, 0, dark, &s, &style, sky, .4, 0, 1, 3, 0, 0);
            for (int c = 0; c < 4; c++) assert(fabs(full[c] - 2 * half[c]) < 1e-9);
            double gain = glass_luma(full) - glass_luma((double[]){ .5, .4, .3 });
            if (!i) assert(fabs(gain) < .001);
            else assert(gain >= previous - 1e-6 && gain - previous < .04);
            if (i == 32) middle = gain;
            previous = gain;
        }
        assert(previous > .06 && middle > .1 * previous && middle < .4 * previous);

        /* A matching half tint raises material alpha from .7 to .85.
           The reflection per unit of mixed alpha must stay the same. */
        const double tint[] = { .3, .4, .5, .5 }, base[] = { .5, .4, .3, 1 }, thin[] = { .35, .28, .21, .7 };
        s = (struct glass_shape){ .large = 1, .sides = 1, .tint = tint, .tinted = .5 };
        glass_tones(&s, 150, dark);
        double full[] = { .5, .4, .3, 1 }, mixed[] = { .425, .34, .255, .85 };
        glass_bevel_base(full, .4, 1, 0, dark, &s, &style, sky, 0, 0, 1, 3, 0, 1, base);
        glass_bevel_base(mixed, .4, 1, 0, dark, &s, &style, sky, 0, 0, 1, 3, 0, 1, thin);
        for (int c = 0; c < 4; c++) assert(fabs(.85 * full[c] - mixed[c]) < 1e-9);
    }
}

/* A bright source adds less light to a wide dark pane as the
   source approaches white. The inner part of the reflection lets
   more of the body's own colour through at the same intensity. */
static void glass_rim_return(void) {
    double gain[3];
    for (int i = 0; i <= 2; i++) {
        double level = .5 * i, sky[] = { level, level, level }, g[] = { .3, .3, .3, 1 };
        glass_rim(g, sky, .5, 0, 0, 1, 1, 1, .5);
        assert(fabs(g[0] - g[1]) < 1e-9 && fabs(g[1] - g[2]) < 1e-9);
        gain[i] = g[0] - .3;
    }
    assert(gain[0] > 0 && gain[1] > gain[0] && gain[2] > gain[1]);
    assert(gain[2] - gain[1] < gain[1] - gain[0]);
    for (int dark = 0; dark <= 1; dark++) {
        double sky[] = { .6, .6, .6 }, outer[] = { .55, .35, .15, 1 }, inner[4];
        memcpy(inner, outer, sizeof outer);
        glass_rim(outer, sky, .5, 0, 0, dark, 1, 1, .8);
        glass_rim(inner, sky, .5, 0, 0, dark, 1, 1, .2);
        assert(inner[0] - inner[2] > outer[0] - outer[2] + .01);
        assert(inner[3] == 1 && outer[3] == 1);
    }
}

/* A padded surface with a red/blue seam through the first column
   of taps and a green seam through the second row. Each tap on a
   seam gets equal amounts from either side, at any integral scale. */
static void glass_light_grid(void) {
    enum { STRIDE = 29 };
    uint32_t src[STRIDE * 24] = { 0 };
    for (int sc = 1; sc <= 3; sc++) {
        int size = 8 * sc;
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
                src[y * STRIDE + x] = (x < sc ? 0xff0000ff : 0xffff0000) | (y < 3 * sc ? 0xff00 : 0);
        struct glass_around grid = glass_around_grid(src, STRIDE, size, size, 0, 0, 0, 0, size, size, sc);
        assert(grid.at && grid.w == 1 && grid.h == 1);
        assert(grid.at[0][0] == .125 && grid.at[0][1] == .375 && grid.at[0][2] == .875);
        free(grid.at);
    }
    /* A fractional origin can put every tap outside a one-pixel
       clip. Clamp both rows and columns to that one real pixel. */
    const uint32_t pixel = 0xffff00ff;
    struct glass_around tiny = glass_around_grid(&pixel, 1, 1, 1, -.25, .125, 0, 0, 1, 1, 1.5);
    assert(tiny.at && tiny.w > 0 && tiny.h > 0);
    for (int i = 0; i < tiny.w * tiny.h; i++)
        assert(tiny.at[i][0] == 1 && tiny.at[i][1] == 0 && tiny.at[i][2] == 1);
    free(tiny.at);
}

/* A broad lens samples beyond the edge and outward from the
   centre. A blue band with red beyond its ends reflects red on
   both sides, even while the edge itself is under the band. */
static void glass_reflected_light(void) {
    enum { W = 960, H = 720, T = 180, CX = W / 2 };
    for (int width = 201; width <= 204; width += 3) for (int dark = 0; dark < 2; dark++) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                px[y * W + x] = y < T - 30 ? (fabs(x + .5 - CX) < width ? 0xff0000ff : 0xffff0000) : 0xff101010;
        cairo_surface_mark_dirty(s);
        screen_cr = cairo_create(s);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(50, T / 3., 220, 120, 16, NULL, dark);
        cairo_surface_flush(s);
        uint32_t middle = px[T * W + CX], l = px[T * W + CX - 194], r = px[T * W + CX + 193];
        int centre = (int)(middle & 255) - (int)(middle >> 16 & 255);
        int left = (int)(l >> 16 & 255) - (int)(l & 255), right = (int)(r >> 16 & 255) - (int)(r & 255);
        printf("Regular glass, %s: centre blue %+d, sides red %+d and %+d\n", dark ? "dark" : "light", centre, left, right);
        fflush(stdout);
        assert(centre > 20 && left > 6 && right > 6 && abs(left - right) <= 2);
        finish_glass_surface(s);
    }
}

/* The light on the edge is added to a colour below 0 before that is cut off, so it shows less than on black. */
static void light_below_zero(void) {
    struct glass_shape s = { .large = 1 };
    const struct glass_style style = { 0 };
    const double around[3] = { .5, .5, .5 };
    glass_tones(&s, 150, 1);
    double g[4] = { 1, .6, 0, 1 }, cut[4];                                    /* a blue; dark glass makes its red negative */
    glass_tone(g, 1, 0, &s, 0, 1, 0, 1, 0, 1, 0, 0, 0, NULL);
    double below = -g[2];
    assert(below > .02 && !(glass_pack(g) >> 16 & 255));
    memcpy(cut, g, sizeof cut); cut[2] = 0;
    glass_bevel(g, 0, 1, 0, 1, &s, &style, around, 0, 0, 1, 1, 0, 0); glass_bevel(cut, 0, 1, 0, 1, &s, &style, around, 0, 0, 1, 1, 0, 0);
    assert(cut[2] > .1 && fabs(cut[2] - g[2] - below) < .03);
}

/* Regular glass over middle grey. In a tint containing some white, the
   weak channels deepen most in light mode and pick up more of the light
   in dark mode. Check two different dominant channels and a neutral. */
static uint32_t body_over_grey(const double *tint, double grey, int dark) {
    enum { W = 160, MID = (W + 1) * (W / 2) };
    cairo_surface_t *s = begin_glass_image(W, W);
    cairo_set_source_rgb(cr, grey, grey, grey); cairo_paint(cr);
    isim_gfx_glass(6, 6, W - 12, W - 12, 8, tint, 4 | dark);
    cairo_surface_flush(s);
    uint32_t p = ((const uint32_t *)cairo_image_surface_get_data(s))[MID];
    glass_ground_clear();
    finish_glass_surface(s);
    return p;
}
static void p3_codes(double p[3], const double rgb[3]);
static void display_codes(double p[3], const double rgb[3]);
static void regular_tint_colour(void) {
    /* The colour each tint has at the far end of its line, worked out by hand. */
    const struct { double tint[4], light[3], dark[3]; } known[] = {
        { { .34, .30, .94, 1 }, { .04307, 0, .74793 }, { .4594, .4276, .9364 } },
        { { .30, .94, .34, 1 }, { 0, .74793, .04307 }, { .4276, .9364, .4594 } },
        { { .5, .5, .5, 1 }, { .3, .3, .3 }, { .55, .55, .55 } },
    };
    for (int i = 0; i < 3; i++) for (int dark = 0; dark <= 1; dark++) for (int step = 0; step < 10; step++) {
        double grey = step ? .1 * step : .45, rest = dark ? .15 : 1, other = dark ? .75 : .15, rgb[3], want[3], is[3], codes[3];
        const double *t = known[i].tint, *far = dark ? known[i].dark : known[i].light;
        uint32_t plain = body_over_grey(NULL, grey, dark), p = body_over_grey(t, grey, dark);
        double seen = (plain >> 8 & 255) / 255.;
        for (int c = 0; c < 3; c++) {
            rgb[c] = (p >> (16 - 8 * c) & 255) / 255.;
            want[c] = t[c] + (far[c] - t[c]) * (seen - rest) / (other - rest);
        }
        p3_codes(is, rgb); display_codes(codes, want);
        /* The glass under it is known to half a level, and the picture is rounded to sRGB. */
        for (int c = 0; c < 3; c++) assert(fabs(is[c] - codes[c]) < 1);
        if (i == 2) assert(rgb[0] == rgb[1] && rgb[1] == rgb[2]);
        else if (dark) {
            int weak = 1 - i, strong = 2 - i;
            double low = 255 * (rgb[weak] - t[weak]), high = 255 * (rgb[strong] - t[strong]);
            assert(low > 0 && fabs(high) < 3);
            /* On dark glass, measured display transitions put the
               weak component below the old estimate. For the simulated
               .45 backdrop the untinted response is 110/255. The two
               endpoint colours predict a lift of 15.26 codes here.
               Check both nearest bytes and the larger lift over white. */
            if (!step) {
                assert(lround(255 * seen) == 110);
                assert(lround(255 * rgb[weak]) == lround(255 * want[weak]));
            }
            if (step >= 6) assert(low > 16);
        } else if (!step)
            assert(rgb[2 - i] < t[2 - i] && rgb[1 - i] - t[1 - i] < 1.5 * (rgb[2 - i] - t[2 - i]));
    }
}

/* A tint is itself at one end of the glass's luma, and at the other its HSL lightness and saturation are scaled and cut off
   at black: 1.1 and .95 at .75 in dark mode, .6 and 1.2 at .15 in light mode and on clear glass. Worked out by hand. */
static void tint_line(void) {
    const struct { double tint[4], light[3], dark[3]; } known[] = {
        { { .8, .4, .2, 1 }, { .516, .228, .084 }, { .8065, .4645, .2935 } },
        { { 1, .3, .2, 1 }, { .792, .036, 0 }, { .983, .41775, .337 } },              /* its weakest channel is cut off in light mode */
        { { .5, .5, .5, 1 }, { .3, .3, .3 }, { .55, .55, .55 } },                     /* a grey stays grey */
    };
    for (size_t i = 0; i < sizeof known / sizeof *known; i++) for (int kind = 0; kind < 4; kind++) for (int turn = 0; turn < 3; turn++) {
        int dark = kind & 1, clear = kind >> 1, lighter = dark && !clear;
        const double *t = known[i].tint, *far = lighter ? known[i].dark : known[i].light;
        double tint[4] = { t[turn], t[(turn + 1) % 3], t[(turn + 2) % 3], 1 }, tone[3], wide_tone[3], half[3];
        double rest = lighter ? .15 : 1, other = lighter ? .75 : .15;
        struct glass_shape s = { .tint = tint, .tinted = 1 }, wide = s;
        wide.large = 1;
        glass_tint_partner(&s, dark, clear); glass_tint_partner(&wide, dark, clear);
        glass_tint(tone, &s, rest);
        for (int c = 0; c < 3; c++) assert(fabs(tone[c] - tint[c]) < 1e-12);
        glass_tint(tone, &s, other); glass_tint(half, &s, .5 * (rest + other)); glass_tint(wide_tone, &wide, .5 * (rest + other));
        for (int c = 0; c < 3; c++) {
            assert(fabs(tone[c] - far[(turn + c) % 3]) < 1e-9);
            assert(fabs(half[c] - .5 * (tone[c] + tint[c])) < 1e-9);          /* a straight line between the two */
            assert(half[c] == wide_tone[c]);                                /* the same one at any size */
        }
    }
    /* Any colour, any light: finite, on the screen unless the tint itself is not, and brighter glass never lowers its lightness. */
    const double levels[] = { -.05, 0, .003, .33, .5, .77, 1, 1.05 };
    for (int i = 0; i < 512; i++) for (int kind = 0; kind < 4; kind++) {
        const double tint[4] = { levels[i & 7], levels[i >> 3 & 7], levels[i >> 6], 1 };
        struct glass_shape s = { .tint = tint, .tinted = 1 };
        glass_tint_partner(&s, kind & 1, kind >> 1);
        double last = -1;
        for (int j = 0; j <= 24; j++) {
            double tone[3], light;
            glass_tint(tone, &s, j / 20.);
            for (int c = 0; c < 3; c++) assert(isfinite(tone[c]) && tone[c] >= fmin(0, tint[c]) && tone[c] <= fmax(1, tint[c]));
            light = fmax(tone[0], fmax(tone[1], tone[2])) + fmin(tone[0], fmin(tone[1], tone[2]));
            assert(light >= last - 1e-9); last = light;
        }
    }
    /* No jump between neighbouring colours, also where the strongest channel changes. */
    double last[2][3];
    for (int i = 0; i <= 6000; i++) for (int dark = 0; dark < 2; dark++) {
        double a = i / 1000., tint[4] = { .3 + .6 * clamp01(fabs(fmod(a, 6) - 3) - 1), .3 + .6 * clamp01(2 - fabs(a - 2)), .3 + .6 * clamp01(2 - fabs(a - 4)), 1 }, tone[3];
        struct glass_shape s = { .tint = tint, .tinted = 1 };
        glass_tint_partner(&s, dark, 0); glass_tint(tone, &s, .5);
        for (int c = 0; c < 3; c++) { if (i) assert(fabs(tone[c] - last[dark][c]) < 1.2e-3); last[dark][c] = tone[c]; }
    }
}

/* The luma a tint follows is that of the same glass without one, in its own shade and with each channel cut off where that glass is. */
static void tint_follows_glass(void) {
    const double seen[][4] = { { .5, .5, .5, 1 }, { .2, .5, .7, 1 }, { .75, .35, .3, 1 }, { .3, .62, .35, 1 } }, tint[] = { .45, .6, .3, 1 };
    for (size_t i = 0; i < sizeof seen / sizeof *seen; i++) for (int dark = 0; dark < 2; dark++) for (int shaded = 0; shaded < 2; shaded++) {
        struct glass_shape plain = { .large = 1 }, s = { .tint = tint, .tinted = 1, .large = 1 };
        double g[4], h[4], tone[3], shade = shaded ? .95 : 1;
        glass_tones(&plain, 150, dark); glass_tones(&s, 150, dark); glass_tint_partner(&s, dark, 0);
        memcpy(g, seen[i], sizeof g); memcpy(h, g, sizeof h);
        glass_tone(g, dark, 0, &plain, 0, shade, 0, 1, 0, 1, 0, 0, 0, NULL);
        glass_tone(h, dark, 0, &s, 0, shade, 0, 1, 0, 1, 0, 0, 0, NULL);
        glass_tint(tone, &s, glass_luma(g));
        for (int c = 0; c < 3; c++) assert(fabs(h[2 - c] - tone[c]) < .5 / 255);
    }
    /* Past its ceiling a channel counts no further: a brighter red behind the glass leaves the tint alone. */
    assert(fabs(glass_lit(RegularWhite, .4, .6, 1.2) - glass_lit(RegularWhite, .4, .6, RegularWhite)) < 1e-12);
    assert(glass_lit(DarkMost, .4, .6, 1.1) > glass_lit(RegularWhite, .4, .6, 1.1));
    const double over[4] = { .1, .2, 1, 1 }, more[4] = { .1, .2, 1.4, 1 };
    double a = glass_clear_lit(over), b = glass_clear_lit(more), step = .4 * .2126;
    assert(b < a + .956 * step);
}

/* The diffuse pass should retain a smooth ramp even where a P3 step in
   a strong component could introduce several levels in a dark component.
   Extended colours still need their original values for the bevel. */
static void diffuse_tint(void) {
    pthread_once(&p3_once, p3_tables);
    double extended[] = { -.01, .48, 1.02 }, previous[3];
    glass_tint_surface(extended, 1);
    assert(extended[0] == -.01 && extended[1] == .48 && extended[2] == 1.02);
    for (int i = 0; i <= 4096; i++) {
        double v = i / 4096., q[] = { .02, v, .6 };
        glass_tint_surface(q, 1);
        assert(fabs(q[1] - v) < 1. / 255 && fabs(q[2] - .6) < 1. / 255);
        for (int c = 0; c < 3; c++) {
            if (i) assert(fabs(q[c] - previous[c]) < 2. / 255);
            previous[c] = q[c];
        }
    }
}

/* The flat interior and the bevel share an alpha limit even when a
   saturated P3 blue tint lies above sRGB white on a translucent layer. */
static void regular_tint_alpha(void) {
    enum { W = 72 };
    for (int dark = 0; dark < 2; dark++) {
        cairo_surface_t *s = begin_glass_image(W, W);
        cairo_set_source_rgba(cr, .65, .65, .65, .5);
        cairo_paint(cr);
        isim_gfx_glass(4, 4, W - 8, W - 8, 8, (double[]){ .5, .5, 1.033, .95 }, 4 | dark);
        cairo_surface_flush(s);
        const uint32_t *px = (const uint32_t *)cairo_image_surface_get_data(s);
        uint32_t mid = px[(W + 1) * (W / 2)];
        assert((mid >> 24) < 255 && (mid & 255) == (mid >> 24));
        for (int i = 0; i < W * W; i++) for (int c = 0; c < 24; c += 8)
            assert((px[i] >> c & 255) <= (px[i] >> 24));
        glass_ground_clear();
        finish_glass_surface(s);
    }
}

/* A half tint over black reflects a bright strip beyond the top edge.
   One step down from opaque must keep that reflection, even when a
   pixel straddles the edge. Red may reach white, but never exceed alpha. */
static void regular_tint_rim(void) {
    enum { W = 510, H = 660, Y = 150 };
    const double tint[] = { .85, .1, .15, .5 };
    const unsigned alpha[] = { 255, 254, 128, 0 };
    for (int dark = 0; dark < 2; dark++) for (int half = 0; half < 2; half++) {
        uint32_t opaque = 0;
        for (int i = 0; i < 4; i++) {
            cairo_surface_t *s = begin_glass_image(W, H);
            uint32_t *px = glass_pixels(s);
            for (int j = 0; j < W * H; j++) px[j] = j < 72 * W ? 0xffcccccc : alpha[i] << 24;
            cairo_surface_mark_dirty(s);
            cairo_rectangle(cr, W / 2, Y, 1, 1);
            cairo_clip(cr);
            cairo_scale(cr, 3, 3);
            isim_gfx_glass(10, (Y + .5 * half) / 3, 150, 150, 25, tint, 4 | dark);
            uint32_t p = glass_pixels(s)[Y * W + W / 2];
            if (!i) opaque = p;
            if (!half && !i) assert((p >> 8 & 255) >= (dark ? 128 : 154));
            for (int c = 0; c < 24; c += 8) {
                int level = p >> c & 255;
                assert(level <= (int)(p >> 24));
                if (i == 1) assert(abs(level - (int)(opaque >> c & 255)) <= 1);
            }
            glass_ground_clear();
            finish_glass_surface(s);
        }
    }
}

/* The outer ray follows the extended corner even as a tint appears. */
static void tint_corner(void) {
    struct glass_shape s = { .hx = 80, .hy = 50, .radius = 25, .reach = 38.2, .bow = 3.54, .centred = 1 };
    const double alpha[] = { 0, 1e-9, 1 };
    for (int i = 0; i < 3; i++) {
        const double tint[] = { 1, 0, 0, alpha[i] };
        s.tint = i ? tint : NULL;
        s.tinted = alpha[i];
        double nx = 1, ny = 0;
        glass_inward(&s, 78, 46, &nx, &ny, 0);
        assert(fabs(nx - .77194) < 1e-5 && fabs(ny - .63569) < 1e-5);
    }
}

/* As the appearance slider dims the glass, the blue channel of yellow
   crosses zero. A blue tint reveals that channel smoothly on both sides. */
static void regular_tint_wash(void) {
    const double tint[] = { 0, .5, 1, .5 };
    struct glass_shape s = { .tint = tint, .tinted = .5 };
    glass_tones(&s, 72, 1);
    glass_tint_partner(&s, 1, 0);
    double last = 0;
    for (int i = 0; i <= 50; i++) {
        double g[] = { 0, 1, 1, 1 }, more = i / 100.;
        glass_tone(g, 1, 0, &s, 0, 1, more, 1, 1.1 * more, .7, 0, 0, 0, NULL);
        if (i) assert(fabs(g[0] - last) < .01);
        last = g[0];
    }
}

/* Over white, wide light glass is a little brighter than white and the tint with it. In the pane's own shadow, 10 points below
   the top, it is close to the tint itself. The far ends of the three lines are worked out by hand. */
static void light_tint(void) {
    const struct { double tint[4], far[3]; } known[] = {
        { { .85, .45, .12, 1 }, { 0.553800, 0.265800, 0.028200 } },
        { { .12, .85, .65, 1 }, { 0.028200, 0.553800, 0.409800 } },
        { { .48, .48, .48, 1 }, { .288, .288, .288 } },
    };
    for (size_t i = 0; i < sizeof known / sizeof *known; i++) {
        const double *t = known[i].tint;
        uint32_t *px = pane(0xffffffff, t, 0, NULL);
        double luma[2] = { 0 };
        for (int shaded = 0; shaded < 2; shaded++) {
            double lit = 1.0201 * (shaded ? 1 - .0175 : 1), want[3], is[3], codes[3], rgb[3];
            for (int c = 0; c < 3; c++) {
                rgb[c] = channel(px, 240, shaded ? 90 : 300, 16 - 8 * c) / 255.;
                want[c] = t[c] + (known[i].far[c] - t[c]) * (1 - lit) / .85;
                luma[shaded] += rgb[c];
            }
            p3_codes(is, rgb); display_codes(codes, want);
            for (int c = 0; c < 3; c++) assert(fabs(is[c] - codes[c]) < 1);
            if (i == 2) assert(rgb[0] == rgb[1] && rgb[1] == rgb[2]);
        }
        assert(luma[0] > luma[1]);
        free(px);
    }
}

/* A dark pane at the same finished brightness has the same pigment
   on either side of the size transition. At the bright end the HSL
   lightness is 1.1 times the original and saturation is .95. These
   two tints both start fully saturated. Their green channel lies at
   the same fraction of the way from minimum to maximum as before. */
static void dark_tint(void) {
    const double tints[][4] = { { 0, .57, 1, 1 }, { 1, .57, .19, 1 } };
    double share[2][2];
    for (int warm = 0; warm < 2; warm++) {
        const double *t = tints[warm];
        double lo = warm ? .19 : 0, end = .55 * (1 + lo);
        double reach = .95 * (1 - end);
        double green = end + reach * (2 * (.57 - lo) / (1 - lo) - 1);
        for (int large = 0; large < 2; large++) {
            struct glass_shape s = { .tint = t, .tinted = 1, .large = large };
            glass_tint_partner(&s, 1, 0);
            double last = -1;
            for (int i = 0; i <= 100; i++) {
                double tone[3], level = i / 100.;
                glass_tint(tone, &s, level);
                assert(tone[1] >= last && tone[1] <= 1);
                if (i >= 15) {
                    double expected = t[1] + (green - t[1]) * (i < 75 ? (i - 15) / 60. : 1);
                    assert(fabs(tone[1] - expected) < 1e-12);
                }
                last = tone[1];
            }
            share[warm][large] = last - t[1];
        }
        assert(share[warm][0] > 0 && share[warm][0] == share[warm][1]);
    }
    assert(share[1][0] > 1.2 * share[0][0] && share[1][1] > 1.2 * share[0][1]);
}

/* Glass brighter than white, or darker than black, shows as far as a thin fill leaves it; what comes after sees it too. */
static void beyond_colour(void) {
    enum { SIDE = 40 };
    const struct { double r, g, b, a; int blend; } fills[] = {
        { .2, .2, .2, 1, 6 },          /* taken away */
        { .1, .1, .1, 1, 1 },          /* added */
        { 0, 0, 0, .1, 0 },
        { 1, 1, 1, .5, 0 },
    };
    for (int groups = 0; groups < 2; groups++)
        for (int bright = 0; bright < 2; bright++)
            for (int known = 0; known < 2; known++)
                for (size_t f = 0; f < sizeof fills / sizeof *fills; f++) {
                    double page = bright ? 1 : 0, by = known ? bright ? .15 : -.15 : 0, value[2];
                    float beyond[4 * 4 * 3];
                    for (int i = 0; i < 48; i++) beyond[i] = (float)by;
                    cairo_surface_t *s = begin_glass_image(SIDE, SIDE);
                    cairo_set_source_rgb(cr, .5, .5, .5); cairo_paint(cr);
                    if (groups) cairo_push_group(cr);
                    cairo_set_source_rgb(cr, page, page, page); cairo_paint(cr);
                    isim_gfx_glass_ground(4, 4, 32, 32, !bright, beyond, 4, 4);
                    double left = page + by;
                    for (int twice = 0; twice < 2; twice++) {
                        const double rgba[4] = { fills[f].r, fills[f].g, fills[f].b, fills[f].a };
                        double ink = fills[f].blend == 6 ? -rgba[0] : fills[f].blend == 1 ? rgba[0] : rgba[0] * rgba[3];
                        left = left * (fills[f].blend ? 1 : 1 - rgba[3]) + ink;
                        if (!known) left = clamp01(left);
                        value[twice] = clamp01(left);
                        cairo_rectangle(cr, 10, 10, 20, 20);
                        isim_gfx_set_blend(fills[f].blend);
                        fill_exact(rgba, 0);
                        isim_gfx_set_blend(0);
                        cairo_surface_t *t = cairo_get_group_target(cr);
                        double ox, oy;
                        cairo_surface_get_device_offset(t, &ox, &oy);
                        cairo_surface_flush(t);
                        const uint32_t *px = (const uint32_t *)cairo_image_surface_get_data(t);
                        size_t to = (size_t)cairo_image_surface_get_stride(t) / 4;
                        uint32_t in = px[(size_t)(20 + oy) * to + (size_t)(20 + ox)], out = px[(size_t)(6 + oy) * to + (size_t)(6 + ox)];
                        for (int shift = 0; shift < 24; shift += 8) {
                            if (abs((int)(in >> shift & 255) - (int)lround(255 * value[twice])) > 1)
                                fprintf(stderr, "beyond %d %d %d fill %zu, %d: %08x, not %.3f\n", groups, bright, known, f, twice, in, value[twice]);
                            assert(abs((int)(in >> shift & 255) - (int)lround(255 * value[twice])) <= 1);
                            assert((out >> shift & 255) == (uint32_t)(255 * page));
                        }
                    }
                    if (groups) { cairo_pop_group_to_source(cr); cairo_paint(cr); }
                    finish_glass_surface(s);
                }
    /* nonsense sizes and turned views are ignored */
    cairo_surface_t *s = begin_glass_image(SIDE, SIDE);
    float none[12] = { 0 };
    for (int k = 0; k < 4; k++) {
        if (k == 3) cairo_rotate(cr, .3);
        isim_gfx_glass_ground(0, 0, 20, k == 2 ? 90 : 20, 0, none, k == 1 ? 100000 : 2, k == 0 ? 0 : k == 1 ? 100000 : 2);
        assert(glass_ground.on == cr && glass_ground.n && !glass_ground.pane[glass_ground.n - 1].past.at);
        isim_gfx_glass_ground(0, 0, 0, 20, 0, none, 2, 2);
    }
    finish_glass_surface(s);
}

/* In the narrow reflection on clear glass a middle channel shines
   brighter than a channel close to white. A partially covered pane
   leaves more room for the latter before it meets the backdrop. */
static void glass_edge_response(void) {
    double solid[] = { .3, .55, .98 }, half[] = { .3, .55, .98 };
    glass_shine(solid, solid + 1, solid + 2, .2, .44, .9, .53, 0, .18, 1);
    glass_shine(half, half + 1, half + 2, .2, .44, .9, .53, 0, .18, .5);
    assert(solid[1] - .55 > solid[0] - .3 && solid[0] - .3 > solid[2] - .98);
    assert(solid[2] > .98 && solid[2] < ClearMost);
    assert(half[0] == solid[0] && half[1] == solid[1] && half[2] > solid[2] + .2);

    /* Clipping the green in sRGB would dim the red and give
       indistinguishable results for different cyan highlights. */
    double low[] = { 1.31, 1.14, .21, 1 }, high[] = { 1.31, 1.22, .21, 1 };
    glass_cut(low, 1, 0, .2, 1, 0);
    glass_cut(high, 1, 0, .2, 1, 0);
    assert(high[0] >= .99 && high[1] >= .99 && high[2] > low[2] + .04);
    assert(high[2] < .5 && low[2] > .21);

    /* A non-square capsule with a fractional centre. The clipped
       redraw includes the steep part of both lobes at either end. */
    enum { W = 564, H = 438 };
    uint32_t *image = NULL;
    for (int partial = 0; partial < 2; partial++) {
        cairo_surface_t *s = begin_glass_image(W, H);
        cairo_set_source_rgb(cr, .1, .64, .73);
        cairo_paint(cr);
        if (partial) {
            cairo_rectangle(cr, 7, 79, W - 14, H - 158);
            cairo_clip(cr);
        }
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(6.25, 5.25, 175, 135, 67.5, NULL, 2);
        cairo_surface_flush(s);
        const uint32_t *px = (const uint32_t *)cairo_image_surface_get_data(s);
        if (!partial) {
            image = malloc(W * H * sizeof *image);
            assert(image);
            memcpy(image, px, W * H * sizeof *image);
            assert(px[16 * W + W / 2] != px[H / 2 * W + W / 2]);
        } else for (int y = 79; y < H - 79; y++) for (int x = 7; x < W - 7; x++)
            assert(image[y * W + x] == px[y * W + x]);
        finish_glass_surface(s);
    }
    free(image);
}

/* Clear glass carries the full colour through its brightness filter.
   Lower red increases green and blue even below zero. */
static void glass_clear_light(void) {
    const struct glass_shape shape = { 0 };
    double plain[] = { .72, .6, 0, 1 }, wide[] = { .72, .6, -.18, 1 };
    glass_tone(plain, 0, 1, &shape, 0, 1, 0, 1, 0, 0, 0, 0, 0, NULL);
    glass_tone(wide, 0, 1, &shape, 0, 1, 0, 1, 0, 0, 0, 0, 0, NULL);
    assert(wide[0] > plain[0] && wide[1] > plain[1]);
    assert(fabs((wide[0] - plain[0]) - (wide[1] - plain[1])) < 1e-6);
    assert(plain[2] > 0 && wide[2] < 0);

    /* Half-covered black on a warm clear pane. Subtracting in
       Display P3 leaves about 95 red, versus 105 in clipped sRGB. */
    enum { W = 240, AT = 120 * W + 120 };
    cairo_surface_t *s = begin_glass_image(W, W);
    cairo_scale(cr, 3, 3);
    cairo_set_source_rgb(cr, .76, .05, .1);
    cairo_paint(cr);
    isim_gfx_glass(5, 5, 70, 70, 22, NULL, 2 | 4);
    int on = isim_host_on_glass(32, 32, 16, 16);
    assert(on);
    cairo_push_group(cr);
    cairo_set_source_rgba(cr, 0, 0, 0, .5);
    cairo_rectangle(cr, 32, 32, 16, 16);
    cairo_fill(cr);
    isim_host_pop_ink(on);
    cairo_surface_flush(s);
    uint32_t p = ((uint32_t *)cairo_image_surface_get_data(s))[AT];
    assert((p & 0xff00ffffu) == 0xff000000u);
    assert(abs((int)(p >> 16 & 255) - 95) <= 3);
    finish_glass_surface(s);
}

/* A rounded pane does not enclose its empty corners. A group that
   vanished when popped cannot be a source of nested glass either. */
static double nested_part(const double *shape) { return glass_backing(shape, 1).all; }
static void glass_rounded_backing(void) {
    const double corner[] = { 10, 10, 16, 16, 8 }, middle[] = { 60, 60, 40, 40, 20 };
    for (int visible = 0; visible <= 1; visible++) {
        cairo_surface_t *s = begin_glass_image(320, 320);
        cairo_scale(cr, 2, 2);
        isim_gfx_push_group();
        isim_gfx_glass(8, 8, 144, 144, 72, NULL, 4);
        assert(!nested_part(corner));
        assert(nested_part(middle) == 1);
        isim_gfx_pop_group(visible);
        assert(nested_part(middle) == visible);
        finish_glass_surface(s);
    }
}

/* A taller pane spreads more of a straight step. Position the step
   on a common grid line at 3x. A small redraw gets the same samples. */
static void glass_spread_order(void) {
    enum { W = 720, H = 540 };
    const int heights[] = { 89, 128, 150 };
    for (int dark = 0; dark <= 1; dark++) {
        int old = 0;
        for (int k = 0; k < 3; k++) {
            uint32_t line[48];
            for (int clipped = 0; clipped <= 1; clipped++) {
                cairo_surface_t *s = begin_glass_image(W, H);
                cairo_set_source_rgb(cr, 0, 0, 0);
                cairo_paint(cr);
                cairo_set_source_rgb(cr, 1, 1, 1);
                cairo_rectangle(cr, W / 2, 0, W / 2, H);
                cairo_fill(cr);
                if (clipped) {
                    cairo_rectangle(cr, W / 2 - 24, H / 2 - 1, 48, 2);
                    cairo_clip(cr);
                }
                cairo_scale(cr, 3, 3);
                isim_gfx_glass(10, (180 - heights[k]) / 2., 220, heights[k], 16, NULL, dark | 4);
                cairo_surface_flush(s);
                const uint32_t *row = (const uint32_t *)cairo_image_surface_get_data(s) + (H / 2) * W + W / 2 - 24;
                if (!clipped) memcpy(line, row, sizeof line);
                else assert(!memcmp(line, row, sizeof line));
                finish_glass_surface(s);
            }
            int spread = 0;
            for (int x = 0; x < 24; x++) if ((line[x] & 255) > (line[0] & 255) + 3) spread++;
            assert(spread > old + 1);
            if (k == 1) assert(spread >= 7 && spread <= 10);
            old = spread;
        }
    }
    screen_cr = NULL;
}

/* Resolve a sampled texture below a translucent pane. Use a reverse
   diagonal and a narrow crop so user, device and group coordinates all
   differ. Black ink retains its subtraction until the group is painted.
   A solid replacement of the same visible colour must supersede it. */
static void glass_sampled_backdrop(void) {
    enum { W = 876, H = 492 };
    const double geom[] = { 292, 164, 0, 0 };
    const double location[] = { 0, .5, 1, 0, 1 };
    const double color[] = {
        0, .44, .98, 1, -.1, .61, .79, 1, 0, .84, .59, 1,
        0, .44, .98, 1, 0, .84, .59, 1
    };
    /* Damage can omit a disjoint ramp. A one-pixel hole between nodes
       exposes a solid with exactly the same displayed colour. */
    uint32_t match = 0;
    double red = 0;
    for (int hole = 0; hole <= 1; hole++) for (int damage = 0; damage <= 1; damage++) {
        cairo_surface_t *s = begin_glass_image(256, 128);
        glass_ground_clear();
        if (hole) {
            cairo_set_source_rgb(cr, 0, (match >> 8 & 255) / 255., (match & 255) / 255.);
            cairo_paint(cr);
        }
        if (damage) { cairo_rectangle(cr, 128, 0, 128, 128); cairo_clip(cr); }
        wide_fill((double[]){ -.2, .7, 1.2 }, 1, 110, 128);
        cairo_arc(cr, 192, 64, 58, 0, 2 * M_PI);
        if (hole) {
            cairo_rectangle(cr, 193, 64, 1, 1);
            cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
        }
        isim_path_gradient(0, 0, (double[]){ 128, 0, 256, 0 }, 5, location, color, 5 | (2 << 3), 0, NULL);
        uint32_t pixel = glass_pixels(s)[64 * 256 + 193];
        if (!match) match = pixel;
        assert(pixel == match && (match >> 16) == 0xff00);
        for (int x = 0; x <= 129; x += 129) {
            struct glass_wide grid = glass_wide_samples(s, x, 3, 256 - x, 125, 2, 1);
            double g[4];
            glass_unpack(g, pixel);
            glass_widen(g, &grid, 193 - x, 61);
            if (!hole && !damage && !x) red = g[2];
            assert(red < -.01 && g[2] == (hole ? 0 : red));
            free(grid.at);
        }
        glass_ground_clear();
        finish_glass_surface(s);
    }
    /* On pop, the two damage rectangles inherit the child's colour.
       Their gap keeps the parent's, even if the child reset its clip. */
    for (int parent = 0; parent <= 1; parent++) for (int reset = 0; reset <= 1; reset++) {
        cairo_surface_t *s = begin_glass_image(256, 128);
        glass_ground_clear();
        if (parent) wide_fill((double[]){ -.2, .7, 1.2 }, 1, 256, 128);
        cairo_save(cr);
        cairo_rectangle(cr, 12, 8, 100, 110);
        cairo_rectangle(cr, 144, 12, 100, 104);
        cairo_clip(cr);
        isim_gfx_push_group();
        if (reset) cairo_reset_clip(cr);
        if (parent) { cairo_set_source_rgb(cr, 0, .7, 1); cairo_paint(cr); }
        else isim_path_gradient(2, 0, (double[]){ 0, 0, 256, 0 }, 5, location, color, 5 | (2 << 3), 0, NULL);
        isim_gfx_pop_group(1);
        cairo_restore(cr);
        const struct wide_list *list = cairo_surface_get_user_data(s, &wide_key);
        assert(list && gradient_wide_visible(list, 88, 64) == !parent);
        assert(gradient_wide_visible(list, 128, 64) == parent);
        assert(gradient_wide_visible(list, 168, 64) == !parent);
        assert(!cairo_status(cr));
        glass_ground_clear();
        finish_glass_surface(s);
    }
    /* The wide history must match the fully opaque pixels, even when
       a cropped group and its parent use different device offsets. */
    for (int whole = 0; whole <= 1; whole++) {
        cairo_surface_t *s = begin_glass_image(300, 180);
        glass_ground_clear();
        cairo_surface_set_device_offset(s, 23, -35);
        cairo_translate(cr, -23, 35);
        cairo_rectangle(cr, 17, 6, 240, 132);
        cairo_clip(cr);
        cairo_push_group(cr);
        cairo_rectangle(cr, 12, 8, 85, 120);
        cairo_rectangle(cr, 108, 10, 170, 132);
        cairo_clip(cr);
        cairo_translate(cr, .375, .125);
        isim_path_rect(9, 5, 276, 152, 29);
        cairo_new_sub_path(cr);
        cairo_arc(cr, 146, 82, 28, 0, 2 * M_PI);
        cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
        if (whole) cairo_clip(cr);
        isim_path_gradient(whole ? 2 : 0, 0, geom, 5, location, color, 5 | (2 << 3), 0, NULL);
        cairo_surface_t *t = cairo_get_group_target(cr);
        const struct wide_list *list = cairo_surface_get_user_data(t, &wide_key);
        assert(list && list->n == 1 && list->at[0].covered);
        const uint32_t *pixels = glass_pixels(t);
        int stride = cairo_image_surface_get_stride(t) / 4;
        int opaque = 0, clear = 0, partial = 0;
        for (int y = 0; y < cairo_image_surface_get_height(t); y++)
            for (int x = 0; x < cairo_image_surface_get_width(t); x++) {
                unsigned alpha = pixels[y * stride + x] >> 24;
                opaque |= alpha == 255;
                clear |= alpha == 0;
                partial |= alpha > 0 && alpha < 255;
                assert(gradient_wide_visible(list, x, y) == (alpha == 255));
            }
        assert(opaque && clear && partial);
        cairo_pattern_destroy(cairo_pop_group(cr));
        assert(!cairo_status(cr));
        glass_ground_clear();
        finish_glass_surface(s);
    }
    for (int clear = 0; clear <= 1; clear++) {
        uint32_t line[96];
        for (int clipped = 0; clipped <= 1; clipped++) {
            cairo_surface_t *s = begin_glass_image(W, H);
            glass_ground_clear();
            cairo_scale(cr, 3, 3);
            isim_path_gradient(2, 0, geom, 5, location, color, 5 | (2 << 3), 0, NULL);
            cairo_surface_flush(s);
            const struct wide_list *gradients = cairo_surface_get_user_data(s, &wide_key);
            assert(gradients && gradients->n == 1);
            const struct wide_gradient *w = &gradients->at[0];
            const uint32_t *row = (const uint32_t *)cairo_image_surface_get_data(s) + (H / 2) * W;
            double rgb[3];
            assert(isim_host_gradient_sample(w->shown, 146, 82, rgb, 1));
            assert(rgb[0] < -.01 && rgb[1] > .5 && rgb[2] > .6);
            uint32_t page = row[W / 2];
            int under = row[W / 2 - 9] >> 8 & 255, replacement = row[W / 2 + 9] >> 8 & 255;
            cairo_save(cr);
            if (clipped) {
                cairo_rectangle(cr, 117, 61, 58, 42);
                cairo_clip(cr);
            }
            isim_gfx_push_group();
            isim_gfx_glass(24, 15, 244, 134, 19, NULL, 4 | (clear ? 2 : 0));
            if (!clear) {
                int on = isim_host_on_glass(136, 78, 20, 8);
                assert(on);
                cairo_push_group(cr);
                cairo_set_source_rgb(cr, 0, 0, 0);
                cairo_rectangle(cr, 136, 78, 20, 8);
                cairo_fill(cr);
                isim_host_pop_ink(on);
                isim_gfx_fill_rounded(146, 78, 10, 8, 0, (double[]){ 0, 0, 0, 1 });
            }
            isim_gfx_pop_group(.37);
            cairo_restore(cr);
            cairo_surface_flush(s);
            if (!clear) {
                assert((row[W / 2 - 9] >> 8 & 255) < .63 * under - 5);
                assert(fabs((row[W / 2 + 9] >> 8 & 255) - .63 * replacement) < 2);
            }
            if (!clipped) memcpy(line, row + W / 2 - 48, sizeof line);
            else {
                assert(!memcmp(line, row + W / 2 - 48, sizeof line));
                assert(page != line[48]);
            }
            assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
            glass_ground_clear();
            finish_glass_surface(s);
        }
    }
    screen_cr = NULL;
}

/* A wide backdrop receives the unclipped glass. On a plain sRGB
   target opacity mixes the displayed pixels as in faded_glass.
   An opaque replacement can have the same clipped bytes, and the next
   group at the same location owns no colour from an earlier draw. */
static void glass_source_colour(void) {
    enum { W = 176 };
    for (int layers = 1; layers <= 2; layers++)
    for (int wide = 0; wide <= 1; wide++) for (int sign = -1; sign <= 1; sign += 2) {
        cairo_surface_t *s = begin_glass_image(W, W);
        cairo_scale(cr, 2, 2);
        cairo_rectangle(cr, 3, 5, 80, 76);
        cairo_clip(cr);
        const double paint[] = { .4, .5, sign < 0 ? 0 : 1, 1 };
        float off[3 * 4 * 4] = { 0 };
        for (int i = 0; i < 16; i++) off[3 * i] = (float)(sign * .12);
        for (int repeat = 0; repeat <= 1; repeat++) {
            if (wide) wide_fill((double[]){ -.10, .5, .5 }, 1, 88, 88);
            else { cairo_set_source_rgb(cr, .4, .5, .5); cairo_paint(cr); }
            for (int i = 0; i < layers; i++) isim_gfx_push_group();
            for (int i = 0; i < 2; i++) {
                double x = 8 + 38 * i;
                cairo_set_source_rgb(cr, paint[0], paint[1], paint[2]);
                cairo_rectangle(cr, x, 12, 32, 32);
                cairo_fill(cr);
                if (!repeat) isim_gfx_glass_ground(x, 12, 32, 32, 0, off, 4, 4);
                isim_gfx_fill_rounded(x + 5, 24, 22, 10, 0, paint);
            }
            if (layers == 2) isim_gfx_pop_group(1);
            isim_gfx_pop_group(.5);
            cairo_surface_flush(s);
            const uint32_t *p = (const uint32_t *)cairo_image_surface_get_data(s);
            for (int x = 48; x <= 124; x += 76) for (int covered = 0; covered <= 1; covered++) {
                uint32_t v = p[(covered ? 58 : 38) * W + x];
                double blue = paint[2] + (!wide || covered || repeat ? 0 : sign * .12);
                assert(abs((int)(v & 255) - (int)lround(255 * (.5 * blue + .25))) <= 2);
                double red = wide ? .15 : .4;
                assert(abs((int)(v >> 16 & 255) - (int)lround(255 * red)) <= 2);
                assert(abs((int)(v >> 8 & 255) - 128) <= 1);
            }
        }
        finish_glass_surface(s);
    }
}

/* A transparent group shows the same out-of-gamut backdrop in an
   inset clip. An opaque fill in that group hides the retained colour,
   even if the fill matches the clipped colour exactly. */
static void glass_group_colour(void) {
    enum { W = 350, AT = 172 * W + 173 };
    uint32_t samples[4];
    for (int i = 0; i < 4; i++) {
        cairo_surface_t *s = begin_glass_image(W, W);
        cairo_scale(cr, 3, 3);
        wide_fill((double[]){ i == 0 ? 0 : -.16, .7, .9 }, 1, 116, 116);
        if (i >= 2) {
            cairo_rectangle(cr, 4, 6, 109, 102);
            cairo_clip(cr);
            isim_gfx_push_group();
        }
        if (i == 3) {
            cairo_set_source_rgb(cr, 0, .7, .9);
            cairo_paint(cr);
        }
        isim_gfx_glass(15, 18, 86, 76, 19, NULL, 4);
        if (i >= 2) isim_gfx_pop_group(1);
        cairo_surface_flush(s);
        samples[i] = ((uint32_t *)cairo_image_surface_get_data(s))[AT];
        finish_glass_surface(s);
    }
    assert(samples[1] == samples[2]);
    assert((int)(samples[0] >> 16 & 255) - (int)(samples[1] >> 16 & 255) > 20);
    for (int c = 0; c < 24; c += 8)
        assert(abs((int)(samples[3] >> c & 255) - (int)(samples[0] >> c & 255)) <= 2);
    screen_cr = NULL;
}

/* A coloured highlight beyond white survives black ink on clear glass.
   An opaque control on that pane gets ordinary black instead. */
static void glass_colour_ink(void) {
    enum { W = 240, AT = 120 * W + 120 };
    for (int clear = 0; clear <= 2; clear += 2) for (int cover = 0; cover < 2; cover++) {
        cairo_surface_t *s = begin_glass_image(W, W);
        cairo_scale(cr, 3, 3);
        cairo_set_source_rgb(cr, 1, .8, .53);
        cairo_paint(cr);
        isim_gfx_glass(5, 5, 70, 70, 22, NULL, clear | 4);
        if (cover) isim_gfx_fill_rounded(26, 26, 28, 28, 0, (double[]){ 1, .8, .53, 1 });
        int on = isim_host_on_glass(32, 32, 16, 16);
        assert(!!on == !cover);
        if (on) cairo_push_group(cr);
        cairo_set_source_rgb(cr, 0, 0, 0);
        cairo_rectangle(cr, 32, 32, 16, 16);
        cairo_fill(cr);
        if (on) isim_host_pop_ink(on);
        cairo_surface_flush(s);
        uint32_t p = ((uint32_t *)cairo_image_surface_get_data(s))[AT];
        assert((p & 0xff00ffffu) == 0xff000000u);
        int red = p >> 16 & 255;
        if (cover) assert(!red);
        else if (clear) assert(red > 10 && red < 24);
        else assert(red <= 6);
        finish_glass_surface(s);
    }
}

/* Equal stripes of the three primaries give a neutral diffuse field.
   The nine-cell box spans exactly three periods. A lens returns about
   a quarter of the local contrast in linear light without losing alpha. */
static void nested_stripes(void) {
    enum { W = 51, H = 39, CELL = 3 };
    uint32_t pixels[H][W];
    cairo_surface_t *s = begin_glass_image(W * CELL, H * CELL);
    assert(glass_begin_batch());
    glass_ground_add(0, 0, W * CELL, H * CELL, 0, 0, 0);
    for (unsigned alpha = 127; alpha <= 255; alpha += 128) {
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
            pixels[y][x] = alpha << 24 | alpha << (8 * (x % 3));
        glass_scatter(&pixels[0][0], W, H, 0, 0, CELL, 4, &(struct glass_nest){ 1, 1, { { 1, 1 } } }, 0);
        for (int x = W / 2 - 1; x <= W / 2 + 1; x++) {
            uint32_t v = pixels[H / 2][x];
            assert((v >> 24) == alpha);
            double rgb[3];
            for (int k = 0; k < 3; k++) rgb[k] = p3_decode((double)(v >> (8 * k) & 255) / alpha);
            double contrast = rgb[x % 3] - rgb[(x + 1) % 3];
            assert(contrast > .18 && contrast < .30);
            assert(fabs(rgb[0] + rgb[1] + rgb[2] - 1) < .02);
            assert(fabs(rgb[(x + 1) % 3] - rgb[(x + 2) % 3]) < .015);
        }
    }
    finish_glass_surface(s);
}

/* Glass within glass softens the underlying material. Compare the same
   backing pixels with and without an enclosing pane. A small repaint
   samples the same material as a repaint of the whole control. */
static void nested_glass(void) {
    for (int sc = 1; sc <= 3; sc++) for (int clear = 0; clear <= 2; clear += 2)
    for (int layers = 1; layers <= 2; layers++) {
        int w = 176 * sc, h = 132 * sc;
        uint32_t saved[2][84] = { { 0 } };
        enum { PLAIN, NESTED, PARTIAL, COVERED };
        for (int pass = PLAIN; pass <= COVERED; pass++) {
            cairo_surface_t *s = begin_glass_image(w, h);
            cairo_scale(cr, sc, sc);
            uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
            for (int i = 0; i < w * h; i++) px[i] = i % w / (12 * sc) % 2 ? 0xff202020 : 0xff909090;
            cairo_surface_mark_dirty(s);
            isim_gfx_glass(8, 8, 160, 116, 17, NULL, 4);
            if (pass == PLAIN) glass_ground_clear();
            if (pass == COVERED) glass_ground_hide_pixels(cairo_region_create_rectangle(
                    &(cairo_rectangle_int_t){ 38 * sc, 32 * sc, 100 * sc, 68 * sc }));
            if (pass == PARTIAL) { cairo_rectangle(cr, 74, 63, 28, 6); cairo_clip(cr); }
            const double panes[] = { 40, 34, 96, 64, 13, 16, 54, 18, 18, 9 };
            isim_gfx_glass_shapes(layers, panes, NULL, NULL, 10, clear | 4);
            cairo_surface_flush(s);
            const uint32_t *row = px + 66 * sc * w + 74 * sc;
            size_t bytes = (size_t)28 * sc * sizeof *row;
            if (pass <= NESTED) memcpy(saved[pass], row, bytes);
            else assert(!memcmp(saved[pass == PARTIAL], row, bytes));
            finish_glass_surface(s);
        }
        int span[2];
        for (int i = 0; i < 2; i++) {
            int lo = 255, hi = 0;
            for (int x = 0; x < 28 * sc; x++) {
                int value = saved[i][x] & 255;
                lo = MIN(lo, value); hi = MAX(hi, value);
            }
            span[i] = hi - lo;
        }
        assert(span[0] >= 16 && span[1] < span[0] / 2);
    }
    screen_cr = NULL;
}

/* The amount of a nested look: in proportion to a pane's opacity and to how far a control has moved off it, and none
   for a repaint of the pane itself. */
static void nested_amount(void) {
    cairo_surface_t *s = begin_glass_image(600, 600);
    cairo_scale(cr, 3, 3);
    enum { INSIDE, HALF_OUT, MIDDLE_AT_EDGE, OUTSIDE, SAME, FLUSH, LARGER, ROUND_CORNER, COUNT };
    static const double shapes[COUNT][5] = {
        { 60, 60, 40, 30, 15 }, { 130, 60, 40, 30, 0 }, { 140, 60, 40, 30, 0 }, { 170, 60, 40, 30, 15 }, { 40, 40, 120, 100, 20 },
        { 40, 60, 40, 30, 15 }, { 30, 30, 140, 120, 20 }, { 40, 40, 30, 30, 0 } };
    static const double part[COUNT] = { 1, .5, 0, 0, 0, 1, 0, .8 };
    for (int alpha = 0; alpha <= 4; alpha++) for (int card = 0; card < 3; card++) {
        glass_ground_clear();
        isim_gfx_push_group(); isim_gfx_push_group();
        assert(glass_begin_batch());
        glass_ground_add(40, 40, 120, 100, 20, 0, 0);
        /* an opaque card over none, half or all of the first control */
        if (card) glass_ground_hide_pixels(cairo_region_create_rectangle(&(cairo_rectangle_int_t){ 180, 180, 120 * card / 2, 90 }));
        isim_gfx_pop_group(1); isim_gfx_pop_group(alpha / 4.);
        for (int i = 0; i < COUNT; i++) {
            if (card && i > INSIDE) break;
            double now = nested_part(shapes[i]), due = part[i] * alpha / 4 * (card == 2 ? 0 : 1);
            if (fabs(now - due) > (i == ROUND_CORNER ? .06 : .005)) fprintf(stderr, "alpha %d card %d shape %d: %f, not %f\n", alpha, card, i, now, due);
            assert(fabs(now - due) <= (i == ROUND_CORNER ? .06 : .005));
        }
    }
    glass_ground_clear();
    assert(glass_begin_batch());
    glass_ground_add(40, 40, 120, 100, 20, 0, 0);
    /* a group is as nested as its least nested member; one that has no size does not count */
    double both[15];
    memcpy(both, shapes[INSIDE], 40); memcpy(both + 5, shapes[HALF_OUT], 40); memcpy(both + 10, shapes[INSIDE], 40);
    both[12] = 0;
    assert(glass_backing(both, 3).all == .5 && glass_backing(both, 1).all == 1);
    /* of two panes the front one comes first, and the other supplies the rest */
    assert(glass_begin_batch());
    glass_ground_add(20, 20, 160, 160, 0, 0, 0);
    assert(glass_ground.n == 1);                             /* it hides the one inside it */
    assert(glass_begin_batch());
    glass_ground_add(40, 40, 120, 100, 20, 0, 0);
    struct glass_nest nest = glass_backing(shapes[HALF_OUT], 1);
    assert(nest.all == 1 && nest.n == 2 && nest.at[0].on == 2 && nest.at[1].on == 1);
    assert(fabs(nest.at[0].share - .5) < 1e-9 && fabs(nest.at[1].share - .5) < 1e-9);
    finish_glass_surface(s);
}

/* A control on glass must not change its look in one frame when the glass behind it fades, slides away, or carries an
   opaque card that fades with it. The panes here are recorded but not painted, and the page is the same all along the
   motion, so that the picture may only change with the amount of the nested look. The ends of a sweep still are the plain
   and the fully nested control, to the byte, and a small repaint shows the same as a full one. */
static void nested_sweeps(void) {
    enum { SC = 3, W = 150 * SC, H = 100 * SC, CW = 44, CH = 30, FADE, FADE_CARD, OUT_X, OUT_Y, PANE_X, TWO_PANES, KINDS };
    static const char *names[] = { "fade", "fade with a card", "control across", "control down", "pane across", "off the front pane" };
    static uint32_t first[CW * SC * CH * SC], last[CW * SC * CH * SC], ends[2][CW * SC * CH * SC];
    for (int kind = FADE; kind < KINDS; kind++) for (int style = 0; style < 4; style++) {
        int worst = 0, change = 0, frames = kind <= FADE_CARD ? 33 : kind == OUT_Y ? 25 : 36;
        double worst_mean = 0;
        /* two extra passes draw the ends directly */
        for (int f = -2; f < frames; f++) for (int clipped = 0; clipped <= (f == frames / 3); clipped++) {
            cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
            uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
            for (int i = 0; i < W * H; i++) px[i] = (kind == OUT_Y ? i % W : i / W) / 30 & 1 ? 0xff202020 : 0xffb0a090;
            cairo_surface_mark_dirty(s);
            screen_cr = cairo_create(s);
            cairo_scale(cr, SC, SC);
            /* from a point inside to where the middle reaches the edge, two pixels at a time */
            double t = 2 * dmax(0, f) / SC, x = 50, y = 34, px0 = 20;
            if (kind == OUT_X || kind == TWO_PANES) x += t;
            if (kind == OUT_Y) y += t;
            if (kind == PANE_X) px0 -= t;
            double right = kind == OUT_X || kind == PANE_X || kind == TWO_PANES ? 95 : 130, bottom = kind == OUT_Y ? 65 : 90;
            if (f != -1) {                                  /* -2: all there, -1: no pane */
                double a = f == -2 ? 1 : f / 32.;
                if (kind == TWO_PANES) { assert(glass_begin_batch()); glass_ground_add(4, 4, 142, 92, 10, style & 1, 0); }
                if (kind <= FADE_CARD) isim_gfx_push_group();
                assert(glass_begin_batch());
                glass_ground_add(px0, 10, right - 20, bottom - 10, 8, style & 1, 0);
                if (kind == FADE_CARD) glass_ground_hide_pixels(cairo_region_create_rectangle(&(cairo_rectangle_int_t){ 66, 36, 60, 45 }));
                if (kind <= FADE_CARD) isim_gfx_pop_group(a);
            }
            if (clipped) { cairo_rectangle(cr, x + CW / 2 - 4, y + CH / 2 - 3, 8, 6); cairo_clip(cr); }
            isim_gfx_glass(x, y, CW, CH, CH / 2, NULL, (style & 1) | (style & 2) | 4);
            cairo_surface_flush(s);
            int left = (int)lround(x * SC), top = (int)lround(y * SC);
            if (clipped) {
                for (int j = (CH / 2 - 2) * SC; j < (CH / 2 + 2) * SC; j++)
                    assert(!memcmp(px + (size_t)(top + j) * W + left + (CW / 2 - 3) * SC, last + (size_t)j * CW * SC + (CW / 2 - 3) * SC, 6 * SC * 4));
            } else {
                double sum = 0;
                for (int j = 0; j < CH * SC; j++) for (int i = 0; i < CW * SC; i++) {
                    uint32_t v = px[(size_t)(top + j) * W + left + i], *was = last + (size_t)j * CW * SC + i;
                    if (f < 0) { ends[f + 2][j * CW * SC + i] = v; continue; }
                    int inside = i >= 5 * SC && i < (CW - 5) * SC && j >= 5 * SC && j < (CH - 5) * SC;
                    for (int c = 0; inside && f && c < 24; c += 8) {
                        int d = abs((int)(v >> c & 255) - (int)(*was >> c & 255));
                        worst = MAX(worst, d); sum += d;
                        change = MAX(change, abs((int)(v >> c & 255) - (int)(first[j * CW * SC + i] >> c & 255)));
                    }
                    *was = v;
                    if (!f) first[j * CW * SC + i] = v;
                }
                worst_mean = dmax(worst_mean, sum / (3. * (CW - 10) * SC * (CH - 10) * SC));
                if (!f) assert(!memcmp(first, ends[kind <= FADE_CARD], sizeof first));
                if (f == frames - 1 && kind != TWO_PANES) assert(!memcmp(last, ends[kind > FADE_CARD], sizeof last));
            }
            finish_glass_surface(s);
        }
        printf("nested glass, %s, %s %s: %d codes of change, at most %d a frame, %.2f on average\n", names[kind - FADE],
               style & 1 ? "dark" : "light", style & 2 ? "clear" : "regular", change, worst, worst_mean);
        fflush(stdout);
        assert(kind == TWO_PANES || change >= 30);           /* or there was nothing to blend */
        assert(worst <= 2 + 2. * change / (frames - 1));     /* about an even share for each frame */
    }
    screen_cr = NULL;
}

/* White that glass makes brighter than white hides a faint shadow. A control's shadow on it appears gradually when that
   glass fades or the control slides off. */
static void nested_shadows(void) {
    enum { SC = 3, W = 200 * SC, H = 130 * SC, CW = 100, CH = 80, SPAN = 80 * SC };
    float bright[14 * 12 * 3];
    for (int i = 0; i < 14 * 12 * 3; i++) bright[i] = .15f;
    for (int slide = 0; slide < 2; slide++) for (int dark = 0; dark < 2; dark++) {
        int last[SPAN], first[SPAN], worst = 0, change = 0, frames = slide ? 78 : 33;
        for (int f = 0; f < frames; f++) {
            cairo_surface_t *s = begin_glass_image(W, H);
            cairo_set_source_rgb(cr, 1, 1, 1); cairo_paint(cr);
            cairo_scale(cr, SC, SC);
            if (!slide) isim_gfx_push_group();
            isim_gfx_glass_ground(0, 5, 140, 120, dark, bright, 14, 12);
            if (!slide) isim_gfx_pop_group(1 - f / 32.);
            double x = slide ? 39 + 2 * f / (double)SC : 20;
            isim_gfx_glass(x, 15, CW, CH, 20, NULL, dark);
            cairo_surface_flush(s);
            /* five points below the control. While it slides, its left part stays on the glass. */
            const uint32_t *row = (const uint32_t *)cairo_image_surface_get_data(s) + (15 + CH + 5) * SC * W + (int)lround((x + 10) * SC);
            for (int i = 0; i < (slide ? 35 * SC : SPAN); i++) {
                int v = row[i] & 255;
                if (f) { worst = MAX(worst, abs(v - last[i])); change = MAX(change, abs(v - first[i])); } else first[i] = v;
                last[i] = v;
            }
            finish_glass_surface(s);
        }
        printf("shadow on bright glass, %s, %s: %d codes of change, at most %d a frame\n", slide ? "control across" : "fade", dark ? "dark" : "light", change, worst);
        fflush(stdout);
        assert(change >= (dark ? 5 : 3) && worst <= 1);
    }
    screen_cr = NULL;
}

static void ISIM_GUEST_ABI erase_group(void *ctx, uint32_t *px, int w, int h, int stride, double x, double y, double sc) {
    (void)ctx; (void)x; (void)y; (void)sc;
    for (int j = 0; j < h; j++) memset(px + (size_t)j * stride, 0, (size_t)w * sizeof *px);
}

/* Exercise each exit on an opaque fill above a pane and on a second,
   newly drawn pane. Test before a subsequent push could clean anything up. */
static void glass_effect_groups(void) {
    enum { PLAIN, FAINT, FILTER, SHADOW, BLUR, MATRIX, FILTER_FAINT, SHADE, MASK, MASK_SHIFT, MASK_FULL, MASK_FAINT,
           STENCIL, TINT, HIDDEN, EMPTY_PARENT, COUNT, W = 144 };
    const double fill[] = { .6, .5, .3, 1 }, shadow[] = { 0, 0, 0, .4 };
    const double child[] = { 82, 21, 20, 20, 10 };
    for (int kind = 0; kind < COUNT; kind++) {
        cairo_surface_t *s = begin_glass_image(W, W);
        isim_gfx_glass_ground(0, 0, 60, 64, 1, NULL, 0, 0);
        cairo_rectangle(cr, 4, 3, 131, 87);
        cairo_clip(cr);
        if (kind == EMPTY_PARENT) isim_gfx_push_group();
        isim_gfx_push_group();
        isim_gfx_fill_rounded(10, 10, 40, 32, 0, fill);
        isim_gfx_glass(68, 6, 60, 60, 4, NULL, 4);
        assert(nested_part(child) == 1);
        double v[30] = { 0 };
        switch (kind) {
        case PLAIN: isim_gfx_pop_group(1); break;
        case FAINT: isim_gfx_pop_group(.5); break;
        case FILTER: case SHADOW: case BLUR: case MATRIX: case FILTER_FAINT:
            if (kind == SHADOW) { v[25] = .3; v[26] = 2; v[28] = 1; }
            if (kind == BLUR) v[20] = 3;
            if (kind == MATRIX) { v[0] = v[6] = v[12] = v[29] = 1; v[18] = .5; }
            isim_gfx_pop_group_filtered(v, kind == FILTER_FAINT ? .5 : 1, 0, 0, W, W);
            break;
        case SHADE: isim_gfx_pop_group_shaded(erase_group, NULL, 0, 1, 0, 0, W, W); break;
        case MASK: case MASK_SHIFT: case MASK_FULL: case MASK_FAINT:
            if (kind == MASK_SHIFT) cairo_translate(cr, 7, 0);
            isim_gfx_push_group();
            /* The mask's own pane covers both boxes but is never visible. */
            isim_gfx_glass_ground(0, 0, W, W, 0, NULL, 0, 0);
            isim_gfx_fill_rounded(0, 0, kind == MASK || kind == MASK_SHIFT ? 30 : W, W, 0, fill);
            isim_gfx_pop_group_masked(kind == MASK_FAINT ? .5 : 1);
            break;
        case STENCIL: isim_gfx_pop_group_shadow(shadow, 4, 0, 2); break;
        case TINT: isim_gfx_pop_group_tinted(fill, 1); break;
        case HIDDEN: isim_gfx_pop_group(0); break;
        case EMPTY_PARENT: isim_gfx_pop_group(.5); isim_gfx_pop_group(0); break;
        }
        for (int i = 0; i < glass_ground.covers; i++) assert(glass_ground.cover[i].group == s);
        for (int i = 0; i < glass_ground.n; i++) assert(glass_ground.pane[i].layer == 0);
        cairo_surface_flush(s);
        const uint32_t *px = (const uint32_t *)cairo_image_surface_get_data(s);
        for (int y = 11; y < 40; y += 12) for (int x = 11; x < 48; x += 8)
            assert(!!isim_host_on_glass(x, y, 1, 1) == ((px[y * W + x] >> 24) != 255));
        int intact = kind == PLAIN || kind == FILTER || kind == SHADOW || kind == MASK_FULL;
        /* A pane at half opacity gives a control half of the nested look. */
        int faint = kind == FAINT || kind == MASK_FAINT || kind == FILTER_FAINT;
        assert(nested_part(child) == (intact ? 1 : faint ? .5 : 0));
        if (faint)
            assert(isim_host_on_glass(82, 21, 20, 20));
        if (kind == HIDDEN || kind == EMPTY_PARENT || kind == STENCIL || kind == SHADE || kind == MASK || kind == MASK_SHIFT)
            assert(!isim_host_on_glass(82, 21, 20, 20));
        for (int i = 0; i < 64; i++) {
            isim_gfx_push_group();
            isim_gfx_fill_rounded(5, 45, 48, 10, 0, fill);
            isim_gfx_pop_group_filtered(v, .5, 5, 45, 48, 10);
            for (int j = 0; j < glass_ground.covers; j++) assert(glass_ground.cover[j].group == s);
            assert(isim_host_on_glass(12, 46, 4, 4));
            assert(nested_part(child) == (intact ? 1 : faint ? .5 : 0));
        }
        /* Replacing the second pane through a whole group cannot fill the
           history or evict the unrelated first pane. */
        for (int i = 0; i < 64; i++) {
            isim_gfx_push_group();
            isim_gfx_glass_ground(68, 6, 60, 60, 4, NULL, 0, 0);
            if (i & 1) isim_gfx_pop_group_filtered(NULL, 1, 0, 0, W, W); else isim_gfx_pop_group(1);
            assert(glass_ground.n == 2 && isim_host_on_glass(12, 46, 4, 4));
        }
        assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
        finish_glass_surface(s);
    }
}

/* Empty groups can have different clipped origins. A nearer opaque fill,
   even with the clipped colour of the gradient, blocks the signed sample. */
static void glass_stacked_backdrop(void) {
    enum { W = 240 };
    uint32_t direct[2][2];
    for (int depth = 1; depth <= 4; depth++) for (int faded = 0; faded < 3; faded++)
    for (int cover = 0; cover < 2; cover++) {
        if (cover && faded == 2) continue;
        cairo_surface_t *s = begin_glass_image(W, W);
        cairo_scale(cr, 2, 2);
        wide_fill((double[]){ -.16, .7, .9 }, 1, 120, 120);
        for (int j = 0; j < depth; j++) {
            cairo_rectangle(cr, 2 + j, 3 + j, 115 - 2 * j, 114 - 2 * j);
            cairo_clip(cr);
            isim_gfx_push_group();
            if (cover && j == 0) { cairo_set_source_rgb(cr, 0, .7, .9); cairo_paint(cr); }
        }
        isim_gfx_glass(15, 16, 90, 86, 17, NULL, 4);
        int half = faded == 1 ? 0 : faded == 2 ? depth - 1 : -1;
        for (int j = depth - 1; j >= 0; j--) isim_gfx_pop_group(j == half ? .5 : 1);
        cairo_surface_flush(s);
        uint32_t v = ((uint32_t *)cairo_image_surface_get_data(s))[120 * W + 120];
        if (faded == 2) {
            /* Applying half opacity before empty parents only changes
               rounding, even for the highlights that go beyond white. */
            for (int c = 0; c < 24; c += 8)
                assert(abs((int)(v >> c & 255) - (int)(direct[1][0] >> c & 255)) <= 1);
        } else {
            if (depth == 1) direct[faded][cover] = v;
            else assert(direct[faded][cover] == v);
            if (cover) assert(v != direct[faded][0]);
        }
        finish_glass_surface(s);
    }
}

/* At the depth limit the shadow stencil shares the original Cairo context.
   A stale pointer cannot hide the next group, even at the same address. */
static void glass_shadow_fallback(void) {
    const double fill[] = { 1, 1, 1, 1 }, invisible[] = { 0, 0, 0, 0 };
    cairo_surface_t *s = begin_glass_image(72, 72);
    for (int j = 0; j < 16; j++) isim_gfx_push_shadow_group(0, 0, 0);
    cairo_t *under = cr;
    isim_gfx_glass_ground(0, 0, 72, 72, 1, NULL, 0, 0);
    for (int j = 0; j < 8; j++) {
        isim_gfx_push_group();
        isim_gfx_fill_rounded(7, 6, 38, 38, 0, fill);
        isim_gfx_pop_group_filtered(NULL, 0, 0, 0, 72, 72);
        cairo_set_source_rgb(cr, 0, 0, 0);
        isim_gfx_push_shadow_group(0, 0, 0);
        assert(cr == under && isim_host_on_glass(12, 12, 3, 3));
        isim_gfx_glass_ground(48, 48, 18, 18, 1, NULL, 0, 0);
        isim_gfx_pop_shadow_group(invisible, 0, 0, 0);
        assert(glass_ground.n == 1 && !glass_ground.covers);
    }
    for (int j = 0; j < 16; j++) isim_gfx_pop_shadow_group(invisible, 0, 0, 0);
    assert(cr == screen_cr && !cairo_status(cr));
    finish_glass_surface(s);
}

static int stress(void) {
    glass_shadow_fallback();
    glass_effect_groups();
    glass_stacked_backdrop();
    glass_edge_response();
    glass_clear_light();
    glass_rounded_backing();
    glass_spread_order();
    glass_sampled_backdrop();
    glass_source_colour();
    glass_group_colour();
    glass_colour_ink();
    nested_glass();
    nested_stripes();
    nested_amount();
    nested_sweeps();
    nested_shadows();
    spacing_bounds();
    edge_light();
    edge_colour();
    glass_light_grid();
    glass_glint_angle();
    glass_rim_return();
    glass_reflected_light();
    glass_side_light();
    material_edges();
    material_partial_blocks();
    material_tone_order();
    narrow_material();
    beyond_colour();
    light_below_zero();
    light_tint();
    dark_tint();
    wide_backdrop();
    tint_fade();
    partial_redraw();
    srand(8);
    for (int k = 0; k < 85; k++) {
        cairo_surface_t *s = cairo_image_surface_create(k % 3 ? CAIRO_FORMAT_ARGB32 : CAIRO_FORMAT_A8,
                                                        (k % 6) * 70 + 1, (k % 9) * 32 + 1);
        screen_cr = cairo_create(s);
        cairo_set_source_rgba(cr, .25, .35, .45, .54);
        cairo_paint(cr);
        cairo_translate(cr, k % 3 - 5, k % 9 + 11);
        cairo_scale(cr, .25 + k % 6, .20 + k % 5);
        if (k % 4 == 2)
            cairo_rotate(cr, .17);
        if (k % 4 == 3)
            cairo_scale(cr, -1, 1);
        int n = 1 + k % 6;
        double tints[24], shapes[30];
        int pressed[6];
        for (int i = 0; i < 5 * n; i++)
            shapes[i] = (i % 5 < 2 ? rand() % 300 - 125 : rand() % 150);
        for (int i = 0; i < n * 4; i++)
            tints[i] = (rand() % 130) / 129.;
        for (int i = 0; i < n; i++)
            pressed[i] = (i + k) % 2;
        if (k % 5 == 1) {
            cairo_arc(cr, 10, 20, 50, 0, 2 * M_PI);
            cairo_clip(cr);
        }
        if (k % 5 == 2)
            cairo_push_group(cr);
        isim_gfx_glass_shapes(n, shapes, tints, pressed, k % 16, k % 16);
        if (k % 2 == 0)
            isim_gfx_backdrop_blur(0, 0, 40, 60, 12, 27);
        if (k % 5 == 2) {
            cairo_pop_group_to_source(cr);
            cairo_paint(cr);
        }
        assert(!cairo_status(cr));
        finish_glass_surface(s);
    }
    puts("image, A8, rotate, flip, clip, group, tiny + merged controls OK");
    return 0;
}

/* Regular glass, 152 x 150 pt, over black that ends 14 pt above and below it, where the page begins (it lights the rim), as
   measured on an iPhone with iOS 27.3.1: a narrow light rim, then
   almost the body's own tone. A wide dark band, a flat fill and an edge of any hue but the page's all fail. */
static void measured_edge(void) {
    enum { W = 600, H = 810, left = 72, top = 180, wide = 456, high = 450, flat = left + 2 * wide / 5, bent = left + wide / 4 };      /* clear of the corner's reach (1.53 radii), and just inside it */
    static const struct { int dark; uint32_t page; int body, rim, inside; } phone[] = {
        /* the body's tone, how much lighter the rim's outermost pixel is, and the glass 3 pt in */
        { 0, 0xfff2f2f7, 136, 119, 4 }, { 1, 0xff000000, 32, 53, 4 },
    };
    for (size_t i = 0; i < sizeof phone / sizeof *phone; i++) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        for (int k = 0; k < W * H; k++) px[k] = k / W < top - 42 || k / W >= top + high + 42 ? phone[i].page : 0xff000000;
        cairo_surface_mark_dirty(s);
        screen_cr = cairo_create(s);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(left / 3., top / 3., wide / 3., high / 3., 28, NULL, phone[i].dark);
        cairo_surface_flush(s);
        for (int at = 0; at < 4; at++) {
            int side = at & 1, column = at & 2 ? bent : flat, first = side ? top + high - 1 : top, in = side ? -1 : 1, body = 0, rim = 0, inside = 0;
            /* the hue asked for, as far as a channel can show it */
#define TONE(y, hue) ({ uint32_t p = px[(y) * W + column]; int r = p >> 16 & 255, g = p >> 8 & 255, b = p & 255; \
                        assert(abs(r - g) <= 4 && abs(b - MIN(255, g + (hue))) <= 4); g; })
            for (int k = -4; k <= 4; k++) body += TONE(top + high / 2 + k, 0);
            for (int k = 6; k <= 12; k++) inside += TONE(first + in * k, 0);
            rim = TONE(first, (int)(phone[i].page & 255) - (int)(phone[i].page >> 8 & 255)); body /= 9; inside /= 7;
#undef TONE
            printf("%s glass, %s, %s: body %d, rim %+d, 3 pt in %+d\n", phone[i].dark ? "dark" : "light", side ? "bottom" : "top", at & 2 ? "near the corner" : "straight", body, rim - body, inside - body);
            fflush(stdout);
            assert(abs(body - phone[i].body) <= 4);
            /* inside the corner's reach the edge starts to curve away, so that the outermost row is only partly glass (phone_panes) */
            assert(rim - body > phone[i].rim * (at & 2 ? .3 : .75) && rim - body < phone[i].rim * (at & 2 ? 1 : 1.25));
            assert(abs(inside - body - phone[i].inside) <= 6);
        }
        finish_glass_surface(s);
    }
}

/* Where the light on the edge comes from, as measured on an iPhone with iOS 27.3.1: a quarter of the glass's shorter side away.
   A blue card 22 pt above a button does not colour it, but one 26 pt above a tall pane colours that. */
static void edge_reach(void) {
    enum { W = 480, H = 720, card = 120 };
    static const struct { double height, gap; int coloured; } glass[] = { { 34, 22, 0 }, { 42, 22, 0 }, { 34, 4, 1 }, { 152, 26, 1 }, { 152, 60, 0 } };
    for (size_t i = 0; i < sizeof glass / sizeof *glass; i++) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        for (int k = 0; k < W * H; k++) px[k] = k / W < card ? 0xff5e82ff : 0xff000000;
        cairo_surface_mark_dirty(s);
        screen_cr = cairo_create(s);
        cairo_scale(cr, 3, 3);
        double top = card / 3 + glass[i].gap;
        isim_gfx_glass(10, top, 140, glass[i].height, dmin(28, glass[i].height / 2), NULL, 1);
        cairo_surface_flush(s);
        uint32_t p = px[(int)(top * 3) * W + W / 2];
        int more = (int)(p & 255) - (int)(p >> 16 & 255);
        printf("%.0f pt glass %.0f pt below a blue card: its edge is %d bluer\n", glass[i].height, glass[i].gap, more);
        fflush(stdout);
        assert(glass[i].coloured ? more > 25 : more < 8);
        finish_glass_surface(s);
    }
}
/* The line around regular glass, against the background, as measured on an iPhone with iOS 27.3.1 on many shapes. At the sides
   it deepens each channel by itself; in dark mode it is far darker over something bright, the more so the larger the glass.
   At the middle of the top and bottom there is an eighth of it in light mode and none in dark mode.
   Towards either end, even before the corner, the line grows darker in both modes. */
static void edge_line(void) {
    enum { W = 1200, H = 720 };
    static const struct { int dark, size; uint32_t page; double side[3], top; } line[] = {
        { 0, 44, 0xff4080c0, { .24, .40, .55 }, .92 }, { 0, 150, 0xff4080c0, { .24, .40, .55 }, .92 },
        { 0, 150, 0xffffffff, { .69, .69, .69 }, .96 }, { 1, 44, 0xff4080c0, { .24, .40, .55 }, 1 },
        { 1, 150, 0xffffffff, { .18, .18, .18 }, 1 },
        { 1, 44, 0xffec9080, { .65, .43, .39 }, 1 }, { 1, 150, 0xffec9080, { .39, .25, .22 }, 1 },
    };
    for (size_t i = 0; i < sizeof line / sizeof *line; i++) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        for (int k = 0; k < W * H; k++) px[k] = line[i].page;
        cairo_surface_mark_dirty(s);
        screen_cr = cairo_create(s);
        cairo_scale(cr, 3, 3);
        int size = line[i].size, y = 120 - size / 2;
        isim_gfx_glass(50, y, 300, size, dmin(28, size / 2), NULL, line[i].dark);
        cairo_surface_flush(s);
        uint32_t side = px[360 * W + 149], beside = px[360 * W + 146], top = px[(y * 3 - 1) * W + 600], above = px[(y * 3 - 4) * W + 600];
        if (line[i].page == 0xffffffff) {
            /* 70% of the half-width, on both sides. Compare against the shadow just outside the line. */
            for (int x = 285; x <= 915; x += 630) {
                double ratio = (double)(px[(y * 3 - 1) * W + x] & 255) / (px[(y * 3 - 4) * W + x] & 255);
                assert(fabs(ratio - (line[i].dark ? .97 : .91)) < .015);
            }
        }
        for (int c = 0; c < 3; c++) {
            int shift = 16 - 8 * c;
            double got = (double)(side >> shift & 255) / (beside >> shift & 255), up = (double)(top >> shift & 255) / (above >> shift & 255);
            printf("%s %d pt, channel %d: side %.2f, top %.2f\n", line[i].dark ? "dark" : "light", size, c, got, up); fflush(stdout);
            assert(fabs(got - line[i].side[c]) < .05 && fabs(up - line[i].top) < .03);
        }
        finish_glass_surface(s);
    }
}
/* The highlight on clear glass, as measured on an iPhone with iOS 27.3.1: a channel that is brighter below gets more of it,
   and the pixels the edge runs through are mixed before the light is cut off at white. */
static void clear_rim(void) {
    enum { W = 1200, H = 480 };
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
    uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
    for (int k = 0; k < W * H; k++) px[k] = 0xff3060c0;
    cairo_surface_mark_dirty(s);
    screen_cr = cairo_create(s);
    cairo_scale(cr, 3, 3);
    double shape[] = { 50, 40 + 1 / 6., 300, 80, 28 };
    isim_gfx_glass_shapes(1, shape, NULL, NULL, 0, 2);
    cairo_surface_flush(s);
    uint32_t half = px[120 * W + 600], first = px[121 * W + 600], inner = px[126 * W + 600];
    int red = (int)(first >> 16 & 255) - (int)(inner >> 16 & 255), green = (int)(first >> 8 & 255) - (int)(inner >> 8 & 255);
    printf("clear rim: edge pixel %08x, first %08x, inside %08x\n", half, first, inner); fflush(stdout);
    assert(red > 60 && green > red + 8);
    assert((half & 255) > (192 + 255) / 2 + 4);      /* white itself would stop there */
    finish_glass_surface(s);
}
/* Clear glass with a tint: on iOS 27.3.1 the middle channels still
   pick up around six levels 4.5 points inside a horizontal edge. A bright
   channel runs out of headroom before the others, and the glow dies away
   around the corner much sooner than the narrow highlight. */
static void clear_tint_light(void) {
    const double tint[] = { .90, .56, .16, 1 }, around[3] = { 0 };
    const struct glass_shape s = { .tint = tint, .tinted = 1 };
    const struct glass_style style = { 0 };
    for (int dark = 0; dark < 2; dark++) {
        double lift[4][3];
        for (int i = 0; i < 4; i++) {
            double depth = (double[]){ .5, 2, 4.5, 2 }[i];
            double g[4] = { tint[2], tint[1], tint[0], 1 };
            glass_bevel(g, depth, i == 3 ? .5 : 1, 1, dark, &s, &style, around, 0, 0, 1, 3, 0, 0);
            for (int c = 0; c < 3; c++) lift[i][c] = 255 * (g[c] - tint[2 - c]);
            assert(g[3] == 1);
        }
        assert(lift[0][0] > 60 && lift[0][1] > 90);
        assert(lift[1][1] > 18 && lift[1][2] > 6 && lift[1][2] < 12);
        assert(lift[2][1] > 4 && lift[2][1] < 8);
        assert(lift[3][1] < 2);
    }
}

/* The tint and the backdrop each light their own edge. Where neither clips, a half tint
   is their midpoint in premultiplied BGRA, even across a change in colour or opacity. */
static void clear_tint_mix(void) {
    enum { W = 180, H = 144 };
    uint32_t px[3][W * H];
    double tints[][4] = { { .12, .56, .70, 1 }, { .85, .24, .15, 1 } };
    const int flags[] = { 6, 7, 6 | 8, 7 | 8 };     /* clear, without shadow, resting or pressed */
    for (int f = 0; f < 4; f++) for (int translucent = 0; translucent < 2; translucent++)
        for (int t = 0; t < 2; t++) {
            for (int a = 0; a <= 2; a++) {
                for (int i = 0; i < W * H; i++) {
                    int left = i % W < W / 2;
                    px[a][i] = translucent ? (left ? 0x40102004 : 0x20050810) : (left ? 0xff10604c : 0xff60288a);
                }
                cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px[a], CAIRO_FORMAT_ARGB32, W, H, W * 4);
                screen_cr = cairo_create(s);
                cairo_scale(cr, 3, 3);
                tints[t][3] = a / 2.;
                isim_gfx_glass(4, 4, 52, 40, 10, a ? tints[t] : NULL, flags[f]);
                cairo_surface_flush(s);
                finish_glass_surface(s);
            }
            /* From 1.5 pt inside the upper edge, past the glow and into the body. */
            for (int y = 16; y < 44; y++) for (int x = 60; x <= 120; x++)
                for (int c = 0; c < 32; c += 8) {
                    int k = y * W + x, plain = px[0][k] >> c & 255, half = px[1][k] >> c & 255, full = px[2][k] >> c & 255;
                    assert(abs(2 * half - plain - full) <= 2);
                }
        }
}

/* A fractional edge on transparent black can only be as bright as its alpha,
   including the bright rim of a pale tint at high display scales. */
static void clear_tint_edge_alpha(void) {
    enum { W = 64 };
    for (int scale = 1; scale <= 3; scale++) for (int dark = 0; dark <= 1; dark++) {
        cairo_surface_t *s = begin_glass_image(W, W);
        cairo_translate(cr, 4.125, 4.125);
        cairo_scale(cr, scale, scale);
        isim_gfx_glass(0, 0, 54. / scale, 54. / scale, 15. / scale, (double[]){ 1, 1, 1, .75 }, 6 | dark);
        cairo_surface_flush(s);
        const uint32_t *px = (const uint32_t *)cairo_image_surface_get_data(s);
        assert(px[4 * W + 27] >> 24 && px[4 * W + 27] >> 24 < 255);
        for (int i = 0; i < W * W; i++) for (int c = 0; c < 24; c += 8)
            assert((px[i] >> c & 255) <= (px[i] >> 24));
        glass_ground_clear();
        finish_glass_surface(s);
    }
}

/* Glass over red can take red above white. Dark regular glass over
   yellow can take blue below black. Translucent black and white fills
   reveal those colours. A faint tint must preserve them, and a stronger
   one that brings them back into range must not count them twice. */
static void tint_past(int flags, int white, double red) {
    enum { W = 84, MID = W * (W / 2) + W / 2 };
    const double alpha[] = { 0, 1e-6, .5, 1 };
    int body[4], ink[4], shift = white ? 0 : 16;
    for (int i = 0; i < 4; i++) {
        cairo_surface_t *s = begin_glass_image(W, W);
        cairo_set_source_rgb(cr, 1, white, 0); cairo_paint(cr);
        const double tint[] = { red, .55, .95, alpha[i] };
        isim_gfx_glass(6, 6, W - 12, W - 12, 8, i ? tint : NULL, flags);
        uint32_t *px = glass_pixels(s);
        body[i] = px[MID] >> shift & 255;
        cairo_rectangle(cr, 32, 32, 20, 20);
        fill_exact((double[]){ white, white, white, .25 }, 0);
        cairo_surface_flush(s);
        ink[i] = px[MID] >> shift & 255;
        glass_ground_clear();
        finish_glass_surface(s);
    }
    assert(abs(body[1] - body[0]) <= 1 && abs(ink[1] - ink[0]) <= 1);
    assert(abs(2 * ink[2] - ink[0] - ink[3]) <= 2);
    assert(fabs(.75 * body[2] + .25 * 255 * white - ink[2]) <= 1);
}

/* The first and only pixel in this clip looks about 26 points to its
   right. Clear glass takes the refracted sample alone, independent of the
   diffuse backdrop or any earlier pixel in the row. */
static void clear_single_tap(void) {
    enum { W = 360, X = 10, Y = 180 };
    const uint32_t stripe = 0xff456789, page[] = { stripe, 0xff000000, 0xffffffff };
    uint32_t expected = 0;
    for (int i = 0; i < 3; i++) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, W);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        for (int k = 0; k < W * W; k++) px[k] = k % W >= 72 && k % W < 108 ? stripe : page[i];
        cairo_surface_mark_dirty(s);
        screen_cr = cairo_create(s);
        cairo_rectangle(cr, X, Y, 1, 1);
        cairo_clip(cr);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(0, 0, W / 3, W / 3, 22, NULL, 2);
        cairo_surface_flush(s);
        if (!i) expected = px[Y * W + X];
        assert(expected != stripe && px[Y * W + X] == expected);
        assert(px[Y * W + X - 1] == page[i] && px[Y * W + X + 1] == page[i]);
        finish_glass_surface(s);
    }
}

/* Near the diagonal the depth of a clear lens follows the round outline. At these three radii
   the diagonal samples just inside the rim look about 36 points in, on both sides. */
static void clear_corners(void) {
    enum { W = 360 };
    for (int r = 16; r <= 32; r += 8) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, W);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        for (int i = 0; i < W * W; i++) {
            int x = i % W, inset = x < W / 2 ? x : W - 1 - x;
            px[i] = inset >= 35 * 3 && inset < 38 * 3 ? 0xffffffff : 0xff000000;
        }
        cairo_surface_mark_dirty(s);
        screen_cr = cairo_create(s);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(0, 0, W / 3, W / 3, r, NULL, 2);
        cairo_surface_flush(s);
        for (int k = 0; k < 4; k++) {
            int x = k & 1 ? W - r : r - 1, y = k & 2 ? W - r : r - 1;
            assert((px[y * W + x] & 255) > 220);
        }
        finish_glass_surface(s);
    }
}
/* The shadow under regular glass, in thousandths of the background, as measured on an iPhone with iOS 27.3.1: it lies 8 points
   lower, faint and nearly sharp under a control, wide and dark under a panel. */
static void edge_shadow(void) {
    enum { W = 1200, H = 840 };
    static const struct { int dark, size, below[4], above; } shadow[] = {      /* 3, 8, 12 and 18 pt below, 3 pt above */
        { 0, 44, { 10, 5, 0, 0 }, 0 }, { 1, 44, { 10, 5, 0, 0 }, 0 }, { 0, 78, { 22, 13, 4, 0 }, 0 }, { 1, 78, { 29, 18, 7, 0 }, 0 },
        { 0, 90, { 31, 20, 10, 3 }, 3 }, { 1, 90, { 44, 29, 17, 5 }, 2 }, { 0, 151, { 70, 55, 44, 28 }, 29 }, { 1, 151, { 104, 84, 68, 45 }, 43 },
    };
    for (size_t i = 0; i < sizeof shadow / sizeof *shadow; i++) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        for (int k = 0; k < W * H; k++) px[k] = 0xffc8c8c8;
        cairo_surface_mark_dirty(s);
        screen_cr = cairo_create(s);
        cairo_scale(cr, 3, 3);
        int size = shadow[i].size, y = 130 - size / 2, end = 3 * (y + size);
        isim_gfx_glass(50, y, 300, size, dmin(28, size / 2), NULL, shadow[i].dark);
        cairo_surface_flush(s);
        printf("%s %d pt, shadow:", shadow[i].dark ? "dark" : "light", size);
#define SHADE(row) (1000 - 1000 * (int)(px[(row) * W + 600] & 255) / 200)
        for (int k = 0; k < 4; k++) {
            int row = end + 3 * (int[]){ 3, 8, 12, 18 }[k] - 2, got = SHADE(row);
            printf(" %d", got); fflush(stdout);
            assert(abs(got - shadow[i].below[k]) <= 7);
        }
        printf(", above %d\n", SHADE(3 * y - 8)); fflush(stdout);
        assert(abs(SHADE(3 * y - 8) - shadow[i].above) <= 7);
#undef SHADE
        finish_glass_surface(s);
    }
}
/* A small control on very bright glass removes light before clipping to
   the display range. An opaque repaint or a later pane hides that excess.
   A redraw clipped entirely to the outer shadow must agree as well. */
static void shadow_highlights(void) {
    enum { FLAT, BRIGHT, CLIP, COVER, LATER };
    for (int sc = 1; sc <= 3; sc++) {
        int w = 172 * sc;
        uint32_t result[5];
        for (int pass = FLAT; pass <= LATER; pass++) {
            cairo_surface_t *s = begin_glass_image(w, w);
            glass_ground_clear();
            cairo_scale(cr, sc, sc);
            cairo_set_source_rgb(cr, .50, .75, 1);
            cairo_paint(cr);
            const float extra[] = { .04f, 0, 0 };
            isim_gfx_glass_ground(0, 0, 172, 172, 0, pass != FLAT ? extra : NULL, 1, 1);
            if (pass == COVER)
                isim_gfx_fill_rounded(70, 113, 32, 18, 0, (double[]){ .50, .75, 1, 1 });
            if (pass == LATER) isim_gfx_glass_ground(70, 113, 32, 18, 0, NULL, 0, 0);
            if (pass == CLIP) {
                cairo_rectangle(cr, 80, 114, 12, 4);
                cairo_clip(cr);
            }
            isim_gfx_glass(37, 36, 98, 76, 16, NULL, 0);
            uint32_t *px = glass_pixels(s);
            result[pass] = px[115 * sc * w + 86 * sc];
            if (pass == CLIP) assert((px[118 * sc * w + 86 * sc] & 255) == 255);
            assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
            glass_ground_clear();
            finish_glass_surface(s);
        }
        assert((result[FLAT] & 255) < 253 && (result[BRIGHT] & 255) == 255);
        assert((result[BRIGHT] >> 8) == (result[FLAT] >> 8));
        assert(result[CLIP] == result[BRIGHT]);
        assert((result[COVER] & 255) == (result[FLAT] & 255));
        assert(result[LATER] == result[FLAT]);
    }
}

/* Dark glass has a noticeable upright band only on large panes. Its
   inside end must meet the untreated body without a step in brightness. */
static void bevel_falloff(void) {
    const struct glass_style style = { 0 };
    const double around[3] = { .45, .30, .10 };
    for (int large = 0; large <= 1; large++) {
        struct glass_shape s = { .large = 1, .sides = 1, .wall = large ? .55 : 0 };
        glass_tones(&s, large ? 160 : 96, 1);
        double last = 0;
        for (int i = 0; i <= 70; i++) {
            double c[4] = { .93, .52, .23, 1 };
            glass_bevel(c, 2 + i * .1, 0, 0, 1, &s, &style, around, .38, 1, 1, 3, 0, 0);
            if (!large) assert(fabs(.93 - c[0]) < .001);
            else if (!i) assert(c[0] < .925);
            if (i) assert(fabs(c[0] - last) < 1. / 255);
            assert(c[3] == 1 && c[0] > c[1] && c[1] > c[2] && c[2] > 0);
            last = c[0];
        }
        assert(fabs(last - .93) < 1e-4);
    }
}

/* At a half-pixel offset TOP+3 is exactly one point inside. The narrow
   reflection should end there, leaving just the smooth inner glow. */
static void rim_end(void) {
    enum { TOP = 30 };
    const double blue[] = { 0, 140 / 255., 1, 1 };
    const struct { int flags; const double *tint; } cases[] = {
        { 2, NULL }, { 3, NULL }, { 0, NULL }, { 0, blue }, { 1, blue },
    };
    for (size_t k = 0; k < G_N_ELEMENTS(cases); k++) {
        int flags = cases[k].flags, clear = flags & 2, w = clear ? 264 : 480;
        cairo_surface_t *s = begin_glass_image(w, clear ? 192 : 480);
        glass_ground_clear();
        cairo_set_source_rgb(cr, .19, .38, .75);
        cairo_paint(cr);
        cairo_scale(cr, 3, 3);
        if (clear) isim_gfx_glass(8, (TOP + .5) / 3, 72, 44, 14, NULL, flags);
        else isim_gfx_glass(10, (TOP + .5) / 3, 140, 120, 18, cases[k].tint, flags);
        uint32_t *edge = glass_pixels(s) + TOP * w + w / 2;
        int green[6];
        for (int i = 0; i < 6; i++) green[i] = edge[i * w] >> 8 & 255;
        assert(green[1] > green[2] && green[2] - green[3] > (clear ? 20 : 10));
        if (clear) {
            assert(green[3] > green[4] && green[3] - green[4] <= 8);
            /* Early iOS 27 flattens the last step in dark mode. */
            if ((flags & 1) && glass_style().extra_edge) assert(green[4] == green[5]);
            else assert(green[4] > green[5]);
        } else {
            assert(green[3] >= green[4] && green[3] - green[4] <= 5);
            /* A saturated tint keeps headroom before the 50% edge mix. */
            if (cases[k].tint) assert((edge[0] & 255) > (191 + 255) / 2 + 12);
        }
        assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
        glass_ground_clear();
        finish_glass_surface(s);
    }
}

/* A clip changes the source rectangle but must not move the gradient's
   sampling grid. The red channel crosses zero along this clear rim. */
static void wide_rim_clip(void) {
    enum { W = 512, H = 240, Y = 48 };
    const double geom[] = { 0, 0, 256, 0 }, locs[] = { 0, 1 };
    const double stops[] = { -.18, .69, .91, 1, .22, .69, .91, 1 };
    const int rect[][4] = { { 0, 0, W, H }, { 65, Y, 364, 1 }, { 144, Y - 3, 1, 36 }, { 24, Y - 1, 76, 48 } };
    uint32_t *full = malloc(W * H * sizeof *full);
    assert(full);
    for (size_t i = 0; i < sizeof rect / sizeof *rect; i++) {
        cairo_surface_t *s = begin_glass_image(W, H);
        glass_ground_clear();
        cairo_scale(cr, 2, 2);
        cairo_rectangle(cr, 0, 0, 256, 120);
        isim_path_gradient(0, 0, geom, 2, locs, stops, 1, 0, NULL);
        cairo_new_path(cr);
        cairo_rectangle(cr, .5 * rect[i][0], .5 * rect[i][1], .5 * rect[i][2], .5 * rect[i][3]);
        cairo_clip(cr);
        isim_gfx_glass(16.25, 24.25, 223.5, 72, 28, NULL, 2);
        cairo_surface_flush(s);
        assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        if (!i) memcpy(full, px, W * H * sizeof *full);
        else for (int y = rect[i][1]; y < rect[i][1] + rect[i][3]; y++)
            for (int x = rect[i][0]; x < rect[i][0] + rect[i][2]; x++)
                assert(full[y * W + x] == px[y * W + x]);
        glass_ground_clear();
        finish_glass_surface(s);
    }
    free(full);
}

/* On a phone a 44-point dark capsule over black starts near 19 at
   quarter coverage and near 60 at three quarters. The two edges have
   opposite phases. Their narrow line gives way to the glow after a point. */
static void compact_coverage(void) {
    enum { W = 582, H = 210, T = 36, B = T + 3 * 44 };
    const int phone[][5] = { { 60, 83, 67, 45, 43 }, { 19, 93, 75, 57, 44 } };
    /* Regression baseline for the earlier preset, which adds a second shade.
       Only the unshaded profile above comes from the iOS 27.3.1 capture. */
    const int shaded[][5] = { { 57, 78, 60, 39, 35 }, { 18, 88, 69, 49, 35 } };
    int os = isim_os_version();
    const int (*expected)[5] = os >= 270000 && os < 270301 ? shaded : phone;
    for (int phase = 0; phase < 2; phase++) {
        cairo_surface_t *s = begin_glass_image(W, H);
        glass_ground_clear();
        cairo_set_source_rgb(cr, 0, 0, 0);
        cairo_paint(cr);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(12, (T + .25 + .5 * phase) / 3, W / 3 - 24, 44, 22, NULL, 1);
        uint32_t *px = glass_pixels(s);
        for (int side = 0; side < 2; side++) for (int i = 0; i < 5; i++) {
            int y = side ? B - i : T + i;
            uint32_t p = px[y * W + W / 2];
            assert((p >> 24) == 255);
            for (int c = 0; c < 3; c++)
                assert(abs((int)(p >> (8 * c) & 255) - expected[phase ^ side][i]) <= 3);
        }
        assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
        glass_ground_clear();
        finish_glass_surface(s);
    }
}

/* A large dark pane scatters more color than a compact control. On a
   ramp with headroom in every channel this must not cost brightness. */
static void scatter_luma(void) {
    struct glass_shape control = { 0 }, panel = { .large = 1, .centred = 1 };
    const struct glass_style style = { 0 };
    const double around[3] = { 0 };
    glass_tones(&control, 54, 1);
    glass_tones(&panel, 148, 1);
    double previous = 0;
    for (int i = 0; i <= 64; i++) {
        double q = i / 200., small[] = { .35 + q, .18 + q, .09 + q, 1 }, large[4];
        memcpy(large, small, sizeof small);
        glass_bevel(small, 2, 1, 0, 1, &control, &style, around, 0, 0, 1, 3, 0, 0);
        glass_bevel(large, 2, 1, 0, 1, &panel, &style, around, 0, 0, 1, 3, 0, 0);
        double luma = glass_luma(large);
        assert(luma + 1e-8 >= glass_luma(small));
        assert(large[0] - large[2] > small[0] - small[2]);
        if (i) assert(luma > previous && luma - previous < .007);
        previous = luma;
    }
}

/* Two points inside regular glass the narrow rim has ended. On the phone the soft light
   still favours brighter channels, until they run out of headroom. It also lifts black
   in dark mode. A white overlay would lift every channel equally. */
static void regular_glow(void) {
    const struct glass_style style = { 0 };
    const double around[3] = { 0 };
    for (int dark = 0; dark < 2; dark++) {
        struct glass_shape s = { 0 };
        glass_tones(&s, 50, dark);
        double full[4] = { .98, .68, .23, 1 }, half[4] = { .49, .34, .115, .5 };
        glass_bevel(full, 2, 1, 0, dark, &s, &style, around, 0, 0, 1, 3, 0, 0);
        glass_bevel(half, 2, 1, 0, dark, &s, &style, around, 0, 0, 1, 3, 0, 0);
        assert(full[3] == 1 && half[3] == .5);
        for (int c = 0; c < 3; c++) assert(fabs(2 * half[c] - full[c]) < 1e-9);
        double mid = full[1] - .68;
        assert(mid > full[2] - .23 + .01 && mid > full[0] - .98 + .01 && full[0] >= .98);
        if (dark) {
            double black[4] = { .125, .125, .125, 1 };
            glass_bevel(black, 2, 1, 0, dark, &s, &style, around, 0, 0, 1, 3, 0, 0);
            assert(black[0] > .14 && black[0] < .165 && black[0] == black[1] && black[1] == black[2]);
        }
    }
}

/* How that light goes around a corner: most where the edge is level, and still some of it on the slopes. */
static void edge_wraps(void) {
    const struct glass_shape small = { 0 }, large = { .large = 1 };
    const struct glass_style style = { 0 };
    const double black[3] = { 0 };
    double at[3], g[4];
    for (int i = 0; i < 3; i++) {
        double plain[4] = { 0, 0, 0, 1 }, glow = .056 * pow((double[]){ 1, .5, 0 }[i], 3) * pow(1 - .3 / 9, 3);
        memcpy(g, plain, sizeof g);
        glass_bevel(g, .3, (double[]){ 1, .5, 0 }[i], 0, 1, &small, &style, black, 0, 0, 1, 1, 0, 0);
        at[i] = g[1] - glow;
    }
    assert(at[0] > .15 && at[1] > .18 * at[0] && at[1] < .35 * at[0] && at[2] < .001);
    /* on a large pane it fades towards the sides */
    double middle[4] = { 0, 0, 0, 1 }, end[4] = { 0, 0, 0, 1 };
    glass_bevel(middle, .3, 1, 0, 1, &large, &style, black, 0, 0, 1, 1, 0, 0); glass_bevel(end, .3, 1, 0, 1, &large, &style, black, 0, .8, 1, 1, 0, 0);
    assert(middle[1] > 1.3 * end[1] && end[1] > .1);
}

/* Glass and materials in a view with an opacity are over what is behind that view: each pixel is the backdrop's and the
   plain glass's, mixed by the opacity. Its own content counts too, and nothing else in the group changes. */
static uint32_t *faded(int groups, double alpha, int kind, int flags) {
    enum { W = 510, H = 480 };
    uint32_t *px = malloc(W * H * sizeof *px);
    assert(px);
    for (int i = 0; i < W * H; i++) px[i] = i % W / 30 % 2 ? 0xff2060f0 : 0xfff0a030;
    cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, W, H, W * 4);
    screen_cr = cairo_create(s);
    cairo_scale(cr, 3, 3);
    const double tone[] = { .1, 1, .8, 0, 0 };
    /* a clip gives the groups surfaces of their own size and place */
    if (groups) { cairo_rectangle(cr, 3, 2, 164, 156); cairo_clip(cr); }
    for (int i = 0; i < groups; i++) isim_gfx_push_group();
    if (kind == 0) isim_gfx_glass(48, 48, 70, 50, 14, NULL, flags);
    else if (kind == 1) isim_gfx_backdrop_blur(48, 48, 70, 50, 14, 6);
    else isim_gfx_backdrop_tone(48, 48, 70, 50, 14, 4, tone);
    for (int i = 0; i < groups; i++) isim_gfx_pop_group(i ? 1 : alpha);
    finish_glass_surface(s);
    return px;
}
static void faded_glass(void) {
    enum { W = 510, H = 480 };
    for (int kind = 0; kind < 6; kind++) {
        int what = kind < 4 ? 0 : kind - 3, flags = kind < 4 ? kind : 0;
        uint32_t *plain = faded(0, 1, what, flags);
        for (int groups = 1; groups < 4; groups++) {
            uint32_t *some = faded(groups, .25, what, flags);
            for (int y = 6; y < 474; y++)
                for (int x = 9; x < 501; x++) {
                    uint32_t bg = x / 30 % 2 ? 0xff2060f0 : 0xfff0a030, a = plain[y * W + x], b = some[y * W + x];
                    for (int c = 0; c < 32; c += 8) {
                        double want = .75 * (bg >> c & 255) + .25 * (a >> c & 255);
                        assert(fabs(want - (b >> c & 255)) <= 2.5);
                    }
                }
            free(some);
        }
        free(plain);
    }
}

/* Only the backdrop left of the crop changes. It must still reach the first column of the group. */
static void cropped_group_backdrop(void) {
    enum { W = 256, H = 180, X = 128, Y = 82 };
    enum { GLASS, BLUR, OBLIQUE };
    uint32_t page[W * H], full[W * H], edge[2];
    for (int kind = GLASS; kind <= OBLIQUE; kind++) {
        int cw = kind == OBLIQUE ? W - X : 16, ch = kind == OBLIQUE ? H - Y : 16;
        for (int white = 0; white <= 1; white++) for (int clipped = 0; clipped <= 1; clipped++) {
            cairo_surface_t *s = begin_glass_image(W, H);
            isim_frame_begin();
            if (kind == OBLIQUE) {
                /* Include the shadow over a translucent ramp. Turning the pane back
                   must not blend the backdrop into itself when the group is cropped. */
                uint32_t *bg = glass_pixels(s);
                for (int i = 0; i < W * H; i++) bg[i] = (uint32_t)(i % W) << 24;
                cairo_surface_mark_dirty(s);
            }
            cairo_set_source_rgb(cr, white, white, white);
            cairo_rectangle(cr, 0, 0, X, H);
            cairo_fill(cr);
            memcpy(page, glass_pixels(s), sizeof page);
            if (clipped) { cairo_rectangle(cr, X, Y, cw, ch); cairo_clip(cr); }
            isim_gfx_push_group();
            if (kind == OBLIQUE) {
                /* Keep the draw clip the same on both group surfaces. */
                cairo_rectangle(cr, X, Y, cw, ch); cairo_clip(cr);
                cairo_translate(cr, W / 2, H / 2);
                cairo_rotate(cr, .19);
                cairo_translate(cr, -W / 2, -H / 2);
            }
            if (kind == BLUR) isim_gfx_backdrop_blur(8, 8, 240, 164, 22, 8);
            else isim_gfx_glass(8, 8, 240, 164, 22, NULL, 0);
            assert(!memcmp(page, glass_pixels(s), sizeof page));
            isim_gfx_pop_group(.5);
            uint32_t *px = glass_pixels(s);
            if (!clipped) memcpy(full, px, sizeof full);
            else {
                edge[white] = px[H / 2 * W + X];
                for (int i = 0; i < W * H; i++) {
                    int x = i % W, y = i / W;
                    int inside = x >= X && x < X + cw && y >= Y && y < Y + ch;
                    assert(px[i] == (inside ? full[i] : page[i]));
                }
            }
            finish_glass_surface(s);
        }
        assert(edge[0] != edge[1]);
    }
}

/* A half-pixel origin makes the turned copy one pixel wider than the
   sampled rectangle. A later shadow must not pick up its outer edge. */
static void quarter_turn_border(void) {
    cairo_surface_t *s = begin_glass_image(720, 720);
    isim_frame_begin();
    cairo_set_source_rgb(cr, 0, .2, .9); cairo_paint(cr);
    cairo_rectangle(cr, 10, 10, 700, 700); cairo_clip(cr);
    isim_gfx_push_group();
    cairo_translate(cr, 360.5, 359.5);
    cairo_rotate(cr, M_PI / 2);
    const double shape[] = {-149.5, -149.5, 300, 300, 20};
    isim_gfx_glass_shapes(1, shape, NULL, NULL, 0, 0);
    cairo_surface_t *group = cairo_get_group_target(cr);
    const uint32_t *px = glass_pixels(group);
    int stride = cairo_image_surface_get_stride(group) / 4;
    assert(px[350 * stride + 350]);
    for (int y = 0; y < 700; y++) for (int x = 0; x < 700; x++)
        if (x < 130 || x >= 570 || y < 130 || y >= 570) assert(!px[y * stride + x]);
    isim_gfx_pop_group(.5);
    finish_glass_surface(s);
}

/* A stretched pane must see the same stripes through an empty group
   as when the stripes are painted directly into that group. */
static void stretched_group(void) {
    enum { W = 128, H = 384 };
    enum { Cols = 36, Rows = 288 };  /* inside the rounded edges */
    uint32_t pane[Cols * Rows];
    for (int inside = 0; inside < 2; inside++) {
        cairo_surface_t *s = begin_glass_image(W, H);
        isim_frame_begin();
        cairo_rectangle(cr, 4, 4, W - 8, H - 8);
        cairo_clip(cr);
        if (inside) isim_gfx_push_group();
        cairo_set_source_rgb(cr, .06, .76, .90);
        cairo_paint(cr);
        cairo_set_source_rgb(cr, .83, .37, .16);
        for (int i = 0; i < W; i += 23) cairo_rectangle(cr, i, 0, 11, H);
        cairo_fill(cr);
        if (!inside) isim_gfx_push_group();
        cairo_translate(cr, W / 2, H / 2);
        cairo_scale(cr, .25, 2);
        const double shape[] = {-80, -80, 160, 160, 20};
        isim_gfx_glass_shapes(1, shape, NULL, NULL, 32, 0);
        cairo_surface_t *group = cairo_get_group_target(cr);
        const uint32_t *pixels = glass_pixels(group);
        int stride = cairo_image_surface_get_stride(group) / 4;
        int x0 = (W - Cols) / 2 - 4, y0 = (H - Rows) / 2 - 4;
        for (int y = 0; y < Rows; y++) {
            const uint32_t *row = pixels + (y + y0) * stride + x0;
            if (inside) assert(!memcmp(pane + y * Cols, row, Cols * sizeof *row));
            else memcpy(pane + y * Cols, row, Cols * sizeof *row);
        }
        isim_gfx_pop_group(.5);
        finish_glass_surface(s);
    }
}

/* A filter can reach beyond the saved part of a cropped group. The canvas
   must show through empty pixels without blending the saved part twice. */
static void backdrop_margin(void) {
    cairo_surface_t *s = begin_glass_image(32, 24);
    isim_frame_begin();
    cairo_set_source_rgba(cr, 0, 0, 1, .5); cairo_paint(cr);
    cairo_rectangle(cr, 2, 2, 28, 20); cairo_clip(cr);
    isim_gfx_push_group();
    cairo_set_source_rgba(cr, 1, 0, 0, .5);
    cairo_rectangle(cr, 12, 2, 18, 20); cairo_fill(cr);
    cairo_surface_t *group = cairo_get_group_target(cr);
    struct seen v = sample_backdrop(8, 6, 16, 12, 0, 0);
    cairo_surface_t *copy = backdrop_source(group, &v);
    assert(copy == v.extended);
    assert(backdrop_read(copy, &v, 0, 0, 32, 24));
    const uint32_t *row = glass_pixels(copy) + 12 * (cairo_image_surface_get_stride(copy) / 4);
    assert(row[0] && row[4] == row[0] && row[10] == row[0]);
    assert(row[16] != row[0] && row[26] == row[16]);
    see_own(&v);
    isim_gfx_pop_group(1);
    finish_glass_surface(s);
}

/* A pane with spacing must leave distant ink and gaps in the group untouched. */
static void cropped_group_ink(int x, double sx, double sy) {
    cairo_surface_t *s = begin_glass_image(400, 400);
    isim_frame_begin();
    cairo_set_source_rgb(cr, .2, .4, .8); cairo_paint(cr);
    cairo_rectangle(cr, 10, 10, 380, 380);
    cairo_clip(cr);
    isim_gfx_push_group();
    cairo_set_source_rgb(cr, 1, 0, 0);
    cairo_rectangle(cr, x, 200, 1, 1);
    cairo_fill(cr);
    cairo_scale(cr, sx, sy);
    const double shape[] = {120 / sx, 120 / sy, 160 / sx, 160 / sy, 20};
    isim_gfx_glass_shapes(1, shape, NULL, NULL, 32, 0);
    cairo_surface_t *group = cairo_get_group_target(cr);
    const uint32_t *row = glass_pixels(group) + (200 - 10) * (cairo_image_surface_get_stride(group) / 4);
    assert(row[x - 10] == 0xffff0000u && row[x - 10 + 1] == 0);
    assert(row[200 - 10] != 0);
    isim_gfx_pop_group(.5);
    finish_glass_surface(s);
}

/* A turned pane is the upright one, turned: also its light, and not a plainer look. Quarter turns are exact. */
static uint32_t *turned(int quarters, double degrees, int flags) {
    enum { N = 660 };
    uint32_t *px = malloc(sizeof *px * N * N);
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
        int u = x, v = y;                                   /* the pixel of the upright scene that lands here */
        for (int q = 0; q < quarters; q++) { int t = u; u = v; v = N - 1 - t; }
        px[y * N + x] = degrees ? 0xff5a6478 : 0xff000000u | (uint32_t)(60 + u / 6) << 16 | (uint32_t)(60 + v / 5) << 8 | 0x78;
    }
    cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, N, N, N * 4);
    screen_cr = cairo_create(s);
    cairo_translate(cr, N / 2, N / 2);
    if (degrees) cairo_rotate(cr, degrees * M_PI / 180);
    else if (quarters) { static const double turn[][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
        cairo_matrix_t m; cairo_matrix_init(&m, turn[quarters][0], turn[quarters][1], -turn[quarters][1], turn[quarters][0], 0, 0); cairo_transform(cr, &m); }
    cairo_scale(cr, 3, 3);
    isim_gfx_glass(-60, -35, 120, 70, 20, NULL, flags);
    cairo_surface_flush(s);
    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
    finish_glass_surface(s);
    return px;
}
static void turned_glass(void) {
    enum { N = 660 };
    for (int flags = 0; flags < 4; flags++) {
        uint32_t *upright = turned(0, 0, flags);
        for (int quarters = 1; quarters < 4; quarters++) {
            uint32_t *px = turned(quarters, 0, flags);
            int worst = 0;
            for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
                int u = x, v = y;
                for (int q = 0; q < quarters; q++) { int t = u; u = v; v = N - 1 - t; }
                for (int shift = 0; shift < 24; shift += 8) worst = MAX(worst, abs((int)(px[y * N + x] >> shift & 255) - (int)(upright[v * N + u] >> shift & 255)));
            }
            assert(worst <= 2);
            free(px);
        }
        free(upright);
        /* any other angle: the same body, and nothing changes far from the pane */
        uint32_t *flat = turned(0, 1e-9, flags), *px = turned(0, 30, flags);
        for (int shift = 0; shift < 24; shift += 8)
            assert(abs((int)(px[N / 2 * N + N / 2] >> shift & 255) - (int)(flat[N / 2 * N + N / 2] >> shift & 255)) <= 2);
        assert(px[5 * N + 5] == 0xff5a6478 && px[(N - 5) * N + 5] == 0xff5a6478);
        free(flat); free(px);
    }
}

/* What glass shows beyond white or black is known in the pixels of the surface it was drawn on. A turned pane's copy has
   others, so what is drawn on the pane next must not take them for its own. */
static void turned_ground(void) {
    enum { N = 660 };
    for (int degrees = 0; degrees <= 90; degrees += 30) {
        uint32_t *px = malloc(sizeof *px * N * N);
        assert(px);
        for (int i = 0; i < N * N; i++) px[i] = i % N < N / 2 ? 0xffff2000 : 0xff00d0ff;
        cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, N, N, N * 4);
        screen_cr = cairo_create(s);
        glass_ground_clear();                              /* of an earlier context at the same address */
        cairo_translate(cr, N / 2, N / 2);
        cairo_rotate(cr, degrees * M_PI / 180);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(-60, -35, 120, 70, 20, NULL, 0);
        cairo_surface_flush(s);
        assert(glass_ground.on == cr && glass_ground.n == 1 && !glass_past.at);
        const struct glass_past *past = &glass_ground.pane[0].past;
        int beyond = 0;
        for (int i = 0; past->at && i < 3 * past->w * past->h; i++) beyond += past->at[i] != 0;
        if (!degrees) assert(beyond > 100);                /* these colours do go beyond */
        else {
            assert(!past->at);
            uint32_t *was = malloc(sizeof *was * N * N);
            assert(was);
            memcpy(was, px, sizeof *was * N * N);
            isim_gfx_fill_rounded(-30, -15, 60, 30, 0, (const double[]){ 0, 0, 0, .1 });
            cairo_surface_flush(s);
            for (int y = -20; y <= 20; y++) for (int x = -20; x <= 20; x++) {
                int i = (N / 2 + y) * N + N / 2 + x;
                for (int k = 0; k < 24; k += 8) assert(fabs((px[i] >> k & 255) - .9 * (was[i] >> k & 255)) <= 1);
            }
            free(was);
        }
        assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
        finish_glass_surface(s); free(px);
    }
}

/* An opaque view over part of a gradient beyond sRGB hides what is beyond there, for turned glass as for upright glass. */
static uint32_t turned_over(double degrees, int is_wide, int covered) {
    enum { SIZE = 330 };
    const double wide[] = {-.2, .7, .9}, plain[] = {0, .7, .9}, rgb[] = {0, .7, .9, 1};
    cairo_surface_t *s = begin_glass_image(SIZE, SIZE);
    isim_frame_begin();
    cairo_identity_matrix(cr);
    cairo_scale(cr, 3, 3);
    wide_fill(is_wide ? wide : plain, 1, 110, 110);
    if (covered) isim_gfx_fill_rounded(30, 0, 80, 110, 0, rgb);        /* all but the left, in the colour already on screen */
    cairo_translate(cr, 55, 55); cairo_rotate(cr, degrees * M_PI / 180);
    isim_gfx_glass(-20, -12, 40, 24, 8, NULL, 0);
    cairo_surface_flush(s);
    uint32_t px = ((uint32_t *)cairo_image_surface_get_data(s))[165 * SIZE + 195];
    assert(!cairo_status(cr));
    finish_glass_surface(s);
    return px;
}
static void turned_cover(void) {
    for (int degrees = 0; degrees <= 270; degrees += 30) {
        assert(turned_over(degrees, 0, 0) != turned_over(degrees, 1, 0));
        assert(turned_over(degrees, 0, 1) == turned_over(degrees, 1, 1));
    }
}

/* The panes of a frame keep what is known of them when an image is drawn in between, when one of several drawn together
   is covered, and never take over another pane's. */
static void kept_ground(void) {
    const float beyond[3] = { .1f, .1f, .1f };
    const double two[] = { 10, 10, 40, 40, 10, 60, 10, 40, 40, 10 }, white[] = { 1, 1, 1, 1 };
    cairo_surface_t *s = begin_glass_image(360, 300);
    glass_ground_clear();
    cairo_scale(cr, 3, 3);
    cairo_set_source_rgb(cr, 1, .1, 0); cairo_paint(cr);
    isim_gfx_glass_shapes(2, two, NULL, NULL, 0, 0);
    struct glass_past *past = glass_past_of(1);
    assert(glass_ground.n == 2 && past && past->at && past == glass_past_of(2));
    const float *at = past->at;
    for (int nested = 0; nested < 2; nested++) assert(isim_gfx_offscreen_begin(60, 60, 2, 1));
    assert(!glass_ground.n && !isim_host_on_glass(20, 20, 10, 10));
    isim_gfx_glass(10, 10, 40, 40, 10, NULL, 0);
    assert(isim_host_on_glass(20, 20, 10, 10) == 1);
    for (int nested = 0; nested < 2; nested++) isim_gfx_offscreen_end();
    assert(glass_ground.n == 2 && isim_host_on_glass(20, 20, 10, 10) == 1 && glass_past_of(1)->at == at);
    isim_gfx_fill_rounded(58, 8, 44, 44, 0, white);
    assert(glass_ground.n == 1 && glass_past_of(1) && glass_past_of(1)->at == at);
    isim_gfx_glass_ground(10, 60, 30, 30, 0, NULL, 0, 0);
    isim_gfx_glass_ground(60, 60, 30, 30, 0, beyond, 1, 1);
    assert(glass_ground.n == 3 && !glass_past_of(2) && glass_past_of(3));
    assert(!cairo_status(cr));
    finish_glass_surface(s);
}

/* A control filled with an opaque colour hides the glass it is on: its label is mixed with that colour as anywhere else.
   Around the control, and where the fill was clipped, thin or in a group that is, ink is still on the glass. */
enum cover_shape { NO_FILL, BOX, CAPSULE, OVAL, SHAPE, SHADED, SHADED_CLIP, ADDED, TAKEN, FILLS };
enum cover_how { DIRECT, GROUPED, GROUPS, HALF_CLIPPED, ROUND_CLIP, TURNED, LABEL_AFTER_GROUP, FAINT_GROUP, SHADOW_GROUP, NEW_GLASS, HOWS };
enum { COVER_W = 360, COVER_H = 180 };
static const double cover_white[] = { 1, 1, 1, 1 }, cover_blue[] = { 0, 145 / 255., 1, 1 };
static void cover_fill(int shape) {
    const double geom[] = { 0, 0, 110, 0 }, locs[] = { 0, 1 }, stops[] = { 0, 145 / 255., 1, 1, 0, 145 / 255., 1, 1 };
    switch (shape) {
    case BOX: isim_gfx_fill_rounded(30, 15, 60, 30, 0, cover_blue); break;
    case CAPSULE: isim_gfx_fill_rounded(30, 15, 60, 30, 15, cover_blue); break;
    case OVAL: isim_gfx_fill_ellipse(30, 15, 60, 30, cover_blue); break;
    case SHAPE: isim_path_begin(); isim_path_rect(30, 15, 60, 30, 8); isim_path_fill(cover_blue); isim_path_stroke(1, cover_white); break;
    case SHADED: isim_path_begin(); isim_path_rect(30, 15, 60, 30, 8); isim_path_gradient(0, 0, geom, 2, locs, stops, 1, 0, NULL); break;
    case SHADED_CLIP:
        isim_gfx_save(); isim_gfx_clip_rounded(30, 15, 60, 30, 8); isim_path_gradient(2, 0, geom, 2, locs, stops, 1, 0, NULL); isim_gfx_restore(); break;
    case ADDED: case TAKEN: isim_gfx_set_blend(shape == ADDED ? 1 : 6); isim_gfx_fill_rounded(8, 4, 104, 52, 0, cover_blue); isim_gfx_set_blend(0); break;
    }
    isim_path_begin();
}
/* a page, dark glass (only as far as ink is concerned) and a control on it with ink from x1 to x2 */
static uint32_t *control(int shape, int how, int glass, int text, double x1, double x2) {
    uint32_t *px = malloc(COVER_W * COVER_H * sizeof *px);
    assert(px);
    for (int i = 0; i < COVER_W * COVER_H; i++) px[i] = shape == TAKEN ? 0xffff91ff : 0xff000000;
    cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, COVER_W, COVER_H, COVER_W * 4);
    screen_cr = cairo_create(s);
    glass_ground_clear();
    cairo_scale(cr, 3, 3);
    if (how == TURNED) { cairo_translate(cr, 60, 30); cairo_rotate(cr, .1); cairo_translate(cr, -60, -30); }
    if (glass) isim_gfx_glass_ground(10, 5, 100, 50, 1, NULL, 0, 0);
    isim_gfx_save();
    int groups = how == GROUPED || how == LABEL_AFTER_GROUP || how == FAINT_GROUP || how == SHADOW_GROUP ? 1 : how == GROUPS ? 3 : 0, after = groups && how >= LABEL_AFTER_GROUP;
    for (int i = 0; i < groups; i++) {
        /* on a surface of its own size and place */
        if (i == 1) { cairo_new_path(cr); cairo_rectangle(cr, 20, 10, 80, 40); cairo_clip(cr); }
        isim_gfx_push_group();
    }
    isim_gfx_save();
    if (how == HALF_CLIPPED) { cairo_rectangle(cr, 0, 0, 60, 60); cairo_clip(cr); }
    if (how == ROUND_CLIP) isim_gfx_clip_rounded(20, 10, 40, 40, 20);
    cover_fill(shape);
    isim_gfx_restore();
    if (after && how != SHADOW_GROUP) isim_gfx_pop_group(how == FAINT_GROUP ? .5 : 1);
    if (how == SHADOW_GROUP) {
        isim_gfx_pop_group_shadow((const double[]){ 0, 0, 0, .1 }, 1, 0, 0);
        isim_gfx_push_group();                                     /* may well be where the last one was */
        isim_gfx_fill_rounded(0, 0, 5, 5, 0, cover_blue);
        isim_gfx_pop_group(1);
    }
    if (how == NEW_GLASS && glass) isim_gfx_glass_ground(40, 20, 40, 20, 1, NULL, 0, 0);
    if (text) isim_text_draw_box("Label", (const double[]){ x1, 20, x2 - x1, 20 }, 15, .3, OpticalSizing, 1, 1, cover_white);
    else {
        int on = isim_host_on_glass(x1, 20, x2 - x1, 20);
        cairo_save(cr);
        cairo_new_path(cr);
        if (on) cairo_push_group(cr);
        cairo_set_source_rgba(cr, 1, 1, 1, 1);
        cairo_rectangle(cr, x1, 20, x2 - x1, 20);
        cairo_fill(cr);
        if (on) isim_host_pop_ink(on);
        cairo_restore(cr);
    }
    for (int i = after ? groups : 0; i < groups; i++) isim_gfx_pop_group(1);
    isim_gfx_restore();
    cairo_surface_flush(s);
    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
    assert(!glass || glass_ground.on == cr);
    finish_glass_surface(s);
    return px;
}
static uint32_t control_pixel(int shape, int how, double x1, double x2, double x) {
    uint32_t *px = control(shape, how, 1, 0, x1, x2), v = px[90 * COVER_W + (int)(3 * x)];
    free(px);
    return v;
}
static void opaque_controls(void) {
    const uint32_t white = 0xffffffff, on_page = 0xfff6f6f6, on_blue = 0xfff6ffff;      /* 246 is as white as ink on glass over 0 gets */
    for (int shape = BOX; shape <= SHADED_CLIP; shape++) {
        for (int how = DIRECT; how <= LABEL_AFTER_GROUP; how++) {
            if (how == HALF_CLIPPED || how == ROUND_CLIP) {        /* only the left half is hidden, whatever the middle is */
                assert(control_pixel(shape, how, 45, 75, 50) == white);
                assert(control_pixel(shape, how, 45, 75, 70) == on_page);
                assert(control_pixel(shape, how, 41, 85, 50) == white);
                continue;
            }
            for (int text = 0; text < 2; text++) {
                uint32_t *glass = control(shape, how, 1, text, 40, 80), *plain = control(shape, how, 0, text, 40, 80);
                /* a turned label is a picture, which a group for its ink rounds once more */
                for (int i = 0; how == TURNED && text && i < COVER_W * COVER_H; i++)
                    for (int c = 0; c < 32; c += 8) assert(abs((int)(glass[i] >> c & 255) - (int)(plain[i] >> c & 255)) <= 2);
                assert((how == TURNED && text) || !memcmp(glass, plain, sizeof *plain * COVER_W * COVER_H));
                free(glass); free(plain);
            }
        }
        assert(control_pixel(shape, FAINT_GROUP, 45, 75, 60) == on_blue);
        assert(control_pixel(shape, SHADOW_GROUP, 45, 75, 60) == on_page);
        assert(control_pixel(shape, NEW_GLASS, 45, 75, 60) == on_blue);
        /* ink that is on both */
        assert(control_pixel(shape, DIRECT, 12, 80, 50) == white && control_pixel(shape, DIRECT, 12, 80, 20) == on_page);
        assert(control_pixel(shape, DIRECT, 12, 50, 45) == white && control_pixel(shape, DIRECT, 12, 50, 20) == on_page);
    }
    /* a colour that is added or taken away hides nothing, however much of the pane it is on */
    assert(control_pixel(ADDED, DIRECT, 45, 75, 60) == on_blue);
    assert(control_pixel(TAKEN, DIRECT, 45, 75, 60) == 0xfffff6f6);
    assert(control_pixel(NO_FILL, DIRECT, 45, 75, 60) == on_page);
}
/* A bar's own ink keeps a third of the glass, white on dark glass and black on light in mirror image. Off the glass, and in
   other colours, it is plain. */
static void bar_ink(void) {
    const double white[4] = { 2, 2, 2, .973 }, black[4] = { -1, -1, -1, .935 }, plain[4] = { 1, 1, 1, 1 }, tint[4] = { 2, 1, 0, 1 };
    const double solid[4] = { 1.5, 1.5, 1.5, 1 };
    assert(isim_host_bar_ink(solid) != isim_host_bar_ink(white));
    assert(isim_host_bar_ink(white) && isim_host_bar_ink(black) && !isim_host_bar_ink(plain) && !isim_host_bar_ink(tint));
    for (int dark = 0; dark < 2; dark++) for (int half = 0; half < 2; half++) {
        cairo_surface_t *s = begin_glass_image(COVER_W, COVER_H);
        glass_ground_clear();
        cairo_scale(cr, 3, 3);
        cairo_set_source_rgb(cr, dark ? .1 : .6, dark ? 0 : .8, dark ? .4 : 1);
        cairo_paint(cr);
        isim_gfx_glass_ground(10, 5, 60, 50, dark, NULL, 0, 0);
        const double *c = dark ? white : black;
        for (int x = 20; x < 120; x += 60) {
            int on = isim_host_on_glass(x, 20, 30, 20);
            assert(!on == (x > 70));
            if (on) cairo_push_group(cr);
            cairo_set_source_rgba(cr, c[0], c[1], c[2], c[3] * (half ? .5 : 1));
            cairo_rectangle(cr, x, 20, 30, 20);
            cairo_fill(cr);
            if (on) isim_host_pop_ink(on | isim_host_bar_ink(c));
        }
        cairo_surface_flush(s);
        const uint32_t *px = (const uint32_t *)(void *)(cairo_image_surface_get_data(s) + 90 * cairo_image_surface_get_stride(s));
        for (int k = 0; k < 3; k++) {
            double g = (dark ? (const double[]){ .1, 0, .4 } : (const double[]){ .6, .8, 1 })[k], ink = dark ? .935 + .33 * g : .065 - .33 * (1 - g);
            double want = fmin(1, fmax(0, half ? (g + ink) / 2 : ink)), off = (half ? .5 : 1) * c[3];
            assert(fabs((px[90] >> (16 - 8 * k) & 255) - 255 * want) <= 2);
            assert(fabs((px[270] >> (16 - 8 * k) & 255) - 255 * (g * (1 - off) + dark * off)) <= 2);
        }
        cairo_save(cr);                                     /* a prominent button's label is white, whatever is behind it */
        cairo_identity_matrix(cr);
        cairo_push_group(cr);
        cairo_set_source_rgb(cr, 1.5, 1.5, 1.5);
        cairo_rectangle(cr, 180, 120, 10, 10);
        cairo_fill(cr);
        isim_host_pop_ink(1 | isim_host_bar_ink(solid));
        cairo_restore(cr);
        cairo_surface_flush(s);
        assert((((const uint32_t *)(void *)cairo_image_surface_get_data(s))[125 * COVER_W + 185] & 0xffffff) == 0xffffff);
        finish_glass_surface(s);
    }
}
/* What is hidden is known of the panes that were there, on their own surface only, and however many there are. */
static void covers_kept(void) {
    cairo_surface_t *s = begin_glass_image(COVER_W, COVER_H), *other = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 50, 50);
    glass_ground_clear();
    cairo_scale(cr, 3, 3);
    isim_gfx_glass_ground(10, 5, 100, 50, 1, NULL, 0, 0);
    isim_gfx_fill_rounded(30, 15, 60, 30, 8, cover_blue);
    assert(isim_host_on_glass(12, 20, 10, 10) && !isim_host_on_glass(45, 20, 30, 20));
    assert(isim_gfx_offscreen_begin(120, 60, 1, 1));
    isim_gfx_glass_ground(10, 5, 100, 50, 1, NULL, 0, 0);
    assert(isim_host_on_glass(45, 20, 30, 20));
    isim_gfx_fill_rounded(40, 15, 60, 30, 8, cover_blue);
    assert(!isim_host_on_glass(45, 20, 30, 20));
    isim_gfx_offscreen_end();
    cairo_t *bitmap = cairo_create(other), *was = isim_host_swap_cairo(bitmap);
    isim_gfx_fill_rounded(0, 0, 50, 50, 0, cover_blue);
    isim_gfx_push_group(); isim_gfx_fill_rounded(0, 0, 50, 50, 0, cover_blue); isim_gfx_pop_group(1);
    isim_host_swap_cairo(was);
    cairo_destroy(bitmap); cairo_surface_destroy(other);
    assert(glass_ground.n == 1 && isim_host_on_glass(12, 20, 10, 10) && !isim_host_on_glass(45, 20, 30, 20));
    /* a group that hides all of a pane does so only once it is painted at full strength */
    for (int full = 0; full < 2; full++) {
        isim_gfx_push_group();
        isim_gfx_fill_rounded(0, 0, 120, 60, 0, cover_blue);
        assert(!isim_host_on_glass(12, 20, 10, 10));
        isim_gfx_pop_group(full ? 1 : .5);
        assert((isim_host_on_glass(12, 20, 10, 10) == 0) == full && !isim_host_on_glass(45, 20, 30, 20));
    }
    for (int i = 0; i < 130; i++) {
        isim_gfx_glass_ground(10 + i % 7, 5, 90, 50, 1, NULL, 0, 0);
        assert(isim_host_on_glass(45, 20, 30, 20));
        isim_gfx_fill_rounded(30, 15, 60, 30, i % 3, cover_blue);
        assert(!isim_host_on_glass(45, 20, 30, 20) && isim_host_on_glass(20, 20, 5, 10));
    }
    isim_gfx_fill_rounded(0, 0, 120, 60, 0, cover_blue);
    assert(!glass_ground.n && !glass_ground.covers);
    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
    finish_glass_surface(s);
}
/* Fills between panes are none of theirs, and a group's become the surface's own: one cover for each batch of panes, and
   no pane that is all hidden. */
static void covers_few(void) {
    cairo_surface_t *s = begin_glass_image(COVER_W, COVER_H);
    glass_ground_clear();
    cairo_scale(cr, 3, 3);
    isim_gfx_glass_ground(0, 0, 120, 10, 1, NULL, 0, 0);
    isim_gfx_glass_ground(0, 50, 120, 10, 1, NULL, 0, 0);
    isim_gfx_fill_rounded(20, 10, 80, 40, 8, cover_blue);          /* touches both */
    isim_gfx_fill_ellipse(20, 15, 80, 30, cover_blue);
    isim_path_begin(); isim_path_rect(20, 15, 80, 30, 8); isim_path_fill(cover_blue); isim_path_begin();
    assert(glass_ground.n == 2 && !glass_ground.covers);
    isim_gfx_fill_rounded(20, 5, 80, 40, 2, cover_blue);           /* on the first, and only there */
    cairo_rectangle_int_t px;
    assert(glass_ground.covers == 1);
    cairo_region_get_extents(glass_ground.cover[0].px, &px);
    assert(px.x == 60 && px.y == 15 && px.width == 240 && px.height == 15);
    isim_gfx_fill_rounded(20, 5, 80, 50, 2, cover_blue);           /* on both */
    assert(glass_ground.n == 2 && !isim_host_on_glass(40, 6, 10, 3) && !isim_host_on_glass(40, 51, 10, 3) && isim_host_on_glass(40, 56, 10, 3) == 2);

    /* more groups than there is room for covers, some in others, all on the same glass */
    glass_ground_clear();
    isim_gfx_glass_ground(0, 0, 120, 60, 1, NULL, 0, 0);
    for (int i = 0; i < 60; i++) {
        for (int k = 0; k <= i % 3; k++) isim_gfx_push_group();
        isim_gfx_fill_rounded(2 * i, 10, 1, 10, i % 2 ? .3 : 0, cover_blue);
        for (int k = 0; k <= i % 3; k++) isim_gfx_pop_group(1);
        assert(glass_ground.n == 1 && glass_ground.covers == 1);
    }
    for (int i = 0; i < 60; i++) assert(!isim_host_on_glass(2 * i + .35, 12, .3, 5) && isim_host_on_glass(2 * i + 1.35, 12, .3, 5));

    /* a group hides the glass from before its fills, not what was drawn over them, and only when it is all painted */
    for (int kind = 0; kind < 4; kind++) {                         /* full, faint, in a faint one, added */
        glass_ground_clear();
        isim_gfx_glass_ground(5, 5, 30, 20, 1, NULL, 0, 0);
        isim_gfx_glass_ground(60, 5, 30, 20, 1, NULL, 0, 0);
        if (kind == 3) isim_gfx_set_blend(1);
        if (kind == 2) isim_gfx_push_group();
        isim_gfx_push_group();
        isim_gfx_set_blend(0);
        isim_gfx_fill_rounded(0, 0, 120, 60, 0, cover_blue);
        isim_gfx_glass_ground(10, 10, 20, 10, 1, NULL, 0, 0);
        assert(glass_ground.n == 3);
        isim_gfx_pop_group(kind == 1 ? .5 : 1);
        if (kind == 2) { assert(glass_ground.n == 3); isim_gfx_pop_group(.5); }
        isim_gfx_set_blend(0);
        assert(glass_ground.n == (kind ? 3 : 1) && isim_host_on_glass(15, 12, 5, 5) == glass_ground.n && !isim_host_on_glass(65, 10, 10, 10) == !kind);
    }
    glass_ground_clear();
    isim_gfx_glass_ground(5, 5, 30, 20, 1, NULL, 0, 0);
    isim_gfx_push_group(); isim_gfx_fill_rounded(0, 0, 120, 60, 0, cover_blue); isim_gfx_pop_group(1);
    assert(!glass_ground.n && !glass_ground.covers);

    /* a group is clipped as what it is in is, round corners and all */
    isim_gfx_glass_ground(0, 0, 120, 60, 1, NULL, 0, 0);
    isim_gfx_save();
    isim_gfx_clip_rounded(20, 0, 60, 60, 30);
    isim_gfx_push_group(); isim_gfx_push_group();
    isim_gfx_fill_rounded(0, 0, 120, 60, 0, cover_blue);
    isim_gfx_pop_group(1); isim_gfx_pop_group(1);
    isim_gfx_restore();
    assert(glass_ground.n == 1 && !isim_host_on_glass(45, 25, 10, 10));
    assert(isim_host_on_glass(21, 1, 3, 3) && isim_host_on_glass(76, 1, 3, 3) && isim_host_on_glass(21, 56, 3, 3) && isim_host_on_glass(76, 56, 3, 3));
    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
    glass_ground_clear();
    finish_glass_surface(s);
}
/* Only a gradient that is painted over one beyond sRGB hides it, not one that is blended with it. */
static void blended_wide(void) {
    const double wide[] = {-.2, .7, .9}, plain[] = {0, .7, .9};
    const double geom[] = {55, 55, 0, 55, 55, 200}, locs[] = {0, 1}, stops[] = {0, .7, .9, 1, 0, .7, .9, 1};
    for (int blend = 0; blend <= 6; blend++) for (int kind = 0; kind < 3; kind++) {      /* over all, over a part, radial */
        cairo_surface_t *s = begin_glass_image(330, 330);
        cairo_scale(cr, 3, 3);
        wide_fill(wide, 1, 110, 110);
        const struct wide_list *l = cairo_surface_get_user_data(s, &wide_key);
        assert(l && l->n == 1 && l->at[0].beyond && !l->at[0].covered);
        isim_gfx_set_blend(blend);
        int paints = blend == 0 || blend == 5;                     /* mixed as usual, or copied */
        if (kind < 2) wide_fill(plain, 1, kind ? 12 : 110, 110);
        else { cairo_rectangle(cr, 0, 0, 110, 110); isim_path_gradient(0, 1, geom, 2, locs, stops, 1, 0, NULL); cairo_new_path(cr); }
        isim_gfx_set_blend(0);
        if (!paints) assert(l->n == 1 && l->at[0].beyond && !l->at[0].covered);
        else assert(kind == 0 ? !l->n : kind == 1 ? l->n == 1 && l->at[0].covered : l->n == 2);
        assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
        finish_glass_surface(s);
    }
}
/* The surface of a shadow's shape is used again, without the gradients of its last use. */
extern void isim_gfx_push_shadow_group(double radius, double dx, double dy);
extern void isim_gfx_pop_shadow_group(const double *rgba, double radius, double dx, double dy);
static void recycled_wide(void) {
    const double wide[] = {-.2, .7, .9}, black[] = {0, 0, 0, 1};
    cairo_surface_t *s = begin_glass_image(110, 110);
    void *first = NULL;
    for (int pass = 0; pass < 2; pass++) {
        isim_gfx_push_shadow_group(4, 0, 0);
        cairo_surface_t *shape = cairo_get_group_target(cr);
        void *pixels = cairo_image_surface_get_data(shape);
        if (pass) assert(pixels == first);                   /* or this tests nothing */
        first = pixels;
        assert(!cairo_surface_get_user_data(shape, &wide_key));
        wide_fill(wide, 1, 110, 110);
        assert(cairo_surface_get_user_data(shape, &wide_key));
        isim_gfx_pop_shadow_group(black, 4, 0, 0);
    }
    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
    finish_glass_surface(s);
}
/* What glass has beyond white and black is not there on an opaque control, and stays around it. */
static void opaque_past(void) {
    float beyond[10 * 5 * 3];
    for (int i = 0; i < 150; i++) beyond[i] = -.2f;
    const double thin[] = { 1, 1, 1, .5 }, add[] = { .1, .1, .1, 1 };
    for (int adds = 0; adds < 2; adds++) for (int covered = 0; covered < 2; covered++) {
        cairo_surface_t *s = begin_glass_image(COVER_W, COVER_H);
        glass_ground_clear();
        cairo_set_source_rgb(cr, 0, 0, 0); cairo_paint(cr);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass_ground(10, 5, 100, 50, 1, beyond, 10, 5);
        if (covered) isim_gfx_fill_rounded(30, 15, 60, 30, 0, (const double[]){ 0, 0, 0, 1 });
        for (int twice = 1; twice < 3; twice++) {
            isim_gfx_set_blend(adds);
            isim_gfx_fill_rounded(10, 5, 100, 50, 0, adds ? add : thin);
            isim_gfx_set_blend(0);
            assert(glass_ground.n == 1 && glass_past_of(1));
            cairo_surface_flush(s);
            const uint32_t *px = (const uint32_t *)cairo_image_surface_get_data(s) + 90 * COVER_W;
            double part = adds ? .1 * twice : twice == 1 ? .5 : .75, left = adds ? fmax(0, part - .2) : part - .2 * (1 - part);
            for (int x = 36; x < 324; x++)
                assert(abs((int)(px[x] & 255) - (int)lround(255 * (covered && x >= 90 && x < 270 ? part : left))) <= 1);
        }
        finish_glass_surface(s);
    }
}

/* Glass over white is a little whiter than white, and what is drawn on it shows that: a tab bar's selection, black at 7 %, is
   245 on an iPhone and not 237. */
static void kept_white(void) {
    for (int size = 62; size <= 150; size += 88) {
        cairo_surface_t *s = begin_glass_image(600, 600);
        glass_ground_clear();
        cairo_set_source_rgb(cr, 1, 1, 1); cairo_paint(cr);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(10, 10, 180, size, 31, NULL, 0);
        isim_gfx_fill_rounded(60, 30, 60, 20, 0, (const double[]){ 0, 0, 0, .07 });
        cairo_surface_flush(s);
        const uint32_t *px = (const uint32_t *)cairo_image_surface_get_data(s) + 120 * 600;
        assert((px[150] & 255) == 255);
        for (int c = 0; c < 24; c += 8) assert(abs((int)(px[270] >> c & 255) - 244) <= 2);
        finish_glass_surface(s);
    }
}

/* The six pixels across a black-to-white step under regular glass at 3x, measured
   on a phone. Check the same spread in both directions and on a partial redraw. */
static void narrow_glass(void) {
    /* A radial direction of (3, 4) bisects with (0, 1) along (1, 3). */
    const struct glass_shape shape = { .hx = 100, .hy = 50, .centred = 1 };
    double nx = 0, ny = 1;
    glass_inward(&shape, 30, 20, &nx, &ny, 1);
    assert(fabs(nx - 1 / sqrt(10.)) < 1e-9 && fabs(ny - 3 * nx) < 1e-9);

    enum { W = 480, H = 360 };
    static const int phone[2][6] = { { 138, 159, 187, 221, 249, 255 }, { 36, 54, 99, 133, 145, 146 } };
    for (int dark = 0; dark < 2; dark++) for (int vertical = 0; vertical < 2; vertical++) {
        uint32_t full[H], step[6];
        enum { FULL, CLIPPED, FAINT, SIBLING };
        for (int mode = FULL; mode <= SIBLING; mode++) {
            cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
            uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
            for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
                px[y * W + x] = (vertical ? y < H / 2 : x < W / 2) ? 0xff000000 : 0xffffffff;
            cairo_surface_mark_dirty(s);
            screen_cr = cairo_create(s);
            if (mode != FULL) { cairo_rectangle(cr, W / 2 - 4, 0, 8, H); cairo_clip(cr); }
            cairo_scale(cr, 3, 3);
            /* Neither a vanishing tint nor an opaque tint on another pane changes the spread. */
            const double shapes[] = { 10, 15, 140, 89, 20, 152, 55, 6, 6, 3 };
            const double tints[] = { .1, .5, .8, mode == FAINT ? 1e-6 : 0, .1, .5, .8, 1 };
            isim_gfx_glass_shapes(mode == SIBLING ? 2 : 1, shapes, mode >= FAINT ? tints : NULL, NULL, 0, dark);
            cairo_surface_flush(s);
            for (int i = 0; i < 6; i++) {
                int pos = H / 2 * W + W / 2 + (i - 3) * (vertical ? W : 1);
                assert(abs((int)(px[pos] & 255) - phone[dark][i]) <= 3);
                if (mode == FULL) step[i] = px[pos];
                else for (int c = 0; c < 32; c += 8)
                    assert(abs((int)(px[pos] >> c & 255) - (int)(step[i] >> c & 255)) <= (mode == FAINT));
            }
            if (mode <= CLIPPED) for (int y = 0; y < H; y++) {
                uint32_t p = px[y * W + W / 2 - 2];
                if (mode == CLIPPED) assert(full[y] == p); else full[y] = p;
            }
            finish_glass_surface(s);
        }
    }
    screen_cr = NULL;
}

/* The stripe is the same grey at a higher alpha. Both spreads stay below the glass's
   opacity floor, so the straight-through part should be even across the stripe. */
static void translucent_stripe(void) {
    enum { W = 480, H = 360 };
    for (int dark = 0; dark < 2; dark++) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        for (int i = 0; i < W * H; i++) px[i] = i % W == W / 2 ? 0xc0606060 : 0x40202020;
        cairo_surface_mark_dirty(s);
        screen_cr = cairo_create(s);
        cairo_rectangle(cr, W / 2 - 4, H / 2, 9, 1); cairo_clip(cr);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(10, 15, 140, 89, 20, NULL, dark);
        cairo_surface_flush(s);
        const uint32_t *mid = px + H / 2 * W + W / 2;
        for (int x = -3; x <= 3; x++) for (int c = 0; c < 32; c += 8)
            assert(abs((int)(mid[x] >> c & 255) - (int)(mid[-4] >> c & 255)) <= 1);
        finish_glass_surface(s);
    }
}

/* A more diffuse reflection carries less of the light source's
   colour contrast. It should leave neutral upright edges unchanged.
   Coverage scales the contribution, including at the antialiased rim. */
static void diffuse_reflection(void) {
    for (int side = 0; side <= 1; side++) {
        for (int coloured = 0; coloured <= 1; coloured++) {
            double from[3] = { .2, .2, coloured ? .8 : .2 };
            double previous = 1;
            for (int i = 0; i <= 8; i++) {
                double broad = i / 8.;
                double full[] = { .35, .35, .35, 1 }, half[] = { .175, .175, .175, .5 };
                glass_rim(full, from, .65 * (1 - side), .65 * side, 0, 0, broad, broad, .65);
                glass_rim(half, from, .65 * (1 - side), .65 * side, 0, 0, broad, broad, .65);
                for (int c = 0; c < 4; c++) assert(fabs(full[c] - half[c] * 2) < 1e-9);
                /* Two channels can share a vector instruction while the third
                   is scalar. The final multiply-add can differ by one ulp. */
                assert(full[3] == 1 && fabs(full[0] - full[1]) <= DBL_EPSILON);
                double contrast = full[2] - full[0];
                if (coloured) assert(contrast > 0 && contrast < previous);
                else {
                    assert(fabs(contrast) <= DBL_EPSILON);
                    if (side && i > 0) assert(fabs(full[0] - previous) < 1e-9);
                }
                previous = coloured ? contrast : full[0];
            }
        }
    }
}

/* Straight through a regular pane, a 3 pt white rule on black has
   the same spread under a rounded rectangle and a capsule. The rule
   starts on a six-pixel cell boundary. Sample every point at 3x. */
static void regular_rule_spread(void) {
    enum { W = 537, H = 456, X = 264 };
    static const int phone[2][12] = {
        { 140, 147, 160, 176, 192, 204, 200, 192, 175, 159, 148, 140 },
        { 38, 48, 69, 89, 107, 116, 114, 106, 88, 66, 50, 38 }
    };
    for (int dark = 0; dark < 2; dark++) for (int capsule = 0; capsule < 2; capsule++) {
        cairo_surface_t *s = begin_glass_image(W, H);
        cairo_set_source_rgb(cr, 0, 0, 0);
        cairo_paint(cr);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_rectangle(cr, X, 0, 9, H);
        cairo_fill(cr);
        cairo_rectangle(cr, X - 12, H / 2, 34, 1);
        cairo_clip(cr);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(12, 8, 155, 136, capsule ? 68 : 16, NULL, dark);
        const uint32_t *row = glass_pixels(s) + H / 2 * W + X - 12;
        for (int i = 0; i < 12; i++)
            assert(abs((int)(row[3 * i] >> 8 & 255) - phone[dark][i]) <= 3);
        finish_glass_surface(s);
    }
}

/* A 135 1/3 pt circle on the 3x phone. A translucent tint changes
   the colour of the rule, but it sees the same blur as regular glass.
   The side over black stays blue. Over grey the stroke just outside
   and the reflection just inside are both visible. */
static void regular_tinted_circle(void) {
    enum { W = 672, H = 506, X = 384, Y = H / 2, L = 185 };
    const double tint[] = { .035, .24, .62, .38 };
    const int green[2][12] = {
        { 104, 110, 119, 129, 140, 147, 145, 140, 128, 118, 110, 104 },
        { 47, 53, 67, 80, 91, 97, 95, 91, 79, 65, 54, 47 }
    };
    for (int grey = 0; grey < 2; grey++) for (int dark = 0; dark < 2; dark++) {
        cairo_surface_t *s = begin_glass_image(W, H);
        double v = grey ? .55 : 0;
        cairo_set_source_rgb(cr, v, v, v);
        cairo_paint(cr);
        v = grey && dark ? 0 : 1;
        cairo_set_source_rgb(cr, v, v, v);
        if (grey) cairo_rectangle(cr, 93, 0, 33, H);  /* gap reflected at the left */
        else cairo_rectangle(cr, X, 0, 9, H);
        cairo_fill(cr);
        cairo_rectangle(cr, L - 2, Y, X + 24 - L, 1);
        cairo_clip(cr);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass((L + .5) / 3, 50 / 3., 406 / 3., 406 / 3., 203 / 3., tint, dark);
        const uint32_t *row = glass_pixels(s) + Y * W;
        if (!grey) {
            for (int i = 0; i < 12; i++)
                assert(abs((int)(row[X - 12 + 3 * i] >> 8 & 255) - green[dark][i]) <= 3);
            if (dark) assert(abs((int)(row[L + 1] & 255) - 79) <= 3);
        } else {
            int outside = row[L - 1] >> 16 & 255, inside = row[L + 1] >> 16 & 255;
            assert(abs(outside - (dark ? 42 : 34)) <= 3);
            assert(abs(inside - (dark ? 65 : 141)) <= 7);
        }
        finish_glass_surface(s);
    }
}

/* Panes of 152 x 150 pt half over black and half over white, and what an iPhone with iOS 27.3.1 shows there (green, of 255). */
static void phone_panes(void) {
    enum { W = 648, H = 860, L = 84, T = 249 };
    static const struct { int x, y, phone[2]; } at[] = {
        /* the upper edge over white, from its outermost pixel; the left side over black; the right one over white */
        { L + 228, T, { 255, 146 } }, { L + 228, T + 1, { 255, 144 } }, { L + 228, T + 2, { 246, 141 } },
        { L, T + 225, { 199, 31 } }, { L + 1, T + 225, { 174, 31 } }, { L + 2, T + 225, { 147, 31 } },
        { L + 455, T + 225, { 205, -1 } }, { L + 454, T + 225, { 222, -1 } }, { L + 453, T + 225, { 240, -1 } },
        /* over the middle of each half; near the upper and the lower edge */
        /* along the upper edge, out of the corner: the outermost row, and the one below it */
        { L + 60, T, { 45, 14 } }, { L + 75, T, { 176, 52 } }, { L + 90, T, { 252, 81 } }, { L + 114, T, { 255, 85 } }, { L + 60, T + 1, { 234, 67 } }, { L + 90, T + 1, { 214, 69 } },
        { L + 110, T + 225, { 136, 32 } }, { L + 340, T + 225, { 255, 121 } },
        { L + 110, T + 24, { 134, 31 } }, { L + 110, T + 45, { 134, 31 } }, { L + 110, T + 70, { 136, 31 } }, { L + 110, T + 426, { 136, 32 } },
    };
    for (int dark = 0; dark < 2; dark++) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            int in = y >= 207 && y < 741, white = dark ? in && x >= 312 && x < 576 : !in || x < 48 || (x >= 312 && x < 603);
            px[y * W + x] = white ? 0xffffffff : 0xff000000;
        }
        cairo_surface_mark_dirty(s);
        screen_cr = cairo_create(s);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(L / 3., T / 3., 152, 150, 20, NULL, dark);
        cairo_surface_flush(s);
        for (size_t i = 0; i < sizeof at / sizeof *at; i++) {
            int got = px[at[i].y * W + at[i].x] >> 8 & 255, want = at[i].phone[dark];
            if (want < 0) continue;
            int room = at[i].y == T && at[i].x < L + 80 ? 10 : 6;             /* where the edge crosses a pixel at a slant, coverage decides */
            if (abs(got - want) > room) fprintf(stderr, "phone_panes: dark %d, %d, %d: %d, not %d\n", dark, at[i].x - L, at[i].y - T, got, want);
            assert(abs(got - want) <= room);
        }
        finish_glass_surface(s);
    }
}

/* The thin line outside a pane is laid over the backdrop as the glass shows it, not over the page: over clear glass's half
   resolution (all three numbers read off a phone, where a white page ends at the edge or a stripe crosses it), and over regular
   glass's blur. A clip that ends before the pane does not change it. */
static void outside_line(void) {
    enum { W = 540, H = 540, L = 60, T = 45 };
    for (int kind = 0; kind < 3; kind++) {          /* clear; regular, light and dark */
        uint32_t *px[2];
        for (int i = 0; i < 2; i++) {
            px[i] = malloc(sizeof **px * W * H);
            for (int k = 0; k < W * H; k++) px[i][k] = k % W < L || k / W % 36 < 6 ? 0xffffffff : 0xff000000;
            for (int y = 270; y < H; y++) for (int x = 0; x < L; x++) px[i][y * W + x] = y % 36 < 6 ? 0xffffffff : 0xff000000;
            cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px[i], CAIRO_FORMAT_ARGB32, W, H, W * 4);
            screen_cr = cairo_create(s);
            if (i) { cairo_rectangle(cr, 0, 0, L - 1, H); cairo_clip(cr); }
            cairo_scale(cr, 3, 3);
            isim_gfx_glass(L / 3., T / 3., 150, 150, 20, NULL, kind ? kind - 1 : 2);
            cairo_surface_flush(s);
            finish_glass_surface(s);
        }
        for (int y = 0; y < H; y++) for (int x = 0; x < L - 1; x++) assert(px[0][y * W + x] == px[1][y * W + x]);
#define AT(y) ((int)(px[0][(y) * W + L - 1] & 255))
        if (!kind) {
            assert(abs(AT(200) - 106) <= 1 && abs(AT(220) - 179) <= 1);     /* white outside; black, then white inside */
            assert(AT(300) == 0 && abs(AT(323) - 16) <= 1 && abs(AT(324) - 106) <= 1 && abs(AT(326) - 179) <= 1);
        } else assert(AT(306) < 4 && AT(323) > 12 && AT(323) < 40 && AT(326) - AT(323) < 24);
#undef AT
        free(px[0]); free(px[1]);
    }
}

/* A pinhole in white leaves a transparent pixel just outside the pane.
   Its stroke sees the bright blur, even where the glass has no coverage. */
static void stroke_alpha(void) {
    enum { W = 120, at = 60 * W + 59 };
    for (int i = 0; i <= 2; i++) {
        cairo_surface_t *s = begin_glass_image(W, W);
        uint32_t *px = glass_pixels(s);
        for (int j = 0; j < W * W; j++) px[j] = 0xffffffff;
        px[at] = 0;
        cairo_surface_mark_dirty(s);
        cairo_rectangle(cr, 59, 60, 1, 1);
        cairo_clip(cr);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(20, -50, 140, 140, 16, (double[]){ 1, 1, 1, i / 4. }, 0);
        uint32_t p = glass_pixels(s)[at];
        assert((p >> 24) > 0 && (p >> 24) < 255);
        for (int c = 0; c < 24; c += 8) assert((p >> c & 255) <= (p >> 24));
        glass_ground_clear();
        finish_glass_surface(s);
    }
}

/* The line beside a pane at fractions of a pixel. The device figures come from its captures: the part of the full line left
   where its nominal edge, half a point out, is that many projected pixels past the pixel's centre. */
static void stroke_profile(void) {
    static const double device[][2] = { { -.45, .09 }, { -.35, .175 }, { -.25, .255 }, { -.15, .345 }, { -.05, .445 },
                                        { .05, .55 }, { .15, .655 }, { .25, .765 }, { .35, .9 }, { .45, 1 } };
    enum { W = 210, H = 330, L = 45 };
    static const int ground[] = { 90, 150, 220 };
    for (int g = 0; g < 3; g++) for (size_t i = 0; i < sizeof device / sizeof *device; i++) {
        cairo_surface_t *s = begin_glass_image(W, H);
        glass_ground_clear();
        double c = ground[g] / 255.;
        cairo_set_source_rgb(cr, c, c, c);
        cairo_paint(cr);
        cairo_scale(cr, 3, 3);
        /* clear glass has no shadow of its own; the pixel beside it is centred at L - 1.5 */
        isim_gfx_glass((L - device[i][0]) / 3, 10, 40, 90, 12, NULL, 2);
        cairo_surface_flush(s);
        int got = ((uint32_t *)cairo_image_surface_get_data(s))[H / 2 * cairo_image_surface_get_stride(s) / 4 + L - 2] & 255;
        double full = c * (.095 + .605 * c), part = (c - got / 255.) / (c - full);
        assert(fabs(part - device[i][1]) < .03 + .6 / (255 * (c - full)));
        finish_glass_surface(s);
    }
}

static struct glass_shape outline_shape(double r, double w, double h) {
    struct glass_shape s = { .hx = w / 2 - r, .hy = h / 2 - r, .radius = r };
    s.along[0] = fmin(r, 2 * s.hx); s.along[1] = fmin(r, 2 * s.hy);
    return s;
}
/* The line beside a pane by the angle of its edge, in degrees from level, against a phone's. A pane that bends light towards
   its middle turns the line as well: at the same edge angle it is stronger the farther the edge is from the middle. */
static void stroke_strength(void) {
    static const struct { double angle, dark, light; } device[] = {
        { 1.5, 0, .124 }, { 7.5, 0, .152 }, { 10.5, 0, .186 }, { 13, 0, .218 }, { 17, .035, .268 }, { 21.5, .104, .324 }, { 28, .206, .406 },
        { 37.5, .37, .535 }, { 47.5, .556, .678 }, { 59.5, .727, .792 }, { 77, .943, .953 }, { 90, 1, 1 } };
    struct glass_shape small = outline_shape(66, 132, 132), large = outline_shape(132, 987 * 2, 454 * 2);
    large.turn = .82;
    for (size_t i = 0; i < sizeof device / sizeof *device; i++) for (int turn = 0; turn < 4; turn++) {
        double a = device[i].angle * M_PI / 180, x = sin(a) * (turn & 1 ? -66 : 66), y = cos(a), ny = turn & 2 ? -y : y;
        assert(fabs(glass_stroke_strength(&small, x, 66 * ny, ny, 1, 1, 0) - device[i].dark) < .02);
        assert(fabs(glass_stroke_strength(&small, x, 66 * ny, ny, 1, 1, 1) - device[i].light) < .025);
    }
    /* u-glass on the phone, dark: 23, 34 and 50 degrees round its corner */
    static const double corner[][2] = { { 23.1, .29 }, { 34.4, .391 }, { 49.5, .568 } };
    for (int i = 0; i < 3; i++) {
        double a = corner[i][0] * M_PI / 180, x = large.hx + 132 * sin(a), y = large.hy + 132 * cos(a);
        assert(fabs(glass_stroke_strength(&large, x, y, cos(a), 1, 1, 0) - corner[i][1]) < .035);
        assert(glass_stroke_strength(&large, x, y, cos(a), 0, 1, 0) == glass_stroke_strength(&small, x, y, cos(a), 1, 1, 0));      /* blended panes have no one middle */
    }
    /* the middle of the 14 point bulge between two circles that join, dark and light */
    assert(fabs(glass_stroke_strength(&small, 66, 0, 0, 0, .434, 0) - .226) < .04 && fabs(glass_stroke_strength(&small, 66, 0, 0, 0, .434, 1) - .416) < .03);
    assert(glass_stroke_strength(&large, 0, large.hy + 132, 1, 1, 1, 0) == 0 && glass_stroke_strength(&large, large.hx + 132, 0, 0, 1, 1, 0) == 1);
}

/* Where a pane ends at a corner, in pixels at 3x in from a circle's arc. A circle is not drawn in at all and the end of a
   capsule by a thousandth of its radius at most; the line beside a corner is a fiftieth of a point closer, whatever the
   radius. The field stays a distance. */
static void corner_outline(void) {
    static const double radius[] = { .5, 2, 12, 45, 66, 192, 900 };
    for (int i = 0; i < 7; i++) {
        double r = radius[i];
        struct glass_shape circle = outline_shape(r, 2 * r, 2 * r), capsule = outline_shape(r, 6 * r, 2 * r), box = outline_shape(r, 4 * r, 5 * r);
        double most = 0;
        for (int k = 0; k <= 90; k++) {
            double a = k * M_PI / 180, x = r * cos(a), y = r * sin(a);
            assert(fabs(glass_distance(&circle, x + circle.hx, y + circle.hy)) < 1e-9 * r && glass_stroke_inset(&circle, x, y) == 0);
            double end = glass_distance(&capsule, x, y) / r, in = glass_distance(&box, x, y) / r, line = glass_stroke_inset(&box, box.hx + x, -box.hy - y);
            assert(end > -3e-5 && in > -1e-6 && in < .0171 && line >= 0 && line <= .022 + 1e-12);
            if (k < 40) assert(end < .0011);
            most = fmax(most, line);
            for (double out = -.1; out < .2; out += .05) {       /* a step along the normal, either side of the outline */
                double from = glass_distance(&box, x * (1 + out), y * (1 + out)), to = glass_distance(&box, x * (1.001 + out), y * (1.001 + out));
                assert(fabs((to - from) / (.001 * r) - 1) < .04);
            }
        }
        assert(fabs(most - .022) < 1e-9);
    }
    struct glass_shape square = outline_shape(0, 20, 20);
    assert(glass_distance(&square, 2, -3) == 2 && glass_stroke_inset(&square, 12, 9) == 0);
}

/* Panes that join in a container. On the phone circles of 66 points 2 and 14 points apart, spaced 22, are drawn out by these
   depths, in pixels at 3x, where the distances to the two differ by so much; 26 points apart they stay circles. */
static void joined(void) {
    static const struct { double apart, differ, depth; } device[] = {
        { 6, 1.2, 13.12 }, { 6, 7.3, 10.25 }, { 6, 14, 7.47 }, { 6, 23.1, 4.17 }, { 6, 32.7, 1.52 }, { 6, 47.2, 0 },
        { 42, 34.2, 3.92 }, { 42, 42.8, 1.81 }, { 42, 47.4, .85 }, { 42, 57.6, 0 }, { 78, 78.6, 0 } };
    for (size_t i = 0; i < sizeof device / sizeof *device; i++) {
        struct glass_shape at[2] = { { .radius = 99 }, { .cx = 198 + device[i].apart, .radius = 99 } };
        double k = glass_join_reach(at, 1, 66), gap = k - device[i].differ;
        assert(glass_join_reach(at, 0, 66) == 0 && k <= 66);
        assert(fabs((gap > 0 ? glass_join(gap, k) : 0) - device[i].depth) < .3);
        for (int turn = 0; turn < 4; turn++) {       /* the closest of the earlier shapes counts, in any direction */
            struct glass_shape row[3] = { { .cx = 4000, .radius = 9 }, at[0], at[1] };
            row[2].cx = 0; *(turn & 1 ? &row[2].cx : &row[2].cy) = turn & 2 ? -at[1].cx : at[1].cx;
            assert(fabs(glass_join_reach(row, 2, 66) - k) < 1e-9);
        }
    }
    for (double k = 1; k < 300; k *= 1.7) {
        double last = 0;
        assert(fabs(glass_join(0, k)) < 1e-12 * k);
        for (int i = 1; i <= 64; i++) {
            double now = glass_join(k * i / 64, k);
            assert(now > last && now - last < k / 64 * .5001);          /* never steeper than either distance */
            last = now;
        }
    }
}

/* Rows skip panes that cannot be the closest, or blend. Small and uneven corners must not be skipped too early. */
static void corner_unions(void) {
    enum { W = 124, H = 117 };
    unsigned seed = 41;
#define NEXT(n) ((seed = seed * 1664525u + 1013904223u) >> 16) % (n)
    float *d = malloc(sizeof *d * W * H); int *near = malloc(sizeof *near * W * H);
    assert(d && near);
    for (int round = 0; round < 60; round++) {
        struct glass_shape shapes[4];
        for (int i = 0; i < 4; i++) {
            double w = 12 + NEXT(80), h = 12 + NEXT(70), r = fmin(w, h) / 2 * (NEXT(5) / 4.);
            shapes[i] = outline_shape(r, w, h);
            shapes[i].cx = NEXT(480) / 4.; shapes[i].cy = NEXT(400) / 4.;
        }
        double k = round % 3 * 9;
        for (int i = 0; i < 4; i++) shapes[i].join = glass_join_reach(shapes, i, k);
        struct glass_sdf_job job = { .shapes_px = shapes, .d = d, .near = near, .count = 4, .w = W - 4, .h = H - 9, .W = W, .H = H,
            .above = 8, .offset = 8, .shadow = 1, .parallel = round & 1, .limit = 19, .shadow_lim = 12, .contact_lim = 4,
            .lim_k = 19 + k, .k = k, .max_soft = 12, .seen_lim = 1.05f, .gx0 = W, .gy0 = H, .gx1 = -1, .gy1 = -1 };
        glass_sdf_rows(&job);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            double u = INFINITY, best = INFINITY, py = y - 8 + .5;
            int closest = 0;
            for (int i = 0; i < 4; i++) {
                double v = glass_distance(&shapes[i], fabs(x - 1.5 - shapes[i].cx) - shapes[i].hx, fabs(py - shapes[i].cy) - shapes[i].hy), gap = shapes[i].join - fabs(u - v);
                if (v < best) { best = v; closest = i; }
                u = fmin(u, v);
                if (gap > 0) u -= glass_join(gap, shapes[i].join);
            }
            if (u < 4) assert(fabs(d[y * W + x] - u) < 1e-4 && near[y * W + x] == closest);
        }
    }
#undef NEXT
    free(d); free(near);
}

/* A pane that starts between pixels, redrawn in strips and tiles through its corners and the line around them. */
static void corner_clips(void) {
    enum { W = 231, H = 207 };
    uint32_t *whole = malloc(sizeof *whole * W * H), *part = malloc(sizeof *part * W * H);
    assert(whole && part);
    for (int flags = 0; flags < 4; flags++) for (int step = 1; step <= 37; step += 18) {
        for (int pass = 0; pass < 2; pass++) {
            uint32_t *px = pass ? part : whole;
            for (int i = 0; i < W * H; i++) px[i] = 0xff000000u | (uint32_t)(i % W) << 16 | (uint32_t)(i / W) << 8 | (i / 9 % 2 ? 190 : 60);
            uint32_t *from = malloc(sizeof *from * W * H);
            assert(from);
            memcpy(from, px, sizeof *px * W * H);
            for (int y = 0; y < (pass ? H : 1); y += pass ? step : 1) for (int x = 0; x < (pass && step > 1 ? W : 1); x += pass ? step + 4 : 1) {
                uint32_t *to = malloc(sizeof *to * W * H);
                assert(to);
                memcpy(to, from, sizeof *to * W * H);
                cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)to, CAIRO_FORMAT_ARGB32, W, H, W * 4);
                screen_cr = cairo_create(s);
                glass_ground_clear();
                int w = pass ? step > 1 ? MIN(step + 4, W - x) : W : W, h = pass ? MIN(step, H - y) : H;
                cairo_rectangle(cr, x, y, w, h); cairo_clip(cr);
                cairo_scale(cr, 3, 3);
                isim_gfx_glass(9.2, 8.6, 57.3, 49.1, 17, NULL, flags);
                cairo_surface_flush(s);
                assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
                finish_glass_surface(s);
                for (int j = y; j < y + h; j++) memcpy(px + j * W + x, to + j * W + x, sizeof *px * w);
                free(to);
            }
            free(from);
        }
        assert(!memcmp(whole, part, sizeof *whole * W * H));
    }
    free(whole); free(part);
}

/* The same pane at 2x and 3x has the same outline in points. Its place is read from the covered part of rows and columns. */
static void corner_scales(void) {
    double at[2][24];
    for (int k = 0; k < 2; k++) {
        double sc = 2 + k;
        struct glass_shape s = outline_shape(22 * sc, 150 * sc, 100 * sc);
        for (int i = 0; i < 24; i++) {
            double a = atan(i / 24.), lo = 15, hi = 30;
            for (int n = 0; n < 40; n++) {
                double mid = (lo + hi) / 2;
                if (glass_distance(&s, mid * sc * cos(a), mid * sc * sin(a)) < 0) lo = mid; else hi = mid;
            }
            at[k][i] = lo;
            assert(lo <= 22 + 1e-6 && lo > 21.4);
        }
    }
    for (int i = 0; i < 24; i++) assert(fabs(at[0][i] - at[1][i]) < 1e-5);
}

/* A narrow bright stripe peaks at a cell centre. Compare the fast
   interior with a full draw, including even grids where the centre
   falls between two device pixels. */
static void glass_stripe_peak(void) {
    enum { W = 23, S = W + 4 };
    uint32_t blur[] = { 0xff202020, 0xffcecece, 0xff202020, 0xff202020, 0xff202020, 0xff202020 };
    float depth[3 * S];
    for (int i = 0; i < 3 * S; i++) depth[i] = -40;
    struct glass_shape shape = { 0 };
    glass_tones(&shape, 128, 0);
    for (int ds = 4; ds <= 6; ds++) {
        uint32_t row[2][W] = { 0 };
        for (int half = 0; half <= 1; half++) {
            struct glass_rows job = {
                .shapes_px = &shape, .out = row[half], .blur = blur, .d = depth, .half = half,
                .pitch = W, .w = W, .h = 1, .W = S, .above = 1, .bW = 6, .bH = 1, .ds = ds,
                .end_x = W, .sc = 3, .inv = 1. / 3, .sampling = 1. / ds, .opacity = 1, .amount = 1, .from = 27
            };
            glass_rows(&job);
        }
        int peak = ((3 * ds - 1) / 2) | 1;
        assert(row[0][peak] != row[0][0]);
        assert(row[0][peak] == row[1][peak]);
    }
}

/* A join can change the slope across a row of equal pixel distances.
   Redrawing just one pixel must give the same bevel as the full row. */
static void glass_join_bevel_clip(void) {
    enum { W = 173, H = 75, X = 62, Y = 34 };
    const double scale = .75, join = 36.25 / scale;
    const double panes[] = { 0, join - 1.875, 90, 45, 15, 12, join - 36, 98, 36, 8 };
    uint32_t at[2];
    for (int clip = 0; clip < 2; clip++) {
        cairo_surface_t *s = begin_glass_image(W, H);
        glass_ground_clear();
        cairo_set_source_rgb(cr, 80. / 255, 127. / 255, 185. / 255);
        cairo_paint(cr);
        if (clip) cairo_rectangle(cr, X, Y, 1, 1); else cairo_rectangle(cr, 0, 20, W, 31);
        cairo_clip(cr);
        cairo_scale(cr, scale, scale);
        isim_gfx_glass_shapes(2, panes, NULL, NULL, 2, 6);
        at[clip] = glass_pixels(s)[Y * W + X];
        glass_ground_clear();
        finish_glass_surface(s);
    }
    assert(at[0] == at[1]);
}

/* A level bevel rendered one pixel at a time cannot reuse a neighbour.
   Vary the nearest pane, shadow, backdrop and depth independently. */
static void glass_bevel_row(void) {
    enum { W = 32, S = W + 4 };
    struct glass_shape shape[2] = { { .cx = 16, .hx = 16, .band = 9, .edge_lim = 9, .dim = .15 } };
    uint32_t blur[W], row[2][W] = { 0 };
    float d[4 * S], past[2][3 * W / 4] = { 0 };
    int near[4 * S] = { 0 };
    pthread_once(&p3_once, p3_tables);
    for (int x = 0; x < W; x++) blur[x] = x < 17 ? 0xffff0033u : 0x80358012u;
    for (int i = 0; i < S; i++) {
        near[2 * S + i] = i >= 7;
        d[i] = i < 13 ? -2 : -22;
        d[S + i] = -1;
        d[2 * S + i] = i < 22 || !(i & 1) ? -2 : -6;
        d[3 * S + i] = -7;
    }
    for (int flags = 0; flags < 4; flags++) {
        glass_tones(shape, 44, flags & 1);
        shape[1] = shape[0];
        shape[1].pressed = 1;
        for (int separate = 0; separate < 2; separate++) {
            int step = separate ? 1 : W;
            for (int x = 0; x < W; x += step) {
                struct glass_rows job = {
                    .shapes_px = shape, .out = row[separate], .blur = blur, .d = d, .near = near, .past = past[separate],
                    .pitch = W, .w = W, .h = 1, .W = S, .above = 2, .offset = 2, .bW = W, .bH = 1, .ds = 1,
                    .dark = flags & 1, .clear = flags & 2, .shadow = 1, .first_x = x, .end_x = x + step,
                    .sc = 1, .inv = 1, .sampling = 1, .opacity = 1, .amount = 1, .from = 9
                };
                glass_rows(&job);
            }
        }
        assert(!memcmp(row[0], row[1], sizeof row[0]));
        assert(!memcmp(past[0], past[1], sizeof past[0]));
    }
}

/* A wide stack can share part of a distance row. Compare all distances,
   including the normal and shadow samples outside the clip, nearest pane
   indices and the resulting source footprint with the uncached path. */
static void glass_stack_rows(void) {
    enum { W = 159, H = 81 };
    struct glass_shape shapes[] = {
        { .cx = 78, .cy = 15, .hx = 55, .hy = 0, .radius = 10, .along = { 10, 0 } },
        { .cx = 82.25, .cy = 40, .hx = 64, .hy = 9, .radius = 4, .along = { 4, 4 } },
        { .cx = 84, .cy = 67.5, .hx = 51, .hy = 1.5, .radius = 9, .along = { 9, 3 } },
    };
    const int clips[][4] = { { 0, 0, W - 4, H - 9 }, { 65, 23, 1, 1 }, { 18, 12, 48, 41 },
                             { 73, 8, 80, 1 }, { 90, 75, 32, 4 }, { 0, 0, 8, 14 } };
    float d[2][W * H];
    int near[2][W * H];
    double dx[3 * W];
    for (size_t c = 0; c < sizeof clips / sizeof *clips; c++)
        for (int count = 1; count <= 3; count += 2)
            for (int mode = 0; mode < 4; mode++) {
                int x = clips[c][0], y = clips[c][1], w = clips[c][2], h = clips[c][3];
                int offset = mode & 1 ? 8 : 0, above = MAX(1, MIN(offset, h + 1));
                int stride = w + 4, cells = stride * (h + above + 1);
                double k = mode & 2 ? 10 : 0;
                for (int i = 1; i < 3; i++) shapes[i].join = k;
                for (int i = 0; i < count; i++) for (int j = 0; j < stride; j++)
                    dx[i * stride + j] = fabs(x + j - 1.5 - shapes[i].cx) - shapes[i].hx;
                int bounds[4] = { w, h, -1, -1 };
                for (int cached = 0; cached < 2; cached++) {
                    struct glass_sdf_job job = {
                        .shapes_px = shapes, .dx_all = cached ? dx : NULL, .d = d[cached], .near = near[cached],
                        .count = count, .w = w, .h = h, .W = stride, .H = h + above + 1, .above = above,
                        .offset = offset, .cx0 = x, .cy0 = y, .shadow = !!offset, .parallel = mode >= 2,
                        .limit = 19, .shadow_lim = 12, .contact_lim = 4, .lim_k = 19 + k, .k = k,
                        .max_soft = 12, .seen_lim = 1.05f,
                        .gx0 = w, .gy0 = h, .gx1 = -1, .gy1 = -1
                    };
                    glass_sdf_rows(&job);
                    if (!cached) for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
                        if (d[0][(j + above) * stride + i + 2] >= job.seen_lim) continue;
                        bounds[0] = MIN(bounds[0], i); bounds[1] = MIN(bounds[1], j);
                        bounds[2] = MAX(bounds[2], i); bounds[3] = MAX(bounds[3], j);
                    }
                    assert(job.gx0 == bounds[0] && job.gy0 == bounds[1] && job.gx1 == bounds[2] && job.gy1 == bounds[3]);
                }
                assert(!memcmp(d[0], d[1], cells * sizeof(float)));
                if (count > 1) assert(!memcmp(near[0], near[1], cells * sizeof(int)));
            }
}

/* Direct two-dimensional convolution, including partial cells at each
   edge, grids shorter than the filter and multiple turns of its buffer. */
static void glass_cell_filter(void) {
    /* A zoomed-in pane can put more than 257 white pixels in one
       cell row. Check a complete cell and a one-pixel trailing cell. */
    uint32_t white[259];
    memset(white, 255, sizeof white);
    uint32_t *zoom = glass_cells(white, 259, 0, 0, 259, 1, 258, 2, 1);
    assert(zoom && zoom[0] == UINT32_MAX && zoom[1] == UINT32_MAX);
    free(zoom);
    static const int weight[3][3] = { { 440, 355, 225 }, { 355, 308, 13 }, { 225, 13, 0 } };
    enum { STRIDE = 61, HEIGHT = 93 };
    uint32_t px[STRIDE * HEIGHT];
    unsigned seed = 179;
    for (int i = 0; i < STRIDE * HEIGHT; i++) px[i] = seed = seed * 1664525u + 1013904223u;
    for (int size = 3; size <= 7; size += 2) for (int h = 1; h <= 13; h++) for (int w = 1; w <= 8; w++) {
        int x0 = 1 - size, y0 = -1, x1 = x0 + size * w - (w > 1), y1 = y0 + size * h - 1;
        uint32_t *blur = glass_cells(px, STRIDE, x0, y0, x1, y1, size, w, h);
        assert(blur);
        for (int c = 0; c < 4; c++) {
            unsigned cells[13][8];
            for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
                unsigned sum = 0, n = 0;
                for (int y = MAX(0, y0 + j * size); y < MIN(y1, y0 + (j + 1) * size); y++)
                    for (int x = MAX(0, x0 + i * size); x < MIN(x1, x0 + (i + 1) * size); x++) {
                        sum += px[y * STRIDE + x] >> (8 * c) & 255;
                        n++;
                    }
                cells[j][i] = (sum * 128 + n / 2) / n;
            }
            for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
                unsigned value = 0;
                for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++)
                    value += weight[abs(y)][abs(x)] * cells[MIN(h - 1, MAX(0, j + y))][MIN(w - 1, MAX(0, i + x))];
                assert(((blur[j * w + i] >> (8 * c)) & 255) == (value + (1u << 18)) >> 19);
            }
        }
        free(blur);
    }
}

/* A disjoint control must leave the larger pane's blur grid alone
   during the transition from small to large cells. */
static void disjoint_blur(void) {
    const double shapes[] = { 8, 8, 144, 133, 16, 168, 48, 48, 48, 12 };
    uint32_t alone[48];
    for (int sc = 2; sc <= 3; sc++) for (int n = 1; n <= 2; n++) {
        int w = 224 * sc, h = 150 * sc, x = 80 * sc;
        cairo_surface_t *s = begin_glass_image(w, h);
        cairo_set_source_rgb(cr, 0, 0, 0);
        cairo_paint(cr);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_rectangle(cr, x, 0, w - x, h);
        cairo_fill(cr);
        cairo_rectangle(cr, x - 24, h / 2, 48, 1);
        cairo_clip(cr);
        cairo_scale(cr, sc, sc);
        isim_gfx_glass_shapes(n, shapes, NULL, NULL, 0, 4);
        const uint32_t *row = glass_pixels(s) + h / 2 * w + x - 24;
        assert((row[23] & 255) > 0 && (row[24] & 255) < 255);
        if (n == 1) memcpy(alone, row, sizeof alone);
        else assert(!memcmp(alone, row, sizeof alone));
        finish_glass_surface(s);
    }
}

/* A large pane's blur works on cells counted from the corner of the screen: a stripe moves with them in whole steps only, and
   neither the clip nor a group at an odd place changes a pixel. */
static void screen_cells(void) {
    enum { W = 600, H = 540 };
    uint32_t *px[3];
    for (int i = 0; i < 3; i++) {
        px[i] = malloc(sizeof **px * W * H);
        for (int k = 0; k < W * H; k++) px[i][k] = k % W / 20 % 2 ? 0xffffffff : k / W / 28 % 2 ? 0xff2040c0 : 0xff000000;
        cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px[i], CAIRO_FORMAT_ARGB32, W, H, W * 4);
        screen_cr = cairo_create(s);
        if (i) { cairo_rectangle(cr, i == 1 ? 1 : 7, i == 1 ? 5 : 11, 590, 500); cairo_clip(cr); cairo_push_group(cr); cairo_set_source_surface(cr, s, 0, 0); cairo_paint(cr); }
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(15, 12, 170, 150, 20, NULL, 0);
        if (i) { cairo_pop_group_to_source(cr); cairo_paint(cr); }
        cairo_surface_flush(s);
        finish_glass_surface(s);
    }
    for (int i = 1; i < 3; i++) for (int y = 200; y < 320; y++) for (int x = 210; x < 390; x++) assert(px[i][y * W + x] == px[0][y * W + x]);      /* past the outer lens's reach */
    for (int i = 0; i < 3; i++) free(px[i]);
}

/* A material says whether it was drawn: UIVisualEffectView draws its tint where there are no pixels to read. */
static void material_without_backdrop(void) {
    const double tone[] = { .1, 1, .8, 0, 0 };
    const cairo_format_t formats[] = { CAIRO_FORMAT_ARGB32, CAIRO_FORMAT_RGB24, CAIRO_FORMAT_A8 };
    for (int i = 0; i < 3; i++) {
        cairo_surface_t *s = cairo_image_surface_create(formats[i], 40, 40);
        screen_cr = cairo_create(s);
        cairo_set_source_rgba(cr, .5, .25, .75, 1); cairo_paint(cr); cairo_surface_flush(s);
        const unsigned char *px = cairo_image_surface_get_data(s) + 20 * cairo_image_surface_get_stride(s) + 80 / (i == 2 ? 4 : 1);
        unsigned char was = *px;
        assert(isim_gfx_backdrop_tone(4, 4, 32, 32, 6, 3, tone) == (i == 0));
        assert(isim_gfx_backdrop_tone(100, 100, 32, 32, 6, 3, tone) == (i == 0));     /* nothing of it is on the surface */
        cairo_surface_flush(s);
        assert((*px != was) == (i == 0));
        finish_glass_surface(s);
    }
    cairo_surface_t *s = cairo_pdf_surface_create_for_stream(NULL, NULL, 40, 40);
    screen_cr = cairo_create(s);
    assert(!isim_gfx_backdrop_tone(4, 4, 32, 32, 6, 3, tone));
    isim_gfx_push_group();
    assert(!isim_gfx_backdrop_tone(4, 4, 32, 32, 6, 3, tone));
    isim_gfx_pop_group(1);
    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
    finish_glass_surface(s);
}

/* A second blur makes up its share of a backdrop: over one colour, exactly the mix of the two tones, and nothing past the shape. */
static void two_tones(void) {
    enum { N = 180 };
    uint32_t *px[3];
    for (int i = 0; i < 3; i++) {
        double one[5] = { .1, .5, 0, 0, 0 }, more[6] = { 12, 0, 1, 0, 0, 0 };     /* half the colour and a tenth of white; the backdrop as it is */
        px[i] = malloc(sizeof **px * N * N);
        for (int k = 0; k < N * N; k++) px[i][k] = 0xff4080c0;
        cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px[i], CAIRO_FORMAT_ARGB32, N, N, N * 4);
        screen_cr = cairo_create(s);
        cairo_scale(cr, 3, 3);
        if (i < 2) assert(isim_gfx_backdrop_tones(10, 10, 40, 40, 0, 6, one, i ? .4 : 0, i ? more : NULL));
        else assert(isim_gfx_backdrop_tone(10, 10, 40, 40, 0, 6, one));
        cairo_surface_flush(s);
        finish_glass_surface(s);
    }
    assert(!memcmp(px[0], px[2], sizeof **px * N * N));     /* no share: the plain one */
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
        int in = x >= 30 && x < 150 && y >= 30 && y < 150;
        for (int c = 0; c < 24; c += 8) {
            double bg = 0xff4080c0u >> c & 255, first = px[0][y * N + x] >> c & 255, both = px[1][y * N + x] >> c & 255;
            assert(fabs(both - (in ? .6 * first + .4 * bg : bg)) <= 1.5);
            assert(!in || fabs(first - (.5 * bg + 25.5)) <= 1.5);
        }
    }
    for (int i = 0; i < 3; i++) free(px[i]);
}

/* A selected tab's pill has more colour and less light than the glass around it, none of the glass's rim, and changes the
   colours of ink on it: on a dark bar they take on light from what is behind it. */
static void selected_tab(void) {
    enum { W = 1200, H = 300 };
    static const double full[2][3] = { { 1.098, -.1688, 1.212 }, { .877, -.0735, 1.221 } }, blue[] = { 0, 145 / 255., 1, 1 };
    for (int dark = 0; dark < 2; dark++) for (int part = 1; part <= 2; part++) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        for (int k = 0; k < W * H; k++) px[k] = 0xffa07868;      /* (not so bright that its glass is cut off at white) */
        cairo_surface_mark_dirty(s);
        screen_cr = cairo_create(s);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(20, 20, 351, 62, 31, NULL, dark);
        cairo_surface_flush(s);
        uint32_t glass = px[150 * W + 600];
        isim_gfx_glass_shapes(1, (double[]){ 150, 24, 96, 54, 27 }, NULL, NULL, part / 2., 32 | dark);
        cairo_surface_flush(s);
        double c[3], luma = 0, light = 0;
        for (int k = 0; k < 3; k++) c[k] = glass >> 8 * k & 255;
        luma = c[2] * .21 + c[1] * .72 + c[0] * .07;
        /* Test the colour transform at the centre. Compare the shoulders to the
           rendered centre so the bar's inner shade on early iOS 27 counts only once. */
        double q = part / 2., gain = 1 + (full[dark][0] - 1) * q;
        for (int k = 0; k < 3; k++) {
            double tone = gain * luma + 255 * full[dark][1] * q + (1 + (full[dark][2] - 1) * q) * (c[k] - luma);
            int centre = px[150 * W + 600] >> 8 * k & 255;
            assert(fabs(centre - tone) <= 2);
            for (int dy = -66; dy <= 66; dy += 132) {
                int shoulder = px[(150 + dy) * W + 600] >> 8 * k & 255;
                assert(abs(shoulder - centre) <= 6);
            }
            light += tone * (k == 0 ? .0722 : k == 1 ? .7152 : .2126);
        }
        assert(px[150 * W + 900] == glass || abs((int)(px[150 * W + 900] >> 8 & 255) - (int)(glass >> 8 & 255)) <= 1);
        int on = isim_host_on_glass(180, 40, 20, 20);
        assert(on);
        push_group();
        cairo_rectangle(cr, 180, 40, 20, 20);
        cairo_set_source_rgba(cr, blue[0], blue[1], blue[2], 1);
        cairo_fill(cr);
        isim_host_pop_ink(on);
        cairo_surface_flush(s);
        int ink = px[150 * W + 570] >> 8 & 255, want = (int)lround(dark ? 145 + .45 * light * part / 2 : 145 * .955);
        assert(abs(ink - want) <= 3);
        finish_glass_surface(s);
    }
}

/* The selection is lit by its bar, even when the selected item is well
   away from the ends. Use a warm accent and a narrow redraw as well as a
   complete render. The neighbouring page and bar must remain unchanged. */
static void selected_tab_surface(void) {
    for (int sc = 2; sc <= 3; sc++) {
        int w = 310 * sc, h = 104 * sc;
        uint32_t *full = NULL;
        for (int clipped = 0; clipped <= 1; clipped++) {
            cairo_surface_t *s = begin_glass_image(w, h);
            glass_ground_clear();
            cairo_set_source_rgb(cr, 1, 1, 1);
            cairo_paint(cr);
            cairo_scale(cr, sc, sc);
            isim_gfx_glass(16, 18, 278, 62, 31, NULL, 0);
            cairo_surface_flush(s);
            const uint32_t *px = (const uint32_t *)cairo_image_surface_get_data(s);
            int centre = sc * (49 * w + 122), shoulder = sc * (28 * w + 122);
            int neighbour = sc * (49 * w + 227);
            int end = 49 * sc * w + (int)ceil(76.5 * sc + floor(91.25 * sc));
            uint32_t outside = px[neighbour], before = px[centre], last = px[end - 1], beyond = px[end];
            if (clipped) { cairo_rectangle(cr, 113, 21, 18, 59); cairo_clip(cr); }
            isim_gfx_glass_shapes(1, (double[]){ 76.5, 22, 91.25, 54, 27 }, NULL, NULL, 1, 32);
            cairo_surface_flush(s);
            uint32_t middle = px[centre], near_top = px[shoulder];
            int contrast = (int)(middle & 255) - (int)(near_top & 255);
            assert((middle & 255) < (before & 255) && (middle & 255) > 230);
            assert(contrast >= 2 && contrast <= 8 && px[neighbour] == outside);
            assert(px[end] == beyond);
            if (!clipped) assert(px[end - 1] != last);
            int on = isim_host_on_glass(115, 42, 14, 14);
            assert(on);
            push_group();
            cairo_set_source_rgb(cr, 1, .4, 0);
            cairo_rectangle(cr, 115, 42, 14, 14);
            cairo_fill(cr);
            isim_host_pop_ink(on);
            cairo_surface_flush(s);
            uint32_t ink = px[centre];
            assert((ink >> 16 & 255) >= 248 && (ink >> 16 & 255) < 255);
            assert((ink >> 8 & 255) >= 96 && (ink >> 8 & 255) <= 102 && !(ink & 255));
            if (!clipped) {
                full = malloc((size_t)w * h * sizeof *full);
                assert(full);
                memcpy(full, px, (size_t)w * h * sizeof *full);
            } else {
                for (int y = 21 * sc; y < 80 * sc; y++)
                    assert(!memcmp(px + y * w + 113 * sc, full + y * w + 113 * sc, 18 * sc * sizeof *px));
                free(full);
            }
            glass_ground_clear();
            finish_glass_surface(s);
        }
    }
}

/* What is behind the selected tab stays there as a soft shape: a dark bar is some 25 % as deep in the pill as on the glass
   beside it, and most of that is gone 9 points away. */
static void selected_tab_detail(void) {
    enum { W = 1200, H = 300 };
    for (int dark = 0; dark < 2; dark++) {
        uint8_t row[2][W];
        for (int on = 0; on < 2; on++) {
            cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
            uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
            for (int k = 0; k < W * H; k++) px[k] = abs(k % W - 600) < 9 ? 0xff303030 : 0xffa0a0a0;
            cairo_surface_mark_dirty(s);
            screen_cr = cairo_create(s);
            cairo_scale(cr, 3, 3);
            isim_gfx_glass(20, 20, 351, 62, 31, NULL, dark);
            if (on) isim_gfx_glass_shapes(1, (double[]){ 150, 24, 96, 54, 27 }, NULL, NULL, 1, 32 | dark);
            cairo_surface_flush(s);
            for (int x = 0; x < W; x++) row[on][x] = px[150 * W + x] >> 8 & 255;
            finish_glass_surface(s);
        }
        double deep = row[0][500] - row[0][600], kept = (row[1][520] - row[1][600]) / deep, near = (row[1][520] - row[1][627]) / deep;
        assert(deep > 20 && kept > .18 && kept < .6 && near < .5 * kept);
    }
    screen_cr = NULL;
}

/* The middle of a regular capsule over an even page, straight from the surface. */
static uint32_t compact_body(double size, double scale, uint32_t page, int dark, int clipped) {
    int W = (int)ceil(160 * scale), H = (int)ceil((size + 60) * scale), x = W / 2, y = H / 2;
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
    uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
    for (int k = 0; k < W * H; k++) px[k] = page;
    cairo_surface_mark_dirty(s);
    screen_cr = cairo_create(s);
    if (clipped) { cairo_rectangle(cr, x - 2, y - 2, 5, 5); cairo_clip(cr); }
    cairo_scale(cr, scale, scale);
    isim_gfx_glass(20, 30, 120, size, size / 2, NULL, dark);
    cairo_surface_flush(s);
    uint32_t p = px[y * W + x];
    finish_glass_surface(s);
    return p;
}
static int away(uint32_t a, uint32_t b) {
    int most = 0;
    for (int c = 0; c < 24; c += 8) most = MAX(most, abs((int)(a >> c & 255) - (int)(b >> c & 255)));
    return most;
}
/* Controls up to 64 points are one material, whatever their size. It then turns into
   that of the broad panes without a step, and in dark mode gets darker on the way.
   Greys stay grey and in order. The 66-point body over black and white stays put. */
static void compact_response(void) {
    static const uint32_t pages[] = { 0xffe0a020, 0xff20b8c8, 0xffc85090, 0xff4868d0, 0xff90c050, 0xffb0b0b0 };
    for (int dark = 0; dark < 2; dark++) {
        for (size_t i = 0; i < sizeof pages / sizeof *pages; i++) {
            uint32_t small = compact_body(36, 3, pages[i], dark, 0), last = small;
            assert(away(small, compact_body(50, 3, pages[i], dark, 0)) <= 1);
            assert(away(small, compact_body(64, 3, pages[i], dark, 0)) <= 1);
            for (int scale = 1; scale <= 2; scale++) assert(away(small, compact_body(50, scale, pages[i], dark, 0)) <= 1);
            assert(compact_body(50, 3, pages[i], dark, 1) == compact_body(50, 3, pages[i], dark, 0));
            for (double size = 64; size <= 92; size++) {
                uint32_t p = compact_body(size, 3, pages[i], dark, 0);
                assert(away(p, last) <= 1);
                if (dark) for (int c = 0; c < 24; c += 8) assert((p >> c & 255) <= (small >> c & 255) + 1);
                last = p;
            }
        }
        int before = 0;
        for (int v = 0; v <= 255; v += 5) {
            uint32_t p = compact_body(44, 3, 0xff000000u | (uint32_t)v * 0x10101u, dark, 0);
            int grey = p >> 8 & 255;
            assert(away(p, 0xff000000u | (uint32_t)grey * 0x10101u) == 0 && grey >= before);
            before = grey;
        }
        assert(abs((int)(compact_body(66, 3, 0xff000000, dark, 0) & 255) - (dark ? 32 : 134)) <= 1);
        assert(abs((int)(compact_body(66, 3, 0xffffffff, dark, 0) & 255) - (dark ? 181 : 255)) <= 1);
    }
    /* In dark mode the turn has begun by 68 points: over a teal page a dark lens is already two levels darker. */
    uint32_t small = compact_body(58, 3, 0xff00b8e4, 1, 0), wider = compact_body(68, 3, 0xff00b8e4, 1, 0);
    int drop = (int)(small >> 8 & 255) - (int)(wider >> 8 & 255);
    assert(drop >= 2 && drop <= 4);
}

/* What the display's own 8-bit Display P3 store makes of a colour, worked out without the renderer's tables. */
static double exact_linear(double v) { return v <= .04045 ? v / 12.92 : pow((v + .055) / 1.055, 2.4); }
static double exact_code(double l) { return l <= 0 ? 0 : l <= .0031308 ? 12.92 * l : 1.055 * pow(l, 1 / 2.4) - .055; }
static void p3_codes(double p[3], const double rgb[3]) {
    glass_linear_p3(p, exact_linear(rgb[0]), exact_linear(rgb[1]), exact_linear(rgb[2]));
    for (int c = 0; c < 3; c++) p[c] = 255 * exact_code(p[c]);
}
/* A phone keeps a colour in half precision and then in 16 bits, and shows the upper 8 of those. */
static int shown_code(double v) {
    int e;
    if (!(v > 0)) return 0;
    frexp(v, &e);
    v = ldexp(nearbyint(ldexp(v, 11 - e)), e - 11);
    return (int)(65535 * fmin(1, v) + .5) >> 8;
}
/* A colour in codes, so that the nearest whole number is the one shown. Each step is found by halving. */
static void display_codes(double p[3], const double rgb[3]) {
    static double step[257];
    if (!step[256]) for (int i = 1; i <= 256; i++) {
        double low = (i - 1) / 256., high = i == 256 ? 2 : (i + 1) / 256.;
        for (int n = 0; i < 256 && n < 40; n++) { double v = .5 * (low + high); if (shown_code(v) < i) low = v; else high = v; }
        step[i] = high;
    }
    glass_linear_p3(p, exact_linear(rgb[0]), exact_linear(rgb[1]), exact_linear(rgb[2]));
    for (int c = 0; c < 3; c++) {
        double v = exact_code(p[c]);
        int i = (int)fmin(255, fmax(1, round(256 * v)));
        p[c] = i - .5 + 255 * (v - step[i]);
    }
}
/* Away from the spread of a step every colour is exactly the one a phone shows. Within it, it lies between the two on either side. */
static void display_steps(void) {
    pthread_once(&p3_once, p3_tables);
    for (int i = 1; i < 256; i++) {
        double v = p3_step[i];
        assert(shown_code(v + 2e-6) == i && shown_code(v - 2e-6) == i - 1);
        assert(fabs(256. * i / 65535 - v) < 1. / 2048);
    }
    unsigned seed = 1; int sure = 0, between = 0;
    for (int n = 0; n < 200000; n++) {
        double rgb[3], p[3], now[3], low[3] = { 1, 1, 1 }, high[3] = { 0 };
        for (int c = 0; c < 3; c++) { seed = seed * 1664525u + 1013904223u; now[c] = rgb[c] = (seed >> 8) / 16777215.; }
        glass_linear_p3(p, exact_linear(rgb[0]), exact_linear(rgb[1]), exact_linear(rgb[2]));
        glass_tint_surface(now, 1);
        /* The colours shown for this one with every channel moved by as much as the spread and the tables allow. */
        int kinds = 0;
        for (int k = 0; k < 8; k++) {
            double q[3], out[3];
            for (int c = 0; c < 3; c++) q[c] = exact_linear(shown_code(exact_code(p[c]) + (k >> c & 1 ? 1 : -1) * .13 / 255) / 255.);
            glass_linear_srgb(out, q[0], q[1], q[2]);
            for (int c = 0; c < 3; c++) { double v = fmin(1, exact_code(out[c])); low[c] = fmin(low[c], v); high[c] = fmax(high[c], v); }
        }
        for (int c = 0; c < 3; c++) { assert(now[c] > low[c] - .1 / 255 && now[c] < high[c] + .1 / 255); kinds += high[c] > low[c]; }
        if (kinds) between++; else sure++;
    }
    printf("display steps: %d exact, %d in a step\n", sure, between);
    assert(sure > 70000 && between > 70000);
}
static double rounding_left(const double p[3]) {
    double most = 0;
    for (int c = 0; c < 3; c++) most = fmax(most, fabs(p[c] - round(p[c])));
    return most;
}
static uint32_t tint_at(const double *tint, int grey, double size, double depth, int flags, int clipped) {
    enum { W = 200 };
    int H = (int)(3 * size) + 60, x = W / 2, y = 30 + (int)(3 * depth);
    cairo_surface_t *s = begin_glass_image(3 * W, H);
    cairo_set_source_rgb(cr, grey / 255., grey / 255., grey / 255.); cairo_paint(cr);
    if (clipped) { cairo_rectangle(cr, 3 * x - 3, y - 3, 7, 7); cairo_clip(cr); }
    cairo_scale(cr, 3, 3);
    isim_gfx_glass(10, 10, W - 20, size, 12, tint, 4 | flags);
    cairo_surface_flush(s);
    uint32_t p = ((const uint32_t *)cairo_image_surface_get_data(s))[y * 3 * W + 3 * x];
    glass_ground_clear();
    finish_glass_surface(s);
    return p;
}
/* The display rounds a tinted pane once, with the light on its edge in it. On the edge of a small one the rounding fades in. */
static void finished_tint(void) {
    pthread_once(&p3_once, p3_tables);
    const double tints[][4] = { { .05, .5, .9, 1 }, { .1, .75, .55, 1 }, { .8, .3, .15, 1 }, { .5, .3, .85, 1 }, { .45, .45, .45, 1 } };
    double most = 0, back = 0;
    for (size_t i = 0; i < sizeof tints / sizeof *tints; i++) {
        const struct glass_shape s = { .tint = tints[i], .tinted = 1, .large = 1 };
        struct glass_shape small = s, part = s;
        small.large = 0; part.tinted = .5;
        double last[3] = { 0 }, luma = -1;
        for (int j = 0; j <= 2048; j++) {
            /* A ramp through the tint from its own shade to a paler one. */
            double raw[3], g[4], h[4], k[4], t = j / 2048.;
            for (int c = 0; c < 3; c++) raw[c] = tints[i][c] * (.7 + .3 * t) + .08 * t;
            for (int c = 0; c < 3; c++) g[2 - c] = raw[c];
            g[3] = 1; memcpy(h, g, sizeof h); memcpy(k, g, sizeof k);
            glass_tint_finish(h, &small, 0);
            for (int c = 0; c < 4; c++) assert(h[c] == g[c]);                 /* the very edge of a small control */
            glass_tint_finish(h, &part, 0);
            glass_tint_finish(k, &small, 9);
            glass_tint_finish(g, &s, 0);
            assert(!memcmp(k, g, sizeof k));                                  /* and past its light: like a wide pane */
            double was[3], now[3], out[] = { g[2], g[1], g[0] }, y = glass_luma(g);
            display_codes(was, raw); p3_codes(now, out);
            for (int c = 0; c < 3; c++) {
                assert(fabs(now[c] - was[c]) < .42);         /* never past the nearest code */
                assert((now[c] - was[c]) * (round(was[c]) - was[c]) >= -.02 || fabs(now[c] - was[c]) < .08);     /* and only towards it, but for the tables */
                assert(fabs(h[2 - c] - raw[c] - .5 * (out[c] - raw[c])) < 1e-9); /* a sheer tint: in proportion */
                if (j) { most = fmax(most, fabs(out[c] - last[c])); back = fmax(back, last[c] - out[c]); }
                last[c] = out[c];
            }
            if (i == 4) assert(fabs(out[0] - out[1]) < 2e-4 && fabs(out[1] - out[2]) < 2e-4);
            if (rounding_left(was) < .36 && fmin(out[0], fmin(out[1], out[2])) > .01) assert(rounding_left(now) < .1);
            assert(y >= luma - .3 / 255); luma = y;
        }
    }
    printf("finished tint: largest step %.2f, largest reversal %.2f levels\n", 255 * most, 255 * back);
    assert(most < 3. / 255 && back < 3. / 255);
    /* Premultiplied, and beyond sRGB on either side. */
    struct glass_shape s = { .tint = tints[0], .tinted = 1, .large = 1 };
    double g[] = { 1.04, .5, -.02, 1 }, half[] = { .52, .25, -.01, .5 };
    glass_tint_finish(g, &s, 9); glass_tint_finish(half, &s, 9);
    assert(g[0] > 1.03 && g[2] < 0 && half[3] == .5);
    for (int c = 0; c < 3; c++) assert(fabs(half[c] - .5 * g[c]) < 1e-9);
    /* Drawn: inside the light on the edge the weak channel of a dark tint sits on the display's
       steps, wide enough there to see in sRGB. A clipped redraw gives the same pixel. */
    const double *blue = tints[0];
    double off = 0; int n = 0;
    for (int grey = 30; grey <= 230; grey += 4, n++) {
        uint32_t p = tint_at(blue, grey, 120, 4, 1, 0);
        double rgb[] = { (p >> 16 & 255) / 255., (p >> 8 & 255) / 255., (p & 255) / 255. }, at[3];
        if (grey % 40 == 30) assert(p == tint_at(blue, grey, 120, 4, 1, 1));
        p3_codes(at, rgb); off += fabs(at[0] - round(at[0]));
    }
    printf("finished tint: %.3f of a step from the display's red under the edge light\n", off / n);
    assert(off / n < .2);
    /* The rounding comes in with the size of the pane, without a jump. */
    for (int dark = 0; dark < 2; dark++) {
        uint32_t last = tint_at(blue, 120, 60, 25, dark, 0);
        for (int size = 61; size <= 125; size += 2) {
            uint32_t p = tint_at(blue, 120, size, 25, dark, 0);
            for (int c = 0; c < 24; c += 8) assert(abs((int)(p >> c & 255) - (int)(last >> c & 255)) <= 3);
            last = p;
        }
    }
}

/* In a diffuse neutral field the outer lens preserves brightness when
   it accepts light of equal luma. Only the chroma varies. The light
   material picks up more of it at the bright end. A dark material has
   its lowest response in the middle, still reflecting highlights. */
static void lens_colour_response(void) {
    const struct glass_shape pane = { .beside = 1 };
    double white[4] = {1, 1, 1, 1}, last = 0;
    for (int i = 0; i <= 255; i++) {
        double level = i / 255.;
        double lit[4] = {level, level, level, 1};
        glass_beside(lit, level, white, &pane, 0);
        assert(lit[0] == lit[1] && lit[1] == lit[2] && lit[3] == 1);
        assert(lit[0] >= level && lit[0] <= 1 && (i ? lit[0] > last : lit[0] == 0));
        last = lit[0];
    }
    for (int dark = 0; dark < 2; dark++) {
        double straight[3];
        for (int i = 0; i <= 128; i++) {
            double level = .1 + i * (.8 / 128);
            double same[4] = {level, level, level, 1};
            double from[4] = {level + .08, level, level - .08 * .0722 / .2126, 1};
            assert(fabs(glass_luma(from) - level) < 1e-12);
            double previous = 0;
            for (int step = 0; step <= 32; step++) {
                struct glass_shape s = pane;
                s.beside = step / 32.;
                double g[4];
                memcpy(g, same, sizeof g);
                glass_beside(g, level, from, &s, dark);
                assert(fabs(glass_luma(g) - level) < 1e-12 && g[3] == 1);
                if (!step) assert(!memcmp(g, same, sizeof g));
                else assert(g[0] - g[2] > previous && g[0] < from[0] && g[2] > from[2]);
                previous = g[0] - g[2];
            }
            double uniform[4];
            memcpy(uniform, from, sizeof uniform);
            glass_beside(uniform, glass_luma(from), from, &pane, dark);
            for (int k = 0; k < 4; k++) assert(fabs(uniform[k] - from[k]) < 1e-12);
            if (!(i % 64)) straight[i / 64] = previous;
        }
        if (dark) assert(straight[1] < straight[0] && straight[1] < straight[2]);
        else assert(straight[2] - straight[1] > straight[1] - straight[0] && straight[1] > straight[0]);
    }
}

int main(void) {
    lens_colour_response();
    display_steps();
    finished_tint();
    compact_response();
    regular_glow();
    regular_tint_colour();
    tint_line();
    tint_follows_glass();
    diffuse_tint();
    regular_tint_alpha();
    regular_tint_rim();
    tint_corner();
    regular_tint_wash();
    two_tones(); selected_tab(); selected_tab_surface(); selected_tab_detail();
    turned_glass();
    turned_ground();
    turned_cover();
    kept_ground();
    opaque_controls();
    opaque_past();
    kept_white();
    narrow_glass();
    translucent_stripe();
    diffuse_reflection();
    regular_rule_spread();
    regular_tinted_circle();
    phone_panes();
    outside_line();
    stroke_alpha();
    stroke_profile();
    stroke_strength();
    corner_outline();
    joined();
    corner_unions();
    corner_clips();
    corner_scales();
    glass_stack_rows();
    glass_bevel_row();
    glass_join_bevel_clip();
    glass_stripe_peak();
    glass_cell_filter();
    disjoint_blur();
    screen_cells();
    covers_kept();
    bar_ink();
    covers_few();
    blended_wide();
    recycled_wide();
    material_without_backdrop();
    measured_edge();
    edge_reach();
    edge_line();
    clear_rim();
    clear_tint_light();
    clear_tint_mix();
    clear_tint_edge_alpha();
    tint_past(6, 0, .25);     /* clear */
    tint_past(4, 0, .04);     /* regular */
    tint_past(5, 0, .04);
    tint_past(5, 1, .04);
    /* The white press attenuates excess red and reveals negative blue
       before the follow-up ink. It must not apply that blue twice. */
    tint_past(5 | 8, 0, .04);
    tint_past(5 | 8, 1, .04);
    clear_single_tap();
    clear_corners();
    edge_shadow();
    shadow_highlights();
    bevel_falloff();
    rim_end();
    wide_rim_clip();
    compact_coverage();
    scatter_luma();
    edge_wraps();
    faded_glass();
    cropped_group_backdrop();
    cropped_group_ink(35, 1, 1);
    cropped_group_ink(72, .5, 1.5);
    quarter_turn_border();
    stretched_group();
    backdrop_margin();
    outer_lens();
    outer_lens_alpha();
    crossing_lenses();
    through_wide(); clipped_solid(); fractional_solid(); cropped_gradient();
    return validate_clip() || stress();
}
