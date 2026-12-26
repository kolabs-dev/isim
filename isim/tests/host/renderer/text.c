/* Plain labels, attributed runs, TextKit, RTL, combining characters and line breaks at the exact measured
 * width. */
#include "host.c"
#include <assert.h>
static int bad;
#define check(x)                                                                                           \
    do {                                                                                                   \
        if (!(x)) {                                                                                        \
            fprintf(stderr, "error line %d %s\n", __LINE__, #x);                                           \
            bad++;                                                                                         \
        }                                                                                                  \
    } while (0)
static void examine(double size, int weight, const char *text) {
    char markup[1024];
    snprintf(markup, sizeof markup,
             "<span size=\"17408\" font_family=\"system-ui\" weight=\"400\" foreground=\"#000000\"><span "
             "size=\"%d\" weight=\"%d\" font_family=\"system-ui\">%s</span></span>",
             (int)(size * 1024), weight, text);
    double aw, ah;
    isim_text_measure_markup(markup, 0, 0, 1, 0, &aw, &ah);
    for (int limit = 0; limit < 2; limit++) {
        double w, h;
        isim_text_measure_markup(markup, aw, limit, 1, 0, &w, &h);
        int fail = w != aw || h != ah;
        PangoLayout *l = layout_markup(markup, aw, limit, 1, 0);
        if (pango_layout_is_wrapped(l) || pango_layout_is_ellipsized(l))
            fail = 1;
        g_object_unref(l);
        if (fail)
            fprintf(stderr,
                    "Wrap at natural width %.2fpt wt%d %s limit %d: %.1f x %.1f (expected %.1f x %.1f)\n",
                    size, weight, text, limit, w, h, aw, ah);
        bad += fail;
        double pw, ph;
        double wt = weight == 600 ? .3 : 0;
        isim_text_measure_f(text, NULL, size, wt, 16, 0, 0, &pw, &ph);
        if (pw != aw || ph != ah)
            fprintf(stderr, "Rich size mismatch %.2fpt wt%d %s: %.1f x %.1f vs %.1f x %.1f\n", size, weight,
                    text, pw, ph, aw, ah);
        bad += pw != aw || ph != ah;
        PangoLayout *p = layout_for_family(text, NULL, size, wt, 16, aw, limit, 1);
        if (pango_layout_is_wrapped(p) || pango_layout_is_ellipsized(p)) {
            fprintf(stderr, "Plain wrap at natural width %.2fpt wt%d %s limit %d\n", size, weight, text,
                    limit);
            bad++;
        }
        g_object_unref(p);
    }
}
static const char *family_tag = "font_family=\"system-ui\"";
/* A digit and its variation selector must stay in the same shaping run.
   Compare glyph counts and advances with the same text at explicit zero
   tracking. This does not assume which fallback fonts the host has. */
static void check_joined(const char *text, int size) {
    char auto_markup[384], natural_markup[384];
    snprintf(auto_markup, sizeof auto_markup, "<span %s size=\"%d\">%s</span>", family_tag,
             size * PANGO_SCALE, text);
    snprintf(natural_markup, sizeof natural_markup, "<span %s size=\"%d\" letter_spacing=\"0\">%s</span>",
             family_tag, size * PANGO_SCALE, text);
    PangoLayout *layouts[] = {
        layout_markup(natural_markup, 0, 0, 0, 0),
        layout_for_family(text, NULL, size, 0, OpticalSizing, 0, 0, 0),
        layout_markup(auto_markup, 0, 0, 0, 0),
    };
    int widths[3], glyphs[3] = {0};
    for (int i = 0; i < 3; i++) {
        pango_layout_get_size(layouts[i], &widths[i], NULL);
        PangoLayoutLine *line = pango_layout_get_line_readonly(layouts[i], 0);
        for (GSList *run = line->runs; run; run = run->next)
            glyphs[i] += ((PangoGlyphItem *)run->data)->glyphs->num_glyphs;
        check(widths[i] == widths[0] && glyphs[i] == glyphs[0]);
        g_object_unref(layouts[i]);
    }
}

static void more(void) {
    measure_context();
    check_joined("1️⃣ Step", 17);
    check_joined("7\u20e3", 14);
    check_joined("2\u0301", 19);
    check_joined("هذا طريق", 10);
    check_joined("سال نو", 17);
    for (int size = 11; size <= 17; size += 6) {
        const char *samples[] = {"ســـــلام", "コーヒー", "Пример фразы", "العربية فقط"};
        for (unsigned i = 0; i < G_N_ELEMENTS(samples); i++) {
            PangoLayout *layout = layout_for_family(samples[i], NULL, size, 0, OpticalSizing, 0, 0, 0);
            PangoAttrIterator *it = pango_attr_list_get_iterator(pango_layout_get_attributes(layout));
            do {
                /* iOS spaces Cyrillic and Greek like Latin, and the spaces between words of any script, but no joined letters */
                int lo, hi; pango_attr_iterator_range(it, &lo, &hi);
                if (lo < (int)strlen(samples[i])) check(!pango_attr_iterator_get(it, PANGO_ATTR_LETTER_SPACING) == (i != 2 && samples[i][lo] != ' '));
            } while (pango_attr_iterator_next(it));
            pango_attr_iterator_destroy(it);
            g_object_unref(layout);
        }
    }
    const char *words[] = {"Won",    "east bay", "Montréal 2022", "שלום",      "نسخة عادية",
                           "परीक्षण", "juno 🚀",  "部屋",          "2016: 1/3", NULL};
    for (int k = 0; words[k]; k++) {
        char markup[260];
        snprintf(markup, sizeof markup, "<span %s weight=\"600\" size=\"15360\">%s</span>", family_tag,
                 words[k]);
        double w, h;
        isim_text_measure_markup(markup, 0, 0, 0, 0, &w, &h);
        for (int a = 0; a <= 2; a++) {
            for (int ww = 0; ww <= 42; ww += 42) {
                PangoLayout *l = isim_tl_create(markup, w + ww, a, 0, 0, 0, NULL, NULL);
                int start, len;
                double box[4], baseline;
                check(isim_tl_line_count(l) == 1);
                isim_tl_line(l, 0, &start, &len, box, &baseline);
                check(start == 0 && len == strlen(words[k]));
                check(fabs(box[0] - a * .5 * (w + ww - box[2])) < .05);
                for (const char *p = words[k]; *p; p = g_utf8_next_char(p)) {
                    double r[4];
                    int trail = 0;
                    isim_tl_index_rect(l, p - words[k], r);
                    check(r[0] >= box[0] - .02 && r[0] <= box[0] + box[2] + .02);
                    int ind = isim_tl_index_at(l, r[0] + r[2] * .25, r[1] + r[3] * .5, &trail);
                    check(ind >= 0 && ind <= len && g_utf8_validate(words[k], ind, NULL));
                }
                isim_tl_free(l);
            }
        }
        PangoLayout *shorter = layout_markup(markup, w * .56, 1, 0, 0);
        check(pango_layout_is_ellipsized(shorter));
        g_object_unref(shorter);
    }
    const char *mixed = "<span font_family=\"system-ui\" size=\"16384\">Nº 1<span foreground=\"blue\" "
                        "letter_spacing=\"1024\">AŤ</span><span font_family=\"monospace\" "
                        "size=\"20480\">HH</span><span letter_spacing=\"0\">Z</span></span>";
    PangoLayout *l = layout_markup(mixed, 200, 1, 0, 0);
    check(!strcmp(pango_layout_get_text(l), "Nº 1AŤHHZ"));
    PangoAttrIterator *iter = pango_attr_list_get_iterator(pango_layout_get_attributes(l));
    /* kerning adds to the font's own tracking, and none leaves just that */
    int saw_ink = 0, saw_mono = 0, saw_zero = 0, tracking = (int)lround(system_spacing(16, 0) * PANGO_SCALE);
    do {
        int lo, hi;
        pango_attr_iterator_range(iter, &lo, &hi);
        PangoAttrInt *spacing = (PangoAttrInt *)pango_attr_iterator_get(iter, PANGO_ATTR_LETTER_SPACING);
        PangoAttrString *family = (PangoAttrString *)pango_attr_iterator_get(iter, PANGO_ATTR_FAMILY);
        if (pango_attr_iterator_get(iter, PANGO_ATTR_FOREGROUND)) {
            check(lo == strlen("Nº 1") && hi == strlen("Nº 1AŤ") && spacing && abs(spacing->value - tracking - 1024) <= 1);
            saw_ink++;
        }
        if (family && !strcmp(family->value, "monospace")) {
            check(lo == strlen("Nº 1AŤ") && hi == strlen("Nº 1AŤHH") && !spacing);
            saw_mono++;
        }
        if (lo == strlen("Nº 1AŤHH")) {
            check(hi == strlen("Nº 1AŤHHZ") && spacing && abs(spacing->value - tracking) <= 1);
            saw_zero++;
        }
    } while (pango_attr_iterator_next(iter));
    check(saw_mono == 1 && saw_ink == 1 && saw_zero == 1);
    pango_attr_iterator_destroy(iter);
    g_object_unref(l);
    char rich[500], simple[400];
    const char *names[] = {"monospace", "Adwaita Sans", "Noto Sans", "DejaVu Serif", "Adwaita Mono", NULL};
    for (int i = 0; names[i]; i++) {
        snprintf(simple, sizeof simple,
                 "<span font_family=\"%s\" size=\"17408\" weight=\"400\">Minimum 1225, café</span>",
                 names[i]);
        snprintf(rich, sizeof rich, "<span font_family=\"system-ui\" size=\"17408\">%s</span>", simple);
        PangoLayout *legacy = layout_markup(simple, 0, 0, 0, 0), *named = layout_markup(rich, 0, 0, 0, 0);
        check(pango_layout_get_context(named) == pctx);
        int nw, nh, lw, lh;
        pango_layout_get_size(legacy, &lw, &lh);
        pango_layout_get_size(named, &nw, &nh);
        check(nw == lw && nh == lh);
        g_object_unref(legacy);
        g_object_unref(named);
    }
    PangoLayout *empty = layout_markup(NULL, 200, 0, 0, 0);
    check(!*pango_layout_get_text(empty));
    g_object_unref(empty);
    const char *two = "<span font_family=\"system-ui\" size=\"16384\">line one\nline two</span>";
    double w, h, w2, h2;
    isim_text_measure_markup(two, 200, 0, 0, 0, &w, &h);
    isim_text_measure_markup(two, 200, 0, 0, 3, &w2, &h2);
    check(w == w2 && h2 - h == 3);
    isim_text_measure_f("111111", NULL, 17, 0, 20, 0, 1, &w, &h);
    isim_text_measure_f("888888", NULL, 17, 0, 20, 0, 1, &w2, &h2);
    check(w == w2 && h2 == h);
    const char *tt = "<span font_family=\"system-ui\" size=\"17408\" font_features=\"tnum\">111111</span>";
    isim_text_measure_markup(tt, 0, 0, 0, 0, &w2, &h2);
    check(w == w2 && h2 == h);
    PangoLayout *tab = isim_tl_create("<span font_family=\"system-ui\" size=\"16384\">A\tB</span>", 230, 0,
                                      0, 0, 0, NULL, NULL);
    double stop = 100;
    int alignment = 0;
    isim_tl_set_tabs(tab, 1, &stop, &alignment);
    double rr[4];
    isim_tl_index_rect(tab, 2, rr);
    check(fabs(rr[0] - 100) < 1);
    isim_tl_free(tab);
    /* f and t stay side by side, accented or not, at most 0.005 em further apart in semibold on an iPhone, and twice that in black; other pairs kern. */
    const char *pairs[] = {"ft", "tf", "fť", "ţf", "To", "AV", "f.", ":T"};
    for (int style = OpticalSizing; have_ui_faces && style <= (OpticalSizing | Italic); style += Italic)
        for (int size = 17; size <= 60; size += 43)
            for (int weight = 400; weight <= 700; weight += 300)
                for (unsigned i = 0; i < G_N_ELEMENTS(pairs); i++) {
                    int kerned, loose;
                    PangoLayout *pair = layout_for_family(pairs[i], NULL, size, uifont_weight(weight), style, 0, 0, 0);
                    pango_layout_get_size(pair, &kerned, NULL);
                    PangoAttrList *attrs = pango_attr_list_copy(pango_layout_get_attributes(pair));
                    pango_attr_list_insert(attrs, pango_attr_font_features_new("kern=0"));
                    pango_layout_set_attributes(pair, attrs);
                    pango_attr_list_unref(attrs);
                    pango_layout_get_size(pair, &loose, NULL);
                    g_object_unref(pair);
                    check(i < 4 ? kerned >= loose && kerned - loose <= .011 * size * PANGO_SCALE : kerned < loose);
                }
    /* Tracking on the prefix survives a change of script or a single composed emoji. */
    const char *prefix = "Settings for the application";
    const char *suffixes[] = {" Д", " 日", " 👩‍💻", "\u00ad", "\u200b", " 1️⃣", " العربية"};
    for (int size = 11; size <= 17; size += 6) {
        PangoLayout *line = layout_for_family(prefix, NULL, size, 0, OpticalSizing, 0, 0, 0);
        int w;
        pango_layout_get_size(line, &w, NULL);
        g_object_unref(line);
        for (unsigned i = 0; i < G_N_ELEMENTS(suffixes); i++) {
            char *mixed = g_strconcat(prefix, suffixes[i], NULL);
            line = layout_for_family(mixed, NULL, size, 0, OpticalSizing, 0, 0, 0);
            PangoRectangle strong;
            pango_layout_get_cursor_pos(line, (int)strlen(prefix), &strong, NULL);
            check(abs(strong.x - w) < PANGO_SCALE / 2);
            g_object_unref(line);
            g_free(mixed);
        }
    }
    /* Repeated pairs in a paragraph should not each create another shaping run. */
    GString *paragraph = g_string_new(NULL);
    for (int i = 0; i < 2000; i++) g_string_append(paragraph, "after soft ");
    PangoLayout *long_text = layout_for_family(paragraph->str, NULL, 17, 0, OpticalSizing, 0, 0, 0);
    PangoAttrIterator *attrs = pango_attr_list_get_iterator(pango_layout_get_attributes(long_text));
    int ranges = 1;
    while (pango_attr_iterator_next(attrs)) ranges++;
    check(ranges < 10);
    pango_attr_iterator_destroy(attrs);
    g_object_unref(long_text);
    g_string_free(paragraph, TRUE);
    /* a label's last lines are balanced in each of its paragraphs */
    const char *sentence = "Platform 3 opens ten minutes before the train leaves.", *first = "New.\n";
    char paragraphs[128];
    snprintf(paragraphs, sizeof paragraphs, "%s%s", first, sentence);
    int balanced = 0;
    for (int width = 200; width < 400; width += 5) {
        PangoLayout *alone = layout_for_family(sentence, NULL, 15, 0, 24, width, 0, 1);
        PangoLayout *second = layout_for_family(paragraphs, NULL, 15, 0, 24, width, 0, 1);
        int lines = pango_layout_get_line_count(alone);
        check(pango_layout_get_line_count(second) == lines + 1);
        int start = pango_layout_get_line_readonly(alone, lines - 1)->start_index;
        check(pango_layout_get_line_readonly(second, lines)->start_index == start + (int)strlen(first));
        if (lines == 2) {
            check(strcmp(sentence + start, "leaves."));
            balanced++;
        }
        g_object_unref(alone);
        g_object_unref(second);
    }
    check(balanced > 5);
    /* a last word more than five ems wide may stand alone, a short one takes the word before it along */
    const char *ends[] = {"The kitchen garden stays wonderfully", "The kitchen garden stays open"};
    for (int i = 0; i < 2; i++) {
        int alone = 0, along = 0;
        for (int width = 120; width < 260; width += 2) {
            PangoLayout *label = layout_for_family(ends[i], NULL, 15, 0, 24, width, 0, 1);
            if (pango_layout_get_line_count(label) == 2) {
                int start = pango_layout_get_line_readonly(label, 1)->start_index;
                if (strchr(ends[i] + start, ' ')) along++; else alone++;
            }
            g_object_unref(label);
        }
        check(along && (i ? alone == 0 : alone > 0));
    }
    /* one or two wide letters are not left alone */
    const char *wide = "東京駅三番線発車案内";
    int moved = 0, missing = 0;
    for (int width = 60; width < 180; width += 2) {
        PangoLayout *label = layout_for_family(wide, NULL, 15, 0, 24, width, 0, 1);
        if (width == 60) missing = pango_layout_get_unknown_glyphs_count(label);
        if (pango_layout_get_line_count(label) == 2) {
            int letters = pango_layout_get_line_readonly(label, 1)->length / 3;
            check(letters > 1);
            moved += letters < 4;
        }
        g_object_unref(label);
    }
    if (!missing) check(moved);  /* the widths of missing-glyph boxes vary by host */

    /* Wrapping and ellipsizing thresholds with both negative and positive letter spacing. */
    {
        const char *neg = "From the harbour, follow the path towards the";
        PangoLayout *nat = layout_for_family(neg, NULL, 21, 0, OpticalSizing, 0, 0, 0);
        PangoRectangle r; pango_layout_get_extents(nat, NULL, &r);
        double exact = (double)r.width / PANGO_SCALE + end_spacing(nat);
        check(end_spacing(nat) < -0.1);
        g_object_unref(nat);

        /* Just below exact width (still within |end_spacing|): must wrap and ellipsize. */
        PangoLayout *wrap = layout_for_family(neg, NULL, 21, 0, OpticalSizing, exact - 0.05, 0, 0);
        check(pango_layout_get_line_count(wrap) == 2);
        g_object_unref(wrap);
        PangoLayout *ellip = layout_for_family(neg, NULL, 21, 0, OpticalSizing, exact - 0.05, 1, 0);
        check(pango_layout_is_ellipsized(ellip));
        g_object_unref(ellip);
        /* At exact width: must stay on one line. */
        PangoLayout *fit = layout_for_family(neg, NULL, 21, 0, OpticalSizing, exact + 0.02, 0, 0);
        check(pango_layout_get_line_count(fit) == 1 && !pango_layout_is_ellipsized(fit));
        g_object_unref(fit);

        /* Positive tracking in markup: multi-line paragraph must not prematurely wrap line 0. */
        const char *pos_line = "<span font_family=\"system-ui\" size=\"17408\" letter_spacing=\"2048\">one two three</span>";
        const char *pos_para = "<span font_family=\"system-ui\" size=\"17408\" letter_spacing=\"2048\">one two three four five six seven eight nine</span>";
        PangoLayout *pnat = layout_markup(pos_line, 0, 0, 0, 0);
        pango_layout_get_extents(pnat, NULL, &r);
        double pexact = (double)r.width / PANGO_SCALE + end_spacing(pnat);
        check(end_spacing(pnat) > 1.0);
        g_object_unref(pnat);
        PangoLayout *truncated = layout_markup(pos_line, 49, 1, 0, 0);
        check(pango_layout_is_ellipsized(truncated));
        pango_layout_get_extents(truncated, NULL, &r);
        check(optical_width(truncated, (double)r.width / PANGO_SCALE, 49, NULL, 0) <= 49);
        g_object_unref(truncated);
        /* Measuring a truncated label must leave room for its first line when it is laid out again. */
        for (int k = 400; k <= 600; k++) {
            double offered = k / 4.;
            PangoLayout *two = layout_markup(pos_para, offered, 2, 0, 0);
            if (pango_layout_is_ellipsized(two) && pango_layout_get_line_count(two) == 2) {
                pango_layout_get_extents(two, NULL, &r);
                double measured = optical_width(two, (double)r.width / PANGO_SCALE, offered, NULL, 0);
                PangoLayout *again = layout_markup(pos_para, measured, 2, 0, 0);
                check(measured <= offered);
                check(pango_layout_get_line_readonly(again, 0)->length == pango_layout_get_line_readonly(two, 0)->length);
                g_object_unref(again);
            }
            g_object_unref(two);
        }
        PangoLayout *mixed = layout_markup("a\n<span font_family=\"system-ui\" size=\"17408\" letter_spacing=\"2048\">one two three</span>\nb", 0, 0, 0, 0);
        pango_layout_get_extents(mixed, NULL, &r);
        check(optical_width(mixed, (double)r.width / PANGO_SCALE, 0, NULL, 0) == pixels_up(pexact));
        g_object_unref(mixed);
        PangoLayout *pfit = layout_markup(pos_para, pexact + 0.1, 0, 0, 0);
        check(pango_layout_get_line_readonly(pfit, 0)->length >= (int)strlen("one two three"));
        g_object_unref(pfit);
        PangoLayout *pwrap = layout_markup(pos_line, pexact - 0.1, 0, 0, 0);
        check(pango_layout_get_line_count(pwrap) == 2);
        g_object_unref(pwrap);
    }

    /* The break space hangs on the left of an RTL line. Wrapping two identical words
       takes the width of one and does not change when measured at that width. */
    {
        static const char *words[] = { "مرحبا", "שלום" };
        for (unsigned i = 0; i < G_N_ELEMENTS(words); i++) {
            double w, h, wrapped, high, again, height;
            char pair[64];
            snprintf(pair, sizeof pair, "%s %s", words[i], words[i]);
            isim_text_measure_f(words[i], NULL, 17, 0, OpticalSizing, 0, 0, &w, &h);
            isim_text_measure_f(pair, NULL, 17, 0, OpticalSizing, w * 1.5, 0, &wrapped, &high);
            check(wrapped == w && high > h);
            isim_text_measure_f(pair, NULL, 17, 0, OpticalSizing, wrapped, 0, &again, &height);
            check(again == wrapped && height == high);
        }
    }

    /* Left-to-right soft-wrapped lines include trailing break space in measured width (clamped to maxw),
       while hard newlines do not, and re-measuring at the returned width is idempotent. */
    {
        const char *phrase = "Walk past the old lighthouse and turn left just after the bridge.";
        const char *line0 = "Walk past the old lighthouse and turn left";
        const char *line0_sp = "Walk past the old lighthouse and turn left ";
        double w_nosp, h1, w_sp, h2, w_open, h_open, w_tight, h_tight, w_re, h_re;
        isim_text_measure_f(line0, NULL, 17, 0, OpticalSizing, 0, 0, &w_nosp, &h1);
        isim_text_measure_f(line0_sp, NULL, 17, 0, OpticalSizing, 0, 0, &w_sp, &h2);
        check(w_sp > w_nosp + 3.0);

        /* Room for the trailing space (not enough for "just"): width matches line0 + space. */
        isim_text_measure_f(phrase, NULL, 17, 0, OpticalSizing, w_sp + 10, 0, &w_open, &h_open);
        check(w_open == w_sp && h_open > h1);
        /* Re-measuring at the returned width keeps the same size. */
        isim_text_measure_f(phrase, NULL, 17, 0, OpticalSizing, w_open, 0, &w_re, &h_re);
        check(w_re == w_open && h_re == h_open);

        /* Tighter than line0 + space, wider than line0: does not wrap "left", clamps width to maxw. */
        double tight = floor((w_nosp + 1.5) * px_scale) / px_scale;
        isim_text_measure_f(phrase, NULL, 17, 0, OpticalSizing, tight, 0, &w_tight, &h_tight);
        check(w_tight == pixels_up(tight) && h_tight == h_open);

        /* Markup parity on wrapped trailing space. */
        char mk[256];
        snprintf(mk, sizeof mk, "<span font_family=\"system-ui\" size=\"17408\">%s</span>", phrase);
        double mw, mh;
        isim_text_measure_markup(mk, w_sp + 10, 0, 0, 0, &mw, &mh);
        check(mw == w_open && mh == h_open);

        /* Hard newline without soft wrap adds no trailing space. */
        double wh, hh, wa, ha;
        isim_text_measure_f("First line\nSecond longer line", NULL, 17, 0, OpticalSizing, 400, 0, &wh, &hh);
        isim_text_measure_f("Second longer line", NULL, 17, 0, OpticalSizing, 0, 0, &wa, &ha);
        check(wh == wa);
    }
}

/* A face's kerning is written from the bundled font's tables. Whatever those say, nothing past the room for it is written,
   nothing outside of them is read, and it ends soon. */
static void check_kerning_tables(void) {
    if (!have_ui_faces) return;
    enum { Guard = 64 };
    const double part[6] = { .5, .2, .1, .1, .05, .05 };
    unsigned char *own = ui.font, *out = malloc(ui.room + Guard), *whole = malloc(ui.room);
    size_t gpos = ui.gpos, length = ui.gpos_length;
    memset(whole, 0, ui.room);
    check(ui_kern(whole, ui.room, part, UIText, 1.2));
    unsigned random = 1;
    /* Bound the work, not time spent waiting for other test workers. */
    clock_t start = clock();
    for (int k = 0; k < 600; k++) {
        /* a copy of its own, so that a sanitizer sees any step past its end */
        size_t keep = k < 100 ? (size_t)k * 3 : k < 200 ? length * (size_t)(k - 100) / 100 : length, room = k < 400 ? ui.room : ui.room * (size_t)(k - 400) / 200;
        unsigned char *copy = malloc(keep + 1);
        memcpy(copy, own + gpos, keep);
        for (int i = 0; k >= 200 && k < 400 && i < 1 + k % 5; i++) {
            random = random * 1103515245 + 12345;
            /* mostly in the lists at the start, which everything else hangs on */
            copy[(random >> 8) % (i & 1 ? keep : MIN(keep, 4000))] = (unsigned char)(random >> 3);
        }
        ui.font = copy; ui.gpos = 0; ui.gpos_length = (unsigned)keep;
        memset(out, 0, room); memset(out + room, 0x5a, Guard);
        int written = ui_kern(out, room, part, UIText, 1.2);
        for (int i = 0; i < Guard; i++) check(out[room + (size_t)i] == 0x5a);
        if (k < 10 || (k >= 400 && k < 410)) check(!written);
        free(copy);
    }
    check((double)(clock() - start) / CLOCKS_PER_SEC < 20);
    ui.font = own; ui.gpos = gpos; ui.gpos_length = (unsigned)length;
    free(out); free(whole);
    /* pairs kern, digits do not, and tabular digits are all as wide */
    double both, a, v, h;
    isim_text_measure_f("AV", NULL, 100, 0, OpticalSizing, 0, 0, &both, &h);
    isim_text_measure_f("A", NULL, 100, 0, OpticalSizing, 0, 0, &a, &h);
    isim_text_measure_f("V", NULL, 100, 0, OpticalSizing, 0, 0, &v, &h);
    check(both < a + v - 3);
    isim_text_measure_f("1111", NULL, 17, 0, OpticalSizing | TabularDigits, 0, 0, &a, &h);
    isim_text_measure_f("8080", NULL, 17, 0, OpticalSizing | TabularDigits, 0, 0, &v, &h);
    check(a == v);
}

/* the first glyph of a character of a system text, and how many glyphs the text has */
static unsigned shaped_at(PangoLayout *l, int index, int *count) {
    unsigned found = 0;
    int n = 0;
    for (GSList *r = pango_layout_get_line_readonly(l, 0)->runs; r; r = r->next) {
        PangoGlyphItem *run = r->data;
        for (int i = 0; i < run->glyphs->num_glyphs; i++, n++)
            if (run->item->offset + run->glyphs->log_clusters[i] == index) found = run->glyphs->glyphs[i].glyph;
    }
    if (count) *count = n;
    return found;
}
static unsigned shaped(const char *text, int style, double weight, int index, int *count) {
    PangoLayout *l = layout_for_family(text, NULL, 17, weight, style, 0, 0, 0);
    unsigned glyph = shaped_at(l, index, count);
    g_object_unref(l);
    return glyph;
}
/* a character's ink in ems, up from the baseline: left, bottom, right, top */
static void ink_box(const char *text, int style, double weight, double box[4]) {
    PangoLayout *l = layout_for_family(text, NULL, 100, weight, style, 0, 0, 0);
    PangoRectangle ink;
    pango_layout_get_extents(l, &ink, NULL);
    double base = pango_layout_get_baseline(l), em = 100. * PANGO_SCALE;
    box[0] = ink.x / em; box[2] = (ink.x + ink.width) / em; box[1] = (base - ink.y - ink.height) / em; box[3] = (base - ink.y) / em;
    g_object_unref(l);
}
/* How many strokes a row through a monospaced character crosses, that high above the baseline in ems, and where the first
   begins and the last ends. */
static int mono_ink(const char *text, double weight, double up, double *left, double *right) {
    enum { Side = 200 };
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_A8, Side, Side);
    cairo_t *c = cairo_create(s);
    PangoLayout *l = layout_for_family(text, NULL, 100, weight, OpticalSizing | Monospaced, 0, 0, 0);
    cairo_move_to(c, 50, 150 - (double)pango_layout_get_baseline(l) / PANGO_SCALE);
    pango_cairo_show_layout(c, l);
    g_object_unref(l); cairo_destroy(c); cairo_surface_flush(s);
    const unsigned char *row = cairo_image_surface_get_data(s) + (150 - (int)lround(100 * up)) * cairo_image_surface_get_stride(s);
    int strokes = 0, first = -1, last = 0;
    for (int x = 1; x < Side; x++) {
        if (row[x] >= 128 && row[x - 1] < 128) { strokes++; if (first < 0) first = x; }
        if (row[x] >= 128) last = x + 1;
    }
    cairo_surface_destroy(s);
    if (left) *left = first / 100.;
    if (right) *right = last / 100.;
    return strokes;
}
/* The forms iOS uses: text stays as typed next to capitals and digits, except for a raised colon; the middle dot is low
   and the bullet a larger one; the italic is slanted upright text; the "l" is a plain bar; and the monospaced font has a
   slashed zero, a 1 with a foot, an open 4 and round dots. */
