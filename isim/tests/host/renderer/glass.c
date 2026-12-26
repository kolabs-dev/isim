/* Exercise glass shapes with different clip regions, transforms and target surfaces. */
#include "host.c"
#include <assert.h>
#include <float.h>
#include <cairo-pdf.h>
static int validate_clip(void) {
    int fail = 0;
    for (int kind = 0; kind < 4; kind++) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 160, 150);
        screen_cr = cairo_create(s);
        cairo_set_source_rgb(cr, .10, .40, .60);
        cairo_paint(cr);
        cairo_surface_flush(s);
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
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
        cairo_destroy(cr);
        cairo_surface_destroy(s);
    }
    screen_cr = NULL;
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
        cairo_destroy(cr);
        cairo_surface_destroy(s);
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
    cairo_destroy(cr);
    cairo_surface_destroy(s);
    screen_cr = NULL;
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
    cairo_destroy(cr);
    cairo_surface_destroy(s);
    screen_cr = NULL;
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
    cairo_destroy(cr);
    cairo_surface_destroy(s);
    screen_cr = NULL;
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
        cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
        for (int c = 0; c < 3; c++) {
            double is = .5 * ink[c] + .5 * wide[c];
            assert(abs((int)(seen[how] >> (16 - 8 * c) & 255) - (int)lround(255 * clamp01(is))) <= 1);
        }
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
    cairo_destroy(cr);
    cairo_surface_destroy(s);
    screen_cr = NULL;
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
    for (int n = 1; n <= MOST; n++)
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
                assert(gaussian_pass(px + first, n, LINES, across, along, sigmas[s]));
                for (int j = 0; j < LINES; j++)
                    for (int i = 0; i < n; i++)
                        for (int c = 0; c < 4; c++) {
                            size_t at = first + (size_t)j * along + (size_t)i * across + (size_t)c;
                            double sum = 0, total = 0;
                            for (int k = 0; k < n; k++) {
                                double w = abs(k - i) > ceil(3.5 * sigmas[s]) ? 0 : exp(-.5 * pow((k - i) / sigmas[s], 2));
                                sum += w * was[first + (size_t)j * along + (size_t)k * across + (size_t)c]; total += w;
                            }
                            assert(fabs(px[at] - sum / total) < 1e-5);
                            px[at] = was[at];
                        }
                assert(!memcmp(px, was, sizeof px));
            }
}
/* The same through the whole material: a strip 6 pixels wide under a very wide blur, between two bright halves. */
static void narrow_material(void) {
    const double tone[5] = { 0, 1, 0, 0, 0 };
    for (int sigma = 1; sigma <= 64; sigma *= 4) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 60, 40);
        screen_cr = cairo_create(s);
        cairo_set_source_rgb(cr, 1, 1, 1); cairo_paint(cr);
        cairo_set_source_rgb(cr, .2, .4, .6); cairo_rectangle(cr, 27, 5, 6, 30); cairo_fill(cr);
        isim_gfx_backdrop_tone(27, 5, 6, 30, 0, sigma, tone);
        cairo_surface_flush(s);
        const uint32_t *px = (const uint32_t *)cairo_image_surface_get_data(s);
        for (int y = 0; y < 40; y++)
            for (int x = 0; x < 60; x++)
                assert(px[y * 60 + x] == (x >= 27 && x < 33 && y >= 5 && y < 35 ? 0xff336699 : 0xffffffff));
        cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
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
/* Over white the coloured part of a light tint is a little brighter in the middle of the pane
   than in its own shadow, 10 points below the top. The neutral part stays at the same level. */
static void light_tint(void) {
    const double tints[][4] = { { .85, .45, .12, 1 }, { .12, .85, .65, 1 }, { .48, .48, .48, 1 } };
    for (size_t i = 0; i < sizeof tints / sizeof *tints; i++) {
        const double *t = tints[i];
        double white = fmin(t[0], fmin(t[1], t[2]));
        uint32_t *px = pane(0xffffffff, t, 0, NULL);
        for (int c = 0; c < 3; c++) {
            int shift = 16 - 8 * c, body = channel(px, 240, 300, shift), shadow = channel(px, 240, 90, shift);
            assert(fabs(shadow - 255 * t[c]) <= 1);
            if (t[c] == white) assert(body == shadow);
            else assert(body > shadow && body <= shadow + 3);
        }
        free(px);
    }
}

