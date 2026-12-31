/* System symbols: the space they take, the parts that tell one from another, their layers and variable values, and
 * the same pixels with and without bounding the symbol group. */
#include "host.c"
#include "host_symbolsizes.inc"
#include <assert.h>
#include <fenv.h>
#include <stdio.h>

/* Force the unbounded path without changing the operator used for painting. host_image.c is compiled for this driver
   with -Dcairo_get_operator=symbols_get_operator. */
static int reference, queries;
cairo_operator_t symbols_get_operator(cairo_t *);
cairo_operator_t symbols_get_operator(cairo_t *c) {
    ++queries;
    return reference ? CAIRO_OPERATOR_SOURCE : cairo_get_operator(c);
}

/* Ink (0 ... 1) of a symbol drawn 100 points wide, averaged over a box given in hundredths of the image. */
static double ink(const char *name, int weight, double x, double y, double w, double h) {
    double iw, ih;
    int id = isim_image_symbol(name, &iw, &ih);
    assert(id);
    int px = 400, rows = (int)lround(px * ih / iw), n = 0;
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px, rows);
    screen_cr = cairo_create(s);
    cairo_scale(cr, 4, 4);
    isim_image_draw_symbol(id, 0, 0, 100, 100 * ih / iw, NULL, 1, weight);
    cairo_surface_flush(s);
    const unsigned char *d = cairo_image_surface_get_data(s);
    double sum = 0;
    for (int j = (int)(y * rows / 100); j < (int)((y + h) * rows / 100); j++)
        for (int i = (int)(x * px / 100); i < (int)((x + w) * px / 100); i++, n++) sum += d[j * cairo_image_surface_get_stride(s) + i * 4 + 3] / 255.;
    cairo_destroy(cr);
    cairo_surface_destroy(s);
    isim_image_free(id);
    assert(n);
    return sum / n;
}

/* The measured boxes remain exact, including zero or negative baselines. The
   ink and the margins each grow monotonically between the measured sizes. */
static void check_symbol_metrics(void) {
    static const int weights[] = { 1, 4, 6, 7, 9 }, points[] = { 14, 17, 22, 32 };
    double w, h, size[3];
    for (size_t n = 0; n < sizeof symbol_boxes / sizeof *symbol_boxes; n++) {
        const struct symbol_box *box = &symbol_boxes[n];
        int id = isim_image_symbol(box->name, &w, &h);
        assert(id);
        const short *at = box->at;
        for (int i = 0; i < 5; i++)
            for (int scale = 1; scale <= 3; scale++)
                for (int j = 0; j < 4; j++) {
                    assert(isim_image_symbol_size(id, points[j], weights[i], scale, size));
                    for (int k = 0; k < 3; k++) assert(fabs(size[k] * 3 - *at++) < 1e-6);
                }
        for (int weight = 1; weight <= 9; weight++)
            for (int scale = 1; scale <= 3; scale++) {
                double last = 0;
                for (double pt = 9; pt <= 42; pt += .5) {
                    assert(isim_image_symbol_size(id, pt, weight, scale, size));
                    assert(size[0] > 0 && size[1] >= last && isfinite(size[2]));
                    last = size[1];
                }
            }
        isim_image_free(id);
    }
    /* Further iPhone measurements at 3x. Width, height and baseline are in
       pixels. Zero means we only measured the other dimensions here. */
    static const struct { const char *name; double pt; int weight, scale, px[3]; } cases[] = {
        /* Fractional sizes and intermediate weights. The first two share
           a four-pixel vertical margin with 14 pt. */
        { "circle", 13.5, 4, 2, { 49, 49, 10 } }, { "square.and.arrow.up", 13.5, 4, 2, { 46, 56, 10 } },
        { "square.and.arrow.up", 42, 4, 2, { 0, 0, 30 } }, { "circle", 32, 5, 2, { 0, 113, 23 } },
        /* The advance next to text at small and large scale, outside the table, and at another weight. */
        { "heart", 21, 4, 1, { 61 } }, { "heart", 29, 4, 3, { 136 } }, { "tram.fill", 23, 6, 2, { 80 } }, { "tram.fill", 53, 4, 2, { 171 } },
        /* Both bearings count toward the height a symbol contributes to a row. */
        { "location.fill", 22, 7, 2, { 0, 82 } }, { "tag", 15, 4, 2, { 0, 58 } }, { "wind", 22, 4, 2, { 0, 70 } },
    };
    for (size_t i = 0; i < G_N_ELEMENTS(cases); i++) {
        int id = isim_image_symbol(cases[i].name, &w, &h);
        assert(id && isim_image_symbol_size(id, cases[i].pt, cases[i].weight, cases[i].scale, size));
        for (int k = 0; k < 3; k++) {
            int expected = cases[i].px[k];
            if (!expected || lround(size[k] * 3) == expected) continue;
            static const char *const dimension[] = { "width", "height", "baseline" };
            fprintf(stderr, "%s at %g pt, weight %d, scale %d: %s %g px, expected %d\n",
                    cases[i].name, cases[i].pt, cases[i].weight, cases[i].scale, dimension[k], size[k] * 3, expected);
            abort();
        }
        isim_image_free(id);
    }
}

/* Circular images stay square both between and beyond the measured sizes.
   At 34 pt the image advances the adjacent HStack content by 40 pt. */
static void check_square_boxes(void) {
    const char *names[] = { "clock", "person.crop.circle.fill" };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        double w, h, box[3];
        int id = isim_image_symbol(names[i], &w, &h);
        assert(id && isim_image_symbol_size(id, 34, 4, 2, box));
        assert(box[0] == 40 && box[1] == 40);
        for (int scale = 1; scale <= 3; scale++)
            for (int weight = 1; weight <= 9; weight++)
                for (double pt = 14; pt <= 44; pt += .5) {
                    assert(isim_image_symbol_size(id, pt, weight, scale, box));
                    assert(box[0] == box[1]);
                }
        isim_image_free(id);
    }
}

/* Fitted images round ink and margins separately on the actual display.
   Stroke growth must not shrink the box or leak a caller's rounding mode. */