static void check_forms(void) {
    if (!have_ui_faces) return;
    measure_context();
    for (int tabular = 0; tabular <= TabularDigits; tabular += TabularDigits) {
        int style = OpticalSizing | tabular, n;
        unsigned hyphen = shaped("a-b", style, 0, 1, &n);
        check(n == 3 && shaped("A-B", style, 0, 1, NULL) == hyphen && shaped("8-9", style, 0, 1, NULL) == hyphen);
        check(shaped("a->b", style, 0, 1, &n) == hyphen && n == 4);
        check(shaped("(A)", style, 0, 0, NULL) == shaped("(a)", style, 0, 0, NULL));
        unsigned colon = shaped("a:b", style, 0, 1, NULL), raised = shaped("1:2", style, 0, 1, NULL);
        check(shaped("שלום 1:2", style, 0, (int)strlen("שלום 1"), NULL) == raised);
        check(shaped(":T", style, 0, 0, NULL) == colon && shaped("a:4", style, 0, 1, NULL) == colon);
        check(colon && raised && colon != raised && shaped("A:", style, 0, 1, NULL) == raised && shaped("a: b", style, 0, 1, NULL) == colon);
    }
    /* A colour change before a colon does not make it the start of the text. */
    PangoLayout *time = layout_markup("<span font_family=\"system-ui\" size=\"17408\">1<span foreground=\"red\">:2</span></span>", 0, 0, 0, 0);
    check(shaped_at(time, 1, NULL) == shaped("1:2", OpticalSizing, 0, 1, NULL));
    g_object_unref(time);
    GString *times = g_string_new(NULL);
    for (int i = 0; i < 400; i++) g_string_append(times, "at 10:30 A-B->C ");
    int last = (int)times->len;
    check(shaped(times->str, OpticalSizing, 0, last - 4, NULL) == shaped("a-b", OpticalSizing, 0, 1, NULL));
    check(shaped(times->str, OpticalSizing, 0, last - 3, NULL) == shaped("A>B", OpticalSizing, 0, 1, NULL));
    g_string_free(times, TRUE);
    double dot[4], bullet[4], upright[4], italic[4];
    /* Apart from the replacement 1, tabular figures keep the ordinary figures' optical centres within half
       a point at 100 pt, even where the display design makes their cells narrower. */
    for (char digit[] = "0"; *digit <= '9'; (*digit)++) {
        if (*digit == '1') continue;
        double fixed[4];
        ink_box(digit, OpticalSizing, 0, upright);
        ink_box(digit, OpticalSizing | TabularDigits, 0, fixed);
        int row = ui_metrics_row((gunichar)*digit);
        double extra = (ui_tabular[1] - ui_advances[row - 1].text[1]) / 2048.;
        check(fabs((fixed[0] + fixed[2] - upright[0] - upright[2] - extra) / 2) < .005);
    }
    for (int weight = -8; weight <= 6; weight += 2) {
        ink_box("·", OpticalSizing, weight / 10., dot);
        ink_box("•", OpticalSizing, weight / 10., bullet);
        check(fabs((dot[1] + dot[3]) / 2 - .28) < .01 && fabs((bullet[1] + bullet[3]) / 2 - .28) < .01);
        check(fabs((bullet[2] - bullet[0]) / (dot[2] - dot[0]) - 1.64) < .05 && bullet[0] > 0);
    }
    check(shaped("a", OpticalSizing | Italic, 0, 0, NULL) == shaped("a", OpticalSizing, 0, 0, NULL));
    ink_box("l", OpticalSizing, 0, upright);
    ink_box("l", OpticalSizing | Italic, 0, italic);
    /* no tail, which the bundled face has: about as wide as its stem, like a capital I */
    ink_box("I", OpticalSizing, 0, dot);
    check(upright[2] - upright[0] < 1.15 * (dot[2] - dot[0]));
    double accented[4];
    ink_box("ļ", OpticalSizing, 0, accented);
    check(shaped("ļ", OpticalSizing, 0, 0, NULL) && accented[2] - accented[0] < .25);
    double lean = (italic[2] - italic[0]) - (upright[2] - upright[0]);
    check(fabs(lean - UISlant * (upright[3] - upright[1])) < .02 && italic[0] < upright[0]);
    if (!have_mono_faces) return;
    double wide, narrow, zero, h;
    isim_text_measure_f("WWWW", NULL, 17, 0, OpticalSizing | Monospaced, 0, 0, &wide, &h);
    isim_text_measure_f("iiii", NULL, 17, 0, OpticalSizing | Monospaced, 0, 0, &narrow, &h);
    isim_text_measure_f("0000", NULL, 17, 0, OpticalSizing | Monospaced, 0, 0, &zero, &h);
    check(wide == narrow && zero == narrow && fabs(wide - 4 * .6182 * 17) < 1);
    PangoLayout *l = layout_for_family("0", "Adwaita Mono", 17, 0, 0, 0, 0, 0);
    PangoGlyphItem *run = pango_layout_get_line_readonly(l, 0)->runs->data;
    check(shaped("1", OpticalSizing | Monospaced, 0, 0, NULL) && shaped("8", OpticalSizing | Monospaced, 0, 0, NULL));
    for (int heavy = 0; heavy < 2; heavy++) {
        double box[4], tall[4], left, right;
        const int style = OpticalSizing | Monospaced;
        const double weight = heavy ? .4 : 0;
        ink_box("0", style, weight, tall);
        check(mono_ink("0", weight, .35, NULL, NULL) == 3 && fabs(tall[3] - tall[1] - .735) < .03);
        check(mono_ink("1", weight, .04, &left, &right) == 1 && right - left > .4 && mono_ink("1", weight, .4, &left, &right) == 1 && right - left < .16);
        check(mono_ink("4", weight, .5, NULL, NULL) == 1 && mono_ink("4", weight, .35, NULL, NULL) == 2 && mono_ink("4", weight, .1, NULL, NULL) == 1);
        check(mono_ink("6", weight, .55, NULL, NULL) == 1 && mono_ink("6", weight, .2, NULL, NULL) == 2);
        check(mono_ink("9", weight, .15, NULL, NULL) == 1 && mono_ink("9", weight, .5, NULL, NULL) == 2);
        ink_box(".", style, weight, box);
        check(fabs((box[2] - box[0]) / (box[3] - box[1]) - 1) < .06 && box[2] - box[0] > .15);
        ink_box(",", style, weight, box);
        check(box[1] < -.13 && box[3] > .1);
    }
    g_object_unref(l);
}
/* the letters' new outlines, all of them from the damaged ones; tables that no longer fit give none */
static void reshape_damaged(unsigned char *font, size_t size) {
    unsigned length;
    const unsigned char *maxp = sfnt_table(font, size, "maxp", &length);
    unsigned glyphs = maxp && length >= 6 ? get16(maxp + 4) : 0, shapes[UIShapes];
    short *row = calloc(glyphs + 1, sizeof *row); unsigned short *plain = calloc(glyphs + 1, sizeof *plain);
    GByteArray *glyf = g_byte_array_new(), *loca = g_byte_array_new();
    if (glyphs && ui_glyph_rows(font, size, glyphs, row, plain, shapes) && ui_reshape(font, size, glyphs, row, glyf, loca)) {
        check(loca->len == 4 * (glyphs + 1));
        for (unsigned g = 0; g < glyphs; g++) check(get32(loca->data + 4 * g) <= get32(loca->data + 4 * g + 4));
        check(get32(loca->data + 4 * glyphs) <= glyf->len);
    }
    g_byte_array_free(glyf, TRUE); g_byte_array_free(loca, TRUE);
    free(row); free(plain);
}
/* Damaged outlines and variations: whatever the tables say, nothing outside of them is read or written. */
static void check_damaged_shapes(void) {
    gchar *path = g_build_filename(getenv("TEST_FONT_DIR"), "AdwaitaSans-Regular.ttf", NULL), *data;
    gsize size;
    if (!g_file_get_contents(path, &data, &size, NULL)) { g_free(path); return; }
    g_free(path);
    FT_Library lib; FT_Face face;
    unsigned ids[UIShapes] = { 0 };
    check(!FT_Init_FreeType(&lib) && !FT_New_Memory_Face(lib, (FT_Byte *)data, (FT_Long)size, 0, &face));
    ids[UIOne] = FT_Get_Char_Index(face, '1'); ids[UIDot] = FT_Get_Char_Index(face, 0xb7); ids[UIBullet] = FT_Get_Char_Index(face, 0x2022);
    ids[UITabularOne] = FT_Get_Name_Index(face, "one.tf"); ids[UITabularZero] = FT_Get_Name_Index(face, "zero.tf");
    FT_Done_Face(face); FT_Done_FreeType(lib);
    static const char *const tags[] = { "glyf", "loca", "gvar", "head" };
    for (unsigned t = 0; t < G_N_ELEMENTS(tags); t++) {
        unsigned length, at;
        for (at = 12; memcmp(data + at, tags[t], 4); at += 16);
        sfnt_table((unsigned char *)data, size, tags[t], &length);
        for (unsigned step = 0; step <= 40; step++) {
            unsigned keep = step < 24 ? step * 4 : (unsigned)((guint64)length * (step - 24) / 17), start = get32((unsigned char *)data + at + 8);
            unsigned char *cut = g_memdup2(data, size);
            put32(cut + at + 12, keep);
            ui_change_shapes(cut, size, 2048, ids);
            reshape_damaged(cut, size);
            if (!keep) check(!memcmp(cut + start, data + start, 64));
            g_free(cut);
        }
    }
    /* offsets past the end, or out of order */
    unsigned length;
    size_t loca = (size_t)(sfnt_table((unsigned char *)data, size, "loca", &length) - (unsigned char *)data);
    for (int i = 0; i < UIShapes; i++)
        for (int next = 0; next < 2; next++) {
            unsigned char *wrong = g_memdup2(data, size);
            put32(wrong + loca + 4 * (ids[i] + (unsigned)next), next ? 0 : 0xfffffff0u);
            UIGlyph glyph;
            check(!ui_glyph(wrong, size, ids[i], &glyph));
            ui_change_shapes(wrong, size, 2048, ids);
            reshape_damaged(wrong, size);
            g_free(wrong);
        }
    g_free(data);
}
/* A damaged monospaced file is redrawn within its tables or not at all. */
static void check_damaged_mono(void) {
    gchar *path = g_build_filename(getenv("TEST_FONT_DIR"), "AdwaitaMono-Regular.ttf", NULL), *data, *copy = g_build_filename(g_get_tmp_dir(), "isim-mono-damaged.ttf", NULL);
    gsize size;
    char file[64];
    if (g_file_get_contents(path, &data, &size, NULL)) {
        check(mono_redraw(path, file, sizeof file));
        static const char *const tags[] = { "glyf", "loca", "hmtx", "head", "hhea" };
        for (unsigned t = 0; t < G_N_ELEMENTS(tags); t++) {
            unsigned length, at;
            for (at = 12; memcmp(data + at, tags[t], 4); at += 16);
            sfnt_table((unsigned char *)data, size, tags[t], &length);
            for (unsigned step = 0; step < 6; step++) {
                unsigned char *cut = g_memdup2(data, size);
                put32(cut + at + 12, (unsigned)((guint64)length * step / 8));
                check(g_file_set_contents(copy, (const char *)cut, (gssize)size, NULL));
                check(!mono_redraw(copy, file, sizeof file));
                g_free(cut);
            }
        }
        unlink(copy);
        g_free(data);
    }
    g_free(path); g_free(copy);
}

