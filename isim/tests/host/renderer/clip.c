/* A rectangular clip changes only which pixels get written. Compare with a full draw on the same noisy
 * backdrop, including single-pixel edges, merged controls and tints. */
#include "host.c"
#include <stdio.h>
#include <assert.h>
enum { WIDTH = 226, HEIGHT = 156 };
/* A standalone screenshot captures the entire screen. The live device
   preview still shows the hardware corners, including in shell mode. */
static void display_corners(void) {
    struct isim_device saved = dev;
    int was_headless = headless, was_shell = shell_mode, sock = client_sock;
    dev.width = WIDTH;
    dev.height = HEIGHT;
    dev.corner_radius = 25;
    for (int scale = 1; scale <= 3; scale++) {
        cairo_surface_t *t = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, WIDTH * scale, HEIGHT * scale);
        screen_cr = cairo_create(t);
        cairo_scale(cr, scale, scale);
        for (int mode = 0; mode < 4; mode++) {
            headless = mode != 0;
            shell_mode = mode == 3;
            client_sock = mode == 2 ? 0 : -1;
            cairo_set_source_rgb(cr, 0, 1, 0);
            cairo_paint(cr);
            apply_corner_mask();
            cairo_surface_flush(t);
            assert(!cairo_status(cr));
            uint32_t *row = (uint32_t *)cairo_image_surface_get_data(t);
            assert((row[0] == 0xff00ff00u) == (mode == 1));
            assert(row[WIDTH * scale / 2] == 0xff00ff00u);
        }
        cairo_destroy(screen_cr);
        screen_cr = NULL;
        cairo_surface_destroy(t);
    }
    dev = saved;
    headless = was_headless;
    shell_mode = was_shell;
    client_sock = sock;
    puts("Screenshots retain their corners while live devices show the bezel");
}

static void render(uint32_t *dst, int scale, int flags, int count, int x, int y, int dx, int dy) {
    int w = WIDTH * scale, h = HEIGHT * scale;
    px_scale = scale;
    cairo_surface_t *t =
        cairo_image_surface_create_for_data((unsigned char *)dst, CAIRO_FORMAT_ARGB32, w, h, w * 4);
    screen_cr = cairo_create(t);
    cairo_rectangle(cr, x, y, dx, dy);
    cairo_clip(cr);
    cairo_scale(cr, scale, scale);
    double q1[] = {16.7, 20.5, 181, 109, 34};
    double q2[] = {11.5, 27.5, 98, 96, 30, 113.5, 23.5, 91, 103, 48};
    isim_gfx_glass_shapes(count, count == 1 ? q1 : q2,
                          flags & 1 ? (double[]){.2, .6, .8, .7, 1, .5, .3, .2} : NULL, NULL,
                          flags & 16 ? .75 : count == 1 ? 0 : 18, flags);
    assert(!cairo_status(cr));
    cairo_surface_flush(t);
    cairo_destroy(cr);
    screen_cr = NULL;
    cairo_surface_destroy(t);
}
/* cairo_push_group shrinks the backing surface to the current clip.
 * Use a solid backdrop so missing source pixels outside the group have
 * no effect. Every pixel inside, including highlights on its edges,
 * must match the corresponding full draw. */
static void group(uint32_t *dst, int scale, const double *shapes, int flags, double spacing,
                  int x, int y, int w, int h) {
    int stride = WIDTH * scale;
    px_scale = scale;
    memset(dst, 0, stride * HEIGHT * scale * sizeof *dst);
    cairo_surface_t *surface = cairo_image_surface_create_for_data(
        (unsigned char *)dst, CAIRO_FORMAT_ARGB32, stride, HEIGHT * scale, stride * 4);
    screen_cr = cairo_create(surface);
    cairo_rectangle(cr, x, y, w, h);
    cairo_clip(cr);
    cairo_scale(cr, scale, scale);
    cairo_push_group(cr);
    cairo_set_source_rgb(cr, .24, .45, .86);
    cairo_paint(cr);
    isim_gfx_glass_shapes(2, shapes, NULL, NULL, spacing, flags);
    cairo_pop_group_to_source(cr);
    cairo_paint(cr);
    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
    cairo_surface_flush(surface);
    cairo_destroy(cr);
    screen_cr = NULL;
    cairo_surface_destroy(surface);
}