static void check_fitted_sizes(void) {
    static const char *marks[] = { "arrow.up", "arrow.down", "thermometer.medium", "car.side", "figure.walk", "battery.50percent", "tag" };
    double original = isim_host_device_scale();
    int mode = fegetround();
    for (int density = 1; density <= 3; density++) {
        dev.scale = density;
        for (size_t m = 0; m < sizeof marks / sizeof *marks; m++) {
            double x, y;
            int id = isim_image_symbol(marks[m], &x, &y);
            assert(id);
            for (int scale = 1; scale <= 3; scale++) {
                double previous[10][2] = { 0 };
                for (double pt = 9.25; pt <= 52; pt += 1.25) {
                    double lighter[2] = { 0 };
                    for (int weight = 1; weight <= 9; weight++) {
                        double box[3];
                        assert(isim_image_symbol_size(id, pt, weight, scale, box));
                        for (int k = 0; k < 3; k++)
                            assert(fabs(box[k] * density - round(box[k] * density)) < 1e-6);
                        for (int k = 0; k < 2; k++) {
                            assert(box[k] > 0 && box[k] >= lighter[k] && box[k] >= previous[weight][k]);
                            lighter[k] = previous[weight][k] = box[k];
                        }
                        assert(fabs(box[2]) < box[1]);
                    }
                }
            }
            if (m < 2) {
                /* A 20 pt arrow has 14.8 pt of horizontal ink and a 1/8 em
                   bearing each side. A half pixel goes to the even bearing. */
                double box[3], small[3], large[3];
                assert(isim_image_symbol_size(id, 20, 4, 1, small));
                assert(isim_image_symbol_size(id, 20, 4, 3, large));
                /* A large arrow is at least half as tall again as the small one.
                   Changing the margins alone is not enough. */
                assert(large[1] >= 1.5 * small[1]);
                for (int side = 0; side < 2; side++) {
                    int rounding = side ? FE_UPWARD : FE_DOWNWARD;
                    assert(!fesetround(rounding));
                    assert(isim_image_symbol_size(id, 20, 4, 2, box));
                    assert(lround(box[0] * density) == (density == 1 ? 19 : density == 2 ? 40 : 61));
                    assert(fegetround() == rounding);
                }
                assert(!fesetround(mode));
            }
            isim_image_free(id);
        }
    }
    dev.scale = original;
}

/* Pad the surface instead of clipping it to the image. */
static int check_ink_inside(int id, int style, int density, int cols, int rows) {
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, cols + 8, rows + 8);
    screen_cr = cairo_create(s);
    cairo_translate(cr, 4, 4);
    cairo_scale(cr, density, density);
    isim_image_draw_symbol(id, 0, 0, cols / (double)density, rows / (double)density, NULL, 1, style);
    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
    cairo_surface_flush(s);
    const unsigned char *data = cairo_image_surface_get_data(s);
    int stride = cairo_image_surface_get_stride(s), ink = 0;
    for (int y = 0; y < rows + 8; y++) for (int x = 0; x < cols + 8; x++) {
        int a = data[y * stride + x * 4 + 3];
        if (x < 4 || x >= cols + 4 || y < 4 || y >= rows + 4) assert(!a);
        ink += a;
    }
    assert(ink > 0);
    cairo_destroy(cr); screen_cr = NULL;
    cairo_surface_destroy(s);
    return ink;
}

static void check_fitted_bounds(void) {
    static const struct { const char *name; int round; } resized[] = {
        { "circle", 1 }, { "checkmark.circle.fill", 1 }, { "ellipsis.circle", 1 },
        /* These use measured, non-square boxes, even when the rounded width
           and height happen to agree at a particular point size or weight. */
        { "ellipsis", 0 }, { "minus", 0 }, { "gift", 0 },
    };
    for (size_t i = 0; i < sizeof resized / sizeof *resized; ++i) {
        double w, h;
        int id = isim_image_symbol(resized[i].name, &w, &h);
        int style = 4 | (2 << 8) | (17 * 32 << 10);
        assert(id);
        int square = check_ink_inside(id, style, 2, 48, 48);
        if (resized[i].round) {
            /* A wider or taller destination only adds empty space around a circle.
               Check the ink as well as the bounds so clipping cannot hide an oversized ring. */
            int wide = check_ink_inside(id, style, 2, 96, 48);
            int tall = check_ink_inside(id, style, 2, 48, 96);
            assert(abs(wide - square) < 255 && abs(tall - square) < 255);
        }
        check_ink_inside(id, style, 2, 96, 6);
        check_ink_inside(id, style, 2, 6, 96);
        isim_image_free(id);
    }
    /* At 3x the 1 pt gear rounds up to four pixels. Enlarging that image
       fourteenfold should draw the same ink as the native 14 pt gear. */
    double gw, gh;
    int gear = isim_image_symbol("gearshape", &gw, &gh);
    int regular = 4 | (2 << 8);
    assert(gear);
    int tiny = check_ink_inside(gear, regular | (1 * 32 << 10), 3, 56, 56);
    int native = check_ink_inside(gear, regular | (14 * 32 << 10), 3, 52, 52);
    assert(abs(tiny - native) < 255);
    isim_image_free(gear);

    const char *marks[] = { "thermometer.medium", "car.side", "figure.walk", "exclamationmark.triangle.fill", "ticket.fill", "wind" };
    double original = isim_host_device_scale();
    for (int density = 1; density <= 3; density++) {
        dev.scale = density;
        for (size_t i = 0; i < sizeof marks / sizeof *marks; i++) {
            double w, h;
            int id = isim_image_symbol(marks[i], &w, &h);
            assert(id);
            for (int scale = 1; scale <= 3; scale++) for (int weight = 1; weight <= 9; weight += 4) {
                int style = weight | (scale << 8);
                /* Include a size where optical bearings round to zero. */
                for (int pt = 3; pt <= 13; pt += 10) {
                    double box[3];
                    if (isim_image_symbol_size(id, pt, weight, scale, box))
                        check_ink_inside(id, style | (pt * 32 << 10), density, (int)lround(box[0] * density), (int)lround(box[1] * density));
                }
                style |= 13 * 32 << 10;
                int side = 16 * density;
                check_ink_inside(id, style, density, side, side);
                check_ink_inside(id, style, density, side * 2, side);
                check_ink_inside(id, style, density, side, side * 2);
            }
            isim_image_free(id);
        }
    }
    dev.scale = original;
}

/* The app's rounding mode must not move adjacent text, even at a half-pixel bearing
   (7.5 rounds up, 10.5 down) or when an ink bound falls on a pixel. */
static void check_symbol_rounding(void) {
    double w, h, box[3];
    int tram = isim_image_symbol("tram.fill", &w, &h), chevron = isim_image_symbol("chevron.down", &w, &h);
    assert(tram && chevron);
    int saved = fegetround();
    const int modes[] = { FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO };
    for (size_t i = 0; i < sizeof modes / sizeof *modes; i++) {
        assert(fesetround(modes[i]) == 0);
        assert(isim_image_symbol_size(tram, 18.5, 4, 2, box) && fabs(box[0] * 3 - 60) < 1e-6);
        assert(isim_image_symbol_size(tram, 20, 4, 2, box) && fabs(box[0] * 3 - 66) < 1e-6);
        assert(isim_image_symbol_size(tram, 28, 4, 2, box) && fabs(box[0] * 3 - 89) < 1e-6);
        assert(isim_image_symbol_size(chevron, 25.9, 4, 2, box) && fabs(box[1] * 3 - 52) < 1e-6);
        assert(fegetround() == modes[i]);
    }
    assert(fesetround(saved) == 0);
    isim_image_free(tram);
    isim_image_free(chevron);
}