/* A text style's leading, in 1/64 pt above the style bits, adds to the distance between lines or, below zero, takes from
   it: the 53 pt body text's lines are 62 pt apart, less than its line height. */
static void check_style_leading(void) {
    const struct { double size; int leading; double pitch; } styles[] = {
        { 53, -80, 62 }, { 47, -6, 56 }, { 47, -326, 51 }, { 17, -18, 20 }, { 17, 110, 22 } };
    const double white[4] = { 1, 1, 1, 1 };
    double w, h, one;
    measure_context();
    for (unsigned i = 0; i < G_N_ELEMENTS(styles); i++) {
        double size = styles[i].size, pitch = styles[i].pitch;
        int style = OpticalSizing | styles[i].leading * 512;
        isim_text_measure_f("I", NULL, size, 0, style, 0, 0, &w, &one);
        isim_text_measure_f("I\nI\nI\nI", NULL, size, 0, style, 200, 0, &w, &h);
        check(fabs(one - pixels_up(2444 / 2048. * size)) < .001);      /* none above the first or below the last line */
        check(fabs(h - pixels_up(2444 / 2048. * size + 3 * pitch)) < .001);
        isim_text_measure_f("I I", NULL, size, 0, style | Italic, size * .5, 0, &w, &h);              /* wrapped */
        check(fabs(h - pixels_up(2444 / 2048. * size + pitch)) < .001);
        isim_text_measure_f("I\nI\nI\nI", NULL, size, 0, style, 200, 0, &w, &h);
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (int)(100 * px_scale), (int)ceil(h * px_scale));
        cairo_t *was = thread_cr, *c = cairo_create(s);
        cairo_scale(c, px_scale, px_scale);
        thread_cr = c;
        isim_text_draw_box("I\nI\nI\nI", (const double[4]){ 0, 0, 100, h }, size, 0, style, 0, 0, white);
        thread_cr = was;
        cairo_surface_flush(s);
        int tops[8], n = 0, inked = 0;
        for (int y = 0; y < cairo_image_surface_get_height(s); y++) {
            const uint32_t *row = (const uint32_t *)(void *)(cairo_image_surface_get_data(s) + y * cairo_image_surface_get_stride(s));
            int ink = 0;
            for (int x = 0; x < cairo_image_surface_get_width(s); x++) ink |= row[x] >> 24 > 100;
            if (ink && !inked && n < 8) tops[n++] = y;
            inked = ink;
        }
        check(n == 4);
        for (int k = 1; k < n; k++) check(tops[k] - tops[0] == (int)lround(k * pitch * px_scale));
        cairo_destroy(c);
        cairo_surface_destroy(s);
    }
}
/* Letters are moved to pixels for a drawing only: a layout that is kept looks the same every time, at every start. Text
 * with attributes of its own and plain text have the same letters in the same places. */