/* A tint in the dark brightens with what is behind it, a warm one and a small lens more so, and never beyond white. */
static void dark_tint(void) {
    const double blue[] = { 0, .57, 1, 1 }, orange[] = { 1, .57, .19, 1 };
    double share[2][2];
    for (int warm = 0; warm < 2; warm++)
        for (int large = 0; large < 2; large++) {
            const double *t = warm ? orange : blue;
            struct glass_shape s = { .tint = t, .tinted = 1, .large = large, .warm = glass_warm(t) };
            assert(s.warm == warm);
            double last = -1;
            for (int i = 0; i <= 20; i++) {
                double tone[3];
                glass_tint(tone, &s, i / 20., 1, 0, 1, 0);
                double now = (tone[1] - t[1]) / (.89 - t[1]);
                assert(tone[1] > last - .003 && now < .2 && (i || fabs(now) < .02));
                last = tone[1]; share[warm][large] = now;
            }
        }
    assert(share[1][0] > 1.2 * share[0][0] && share[1][1] > 1.2 * share[0][1]);
    assert(share[0][0] > 1.1 * share[0][1] && share[1][0] > 1.1 * share[1][1]);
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
                    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, SIDE, SIDE);
                    screen_cr = cairo_create(s);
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
                    cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
                }
    /* nonsense sizes and turned views are ignored */
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, SIDE, SIDE);
    screen_cr = cairo_create(s);
    float none[12] = { 0 };
    for (int k = 0; k < 4; k++) {
        if (k == 3) cairo_rotate(cr, .3);
        isim_gfx_glass_ground(0, 0, 20, k == 2 ? 90 : 20, 0, none, k == 1 ? 100000 : 2, k == 0 ? 0 : k == 1 ? 100000 : 2);
        assert(glass_ground.on == cr && glass_ground.n && !glass_ground.pane[glass_ground.n - 1].past.at);
        isim_gfx_glass_ground(0, 0, 0, 20, 0, none, 2, 2);
    }
    cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
}

static int stress(void) {
    spacing_bounds();
    edge_light();
    edge_colour();
    material_edges();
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
        cairo_destroy(cr);
        cairo_surface_destroy(s);
    }
    screen_cr = NULL;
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
        cairo_destroy(cr);
        cairo_surface_destroy(s);
        screen_cr = NULL;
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
        cairo_destroy(cr);
        cairo_surface_destroy(s);
        screen_cr = NULL;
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
        cairo_destroy(cr);
        cairo_surface_destroy(s);
        screen_cr = NULL;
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
    cairo_destroy(cr);
    cairo_surface_destroy(s);
    screen_cr = NULL;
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
        cairo_destroy(cr);
        cairo_surface_destroy(s);
    }
    screen_cr = NULL;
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
        cairo_destroy(cr);
        cairo_surface_destroy(s);
        screen_cr = NULL;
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
    cairo_destroy(cr);
    cairo_surface_destroy(s);
    screen_cr = NULL;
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
    cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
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
        cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL; free(px);
    }
}

/* An opaque view over part of a gradient beyond sRGB hides what is beyond there, for turned glass as for upright glass. */
static uint32_t turned_over(double degrees, int is_wide, int covered) {
    enum { SIZE = 330 };
    const double wide[] = {-.2, .7, .9}, plain[] = {0, .7, .9}, rgb[] = {0, .7, .9, 1};
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, SIZE, SIZE);
    screen_cr = cairo_create(s);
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
    cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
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
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 360, 300);
    screen_cr = cairo_create(s);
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
    cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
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
    cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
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
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, COVER_W, COVER_H);
        screen_cr = cairo_create(s);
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
        cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
    }
}
/* What is hidden is known of the panes that were there, on their own surface only, and however many there are. */
static void covers_kept(void) {
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, COVER_W, COVER_H), *other = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 50, 50);
    screen_cr = cairo_create(s);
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
    cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
}
/* Fills between panes are none of theirs, and a group's become the surface's own: one cover for each batch of panes, and
   no pane that is all hidden. */