/* What tells a symbol apart: the parts that are inked and the gaps that stay open. Each box is in hundredths of the
   image and must hold at every weight. The outline and .fill variants usually reverse it. */
enum side { Over, Under };
struct shape { const char *name; double x, y, w, h; enum side side; double limit; };
static const struct shape shapes[] = {
    /* tray.fill is a solid pan under an open lid, with a thumb notch between its shoulders. */
    { "tray.fill", 40, 26, 20, 10, Under, .02 }, { "tray.fill", 15, 72, 70, 8, Over, .98 }, { "tray", 20, 72, 60, 6, Under, .02 },
    { "tray.fill", 48, 56, 4, 4, Under, .05 }, { "tray.fill", 38, 50, 2, 3, Over, .95 },
    /* The sun's disk is separate from its axial and diagonal rays. The crescent opens towards the upper right. */
    { "sun.max", 49, 16, 2, 2, Over, .6 }, { "sun.max", 73, 25, 2, 2, Over, .6 }, { "sun.max.fill", 49, 28, 2, 1, Under, .05 },
    { "moon.fill", 30, 66, 4, 4, Over, .95 }, { "moon.fill", 42, 15, 3, 3, Under, .05 },
    /* Even at black weight the bolt's strokes leave a passage through the middle. */
    { "bolt", 48, 49, 4, 2, Under, .05 }, { "bolt.fill", 48, 49, 4, 2, Over, .95 },
    /* The core of the flame and the compass needle change polarity. The vein opens through the leaf's right edge. */
    { "flame", 47, 65, 6, 5, Over, .95 }, { "flame.fill", 47, 65, 6, 5, Under, .05 },
    { "safari", 55, 43, 2, 2, Over, .95 }, { "safari.fill", 55, 43, 2, 2, Under, .05 },
    { "leaf.fill", 78, 60, 2, 2, Under, .05 }, { "leaf.fill", 76, 69, 2, 2, Over, .95 },
    /* A mark stays connected and separate from its ring, whether painted or cut out. */
    { "info.circle", 49, 28, 2, 2, Over, .9 }, { "info.circle", 49, 38, 2, 1, Under, .05 }, { "info.circle.fill", 49, 38, 2, 1, Over, .95 },
    { "checkmark.circle", 44.5, 67.5, 1, 1, Over, .9 }, { "checkmark.circle.fill", 54.5, 52, 1, 1, Under, .1 },
    { "clock", 49.5, 32, 1, 20, Over, .95 }, { "clock.fill", 32, 51.5, 18, 1, Under, .05 },
    /* A stem crosses the snowflake's hub. */
    { "snowflake", 49.5, 15, 1, 70, Over, .95 }, { "snowflake.circle.fill", 49.5, 49.5, 1, 1, Under, .05 },
    /* The foreground cloud changes with .fill, but not the weather around it. */
    { "cloud.sun", 35, 57, 10, 6, Under, .01 }, { "cloud.sun.fill", 35, 57, 10, 6, Over, .99 },
    { "cloud.moon.rain", 35, 38, 10, 6, Under, .01 }, { "cloud.moon.rain.fill", 35, 38, 10, 6, Over, .99 },
    { "cloud.bolt.rain.fill", 49, 73, 3, 4, Over, .9 }, { "cloud.bolt.rain.fill", 42, 63, 18, 2, Under, .05 },
    { "cloud.bolt.rain", 15, 68, 18, 18, Over, .03 }, { "cloud.bolt", 15, 68, 18, 18, Under, .01 },
    { "wind", 15, 38, 12, 2, Under, .05 }, { "wind", 15, 24, 12, 12, Over, .06 },
    /* Stripes, perforations, creases and saucers are gaps in the solid variant. */
    { "creditcard", 15, 34, 70, 1, Over, .9 }, { "creditcard.fill", 0, 34, 100, 1, Under, .02 },
    { "ticket", 64.75, 49, .5, 2, Over, .9 }, { "ticket.fill", 64.75, 49, .5, 2, Under, .1 }, { "ticket.fill", 64, 39, 2, 2, Over, .95 },
    { "building.columns.fill", 28, 47, 4, 25, Under, .05 }, { "building.columns.fill", 47, 21, 6, 3, Over, .95 },
    { "cup.and.saucer.fill", 48, 72.5, 4, 1, Under, .05 }, { "cup.and.saucer.fill", 46, 82, 8, 4, Over, .95 },
    { "map", 36.25, 33, .5, 34, Over, .9 }, { "map.fill", 36.25, 0, .5, 100, Under, .01 },
    { "bus.fill", 29, 24, 42, 31, Under, .02 }, { "bus.fill", 44, 68, 12, 1, Under, .05 }, { "tram.fill", 30, 30, 40, 23, Under, .02 },
    { "waveform", 49.5, 46, 1, 8, Under, .05 }, { "waveform.circle.fill", 49.5, 46, 1, 8, Over, .95 },
    /* Fold lines in the outline become open seams in the fill. */
    { "folder.fill", 30, 29, 40, 2, Under, .05 }, { "folder.fill", 30, 35, 40, 2, Over, .95 },
    { "envelope", 40, 50, 2, 2, Over, .5 }, { "envelope.fill", 40, 50, 2, 2, Under, .05 },
    { "paperplane", 48, 49, 2, 2, Over, .5 }, { "paperplane.fill", 48, 49, 2, 2, Under, .05 },
    /* The clapper stays off the bell, the door reverses and the ribbon crosses the whole box. */
    { "bell.fill", 46, 80, 8, 1, Under, .1 }, { "gearshape.fill", 45, 45, 10, 10, Under, .01 },
    { "house", 45, 65, 10, 10, Over, .99 }, { "house.fill", 45, 65, 10, 10, Under, .01 }, { "house.fill", 78.5, 21, 1.5, 3, Over, .9 },
    { "gift", 49.5, 33, 1, 36, Over, .9 }, { "gift.fill", 49, 33, 2, 36, Under, .01 },
    { "trash", 34, 50, 2, 16, Over, .7 }, { "trash.fill", 34, 50, 2, 16, Under, .3 }, { "trash.fill", 42, 50, 2, 16, Over, .95 },
    { "lock.open", 76, 45, 10, 6, Under, .05 }, { "lock.open.fill", 32, 58, 15, 14, Over, .99 },
    /* The narrowest bars and the locators keep clear gaps. The calendar has short first and last weeks. */
    { "barcode.viewfinder", 45.25, 40, .5, 20, Over, .9 }, { "barcode.viewfinder", 48, 40, 2, 20, Under, .05 },
    { "qrcode.viewfinder", 27, 32, .5, 6, Over, .9 }, { "qrcode.viewfinder", 33, 33, 4, 4, Under, .05 },
    { "calendar", 29, 41, 2, 2, Under, .05 }, { "calendar", 69, 41, 2, 2, Over, .95 }, { "calendar", 69, 71, 2, 2, Under, .05 },
    /* Tall and wide drawings: a scale beside the tube, legs apart, open wheels under a solid car. */
    { "thermometer.medium", 47, 70, 4, 6, Over, .95 }, { "thermometer.medium", 48, 25, 2, 5, Under, .05 }, { "thermometer.medium", 86, 45, 4, 1, Under, .05 },
    { "figure.walk", 48, 14, 4, 4, Over, .95 }, { "figure.walk", 44, 80, 8, 10, Under, .05 }, { "figure.run", 45, 90, 27, 8, Under, .05 },
    { "car.side.fill", 23, 72, 2, 3, Under, .05 }, { "car.side.fill", 44, 54, 12, 6, Over, .95 }, { "car.side", 44, 54, 12, 6, Under, .05 },
    /* Stacks and groups keep their members apart. */
    { "person.2.fill", 64, 25, 4, 4, Over, .95 }, { "person.2", 64, 25, 4, 4, Under, .05 }, { "person.3.fill", 48, 48, 4, 2, Under, .05 },
    { "doc.on.doc", 32, 62, 8, 12, Under, .05 }, { "doc.on.doc.fill", 32, 62, 8, 12, Over, .95 },
    { "cylinder.split.1x2.fill", 43, 22, 14, 6, Under, .05 }, { "cylinder.split.1x2.fill", 43, 43, 14, 8, Over, .95 },
    /* The staggered grid has a gap above the middle dot. The square grid has a dot there. */
    { "circle.hexagongrid.fill", 49.5, 21, .75, 2, Under, .05 }, { "circle.grid.3x3.fill", 49, 20, 2, 2, Over, .95 },
    { "circle.grid.3x3", 49, 49, 2, 2, Under, .05 }, { "chart.bar.fill", 34.5, 64, 1, 2, Under, .05 }, { "cellularbars", 49, 69, 2, 2, Under, .05 },
    /* A badge is a separate disk with a clear margin, even over a solid body. Its plus or hands are cut out. */
    { "person.badge.plus", 61.5, 72, 1, 3, Under, .05 }, { "person.badge.plus", 68, 69, 2, 2, Over, .95 }, { "person.badge.plus", 80, 70, 5, .5, Under, .1 },
    { "calendar.badge.clock", 86, 44, 2, 1, Under, .05 }, { "calendar.badge.clock", 87, 60, .5, 6, Under, .1 }, { "calendar.badge.clock", 85, 76, 4, 3, Over, .95 },
    { "bell.badge.fill", 53, 25, 1, 2, Under, .05 }, { "bell.badge.fill", 66, 22, 8, 8, Over, .95 }, { "bell.badge", 46, 46, 8, 8, Under, .05 },
    /* The bolt crosses the centre and is separated from the charged body. */
    { "battery.100percent.bolt", 44, 49, 2, 2, Over, .98 }, { "battery.100percent.bolt", 31, 51, 1, 1, Under, .05 },
    { "mic.and.signal.meter", 61, 28, 4, 12, Under, .05 }, { "mic.and.signal.meter.fill", 61, 28, 4, 12, Over, .95 },
};
/* Report every box that is wrong, not only the first. */
static int check_shape(const struct shape *s, int style) {
    double found = ink(s->name, style, s->x, s->y, s->w, s->h);
    if (s->side == Over ? found > s->limit : found < s->limit) return 0;
    fprintf(stderr, "%s, weight %d, scale %d: ink %.3f at %g,%g (%g x %g), expected %s %g\n", s->name, style & 255, style >> 8 & 3,
            found, s->x, s->y, s->w, s->h, s->side == Over ? "over" : "under", s->limit);
    return 1;
}
static void check_shapes(void) {
    int wrong = 0;
    for (size_t i = 0; i < G_N_ELEMENTS(shapes); i++)
        for (int weight = 1; weight <= 9; weight++) wrong += check_shape(&shapes[i], weight);
    /* The black weight at small scale leaves the least room. */
    static const struct shape heavy[] = {
        { "clock", 49.5, 22, 1, 1, Under, .05 }, { "magnifyingglass.circle", 68.5, 68.5, 1, 1, Under, .05 },
        { "snowflake", 81, 49, 5, 2, Under, .05 }, { "person.badge.plus", 49, 43, 2, 1, Under, .05 }, { "bell.badge", 48, 80, 4, 1, Under, .05 },
    };
    for (size_t i = 0; i < G_N_ELEMENTS(heavy); i++) wrong += check_shape(&heavy[i], 9 | (1 << 8));
    /* Direction: mirrored sidebars and skip buttons, and the ends of the arrows. */
    static const struct shape mirrored[] = {
        { "sidebar.left", 21, 32, 4, 3, Over, .9 }, { "sidebar.left", 75, 32, 4, 24, Under, .05 }, { "sidebar.right", 75, 32, 4, 3, Over, .9 },
        { "forward.fill", 48, 31, 1, 4, Under, .05 }, { "forward.fill", 52, 31, 2, 4, Over, .95 },
        { "backward.fill", 51, 31, 1, 4, Under, .05 }, { "backward.fill", 46, 31, 2, 4, Over, .95 },
    };
    static const struct shape arrows[] = {
        { "arrow.up", 19, 37, 2, 2, Over, .95 }, { "arrow.up", 19, 61, 2, 2, Under, .05 }, { "arrow.up", 49, 55, 2, 30, Over, .95 },
        { "arrow.down", 79, 61, 2, 2, Over, .95 }, { "arrow.down", 79, 37, 2, 2, Under, .05 },
        { "arrow.forward", 59, 19, 2, 2, Over, .95 }, { "arrow.backward", 39, 19, 2, 2, Over, .95 },
        { "arrow.up.right", 33, 11, 38, 2, Over, .95 }, { "arrow.down.left", 29, 87, 38, 2, Over, .95 },
    };
    for (size_t i = 0; i < G_N_ELEMENTS(mirrored); i++) wrong += check_shape(&mirrored[i], 4);
    for (size_t i = 0; i < G_N_ELEMENTS(arrows); i++) wrong += check_shape(&arrows[i], 4 | (2 << 8) | (32 * 32 << 10));
    assert(!wrong);
}