static void check_drawn_again(void) {
    const char *words[] = { "Save", "Rating wins", "0:59 to 11:41" };
    const double black[4] = { 0, 0, 0, 1 };
    enum { WIDE = 140, HIGH = 30 };
    int wide = (int)(WIDE * px_scale), high = (int)(HIGH * px_scale);
    measure_context();
    uint32_t *plain = calloc((size_t)wide * high, 4);
    for (unsigned i = 0; i < G_N_ELEMENTS(words) * 2; i++) {
        uint32_t *drawn[4];
        char markup[200];
        snprintf(markup, sizeof markup, "<span size=\"17408\" font_family=\"system-ui\" foreground=\"#000000\">%s</span>", words[i / 2]);
        for (int k = 0; k < 4; k++) {                     /* the third starts elsewhere, the others in the same place */
            cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, wide, high);
            cairo_t *was = thread_cr, *c = cairo_create(s);
            cairo_set_source_rgb(c, 1, 1, 1);
            cairo_paint(c);
            cairo_scale(c, px_scale, px_scale);
            thread_cr = c;
            double x = k == 2 ? 3.21 : 2.4;
            if (i % 2) isim_text_draw_markup(markup, x, 2, 120, 1, OpticalSizing, 0, black);
            else isim_text_draw_box(words[i / 2], (const double[4]){ x, 2, 120, pixels_up(2444 / 2048. * 17) }, 17, 0, OpticalSizing, 0, 1, black);
            thread_cr = was;
            cairo_surface_flush(s);
            drawn[k] = malloc((size_t)wide * high * 4);
            for (int y = 0; y < high; y++)
                memcpy(drawn[k] + (size_t)y * wide, cairo_image_surface_get_data(s) + (size_t)y * cairo_image_surface_get_stride(s), (size_t)wide * 4);
            cairo_destroy(c);
            cairo_surface_destroy(s);
        }
        int ink = 0;
        for (int k = 0; k < wide * high; k++) ink += (drawn[0][k] & 255) < 100;
        check(ink > 20);
        check(!memcmp(drawn[0], drawn[1], (size_t)wide * high * 4));
        check(!memcmp(drawn[0], drawn[3], (size_t)wide * high * 4));
        if (i % 2) check(!memcmp(plain, drawn[0], (size_t)wide * high * 4));
        else memcpy(plain, drawn[0], (size_t)wide * high * 4);
        for (int k = 0; k < 4; k++) free(drawn[k]);
    }
    free(plain);
}
/* Upright letters start on whole pixels from 12 pt on; smaller ones on half pixels, and whole ones at the start of the line,
   as on an iPhone. */
static void check_small_letters(void) {
    static const double sizes[] = { 10, 11, 12, 13 };
    measure_context();
    for (unsigned i = 0; have_ui_faces && i < G_N_ELEMENTS(sizes); i++) {
        PangoLayout *l = layout_for_family("West Pier", NULL, sizes[i], 0, OpticalSizing, 0, 1, 0);
        PangoLayoutLine *line = pango_layout_get_line(l, 0);
        struct ui_pens pens;
        int whole = 0, all = 0;
        double unit = PANGO_SCALE / px_scale, pen = 2.4 * PANGO_SCALE;
        snap_glyphs(line, 2.4, 0, style_pens(&pens, sizes[i], 400, OpticalSizing) ? &pens : NULL);
        for (GSList *r = line->runs; r; r = r->next) {
            const PangoGlyphString *s = ((PangoGlyphItem *)r->data)->glyphs;
            for (int k = 0; k < s->num_glyphs; pen += s->glyphs[k++].geometry.width, all++) {
                double at = (pen + s->glyphs[k].geometry.x_offset) / unit;
                int on = fabs(at - round(at)) < .06;
                if (!all) check(on);
                check(on || fabs(at * 2 - round(at * 2)) < .12);
                whole += on;
            }
        }
        check(all == 9 && (sizes[i] < 12 ? whole < all : whole == all));
        snap_undo(line);
        g_object_unref(l);
    }
}
/* An explicit zero alpha must not become opaque. Exercise alpha with and
   without a separate foreground colour, and keep vector output as glyphs. */
static void check_outline_alpha(void) {
    cairo_t *was = thread_cr;
    PangoLayout *layout = layout_for_family("Label", NULL, 10, 0, OpticalSizing, 0, 1, 0);
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 256, 64);
    thread_cr = cairo_create(surface);
    cairo_scale(cr, px_scale, px_scale);
    for (int with_colour = 0; with_colour < 2; with_colour++) {
        for (int opaque = 0; opaque < 2; opaque++) {
            PangoAttrList *attrs = pango_attr_list_new();
            if (with_colour) pango_attr_list_insert(attrs, pango_attr_foreground_new(0, 0, 0));
            pango_attr_list_insert(attrs, pango_attr_foreground_alpha_new(opaque ? 65535 : 0));
            pango_layout_set_attributes(layout, attrs);
            pango_attr_list_unref(attrs);
            cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
            cairo_paint(cr);
            cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
            show_line(pango_layout_get_line_readonly(layout, 0), 3, 14);
            cairo_surface_flush(surface);
            unsigned char *data = cairo_image_surface_get_data(surface);
            int ink = 0;
            for (int i = 0; i < 64 * cairo_image_surface_get_stride(surface); i++) ink |= data[i];
            check(!!ink == opaque);
        }
    }
    cairo_destroy(thread_cr);
    cairo_surface_destroy(surface);
    surface = cairo_recording_surface_create(CAIRO_CONTENT_COLOR_ALPHA, NULL);
    thread_cr = cairo_create(surface);
    double x = 1.25, y = 1.25;
    struct text_bitmap bitmap;
    text_bitmap_begin(&bitmap, &x, &y, 50, 20, 1, 10);
    check(!bitmap.surface);
    text_bitmap_end(&bitmap);
    show_line(pango_layout_get_line_readonly(layout, 0), x, y);
    double drawn[4];
    cairo_recording_surface_ink_extents(surface, drawn, drawn + 1, drawn + 2, drawn + 3);
    check(drawn[2] > 10 && drawn[3] > 4);
    cairo_destroy(thread_cr);
    cairo_surface_destroy(surface);
    thread_cr = was;
    g_object_unref(layout);
}

/* Widths that an iPhone (iOS 27.3) gives, to whole pixels; a colon between digits does not kern with the next one. */
static void check_exact_widths(void) {
    static const struct { double size, width, italic; } phone[] = {
        { 11, 117.2026, 117.6162 }, { 13, 135.0083, 135.4971 }, { 15, 152.4097, 152.9736 }, { 17, 168.9126, 169.5518 },
        { 19, 187.2740, 188.6233 }, { 21, 201.6875, 205.4253 }, { 23, 218.4513, 225.0050 }, { 25, 236.5275, 245.4060 },
        { 27, 255.4256, 265.9165 } };
    const char *text = "West Pier  \302\267  Aa  08:45";
    double w, h, mw, mh;
    isim_text_measure_f(text, NULL, 17, 0, OpticalSizing, 0, 0, &w, &h);
    if (!have_ui_faces) return;                                     /* the bundled font as it is */
    for (unsigned i = 0; i < G_N_ELEMENTS(phone); i++) {
        char markup[200];
        isim_text_measure_f(text, NULL, phone[i].size, 0, OpticalSizing | Italic, 0, 0, &w, &h);
        if (px_scale == 3) check(fabs(w - pixels_up(phone[i].italic)) < .001);
        isim_text_measure_f(text, NULL, phone[i].size, 0, OpticalSizing, 0, 0, &w, &h);
        check(fabs(w - pixels_up(phone[i].width)) < .001);
        snprintf(markup, sizeof markup, "<span size=\"%d\" font_family=\"system-ui\">%s</span>", (int)(phone[i].size * 1024), text);
        isim_text_measure_markup(markup, 0, 0, OpticalSizing, 0, &mw, &mh);
        check(mw == w && mh == h);
        PangoLayout *l = layout_for_family(text, NULL, phone[i].size, 0, OpticalSizing, w, 1, 0);
        check(!pango_layout_is_wrapped(l) && !pango_layout_is_ellipsized(l));
        g_object_unref(l);
    }
}
/* An app with many sizes and weights still gets each one's own widths, not those of the nearest one so far. */
static void check_many_faces(void) {
    const char *text = "West Pier  \302\267  Aa  08:45";
    double w, h;
    for (int size = 17; size <= 28; size++)
        for (int bold = -3; bold <= 2; bold++) isim_text_measure_f(text, NULL, size, .2 * bold, OpticalSizing, 0, 0, &w, &h);
    if (!have_ui_faces) return;
    isim_text_measure_f(text, NULL, 23, .56, OpticalSizing, 0, 0, &w, &h);
    check(fabs(w - pixels_up(239.7790)) < .001);                     /* as an iPhone (iOS 27.3) has it */
}
/* Upright and italic letters start on whole pixels, small ones on half pixels. */
static void check_whole_pixels(void) {
    measure_context();
    for (int size = 10; size <= 34; size += 3) for (int italic = 0; italic <= Italic; italic += Italic) {
        int style = OpticalSizing | italic;
        PangoLayout *l = layout_for_family("Hillside 9:30, 8.4 km", NULL, size, 0, style, 0, 0, 0);
        PangoLayoutLine *line = pango_layout_get_line(l, 0);
        struct ui_pens pens;
        int exact = style_pens(&pens, size, pango_weight(0), style);
        snap_glyphs(line, 0, 0, exact ? &pens : NULL);
        double unit = PANGO_SCALE / px_scale, pen = 0;
        if (size < 11.5) unit /= 2;
        for (GSList *r = line->runs; r; r = r->next) {
            const PangoGlyphString *g = ((PangoGlyphItem *)r->data)->glyphs;
            for (int i = 0; i < g->num_glyphs; pen += g->glyphs[i++].geometry.width) {
                double at = (pen + g->glyphs[i].geometry.x_offset) / unit;
                check(fabs(at - round(at)) < .01);
            }
        }
        g_object_unref(l);
    }
}
/* A digit after the raised colon has a kern of its own there: a 5 is further away, a 7 nearer. An Arabic one has none. */
static void check_raised_kerns(void) {
    if (!have_ui_faces) return;
    struct ui_pens p, tabular;
    ui_pens_for(&p, 17, 400, UIText, 0); ui_pens_for(&tabular, 17, 400, UIText, 1);
    double plain = ui_step(&p, '8', ':', '4');
    check(ui_step(&p, '8', ':', '5') > plain && ui_step(&p, '8', ':', '7') < plain && ui_step(&p, '8', ':', '3') < plain);
    check(ui_step(&tabular, '8', ':', '5') == ui_step(&tabular, '8', ':', '4'));
    check(!ui_raised_kern(&p, 0x0663) && ui_step(&p, 0x0669, ':', 0x0663) == plain);
    check(ui_step(&p, 'a', ':', '4') == plain + ui_pen_kern(&p, ':', '4'));
}
/* Other scripts and emoji: a line as tall as any other, iOS's advances whatever the host's faces are, and the system face's spacing
   for all that is drawn with it. */