static void group_clips(uint32_t *full, uint32_t *part) {
    for (int scale = 1; scale <= 3; scale++) {
        int w = WIDTH * scale, h = HEIGHT * scale;
        const double small[] = {49, 50, 44, 44, 22, 115, 50, 44, 44, 22};
        const double large[] = {10, 20, 96, 108, 30, 120, 20, 96, 108, 30};
        const struct {
            const double *shapes;
            int flags, spacing;
        } cases[] = {
            {small, 0, 0}, {small, 0, 40}, {small, 0, 80},
            {small, 4, 80},  /* no shadow offset */
            {large, 1, 40},  /* downsampled blur at 3x */
        };
        int clips[][4] = {
            {44 * scale, 42 * scale, 120 * scale, 60 * scale},
            {55 * scale, 52 * scale, 70 * scale, 1},
            {49 * scale, 72 * scale, 1, 1},
            {60 * scale, 95 * scale, 20 * scale, 1},  /* shadow below the left lens */
        };
        for (size_t k = 0; k < sizeof cases / sizeof *cases; k++) {
            group(full, scale, cases[k].shapes, cases[k].flags, cases[k].spacing, 0, 0, w, h);
            if (k == 0)
                assert(full[95 * scale * w + 71 * scale] != full[0]);
            for (size_t i = 0; i < sizeof clips / sizeof *clips; i++) {
                int *r = clips[i];
                group(part, scale, cases[k].shapes, cases[k].flags, cases[k].spacing,
                      r[0], r[1], r[2], r[3]);
                for (int y = 0; y < h; y++)
                    for (int x = 0; x < w; x++) {
                        int inside = x >= r[0] && x < r[0] + r[2] && y >= r[1] && y < r[1] + r[3];
                        assert(part[y * w + x] == (inside ? full[y * w + x] : 0));
                    }
            }
        }
    }
    puts("Grouped redraws match at 1x, 2x and 3x");
}

/* Plain square-cornered fills land on whole pixels, the nearest by centre, with a half going up and
 * left. Rounded ones keep their soft edges. */
static void square_edges(void) {
    enum { SIDE = 90 };
    static uint32_t px[SIDE * SIDE];
    const double red[] = {1, 0, 0, 1};
    for (int scale = 1; scale <= 3; scale++)
        for (int step = 0; step < 24; step++)
            for (int soft = 0; soft < 2; soft++) {
                double at = 5 + step / 24., size = 14 + step / 9.;
                memset(px, 0, sizeof px);
                px_scale = scale;
                cairo_surface_t *t = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, SIDE,
                                                                         SIDE, SIDE * 4);
                screen_cr = cairo_create(t);
                cairo_scale(cr, scale, scale);
                isim_gfx_fill_rounded(at, at, size, size, soft ? 4 : 0, red);
                assert(!cairo_status(cr));
                cairo_surface_flush(t);
                int first = ceil(at * scale - .501), last = ceil((at + size) * scale - .501), faded = 0;
                for (int j = 0; j < SIDE; j++)
                    for (int i = 0; i < SIDE; i++) {
                        unsigned a = px[j * SIDE + i] >> 24;
                        faded += a && a < 255;
                        if (!soft) assert(a == (i >= first && i < last && j >= first && j < last ? 255 : 0));
                    }
                assert(soft ? faded > 0 : !faded);
                cairo_destroy(cr);
                cairo_surface_destroy(t);
            }
    puts("Square edges fill whole pixels at 1x, 2x and 3x");
}

/* The fill and clip of a continuous layer. Exercise translation, the offset of a
   group and both whole-pixel and fractional origins. */
enum { EDGE = 180 };
static void draw_layer(uint32_t *px, int scale, int clip, double x, double y, double side) {
    memset(px, 0, EDGE * EDGE * sizeof *px);
    px_scale = scale;
    cairo_surface_t *t = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, EDGE, EDGE, EDGE * 4);
    screen_cr = cairo_create(t);
    cairo_rectangle(cr, 3, 4, EDGE - 8, EDGE - 9);
    cairo_clip(cr);
    cairo_push_group(cr);
    cairo_translate(cr, x, y);
    cairo_scale(cr, scale, scale);
    if (clip) {
        isim_gfx_clip_rounded(0, 0, side, side, 14);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_paint(cr);
    } else isim_gfx_fill_rounded(0, 0, side, side, 14, (double[]){1, 1, 1, 1});
    double u = 1, v = 1;
    cairo_user_to_device(cr, &u, &v);
    assert(u == x + scale && v == y + scale);
    cairo_pop_group_to_source(cr);
    cairo_paint(cr);
    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
    cairo_surface_flush(t);
    cairo_destroy(cr);
    screen_cr = NULL;
    cairo_surface_destroy(t);
}

