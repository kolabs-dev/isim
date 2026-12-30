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
static cairo_surface_t *begin_glass_data(uint32_t *px, int width, int height) {
    cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, width, height, width * 4);
    screen_cr = cairo_create(s);
    return s;
}
static void fill_pixels(uint32_t *px, int count, uint32_t argb) {
    for (int i = 0; i < count; i++) px[i] = argb;
}
static cairo_surface_t *begin_glass_solid(int width, int height, uint32_t argb) {
    cairo_surface_t *s = begin_glass_image(width, height);
    fill_pixels((uint32_t *)cairo_image_surface_get_data(s), width * height, argb);
    cairo_surface_mark_dirty(s);
    return s;
}
static void clip_rect(double x, double y, double w, double h) {
    cairo_rectangle(cr, x, y, w, h);
    cairo_clip(cr);
}
static uint32_t *glass_pixels(cairo_surface_t *s) {
    cairo_surface_flush(s);
    return (uint32_t *)cairo_image_surface_get_data(s);
}
static int channel_diff(uint32_t a, uint32_t b, int bits) {
    int most = 0;
    for (int c = 0; c < bits; c += 8)
        most = MAX(most, abs((int)(a >> c & 255) - (int)(b >> c & 255)));
    return most;
}
static void finish_glass_surface(cairo_surface_t *s) {
    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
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
        fill_pixels(result, w * h, 0xff334455);
        cairo_surface_t *s = begin_glass_data(result, w, h);
        isim_gfx_glass_shapes(2, shapes, NULL, NULL, spacings[i], 0);
        cairo_surface_flush(s);
        finish_glass_surface(s);
        if (i == 0 || i == 5) {
            assert(result[20 * w + 20] != 0xff334455);
            memcpy(reference, result, sizeof result);
        } else {
            assert(!memcmp(reference, result, sizeof result));
        }
    }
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
    cairo_surface_t *s = begin_glass_data(px, PANE_W, PANE_H);
    if (clip) clip_rect(clip[0], clip[1], clip[2], clip[3]);
    cairo_scale(cr, 3, 3);
    isim_gfx_glass(5, 20, 150, 160, 22, tint, flags);
    cairo_surface_flush(s);
    finish_glass_surface(s);
    return px;
}
static int channel(const uint32_t *px, int x, int y, int shift) { return px[y * PANE_W + x] >> shift & 255; }

/* The line at (x, y), left of a pane, against the colour a little further out, which has the pane's shadow as well. */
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
        static const uint32_t behind[] = { 0xffff6744, 0xff0092f5, 0xfff2f2f7 };
        for (int i = 0; i < 3; i++) {
            px = pane(behind[i], NULL, flags, NULL);
            deepened(px, left - 1, midy, dark && !clear);
            free(px);
        }
        px = pane(0xff5a6478, tint, flags, NULL);
        assert(channel(px, midx, top, 8) > channel(px, midx, midy, 8) + 20);
        { int more = channel(px, left, midy, 8) - channel(px, midx, midy, 8); assert(flags ? abs(more) <= 2 : more > 5 && more < 18); }
        int red = channel(px, left - 1, midy, 16), blue = channel(px, left - 1, midy, 0);
        if (dark) deepened(px, left - 1, midy, 0); else assert(blue > 0x78 && red < 0x5a / 3);
        free(px);
    }
}

/* Largest difference between two panes in any channel. */
static int peak(const uint32_t *a, const uint32_t *b) {
    int most = 0;
    for (int i = 0; i < PANE_W * PANE_H; i++)
        most = MAX(most, channel_diff(a[i], b[i], 32));
    return most;
}

/* Fading a tint in or out must not make the edges jump at either end, or on the way. */
static void tint_fade(void) {
    const uint32_t backdrops[] = {0xff5a6478, 0xffe0c040};
    for (int k = 0; k < 2; k++)
        for (int flags = 0; flags < 4; flags++) {
            double tint[] = {.1, .5, .8, 1e-6};
            uint32_t *last = pane(backdrops[k], NULL, flags, NULL), *next = pane(backdrops[k], tint, flags, NULL);
            assert(peak(last, next) <= 1);
            free(next);
            for (int step = 1; step <= 8; step++) {
                tint[3] = step / 8.;
                next = pane(backdrops[k], tint, flags, NULL);
                assert(peak(last, next) <= 2 * 256 / 8);      /* highlights amplify the change of colour */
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
    cairo_surface_t *s = begin_glass_data(px, W, H);
    if (clipped) clip_rect(0, 0, W, 200);      /* the strip is outside what is redrawn */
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
    cairo_surface_t *s = begin_glass_data(px, SIZE, SIZE);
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
            for (int x = 36; x < 3 * side / 2; x++) assert(left[row + x] == grey[row + first + x]);
            free(grey); free(red); free(left);
        }
}

/* Glass and materials over a gradient through colours beyond sRGB see more than the screen shows, but only where that
   gradient is what they are over. Here is one pixel under either, after different drawings that look the same. */
enum wide_case { PLAIN, WIDE, SEE_THROUGH, OFFSCREEN, SOLID, NEXT_FRAME, WIDE_CASES };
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
        cairo_surface_t *s = begin_glass_image(330, 330);
        isim_frame_begin();
        cairo_identity_matrix(cr);
        cairo_scale(cr, 3, 3);
        wide_fill(wide, 1, 110, 110);
        double full[] = {ink[0], ink[1], ink[2], 1};
        if (how == 1 || how == 2) isim_gfx_push_group();
        if (how == 3) clip_rect(0, 0, 40, 110);
        cairo_rectangle(cr, 10, 10, 60, 60);
        fill_exact(how == 2 ? full : ink, 0);
        if (how == 1 || how == 2) isim_gfx_pop_group(how == 2 ? .5 : 1);
        const uint32_t *px = glass_pixels(s);
        seen[how] = px[AT];
        assert(px[OUT] == 0xff00b3ff);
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
        finish_glass_surface(s);
    }
}