/* Comparisons that a single box cannot make. */
static void check_variants(void) {
    for (int weight = 1; weight <= 9; weight++) {
        /* gaps stay open between the parts of a solid symbol, however heavy its strokes */
        double least = 1;
        for (double y = 50; y < 65; y++) least = fmin(least, ink("gift.fill", weight, 25, y, 15, 1));
        assert(least < .6);
        least = 1;
        for (double y = 8; y < 40; y++) least = fmin(least, ink("house.fill", weight, 49.5, y, 1, 1));
        assert(least < .6);
        /* a filled shape reaches as far as the outline does: the outline's floor, wherever the image's margins put it */
        double floor_at = 98;
        while (floor_at > 60 && ink("house", weight, 25, floor_at, 50, 2) <= .9) floor_at -= .5;
        assert(floor_at > 75 && ink("house.fill", weight, 25, floor_at - 1, 50, 2) > .98);
        assert(ink("house", weight, 25, floor_at + 6, 50, 2) < .02 && ink("house.fill", weight, 25, floor_at + 6, 50, 2) < .02);
        assert(ink("battery.0.fill", weight, 0, 0, 100, 100) > ink("battery.0", weight, 0, 0, 100, 100));
        /* Eight teeth separated by notches, even when the gear is heavy. */
        for (int i = 0; i < 8; i++) {
            double tooth = i * M_PI / 4, gap = tooth + M_PI / 8;
            assert(ink("gearshape.fill", weight, 49 + 38 * cos(tooth), 49 + 38 * sin(tooth), 2, 2) > .9);
            assert(ink("gearshape.fill", weight, 49 + 38 * cos(gap), 49 + 38 * sin(gap), 2, 2) < .1);
        }
    }
}