/* Downscaling a view with a horizontal or vertical one-pixel separator
   must retain its area even as its centre passes between device pixels. */
static void reduced_dividers(void) {
    enum { N = 64 };
    uint32_t px[N * N];
    for (int sc = 2; sc <= 3; sc++) for (int vertical = 0; vertical < 2; vertical++) {
        for (int step = 0; step < 8; ++step) {
            memset(px, 0, sizeof px);
            cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, N, N, N * 4);
            screen_cr = cairo_create(s);
            double fraction = step / 8., shrink = .875;
            cairo_translate(cr, 8 + fraction, 8 + fraction);
            cairo_scale(cr, sc * shrink, sc * shrink);
            double hairline = 1. / sc;
            isim_gfx_fill_rounded(0, 0, vertical ? hairline : 16, vertical ? 16 : hairline, 0,
                                  (double[]){ 0, 0, 0, .5 });
            cairo_surface_flush(s);
            int a = px[vertical ? 16 * N + 8 : 8 * N + 16] >> 24;
            int b = px[vertical ? 16 * N + 9 : 9 * N + 16] >> 24;
            assert(fabs(a - 127.5 * fmin(1 - fraction, shrink)) <= 1);
            assert(fabs(a + b - 127.5 * shrink) <= 2);
            cairo_destroy(cr);
            cairo_surface_destroy(s);
            screen_cr = NULL;
        }
    }
}

/* Independently count samples of the inward pixel diagonal inside a circle.
   The layer's quad further limits a fill to pixels with their centres inside. */
static void layer_edges(void) {
    uint32_t px[EDGE * EDGE];
    for (int scale = 1; scale <= 3; scale++) for (int clip = 0; clip <= 1; clip++)
        for (int shift = 0; shift < 4; shift++) {
            double l = 7 + shift * .25, top = 9.75 - shift * .25, r = 14 * scale;
            draw_layer(px, scale, clip, l, top, 28);
            for (int j = 0; j < EDGE; j++) for (int i = 0; i < EDGE; i++) {
                double x = fabs(i + .5 - l - r) + .5, y = fabs(j + .5 - top - r) + .5;
                int n = 0;
                if (clip || (i + .5 >= l && i + .5 < l + 2 * r && j + .5 >= top && j + .5 < top + 2 * r)) {
                    if (hypot(x, y) <= r) n = 255;
                    else if (hypot(fmax(0, x - 1), fmax(0, y - 1)) < r)
                        for (int k = 0; k < 255; k++) {
                            double u = (k + .5) / 255;
                            n += hypot(fmax(0, x - u), fmax(0, y - u)) < r;
                        }
                }
                assert(abs((int)(px[j * EDGE + i] >> 24) - n) <= 2);
            }
            /* The eased corner still meets the circle at 45 degrees. Its straight
               edges and its curve have the same coverage in both orientations. */
            draw_layer(px, scale, clip, l, l, 54);
            int mid = 7 + 27 * scale;
            for (int i = 0; i < mid; i++) {
                double in = i + 1 - l;
                int flat = lround(255 * fmin(1, fmax(0, in)));
                if (!clip && i + .5 < l) flat = 0;
                int diag = lround(255 * fmin(1, fmax(0, in - r * (1 - M_SQRT1_2))));
                assert(abs((int)(px[i * EDGE + mid] >> 24) - flat) <= 1);
                assert(abs((int)(px[mid * EDGE + i] >> 24) - flat) <= 1);
                assert(abs((int)(px[i * EDGE + i] >> 24) - diag) <= 1);
                for (int j = 0; j < mid; j++)
                    assert(abs((int)(px[i * EDGE + j] >> 24) - (int)(px[j * EDGE + i] >> 24)) <= 1);
            }
        }
    puts("Fractional layer fills and clips preserve edge coverage at 1x, 2x and 3x");
}

/* Compare repeated direct fills byte for byte with the same path handed to
   Cairo, including a noisy backdrop, a group offset, a clipped redraw, a
   right edge on a 24.8 rounding tie and the thin strip between corners. */