static void check_other_scripts(void) {
    static const char *lines[] = { "\u6771\u4eac", "a \u6771 b", "\ud55c\uac15 \u00b7 1", "\U0001f30d", "a \U0001f30d", "\u05d1\u05e8", "\u0928\u092e \u0926" };
    double w, h, want = pixels_up(2444 / 2048. * 23);
    for (unsigned i = 0; i < sizeof lines / sizeof *lines; i++) {
        isim_text_measure_f(lines[i], NULL, 23, 0, OpticalSizing, 1e4, 1, &w, &h);
        check(fabs(h - want) < .001);
        char span[200]; double mw, mh;
        snprintf(span, sizeof span, "<span font_family=\"system-ui\" size=\"%d\" weight=\"400\">%s</span>", 23 * PANGO_SCALE, lines[i]);
        isim_text_measure_markup(span, 1e4, 1, 0, 0, &mw, &mh);
        check(fabs(mh - h) < .001 && fabs(mw - w) < .4);
    }
    isim_text_measure_f("\u6771\n\u6771 a\n\u6771", NULL, 23, 0, OpticalSizing, 1e4, 0, &w, &h);
    check(fabs(h - pixels_up(3 * 2444 / 2048. * 23)) < .4);
    static const struct { enum other_face face; const char *text; int n; double advance; } same[] = {
        { Ideographs, "\u6c38\u6c38\u6c38\u6c38", 4, .9355 }, { Kana, "\u3042\u3042\u3042\u3042", 4, .9355 }, { Syllables, "\ud55c\ud55c\ud55c\ud55c", 4, .865 }, { Emoji, "\U0001f600\U0001f600", 2, 1.137 } };
    for (unsigned i = 0; i < sizeof same / sizeof *same; i++) {
        int fitted;
        if (other_fit(same[i].face, 400, &fitted)->scale == 1) continue;      /* the host has no such face */
        isim_text_measure_f(same[i].text, NULL, 40, 0, OpticalSizing, 1e4, 1, &w, &h);
        check(fabs(w / same[i].n / 40 - same[i].advance) < .02);
    }
    const char cyrillic[] = "\u0416", greek[] = "\u03b1", han[] = "\u6771", space[] = " ", keycap[] = "1\ufe0f\u20e3";
    check(tracking_cluster(cyrillic, cyrillic + strlen(cyrillic), 0, PANGO_SCRIPT_CYRILLIC) == TrackLatin);
    check(tracking_cluster(greek, greek + strlen(greek), 0, PANGO_SCRIPT_GREEK) == TrackLatin);
    check(tracking_cluster(han, han + strlen(han), 0, PANGO_SCRIPT_HAN) == 0);
    check(tracking_cluster(space, space + 1, 0, PANGO_SCRIPT_HAN) == TrackLatin);
    check(is_emoji(0x2b50) && is_emoji(0x23e9) && !is_emoji('1'));
    check(!is_emoji(0x2192) && other_face(PANGO_SCRIPT_COMMON, keycap, keycap + strlen(keycap)) == Emoji);
    const char arrow[] = "\u2196\ufe0f";
    check(!(tracking_cluster(arrow, arrow + strlen(arrow), 0, PANGO_SCRIPT_COMMON) & TrackRaised));
    check(other_face(PANGO_SCRIPT_COMMON, arrow, arrow + strlen(arrow)) == Emoji);
}
/* The lowest row with ink, in pixels, of a paragraph drawn as plain or as attributed text. */
static int last_ink(const char *text, double size, int markup, int extra_pixels) {
    enum { W = 900, H = 420 };
    double black[4] = { 0, 0, 0, 1 }, box[4] = { 4, 4, 280, 0 }, w;
    char span[300];
    snprintf(span, sizeof span, "<span font_family=\"system-ui\" size=\"%d\" weight=\"400\">%s</span>", (int)(size * PANGO_SCALE), text);
    isim_text_measure_f(text, NULL, size, 0, OpticalSizing, box[2], 0, &w, &box[3]);
    box[3] += extra_pixels / px_scale;
    cairo_t *was = thread_cr;
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
    thread_cr = cairo_create(surface);
    cairo_scale(cr, px_scale, px_scale);
    if (markup) isim_text_draw_markup(span, box[0], box[1], box[2], 0, 0, 0, black);
    else isim_text_draw_box(text, box, size, 0, OpticalSizing, 0, 0, black);
    cairo_surface_flush(surface);
    const unsigned char *px = cairo_image_surface_get_data(surface);
    int last = -1;
    for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) if (px[(ptrdiff_t)j * cairo_image_surface_get_stride(surface) + 4 * i + 3] > 127) last = j;
    cairo_destroy(thread_cr); cairo_surface_destroy(surface);
    thread_cr = was;
    return last;
}
/* A line of another script leaves the lines after it where they are, whatever that face's ascent, and a change of weight or
   kerning does not make its line taller. A raised run does, next to another script as well. */
static void check_script_lines(void) {
    /* With one or two spare pixels, centring leaves the same pixel above all three lines. */
    for (int size = 13; size <= 25; size++)
        check(last_ink("HHH\nHHH\nHHH", size, 0, 1) == last_ink("HHH\nHHH\nHHH", size, 0, 2));
    static const char *first[] = { "\u6771\u4eac", "H\u6771", "\ud55c\uac15", "\u0928\u092e", "\U0001f30d" };
    double w, h, want = pixels_up(2444 / 2048. * 17);
    for (int markup = 0; markup < 2; markup++) {
        int system = last_ink("HHH\nHHH", 17, markup, 0);
        for (unsigned i = 0; i < G_N_ELEMENTS(first); i++) {
            char text[40]; snprintf(text, sizeof text, "%s\nHHH", first[i]);
            check(abs(last_ink(text, 17, markup, 0) - system) <= 1);
        }
    }
    static const char *spans[] = { "<span weight=\"700\">b</span>", "<span letter_spacing=\"100\">b</span>", "<span rise=\"10240\">b</span>" };
    for (unsigned i = 0; i < G_N_ELEMENTS(first); i++) for (unsigned k = 0; k < G_N_ELEMENTS(spans); k++) {
        char text[200]; snprintf(text, sizeof text, "<span font_family=\"system-ui\" size=\"17408\" weight=\"400\">%s %s</span>", first[i], spans[k]);
        isim_text_measure_markup(text, 0, 1, 0, 0, &w, &h);
        if (k < 2) check(fabs(h - want) < .001); else check(h > want + 5);
    }
}
/* A curve becomes as few straight lines as stay near enough to it, halving it each time; a pixel gets the exact
   share that is covered, once where shapes overlap, and none in a hole. */
static struct mask *shape_mask(const double *at, int boxes) {
    struct edges e = { .all = g_array_new(FALSE, FALSE, sizeof(struct edge)) };
    for (int i = 0; i < boxes; i++, at += 5) {                   /* x, y, w, h and which way round */
        double x[4] = { at[0], at[0] + at[2], at[0] + at[2], at[0] }, y[4] = { at[1], at[1], at[1] + at[3], at[1] + at[3] };
        e.x = x[0]; e.y = y[0];
        for (int k = 1; k <= 4; k++) { int j = at[4] > 0 ? k % 4 : 4 - k; edge_to(&e, x[j], y[j]); }
    }
    struct mask *m = edges_mask(&e);
    g_array_free(e.all, TRUE);
    return m;
}
static int mask_at(const struct mask *m, int x, int y) { return x < m->x || y < m->y || x >= m->x + m->w || y >= m->y + m->h ? 0 : m->px[(y - m->y) * m->w + x - m->x]; }
static void check_curves(void) {
    static const struct { double off; guint lines; /* in the nearness that is wanted */ } bends[] = { { .95, 1 }, { 1.05, 2 }, { 3.95, 2 }, { 4.05, 4 }, { 16.5, 8 } };
    for (unsigned i = 0; i < G_N_ELEMENTS(bends); i++) for (int across = 0; across < 2; across++) {
        struct edges e = { .all = g_array_new(FALSE, FALSE, sizeof(struct edge)) };
        double c = 2 * bends[i].off * CurveNear;                             /* the middle is half as far out as the control point */
        if (across) edge_conic(&e, c, 20, 0, 40, 0); else { edge_conic(&e, 20, 20 + c, 40, 40, 0); }
        check(e.all->len == bends[i].lines);
        g_array_set_size(e.all, 0); e.x = e.y = 0;
        double k = 2 / 3.;                                       /* the same curve as a cubic one */
        if (across) edge_cubic(&e, k * c, k * 20, k * c, 40 - k * 20, 0, 40, 0); else edge_cubic(&e, k * 20, k * (20 + c), 40 - k * 20, 40 + k * (c - 20), 40, 40, 0);
        check(e.all->len == bends[i].lines);
        g_array_free(e.all, TRUE);
    }
    struct mask *m = shape_mask((const double[]){ 2.25, 3.5, 1.5, 2, 1 }, 1);
    check(mask_at(m, 2, 3) == 96 && mask_at(m, 2, 4) == 191 && mask_at(m, 3, 4) == 191 && mask_at(m, 3, 5) == 96 && !mask_at(m, 1, 4) && !mask_at(m, 4, 4) && !mask_at(m, 2, 2));
    g_free(m);
    m = shape_mask((const double[]){ 0, 0, 2.5, 2, 1, 1.25, 0, 2.75, 2, 1 }, 2);
    check(mask_at(m, 0, 0) == 255 && mask_at(m, 1, 1) == 255 && mask_at(m, 2, 0) == 255 && mask_at(m, 3, 1) == 255 && !mask_at(m, 4, 0));
    g_free(m);
    m = shape_mask((const double[]){ 0, 0, 6, 6, 1, 1.5, 1.5, 3, 3, -1 }, 2);
    check(mask_at(m, 0, 0) == 255 && mask_at(m, 1, 1) == 191 && !mask_at(m, 2, 2) && !mask_at(m, 3, 3) && mask_at(m, 4, 2) == 128 && mask_at(m, 5, 3) == 255);
    g_free(m);
    struct edges none = { .all = g_array_new(FALSE, FALSE, sizeof(struct edge)) };
    m = edges_mask(&none); check(!m->w && !m->h); g_free(m); g_array_free(none.all, TRUE);
}
/* The ink of a text drawn at x, y of a surface: its box in pixels, how much there is of it and how much of that is red. */
struct ink { int x0, y0, x1, y1; double sum, red; };
static struct ink ink_of(const char *text, double size, int style, double x, double y, double turn) {
    cairo_t *was = thread_cr;
    enum { W = 900, H = 420 };
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
    struct ink k = { W, H, 0, 0, 0, 0 };
    thread_cr = cairo_create(surface);
    cairo_scale(cr, px_scale, px_scale);
    if (turn) { cairo_translate(cr, x + 70, y); cairo_rotate(cr, turn); cairo_translate(cr, -x, -y); }
    double black[4] = { 0, 0, 0, 1 }, box[4] = { x, y, 280, 60 };
    if (style < 0) {
        void *l = isim_tl_create(text, 280, 0, 0, 0, 0, NULL, NULL);
        isim_tl_draw(l, x, y, black);
        isim_tl_free(l);
    } else isim_text_draw_box(text, box, size, 0, style, 0, 1, black);
    cairo_surface_flush(surface);
    const unsigned char *px = cairo_image_surface_get_data(surface);
    for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) {
        const unsigned char *p = px + (ptrdiff_t)j * cairo_image_surface_get_stride(surface) + 4 * i;
        k.sum += p[3] / 255.; k.red += p[2] / 255.;
        if (p[3] > 127) { k.x0 = MIN(k.x0, i); k.x1 = MAX(k.x1, i + 1); k.y0 = MIN(k.y0, j); k.y1 = MAX(k.y1, j + 1); }
    }
    cairo_destroy(thread_cr); cairo_surface_destroy(surface);
    thread_cr = was;
    return k;
}
/* Other scripts reach as high as in iOS's own faces, on the same baseline, whatever face the host has. */
static void check_script_heights(void) {
    for (int face = Ideographs; face < OtherFaces; face++) {
        int fitted;
        if (!other_faces[face].box || other_fit((enum other_face)face, 400, &fitted)->scale == 1 || !fitted) continue;
        struct ink k = ink_of(other_faces[face].box, 36, OpticalSizing, 10, 10, 0);
        double tall = (k.y1 - k.y0) / (36 * px_scale), want = other_faces[face].top - other_faces[face].bottom;
        check(fabs(tall - want) < 1.6 / (36 * px_scale) + .012);
    }
    int fitted;
    if (other_fit(Emoji, 400, &fitted)->scale != 1) for (int size = 11; size <= 40; size++) {
        double w, h;
        isim_text_measure_f("\U0001f600\U0001f600\U0001f600\U0001f600", NULL, size, 0, OpticalSizing, 1e4, 1, &w, &h);
        check(fabs(w / 4 / size - emoji_growth(size) * 1.174) < .012 + .4 / size);
        check(emoji_growth(size) * 1.174 > 1.1 && emoji_growth(size) * 1.174 < 1.5);
    }
    /* A display emoji sits up on the line. Drawing a retained layout must not move it again
       or change the advance, including at the smaller sizes that already sit high enough. */
    static const int sizes[] = { 17, 64, 96 };
    for (unsigned i = 0; i < G_N_ELEMENTS(sizes); i++) {
        int size = sizes[i];
        measure_context();
        PangoLayout *l = layout_for_family("\U0001f30d", NULL, size, 0, OpticalSizing, 0, 1, 0);
        PangoLayoutLine *line = pango_layout_get_line(l, 0);
        PangoGlyphItem *run = line->runs->data;
        PangoGlyphInfo *g = run->glyphs->glyphs;
        hb_font_extents_t ext;
        if (run->glyphs->num_glyphs && g->attr.is_color && hb_font_get_h_extents(pango_font_get_hb_font(run->item->analysis.font), &ext)) {
            PangoGlyphGeometry before = g->geometry;
            double centre = (ext.ascender + (double)ext.descender) / 2;
            offset_emoji(line, -1);
            check(fabs(centre + before.y_offset - g->geometry.y_offset - fmax(centre, size * PANGO_SCALE / 3.)) <= 1);
            check(g->geometry.width == before.width && g->geometry.x_offset == before.x_offset);
            offset_emoji(line, 1);
            check(g->geometry.y_offset == before.y_offset && g->geometry.x_offset == before.x_offset);
            /* A tiny rotation disables TextKit pixel snapping without visibly moving the ink. */
            char globe[128];
            snprintf(globe, sizeof globe, "<span size=\"%d\" font_family=\"system-ui\">\U0001f30d</span>", size * PANGO_SCALE);
            struct ink flat = ink_of(globe, size, -1, 10, 10, 0), turned = ink_of(globe, size, -1, 10, 10, .00001);
            check(flat.sum > 0 && turned.sum > 0 && abs(flat.y0 - turned.y0) <= 1 && abs(flat.y1 - turned.y1) <= 1);
        }
        g_object_unref(l);
    }
}
/* Text in a text view starts on whole pixels like a label's; its decorations and colours are still drawn; turned text and
   slanted faces are not lost. */
