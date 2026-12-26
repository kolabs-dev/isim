/* A rectangular clip changes only which pixels get written. Compare with a full draw on the same noisy
 * backdrop, including single-pixel edges, merged controls and tints. */
#include "host.c"
#include <stdio.h>
#include <assert.h>
enum { WIDTH = 226, HEIGHT = 156 };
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
            {small, 0, 0}, {small, 0, 40}, {small, 0, 60}, {small, 0, 80},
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

int main(void) {
    uint32_t *bg = calloc(WIDTH * HEIGHT * 9, sizeof(uint32_t)),
             *full = calloc(WIDTH * HEIGHT * 9, sizeof(uint32_t)),
             *part = calloc(WIDTH * HEIGHT * 9, sizeof(uint32_t));
    group_clips(full, part);
    square_edges();
    corner_curve();
    corner_room();
    srand(5);
    for (int i = 0; i < WIDTH * HEIGHT * 9; i++)
        bg[i] = 0xff000000 | (rand() & 0xffffff);
    int failures = 0;
    for (int scale = 1; scale <= 3; scale++)
        for (int f = 0; f <= 19; f++)  /* include the lifted tab lens */
            for (int n = 1; n <= (f & 16 ? 1 : 2); n++) {
                int w = WIDTH * scale, h = HEIGHT * scale;
                memcpy(full, bg, w * h * sizeof *full);
                render(full, scale, f, n, 0, 0, w, h);
                // A central crop, a one-pixel strip, a wide crop and five random rectangles.
                int clips[8][4] = {
                    {w / 3, h / 3, w / 3, h / 3},
                    {17 * scale, 12 * scale, 1, 120 * scale},
                    {28 * scale + 1, 17 * scale, w - 64 * scale, h - 43 * scale},
                };
                for (int k = 3; k < 8; k++) {
                    int *r = clips[k];
                    r[0] = rand() % (w - 8);
                    r[1] = rand() % (h - 8);
                    r[2] = 1 + rand() % (w - r[0]);
                    r[3] = 1 + rand() % (h - r[1]);
                }
                for (int k = 0; k < 8; k++) {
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
    free(bg);
    free(full);
    free(part);
    return failures != 0;
}
