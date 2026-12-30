/* Compare the same glyphs with and without bounding the symbol group.
 * Rotation can change Cairo's antialiasing if the clip rotates with the icon. */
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

    /* Additional iPhone measurements at fractional sizes and intermediate
       weights. The first two share a four-pixel vertical margin with 14 pt. */
    int circle = isim_image_symbol("circle", &w, &h), share = isim_image_symbol("square.and.arrow.up", &w, &h);
    assert(isim_image_symbol_size(circle, 13.5, 4, 2, size));
    assert(lround(size[0] * 3) == 49 && lround(size[1] * 3) == 49 && lround(size[2] * 3) == 10);
    assert(isim_image_symbol_size(share, 13.5, 4, 2, size));
    assert(lround(size[0] * 3) == 46 && lround(size[1] * 3) == 56 && lround(size[2] * 3) == 10);
    assert(isim_image_symbol_size(share, 42, 4, 2, size));
    assert(lround(size[2] * 3) == 30);
    assert(isim_image_symbol_size(circle, 32, 5, 2, size));
    assert(lround(size[1] * 3) == 113 && lround(size[2] * 3) == 23);
    isim_image_free(share);
    isim_image_free(circle);

    /* The advance next to text at small and large scale, outside the table. */
    int heart = isim_image_symbol("heart", &w, &h);
    assert(isim_image_symbol_size(heart, 21, 4, 1, size) && lround(size[0] * 3) == 61);
    assert(isim_image_symbol_size(heart, 29, 4, 3, size) && lround(size[0] * 3) == 136);
    isim_image_free(heart);
}

/* Regular symbol widths in pixels at 3x, measured from the start of the text beside the image
   in an HStack. The two side bearings can move the text either way from a scaled image width. */