static void layer_spans(void) {
    glass_ground_clear();
    static uint32_t px[2][EDGE * EDGE];
    const double scales[] = { 1, 1.5, 2, 3 };
    const double shapes[][5] = {
        { 8.5, 11.25, 45, 31.75, 8 },
        { -2.75, 3.5, 29, 29, 14.5 },
        { 9.25, -5, 57, 23, 20 },
        { 7 + 1. / 512, 10, 49, 42, 12 },
        { 18.25, 7.5, 34.25, 102.25, 10.58 },
    };
    for (size_t k = 0; k < sizeof scales / sizeof *scales; k++) for (int group = 0; group < 2; group++)
        for (int trans = 0; trans < 2; trans++) {
            for (int direct = 0; direct < 2; direct++) {
                for (unsigned i = 0; i < EDGE * EDGE; i++) px[direct][i] = 0xff000000 | (i * 2654435761u >> 8);
                cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px[direct],
                                                                         CAIRO_FORMAT_ARGB32, EDGE, EDGE, EDGE * 4);
                screen_cr = cairo_create(s);
                cairo_rectangle(cr, 5, 7, EDGE - 18, EDGE - 21);
                cairo_clip(cr);
                if (group) {
                    cairo_push_group(cr);
                    cairo_set_source_rgb(cr, .22, .6, .8);
                    cairo_paint(cr);
                }
                cairo_scale(cr, scales[k], scales[k]);
                for (size_t i = 0; i < sizeof shapes / sizeof *shapes; i++) {
                    const double *p = shapes[i];
                    const double ink[] = { .29, .08 * (double)(i + 1), .79, trans ? .37 : 1 };
                    if (direct) isim_gfx_fill_rounded(p[0], p[1], p[2], p[3], p[4], ink);
                    else {
                        int quad = clip_quad(p[0], p[1], p[2], p[3]);
                        cairo_new_path(cr);
                        layer_rounded(p[0], p[1], p[2], p[3], p[4], NULL);
                        fill_exact(ink, 0);
                        if (quad) cairo_restore(cr);
                    }
                    assert(!cairo_has_current_point(cr));
                }
                if (group) { cairo_pop_group_to_source(cr); cairo_paint(cr); }
                assert(!cairo_status(cr));
                cairo_surface_flush(s);
                cairo_destroy(cr);
                screen_cr = NULL;
                cairo_surface_destroy(s);
            }
            assert(!memcmp(px[0], px[1], sizeof px[0]));
        }
    puts("Rounded spans match Cairo on grouped, cropped and translucent layers");
}

/* A continuous corner starts 1.5287 radii along an edge that has the room, as Apple's does, and meets a circle's middle.
 * Each edge has its own room: a pill still eases into its long edges but not into its short ones. */
static void corner_curve(void) {
    enum { W = 400, H = 200 };
    static uint32_t px[W * H];
    const double red[] = {1, 0, 0, 1};
    for (int pill = 0; pill < 2; pill++) {
        double open[3];                                                 /* how much of the top row the corner leaves open */
        for (int curve = 0; curve < 3; curve++) {
            double r = 60, h = pill ? 120 : 190;
            memset(px, 0, sizeof px);
            px_scale = 1;
            cairo_surface_t *t = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, W, H, W * 4);
            screen_cr = cairo_create(t);
            int was = isim_gfx_corner_curve(curve);
            isim_gfx_fill_rounded(0, 0, 390, h, r, red);
            isim_gfx_corner_curve(was);
            assert(!cairo_status(cr));
            cairo_surface_flush(t);
            int across = 0, down = 0, middle = 0;                       /* the first (nearly) solid pixel of the top row, the left column and the diagonal */
            while (px[across] >> 24 < 225) across++;
            while (px[down * W] >> 24 < 225) down++;
            while (px[middle * W + middle] >> 24 < 225) middle++;
            assert(curve ? across > 1.1 * r && across <= 1.53 * r : across > .7 * r && across < .97 * r);
            assert(curve && !pill ? abs(down - across) <= 3 : down > .7 * r && down < .97 * r);
            assert(abs(middle - (int)ceil(r * (1 - M_SQRT1_2))) <= 1);
            for (int y = 0; y < h; y++) for (int x = 0; x < 195; x++) {
                assert(abs((int)(px[y * W + x] >> 24) - (int)(px[y * W + 389 - x] >> 24)) <= 24);      /* (Cairo samples rows more coarsely than columns) */
                assert(abs((int)(px[y * W + x] >> 24) - (int)(px[((int)h - 1 - y) * W + x] >> 24)) <= 24);      /* (Cairo samples rows more coarsely than columns) */
            }
            open[curve] = 0;
            for (int x = 0; x < 195; x++) open[curve] += 1 - (px[x] >> 24) / 255.;
            cairo_destroy(cr);
            cairo_surface_destroy(t);
        }
        assert(open[2] > open[0] + 2 && open[1] > open[2] + 4 && open[1] < open[2] + 8);      /* filled shapes come into their edges later than glass panels */
    }
    puts("Continuous corners ease into the edges that have the room");
}