static void check_batteries(void) {
    const char *names[] = { "battery.0percent", "battery.25percent", "battery.50percent",
                            "battery.75percent", "battery.100percent" };
    for (int level = 0; level <= 4; level++) {
        double w, h;
        int id = isim_image_symbol(names[level], &w, &h);
        assert(id && w > 1.9 * h && isim_image_symbol_layers(id) == (level ? 2 : 1));
        isim_image_free(id);
        /* Each step fills one more quarter, starting opposite the terminal. */
        for (int scale = 1; scale <= 3; scale++) {
            int style = (scale == 1 ? 9 : scale == 2 ? 4 : 1) | (scale << 8);
            for (int i = 0; i < 4; i++) {
                double charge = ink(names[level], style, 20 + 16 * i, 48, 2, 4);
                assert(i < level ? charge > .98 : charge < .02);
            }
        }
    }
    /* The last step meets the right wall with no hairline seam. */
    assert(ink("battery.100percent", 4, 20, 45, 59, 10) > .9999);
    assert(ink("battery.75", 4, 20, 45, 35, 10) > .99);
    assert(ink("battery.75", 4, 68, 45, 2, 10) < .01);
}

static void check_battery_layers(void) {
    const double colors[] = { 1, 0, 0, 1, 0, 1, 0, 1 };
    for (int bolt = 0; bolt <= 1; bolt++) {
        double w, h;
        int id = isim_image_symbol(bolt ? "battery.100percent.bolt" : "battery.25percent", &w, &h);
        assert(id && isim_image_symbol_layers(id) == 2);
        for (int scale = 1; scale <= 3; scale++) {
            cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 100 * scale, 80 * scale);
            screen_cr = cairo_create(s);
            cairo_scale(cr, scale, scale);
            cairo_rectangle(cr, 0, 0, 100, 42);
            cairo_clip(cr);
            double height = 100 * h / w;
            isim_image_draw_symbol_layered(id, 0, 40 - height / 2, 100, height, colors, 1, 5 | (2 << 8) | (34 * 32 << 10));
            cairo_surface_flush(s);
            assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
            int stride = cairo_image_surface_get_stride(s) / sizeof(uint32_t);
            const uint32_t *row = (const uint32_t *)cairo_image_surface_get_data(s) + 40 * scale * stride;
            /* Charge is secondary. The terminal switches layers when the bolt takes the primary colour. */
            assert(row[20 * scale] == 0xff00ff00);
            assert(row[45 * scale] == (bolt ? 0xffff0000 : 0));
            assert(row[89 * scale] == (bolt ? 0xff00ff00 : 0xffff0000));
            assert(row[84 * scale] == 0);
            /* Neither layer may escape the clip below the centre. */
            assert(row[(4 * stride + 20) * scale] == 0 && row[(4 * stride + 89) * scale] == 0);
            cairo_destroy(cr);
            cairo_surface_destroy(s);
        }
        isim_image_free(id);
    }
}

static void check_boxes(void) {
    const char *names[] = { "cloud", "cloud.fill" };
    for (int i = 0; i < 2; i++) {
        double w, h, box[3];
        int id = isim_image_symbol(names[i], &w, &h);
        assert(id);
        /* The small ultra-light glyph ends one pixel above the baseline at 3x. */
        assert(isim_image_symbol_size(id, 17, 1, 1, box));
        assert(fabs(box[2] + 1. / 3) < 1e-6);
        isim_image_free(id);
    }
    const char *fitted[] = { "cloud", "arrow.up", "play.fill" };
    for (size_t i = 0; i < sizeof fitted / sizeof *fitted; i++) {
        double w, h, box[3];
        int id = isim_image_symbol(fitted[i], &w, &h);
        assert(id);
        /* A legacy OS reserves the original square box regardless of the fitted dimensions. */
        setenv("ISIM_OS_VERSION", "18.0", 1);
        assert(isim_image_symbol_size(id, 17, 0, 0, box));
        assert(fabs(box[0] - 20.4) < 1e-6 && box[0] == box[1] && box[2] == 0);
        /* The same runtime can also draw an app using the compatibility design. */
        setenv("ISIM_OS_VERSION", "26.0", 1);
        assert(isim_image_symbol_size(id, 17, 0, 0, box));
        assert(fabs(box[0] - w * 17 - .5) < 1e-6 && fabs(box[1] - h * 17 - .5) < 1e-6 && box[2] == 0);
        isim_image_free(id);
    }
    /* the measured sizes as they are; between them the height is whole pixels, and it only grows */
    double w, h, box[3], last = 0;
    int id = isim_image_symbol("tram.fill", &w, &h);
    assert(id && isim_image_symbol_size(id, 17, 4, 2, box));
    assert(fabs(box[0] * 3 - 54) < 1e-6 && fabs(box[1] * 3 - 70) < 1e-6 && fabs(box[2] * 3 - 17) < 1e-6);
    /* At 16 pt the ink must exceed 58 pixels: at 32 pt it needed 117.
       A 4-pixel margin on each side brings the height to 67. */
    assert(isim_image_symbol_size(id, 16, 4, 2, box));
    assert(fabs(box[1] * 3 - 67) < 1e-6);
    for (double pt = 14; pt <= 60; pt += .5) {
        assert(isim_image_symbol_size(id, pt, 4, 2, box));
        assert(fabs(box[1] * 3 - round(box[1] * 3)) < 1e-6 && box[1] >= last && box[1] < last + (pt > 14 ? 1.7 : 99));
        last = box[1];
    }
    isim_image_free(id);
    /* The upper bound matters too. At 32 pt this glyph fits in 46 pixels
       of ink, so at 16 pt it fits in 23, plus the same margins. */
    id = isim_image_symbol("chevron.down", &w, &h);
    assert(id && isim_image_symbol_size(id, 16, 4, 2, box));
    assert(fabs(box[1] * 3 - 31) < 1e-6);
    isim_image_free(id);
}