static void check_symbol_widths(void) {
    static const int samples[][2] = { {28, 89}, {33, 106}, {40, 129}, {47, 152}, {53, 171} };
    double w, h, box[3];
    int id = isim_image_symbol("tram.fill", &w, &h);
    assert(id);
    for (size_t i = 0; i < sizeof samples / sizeof *samples; i++) {
        assert(isim_image_symbol_size(id, samples[i][0], 4, 2, box));
        assert(lround(box[0] * 3) == samples[i][1]);
    }
    /* At 23 pt, the semibold ink needs 62 pixels plus two 9-pixel bearings.
       Check the interpolated weights too, across changes in those bearings. */
    assert(isim_image_symbol_size(id, 23, 6, 2, box) && fabs(box[0] * 3 - 80) < 1e-6);
    double previous[9] = {0};
    for (double pt = 14; pt <= 48; pt += .25) {
        double lighter = 0;
        for (int weight = 1; weight <= 9; weight++) {
            assert(isim_image_symbol_size(id, pt, weight, 2, box));
            assert(box[0] >= lighter && box[0] >= previous[weight - 1]);
            lighter = previous[weight - 1] = box[0];
        }
    }
    isim_image_free(id);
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
    static const char *marks[] = { "arrow.up", "arrow.down", "thermometer.medium", "capsule",
                                   "car.side", "iphone", "figure.walk", "battery.50percent", "ticket",
                                   "location.fill", "lightbulb", "tv.fill", "seal", "tag", "music.note", "wind", "cloud.sun" };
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
                double box[3];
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
    /* A wider or taller destination only adds empty space around a circle.
       Check the ink as well as the bounds so clipping cannot hide an oversized ring. */
    const char *round_marks[] = { "circle", "clock", "checkmark.circle.fill", "ellipsis.circle", "ellipsis.circle.fill" };
    for (size_t i = 0; i < sizeof round_marks / sizeof *round_marks; ++i) {
        double w, h;
        int id = isim_image_symbol(round_marks[i], &w, &h);
        int style = 4 | (2 << 8) | (17 * 32 << 10);
        assert(id);
        int square = check_ink_inside(id, style, 2, 48, 48);
        int wide = check_ink_inside(id, style, 2, 96, 48);
        int tall = check_ink_inside(id, style, 2, 48, 96);
        assert(abs(wide - square) < 255 && abs(tall - square) < 255);
        check_ink_inside(id, style, 2, 96, 6);
        check_ink_inside(id, style, 2, 6, 96);
        isim_image_free(id);
    }
    /* These use measured, non-square boxes, even when the rounded width
       and height happen to agree at a particular point size or weight. */
    const char *resized[] = { "ellipsis", "minus", "gift", "heart.fill", "bolt" };
    for (size_t i = 0; i < sizeof resized / sizeof *resized; ++i) {
        double w, h;
        int id = isim_image_symbol(resized[i], &w, &h);
        int style = 4 | (2 << 8) | (17 * 32 << 10);
        assert(id);
        check_ink_inside(id, style, 2, 48, 48);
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

    const char *marks[] = { "thermometer.medium", "car.side", "capsule", "figure.walk",
                            "arrow.up", "iphone", "exclamationmark.triangle.fill", "ticket", "ticket.fill",
                            "location.fill", "lightbulb", "tv.fill", "seal", "tag", "music.note", "wind", "cloud.sun" };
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
    /* Heights include both bearings. A row can get its height from the
       symbol rather than the adjacent label, especially at bold weights. */
    static const struct { const char *name; int pt, weight, pixels; } heights[] = {
        { "location.fill", 15, 4, 52 }, { "location", 17, 4, 58 }, { "location.fill", 22, 7, 82 },
        { "seal", 15, 4, 60 }, { "tag", 15, 4, 58 }, { "cloud.sun.fill", 15, 4, 55 },
        { "wind", 22, 4, 70 }, { "tv.fill", 22, 4, 77 }, { "lightbulb.fill", 22, 4, 87 }, { "music.note", 22, 4, 78 },
    };
    for (size_t i = 0; i < sizeof heights / sizeof *heights; ++i) {
        int id = isim_image_symbol(heights[i].name, &w, &h);
        assert(id && isim_image_symbol_size(id, heights[i].pt, heights[i].weight, 2, box));
        assert(lround(box[1] * 3) == heights[i].pixels);
        isim_image_free(id);
    }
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

/* The parts of a drawing that only one of the outline and .fill variants has. */
static void check_variants(void) {
    /* The sidebar has three short rows with air between them, mirrored on the right. */
    for (int i = 0; i < 3; i++) {
        assert(ink("sidebar.left", 4, 21, 32 + 10 * i, 4, 3) > .9);
        assert(ink("sidebar.right", 4, 75, 32 + 10 * i, 4, 3) > .9);
    }
    assert(ink("sidebar.left", 4, 21, 37, 4, 3) < .05);
    assert(ink("sidebar.left", 4, 75, 32, 4, 24) < .05);
    for (int weight = 1; weight <= 9; weight++) {
        /* tray.fill is a solid pan under an open lid */
        assert(ink("tray.fill", weight, 40, 26, 20, 10) < .02);
        assert(ink("tray.fill", weight, 15, 72, 70, 8) > .98);
        assert(ink("tray", weight, 20, 72, 60, 6) < .02);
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
    }
}

/* The negative space between the parts of these symbols carries through to .fill. */
static void check_symbol_details(void) {
    /* The stroke limit that keeps the bolt open must not limit its solid variant. */
    assert(ink("bolt.fill", 9, 0, 0, 100, 100) > ink("bolt.fill", 6, 0, 0, 100, 100));
    for (int weight = 1; weight <= 9; weight++) {
        /* Each sun has a separate disk, with both axial and diagonal rays. */
        assert(ink("sun.max", weight, 49, 16, 2, 2) > .6);
        assert(ink("sun.max", weight, 73, 25, 2, 2) > .6);
        assert(ink("sun.max.fill", weight, 49, 28, 2, 1) < .05);
        assert(ink("sun.min", weight, 49, 20, 2, 2) > .6);
        assert(ink("sun.min", weight, 70, 28, 2, 2) > .6);
        assert(ink("sun.min.fill", weight, 49, 29, 2, 1) < .05);
        /* The crescent opens towards the upper right, leaving room for a star. */
        assert(ink("moon.fill", weight, 30, 66, 4, 4) > .95);
        assert(ink("moon.fill", weight, 42, 15, 3, 3) < .05);
        assert(ink("moon.stars", weight, 72, 18, 4, 4) > .8);
        /* The bolt's tips lean in opposite directions. Even at black weight
           the two horizontal strokes must leave a passage through the middle. */
        assert(ink("bolt.fill", weight, 60, 20, 2, 4) > .6);
        assert(ink("bolt.fill", weight, 38, 76, 2, 4) > .6);
        assert(ink("bolt", weight, 48, 49, 4, 2) < .05);
        assert(ink("bolt.fill", weight, 48, 49, 4, 2) > .95);
        /* The core changes polarity and stays separate from the outer flame. */
        assert(ink("flame.fill", weight, 34, 20, 2, 4) > .95);
        assert(ink("flame", weight, 47, 65, 6, 5) > .95);
        assert(ink("flame.fill", weight, 47, 65, 6, 5) < .05);
        assert(ink("flame", weight, 47, 78, 6, 1) > .95);
        double y = 79;
        while (y < 87 && ink("flame", weight, 48, y, 4, 1) > .05) y++;
        assert(y < 87 && ink("flame.fill", weight, 48, y, 4, 1) > .95);
        /* The vein opens through the right edge without removing the stem. */
        assert(ink("leaf", weight, 48, 48, 2, 2) > .65);
        assert(ink("leaf.fill", weight, 48, 48, 2, 2) < .35);
        assert(ink("leaf.fill", weight, 78, 60, 2, 2) < .05);
        assert(ink("leaf.fill", weight, 76, 69, 2, 2) > .95);
        /* A pivot in the compass needle has the opposite polarity to the needle. */
        assert(ink("safari", weight, 48, 48, 4, 4) < .05);
        assert(ink("safari", weight, 55, 43, 2, 2) > .95);
        assert(ink("safari.fill", weight, 48, 48, 4, 4) > .95);
        assert(ink("safari.fill", weight, 55, 43, 2, 2) < .05);
    }
}

/* The mark stays connected and separate from its ring, whether painted or cut out. */
static void check_round_marks(void) {
    for (int weight = 1; weight <= 9; weight++) {
        /* A separate dot, upright stem and full-width foot. */
        assert(ink("info.circle", weight, 49, 28, 2, 2) > .9);
        assert(ink("info.circle", weight, 49, 38, 2, 1) < .05);
        assert(ink("info.circle.fill", weight, 49, 38, 2, 1) > .95);
        assert(ink("info.circle", weight, 51, 48, 1, 20) > .9);
        assert(ink("info.circle.fill", weight, 41, 70.5, 18, 1) < .1);
        /* The two arms meet below the centre. */
        assert(ink("checkmark.circle", weight, 38.5, 60.5, 1, 1) > .9);
        assert(ink("checkmark.circle", weight, 44.5, 67.5, 1, 1) > .9);
        assert(ink("checkmark.circle.fill", weight, 54.5, 52, 1, 1) < .1);
        /* Both clock hands reach the pivot. */
        assert(ink("clock", weight, 49.5, 32, 1, 20) > .95);
        assert(ink("clock.fill", weight, 32, 51.5, 18, 1) < .05);
    }
    /* Even small, black-weight symbols leave a gap above the minute hand
       and beyond the end of the magnifying glass handle. */
    int heavy = 9 | (1 << 8);
    assert(ink("clock", heavy, 49.5, 22, 1, 1) < .05);
    assert(ink("magnifyingglass.circle", heavy, 68.5, 68.5, 1, 1) < .05);
    assert(ink("magnifyingglass.circle.fill", heavy, 68.5, 68.5, 1, 1) > .95);
}

/* The upright stem crosses the hub. A fork on either side reaches out
   towards the diagonal arms, with a gap between the neighbouring tips. */
static void check_snowflake(void) {
    double previous = 0;
    for (int weight = 1; weight <= 9; weight++) {
        double area = ink("snowflake", weight, 0, 0, 100, 100);
        assert(area > previous && area < .5);
        previous = area;
        assert(ink("snowflake", weight, 49.5, 15, 1, 70) > .95);
        assert(ink("snowflake", weight, 72, 36, 4, 3) > .15);
        assert(ink("snowflake", weight, 58, 17, 5, 5) > .08);
        assert(ink("snowflake.fill", weight, 37, 78, 5, 5) > .08);
        assert(ink("snowflake.circle.fill", weight, 49.5, 49.5, 1, 1) < .05);
    }
    int heavy = 9 | (1 << 8);
    assert(ink("snowflake", heavy, 81, 49, 5, 2) < .05);
    assert(ink("snowflake.circle.fill", heavy, 62, 49.5, 4, 1) > .95);
}

/* The foreground cloud changes with .fill. The weather above and below
   it remains recognizable even without colour to separate the parts. */
static void check_weather_symbols(void) {
    static const struct { const char *name; int y; } clouds[] = {
        { "cloud.sun", 60 }, { "cloud.moon", 56 }, { "cloud.sun.rain", 47 }, { "cloud.moon.rain", 41 },
        { "cloud.bolt", 34 }, { "cloud.bolt.rain", 34 }, { "cloud.rain", 34 }
    };
    for (int weight = 1; weight <= 9; weight++) {
        for (size_t i = 0; i < sizeof clouds / sizeof *clouds; i++) {
            char solid[32];
            snprintf(solid, sizeof solid, "%s.fill", clouds[i].name);
            assert(ink(clouds[i].name, weight, 35, clouds[i].y - 3, 10, 6) < .01);
            assert(ink(solid, weight, 35, clouds[i].y - 3, 10, 6) > .99);
        }
        /* Three gusts with air between them and open curls above and below. */
        for (int i = 0; i < 3; i++)
            assert(ink("wind", weight, 15, 24 + 17 * i, 12, 12) > .06);
        assert(ink("wind", weight, 15, 38, 12, 2) < .05);
        assert(ink("wind", weight, 15, 55, 12, 2) < .05);
        assert(ink("wind", weight, 47, 9, 6, 9) > .05);
        assert(ink("wind", weight, 45, 82, 6, 9) > .05);
        assert(ink("wind", weight, 48, 19, 4, 4) < .05);
        assert(ink("wind", weight, 46, 77, 4, 4) < .05);
        /* Both skies have rain below the cloud, but only the sun has an upright ray.
           The upper right of the crescent stays open. */
        assert(ink("cloud.sun.rain.fill", weight, 63, 6, 8, 12) > .04);
        assert(ink("cloud.moon.rain.fill", weight, 85, 10, 8, 8) < .01);
        assert(ink("cloud.moon.rain.fill", weight, 70, 21, 4, 3) > .9);
        assert(ink("cloud.sun.rain", weight, 12, 75, 48, 20) > .02);
        assert(ink("cloud.moon.rain", weight, 15, 72, 50, 22) > .02);
        /* Showers flank the lightning strike, leaving space between it and the cloud. */
        assert(ink("cloud.bolt.rain.fill", weight, 49, 73, 3, 4) > .9);
        assert(ink("cloud.bolt.rain.fill", weight, 42, 63, 18, 2) < .05);
        assert(ink("cloud.bolt.rain", weight, 15, 68, 18, 18) > .03);
        assert(ink("cloud.bolt.rain", weight, 71, 68, 18, 18) > .03);
        assert(ink("cloud.bolt", weight, 15, 68, 18, 18) < .01);
        /* A rising disk over three horizontal bands, with air between them. */
        assert(ink("sun.haze", weight, 44, 39, 12, 8) < .01);
        assert(ink("sun.haze.fill", weight, 44, 39, 12, 8) > .99);
        for (int i = 0; i < 3; i++)
            assert(ink("sun.haze.fill", weight, 17, 60 + 14 * i, 66, 8) > .08);
        assert(ink("sun.haze.fill", weight, 35, 58, 30, 1) < .05);
        assert(ink("sun.haze.fill", weight, 25, 70, 50, 1) < .05);
        assert(ink("sun.haze.fill", weight, 25, 83, 50, 1) < .05);
    }
}

static void check_commerce_symbols(void) {
    /* Regular 17 pt images, with UIKit's half-point horizontal and two-pixel vertical margins at 3x. */
    double w, h;
    int id = isim_image_symbol("creditcard.fill", &w, &h);
    assert(id && lround((17 * w + .5) * 3) == 71 && lround(17 * h * 3) + 2 == 51);
    isim_image_free(id);
    id = isim_image_symbol("cup.and.saucer.fill", &w, &h);
    assert(id && lround((17 * w + .5) * 3) == 77 && lround(17 * h * 3) + 2 == 57);
    isim_image_free(id);
    for (int weight = 1; weight <= 9; weight++) {
        /* Four separate columns under an open or solid pediment. */
        for (int i = 0; i < 4; i++)
            assert(ink("building.columns", weight, 19.5 + 20 * i, 47, 1, 25) > .9);
        for (int i = 0; i < 3; i++)
            assert(ink("building.columns.fill", weight, 28 + 20 * i, 47, 4, 25) < .05);
        assert(ink("building.columns", weight, 47, 21, 6, 3) < .05);
        assert(ink("building.columns.fill", weight, 47, 21, 6, 3) > .95);
        /* Both the full-width stripe and the lower-left chip reverse polarity. */
        assert(ink("creditcard", weight, 15, 34, 70, 1) > .9);
        assert(ink("creditcard.fill", weight, 0, 34, 100, 1) < .02);
        assert(ink("creditcard", weight, 26, 64, 6, 7) > .95);
        assert(ink("creditcard.fill", weight, 26, 64, 6, 7) < .05);
        /* Both ticket edges have a bite out of the middle. The perforations
           switch from ink to holes, without joining into a continuous line. */
        for (int side = 0; side < 2; side++) {
            int x = side ? 82 : 15;
            assert(ink("ticket.fill", weight, x, 25, 3, 4) > .95);
            assert(ink("ticket.fill", weight, x, 48, 3, 4) < .05);
        }
        assert(ink("ticket", weight, 35, 40, 15, 20) < .05);
        assert(ink("ticket.fill", weight, 35, 40, 15, 20) > .95);
        for (int y = 30; y <= 70; y += 20) {
            assert(ink("ticket", weight, 64.75, y - 1, .5, 2) > .9);
            assert(ink("ticket.fill", weight, 64.75, y - 1, .5, 2) < .1);
        }
        assert(ink("ticket.fill", weight, 64, 39, 2, 2) > .95);
        /* Open rim, bowl, gap and saucer, with a handle only on the right. */
        assert(ink("cup.and.saucer.fill", weight, 40, 24, 20, 4) < .05);
        assert(ink("cup.and.saucer", weight, 42, 50, 16, 6) < .05);
        assert(ink("cup.and.saucer.fill", weight, 42, 50, 16, 6) > .95);
        assert(ink("cup.and.saucer.fill", weight, 48, 72.5, 4, 1) < .05);
        assert(ink("cup.and.saucer.fill", weight, 46, 82, 8, 4) > .95);
        assert(ink("cup.and.saucer", weight, 82, 27, 10, 18) > .03);
        assert(ink("cup.and.saucer", weight, 8, 27, 10, 18) < .01);
    }
}

static void check_transport_and_media(void) {
    for (int weight = 1; weight <= 9; weight++) {
        /* Both creases cut all the way through the ends of the folded map. */
        for (int i = 0; i < 2; i++) {
            assert(ink("map", weight, 36.25 + i * 27, 33, .5, 34) > .9);
            assert(ink("map.fill", weight, 36.25 + i * 27, 0, .5, 100) < .01);
        }
        assert(ink("map.fill", weight, 44, 34, 12, 32) > .95);
        /* The bus has a grille below the windscreen, punched out in the solid variant. */
        assert(ink("bus", weight, 44, 67.5, 12, .5) > .95);
        assert(ink("bus.fill", weight, 44, 68, 12, 1) < .05);
        /* Both windshields stay open. The rail tie stays separate from the tram body. */
        assert(ink("bus.fill", weight, 29, 24, 42, 31) < .02);
        assert(ink("tram.fill", weight, 30, 30, 40, 23) < .02);
        int y = 90;
        while (y > 74 && ink("tram.fill", weight, 42, y, 16, 1) < .9) y--;
        while (y > 74 && ink("tram.fill", weight, 42, y, 16, 1) > .1) y--;
        assert(y > 74 && ink("tram.fill", weight, 42, 70, 16, 3) > .95);
        /* The middle bars remain separate, including when cut out of a small enclosure. */
        assert(ink("waveform", weight, 49.5, 46, 1, 8) < .05);
        assert(ink("waveform.circle.fill", weight, 49.5, 46, 1, 8) > .95);
        assert(ink("waveform.circle.fill", weight, 45.25, 47, .5, 6) < .05);
    }
    /* The rightmost bar rises above the leftmost. */
    assert(ink("waveform", 4, 14, 38, 2, 1) < .05);
    assert(ink("waveform", 4, 84, 38, 2, 1) > .95);
    /* Mirrored skip buttons each have two distinct triangles. */
    assert(ink("forward.fill", 4, 48, 31, 1, 4) < .05 && ink("forward.fill", 4, 52, 31, 2, 4) > .95);
    assert(ink("backward.fill", 4, 51, 31, 1, 4) < .05 && ink("backward.fill", 4, 46, 31, 2, 4) > .95);
    assert(ink("play", 4, 37, 44, 16, 12) < .05 && ink("play.fill", 4, 37, 44, 16, 12) > .95);
}

/* Fold lines in the outline become open seams in the fill. Even the black
   weight must leave the cuts clear and the panels on either side intact. */
static void check_mail_symbols(void) {
    /* The pocket lip stays separate from the top edge at the heaviest weight. */
    assert(ink("folder", 9, 50, 29, 20, 1) < .5);
    for (int weight = 1; weight <= 9; weight++) {
        /* The folder pocket has a narrow opening with a solid front below it. */
        assert(ink("folder.fill", weight, 30, 29, 40, 2) < .05);
        assert(ink("folder.fill", weight, 30, 35, 40, 2) > .95);
        /* The thumb notch cuts into the pan but leaves both shoulders. */
        assert(ink("tray.fill", weight, 48, 56, 4, 4) < .05);
        assert(ink("tray.fill", weight, 38, 50, 2, 3) > .95);
        assert(ink("tray.fill", weight, 60, 50, 2, 3) > .95);
        /* The wing gap opens all the way to the tail. */
        assert(ink("paperplane", weight, 48, 49, 2, 2) > .5);
        assert(ink("paperplane.fill", weight, 48, 49, 2, 2) < .05);
        assert(ink("paperplane.fill", weight, 42, 57, 2, 2) < .05);
        /* The flap stays clear of the side panels, without eating them away. */
        assert(ink("envelope", weight, 40, 50, 2, 2) > .5);
        assert(ink("envelope.fill", weight, 40, 50, 2, 2) < .05);
        assert(ink("envelope.fill", weight, 0, 0, 100, 100) > ink("envelope", weight, 0, 0, 100, 100));
    }
}

static void check_object_symbols(void) {
    /* The hollow of a regular tooth extends up past the root circle. */
    assert(ink("gearshape", 4, 53.5, 17, 1, 2) < .1);
    /* The bell flares into a level rim above the open clapper. */
    assert(ink("bell", 4, 42, 76, 16, 1) > .9);
    assert(ink("bell", 4, 47, 81, 6, 3) < .1);
    assert(ink("bell.fill", 4, 47, 87, 6, 3) > .9);
    for (int weight = 1; weight <= 9; weight++) {
        /* Eight teeth separated by notches, even when the gear is heavy. */
        for (int i = 0; i < 8; i++) {
            double tooth = i * M_PI / 4, gap = tooth + M_PI / 8;
            assert(ink("gearshape.fill", weight, 49 + 38 * cos(tooth), 49 + 38 * sin(tooth), 2, 2) > .9);
            assert(ink("gearshape.fill", weight, 49 + 38 * cos(gap), 49 + 38 * sin(gap), 2, 2) < .1);
        }
        assert(ink("gearshape.fill", weight, 45, 45, 10, 10) < .01);
        /* The solid clapper stays separate from the bell. */
        assert(ink("bell.fill", weight, 46, 80, 8, 1) < .1);
        /* Both houses keep a chimney above the right slope. The door reverses. */
        assert(ink("house", weight, 78.5, 21, 1.5, 3) > .9);
        assert(ink("house.fill", weight, 78.5, 21, 1.5, 3) > .9);
        assert(ink("house", weight, 45, 65, 10, 10) > .99);
        assert(ink("house.fill", weight, 45, 65, 10, 10) < .01);
        /* A continuous ribbon passes through both the lid and the box. */
        assert(ink("gift", weight, 49.5, 33, 1, 36) > .9);
        assert(ink("gift.fill", weight, 49, 33, 2, 36) < .01);
    }
}

static void check_tool_symbols(void) {
    /* At regular weight the shackle leaves room between its posts. */
    assert(ink("lock", 4, 32, 34, 36, 3) < .05);
    /* The header grows downwards with the frame's stroke. */
    assert(ink("calendar", 4, 30, 31, 40, 1) < .1);
    assert(ink("calendar", 9, 30, 31, 40, 1) > .9);
    for (int weight = 1; weight <= 9; weight++) {
        /* Each scanner retains the finder corners. Its narrowest bars and
           the three square locators have clear gaps even at black weight. */
        assert(ink("barcode.viewfinder", weight, 13, 17, .5, 8) > .9);
        assert(ink("qrcode.viewfinder", weight, 13, 17, .5, 8) > .9);
        assert(ink("barcode.viewfinder", weight, 45.25, 40, .5, 20) > .9);
        assert(ink("barcode.viewfinder", weight, 48, 40, 2, 20) < .05);
        assert(ink("barcode.viewfinder", weight, 52.5, 40, .5, 20) > .9);
        for (int i = 0; i < 3; i++) {
            int x = i == 1 ? 65 : 35, y = i == 2 ? 65 : 35;
            assert(ink("qrcode.viewfinder", weight, x - 8, y - 3, .5, 6) > .9);
            assert(ink("qrcode.viewfinder", weight, x - 2, y - 2, 4, 4) < .05);
        }
        /* Opening the shackle leaves the same plain case, with the free end clear of it. */
        assert(ink("lock", weight, 26, 34, 2, 5) > .8);
        assert(ink("lock.open", weight, 86, 31, 3, 4) > .5);
        assert(ink("lock.open", weight, 76, 45, 10, 6) < .05);
        assert(ink("lock.open", weight, 32, 58, 15, 14) < .01);
        assert(ink("lock.open.fill", weight, 32, 58, 15, 14) > .99);
        /* The handle stays open and the three ribs reverse on a solid bin. */
        assert(ink("trash", weight, 45, 19, 10, 2) < .05);
        for (int i = 0; i < 3; i++) {
            double x = 34 + 14.5 * i;
            assert(ink("trash", weight, x, 50, 2, 16) > .7);
            assert(ink("trash.fill", weight, x, 50, 2, 16) < .3);
        }
        assert(ink("trash.fill", weight, 42, 50, 2, 16) > .95);
        /* Clear space under the header, then short first and last weeks. */
        assert(ink("calendar", weight, 34, 35, 33, 2) < .05);
        assert(ink("calendar", weight, 29, 41, 2, 2) < .05);
        assert(ink("calendar", weight, 69, 41, 2, 2) > .95);
        assert(ink("calendar", weight, 29, 71, 2, 2) > .95);
        assert(ink("calendar", weight, 69, 71, 2, 2) < .05);
    }
}

/* Tall and wide symbols have their own bearings. Draw into a padded surface so a
   missing mark or a stroke outside the nominal image cannot hide behind a clip. */
static void check_tall_and_wide_symbols(void) {
    static const struct { const char *name; double aspect; } samples[] = {
        { "thermometer.medium", .60 }, { "iphone", .83 }, { "figure.walk", .72 }, { "figure.run", .88 }, { "snowflake", .91 },
        { "car.side", 2.10 }, { "capsule", 1.30 },
        { "arrow.up", .91 }, { "arrow.down", .91 }, { "arrow.left", 1.20 }, { "arrow.right", 1.20 },
        { "arrow.forward", 1.20 }, { "arrow.backward", 1.20 }, { "play", .86 }, { "play.fill", .86 },
        { "arrow.up.right", 1.12 }, { "arrow.up.left", 1.12 }, { "arrow.down.right", 1.12 }, { "arrow.down.left", 1.12 },
        { "music.note", .73 }, { "pencil", 1.10 }, { "timer", 1 }, { "lightbulb.fill", .70 },
        { "cart.fill", 1.23 }, { "bag", .97 }, { "doc.text.fill", .88 }, { "cloud.rain.fill", .97 },
        { "creditcard", 1.42 }, { "cup.and.saucer.fill", 1.37 }, { "wind", 1.18 }, { "map.fill", 1.14 }
    };
    for (size_t i = 0; i < sizeof samples / sizeof *samples; i++) {
        double w, h;
        int id = isim_image_symbol(samples[i].name, &w, &h);
        assert(id && fabs(w / h - samples[i].aspect) < .05);
        for (int pt = 12; pt <= 36; pt += 24) for (int weight = 1; weight <= 9; weight += 8) {
            int cols = (int)ceil(3 * w * pt), rows = (int)ceil(3 * h * pt);
            assert(check_ink_inside(id, weight, 3, cols, rows) > 8 * cols * rows);
        }
        isim_image_free(id);
    }
    /* The outlined screen has an open centre, the filled one a solid centre.
       Both variants retain the stand. */
    assert(ink("tv", 4, 45, 40, 10, 10) < .01);
    assert(ink("tv.fill", 4, 45, 40, 10, 10) > .99);
    assert(ink("tv.fill", 4, 48, 88, 4, 2) > .8);
    /* The shaft stays centred and the two arms point to the correct end.
       Forward and backward use the physical directions before UIKit mirrors them. */
    int style = 4 | (2 << 8) | (32 * 32 << 10);
    assert(ink("arrow.up", style, 19, 37, 2, 2) > .95 && ink("arrow.up", style, 19, 61, 2, 2) < .05);
    assert(ink("arrow.down", style, 79, 61, 2, 2) > .95 && ink("arrow.down", style, 79, 37, 2, 2) < .05);
    assert(ink("arrow.up", style, 49, 55, 2, 30) > .95 && ink("arrow.down", style, 49, 15, 2, 30) > .95);
    assert(ink("arrow.forward", style, 59, 19, 2, 2) > .95 && ink("arrow.backward", style, 39, 19, 2, 2) > .95);
    /* The diagonal has wider side bearings. Both arms of its head run parallel to the image edges. */
    assert(ink("arrow.up.right", style, 33, 11, 38, 2) > .95 && ink("arrow.up.right", style, 83, 29, 2, 38) > .95);
    assert(ink("arrow.down.left", style, 29, 87, 38, 2) > .95 && ink("arrow.down.left", style, 15, 33, 2, 38) > .95);
    for (int weight = 1; weight <= 9; weight++) {
        /* The column ends halfway up the tube, with a scale to its right. */
        assert(ink("thermometer.medium", weight, 47, 70, 4, 6) > .95);
        assert(ink("thermometer.medium", weight, 48.5, 49, 1, 9) > .95);
        assert(ink("thermometer.medium", weight, 48, 25, 2, 5) < .05);
        assert(ink("thermometer.medium", weight, 86, 40, 4, 1) > .5);
        assert(ink("thermometer.medium", weight, 86, 45, 4, 1) < .05);
        /* A head above a torso and two feet with space between them. */
        assert(ink("figure.walk", weight, 48, 14, 4, 4) > .95);
        assert(ink("figure.walk", weight, 43, 41, 4, 5) > .95);
        assert(ink("figure.walk", weight, 12, 80, 17, 12) > .08);
        assert(ink("figure.walk", weight, 60, 80, 17, 12) > .08);
        assert(ink("figure.walk", weight, 44, 80, 8, 10) < .05);
        /* The runner leans forward, with one foot lifted behind the leading knee. */
        assert(ink("figure.run", weight, 60, 12, 5, 5) > .95);
        assert(ink("figure.run", weight, 45, 40, 4, 5) > .95);
        assert(ink("figure.run", weight, 76, 36, 14, 12) > .08);
        assert(ink("figure.run", weight, 10, 83, 14, 12) > .08);
        assert(ink("figure.run", weight, 64, 60, 12, 10) > .08);
        assert(ink("figure.run", weight, 50, 76, 12, 9) > .08);
        assert(ink("figure.run", weight, 45, 90, 27, 8) < .05);
        /* Both wheels stay open under the sill, even on a solid car. */
        assert(ink("car.side.fill", weight, 23, 72, 2, 3) < .05);
        assert(ink("car.side.fill", weight, 75, 72, 2, 3) < .05);
        assert(ink("car.side.fill", weight, 44, 54, 12, 6) > .95);
        assert(ink("car.side", weight, 44, 54, 12, 6) < .05);
        assert(ink("capsule", weight, 30, 40, 40, 20) < .05);
        assert(ink("capsule.fill", weight, 30, 40, 40, 20) > .95);
    }
    assert(ink("car.side", 4, 23, 85, 2, 3) > .9);
    assert(ink("car.side", 4, 75, 85, 2, 3) > .9);
    /* Sensor and home indicator at opposite ends of the display. */
    assert(ink("iphone", 4, 46, 19, 8, 1) > .9);
    assert(ink("iphone", 4, 46, 81, 8, 1) > .9);
    assert(ink("iphone", 4, 40, 38, 20, 24) < .35);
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
    for (int weight = 1; weight <= 9; weight++) {
        /* The bolt crosses the centre and is separated from the charged body. */
        assert(ink("battery.100percent.bolt", weight, 44, 49, 2, 2) > .98);
        assert(ink("battery.100percent.bolt", weight, 31, 51, 1, 1) < .05);
        assert(ink("battery.100.bolt", weight, 20, 49, 2, 2) > .98);
    }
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

/* The figures have separate heads, the cylinder has an opening, and the
   flat stacks, projected squares and documents all have hollow outlines. */
static void check_stacked_symbols(void) {
    for (int weight = 1; weight <= 9; weight++) {
        assert(ink("person.2.fill", weight, 64, 25, 4, 4) > .95);
        assert(ink("person.2", weight, 64, 25, 4, 4) < .05);
        assert(ink("person.3.fill", weight, 21, 28, 4, 4) > .95);
        assert(ink("person.3.fill", weight, 75, 28, 4, 4) > .95);
        assert(ink("person.3.fill", weight, 48, 48, 4, 2) < .05);
        assert(ink("doc.on.doc", weight, 32, 62, 8, 12) < .05);
        assert(ink("doc.on.doc.fill", weight, 32, 62, 8, 12) > .95);
        assert(ink("square.stack.3d.up.fill", weight, 44, 30, 12, 12) > .95);
        assert(ink("square.3.layers.3d", weight, 44, 26, 12, 10) < .05);
        assert(ink("cylinder.split.1x2.fill", weight, 43, 22, 14, 6) < .05);
        assert(ink("cylinder.split.1x2.fill", weight, 43, 43, 14, 8) > .95);
        assert(ink("cylinder.split.1x2.fill", weight, 43, 74, 14, 6) > .95);
        assert(ink("square.stack", weight, 45, 45, 10, 20) < .05);
        assert(ink("rectangle.stack.fill", weight, 45, 45, 10, 20) > .95);
    }
    /* The centres of the two lower tiers are separated by clear space. */
    assert(ink("square.stack.3d.up.fill", 5, 49, 71, 2, 2) > .95);
    assert(ink("square.stack.3d.up.fill", 5, 49, 80, 2, 2) < .05);
    assert(ink("square.stack.3d.up.fill", 5, 49, 88, 2, 2) > .95);
    /* The split and the page fold must cut all the way through their fills. */
    assert(ink("cylinder.split.1x2.fill", 5, 47, 62, 6, 2) < .05);
    assert(ink("doc.on.doc.fill", 5, 38, 35, 2, 5) < .05);
}

/* Exercise the natural aspect ratios without clipping to the image. The sides
   of wide groups and the lightly stroked tips must stay inside the image. */
static void check_stack_bounds(void) {
    const double palette[] = {1, 0, 0, 1, 0, 1, 0, 1};
    /* An enclosure has a second ink. A flat stack or cylinder only uses the
       primary colour. For depth groups check the colours the host advertises. */
    const struct { const char *name; int layers; } cases[] = {
        { "person.2.fill", 2 }, { "person.3.fill", 2 }, { "doc.on.doc.fill", 2 },
        { "square.stack.3d.up.fill", 2 }, { "square.3.layers.3d", 2 },
        { "square.stack.fill", 1 }, { "rectangle.stack.fill", 1 }, { "cylinder.split.1x2.fill", 1 },
        { "person.2.circle.fill", 2 }, { "person.3.circle.fill", 2 },
        { "circle.hexagongrid.fill", 1 }, { "circle.grid.3x3.fill", 1 },
        { "wifi", 1 }, { "wifi.slash", 2 }, { "chart.bar.fill", 1 }, { "cellularbars", 1 }
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        double w, h;
        int id = isim_image_symbol(cases[i].name, &w, &h);
        assert(id && w > 0 && h > 0);
        int layers = isim_image_symbol_layers(id);
        assert(layers == cases[i].layers);
        for (int scale = 1; scale <= 3; scale++) {
            double em = 16 * scale;
            int width = (int)round(w * em), height = (int)round(h * em);
            cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width + 8, height + 8);
            screen_cr = cairo_create(s);
            isim_image_draw_symbol_layered(id, 4, 4, width, height, palette, 1, ((int)(em * 32) << 10) | (scale << 8) | (scale == 2 ? 1 : 9));
            cairo_surface_flush(s);
            int x0 = width, y0 = height, x1 = 0, y1 = 0, red = 0, green = 0;
            unsigned char *data = cairo_image_surface_get_data(s);
            for (int y = 0; y < height + 8; y++) {
                uint32_t *row = (uint32_t *)(data + y * cairo_image_surface_get_stride(s));
                for (int x = 0; x < width + 8; x++) if (row[x] >> 24) {
                    red |= (row[x] & 0xff0000) != 0;
                    green |= (row[x] & 0xff00) != 0;
                    if (x < x0) x0 = x;
                    if (x > x1) x1 = x;
                    if (y < y0) y0 = y;
                    if (y > y1) y1 = y;
                }
            }
            assert(red && green == (layers == 2));
            assert(x0 >= 4 && y0 >= 4 && x1 < width + 4 && y1 < height + 4);
            assert(x1 - x0 > width * .6 && y1 - y0 > height * .6);
            cairo_destroy(cr);
            cairo_surface_destroy(s);
        }
        isim_image_free(id);
    }
}

/* The badge is a separate disk with a clear margin, even over a solid body. */
static void check_badges(void) {
    for (int weight = 1; weight <= 9; weight++) {
        /* A hollow head and shoulder, then a plus cut out at bottom right. */
        assert(ink("person.badge.plus", weight, 45, 27, 10, 5) < .05);
        assert(ink("person.badge.plus", weight, 40, 62, 12, 3) < .05);
        assert(ink("person.badge.plus", weight, 61.5, 72, 1, 3) < .05);
        assert(ink("person.badge.plus", weight, 68, 69, 2, 2) > .95);
        assert(ink("person.badge.plus", weight, 80, 70, 5, .5) < .1);
        assert(ink("person.badge.plus", weight, 89, 63, .5, 5) < .1);
        /* The folder has its plus above the pocket's right edge. */
        assert(ink("folder.badge.plus", weight, 40, 50, 10, 10) < .05);
        assert(ink("folder.badge.plus", weight, 86, 59, 2, 1) < .05);
        assert(ink("folder.badge.plus", weight, 86, 51, 2, 2) > .95);
        assert(ink("folder.badge.plus", weight, 81, 34.5, 4, .5) < .1);
        assert(ink("folder.badge.plus", weight, 87.5, 27, .5, 5) < .25);
        /* Header, dates and a clock with hands pointing up and left. */
        assert(ink("calendar.badge.clock", weight, 30, 18, 40, 3) > .95);
        assert(ink("calendar.badge.clock", weight, 29, 36, 2, 2) < .05);
        assert(ink("calendar.badge.clock", weight, 42, 36, 2, 2) > .95);
        assert(ink("calendar.badge.clock", weight, 86, 44, 2, 1) < .05);
        assert(ink("calendar.badge.clock", weight, 87, 60, .5, 6) < .1);
        assert(ink("calendar.badge.clock", weight, 80, 69, 5, .5) < .1);
        assert(ink("calendar.badge.clock", weight, 85, 76, 4, 3) > .95);
        /* The dot stays solid and separate as the bell changes polarity. */
        assert(ink("bell.badge", weight, 46, 46, 8, 8) < .05);
        assert(ink("bell.badge.fill", weight, 46, 46, 8, 8) > .95);
        assert(ink("bell.badge.fill", weight, 53, 25, 1, 2) < .05);
        assert(ink("bell.badge", weight, 66, 22, 8, 8) > .95);
        assert(ink("bell.badge.fill", weight, 66, 22, 8, 8) > .95);
    }
    /* Leave room between the head and shoulders, above the pocket lip,
       and inside the clapper at the heaviest weight and smallest scale. */
    int heavy = 9 | (1 << 8);
    assert(ink("person.badge.plus", heavy, 49, 43, 2, 1) < .05);
    assert(ink("folder.badge.plus", heavy, 48, 35, 10, 1) < .05);
    assert(ink("bell.badge", heavy, 48, 80, 4, 1) < .05);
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
        for (int weight = 1; weight <= 9; weight++) {
            assert(isim_image_symbol_size(id, 16, weight, 1, box));
            assert(fabs(box[2]) < box[1]);
        }
        isim_image_free(id);
    }
    const char *fitted[] = { "cloud", "cloud.fill", "arrow.up", "arrow.forward", "arrow.up.right", "play.fill" };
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
    const char *groups[] = {"person.badge.plus", "folder.badge.plus", "bell.badge.fill", "calendar.badge.clock", "person.2.fill", "wifi.slash", "eye.slash"};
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
    /* A solid enclosure carries a solid mark. The old SDK drew the outline instead. */
    struct symbol_ink solid = layer_ink("heart.circle.fill", NAN, modern, 1);
    struct symbol_ink outline = layer_ink("heart.circle.fill", NAN, legacy, 1);
    assert(solid.primary > outline.primary && solid.secondary < outline.secondary);
    assert(layer_ink("heart.fill", NAN, modern, 1).secondary == 0);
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
        { "speaker.wave.1", 1, 2 }, { "speaker.wave.1.fill", 1, 1 },
        { "speaker.wave.2", 2, 2 }, { "speaker.wave.2.fill", 2, 1 },
        { "speaker.wave.3", 3, 2 }, { "speaker.wave.3.fill", 3, 1 },
        { "mic.and.signal.meter", 4, 0 }, { "mic.and.signal.meter.fill", 4, 0 },
        { "waveform", 6, 0 }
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
    for (int weight = 1; weight <= 9; weight++) {
        assert(ink("mic.and.signal.meter", weight, 61, 28, 4, 12) < .05);
        assert(ink("mic.and.signal.meter.fill", weight, 61, 28, 4, 12) > .95);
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
    /* The diagonal crosses a clear gap in the inner wave. */
    assert(ink("wifi.slash", 5, 51, 49, 1, 2) > .95);
    assert(ink("wifi.slash", 5, 44, 49, 2, 2) < .05);
    assert(ink("wifi.slash", 5, 38, 49, 2, 2) > .9);
    /* The staggered grid has a gap above the middle dot. The square
       grid has a dot there. Their outlined centres must remain open. */
    for (int weight = 1; weight <= 9; weight++) {
        assert(ink("circle.hexagongrid", weight, 49, 49, 2, 2) < .05);
        assert(ink("circle.grid.3x3", weight, 49, 49, 2, 2) < .05);
        assert(ink("circle.hexagongrid.fill", weight, 49, 49, 2, 2) > .95);
        assert(ink("circle.grid.3x3.fill", weight, 49, 49, 2, 2) > .95);
        assert(ink("circle.hexagongrid.fill", weight, 49.5, 21, .75, 2) < .05);
        assert(ink("circle.hexagongrid.fill", weight, 34, 21, 2, 2) > .95);
        assert(ink("circle.grid.3x3.fill", weight, 49, 20, 2, 2) > .95);
        assert(ink("chart.bar", weight, 49, 49, 2, 2) < .05);
        assert(ink("chart.bar.fill", weight, 49, 49, 2, 2) > .95);
        assert(ink("chart.bar.fill", weight, 34.5, 64, 1, 2) < .05);
        assert(ink("cellularbars", weight, 49, 69, 2, 2) < .05);
    }
    /* The old square fallback still handles the longer names. */
    const char *suffix[] = {"circle.grid.3x3.circle", "circle.grid.3x3.circle.fill"};
    for (size_t i = 0; i < sizeof suffix / sizeof *suffix; i++) {
        double w, h;
        int id = isim_image_symbol(suffix[i], &w, &h);
        assert(id && w == h && isim_image_symbol_layers(id) == 1);
        assert(ink(suffix[i], 4, 49, 49, 2, 2) > .95);
        isim_image_free(id);
    }
}

int main(void) {
    check_warning_marks();
    check_audio_symbols();
    check_signal_symbols();
    check_palette_clip();
    check_symbol_layers();
    check_stack_bounds();
    check_stacked_symbols();
    check_boxes();
    check_symbol_metrics();
    check_batteries();
    check_battery_layers();
    check_variants();
    check_symbol_details();
    check_round_marks();
    check_snowflake();
    check_weather_symbols();
    check_commerce_symbols();
    check_transport_and_media();
    check_object_symbols();
    check_tool_symbols();
    check_tall_and_wide_symbols();
    check_symbol_widths();
    check_square_boxes();
    check_symbol_rounding();
    check_fitted_sizes();
    check_fitted_bounds();
    check_mail_symbols();
    check_badges();
    double none[2];
    assert(!isim_image_symbol("calendar.fill", &none[0], &none[1]));    /* calendar itself is checked below */
    const char *names[] = {"gearshape", "magnifyingglass", "heart.fill", "circle", "plus.circle.fill",
                           "ellipsis", "bell.slash", "chevron.right", "square.grid.3x3", "arrow.left", "1.circle",
                           "bolt", "bolt.fill", "flame", "flame.fill", "leaf", "leaf.fill",
                           "tray.fill", "house.fill", "message", "moon.fill", "gearshape.fill", "house",
                           "bell", "bell.fill", "gift", "gift.fill", "trash.fill", "lock.open", "calendar",
                           "clock", "clock.fill", "battery.75percent", "battery.100percent.bolt",
                           "cloud.sun.fill", "cloud.bolt.rain.fill", "cloud.moon.rain", "cloud.sun.rain.fill", "sun.haze", "snowflake",
                           "ticket", "ticket.fill", "barcode.viewfinder", "qrcode.viewfinder",
                           "person.badge.plus", "folder.badge.plus",
                           "calendar.badge.clock", "bell.badge", "bell.badge.fill",
                           "info.circle", "info.circle.fill", "checkmark.circle", "checkmark.circle.fill"};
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