/* A list's card: its upper corners have the room of half the first row, its lower ones that of half the last. */
static int side_length(const uint32_t *px, int width, int from, int step) {
    int n = 0;
    while (px[(from + step * n) * width] >> 24 < 250) n++;
    return n;
}
static void corner_room(void) {
    enum { W = 400, H = 200 };
    static uint32_t px[W * H];
    const double red[] = {1, 0, 0, 1};
    const struct { double upper, lower; int top, bottom; } cases[] = {      /* the sides' lengths, in radii of 50, as hundredths */
        { 0, 0, 140, 140 }, { 50, 0, 97, 140 }, { 0, 50, 140, 97 }, { 40, 60, 77, 112 } };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        memset(px, 0, sizeof px);
        px_scale = 1;
        cairo_surface_t *t = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, W, H, W * 4);
        screen_cr = cairo_create(t);
        isim_gfx_corner_room(cases[i].upper, cases[i].lower);
        isim_gfx_fill_rounded(0, 0, 390, 190, 50, red);
        isim_gfx_corner_room(0, 0);
        assert(!cairo_status(cr));
        cairo_surface_flush(t);
        assert(abs(side_length(px, W, 0, 1) * 2 - cases[i].top) <= 8 && abs(side_length(px, W, 189, -1) * 2 - cases[i].bottom) <= 8);
        cairo_destroy(cr);
        cairo_surface_destroy(t);
    }
    puts("A card's corners have the room of its first and last rows");
}

/* Count positions on a pixel diagonal independently of the layer rasterizer.
   The straight edge test projects the pixel onto the normal, the curved edge
   test counts samples inside a disk (the two contours of a ring independently). */
static double rule_samples(double d, double span) {
    if (d <= -.5 * span) return 0;
    if (d >= .5 * span) return 1;
    int n = 0;
    for (int i = 0; i < 255; i++) n += d > (i - 127) * span / 255;
    return n / 255.;
}
static double disk_samples(double x, double y, double radius) {
    x = fabs(x); y = fabs(y);
    if (hypot(x + .5, y + .5) < radius) return 1;
    if (hypot(fmax(0, x - .5), fmax(0, y - .5)) > radius) return 0;
    int n = 0;
    for (int i = 0; i < 255; i++) {
        double t = (i - 127) / 255.;
        n += hypot(fmax(0, x + t), fmax(0, y + t)) < radius;
    }
    return n / 255.;
}
/* Subtract the samples beyond the opposite edge too. This matters when
   a single projected pixel spans the entire aperture of a narrow outline. */
