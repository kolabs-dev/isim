/* Compare the same glyphs with and without bounding the symbol group.
 * Rotation can change Cairo's antialiasing if the clip rotates with the icon. */
#include "host.c"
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
    isim_image_free(id);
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
        /* A legacy OS reserves the original square box, even for a wide glyph. */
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

int main(void) {
    check_boxes();
    check_variants();
    check_symbol_widths();
    check_symbol_rounding();
    double none[2];
    assert(isim_image_symbol("calendar", &none[0], &none[1]) && !isim_image_symbol("calendar.fill", &none[0], &none[1]));    /* as on iOS */
    const char *names[] = {"gearshape", "magnifyingglass", "heart.fill", "circle", "plus.circle.fill",
                           "ellipsis", "bell.slash", "chevron.right", "square.grid.3x3", "arrow.left", "1.circle",
                           "tray.fill", "house.fill", "message", "moon.fill"};
    for (int scale = 1; scale <= 3; scale++) {
        int width = 96 * scale;
        for (int mode = 0; mode < 16; mode++) {
            for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
                double w, h, tint[] = {.91, .36, .73, .92};
                int id = isim_image_symbol(names[i], &w, &h);
                assert(id);
                unsigned char *expected = malloc((size_t)width * width * 4);
                assert(expected);
                for (reference = 0; reference <= 1; reference++) {
                    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, width);
                    screen_cr = cairo_create(s);
                    cairo_scale(cr, scale, scale);
                    cairo_set_source_rgb(cr, .24, .38, .81);
                    cairo_paint(cr);
                    if (mode % 2) {
                        cairo_rectangle(cr, 38, 21, 55, 55);
                        cairo_clip(cr);
                    }
                    cairo_translate(cr, 48.2, 47.7);
                    if (mode < 12 && mode % 3) cairo_rotate(cr, mode * .315);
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
                    size_t bytes = (size_t)width * cairo_image_surface_get_stride(s);
                    assert(bytes == (size_t)width * width * 4);
                    if (!reference) memcpy(expected, cairo_image_surface_get_data(s), bytes);
                    else assert(!memcmp(expected, cairo_image_surface_get_data(s), bytes));
                    cairo_destroy(cr);
                    cairo_surface_destroy(s);
                }
                free(expected);
                isim_image_free(id);
            }
        }
    }
    assert(queries > 0);
    return 0;
}