static void covers_few(void) {
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, COVER_W, COVER_H);
    screen_cr = cairo_create(s);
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
    cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
}
/* Only a gradient that is painted over one beyond sRGB hides it, not one that is blended with it. */
static void blended_wide(void) {
    const double wide[] = {-.2, .7, .9}, plain[] = {0, .7, .9};
    const double geom[] = {55, 55, 0, 55, 55, 200}, locs[] = {0, 1}, stops[] = {0, .7, .9, 1, 0, .7, .9, 1};
    for (int blend = 0; blend <= 6; blend++) for (int kind = 0; kind < 3; kind++) {      /* over all, over a part, radial */
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 330, 330);
        screen_cr = cairo_create(s);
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
        cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
    }
}
/* The surface of a shadow's shape is used again, without the gradients of its last use. */
extern void isim_gfx_push_shadow_group(double radius, double dx, double dy);
extern void isim_gfx_pop_shadow_group(const double *rgba, double radius, double dx, double dy);
static void recycled_wide(void) {
    const double wide[] = {-.2, .7, .9}, black[] = {0, 0, 0, 1};
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 110, 110);
    screen_cr = cairo_create(s);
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
    cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
}
/* What glass has beyond white and black is not there on an opaque control, and stays around it. */
static void opaque_past(void) {
    float beyond[10 * 5 * 3];
    for (int i = 0; i < 150; i++) beyond[i] = -.2f;
    const double thin[] = { 1, 1, 1, .5 }, add[] = { .1, .1, .1, 1 };
    for (int adds = 0; adds < 2; adds++) for (int covered = 0; covered < 2; covered++) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, COVER_W, COVER_H);
        screen_cr = cairo_create(s);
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
        cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
    }
}

/* Glass over white is a little whiter than white, and what is drawn on it shows that: a tab bar's selection, black at 7 %, is
   245 on an iPhone and not 237. */
static void kept_white(void) {
    for (int size = 62; size <= 150; size += 88) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 600, 600);
        screen_cr = cairo_create(s);
        glass_ground_clear();
        cairo_set_source_rgb(cr, 1, 1, 1); cairo_paint(cr);
        cairo_scale(cr, 3, 3);
        isim_gfx_glass(10, 10, 180, size, 31, NULL, 0);
        isim_gfx_fill_rounded(60, 30, 60, 20, 0, (const double[]){ 0, 0, 0, .07 });
        cairo_surface_flush(s);
        const uint32_t *px = (const uint32_t *)cairo_image_surface_get_data(s) + 120 * 600;
        assert((px[150] & 255) == 255);
        for (int c = 0; c < 24; c += 8) assert(abs((int)(px[270] >> c & 255) - 244) <= 2);
        cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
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
            cairo_destroy(cr); cairo_surface_destroy(s);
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
        cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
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
        cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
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
            cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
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
        cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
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
        cairo_destroy(cr); cairo_surface_destroy(s);
    }
    cairo_surface_t *s = cairo_pdf_surface_create_for_stream(NULL, NULL, 40, 40);
    screen_cr = cairo_create(s);
    assert(!isim_gfx_backdrop_tone(4, 4, 32, 32, 6, 3, tone));
    isim_gfx_push_group();
    assert(!isim_gfx_backdrop_tone(4, 4, 32, 32, 6, 3, tone));
    isim_gfx_pop_group(1);
    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
    cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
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
        cairo_destroy(cr); cairo_surface_destroy(s); screen_cr = NULL;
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
        for (int at = 0; at < 3; at++) for (int k = 0; k < 3; k++) {              /* its middle and near its top and bottom */
            double q = part / 2., gain = 1 + (full[dark][0] - 1) * q, tone = gain * luma + 255 * full[dark][1] * q + (1 + (full[dark][2] - 1) * q) * (c[k] - luma);
            assert(fabs((px[(150 + 66 * (at - 1)) * W + 600] >> 8 * k & 255) - tone) <= 6);
            if (!at) light += tone * (k == 0 ? .0722 : k == 1 ? .7152 : .2126);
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
        cairo_destroy(cr); cairo_surface_destroy(s);
    }
    screen_cr = NULL;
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
            cairo_destroy(cr); cairo_surface_destroy(s);
        }
        double deep = row[0][500] - row[0][600], kept = (row[1][520] - row[1][600]) / deep, near = (row[1][520] - row[1][627]) / deep;
        assert(deep > 20 && kept > .18 && kept < .6 && near < .5 * kept);
    }
    screen_cr = NULL;
}

int main(void) {
    two_tones(); selected_tab(); selected_tab_detail();
    turned_glass();
    turned_ground();
    turned_cover();
    kept_ground();
    opaque_controls();
    opaque_past();
    kept_white();
    narrow_glass();
    translucent_stripe();
    phone_panes();
    outside_line();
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
    clear_corners();
    edge_shadow();
    edge_wraps();
    faded_glass();
    outer_lens();
    through_wide();
    return validate_clip() || stress();
}