/* Count solid pixels of each ink and 30% variable strokes, additive or cut out. */
struct symbol_ink { int primary, secondary, tertiary, dim, dim_cut, max_alpha, outside; };
/* A negative opacity selects ordinary single-colour drawing. */
static struct symbol_ink palette_ink(const char *name, double value, int style, double opacity, int count) {
    double w, h, rgba[] = {1, 0, 0, 1, 0, 0, 1, 1}, rgb[] = {1, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0, 1};
    int id = isnan(value) ? isim_image_symbol(name, &w, &h) : isim_image_symbol_variable(name, value, &w, &h);
    assert(id);
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 144, 144);
    screen_cr = cairo_create(s);
    cairo_scale(cr, 3, 3);
    if (count == 3) isim_image_draw_symbol_palette(id, 3, 3, 42, 42, rgb, opacity, style);
    else if (opacity >= 0) isim_image_draw_symbol_layered(id, 3, 3, 42, 42, rgba, opacity, style);
    else isim_image_draw_symbol(id, 3, 3, 42, 42, rgba, 1, style);
    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
    cairo_surface_flush(s);
    struct symbol_ink counts = {0};
    for (int y = 0; y < 144; ++y) {
        const uint32_t *row = (const uint32_t *)(cairo_image_surface_get_data(s) + y * cairo_image_surface_get_stride(s));
        for (int x = 0; x < 144; ++x) {
            counts.primary += row[x] == 0xffff0000;
            counts.secondary += row[x] == 0xff0000ff;
            counts.tertiary += row[x] == 0xff00ff00;
            int a = row[x] >> 24;
            if (a > counts.max_alpha) counts.max_alpha = a;
            counts.dim += a >= 75 && a <= 78;
            counts.dim_cut += a >= 177 && a <= 180;
            counts.outside += a && (x < 9 || y < 9 || x >= 135 || y >= 135);
        }
    }
    cairo_destroy(screen_cr); screen_cr = NULL;
    cairo_surface_destroy(s);
    isim_image_free(id);
    return counts;
}

static struct symbol_ink layer_ink(const char *name, double value, int style, double opacity) {
    return palette_ink(name, value, style, opacity, 2);
}

static void check_warning_marks(void) {
    const char *outline = "exclamationmark.triangle", *solid = "exclamationmark.triangle.fill";
    double w, h, fw, fh;
    int a = isim_image_symbol(outline, &w, &h), b = isim_image_symbol(solid, &fw, &fh);
    assert(a && b && w == fw && h == fh && fabs(w - 1.2) < .02 && fabs(h - 1.08) < .02);
    assert(isim_image_symbol_layers(a) == 2 && isim_image_symbol_layers(b) == 2);
    isim_image_free(a);
    isim_image_free(b);
    /* The dot clears the stem and the lower rim. On a solid background
       the mark extends farther down and is cut out in monochrome. */
    for (int scale = 1; scale <= 3; scale++) {
        int style = (scale == 1 ? 9 : scale == 2 ? 5 : 1) | (scale << 8) | (32 * 32 << 10);
        assert(ink(outline, style, 49.5, 40, 1, 12) > .95);
        assert(ink(outline, style, 49.5, 60, 1, 1) < .05);
        assert(ink(outline, style, 49.5, 66, 1, 1) > .95);
        assert(ink(outline, style, 49.5, 73, 1, 1) < .05);
        assert(ink(solid, style, 49.5, 38, 1, 18) < .05);
        assert(ink(solid, style, 49.5, 64, 1, 1) > .95);
        assert(ink(solid, style, 49.5, 72, 1, 1) < .05);
        struct symbol_ink palette = layer_ink(solid, NAN, style, 1);
        assert(palette.primary > 100 && palette.secondary > palette.primary && !palette.outside);
    }
}

/* A palette is one image for blending. Operators must not touch
   pixels outside the destination, even if the caller's clip is larger. */
static void check_palette_clip(void) {
    const double colors[] = {1, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0, 1};
    int style = 4 | (2 << 8) | (17 * 32 << 10);
    double w, h;
    int id = isim_image_symbol("cloud.sun.rain.fill", &w, &h);
    assert(id);
    const cairo_operator_t ops[] = {CAIRO_OPERATOR_CLEAR, CAIRO_OPERATOR_SOURCE, CAIRO_OPERATOR_DEST_IN};
    for (size_t i = 0; i < sizeof ops / sizeof *ops; ++i) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 64);
        screen_cr = cairo_create(s);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_paint(cr);
        cairo_rectangle(cr, 0, 0, 40, 64);
        cairo_clip(cr);
        cairo_operator_t op = ops[i];
        cairo_set_operator(cr, op);
        cairo_rectangle(cr, 1, 1, 5, 5);  /* prior paths must not enlarge the image clip */
        if (op != CAIRO_OPERATOR_CLEAR) isim_image_draw_symbol_palette(id, 16, 16, 32, 32, colors, op == CAIRO_OPERATOR_DEST_IN ? 1 : .5, style);
        else isim_image_draw_symbol_layered(id, 16, 16, 32, 32, colors, .5, style);
        assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS && cairo_get_operator(cr) == op);
        assert(cairo_in_clip(cr, 5, 5) && !cairo_in_clip(cr, 43, 32));
        cairo_surface_flush(s);
        int changed = 0;
        for (int y = 0; y < 64; ++y) {
            const uint32_t *row = (const uint32_t *)(cairo_image_surface_get_data(s) + y * cairo_image_surface_get_stride(s));
            for (int x = 0; x < 64; ++x) if (row[x] != 0xffffffff) {
                assert(x >= 16 && x < 40 && y >= 16 && y < 48);
                changed++;
            }
        }
        assert(changed > 100);
        if (op == CAIRO_OPERATOR_DEST_IN) assert(changed < 24 * 32);  /* ink survives the combined mask */
        cairo_destroy(cr);
        cairo_surface_destroy(s);
    }
    screen_cr = NULL;
    isim_image_free(id);
}