static double band_samples(double d, double extent, double span) {
    return rule_samples(d, span) - rule_samples(d - extent, span);
}
static void primitive_edges(void) {
    enum { S = 154 };
    static uint32_t px[S * S];
    const double white[] = {1, 1, 1, 1};
    enum { BAR, FRAME, RING, SLOT };
    const struct { int kind; double points, pixels, angle; } cases[] = {
        { BAR, 0, 1, .375 }, { BAR, 1.375, 0, -1.094 },
        { FRAME, 0, 1, .375 }, { FRAME, 1.375, 0, -1.094 },
        { RING, 0, 1, 0 }, { RING, 1.375, 0, 0 },
        { FRAME, 0, .25, -.213 }, { FRAME, 0, .5, M_PI / 4 },
        { RING, 0, .25, 0 }, { RING, 0, .5, 0 },
        { SLOT, 0, .25, -.213 }, { SLOT, 0, .5, M_PI / 4 },
    };
    for (int scale = 1; scale <= 3; scale++) for (int group = 0; group < 2; group++)
        for (size_t test = 0; test < sizeof cases / sizeof *cases; test++) {
            int kind = cases[test].kind;
            double width = cases[test].points + cases[test].pixels / scale, angle = cases[test].angle;
            const double cx = 72.25, cy = 79.625, w = 41.25, r = 17.75;
            double h = kind == BAR ? width : kind == SLOT ? 2 * width + .125 / scale : 8.625;
            double c = cos(angle), s = sin(angle), span = fabs(c) + fabs(s);
            int l = group ? 55 : 0, t = group ? 23 : 0, b = group ? 118 : S;
            memset(px, 0, sizeof px);
            px_scale = scale;
            cairo_surface_t *surface = cairo_image_surface_create_for_data((unsigned char *)px,
                CAIRO_FORMAT_ARGB32, S, S, S * 4);
            screen_cr = cairo_create(surface);
            cairo_rectangle(cr, l, t, S - l, b - t);
            cairo_clip(cr);
            if (group) cairo_push_group(cr);
            cairo_translate(cr, cx, cy);
            cairo_scale(cr, scale, scale);
            if (kind != RING) {
                cairo_rotate(cr, angle);
                if (kind == BAR) isim_gfx_fill_rounded(-w / 2, -h / 2, w, h, 0, white);
                else isim_gfx_stroke_rounded(-(w - width) / 2, -(h - width) / 2, w - width, h - width, 0, -width, white);
            } else {
                isim_gfx_stroke_rounded(-r, -r, 2 * r, 2 * r, r, -width, white);
            }
            assert(!cairo_has_current_point(cr));
            double x0 = 0, y0 = 0;
            cairo_user_to_device(cr, &x0, &y0);
            assert(x0 == cx && y0 == cy);
            if (group) { cairo_pop_group_to_source(cr); cairo_paint(cr); }
            assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
            cairo_surface_flush(surface);
            for (int j = 0; j < S; j++) for (int i = 0; i < S; i++) {
                double x = i + .5 - cx, y = j + .5 - cy, a = 0;
                if (i >= l && j >= t && j < b) {
                    if (kind != RING) {
                        double dx = w * scale / 2 - fabs(c * x + s * y);
                        double dy = h * scale / 2 - fabs(c * y - s * x);
                        if (kind == BAR) a = rule_samples(dx, span) * rule_samples(dy, span);
                        else {
                            double line = width * scale, ix = dx - line, iy = dy - line;
                            a = band_samples(dx, w * scale, span) * band_samples(dy, h * scale, span);
                            a -= band_samples(ix, w * scale - 2 * line, span) *
                                 band_samples(iy, h * scale - 2 * line, span);
                            /* A resolved border's hard cutout starts beyond the
                               last of four equally spaced samples in local axes. */
                            if (line >= span && fmin(ix, iy) > 3. / 8) a = 0;
                        }
                    } else {
                        double out = disk_samples(x, y, (r + width / 2) * scale);
                        double hole = disk_samples(x, y, (r - width / 2) * scale);
                        a = width * scale < 1 ? out - hole : out * (1 - hole);
                    }
                }
                assert(abs((int)(px[j * S + i] >> 24) - (int)lround(a * 255)) <= 2);
            }
            cairo_destroy(cr);
            screen_cr = NULL;
            cairo_surface_destroy(surface);
        }
    puts("Rotated layers and circular strokes, including hairlines, respect coverage, group offsets and clips at 1x, 2x and 3x");
}

/* Compare the oblique sides of an open stroke with an independent integral:
   sum the lengths cut out of the pixel along 256 vertical lines. */
static void polyline_area(void) {
    enum { W = 151, H = 92 };
    static uint32_t px[W * H];
    for (int group = 0; group < 2; group++) for (int slope = 0; slope < 3; slope++) {
        const double x0 = 6.125, x1 = 144.375, y0 = 11.25, y1 = 21.375 + 27 * slope;
        const double m = (y1 - y0) / (x1 - x0), line = 3.625, half = line * hypot(1, m) / 2;
        memset(px, 0, sizeof px);
        cairo_surface_t *surface = cairo_image_surface_create_for_data((unsigned char *)px,
            CAIRO_FORMAT_ARGB32, W, H, W * 4);
        screen_cr = cairo_create(surface);
        if (group) {
            cairo_rectangle(cr, 27, 13, 99, 60);
            cairo_clip(cr);
            cairo_push_group(cr);
        }
        cairo_scale(cr, 2, 2);
        isim_path_begin();
        isim_path_move(x0 / 2, y0 / 2);
        isim_path_line(x1 / 2, y1 / 2);
        isim_path_stroke(line / 2, (double[]){1, 1, 1, 1});
        double u, v;
        cairo_get_current_point(cr, &u, &v);
        assert(cairo_has_current_point(cr) && u == x1 / 2 && v == y1 / 2);
        if (group) { cairo_pop_group_to_source(cr); cairo_paint(cr); }
        assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
        cairo_surface_flush(surface);
        for (int x = 10; x < 141; x++) for (int y = 0; y < H; y++) {
            double a = 0;
            if (!group || (x >= 27 && x < 126 && y >= 13 && y < 73)) {
                double d = y0 + (x - x0) * m - y;
                if (d + half + m > 0 && d - half < 1) for (int k = 0; k < 256; k++) {
                    double center = d + m * (k + .5) / 256;
                    a += fmax(0, fmin(center + half, 1) - fmax(center - half, 0)) / 256;
                }
            }
            assert(abs((int)(px[y * W + x] >> 24) - (int)lround(255 * a)) <= 3);
        }
        cairo_destroy(cr);
        screen_cr = NULL;
        cairo_surface_destroy(surface);
    }
    puts("Open strokes preserve their path and pixel area in full and clipped draws");
}

