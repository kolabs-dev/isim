/* Retained TextKit layouts must paint the same ink at the same position
   as a fresh shape, even across intervening text draws and transforms. */
#include "host.c"
#include <assert.h>
static unsigned trials, errors;
static const double ink[] = {.8, .1, .4, .85};
static void snapshot(unsigned char *image, int scale, PangoLayout *l, int mode, int fresh) {
    int w = 224 * scale, h = 92 * scale;
    memset(image, 0, w * h * 4);
    surf = cairo_image_surface_create_for_data(image, CAIRO_FORMAT_ARGB32, w, h, 4 * w);
    screen_cr = cairo_create(surf);
    cairo_scale(cr, scale, scale);
    cairo_translate(cr, 4.3, 7.6);
    switch (mode % 6) {
    case 1:
        cairo_scale(cr, .88, .981);
        break;
    case 2:
        cairo_rotate(cr, .075);
        break;
    case 3:
        cairo_translate(cr, 202, 0);
        cairo_scale(cr, -1, 1);
        break;
    case 4:
        cairo_translate(cr, -1.75, 3.625);
        break;
    case 5:
        cairo_scale(cr, 1.06, 1.06);
        break;
    }
    if (mode >= 6)
        cairo_push_group(cr);
    if (fresh) {
        pango_cairo_update_context(cr, pango_layout_get_context(l));
        pango_layout_context_changed(l);
    }
    isim_tl_draw(l, 2.25, 3.75, ink);
    if (mode >= 6) {
        cairo_pop_group_to_source(cr);
        cairo_paint(cr);
    }
    assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
    cairo_surface_flush(surf);
    cairo_destroy(screen_cr);
    screen_cr = NULL;
    cairo_surface_destroy(surf);
    surf = NULL;
}
static void check_text(int scale, const char *markup, int align) {
    unsigned char *before = calloc(224 * scale * 92 * scale, 4),
                  *after = calloc(224 * scale * 92 * scale, 4);
    px_scale = scale;
    PangoLayout *a = isim_tl_create(markup, 190, align, 1, 0, 0, NULL, NULL);
    PangoLayout *b = isim_tl_create(markup, 190, align, 1, 0, 0, NULL, NULL);
    if (strchr(markup, '\t')) {
        double pos = 85;
        int code = 1;
        isim_tl_set_tabs(a, 1, &pos, &code);
        isim_tl_set_tabs(b, 1, &pos, &code);
    }
    double w, h;
    for (int i = 0; i < 3; i++) {
        for (int mode = 0; mode < 12; mode++) {
            if (i == 0) {
                measure_context();
                isim_tl_size(a, &w, &h);
                isim_tl_size(b, &w, &h);
            } else if (i == 1) {
                /* A different layout used the shared context at a different scale. */
                double dummy_w, dummy_h;
                px_scale = scale == 3 ? 1 : scale + 1;
                isim_text_measure_markup(markup, 170, 1, align, 0, &dummy_w, &dummy_h);
                px_scale = scale;
            }
            snapshot(after, scale, a, mode, 0);
            double aw, ah, bw, bh, ra[4], rb[4];
            isim_tl_size(a, &aw, &ah);
            isim_tl_index_rect(a, 0, ra);
            snapshot(before, scale, b, mode, 1);
            isim_tl_size(b, &bw, &bh);
            isim_tl_index_rect(b, 0, rb);
            trials++;
            if (aw != bw || ah != bh || memcmp(ra, rb, sizeof ra) ||
                memcmp(before, after, 224 * scale * 92 * scale * 4)) {
                if (errors++ < 5)
                    fprintf(stderr, "Difference scale %d pass %d mode %d align %d %s\n", scale, i, mode,
                            align, markup);
            }
        }
    }
    free(before);
    free(after);
    isim_tl_free(a);
    isim_tl_free(b);
}
/* Drawing a system layout by name or flags must use the current CTM even if
   a different layout was last measured at screen scale. */
static void check_direct_draw(void) {
    px_scale = 1;
    measure_context();
    surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 256, 128);
    screen_cr = cairo_create(surf);
    cairo_scale(cr, 2.5, 1.25);
    isim_text_draw_f("45 min", NULL, 5, 5, 90, 17, 0, OpticalSizing, 0, 1, ink);
    const PangoMatrix *m = pango_context_get_matrix(optical_ctx);
    assert(m && m->xx == 2.5 && m->yy == 1.25);
    cairo_destroy(cr);
    screen_cr = NULL;
    cairo_surface_destroy(surf);
    surf = NULL;
}

static void check_translation(const char *markup) {
    px_scale = 2;
    surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 540, 240);
    screen_cr = cairo_create(surf);
    cairo_scale(cr, px_scale, px_scale);
    PangoLayout *layout = isim_tl_create(markup, 190, 0, 1, 0, 0, NULL, NULL);
    assert(pango_layout_get_context(layout) == optical_ctx);
    isim_tl_draw(layout, 0, 0, ink);
    unsigned serial = pango_context_get_serial(optical_ctx), shape = pango_layout_get_serial(layout);
    cairo_translate(cr, 10.5, 20);
    double box[] = {2, 0, 150, 44};
    isim_text_draw_box("Label", box, 17, 0, OpticalSizing, 0, 1, ink);
    isim_text_draw_f("Label", NULL, 0, 0, 120, 17, 0, OpticalSizing, 0, 1, ink);
    isim_text_draw_markup(markup, 0, 0, 190, 1, 0, 0, ink);
    measure_context();
    isim_tl_draw(layout, 0, 0, ink);
    assert(pango_context_get_serial(optical_ctx) == serial);
    assert(pango_layout_get_serial(layout) == shape);
    cairo_scale(cr, .75, .75);
    isim_tl_draw(layout, 0, 0, ink);
    assert(pango_context_get_serial(optical_ctx) != serial);
    g_object_unref(layout);
    cairo_destroy(screen_cr);
    screen_cr = NULL;
    cairo_surface_destroy(surf);
    surf = NULL;
}

int main(void) {
    FcConfigAppFontAddDir(FcConfigGetCurrent(), (const FcChar8 *)getenv("TEST_FONT_DIR"));
    check_direct_draw();
    const char *samples[] = {
        "<span font_family=\"system-ui\" size=\"18432\">Pacific <span weight=\"600\">08:45</span></span>",
        "<span font_family=\"system-ui\" size=\"17408\">123\tCafé</span>",
        "<span font_family=\"system-ui\" size=\"16384\">A retained, wrapping line with accented letters — "
        "42.</span>",
        "<span font_family=\"system-ui\" size=\"16384\">Café 世界 طَريق 45  ☕</span>",
        "<span font_family=\"system-ui\" size=\"22528\">مساء الخير</span>",
        "<span font_family=\"system-ui\" size=\"19456\">𝄞 2026 e\314\201</span>",
        "<span font_family=\"monospace\" size=\"17408\">88.6 USD</span>",
    };
    check_translation(samples[0]);
    for (int scale = 1; scale <= 3; scale++)
        for (int i = 0; i < sizeof(samples) / sizeof(*samples); i++)
            for (int align = 0; align <= 2; align++)
                check_text(scale, samples[i], align);
    printf("Retained layouts: %u draws, %u differences\n", trials, errors);
    return errors != 0;
}