static void check_symbol_layers(void) {
    int modern = 5 | (2 << 8) | (34 * 32 << 10), legacy = 5;
    /* Fixed margins can consume a subpoint image. Its scale must stay
       invertible or Cairo rejects every subsequent draw on this context. */
    double w, h;
    int tiny = isim_image_symbol("bell.badge", &w, &h);
    assert(tiny);
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 8, 8);
    screen_cr = cairo_create(s);
    isim_image_draw_symbol(tiny, 0, 0, .5, .5, NULL, 1, legacy);
    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
    cairo_destroy(cr); screen_cr = NULL;
    cairo_surface_destroy(s);
    isim_image_free(tiny);
    /* Older systems lay these out in a square regardless of aspect. */
    const char *fitted[] = {"car.side", "person.3", "thermometer.medium", "forward.fill", "minus", "ellipsis", "tram"};
    for (size_t i = 0; i < sizeof fitted / sizeof *fitted; i++) {
        struct symbol_ink square = layer_ink(fitted[i], NAN, legacy, -1);
        assert(square.primary > 100 && !square.outside);
    }
    /* A variable speaker stays in the same enclosure even on hosts with
       Adwaita volume icons. Only the inner waves change with its value. */
    const char *speaker = "speaker.wave.3.circle.fill";
    struct symbol_ink plain = layer_ink(speaker, NAN, modern, 1);
    struct symbol_ink full = layer_ink(speaker, 1, modern, 1);
    struct symbol_ink muted = layer_ink(speaker, 0, modern, 1);
    assert(plain.secondary > 100 && plain.secondary == full.secondary && plain.primary == full.primary);
    assert(muted.primary > 100 && muted.primary < full.primary && muted.secondary > 100);
    /* The old entry point supplies two inks to a three-layer symbol. */
    const char *weather = "cloud.sun.rain.fill";
    struct symbol_ink pair = layer_ink(weather, NAN, modern, 1);
    struct symbol_ink three = palette_ink(weather, NAN, modern, 1, 3);
    assert(three.primary > 100 && three.secondary > 100 && three.tertiary > 20);
    assert(pair.primary == three.primary && pair.secondary == three.secondary + three.tertiary && !pair.tertiary);
    assert(palette_ink(weather, NAN, modern, .5, 3).max_alpha <= 128);
    assert(!palette_ink(weather, NAN, legacy, 1, 3).tertiary);
    /* A two-ink badge has a transparent cutout. A multicolour drawing can
       supply an additional inlay without changing the two palette roles. */
    const char *badge = "person.badge.plus";
    struct symbol_ink cutout = layer_ink(badge, NAN, modern, 1);
    struct symbol_ink inlaid = palette_ink(badge, NAN, modern, 1, 3);
    assert(inlaid.tertiary > 20 && !cutout.tertiary);
    assert(inlaid.primary == cutout.primary && inlaid.secondary == cutout.secondary);
    const char *groups[] = {"folder.badge.plus", "bell.badge.fill", "person.2.fill", "wifi.slash"};
    for (size_t i = 0; i < sizeof groups / sizeof *groups; ++i) {
        struct symbol_ink two = layer_ink(groups[i], NAN, modern, 1);
        assert(two.primary > 100 && two.secondary > 100);
        assert(layer_ink(groups[i], NAN, modern, -1).secondary == 0);
        assert(layer_ink(groups[i], NAN, legacy, 1).secondary == 0);
    }
    /* A device display appears only in layered drawing. A variable value
       on a non-variable symbol must retain the same two layers. */
    struct symbol_ink phone = layer_ink("iphone", NAN, modern, 1);
    struct symbol_ink flat = layer_ink("iphone", NAN, modern, -1);
    struct symbol_ink fixed = layer_ink("iphone", .5, modern, 1);
    assert(phone.primary > 0 && phone.secondary > 0 && !phone.outside);
    assert(flat.primary == phone.primary && !flat.secondary && !flat.outside);
    assert(fixed.primary == phone.primary && fixed.secondary == phone.secondary);
    assert(!layer_ink("iphone", NAN, legacy, 1).secondary);
    /* Applying the image alpha separately to the mark and circle would yield 75%. */
    int a = layer_ink("plus.circle.fill", NAN, modern, .5).max_alpha;
    assert(a >= 127 && a <= 128);
    assert(layer_ink("plus.circle.fill", NAN, modern, 0).max_alpha == 0);

    const char *variable[] = {"chart.bar.fill", "waveform", "speaker.wave.3", "speaker.wave.3.fill"};
    for (size_t i = 0; i < sizeof variable / sizeof *variable; ++i) {
        const char *name = variable[i];
        struct symbol_ink off = layer_ink(name, 0, modern, -1), half = layer_ink(name, .5, modern, -1);
        struct symbol_ink on = layer_ink(name, 1, modern, -1);
        assert(off.primary < half.primary && half.primary < on.primary);
        assert(off.dim > half.dim && half.dim > on.dim);
        assert(layer_ink(name, -1, modern, -1).primary == off.primary);
        assert(layer_ink(name, 2, modern, -1).primary == on.primary);
    }
    assert(layer_ink("speaker.wave.3", 0, modern, -1).primary > 100);   /* the speaker stays lit */
    assert(layer_ink("chart.bar.fill", 0, modern, -1).primary == 0);
    assert(layer_ink("chart.bar.fill", 1. / 3, modern, -1).primary < layer_ink("chart.bar.fill", .34, modern, -1).primary);
    /* An inactive cutout removes 30% of the disk's ink, leaving 70% in place. */
    assert(layer_ink("waveform.circle.fill", 0, modern, -1).dim_cut > layer_ink("waveform.circle.fill", 1, modern, -1).dim_cut + 100);
    assert(layer_ink("waveform", 0, legacy, -1).primary == layer_ink("waveform", 1, legacy, -1).primary);
    assert(layer_ink("heart", 0, modern, -1).primary == layer_ink("heart", NAN, modern, -1).primary);
}

/* Across the middle of a speaker the horn stays lit, followed by one stroke per
   active wave. On the microphone the dots run up the left of the image. */
static void check_audio_symbols(void) {
    static const struct { const char *name; int steps, fixed; } cases[] = {
        { "speaker.wave.1.fill", 1, 1 }, { "speaker.wave.2", 2, 2 }, { "speaker.wave.3", 3, 2 },
        { "mic.and.signal.meter", 4, 0 }, { "waveform", 6, 0 }
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        const char *name = cases[i].name;
        int mic = !strncmp(name, "mic.", 4);
        double w, h;
        int ordinary = isim_image_symbol(name, &w, &h);
        assert(ordinary);
        if (cases[i].fixed) assert(w > h);
        isim_image_free(ordinary);
        for (int step = 0; step <= cases[i].steps; step++) {
            double iw, ih;
            int id = isim_image_symbol_variable(name, (double)step / cases[i].steps, &iw, &ih);
            assert(id && iw == w && ih == h);
            int width = (int)lround(96 * w), height = (int)lround(96 * h);
            cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
            screen_cr = cairo_create(s);
            cairo_scale(cr, 3, 3);
            isim_image_draw_symbol(id, 0, 0, width / 3., height / 3., NULL, 1, 5 | (2 << 8) | (32 * 32 << 10));
            cairo_surface_flush(s);
            int runs = 0, in = 0;
            for (int p = 0; p < (mic ? height : width); p++) {
                int x = mic ? width * 15 / 100 : p, y = mic ? height - 1 - p : height / 2;
                int lit = cairo_image_surface_get_data(s)[y * cairo_image_surface_get_stride(s) + x * 4 + 3] > 128;
                if (lit && !in) runs++;
                if (mic && step == 1 && lit) assert(y > 3 * height / 4);
                in = lit;
            }
            assert(runs == step + cases[i].fixed);
            cairo_destroy(cr);
            cairo_surface_destroy(s);
            isim_image_free(id);
        }
    }
}