static void check_drawn_lines(void) {
    const char *plain = "<span size=\"17408\" font_family=\"system-ui\">Will 1234</span>";
    struct ink a = ink_of(plain, 17, -1, 20, 20, 0), b = ink_of(plain, 17, -1, 20 + .3 / px_scale, 20 - .3 / px_scale, 0);
    check(a.sum > 20 && a.x0 == b.x0 && a.x1 == b.x1 && a.y1 - a.y0 == b.y1 - b.y0 && abs(a.y0 - b.y0) < 2 && fabs(a.sum - b.sum) < 1e-6);
    struct ink line = ink_of("<span size=\"17408\" font_family=\"system-ui\" underline=\"single\">Will 1234</span>", 17, -1, 20, 20, 0);
    check(line.sum > a.sum * 1.04 && line.y1 > a.y1);
    struct ink red = ink_of("<span size=\"17408\" font_family=\"system-ui\"><span foreground=\"#ff0000\">Will</span> 1234</span>", 17, -1, 20, 20, 0);
    check(!a.red && red.red > .2 * red.sum && red.red < .8 * red.sum && fabs(red.sum - a.sum) < 1e-6);
    struct ink up = ink_of("Will 1234", 17, OpticalSizing, 20, 20, 0), turned = ink_of("Will 1234", 17, OpticalSizing, 20, 20, M_PI / 2);
    check(up.sum > 20 && fabs(turned.sum / up.sum - 1) < .08 && turned.y1 - turned.y0 > turned.x1 - turned.x0);
    /* a long line and what lies outside the clip */
    struct ink wide = ink_of("Will 1234 Will 1234 Will 1234 Will 1234 Will 1234 Will 1234 Will 1234", 17, OpticalSizing, 10, 20, 0);
    check(wide.sum > up.sum * 2);
    /* Text arrows line up with capitals even when there are no capital letters nearby. */
    if (have_ui_faces) {
        const char *arrows[] = { "\u2190", "\u2196", "\u2198\ufe0e" };
        struct ink cap = ink_of("H", 48, OpticalSizing, 10, 10, 0);
        for (unsigned i = 0; i < G_N_ELEMENTS(arrows); i++) {
            struct ink arrow = ink_of(arrows[i], 48, OpticalSizing, 10, 10, 0);
            check(abs(arrow.y0 + arrow.y1 - cap.y0 - cap.y1) <= 2 * px_scale);
        }
    }
    /* A plain stem in the system italic leans about 12 degrees. Check the drawn outline as
       well as the font metrics, since a second synthetic slant widens the ink alone. */
    struct ink lean = ink_of("l", 90, OpticalSizing | Italic, 20, 20, 0), straight = ink_of("l", 90, OpticalSizing, 20, 20, 0);
    double extra = (lean.x1 - lean.x0) - (straight.x1 - straight.x0);
    check(!have_ui_faces || fabs(extra - (straight.y1 - straight.y0) * tan(12 * M_PI / 180)) < 2);
}
/* A word that is too long breaks between syllables, or anywhere where not even a syllable fits; other words are left alone. */
static void check_syllables(void) {
    static const struct { const char *word; int n, at[6]; } parts[] = {
        { "notification", 4, { 2, 4, 6, 8 } }, { "background", 1, { 4 } }, { "straight", 0, { 0 } }, { "table", 0, { 0 } }, { "a", 0, { 0 } } };
    for (unsigned i = 0; i < sizeof parts / sizeof *parts; i++) {
        gunichar w[64]; int at[64], n = 0;
        for (const char *p = parts[i].word; *p; p++) w[n++] = (gunichar)*p;
        int found = syllables(w, n, at);
        check(found == parts[i].n);
        for (int k = 0; k < found && k < parts[i].n; k++) check(at[k] == parts[i].at[k]);
    }
    static const char *texts[] = { "notificationnotification", "one two three", "\u901a\u77e5\u8a2d\u5b9a\u901a\u77e5\u8a2d\u5b9a", "12345678901234567890" };
    for (unsigned i = 0; i < sizeof texts / sizeof *texts; i++)
        for (int width = 8; width <= 120; width += 7) {
            PangoLayout *l = pango_layout_new(pctx);
            PangoFontDescription *fd = pango_font_description_from_string("system-ui");
            pango_font_description_set_absolute_size(fd, 17 * PANGO_SCALE);
            pango_layout_set_font_description(l, fd);
            pango_font_description_free(fd);
            pango_layout_set_text(l, texts[i], -1);
            pango_layout_set_width(l, width * PANGO_SCALE);
            pango_layout_set_wrap(l, PANGO_WRAP_WORD_CHAR);
            char *before = NULL, *after = NULL;
            for (int pass = 0; pass < 2; pass++) {
                GString *cuts = g_string_new(NULL);
                if (pass) hyphenate(l);
                for (int k = 0; k < pango_layout_get_line_count(l); k++) g_string_append_printf(cuts, "%d ", pango_layout_get_line_readonly(l, k)->start_index);
                *(pass ? &after : &before) = g_strdup(cuts->str);
                g_string_free(cuts, TRUE);
            }
            if (i > 1 || (i && width >= 50)) check(!strcmp(before, after));
            else if (width >= 50) {                         /* every line starts with a syllable */
                static const int may[] = { 0, 2, 4, 6, 8, 11, 12, 14, 16, 18, 20 };
                for (int k = 0; k < pango_layout_get_line_count(l); k++) {
                    int start = pango_layout_get_line_readonly(l, k)->start_index, ok = 0;
                    for (unsigned m = 0; m < sizeof may / sizeof *may; m++) ok |= may[m] == start;
                    check(ok);
                }
            }
            g_free(before); g_free(after);
            g_object_unref(l);
        }
}
static int hyphens(PangoLayout *l) {
    int extra = 0;
    for (int i = 0; i < pango_layout_get_line_count(l); i++) {
        PangoLayoutLine *line = pango_layout_get_line_readonly(l, i);
        int glyphs = 0;
        for (GSList *r = line->runs; r; r = r->next) glyphs += ((PangoGlyphItem *)r->data)->glyphs->num_glyphs;
        extra += glyphs - (int)g_utf8_strlen(pango_layout_get_text(l) + line->start_index, line->length);
    }
    return extra;
}
/* A word that is too long breaks after the last letter that fits, without a hyphen; other words are left alone. */
static void check_hyphens(void) {
    const char *word = "Hamburgers";
    for (int width = 20; width <= 70; width += 5) {
        PangoLayout *l = layout_for_family(word, NULL, 17, 0, OpticalSizing | BalanceLabel, width, 0, 0);
        check(!hyphens(l) && pango_layout_get_line_count(l) > 1);
        for (int i = 0; i + 1 < pango_layout_get_line_count(l); i++) {
            PangoLayoutLine *line = pango_layout_get_line_readonly(l, i);
            char more[16];
            snprintf(more, sizeof more, "%.*s", line->length + 1, word + line->start_index);
            PangoLayout *longer = layout_for_family(more, NULL, 17, 0, OpticalSizing, 0, 0, 0);
            int w; pango_layout_get_size(longer, &w, NULL);
            check(w > (width - 1) * PANGO_SCALE);                 /* (nothing more had room) */
            g_object_unref(longer);
        }
        g_object_unref(l);
        l = layout_for_family("one Hamburgers", NULL, 17, 0, OpticalSizing | BalanceLabel, 95, 0, 0);
        check(pango_layout_get_line_count(l) == 2 && pango_layout_get_line_readonly(l, 1)->start_index == 4);
        g_object_unref(l);
    }
    PangoLayout *l = layout_for_family("Ham\u00adburgers", NULL, 17, 0, OpticalSizing | BalanceLabel, 65, 0, 0);
    check(pango_layout_get_line_count(l) == 2 && pango_layout_get_line_readonly(l, 1)->start_index == 5);
    g_object_unref(l);
    /* an ellipsis follows the last word at once */
    for (int width = 60; width <= 200; width++) {
        l = layout_for_family("one two three four five six seven", NULL, 17, 0, OpticalSizing | BalanceLabel, width, 1, 0);
        PangoLayoutLine *line = pango_layout_get_line_readonly(l, 0);
        for (GSList *r = line->runs; r && r->next; r = r->next) {
            PangoGlyphItem *run = r->data, *next = r->next->data;
            if (!(next->item->analysis.flags & PANGO_ANALYSIS_FLAG_IS_ELLIPSIS)) continue;
            int k = run->glyphs->num_glyphs - 1;
            check(pango_layout_get_text(l)[run->item->offset + run->glyphs->log_clusters[k]] != ' ' || !run->glyphs->glyphs[k].geometry.width);
        }
        g_object_unref(l);
    }
}
/* How UIKit lays a label out in a given width: what it takes never depends on spaces that hang at a line's end, is never wider
   than it was offered, and is the same again in the width it reports. */