/* Outside the ends of the straight segments, a round cap or join is a
   disk. Integrate its vertical chords independently of Cairo. */
static void round_pen_area(void) {
    enum { S = 64 };
    static uint32_t px[S * S];
    const double radii[] = { .875, 1.25, 2.125, 3 };
    int samples = 0;
    const struct { double dx, dy; int turn; } rays[] = {
        { 0, 32, 0 }, { 17, 18, 0 }, { 32, 0, 0 },
        { 32, 0, 1 }, { 17, 18, 1 },
    };
    for (size_t a = 0; a < sizeof rays / sizeof *rays; a++) for (size_t k = 0; k < sizeof radii / sizeof *radii; k++) {
        double x = 45.125, y = 44.375, dx = rays[a].dx, dy = rays[a].dy, r = radii[k];
        memset(px, 0, sizeof px);
        cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px, CAIRO_FORMAT_ARGB32, S, S, S * 4);
        screen_cr = cairo_create(s);
        if (rays[a].turn) cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        else cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        isim_path_begin();
        isim_path_move(x - dx, y - dy);
        isim_path_line(x, y);
        if (rays[a].turn) isim_path_line(x + dy, y - dx);
        isim_path_stroke(2 * r, (double[]){1, 1, 1, 1});
        assert(!cairo_status(cr));
        cairo_surface_flush(s);
        for (int j = 40; j < 49; j++) for (int i = 41; i < 50; i++) {
            if ((i - x) * dx + (j - y) * dy < 0) continue;
            if (rays[a].turn && (i + 1 - x) * dy > (j - y) * dx) continue;
            double area = 0;
            for (int n = 0; n < 256; n++) {
                double u = i + (n + .5) / 256 - x, v = sqrt(fmax(0, r * r - u * u));
                area += fmax(0, fmin(y + v, j + 1) - fmax(y - v, j)) / 256;
            }
            if (area > 0 && area < 1) samples++;
            assert(abs((int)(px[j * S + i] >> 24) - (int)lround(area * 255)) <= 3);
        }
        cairo_destroy(cr);
        screen_cr = NULL;
        cairo_surface_destroy(s);
    }
    assert(samples > 40);
    puts("Round caps and joins preserve disk area across horizontal, diagonal and vertical tangents");
}

/* An inside CALayer border cannot color a pixel whose center is outside
   the layer. A fractional centred stroke can cross that same boundary. */
static void fractional_border(void) {
    enum { W = 153, H = 80 };
    static uint32_t px[W * H];
    for (int scale = 1; scale <= 3; scale++) for (int side = 0; side < 2; side++)
        for (int inside = 0; inside <= 1; inside++) {
            const double x = 7.25, y = 5 + (side ? .25 : .75), w = 42 * scale, h = 21 * scale;
            memset(px, 0, sizeof px);
            px_scale = scale;
            cairo_surface_t *s = cairo_image_surface_create_for_data((unsigned char *)px,
                CAIRO_FORMAT_ARGB32, W, H, W * 4);
            screen_cr = cairo_create(s);
            cairo_translate(cr, x, y);
            cairo_scale(cr, scale, scale);
            double inset = inside ? 0 : .5 / scale;
            isim_gfx_stroke_rounded(inset, inset, 42 - 2 * inset, 21 - 2 * inset,
                                    4 - inset, (inside ? 1. : -1.) / scale, (double[]){1, 1, 1, 1});
            assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
            cairo_surface_flush(s);
            int mid = (int)(x + w / 2);
            int edge = (int)(side ? y + h : y);
            assert((px[edge * W + mid] >> 24) == (inside ? 0 : 64));
            int adjacent = (int)(px[(edge + (side ? -1 : 1)) * W + mid] >> 24);
            cairo_destroy(cr);
            screen_cr = NULL;
            cairo_surface_destroy(s);
            if (!inside) {
                assert(adjacent == 191);
                continue;
            }
            /* The inside border still uses Cairo's native scan converter.
               Compare the entire image to a vector stroke with an independent
               whole-pixel clip, including the two rounded ends. */
            static uint32_t reference[W * H];
            memset(reference, 0, sizeof reference);
            s = cairo_image_surface_create_for_data((unsigned char *)reference,
                CAIRO_FORMAT_ARGB32, W, H, W * 4);
            screen_cr = cairo_create(s);
            cairo_rectangle(cr, round(x), round(y), w, h);
            cairo_clip(cr);
            cairo_translate(cr, x, y);
            cairo_scale(cr, scale, scale);
            double half = .5 / scale;
            rounded(half, half, 42 - 2 * half, 21 - 2 * half, 4 - half);
            cairo_set_line_width(cr, 2 * half);
            cairo_set_source_rgb(cr, 1, 1, 1);
            cairo_stroke(cr);
            assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
            cairo_surface_flush(s);
            assert(adjacent > 0 && !memcmp(px, reference, sizeof px));
            cairo_destroy(cr);
            screen_cr = NULL;
            cairo_surface_destroy(s);
        }
    puts("Inside borders retain the whole-pixel clip, centred strokes retain both fringes");
}