/* The variable value selects whole bars or waves. Changing the value never
   changes the layout, and a full signal has the ordinary symbol's ink. */
static void check_signal_symbols(void) {
    const struct { const char *name; int steps; } cases[] = {
        {"wifi", 3}, {"cellularbars", 4}, {"chart.bar", 3}, {"chart.bar.fill", 3}
    };
    int style = 5 | (2 << 8) | (34 * 32 << 10);
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        const char *name = cases[i].name;
        double w, h, vw, vh;
        int id = isim_image_symbol(name, &w, &h);
        assert(id && w > 1.3 * h && isim_image_symbol_layers(id) == 1);
        isim_image_free(id);
        struct symbol_ink last = layer_ink(name, 0, style, -1);
        assert(!last.primary && last.dim > 100);
        int previous_area = 0;
        for (int j = 1; j <= cases[i].steps; j++) {
            double upper = (double)j / cases[i].steps;
            id = isim_image_symbol_variable(name, upper, &vw, &vh);
            assert(id && vw == w && vh == h);
            isim_image_free(id);
            struct symbol_ink at = layer_ink(name, upper, style, -1);
            double lower = (j - 1.) / cases[i].steps;
            struct symbol_ink start = layer_ink(name, lower + 1e-6, style, -1);
            assert(start.primary == at.primary && start.dim == at.dim);
            assert(!at.outside);  /* A square destination still contains the wide signal. */
            /* The smallest wave or shortest bar lights first. */
            assert(at.primary - last.primary > previous_area && at.dim < last.dim);
            previous_area = at.primary - last.primary;
            last = at;
        }
        struct symbol_ink full = layer_ink(name, NAN, style, -1);
        assert(last.primary == full.primary && last.dim == full.dim);
    }

    /* The slash stays in front and lit even when all the waves are dim. */
    struct symbol_ink off = layer_ink("wifi.slash", 0, style, 1);
    struct symbol_ink on = layer_ink("wifi.slash", 1, style, 1);
    assert(off.primary > 100 && off.primary == on.primary);
    assert(!off.secondary && on.secondary > 100 && off.dim > on.dim);
}

/* Bounding the symbol group must not change a pixel. Rotation can change Cairo's antialiasing if the clip rotates with
   the icon. Run this last: it leaves the unbounded path selected. */
static int check_symbol_bounds(void) {
    const char *names[] = {"gearshape", "magnifyingglass", "heart.fill", "plus.circle.fill", "ellipsis", "bell.slash", "square.grid.3x3",
                           "1.circle", "bolt", "tray.fill", "gift.fill", "calendar", "battery.100percent.bolt", "cloud.sun.rain.fill",
                           "snowflake", "ticket.fill", "qrcode.viewfinder", "person.badge.plus", "calendar.badge.clock"};
    queries = 0;
    for (int scale = 1; scale <= 3; scale++) {
        int width = 96 * scale;
        cairo_surface_t *images[2];
        for (int i = 0; i < 2; i++) images[i] = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, width);
        for (int mode = 0; mode < 16; mode++) {
            /* Rotated and out-of-range draws bypass bounding for every symbol.
               Exercise these guards on the gear and magnifier at each scale. */
            int rotate = mode < 12 && mode % 3;
            size_t count = rotate || mode == 12 || mode == 15 ? 2 : G_N_ELEMENTS(names);
            for (size_t i = 0; i < count; i++) {
                double w, h, tint[] = {.91, .36, .73, .92};
                int id = isim_image_symbol(names[i], &w, &h);
                assert(id);
                for (reference = 0; reference <= 1; reference++) {
                    cairo_surface_t *s = images[reference];
                    screen_cr = cairo_create(s);
                    cairo_scale(cr, scale, scale);
                    cairo_set_source_rgb(cr, .24, .38, .81);
                    cairo_paint(cr);
                    if (mode % 2) {
                        cairo_rectangle(cr, 38, 21, 55, 55);
                        cairo_clip(cr);
                    }
                    cairo_translate(cr, 48.2, 47.7);
                    if (rotate) cairo_rotate(cr, mode * .315);
                    if (mode % 4 == 1) cairo_scale(cr, -1, .68);
                    double d = mode < 3 ? 1.8 : mode < 9 ? 19.5 : 63.1;
                    if (mode >= 12) d = (double[]){.75, 1, 128, 129}[mode - 12];
                    if (mode == 10) cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
                    isim_image_draw_symbol(id, -d / 2, -d / 2, d, d, mode % 3 ? tint : NULL, .85, mode % 9 + 1);
                    /* Also check that a subsequent draw keeps the caller's clip. */
                    cairo_rectangle(cr, 27, 20, 4, 4);
                    cairo_fill(cr);
                    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
                    cairo_surface_flush(s);
                    cairo_destroy(cr); screen_cr = NULL;
                }
                size_t bytes = (size_t)width * cairo_image_surface_get_stride(images[0]);
                if (memcmp(cairo_image_surface_get_data(images[0]), cairo_image_surface_get_data(images[1]), bytes)) {
                    fprintf(stderr, "Symbol bounds differ for %s at %dx in mode %d\n", names[i], scale, mode);
                    return 1;
                }
                isim_image_free(id);
            }
        }
        for (int i = 0; i < 2; i++) cairo_surface_destroy(images[i]);
    }
    assert(queries > 0);
    return 0;
}

int main(void) {
    double none[2];
    assert(!isim_image_symbol("calendar.fill", &none[0], &none[1]));    /* not every symbol has a .fill */
    check_symbol_metrics();
    check_square_boxes();
    check_fitted_sizes();
    check_fitted_bounds();
    check_symbol_rounding();
    check_boxes();
    check_shapes();
    check_variants();
    check_batteries();
    check_battery_layers();
    check_warning_marks();
    check_palette_clip();
    check_symbol_layers();
    check_audio_symbols();
    check_signal_symbols();
    return check_symbol_bounds();
}