/* Cropping a group must preserve the unclamped gradient behind the pane,
   whether painted in the group itself or sampled from its parent. */
static uint32_t group_gradient(int crop, int parent, int turn, int wide) {
    cairo_surface_t *s = begin_glass_image(384, 320);
    isim_frame_begin();
    if (parent) wide_fill((double[]){1.09, -.15, .12}, 1, 384, 320);
    if (crop) clip_rect(16, 16, 352, 288);
    isim_gfx_push_group();
    cairo_surface_t *g = cairo_get_group_target(cr);
    if (!parent) wide_fill((double[]){1.09, -.15, .12}, 1, 384, 320);
    if (!wide) isim_host_forget_gradients(parent ? s : g);
    clip_rect(148, 128, 88, 64);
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
    cairo_surface_t *s = begin_glass_image(SIZE, SIZE);
    cairo_t *screen = cr;
    isim_frame_begin();
    cairo_identity_matrix(cr);
    cairo_scale(cr, 3, 3);
    int under = kind == WIDE || kind == SEE_THROUGH || kind == SOLID || kind == NEXT_FRAME;
    wide_fill(under ? wide : plain, 1, 110, 110);
    cairo_save(cr);
    switch (kind) {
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
    case SOLID: {
        const double rgb[] = {0, .7, .9, 1};
        isim_gfx_fill_rounded(0, 0, 110, 110, 0, rgb);
        break;
    }
    case NEXT_FRAME:
        isim_frame_begin();
        cairo_identity_matrix(cr);
        cairo_scale(cr, 3, 3);
        wide_fill(plain, 1, 110, 110);
        break;
    default: break;
    }
    cairo_restore(cr);
    if (flags < 0)
        isim_gfx_backdrop_tone(10, 10, 90, 90, 20, 6, tone);
    else
        isim_gfx_glass(10, 10, 90, 90, 20, NULL, flags);
    uint32_t px = glass_pixels(s)[AT];
    finish_glass_surface(s);
    return px;
}
static void wide_backdrop(void) {
    for (int flags = -1; flags < 4; flags++) {
        uint32_t plain = wide_pixel(PLAIN, flags), wide = wide_pixel(WIDE, flags);
        int red = (int)(plain >> 16 & 255) - (int)(wide >> 16 & 255), green = (int)(wide >> 8 & 255) - (int)(plain >> 8 & 255);
        assert(plain != wide && red >= 0 && (flags >= 0 && flags & 1 ? 1 : red > 15));
        if (flags >= 0)
            assert(green > 0);
        for (int kind = SEE_THROUGH; kind < WIDE_CASES; kind++) {
            uint32_t px = wide_pixel(kind, flags), want = kind == SEE_THROUGH ? wide : plain;
            int most = channel_diff(px, want, 32);
            if (most > (flags < 0))
                fprintf(stderr, "wide case %d, flags %d: %08x instead of %08x\n", kind, flags, px, want);
            assert(most <= (flags < 0));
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
    cairo_surface_t *s = begin_glass_data(&pixels[0][0], N, N);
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
    cairo_surface_t *s = begin_glass_data(&pixels[0][0], N, N);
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

/* A strip 6 pixels wide under a very wide blur between two bright halves must not bleed outside pixels in. */
static void narrow_material(void) {
    const double tone[5] = { 0, 1, 0, 0, 0 };
    for (int sigma = 1; sigma <= 64; sigma *= 4) {
        cairo_surface_t *s = begin_glass_image(60, 40);
        cairo_set_source_rgb(cr, 1, 1, 1); cairo_paint(cr);
        cairo_set_source_rgb(cr, .2, .4, .6); cairo_rectangle(cr, 27, 5, 6, 30); cairo_fill(cr);
        isim_gfx_backdrop_tone(27, 5, 6, 30, 0, sigma, tone);
        const uint32_t *px = glass_pixels(s);
        for (int y = 0; y < 40; y++)
            for (int x = 0; x < 60; x++)
                assert(px[y * 60 + x] == (x >= 27 && x < 33 && y >= 5 && y < 35 ? 0xff336699 : 0xffffffff));
        finish_glass_surface(s);
    }
}

/* A broad lens samples beyond the edge and outward from the
   centre. A blue band with red beyond its ends reflects red on
   both sides, even while the edge itself is under the band. */
static void glass_reflected_light(void) {
    enum { W = 960, H = 720, T = 180, CX = W / 2 };
    for (int width = 201; width <= 204; width += 3) for (int dark = 0; dark < 2; dark++) {
        cairo_surface_t *s = begin_glass_image(W, H);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                px[y * W + x] = y < T - 30 ? (fabs(x + .5 - CX) < width ? 0xff0000ff : 0xffff0000) : 0xff101010;
        cairo_surface_mark_dirty(s);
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

/* Regular tinted glass over grey: a neutral tint stays neutral, while a coloured tint deepens
   its weak channels in light mode and lifts them over bright backdrops in dark mode. */
static uint32_t body_over_grey(const double *tint, double grey, int dark) {
    enum { W = 160, MID = (W + 1) * (W / 2) };
    cairo_surface_t *s = begin_glass_image(W, W);
    cairo_set_source_rgb(cr, grey, grey, grey); cairo_paint(cr);
    isim_gfx_glass(6, 6, W - 12, W - 12, 8, tint, 4 | dark);
    uint32_t p = glass_pixels(s)[MID];
    glass_ground_clear();
    finish_glass_surface(s);
    return p;
}
static void regular_tint_colour(void) {
    const double blue[] = { .34, .30, .94, 1 }, neutral[] = { .5, .5, .5, 1 };
    for (int dark = 0; dark <= 1; dark++) {
        uint32_t g = body_over_grey(neutral, .45, dark);
        assert((g >> 16 & 255) == (g >> 8 & 255) && (g >> 8 & 255) == (g & 255));
        uint32_t mid = body_over_grey(blue, .45, dark), hi = body_over_grey(blue, .8, dark);
        double mr = (mid >> 16 & 255) / 255., mg = (mid >> 8 & 255) / 255., mb = (mid & 255) / 255.;
        double hg = (hi >> 8 & 255) / 255.;
        if (dark) {
            assert(mg > blue[1] && fabs(255 * (mb - blue[2])) < 3);
            assert(255 * (hg - blue[1]) > 16);
        } else {
            assert(mb < blue[2] && mr < blue[0] && mg - blue[1] < 1.5 * (mb - blue[2]));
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
        const uint32_t *px = glass_pixels(s);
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
            clip_rect(W / 2, Y, 1, 1);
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
                if (clipped) clip_rect(W / 2 - 24, H / 2 - 1, 48, 2);
                cairo_scale(cr, 3, 3);
                isim_gfx_glass(10, (180 - heights[k]) / 2., 220, heights[k], 16, NULL, dark | 4);
                const uint32_t *row = glass_pixels(s) + (H / 2) * W + W / 2 - 24;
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
    for (int clear = 0; clear <= 1; clear++) {
        uint32_t line[96];
        for (int clipped = 0; clipped <= 1; clipped++) {
            cairo_surface_t *s = begin_glass_image(W, H);
            glass_ground_clear();
            cairo_scale(cr, 3, 3);
            isim_path_gradient(2, 0, geom, 5, location, color, 5 | (2 << 3), 0, NULL);
            const uint32_t *row = glass_pixels(s) + (H / 2) * W;
            const struct wide_list *gradients = cairo_surface_get_user_data(s, &wide_key);
            assert(gradients && gradients->n == 1);
            const struct wide_gradient *w = &gradients->at[0];
            double rgb[3];
            assert(isim_host_gradient_sample(w->shown, 146, 82, rgb, 1));
            assert(rgb[0] < -.01 && rgb[1] > .5 && rgb[2] > .6);
            uint32_t page = row[W / 2];
            int under = row[W / 2 - 9] >> 8 & 255, replacement = row[W / 2 + 9] >> 8 & 255;
            cairo_save(cr);
            if (clipped) clip_rect(117, 61, 58, 42);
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
            glass_ground_clear();
            finish_glass_surface(s);
        }
    }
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
        uint32_t p = glass_pixels(s)[AT];
        assert((p & 0xff00ffffu) == 0xff000000u);
        int red = p >> 16 & 255;
        if (cover) assert(!red);
        else if (clear) assert(red > 10 && red < 24);
        else assert(red <= 6);
        finish_glass_surface(s);
    }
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
            if (pass == PARTIAL) clip_rect(74, 63, 28, 6);
            const double panes[] = { 40, 34, 96, 64, 13, 16, 54, 18, 18, 9 };
            isim_gfx_glass_shapes(layers, panes, NULL, NULL, 10, clear | 4);
            const uint32_t *row = glass_pixels(s) + 66 * sc * w + 74 * sc;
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
}

/* A control on glass must not change its look in one frame when the glass behind it fades, slides away, or carries an
   opaque card that fades with it. The ends of a sweep still are the plain and the fully nested control, to the byte,
   and a small repaint shows the same as a full one. */
static void nested_sweeps(void) {
    enum { SC = 3, W = 150 * SC, H = 100 * SC, CW = 44, CH = 30, FADE, FADE_CARD, OUT_X, KINDS };
    static const char *names[] = { "fade", "fade with a card", "control across" };
    static const int styles[] = { 0, 3 };
    static uint32_t first[CW * SC * CH * SC], last[CW * SC * CH * SC], ends[2][CW * SC * CH * SC];
    for (int kind = FADE; kind < KINDS; kind++) for (size_t si = 0; si < sizeof styles / sizeof *styles; si++) {
        int style = styles[si], worst = 0, change = 0, frames = kind <= FADE_CARD ? 17 : 19;
        double worst_mean = 0;
        for (int f = -2; f < frames; f++) for (int clipped = 0; clipped <= (f == frames / 3); clipped++) {
            cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
            uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
            for (int i = 0; i < W * H; i++) px[i] = i / W / 30 & 1 ? 0xff202020 : 0xffb0a090;
            cairo_surface_mark_dirty(s);
            screen_cr = cairo_create(s);
            cairo_scale(cr, SC, SC);
            double t = 4 * dmax(0, f) / SC, x = 50 + (kind == OUT_X ? t : 0), y = 34;
            double right = kind == OUT_X ? 95 : 130;
            if (f != -1) {
                double a = f == -2 ? 1 : f / 16.;
                if (kind <= FADE_CARD) isim_gfx_push_group();
                assert(glass_begin_batch());
                glass_ground_add(20, 10, right - 20, 80, 8, style & 1, 0);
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
                if (f == frames - 1) assert(!memcmp(last, ends[kind > FADE_CARD], sizeof last));
            }
            finish_glass_surface(s);
        }
        printf("nested glass, %s, %s %s: %d codes of change, at most %d a frame, %.2f on average\n", names[kind - FADE],
               style & 1 ? "dark" : "light", style & 2 ? "clear" : "regular", change, worst, worst_mean);
        fflush(stdout);
        assert(change >= 30);
        assert(worst <= 2 + 2. * change / (frames - 1));
    }
    screen_cr = NULL;
}

static double nested_part(const double *shape) { return glass_backing(shape, 1).all; }

static void ISIM_GUEST_ABI erase_group(void *ctx, uint32_t *px, int w, int h, int stride, double x, double y, double sc) {
    (void)ctx; (void)x; (void)y; (void)sc;
    for (int j = 0; j < h; j++) memset(px + (size_t)j * stride, 0, (size_t)w * sizeof *px);
}

/* Exercise each exit on an opaque fill above a pane and on a second,
   newly drawn pane. Test before a subsequent push could clean anything up. */
static void glass_effect_groups(void) {
    enum { PLAIN, FAINT, FILTER, BLUR, MATRIX, SHADE, MASK, MASK_FULL, MASK_FAINT,
           STENCIL, TINT, HIDDEN, COUNT, W = 144 };
    const double fill[] = { .6, .5, .3, 1 }, shadow[] = { 0, 0, 0, .4 };
    const double child[] = { 82, 21, 20, 20, 10 };
    for (int kind = 0; kind < COUNT; kind++) {
        cairo_surface_t *s = begin_glass_image(W, W);
        isim_gfx_glass_ground(0, 0, 60, 64, 1, NULL, 0, 0);
        cairo_rectangle(cr, 4, 3, 131, 87);
        cairo_clip(cr);
        isim_gfx_push_group();
        isim_gfx_fill_rounded(10, 10, 40, 32, 0, fill);
        isim_gfx_glass(68, 6, 60, 60, 4, NULL, 4);
        assert(nested_part(child) == 1);
        double v[30] = { 0 };
        switch (kind) {
        case PLAIN: isim_gfx_pop_group(1); break;
        case FAINT: isim_gfx_pop_group(.5); break;
        case FILTER: case BLUR: case MATRIX:
            if (kind == BLUR) v[20] = 3;
            if (kind == MATRIX) { v[0] = v[6] = v[12] = v[29] = 1; v[18] = .5; }
            isim_gfx_pop_group_filtered(v, 1, 0, 0, W, W);
            break;
        case SHADE: isim_gfx_pop_group_shaded(erase_group, NULL, 0, 1, 0, 0, W, W); break;
        case MASK: case MASK_FULL: case MASK_FAINT:
            isim_gfx_push_group();
            isim_gfx_glass_ground(0, 0, W, W, 0, NULL, 0, 0);
            isim_gfx_fill_rounded(0, 0, kind == MASK ? 30 : W, W, 0, fill);
            isim_gfx_pop_group_masked(kind == MASK_FAINT ? .5 : 1);
            break;
        case STENCIL: isim_gfx_pop_group_shadow(shadow, 4, 0, 2); break;
        case TINT: isim_gfx_pop_group_tinted(fill, 1); break;
        case HIDDEN: isim_gfx_pop_group(0); break;
        }
        for (int i = 0; i < glass_ground.covers; i++) assert(glass_ground.cover[i].group == s);
        for (int i = 0; i < glass_ground.n; i++) assert(glass_ground.pane[i].layer == 0);
        cairo_surface_flush(s);
        const uint32_t *px = (const uint32_t *)cairo_image_surface_get_data(s);
        for (int y = 11; y < 40; y += 12) for (int x = 11; x < 48; x += 8)
            assert(!!isim_host_on_glass(x, y, 1, 1) == ((px[y * W + x] >> 24) != 255));
        int intact = kind == PLAIN || kind == FILTER || kind == MASK_FULL;
        int faint = kind == FAINT || kind == MASK_FAINT;
        assert(nested_part(child) == (intact ? 1 : faint ? .5 : 0));
        if (faint) assert(isim_host_on_glass(82, 21, 20, 20));
        if (kind == HIDDEN || kind == STENCIL || kind == SHADE || kind == MASK)
            assert(!isim_host_on_glass(82, 21, 20, 20));
        for (int i = 0; i < 8; i++) {
            isim_gfx_push_group();
            isim_gfx_glass_ground(68, 6, 60, 60, 4, NULL, 0, 0);
            if (i & 1) isim_gfx_pop_group_filtered(NULL, 1, 0, 0, W, W); else isim_gfx_pop_group(1);
            assert(glass_ground.n == 2 && isim_host_on_glass(12, 46, 4, 4));
        }
        finish_glass_surface(s);
    }
}

static int stress(void) {
    glass_effect_groups();
    glass_spread_order();
    glass_sampled_backdrop();
    glass_colour_ink();
    nested_glass();
    nested_sweeps();
    spacing_bounds();
    edge_light();
    edge_colour();
    glass_reflected_light();
    material_partial_blocks();
    material_tone_order();
    narrow_material();
    wide_backdrop();
    tint_fade();
    partial_redraw();
    srand(8);
    for (int k = 0; k < 40; k++) {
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

/* The highlight on clear glass: a channel that is brighter below gets more of it,
   and the pixels the edge runs through are mixed before the light is cut off at white. */
static void clear_rim(void) {
    enum { W = 1200, H = 480 };
    cairo_surface_t *s = begin_glass_solid(W, H, 0xff3060c0);
    cairo_scale(cr, 3, 3);
    double shape[] = { 50, 40 + 1 / 6., 300, 80, 28 };
    isim_gfx_glass_shapes(1, shape, NULL, NULL, 0, 2);
    const uint32_t *px = glass_pixels(s);
    uint32_t half = px[120 * W + 600], first = px[121 * W + 600], inner = px[126 * W + 600];
    int red = (int)(first >> 16 & 255) - (int)(inner >> 16 & 255), green = (int)(first >> 8 & 255) - (int)(inner >> 8 & 255);
    printf("clear rim: edge pixel %08x, first %08x, inside %08x\n", half, first, inner); fflush(stdout);
    assert(red > 60 && green > red + 8);
    assert((half & 255) > (192 + 255) / 2 + 4);      /* white itself would stop there */
    finish_glass_surface(s);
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
                cairo_surface_t *s = begin_glass_data(px[a], W, H);
                cairo_scale(cr, 3, 3);
                tints[t][3] = a / 2.;
                isim_gfx_glass(4, 4, 52, 40, 10, a ? tints[t] : NULL, flags[f]);
                cairo_surface_flush(s);
                finish_glass_surface(s);
            }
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
        const uint32_t *px = glass_pixels(s);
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
        cairo_surface_t *s = begin_glass_image(W, W);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        for (int k = 0; k < W * W; k++) px[k] = k % W >= 72 && k % W < 108 ? stripe : page[i];
        cairo_surface_mark_dirty(s);
        clip_rect(X, Y, 1, 1);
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
        cairo_surface_t *s = begin_glass_image(W, W);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        for (int i = 0; i < W * W; i++) {
            int x = i % W, inset = x < W / 2 ? x : W - 1 - x;
            px[i] = inset >= 35 * 3 && inset < 38 * 3 ? 0xffffffff : 0xff000000;
        }
        cairo_surface_mark_dirty(s);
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
            if (pass == CLIP) clip_rect(80, 114, 12, 4);
            isim_gfx_glass(37, 36, 98, 76, 16, NULL, 0);
            uint32_t *px = glass_pixels(s);
            result[pass] = px[115 * sc * w + 86 * sc];
            if (pass == CLIP) assert((px[118 * sc * w + 86 * sc] & 255) == 255);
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
        clip_rect(.5 * rect[i][0], .5 * rect[i][1], .5 * rect[i][2], .5 * rect[i][3]);
        isim_gfx_glass(16.25, 24.25, 223.5, 72, 28, NULL, 2);
        uint32_t *px = glass_pixels(s);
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
        glass_ground_clear();
        finish_glass_surface(s);
    }
}

/* Glass and materials in a view with an opacity are over what is behind that view: each pixel is the backdrop's and the
   plain glass's, mixed by the opacity. Its own content counts too, and nothing else in the group changes. */
static uint32_t *faded(int groups, double alpha, int kind, int flags) {
    enum { W = 510, H = 480 };
    uint32_t *px = malloc(W * H * sizeof *px);
    assert(px);
    for (int i = 0; i < W * H; i++) px[i] = i % W / 30 % 2 ? 0xff2060f0 : 0xfff0a030;
    cairo_surface_t *s = begin_glass_data(px, W, H);
    cairo_scale(cr, 3, 3);
    const double tone[] = { .1, 1, .8, 0, 0 };
    if (groups) clip_rect(3, 2, 164, 156);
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
        for (int groups = 1; groups <= 3; groups += 2) {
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
                uint32_t *bg = glass_pixels(s);
                for (int i = 0; i < W * H; i++) bg[i] = (uint32_t)(i % W) << 24;
                cairo_surface_mark_dirty(s);
            }
            cairo_set_source_rgb(cr, white, white, white);
            cairo_rectangle(cr, 0, 0, X, H);
            cairo_fill(cr);
            memcpy(page, glass_pixels(s), sizeof page);
            if (clipped) clip_rect(X, Y, cw, ch);
            isim_gfx_push_group();
            if (kind == OBLIQUE) {
                clip_rect(X, Y, cw, ch);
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

/* A turned pane is the upright one, turned: also its light, and not a plainer look. Quarter turns are exact. */
static uint32_t *turned(int quarters, double degrees, int flags) {
    enum { N = 660 };
    uint32_t *px = malloc(sizeof *px * N * N);
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
        int u = x, v = y;
        for (int q = 0; q < quarters; q++) { int t = u; u = v; v = N - 1 - t; }
        px[y * N + x] = degrees ? 0xff5a6478 : 0xff000000u | (uint32_t)(60 + u / 6) << 16 | (uint32_t)(60 + v / 5) << 8 | 0x78;
    }
    cairo_surface_t *s = begin_glass_data(px, N, N);
    cairo_translate(cr, N / 2, N / 2);
    if (degrees) cairo_rotate(cr, degrees * M_PI / 180);
    else if (quarters) { static const double turn[][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
        cairo_matrix_t m; cairo_matrix_init(&m, turn[quarters][0], turn[quarters][1], -turn[quarters][1], turn[quarters][0], 0, 0); cairo_transform(cr, &m); }
    cairo_scale(cr, 3, 3);
    isim_gfx_glass(-60, -35, 120, 70, 20, NULL, flags);
    cairo_surface_flush(s);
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
                worst = MAX(worst, channel_diff(px[y * N + x], upright[v * N + u], 24));
            }
            assert(worst <= 2);
            free(px);
        }
        free(upright);
        uint32_t *flat = turned(0, 1e-9, flags), *px = turned(0, 30, flags);
        assert(channel_diff(px[N / 2 * N + N / 2], flat[N / 2 * N + N / 2], 24) <= 2);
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
        cairo_surface_t *s = begin_glass_data(px, N, N);
        glass_ground_clear();
        cairo_translate(cr, N / 2, N / 2);
        cairo_rotate(cr, degrees * M_PI / 180);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(-60, -35, 120, 70, 20, NULL, 0);
        cairo_surface_flush(s);
        assert(glass_ground.on == cr && glass_ground.n == 1 && !glass_past.at);
        const struct glass_past *past = &glass_ground.pane[0].past;
        int beyond = 0;
        for (int i = 0; past->at && i < 3 * past->w * past->h; i++) beyond += past->at[i] != 0;
        if (!degrees) assert(beyond > 100);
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
        finish_glass_surface(s); free(px);
    }
}

/* A control filled with an opaque colour hides the glass it is on: its label is mixed with that colour as anywhere else.
   Around the control, and where the fill was clipped, thin or in a group that is, ink is still on the glass. */
enum cover_shape { NO_FILL, BOX, CAPSULE, OVAL, SHADED_CLIP, ADDED, TAKEN, FILLS };
enum cover_how { DIRECT, GROUPED, GROUPS, HALF_CLIPPED, ROUND_CLIP, TURNED, LABEL_AFTER_GROUP, FAINT_GROUP, SHADOW_GROUP, NEW_GLASS, HOWS };
enum { COVER_W = 360, COVER_H = 180 };
static const double cover_white[] = { 1, 1, 1, 1 }, cover_blue[] = { 0, 145 / 255., 1, 1 };
static void cover_fill(int shape) {
    const double geom[] = { 0, 0, 110, 0 }, locs[] = { 0, 1 }, stops[] = { 0, 145 / 255., 1, 1, 0, 145 / 255., 1, 1 };
    switch (shape) {
    case BOX: isim_gfx_fill_rounded(30, 15, 60, 30, 0, cover_blue); break;
    case CAPSULE: isim_gfx_fill_rounded(30, 15, 60, 30, 15, cover_blue); break;
    case OVAL: isim_gfx_fill_ellipse(30, 15, 60, 30, cover_blue); break;
    case SHADED_CLIP:
        isim_gfx_save(); isim_gfx_clip_rounded(30, 15, 60, 30, 8); isim_path_gradient(2, 0, geom, 2, locs, stops, 1, 0, NULL); isim_gfx_restore(); break;
    case ADDED: case TAKEN: isim_gfx_set_blend(shape == ADDED ? 1 : 6); isim_gfx_fill_rounded(8, 4, 104, 52, 0, cover_blue); isim_gfx_set_blend(0); break;
    }
    isim_path_begin();
}
static uint32_t *control(int shape, int how, int glass, int text, double x1, double x2) {
    uint32_t *px = malloc(COVER_W * COVER_H * sizeof *px);
    assert(px);
    fill_pixels(px, COVER_W * COVER_H, shape == TAKEN ? 0xffff91ff : 0xff000000);
    cairo_surface_t *s = begin_glass_data(px, COVER_W, COVER_H);
    glass_ground_clear();
    cairo_scale(cr, 3, 3);
    if (how == TURNED) { cairo_translate(cr, 60, 30); cairo_rotate(cr, .1); cairo_translate(cr, -60, -30); }
    if (glass) isim_gfx_glass_ground(10, 5, 100, 50, 1, NULL, 0, 0);
    isim_gfx_save();
    int groups = how == GROUPED || how == LABEL_AFTER_GROUP || how == FAINT_GROUP || how == SHADOW_GROUP ? 1 : how == GROUPS ? 3 : 0, after = groups && how >= LABEL_AFTER_GROUP;
    for (int i = 0; i < groups; i++) {
        if (i == 1) { cairo_new_path(cr); clip_rect(20, 10, 80, 40); }
        isim_gfx_push_group();
    }
    isim_gfx_save();
    if (how == HALF_CLIPPED) clip_rect(0, 0, 60, 60);
    if (how == ROUND_CLIP) isim_gfx_clip_rounded(20, 10, 40, 40, 20);
    cover_fill(shape);
    isim_gfx_restore();
    if (after && how != SHADOW_GROUP) isim_gfx_pop_group(how == FAINT_GROUP ? .5 : 1);
    if (how == SHADOW_GROUP) {
        isim_gfx_pop_group_shadow((const double[]){ 0, 0, 0, .1 }, 1, 0, 0);
        isim_gfx_push_group();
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
    const uint32_t white = 0xffffffff, on_page = 0xfff6f6f6, on_blue = 0xfff6ffff;
    for (int shape = BOX; shape <= SHADED_CLIP; shape++) {
        for (int how = DIRECT; how <= LABEL_AFTER_GROUP; how++) {
            if (how == HALF_CLIPPED || how == ROUND_CLIP) {
                assert(control_pixel(shape, how, 45, 75, 50) == white);
                assert(control_pixel(shape, how, 45, 75, 70) == on_page);
                assert(control_pixel(shape, how, 41, 85, 50) == white);
                continue;
            }
            for (int text = 0; text < 2; text++) {
                uint32_t *glass = control(shape, how, 1, text, 40, 80), *plain = control(shape, how, 0, text, 40, 80);
                for (int i = 0; how == TURNED && text && i < COVER_W * COVER_H; i++)
                    assert(channel_diff(glass[i], plain[i], 32) <= 2);
                assert((how == TURNED && text) || !memcmp(glass, plain, sizeof *plain * COVER_W * COVER_H));
                free(glass); free(plain);
            }
        }
        assert(control_pixel(shape, FAINT_GROUP, 45, 75, 60) == on_blue);
        assert(control_pixel(shape, SHADOW_GROUP, 45, 75, 60) == on_page);
        assert(control_pixel(shape, NEW_GLASS, 45, 75, 60) == on_blue);
        assert(control_pixel(shape, DIRECT, 12, 80, 50) == white && control_pixel(shape, DIRECT, 12, 80, 20) == on_page);
        assert(control_pixel(shape, DIRECT, 12, 50, 45) == white && control_pixel(shape, DIRECT, 12, 50, 20) == on_page);
    }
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
        cairo_save(cr);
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

/* Panes and covers stay isolated across offscreen contexts and swapped Cairo targets,
   preserve shared past history when one sibling is covered, and scale past initial capacity. */
static void covers_kept(void) {
    const double two[] = { 10, 5, 40, 40, 10, 60, 5, 40, 40, 10 };
    cairo_surface_t *s = begin_glass_image(COVER_W, COVER_H), *other = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 50, 50);
    glass_ground_clear();
    cairo_scale(cr, 3, 3);
    cairo_set_source_rgb(cr, 1, .1, 0); cairo_paint(cr);
    isim_gfx_glass_shapes(2, two, NULL, NULL, 0, 0);
    struct glass_past *past = glass_past_of(1);
    assert(glass_ground.n == 2 && past && past->at && past == glass_past_of(2));
    const float *at = past->at;
    isim_gfx_fill_rounded(58, 3, 44, 44, 0, cover_blue);
    isim_gfx_fill_rounded(30, 15, 18, 20, 0, cover_blue);
    assert(glass_ground.n == 1 && glass_past_of(1) && glass_past_of(1)->at == at);
    assert(isim_host_on_glass(12, 20, 10, 10) && !isim_host_on_glass(32, 20, 10, 10) && !isim_host_on_glass(70, 20, 20, 20));
    assert(isim_gfx_offscreen_begin(120, 60, 1, 1));
    assert(!glass_ground.n && !isim_host_on_glass(12, 20, 10, 10));
    isim_gfx_glass_ground(10, 5, 100, 50, 1, NULL, 0, 0);
    isim_gfx_fill_rounded(40, 15, 60, 30, 8, cover_blue);
    assert(!isim_host_on_glass(45, 20, 30, 20));
    isim_gfx_offscreen_end();
    cairo_t *bitmap = cairo_create(other), *was = isim_host_swap_cairo(bitmap);
    isim_gfx_fill_rounded(0, 0, 50, 50, 0, cover_blue);
    isim_gfx_push_group(); isim_gfx_fill_rounded(0, 0, 50, 50, 0, cover_blue); isim_gfx_pop_group(1);
    isim_host_swap_cairo(was);
    cairo_destroy(bitmap); cairo_surface_destroy(other);
    assert(glass_ground.n == 1 && glass_past_of(1)->at == at && isim_host_on_glass(12, 20, 10, 10) && !isim_host_on_glass(32, 20, 10, 10));
    for (int i = 0; i < 130; i++) {
        isim_gfx_glass_ground(10 + i % 7, 5, 90, 50, 1, NULL, 0, 0);
        assert(isim_host_on_glass(45, 20, 30, 20));
        isim_gfx_fill_rounded(30, 15, 60, 30, i % 3, cover_blue);
        assert(!isim_host_on_glass(45, 20, 30, 20) && isim_host_on_glass(20, 20, 5, 10));
    }
    isim_gfx_fill_rounded(0, 0, 120, 60, 0, cover_blue);
    assert(!glass_ground.n && !glass_ground.covers);
    finish_glass_surface(s);
}

/* The stripe is the same grey at a higher alpha. Both spreads stay below the glass's
   opacity floor, so the straight-through part should be even across the stripe. */
static void translucent_stripe(void) {
    enum { W = 480, H = 360 };
    for (int dark = 0; dark < 2; dark++) {
        cairo_surface_t *s = begin_glass_image(W, H);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        for (int i = 0; i < W * H; i++) px[i] = i % W == W / 2 ? 0xc0606060 : 0x40202020;
        cairo_surface_mark_dirty(s);
        clip_rect(W / 2 - 4, H / 2, 9, 1);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(10, 15, 140, 89, 20, NULL, dark);
        const uint32_t *mid = glass_pixels(s) + H / 2 * W + W / 2;
        for (int x = -3; x <= 3; x++)
            assert(channel_diff(mid[x], mid[-4], 32) <= 1);
        finish_glass_surface(s);
    }
}

/* A pinhole in white leaves a transparent pixel just outside the pane.
   Its stroke sees the bright blur, even where the glass has no coverage. */
static void stroke_alpha(void) {
    enum { W = 120, at = 60 * W + 59 };
    for (int i = 0; i <= 2; i++) {
        cairo_surface_t *s = begin_glass_solid(W, W, 0xffffffff);
        glass_pixels(s)[at] = 0;
        cairo_surface_mark_dirty(s);
        clip_rect(59, 60, 1, 1);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(20, -50, 140, 140, 16, (double[]){ 1, 1, 1, i / 4. }, 0);
        uint32_t p = glass_pixels(s)[at];
        assert((p >> 24) > 0 && (p >> 24) < 255);
        for (int c = 0; c < 24; c += 8) assert((p >> c & 255) <= (p >> 24));
        glass_ground_clear();
        finish_glass_surface(s);
    }
}

static struct glass_shape outline_shape(double r, double w, double h) {
    struct glass_shape s = { .hx = w / 2 - r, .hy = h / 2 - r, .radius = r };
    s.along[0] = fmin(r, 2 * s.hx); s.along[1] = fmin(r, 2 * s.hy);
    return s;
}

/* Rows skip panes that cannot be the closest, or blend. Small and uneven corners must not be skipped too early. */
static void corner_unions(void) {
    enum { W = 124, H = 117 };
    unsigned seed = 41;
#define NEXT(n) ((seed = seed * 1664525u + 1013904223u) >> 16) % (n)
    float *d = malloc(sizeof *d * W * H); int *near = malloc(sizeof *near * W * H);
    assert(d && near);
    for (int round = 0; round < 20; round++) {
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
    const int tiles[][2] = { { W, H }, { W, 1 }, { 23, 19 }, { 41, 37 } };
    static uint32_t page[W * H], full[W * H], part[W * H];
    for (int i = 0; i < W * H; i++)
        page[i] = 0xff000000u | (uint32_t)(i % W) << 16 | (uint32_t)(i / W) << 8 | (i / 9 % 2 ? 190 : 60);
    for (int flags = 0; flags < 4; flags++) for (size_t t = 0; t < G_N_ELEMENTS(tiles); t++) {
        int dx = tiles[t][0], dy = tiles[t][1];
        uint32_t *pixels = t == 0 ? full : part;
        for (int y = 0; y < H; y += dy) for (int x = 0; x < W; x += dx) {
            int w = MIN(dx, W - x), h = MIN(dy, H - y);
            memcpy(pixels, page, sizeof page);
            cairo_surface_t *s = begin_glass_data(pixels, W, H);
            glass_ground_clear();
            clip_rect(x, y, w, h);
            cairo_scale(cr, 3, 3);
            isim_gfx_glass(9.2, 8.6, 57.3, 49.1, 17, NULL, flags);
            cairo_surface_flush(s);
            finish_glass_surface(s);
            if (!t) continue;
            for (int row = y; row < y + h; row++) {
                int at = row * W + x;
                assert(!memcmp(full + at, part + at, w * sizeof *part));
                memcpy(part + at, page + at, w * sizeof *part);
            }
            assert(!memcmp(part, page, sizeof page));
        }
    }
}

/* Direct two-dimensional convolution, including partial cells at each
   edge, grids shorter than the filter and multiple turns of its buffer. */
static void glass_cell_filter(void) {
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

/* A large pane's blur works on cells counted from the corner of the screen: a stripe moves with them in whole steps only, and
   neither the clip nor a group at an odd place changes a pixel. */
static void screen_cells(void) {
    enum { W = 600, H = 540 };
    uint32_t *px[3];
    for (int i = 0; i < 3; i++) {
        px[i] = malloc(sizeof **px * W * H);
        for (int k = 0; k < W * H; k++) px[i][k] = k % W / 20 % 2 ? 0xffffffff : k / W / 28 % 2 ? 0xff2040c0 : 0xff000000;
        cairo_surface_t *s = begin_glass_data(px[i], W, H);
        if (i) { clip_rect(i == 1 ? 1 : 7, i == 1 ? 5 : 11, 590, 500); cairo_push_group(cr); cairo_set_source_surface(cr, s, 0, 0); cairo_paint(cr); }
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(15, 12, 170, 150, 20, NULL, 0);
        if (i) { cairo_pop_group_to_source(cr); cairo_paint(cr); }
        cairo_surface_flush(s);
        finish_glass_surface(s);
    }
    for (int i = 1; i < 3; i++) for (int y = 200; y < 320; y++) for (int x = 210; x < 390; x++) assert(px[i][y * W + x] == px[0][y * W + x]);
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
        assert(isim_gfx_backdrop_tone(100, 100, 32, 32, 6, 3, tone) == (i == 0));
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
    finish_glass_surface(s);
}

/* A selected tab's pill has more colour and less light than the glass around it, none of the glass's rim,
   matches full redraw when clipped, and changes the colours of ink on it. */
static void selected_tab(void) {
    enum { W = 1200, H = 300 };
    static const double full[2][3] = { { 1.098, -.1688, 1.212 }, { .877, -.0735, 1.221 } }, blue[] = { 0, 145 / 255., 1, 1 };
    for (int dark = 0; dark < 2; dark++) for (int part = 1; part <= 2; part++) {
        uint32_t *saved = NULL;
        for (int clipped = 0; clipped <= (part == 2); clipped++) {
            cairo_surface_t *s = begin_glass_solid(W, H, 0xffa07868);
            glass_ground_clear();
            cairo_scale(cr, 3, 3);
            isim_gfx_glass(20, 20, 351, 62, 31, NULL, dark);
            const uint32_t *px = glass_pixels(s);
            uint32_t glass = px[150 * W + 600];
            if (clipped) clip_rect(175, 21, 46, 59);
            isim_gfx_glass_shapes(1, (double[]){ 150, 24, 96, 54, 27 }, NULL, NULL, part / 2., 32 | dark);
            cairo_surface_flush(s);
            double c[3], luma = 0, light = 0;
            for (int k = 0; k < 3; k++) c[k] = glass >> 8 * k & 255;
            luma = c[2] * .21 + c[1] * .72 + c[0] * .07;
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
            if (part == 2) {
                if (!clipped) {
                    saved = malloc((size_t)W * H * sizeof *saved);
                    assert(saved);
                    memcpy(saved, px, (size_t)W * H * sizeof *saved);
                } else {
                    for (int y = 63; y < 240; y++)
                        assert(!memcmp(px + y * W + 525, saved + y * W + 525, 138 * sizeof *px));
                    free(saved);
                }
            }
            glass_ground_clear();
            finish_glass_surface(s);
        }
    }
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--rim-only")) {
        compact_coverage();
        return 0;
    }
    regular_tint_colour();
    regular_tint_alpha();
    regular_tint_rim();
    selected_tab();
    turned_glass();
    turned_ground();
    opaque_controls();
    translucent_stripe();
    stroke_alpha();
    corner_unions();
    corner_clips();
    glass_cell_filter();
    screen_cells();
    covers_kept();
    bar_ink();
    material_without_backdrop();
    clear_rim();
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
    shadow_highlights();
    rim_end();
    wide_rim_clip();
    compact_coverage();
    faded_glass();
    cropped_group_backdrop();
    stretched_group();
    outer_lens();
    through_wide();
    clipped_solid();
    cropped_gradient();
    return validate_clip() || stress();
}