int main(void) {
    uint32_t *bg = calloc(WIDTH * HEIGHT * 9, sizeof(uint32_t)),
             *full = calloc(WIDTH * HEIGHT * 9, sizeof(uint32_t)),
             *part = calloc(WIDTH * HEIGHT * 9, sizeof(uint32_t));
    group_clips(full, part);
    square_edges();
    layer_edges();
    reduced_dividers();
    primitive_edges();
    polyline_area();
    round_pen_area();
    fractional_border();
    layer_spans();
    corner_curve();
    corner_room();
    display_corners();
    srand(5);
    for (int i = 0; i < WIDTH * HEIGHT * 9; i++)
        bg[i] = 0xff000000 | (rand() & 0xffffff);
    const int flags[] = { 0, 1, 2, 3, 4, 5, 8, 9, 16, 17 };
    int failures = 0;
    for (int scale = 1; scale <= 3; scale++)
        for (size_t fi = 0; fi < sizeof flags / sizeof *flags; fi++) {
            int f = flags[fi];
            for (int n = 1; n <= (f & 16 ? 1 : 2); n++) {
                int w = WIDTH * scale, h = HEIGHT * scale;
                memcpy(full, bg, w * h * sizeof *full);
                render(full, scale, f, n, 0, 0, w, h);
                /* A missing lens must not pass by leaving both draws untouched. */
                assert(memcmp(full, bg, w * h * sizeof *full) != 0);
                /* A central crop, a one-pixel strip, a wide crop and two random rectangles. */
                int clips[5][4] = {
                    {w / 3, h / 3, w / 3, h / 3},
                    {17 * scale, 12 * scale, 1, 120 * scale},
                    {28 * scale + 1, 17 * scale, w - 64 * scale, h - 43 * scale},
                };
                for (int k = 3; k < 5; k++) {
                    int *r = clips[k];
                    r[0] = rand() % (w - 8);
                    r[1] = rand() % (h - 8);
                    r[2] = 1 + rand() % (w - r[0]);
                    r[3] = 1 + rand() % (h - r[1]);
                }
                for (int k = 0; k < 5; k++) {
                    int x = clips[k][0], y = clips[k][1], dx = clips[k][2], dy = clips[k][3];
                    memcpy(part, bg, w * h * sizeof *part);
                    render(part, scale, f, n, x, y, dx, dy);
                    for (int j = 0; j < h; j++) {
                        int row = j * w;
                        int start = j >= y && j < y + dy ? x : 0;
                        int end = j >= y && j < y + dy ? x + dx : 0;
                        if (memcmp(part + row, bg + row, start * sizeof *part) ||
                            memcmp(part + row + start, full + row + start, (end - start) * sizeof *part) ||
                            memcmp(part + row + end, bg + row + end, (w - end) * sizeof *part)) {
                            fprintf(stderr, "scale %d flags %d shapes %d clip %d,%d %dx%d differs at row %d\n",
                                    scale, f, n, x, y, dx, dy, j);
                            failures++;
                            break;
                        }
                    }
                }
            }
        }
    free(bg);
    free(full);
    free(part);
    return failures != 0;
}