static void check_line_rules(void) {
    static const char *texts[] = { "Change here for the coastal service", "Wait for the next eastbound train.", "One  two   three    four", "Interoperability",
        "Reset credits: two available, one expires tomorrow (07:59)", "Notifications", "Weekly \302\267 74 %" };
    for (int style = OpticalSizing | BalanceLabel, k = 0; k < 2; k++, style ^= Hyphenates)
        for (unsigned i = 0; i < sizeof texts / sizeof *texts; i++)
            for (int lines = 0; lines <= 2; lines++)
                for (int width = 20, size = 11; width <= 300; width += 7, size = size < 40 ? size + 3 : 11) {
                    double w, h, again, high;
                    isim_text_measure_f(texts[i], NULL, size, 0, style, width, lines, &w, &h);
                    isim_text_measure_f(texts[i], NULL, size, 0, style, w, lines, &again, &high);
                    check(w <= width && ((again == w && high == h) || (lines && width < 3 * size)));     /* (a cut text of two or three letters aside) */
                }
    /* The exact advances place the sixth letter just outside the first line
       in one word and just inside in the other. */
    if (have_ui_faces) {
        PangoLayout *a = layout_for_family("mountain", NULL, 19, 0, OpticalSizing | BalanceLabel, 64, 0, 0);
        PangoLayout *b = layout_for_family("Tuesday", NULL, 22, 0, OpticalSizing | BalanceLabel, 69, 0, 0);
        check(pango_layout_get_line_readonly(a, 0)->length == 5);
        check(pango_layout_get_line_readonly(b, 0)->length == 6);
        g_object_unref(a); g_object_unref(b);
    }
    /* Fitting a break or balancing a lone word can add a third line in the first
       paragraph. The second paragraph still counts toward the label's limit. */
    {
        PangoLayout *fit = layout_for_family("Your first call starts now\nשלום", NULL, 15, 0, OpticalSizing | BalanceLabel, 89, 3, 0);
        PangoLayout *balanced = layout_for_family("My Harbour Bay\nשלום", NULL, 17, 0, OpticalSizing | BalanceLabel, 91, 3, 0);
        check(pango_layout_get_line_count(fit) <= 3);
        check(pango_layout_get_line_count(balanced) <= 3);
        g_object_unref(fit); g_object_unref(balanced);
    }
    /* one space or three behind a word: the same line ends there */
    for (int width = 60; width <= 200; width += 3) {
        PangoLayout *one = layout_for_family("Harbour West Central", NULL, 17, 0, OpticalSizing | BalanceLabel, width, 0, 0),
                    *three = layout_for_family("Harbour West   Central", NULL, 17, 0, OpticalSizing | BalanceLabel, width, 0, 0);
        if (pango_layout_get_line_readonly(one, 0)->length == 13) check(pango_layout_get_line_readonly(three, 0)->length >= 13);
        g_object_unref(one); g_object_unref(three);
    }
    /* the word before a short last one moves down with it, also when that takes one more line */
    double pair, first; double h;
    isim_text_measure_f("Harbour Bay", NULL, 17, 0, OpticalSizing, 0, 0, &pair, &h);
    isim_text_measure_f("My Harbour", NULL, 17, 0, OpticalSizing, 0, 0, &first, &h);
    if (first + 1 < pair) {
        PangoLayout *l = layout_for_family("My Harbour Bay", NULL, 17, 0, OpticalSizing | BalanceLabel, first + 1, 0, 0);
        check(pango_layout_get_line_count(l) == 3 && pango_layout_get_line_readonly(l, 1)->start_index == 3 && pango_layout_get_line_readonly(l, 2)->start_index == 11);
        g_object_unref(l);
    }
    /* The left and right edges stay visual when the paragraph direction changes.
       The digit at one end of an RTL line has system spacing, the Hebrew letter none. */
    for (int align = 0; align <= 2; align += 2) {
        PangoLayout *l = layout_for_family("רציף 4\nGate 4", NULL, 17, 0, OpticalSizing, 200, 0, align);
        PangoLayoutIter *it = pango_layout_get_iter(l);
        do {
            PangoLayoutLine *line = pango_layout_iter_get_line_readonly(it);
            PangoRectangle box; pango_layout_iter_get_line_extents(it, NULL, &box);
            double spacing = system_spacing(17, 0) * (line->start_index ? 1 : .5);
            double room = 200 - box.width / (double)PANGO_SCALE - spacing;
            check(fabs(line_start(l, line, &box, align * .5) - (align ? room : 0)) < .006);
        } while (pango_layout_iter_next_line(it));
        pango_layout_iter_free(it);
        g_object_unref(l);
    }
    /* The caret follows the last line from its visual left edge, including its tracking. */
    {
        PangoLayout *gate = layout_for_family("Gate 4", NULL, 17, 0, OpticalSizing, 200, 0, 0);
        int width; pango_layout_get_size(gate, &width, NULL);
        double x, y;
        isim_text_end_point_f("שלום\nGate 4", NULL, 17, 0, OpticalSizing, 200, &x, &y);
        check(y > 0 && fabs(x - width / (double)PANGO_SCALE - system_spacing(17, 0)) < .006);
        isim_text_end_point_f("שלום\nGate 4\n", NULL, 17, 0, OpticalSizing, 200, &x, &y);
        check(x == 0);
        g_object_unref(gate);
    }
    /* text that fills its width starts at 0 whatever its alignment */
    for (int size = 11; size <= 28; size++)
        for (int align = 0; align < 3; align++) {
            double w;
            isim_text_measure_f("Bridge Road", NULL, size, 0, OpticalSizing, 0, 0, &w, &h);
            PangoLayout *l = layout_for_family("Bridge Road", NULL, size, 0, OpticalSizing, w, 2, align);
            PangoLayoutIter *it = pango_layout_get_iter(l);
            PangoRectangle box; pango_layout_iter_get_line_extents(it, NULL, &box);
            double at = line_start(l, pango_layout_iter_get_line_readonly(it), &box, align * .5), room = w - box.width / (double)PANGO_SCALE - end_spacing(l);
            check(fabs(at - (align == 1 ? room / 2 : align == 2 ? room : 0)) < .006);
            pango_layout_iter_free(it);
            g_object_unref(l);
        }
}
/* SwiftUI breaks a word behind the last syllable that fits with its hyphen, else behind the last letter that fits, without one. */
static void check_broken_words(void) {
    static const struct { const char *word; int at[4]; } words[] = { { "coastal", { 5 } }, { "service", { 3 } }, { "eastern", { 4 } }, { "airport", { 3 } }, { "Change", { 0 } } };
    for (unsigned i = 0; i < sizeof words / sizeof *words; i++)
        for (int width = 24; width < 160; width++) {
            PangoLayout *l = layout_for_family(words[i].word, NULL, 40, 0, OpticalSizing | BalanceLabel | Hyphenates, width, 0, 0);
            int extra = hyphens(l), expected = 0;
            for (int n = 0; n + 1 < pango_layout_get_line_count(l); n++) {
                PangoLayoutLine *line = pango_layout_get_line_readonly(l, n);
                int end = line->start_index + line->length, syllable = 0;
                for (int k = 0; k < 4 && words[i].at[k]; k++) syllable |= words[i].at[k] == end;
                char with[32]; double w, h;
                if (syllable) {
                    snprintf(with, sizeof with, "%.*s-", line->length, words[i].word + line->start_index);
                    isim_text_measure_f(with, NULL, 40, 0, OpticalSizing, 0, 0, &w, &h);
                    if (w <= width - 1) { expected += expected >= 0; continue; }
                    if (w <= width + 6) { expected = -1; continue; }           /* (Pango puts the hyphen a little nearer) */
                }
                snprintf(with, sizeof with, "%.*s", line->length + 1, words[i].word + line->start_index);
                isim_text_measure_f(with, NULL, 40, 0, OpticalSizing, 0, 0, &w, &h);
                check(w > width - 1);                                          /* (no more letters had room) */
            }
            check(expected < 0 || extra == expected);
            g_object_unref(l);
        }
}
/* What a label does with spaces, scripts and widths that no sample has: lines stay inside of the width, which the text reports
   and keeps its lines in. */
static int widest(PangoLayout *l) {
    int most = 0;
    for (GSList *r = pango_layout_get_lines_readonly(l); r; r = r->next) { PangoRectangle box; pango_layout_line_get_extents(r->data, NULL, &box); most = MAX(most, box.width); }
    return most;
}
static void odd_message(const char *domain, GLogLevelFlags level, const char *message, void *count) { ++*(int *)count; }
static void check_odd_text(void) {
    if (px_scale != 3) return;
    int messages = 0;
    double w, h, again, high;
    /* spaces that hang in a text without attributes: another family's */
    GLogFunc before = g_log_set_default_handler(odd_message, &messages);
    for (int width = 20; width < 200; width += 20)
        for (int style = OpticalSizing | BalanceLabel, k = 0; k < 2; k++, style ^= Hyphenates) {
            isim_text_measure_f("alpha  beta   gamma    delta", "DejaVu Sans", 17, 0, style, width, 0, &w, &h);
            isim_text_measure_f("soft\u00adly  soft\u00adly   spoken", "DejaVu Sans", 17, 0, style, width, 0, &w, &h);
        }
    g_log_set_default_handler(before, NULL);
    check(messages == 0);
    /* a syllable moves down only where it has room there */
    static const char *words[] = { "trailing", "Donaudampfschifffahrt", "leading and  trailing" };
    for (unsigned i = 0; i < sizeof words / sizeof *words; i++)
        for (int size = 11; size <= 34; size += 23)
            for (int width = 3 * size / 2; width < 4 * size; width += size == 11 ? 1 : 3) {
                PangoLayout *l = layout_for_family(words[i], NULL, size, 0, OpticalSizing | BalanceLabel | Hyphenates, width, 0, 0);
                check(widest(l) <= (width + 1) * PANGO_SCALE);
                g_object_unref(l);
            }
    /* spaces at the end, letters cut at the edge: never wider than offered, and the same when asked again */
    for (int width = 28; width < 300; width += 12)
        for (int lines = 0; lines < 2; lines++)
            for (int style = OpticalSizing | BalanceLabel, k = 0; k < 2; k++, style ^= BreakCharacters) {
                isim_text_measure_f("  leading and  trailing   ", NULL, 17, 0, style, width, lines, &w, &h);
                check(w <= width);
            }
    /* right to left, cut: no fewer letters in the width it reports */
    static const char *cut[] = { "\u0645\u0631\u062d\u0628\u0627  \u0628\u0627\u0644\u0639\u0627\u0644\u0645   today  9", "\u05e9\u05dc\u05d5\u05dd  \u05e2\u05d5\u05dc\u05dd   abc def", "Total  \u05e9\u05dc\u05d5\u05dd \u05e2\u05d5\u05dc\u05dd  42 left" };
    for (unsigned i = 0; i < sizeof cut / sizeof *cut; i++)
        for (int width = 41; width < 130; width += 8) {
            isim_text_measure_f(cut[i], NULL, 17, 0, OpticalSizing | BalanceLabel, width, 1, &w, &h);
            isim_text_measure_f(cut[i], NULL, 17, 0, OpticalSizing | BalanceLabel, w, 1, &again, &high);
            check(w <= width && again == w);
        }
    /* no-break spaces */
    for (int width = 30; width < 60; width += 2) {
        isim_text_measure_f("one\u00a0two\u00a0three four", NULL, 11, 0, OpticalSizing | BalanceLabel | Hyphenates, width, 0, &w, &h);
        isim_text_measure_f("one\u00a0two\u00a0three four", NULL, 11, 0, OpticalSizing | BalanceLabel | Hyphenates, w, 0, &again, &high);
        check(high == h);
    }
}
/* A string measures itself in fractions of a pixel, a label in whole ones. */
static void check_exact_sizes(void) {
    for (int size = 10; size <= 30; size++) {
        char markup[200]; double w, h, fine, high;
        snprintf(markup, sizeof markup, "<span %s size=\"%d\">Coastal service</span>", family_tag, size * PANGO_SCALE);
        isim_text_measure_markup(markup, 0, 0, 0, 0, &w, &h);
        isim_text_measure_markup(markup, 0, 0, ExactSize, 0, &fine, &high);
        check(fine <= w + .02 && fine > w - 1. / px_scale - .02 && high <= h + .02);
    }
}
/* Serif text in a face with the metrics of Times is drawn at New York's size, alone and as a span. */
static void check_serif_size(void) {
    const char *serif = "New York,Liberation Serif,Tinos,Times New Roman,Noto Serif,DejaVu Serif,serif";
    if (serif_scale(serif) == 1) { check(serif_scale("Liberation Serif") == 1); return; }
    check(serif_scale("Liberation Serif") == 1 && serif_scale(NULL) == 1);
    char span[300];
    snprintf(span, sizeof span, "<span font_family=\"%s\" size=\"%d\" weight=\"400\">Coastline</span>", serif, 200 * PANGO_SCALE);
    PangoLayout *own = layout_for_family("Coastline", "Liberation Serif", 200, 0, 0, 0, 0, 0), *as = layout_for_family("Coastline", serif, 200, 0, 0, 0, 0, 0),
                *in = layout_markup(span, 0, 0, 0, 0);
    int a, b, c, h;
    pango_layout_get_size(own, &a, &h); pango_layout_get_size(as, &b, &h); pango_layout_get_size(in, &c, &h);
    check(fabs((double)b / a - 1.085) < .03 && fabs((double)c / b - 1) < .02);
    g_object_unref(own); g_object_unref(as); g_object_unref(in);
}
/* A label's line limit over its paragraphs, where its ellipsis goes, and wrapping by characters. */
static void check_label_lines(void) {
    const int plain = OpticalSizing | BalanceLabel;
    const struct { const char *text; int lines; const char *shown; } limits[] = {
        { "one\ntwo\nthree", 2, "one\342\200\250two\342\200\246" }, { "one\r\ntwo\r\nthree", 2, "one\342\200\250two\342\200\246" },
        { "one\342\200\251two", 1, "one\342\200\246" }, { "one\n", 1, "one" }, { "one\n\n", 1, "one" }, { "\none", 1, "\342\200\246" },
        { "one\ntwo", 2, "one\ntwo" }, { "one\ntwo", 0, "one\ntwo" }, { "one", 1, "one" }, { "", 1, "" }, { "\n", 1, "" } };
    for (unsigned i = 0; i < G_N_ELEMENTS(limits); i++)
        for (int width = 0; width <= 200; width += 200) {
            PangoLayout *l = layout_for_family(limits[i].text, NULL, 17, 0, plain, width, limits[i].lines, 0);
            PangoLayout *m = layout_markup(limits[i].text, width, limits[i].lines, BalanceLabel, 0);
            check(!strcmp(pango_layout_get_text(l), limits[i].shown));
            check(!strcmp(pango_layout_get_text(m), limits[i].shown));
            check(!limits[i].lines || pango_layout_get_line_count(l) <= limits[i].lines);
            check(!limits[i].lines || pango_layout_get_line_count(m) <= limits[i].lines);
            g_object_unref(l); g_object_unref(m);
        }
    /* other text keeps the limit per paragraph */
    PangoLayout *l = layout_for_family("one\ntwo\nthree", NULL, 17, 0, OpticalSizing, 200, 2, 0);
    check(pango_layout_get_line_count(l) == 3);
    g_object_unref(l);
    /* attributes move with their characters; the ellipsis looks like the text before it */
    l = layout_markup("a\n<b>bc</b>\n<i>d</i>", 200, 2, BalanceLabel, 0);
    PangoAttrIterator *it = pango_attr_list_get_iterator(pango_layout_get_attributes(l));
    int bold = 0, italic = 0;
    do {
        int start, end; pango_attr_iterator_range(it, &start, &end);
        if (pango_attr_iterator_get(it, PANGO_ATTR_WEIGHT) && start < end) { bold++; check(start == 4 && end >= 9); }
        italic += pango_attr_iterator_get(it, PANGO_ATTR_STYLE) != NULL;
    } while (pango_attr_iterator_next(it));
    check(bold == 1 && !italic);
    pango_attr_iterator_destroy(it);
    g_object_unref(l);
    /* a paragraph that wraps past the limit ends in Pango's own ellipsis */
    l = layout_for_family("one\nmany words that do not fit on one line\nthree", NULL, 17, 0, plain, 120, 2, 0);
    check(pango_layout_get_line_count(l) == 2 && pango_layout_is_ellipsized(l));
    g_object_unref(l);

    const char *word = "HHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHH";
    for (int width = 100; width < 140; width++)
        for (int mode = TruncateHead; mode <= TruncateMiddle; mode += TruncateHead)
            for (int align = 0; align < 3; align++) {
                l = layout_for_family(word, NULL, 17, 0, plain | mode, width, 1, align);
                PangoLayoutLine *line = pango_layout_get_line_readonly(l, 0);
                int first = -1, at = 0, index = 0;
                for (GSList *r = line->runs; r; r = r->next, index++) {
                    PangoGlyphItem *run = r->data;
                    if (!(run->item->analysis.flags & PANGO_ANALYSIS_FLAG_IS_ELLIPSIS)) continue;
                    at = index;
                    PangoRectangle own; pango_font_get_glyph_extents(run->item->analysis.font, run->glyphs->glyphs[0].glyph, NULL, &own);
                    first = run->glyphs->glyphs[0].geometry.width - own.width;
                }
                check(first != -1 && first < PANGO_SCALE);                  /* no room added */
                check(mode == TruncateHead ? at == 0 : at == 1);
                PangoLayoutIter *lines = pango_layout_get_iter(l);
                PangoRectangle box; pango_layout_iter_get_line_extents(lines, NULL, &box);
                check(box.width <= (width + 1) * PANGO_SCALE);
                if (align == 2) check(abs(box.x + box.width - pango_layout_get_width(l)) <= 2);      /* still flush right */
                pango_layout_iter_free(lines);
                g_object_unref(l);
            }
    l = layout_for_family("an extraordinary word", NULL, 17, 0, plain | BreakCharacters, 60, 0, 0);
    PangoLayout *words = layout_for_family("an extraordinary word", NULL, 17, 0, plain, 60, 0, 0);
    check(pango_layout_get_line_readonly(l, 0)->length > pango_layout_get_line_readonly(words, 0)->length);
    g_object_unref(l); g_object_unref(words);
}
/* Many raised colons or groups of tabular digits in one paragraph: Pango has room for the features of 32 in a run. The text
   is laid out as far as a shorter one of the same words is. */
static void check_many_features(void) {
    static const char *const parts[] = { "Tom 8:45 ", "8:45\n", "8:45", "Te 8:45 \346\235\261\344\272\254 " };
    for (unsigned i = 0; i < G_N_ELEMENTS(parts); i++)
        for (int style = OpticalSizing; style <= (OpticalSizing | TabularDigits); style += TabularDigits) {
            GString *text = g_string_new(NULL);
            PangoLayout *shorter = NULL;
            for (int n = 1; n <= 120; n++) {
                g_string_append(text, parts[i]);
                if (n != 10 && n != 26 && n != 30 && n != 120) continue;
                PangoLayout *l = layout_for_family(text->str, NULL, 17, 0, style, 0, 0, 0);
                PangoRectangle box; pango_layout_get_extents(l, NULL, &box);
                check(box.width > 0);
                for (int at = 0; shorter && at < (int)strlen(parts[i]) * 10; at++) {
                    PangoRectangle was, now;
                    pango_layout_index_to_pos(shorter, at, &was);
                    pango_layout_index_to_pos(l, at, &now);
                    if (!have_ui_faces || i == 2) continue;                 /* without spaces, the letters at a cut may not kern */
                    check(was.x == now.x && was.y == now.y);
                }
                if (shorter) g_object_unref(l); else shorter = l;
            }
            g_object_unref(shorter);
            g_string_free(text, TRUE);
        }
}
/* The kept rows and the table of pairs give what going through the measured tables does. */
static void check_letter_lookups(void) {
    enum { Chars = G_N_ELEMENTS(ui_advances) };
    static const struct { gunichar c, like; } others[] = { { 0xa0, ' ' }, { 0xe9, 'e' }, { 0x164, 'T' }, { 0x1ed9, 'o' }, { 0x416, 0 }, { 0x6771, 0 }, { 0xac00, 0 }, { 0x301, 0 } };
    for (int i = 0; i < Chars; i++) {
        check(!i || ui_advances[i - 1].c < ui_advances[i].c);              /* searched by halves */
        check(ui_metrics_row(ui_advances[i].c) == i + 1);
    }
    for (unsigned i = 0; i < G_N_ELEMENTS(others); i++) {
        int row = ui_metrics_row(others[i].c);
        check(others[i].like ? row > 0 && ui_advances[row - 1].c == others[i].like : row == UIOther);
    }
    if (!have_ui_faces) return;
    struct ui_pens pens;
    ui_pens_for(&pens, 21, 700, UIText, 0);
    const double *part = pens.part, black = part[2] + part[3], thin = part[4] + part[5], display = part[1] + part[3] + part[5], regular = 1 - black;
    int wrong = 0, kerned = 0;
    for (int a = 0; a < Chars; a++)
        for (int b = 0; b < Chars; b++) {
            double want = 0;
            for (unsigned i = 0; i < G_N_ELEMENTS(ui_kerning); i++) {
                if (!g_utf8_strchr(ui_kerning[i].first, -1, ui_advances[a].c) || !g_utf8_strchr(ui_kerning[i].second, -1, ui_advances[b].c)) continue;
                const short *by = ui_kerning[i].by;
                want = ((by[0] * (1 - display) + by[1] * display) * regular + (by[2] * (1 - display) + by[3] * display) * black + by[4] * thin) * pens.size / 2048;
                kerned++;
                break;
            }
            wrong += ui_pen_kern(&pens, ui_advances[a].c, ui_advances[b].c) != want;
        }
    check(!wrong && kerned > 1000);
}
/* A font with glyphs that have no advance of their own is left alone, and so are the faces in use. */
static void check_shared_advances(void) {
    gchar *path = g_build_filename(getenv("TEST_FONT_DIR"), "AdwaitaSans-Regular.ttf", NULL), *data, *copy = NULL;
    gsize size;
    if (have_ui_faces && g_file_get_contents(path, &data, &size, NULL)) {
        unsigned length;
        unsigned char *maxp = (unsigned char *)sfnt_table((unsigned char *)data, size, "maxp", &length), *map = ui.map;
        put16(maxp + 4, (int)get16(maxp + 4) + 1);
        int fd = g_file_open_tmp("isim-shared-advances-XXXXXX.ttf", &copy, NULL);
        check(fd >= 0);
        if (fd >= 0) {
            close(fd);
            check(g_file_set_contents(copy, data, (gssize)size, NULL));
            check(!ui_faces_from(copy) && ui.map == map);
            unlink(copy);
        }
        g_free(data);
    }
    g_free(path); g_free(copy);
}
static void *take_faces(void *unused) {
    (void)unused;
    char family[128];
    for (int i = 0; i < 2 * UIBetween; i++) {
        double size = 17.125 + (i % 80) * .125;
        int weight = 400 + 100 * (i / 80);
        ui_family(size, weight, UIText, family, sizeof family);
        ui_family(size, weight, UIItalic, family, sizeof family);
    }
    return NULL;
}
/* Text of many different sizes, on several threads, takes each face once and leaves one for every weight at the designs' own
   sizes. Last: it uses up the others. */
static void check_face_slots(void) {
    if (!have_ui_faces) return;
    pthread_t threads[4];
    for (int i = 0; i < 4; i++) check(!pthread_create(&threads[i], NULL, take_faces, NULL));
    for (int i = 0; i < 4; i++) pthread_join(threads[i], NULL);
    check(ui.between[0] == UIBetween && ui.between[1] == UIItalicBetween);
    for (int kind = UIText; kind <= UIRounded; kind++)
        for (int weight = 100; weight <= 900; weight += 100)
            for (int size = 11; size <= 40; size += 29) {
                char family[128];
                int k = -1;
                sscanf(ui_family(size, weight, (UIKind)kind, family, sizeof family), "isim UI %d", &k);
                check(k >= (kind == UIItalic ? UIUpright : 0) && k < (kind == UIItalic ? UIFaces : UIUpright));
                if (k < 0 || k >= UIFaces) continue;
                check(ui.faces[k].kind == (UIKind)kind && ui.faces[k].weight == weight && ui.faces[k].size == ui_face_size(size, kind == UIRounded));
            }
    check(ui.count[0] <= UIUpright && ui.count[1] <= UIFaces - UIUpright);
    for (int i = 0; i < UIFaces; i++)
        for (int j = i < UIUpright ? 0 : UIUpright; j < i && (i < UIUpright ? i < ui.count[0] : i < UIUpright + ui.count[1]); j++)
            check(ui.faces[i].size != ui.faces[j].size || ui.faces[i].weight != ui.faces[j].weight || ui.faces[i].kind != ui.faces[j].kind);
}
int main(int argc, char **argv) {
    assert(getenv("TEST_FONT_DIR"));
    if (getenv("EXPECT_UI_FACES")) assert(have_ui_faces == atoi(getenv("EXPECT_UI_FACES")));
    check_letter_lookups();
    check_kerning_tables();
    check_shared_advances();
    check_damaged_shapes();
    check_damaged_mono();
    check_forms();
    check_curves();
    FcConfigAppFontAddDir(FcConfigGetCurrent(), (const FcChar8 *)getenv("TEST_FONT_DIR"));
    const char *examples[] = {"Won",     "Lost",    "east bay", "résumé 180",     "طريق ۱۲",
                              "Estação", "世界 27", "Øye",      "한",           "e\314\201tage",
                              "₹١٢٣",    "Café ☕", "𝄞 2026 ©", "item 220 title", "1",
                              "3",       NULL};
    for (int q = 1; q <= 3; q++) {
        px_scale = q;
        more();
        check_style_leading();
        check_drawn_again();
        check_small_letters();
        check_outline_alpha();
        check_exact_widths();
        check_many_faces();
        check_label_lines();
        check_whole_pixels();
        check_raised_kerns();
        check_serif_size();
        check_hyphens(); check_syllables(); check_line_rules(); check_broken_words(); check_odd_text(); check_exact_sizes();
        check_other_scripts();
        check_script_lines();
        check_script_heights();
        check_drawn_lines();
        check_many_features();
        for (int i = 0; examples[i]; i++)
            for (int j = 10; j <= 35; j++)
                for (int w = 400; w <= 600; w += 200)
                    examine(j, w, examples[i]);
        printf("%dx cumulative errors %d\n", q, bad);
        fflush(stdout);
    }
    check_face_slots();
    return !!bad;
}
