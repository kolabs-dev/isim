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
    double pw, ph;
    double wt = weight == 600 ? .3 : 0;
    isim_text_measure_f(text, NULL, size, wt, 16, 0, 0, &pw, &ph);
    if (pw != aw || ph != ah)
        fprintf(stderr, "Rich size mismatch %.2fpt wt%d %s: %.1f x %.1f vs %.1f x %.1f\n", size, weight,
                text, pw, ph, aw, ah);
    bad += pw != aw || ph != ah;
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

static void check_joined_text(void) {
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
}
/* The caret and hit testing agree with the line box at every alignment. */
static void check_caret_positions(void) {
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
                check(start == 0 && len == (int)strlen(words[k]));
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
}
/* Nested spans keep their own colour, family and tracking. */
static void check_mixed_spans(void) {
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
}
/* A named family inside system text measures as it does alone. */
static void check_named_families(void) {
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
}
static void check_markup_metrics(void) {
    PangoLayout *empty = layout_markup(NULL, 200, 0, 0, 0);
    check(!*pango_layout_get_text(empty));
    g_object_unref(empty);
    const char *two = "<span font_family=\"system-ui\" size=\"16384\">line one\nline two</span>";
    double w, h, w2, h2;
    isim_text_measure_markup(two, 200, 0, 0, 0, &w, &h);
    isim_text_measure_markup(two, 200, 0, 0, 3, &w2, &h2);
    check(w == w2 && h2 - h == 3);
    isim_text_measure_f("111111", NULL, 17, 0, OpticalSizing | TabularDigits, 0, 1, &w, &h);
    isim_text_measure_f("888888", NULL, 17, 0, OpticalSizing | TabularDigits, 0, 1, &w2, &h2);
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
}
/* On iPhone, f and t stay side by side, accented or not. They separate by at most
   .005 em in semibold and twice that in black. The other pairs kern. */
static void check_ft_pairs(void) {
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
}
/* Tracking on the prefix survives a change of script or a single composed emoji. */
static void check_prefix_tracking(void) {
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
}
/* Repeated pairs in a paragraph should not each create another shaping run. */
static void check_repeated_pairs(void) {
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
}
static PangoLayout *balanced_label(const char *text, int width) {
    return layout_for_family(text, NULL, 15, 0, OpticalSizing | BalanceLabel, width, 0, 1);
}
static void check_balanced_labels(void) {
    /* a label's last lines are balanced in each of its paragraphs */
    const char *sentence = "Platform 3 opens ten minutes before the train leaves.", *first = "New.\n";
    char paragraphs[128];
    snprintf(paragraphs, sizeof paragraphs, "%s%s", first, sentence);
    int balanced = 0;
    for (int width = 200; width < 400; width += 5) {
        PangoLayout *alone = balanced_label(sentence, width);
        PangoLayout *second = balanced_label(paragraphs, width);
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
            PangoLayout *label = balanced_label(ends[i], width);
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
        PangoLayout *label = balanced_label(wide, width);
        if (width == 60) missing = pango_layout_get_unknown_glyphs_count(label);
        if (pango_layout_get_line_count(label) == 2) {
            int letters = pango_layout_get_line_readonly(label, 1)->length / 3;
            check(letters > 1);
            moved += letters < 4;
        }
        g_object_unref(label);
    }
    if (!missing) check(moved);  /* the widths of missing-glyph boxes vary by host */
}
static double logical_width(PangoLayout *l) {
    PangoRectangle box;
    pango_layout_get_extents(l, NULL, &box);
    return (double)box.width / PANGO_SCALE;
}
/* Wrapping and ellipsizing thresholds with both negative and positive letter spacing. */
static void check_tracked_limits(void) {
    const char *neg = "From the harbour, follow the path towards the";
    PangoLayout *l = layout_for_family(neg, NULL, 21, 0, OpticalSizing, 0, 0, 0);
    double exact = logical_width(l) + end_spacing(l);
    check(end_spacing(l) < -0.1);
    g_object_unref(l);

    /* Just below exact width (still within |end_spacing|): must wrap and ellipsize. */
    l = layout_for_family(neg, NULL, 21, 0, OpticalSizing, exact - 0.05, 0, 0);
    check(pango_layout_get_line_count(l) == 2);
    g_object_unref(l);
    l = layout_for_family(neg, NULL, 21, 0, OpticalSizing, exact - 0.05, 1, 0);
    check(pango_layout_is_ellipsized(l));
    g_object_unref(l);
    /* At exact width: must stay on one line. */
    l = layout_for_family(neg, NULL, 21, 0, OpticalSizing, exact + 0.02, 0, 0);
    check(pango_layout_get_line_count(l) == 1 && !pango_layout_is_ellipsized(l));
    g_object_unref(l);

    /* Positive tracking in markup: multi-line paragraph must not prematurely wrap line 0. */
#define TRACKED(text) "<span font_family=\"system-ui\" size=\"17408\" letter_spacing=\"2048\">" text "</span>"
    const char *pos_line = TRACKED("one two three");
    const char *pos_para = TRACKED("one two three four five six seven eight nine");
    l = layout_markup(pos_line, 0, 0, 0, 0);
    exact = logical_width(l) + end_spacing(l);
    check(end_spacing(l) > 1.0);
    g_object_unref(l);
    l = layout_markup(pos_line, 49, 1, 0, 0);
    check(pango_layout_is_ellipsized(l));
    check(optical_width(l, logical_width(l), 49, NULL, 0) <= 49);
    g_object_unref(l);
    /* Measuring a truncated label must leave room for its first line when it is laid out again. */
    for (int k = 400; k <= 600; k++) {
        double offered = k / 4.;
        PangoLayout *two = layout_markup(pos_para, offered, 2, 0, 0);
        if (pango_layout_is_ellipsized(two) && pango_layout_get_line_count(two) == 2) {
            double measured = optical_width(two, logical_width(two), offered, NULL, 0);
            PangoLayout *again = layout_markup(pos_para, measured, 2, 0, 0);
            check(measured <= offered);
            check(pango_layout_get_line_readonly(again, 0)->length == pango_layout_get_line_readonly(two, 0)->length);
            g_object_unref(again);
        }
        g_object_unref(two);
    }
    l = layout_markup("a\n" TRACKED("one two three") "\nb", 0, 0, 0, 0);
#undef TRACKED
    check(optical_width(l, logical_width(l), 0, NULL, 0) == pixels_up(exact));
    g_object_unref(l);
    l = layout_markup(pos_para, exact + 0.1, 0, 0, 0);
    check(pango_layout_get_line_readonly(l, 0)->length >= (int)strlen("one two three"));
    g_object_unref(l);
    l = layout_markup(pos_line, exact - 0.1, 0, 0, 0);
    check(pango_layout_get_line_count(l) == 2);
    g_object_unref(l);
}

/* the size of 17 pt system text offered a width, or as much as it needs if that is 0 */
struct body_size { double w, h; };
static struct body_size measure_body(const char *text, double offered) {
    struct body_size size;
    isim_text_measure_f(text, NULL, 17, 0, OpticalSizing, offered, 0, &size.w, &size.h);
    return size;
}
static void check_break_space(void) {
    /* The break space hangs on the left of an RTL line. Wrapping two identical words
       takes the width of one and does not change when measured at that width. */
    static const char *words[] = { "مرحبا", "שלום" };
    for (unsigned i = 0; i < G_N_ELEMENTS(words); i++) {
        char pair[64];
        snprintf(pair, sizeof pair, "%s %s", words[i], words[i]);
        struct body_size one = measure_body(words[i], 0);
        struct body_size wrapped = measure_body(pair, one.w * 1.5);
        check(wrapped.w == one.w && wrapped.h > one.h);
        struct body_size again = measure_body(pair, wrapped.w);
        check(again.w == wrapped.w && again.h == wrapped.h);
    }

    /* Left-to-right soft-wrapped lines include trailing break space in measured width (clamped to maxw),
       while hard newlines do not, and re-measuring at the returned width is idempotent. */
    const char *phrase = "Walk past the old lighthouse and turn left just after the bridge.";
    struct body_size bare = measure_body("Walk past the old lighthouse and turn left", 0);
    struct body_size spaced = measure_body("Walk past the old lighthouse and turn left ", 0);
    check(spaced.w > bare.w + 3.0);

    /* Room for the trailing space (not enough for "just"): width matches line 0 + space. */
    struct body_size broken = measure_body(phrase, spaced.w + 10);
    check(broken.w == spaced.w && broken.h > bare.h);
    /* Re-measuring at the returned width keeps the same size. */
    struct body_size again = measure_body(phrase, broken.w);
    check(again.w == broken.w && again.h == broken.h);

    /* Tighter than line 0 + space, wider than line 0: does not wrap "left", clamps width to maxw. */
    double room = floor((bare.w + 1.5) * px_scale) / px_scale;
    struct body_size tight = measure_body(phrase, room);
    check(tight.w == pixels_up(room) && tight.h == broken.h);

    /* Markup parity on wrapped trailing space. */
    char markup[256];
    double w, h;
    snprintf(markup, sizeof markup, "<span font_family=\"system-ui\" size=\"17408\">%s</span>", phrase);
    isim_text_measure_markup(markup, spaced.w + 10, 0, 0, 0, &w, &h);
    check(w == broken.w && h == broken.h);

    /* Hard newline without soft wrap adds no trailing space. */
    check(measure_body("First line\nSecond longer line", 400).w == measure_body("Second longer line", 0).w);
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
/* The outline of the first glyph of a text, in Pango units */
static struct outline glyph_outline(const char *text, const char *family, double size, double weight, int style) {
    PangoLayout *l = layout_for_family(text, family, size, weight, style, 0, 0, 0);
    PangoGlyphItem *run = pango_layout_get_line_readonly(l, 0)->runs->data;
    struct outline o = { 0 };
    letter_outline(&o, run->item->analysis.font, run->glyphs->glyphs[0].glyph, NULL, 0);
    g_object_unref(l);
    return o;
}
/* the extremes of an outline's points: left, bottom, right, top */
static void outline_box(const struct outline *o, double box[4]) {
    box[0] = box[1] = HUGE_VAL;
    box[2] = box[3] = -HUGE_VAL;
    for (int i = 0; i < o->points; i++) {
        box[0] = fmin(box[0], o->at[i].x); box[1] = fmin(box[1], o->at[i].y);
        box[2] = fmax(box[2], o->at[i].x); box[3] = fmax(box[3], o->at[i].y);
    }
}
/* the ink of the first glyph of a system text, with that many pixels to the point */
static struct mask *glyph_mask(const char *text, double size, double weight, int style, double px) {
    PangoLayout *l = layout_for_family(text, NULL, size, weight, style, 0, 1, 0);
    PangoGlyphItem *run = pango_layout_get_line_readonly(l, 0)->runs->data;
    struct mask *m = letter_mask(run->item->analysis.font, run->glyphs->glyphs[0].glyph, NULL, 0, px, 0);
    g_object_unref(l);
    return m;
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
/* A flat terminal straddling the contour end and its opposite edge each move along both slopes.
   A curved top keeps its overshoot, and the inner edge of a thin bar must not collapse onto the cap line. */
static void check_stem_ends(void) {
    double regular[6], part[6];
    ui_designs(17, 400, UIText, regular);
    FT_Vector points[] = { { 100, 8 }, { 452, 1416 }, { 652, 1416 }, { 300, 8 } };
    unsigned char tags[] = { FT_CURVE_TAG_ON, FT_CURVE_TAG_ON, FT_CURVE_TAG_ON, FT_CURVE_TAG_ON };
    unsigned short end = 3;
    struct outline o = { .points = 4, .contours = 1, .at = points, .tag = tags, .end = &end };
    align_stems(&o, 0, 1, 17, regular);
    check(points[0].y == 0 && points[3].y == 0 && points[0].x == 98 && points[3].x == 298);
    check(points[1].y == 1443 && points[2].y == 1443 && points[1].x == 459 && points[2].x == 659);
    FT_Vector stem[] = { { 0, 0 }, { 0, 1080 }, { 200, 1080 }, { 200, 0 } };
    o.at = stem;
    ui_designs(17, 600, UIText, part);
    align_stems(&o, 1, 1, 17, part);
    check(stem[1].y == 1093 && stem[2].y == 1093);
    ui_designs(28, 700, UIText, part);
    align_stems(&o, 1, 1, 28, part);
    check(stem[1].y == 1072 && stem[2].y == 1072);
    FT_Vector bar[] = { { 0, 1400 }, { 0, 1448 }, { 300, 1448 }, { 300, 1400 } };
    o.at = bar;
    align_stems(&o, 0, 1, 17, regular);
    check(bar[0].y == 1400 && bar[3].y == 1400 && bar[1].y == 1443 && bar[2].y == 1443);
    bar[0].y = bar[3].y = 1200;
    bar[1].y = bar[2].y = 1450;
    align_stems(&o, 1, 1, 17, regular);
    check(bar[1].y == 1450 && bar[2].y == 1450);   /* detached accent */
    tags[1] = tags[2] = FT_CURVE_TAG_CONIC;
    bar[1].y = bar[2].y = 1476;
    align_stems(&o, 0, 1, 17, regular);
    check(bar[1].y == 1476 && bar[2].y == 1476);
}
/* A crossbar interrupts one side of each stem. Trim once, preserve the axes and
   the height, and do not narrow the space between the stems. */
static void check_cap_stems(void) {
    FT_Vector points[] = {
        { 0, 0 }, { 0, 1443 }, { 186, 1443 }, { 186, 800 }, { 810, 800 }, { 810, 1443 },
        { 1000, 1443 }, { 1000, 0 }, { 810, 0 }, { 810, 650 }, { 186, 650 }, { 186, 0 }
    };
    unsigned char tags[G_N_ELEMENTS(points)];
    memset(tags, FT_CURVE_TAG_ON, sizeof tags);
    unsigned short end = G_N_ELEMENTS(points) - 1;
    struct outline o = { .points = G_N_ELEMENTS(points), .contours = 1, .at = points, .tag = tags, .end = &end };
    double part[6];
    ui_designs(17, 400, UIText, part);
    trim_cap_stems(&o, 1, part);
    check(points[0].x == 3 && points[1].x == 3 && points[2].x == 183 && points[3].x == 183);
    check(points[10].x == 183 && points[11].x == 183 && points[10].y == 650 && points[3].y == 800);
    check(points[4].x == 810 && points[6].x == 1000);                  /* broader stroke, by design */

    /* At both optical sizes and between them the common width varies only with weight. */
    const struct { int weight; double width; } stems[] = { { 100, 50.5 }, { 400, 180 }, { 550, 241 }, { 700, 302 }, { 900, 424 } };
    end = 3; o.points = 4;
    for (unsigned i = 0; i < G_N_ELEMENTS(stems); i++) for (int size = 16; size <= 28; size += 6) {
        FT_Pos wide = lround(stems[i].width * 103);
        FT_Vector bar[] = { { 0, 0 }, { 0, 144300 }, { wide, 144300 }, { wide, 0 } };
        o.at = bar;
        ui_designs(size, stems[i].weight, UIText, part);
        trim_cap_stems(&o, 100, part);
        check(fabs(bar[2].x - bar[1].x - 100 * stems[i].width) < 2);
        check(bar[2].x + bar[1].x == wide && bar[2].y == 144300);
        ui_designs(size, 900, UIText, part);
        trim_cap_stems(&o, 100, part);                            /* leave narrower stems */
        check(fabs(bar[2].x - bar[1].x - 100 * stems[i].width) < 2);
    }
    if (!have_ui_faces) return;
    measure_context();
    struct mask *m = glyph_mask("I", 17, 0, OpticalSizing, 4);
    double width = 0;
    for (int i = 0; i < m->w; i++) width += m->px[(m->h / 2) * m->w + i] / 255.;
    check(fabs(width * 2048 / (17 * 4) - 180) < 1);
    g_free(m);
}
/* Straight strokes go to the system font's places. Synthetic letters check the shared thickness, that points along a
   side and tangent controls follow it, that diagonals keep their slope, and that anything unexpected is left alone. */
static void check_fitted_strokes(void) {
    double part[6];
    ui_designs(17, 400, UIText, part);
    /* an l, 3 units off and 6 too thin, with a control on its right side */
    FT_Vector bar[] = { { 175, 0 }, { 175, 1500 }, { 343, 1500 }, { 343, 700 }, { 343, 0 } };
    unsigned char tags[] = { FT_CURVE_TAG_ON, FT_CURVE_TAG_ON, FT_CURVE_TAG_ON, FT_CURVE_TAG_ON, FT_CURVE_TAG_ON };
    unsigned short end = 4;
    struct outline o = { .points = 5, .contours = 1, .at = bar, .tag = tags, .end = &end };
    check(fit_strokes(&o, ui_stems, G_N_ELEMENTS(ui_stems), 0, 'l', 1, part));
    check(bar[0].x == 172 && bar[1].x == 172 && bar[2].x == 346 && bar[3].x == 346 && bar[4].x == 346 && bar[1].y == 1500 && bar[3].y == 700);
    fit_strokes(&o, ui_stems, G_N_ELEMENTS(ui_stems), 0, 'l', 1, part);                        /* once is enough */
    check(bar[0].x == 172 && bar[4].x == 346);
    check(!fit_strokes(&o, ui_stems, G_N_ELEMENTS(ui_stems), 0, 'o', 1, part));                /* no straight strokes */
    check(!fit_strokes(&o, ui_stems, G_N_ELEMENTS(ui_stems), 0, 0x142, 1, part));
    for (int i = 0; i < 5; i++) bar[i].x += 60;                                               /* another design */
    check(!fit_strokes(&o, ui_stems, G_N_ELEMENTS(ui_stems), 0, 'l', 1, part) && bar[0].x == 232 && bar[4].x == 406);
    double thin[6];
    ui_designs(17, 300, UIText, thin);
    for (int i = 0; i < 5; i++) bar[i].x -= 57;
    check(!fit_strokes(&o, ui_stems, G_N_ELEMENTS(ui_stems), 0, 'l', 1, thin) && bar[0].x == 175);

    /* the bar of an A between two diagonals: its ends slide along them */
    FT_Vector cross[] = { { 100, 400 }, { 140, 560 }, { 860, 560 }, { 900, 400 }, { 1000, 0 }, { 0, 0 } };
    unsigned char on[] = { FT_CURVE_TAG_ON, FT_CURVE_TAG_ON, FT_CURVE_TAG_ON, FT_CURVE_TAG_ON, FT_CURVE_TAG_ON, FT_CURVE_TAG_ON };
    end = 5;
    o = (struct outline){ .points = 6, .contours = 1, .at = cross, .tag = on, .end = &end };
    double top = fitted_side(&o, 1, 1, 566, 24, 100);
    check(top == 560);
    move_side(&o, 1, 560, 566);
    check(cross[1].y == 566 && cross[2].y == 566 && abs((int)cross[1].x - 142) <= 1 && abs((int)cross[2].x - 858) <= 1);

    /* a dot is resized about its centre; a square one stays */
    FT_Vector dot[] = { { 304, 0 }, { 184, 0 }, { 184, 120 }, { 184, 240 }, { 304, 240 }, { 424, 240 }, { 424, 120 }, { 424, 0 } };
    unsigned char round[] = { FT_CURVE_TAG_ON, FT_CURVE_TAG_CONIC, FT_CURVE_TAG_ON, FT_CURVE_TAG_CONIC, FT_CURVE_TAG_ON, FT_CURVE_TAG_CONIC, FT_CURVE_TAG_ON, FT_CURVE_TAG_CONIC };
    end = 7;
    o = (struct outline){ .points = 8, .contours = 1, .at = dot, .tag = round, .end = &end };
    fit_dot(&o, '.', 1, part);
    check(labs(dot[6].x - dot[2].x - 257) <= 1 && labs(dot[4].y - dot[0].y - 257) <= 1 && labs(dot[6].x + dot[2].x - 608) <= 1);
    FT_Vector square[] = { { 184, 0 }, { 184, 240 }, { 424, 240 }, { 424, 0 } };
    end = 3;
    o = (struct outline){ .points = 4, .contours = 1, .at = square, .tag = on, .end = &end };
    fit_dot(&o, '.', 1, part);
    check(square[0].x == 184 && square[2].y == 240);

    /* The bundled face as drawn: both stems of an n and an H, at a text and a display size and in semibold. */
    if (!have_ui_faces) return;
    measure_context();
    static const struct { const char *text; int size; double weight, first, last, thick; } drawn[] = {
        { "n", 17, 0, 249, 956, 174 }, { "n", 28, 0, 200, 884, 174 }, { "H", 17, 0, 274, 1246, 180 },
        { "H", 17, .3, 307, 1266, 257 }, { "l", 17, .3, 286, 286, 249 },
    };
    for (unsigned i = 0; i < G_N_ELEMENTS(drawn); i++) {
        struct mask *m = glyph_mask(drawn[i].text, drawn[i].size, drawn[i].weight, OpticalSizing, 2048. / drawn[i].size / 4);
        assert(m && m->h > 0);
        double ink[2] = { 0 }, at[2] = { 0 };
        const unsigned char *line = m->px + (size_t)(m->h * .8) * m->w;
        for (int x = 0, n = 0, inside = 0; x < m->w && n < 2; x++) {
            if (line[x]) { ink[n] += line[x] / 255.; at[n] += (m->x + x + .5) * line[x] / 255.; inside = 1; }
            if (inside && (!line[x] || x == m->w - 1)) { n++; inside = 0; }
        }
        int two = ink[1] > 0;
        check(fabs(4 * ink[0] - drawn[i].thick) < 1.5 && fabs(4 * at[0] / ink[0] - drawn[i].first) < 1.5);
        check(fabs(4 * ink[two] - drawn[i].thick) < 1.5 && fabs(4 * at[two] / ink[two] - drawn[i].last) < 1.5);
        g_free(m);
    }
}
static struct outline test_outline(const char *text, const char *family, int weight, int style) {
    return glyph_outline(text, family, 17, uifont_weight(weight), OpticalSizing | style);
}
/* Compare the points themselves. Measuring the advance or a loose bounding
   box would miss a change to the counter inside a letter. */
static int curve_changes(const char *text, const char *family, int weight, int style) {
    int saved = ui.graded;
    ui.graded = 0;
    struct outline before = test_outline(text, family, weight, style);
    ui.graded = saved;
    struct outline after = test_outline(text, family, weight, style);
    check(before.points > 0 && before.points == after.points && before.contours == after.contours);
    int changed = before.points == after.points && before.points && memcmp(before.at, after.at, before.points * sizeof *before.at);
    outline_free(&before);
    outline_free(&after);
    return changed;
}
static void check_curve_fitting(void) {
    /* A split vertical edge wraps around the contour seam and ends at a control. */
    FT_Vector points[] = { { 0, 10 }, { 0, 20 }, { 0, 30 }, { 20, 30 }, { 20, 0 }, { 0, 0 } };
    FT_Vector by[] = { { 4, 0 }, { 8, 0 }, { -6, 0 }, { 9, 0 }, { 9, 0 }, { 0, 0 } };
    unsigned char tags[] = { FT_CURVE_TAG_ON, FT_CURVE_TAG_ON, FT_CURVE_TAG_CONIC, FT_CURVE_TAG_ON, FT_CURVE_TAG_ON, FT_CURVE_TAG_ON };
    unsigned short end = 5;
    struct outline o = { .points = 6, .contours = 1, .at = points, .tag = tags, .end = &end };
    keep_straight(&o, by, 0, 5, 0);
    check(by[5].x == 4 && by[0].x == 4 && by[1].x == 4 && by[2].x == 4 && by[3].x == 9);
    /* A short cut between two curves retains its direction even if the
       proposed shifts would exchange its endpoints. */
    by[0].y = 8; by[1].y = -8;
    keep_straight(&o, by, 0, 5, 1);
    check(by[0].y == by[1].y);
    struct ui_normal zero = left_normal(points[0], points[0]), up = left_normal(points[0], points[1]);
    check(zero.x == 0 && zero.y == 0 && up.x == -1 && up.y == 0);
    /* A shoulder adjustment bows the sides without moving the extrema. */
    const double shoulder[12] = { [3] = 8 };
    check(curve_shift(shoulder, .5, 0, 0) == 3 && curve_shift(shoulder, -1, 0, 0) == 0);
    /* Even out-of-range coefficients must leave the move bounded on both axes. */
    struct ui_curve extreme = { .by = { { { 240 }, { -240 } } } };
    double part[6] = { 1 };
    fit_curves(&o, &extreme, 1, part);
    check(points[0].x == StrokeReach && points[0].y == 10 - StrokeReach);
    /* Smooth quadratic join and a deliberate corner with the same controls. */
    FT_Vector bend[] = { { 0, 0 }, { 20, 20 }, { 40, 40 }, { 40, 0 } };
    FT_Vector delta[] = { { 0, 0 }, { 9, 0 }, { 4, 2 }, { 7, 8 } };
    unsigned char conic[] = { FT_CURVE_TAG_CONIC, FT_CURVE_TAG_ON, FT_CURVE_TAG_CONIC, FT_CURVE_TAG_ON };
    struct outline join = { .points = 4, .at = bend, .tag = conic };
    keep_tangents(&join, delta, 0, 3);
    check(delta[1].x == 2 && delta[1].y == 1 && delta[3].x == 7 && delta[3].y == 8);

    if (!have_ui_faces) return;
    measure_context();
    check(ui.graded);
    for (int style = 0; style <= Italic; style += Italic) {
        for (const char *s = "028AOSabcdegkmoprstuvw"; *s; s++) {
            char letter[] = { *s, 0 };
            check(curve_changes(letter, NULL, 400, style));
            if (g_ascii_isdigit(*s)) check(curve_changes(letter, NULL, 400, style | TabularDigits));
        }
        check(curve_changes("t", NULL, 700, style));
        check(!curve_changes("é", NULL, 400, style) && !curve_changes("ö", NULL, 400, style));
        check(!curve_changes("о", NULL, 400, style));  /* Cyrillic o */
        check(!curve_changes("o", "\037system-ui wdth=750", 400, style));
        check(!curve_changes("o", "\037system-ui wdth=1250", 400, style));
        check(!curve_changes("t", NULL, 100, style) && !curve_changes("t", NULL, 200, style));
        check(!curve_changes("t", NULL, 900, style));
    }
    check(!curve_changes("o", NULL, 400, RoundedDesign));
    /* These letters keep the full shear. After removing it, only the
       bearing may change, including at the straight-to-curve joins. */
    for (const char *c = "mt"; *c; c++) {
        char letter[] = { *c, 0 };
        struct outline a = test_outline(letter, NULL, 700, 0), b = test_outline(letter, NULL, 700, Italic);
        check(a.points > 0 && a.points == b.points);
        double lo = HUGE_VAL, hi = -HUGE_VAL;
        for (int i = 0; i < a.points && i < b.points; i++) {
            double x = b.at[i].x - UISlant * b.at[i].y - a.at[i].x;
            lo = fmin(lo, x); hi = fmax(hi, x);
        }
        check(hi - lo < 17 * PANGO_SCALE / 1024.);
        outline_free(&a);
        outline_free(&b);
    }
}
/* The forms iOS uses: text stays as typed next to capitals and digits, except for a raised colon; the middle dot is low
   and the bullet a larger one; the italic is slanted upright text; the "l" is a plain bar; and the monospaced font has a
   slashed zero, a 1 with a foot, an open 4 and round dots. */
static void check_forms(void) {
    if (!have_ui_faces) return;
    measure_context();
    /* In the bundled face the ascender rises above the caps at text sizes and meets them at display sizes. */
    static const struct { const char *text; int size, bottom, top; } stems[] = {
        { "l", 17, 0, 1506 }, { "l", 22, 0, 1473 }, { "l", 28, 0, 1443 },
        { "H", 28, 0, 1443 }, { "x", 17, 0, 1078 }, { "p", 17, -360, 1095 },
    };
    for (int style = OpticalSizing; style <= (OpticalSizing | Italic); style += Italic)
        for (unsigned i = 0; i < G_N_ELEMENTS(stems); i++) {
            struct outline o = glyph_outline(stems[i].text, NULL, stems[i].size, 0, style);
            double unit = stems[i].size * PANGO_SCALE / 2048., box[4];
            outline_box(&o, box);
            check(fabs(box[1] / unit - stems[i].bottom) < 1 && fabs(box[3] / unit - stems[i].top) < 2);
            outline_free(&o);
        }
    /* The ink and the advance are independent. Measure the outside of each bowl at the text
       and display designs, in 1/2048 em. The regular lowercase o narrows at display sizes. */
    static const struct { const char *text; int size, weight, width; } bowls[] = {
        { "o", 17, 400, 993 }, { "o", 28, 400, 961 }, { "O", 17, 400, 1320 },
        { "O", 17, 600, 1360 }, { "o", 28, 700, 1061 }, { "0", 17, 400, 1018 },
    };
    for (unsigned i = 0; i < G_N_ELEMENTS(bowls); i++) {
        int size = bowls[i].size;
        struct outline o = glyph_outline(bowls[i].text, NULL, size, uifont_weight(bowls[i].weight), OpticalSizing);
        double box[4];
        outline_box(&o, box);
        check(fabs((box[2] - box[0]) * 2048 / (size * PANGO_SCALE) - bowls[i].width) < 5);
        outline_free(&o);
    }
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
    /* The round figures stay centred in their cells at both weight extremes.
       In display sizes the 6 and 9 have small opposite optical offsets. */
    for (int size = 17; size <= 28; size += 11)
        for (int weight = 100; weight <= 900; weight += 100)
            for (int style = OpticalSizing; style <= (OpticalSizing | TabularDigits); style += TabularDigits) {
                double centre[4];
                for (int i = 0; i < 4; i++) {
                    char digit[] = { "0689"[i], 0 };
                    PangoLayout *l = layout_for_family(digit, NULL, size, uifont_weight(weight), style, 0, 0, 0);
                    PangoRectangle ink, box;
                    pango_layout_get_extents(l, &ink, &box);
                    centre[i] = (ink.x + .5 * (ink.width - box.width)) / PANGO_SCALE / size;
                    g_object_unref(l);
                }
                check(fabs(centre[0]) < .001 && fabs(centre[2]) < .001);
                check(fabs(centre[1] + centre[3]) < .002 && fabs(centre[1]) < .007);
                if (size == 28 && weight == 400) check(centre[1] < -.004 && centre[3] > .004);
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
    check(shaped("1", OpticalSizing | Monospaced, 0, 0, NULL) && shaped("8", OpticalSizing | Monospaced, 0, 0, NULL));
    /* The strokes a row crosses at some heights in ems. The 0 is slashed and
       the 4 is open. The 2 curls down at its tip. */
    static const struct { const char *text; double up; int strokes; } rows[] = {
        { "0", .35, 3 }, { "2", .4, 1 }, { "2", .52, 2 }, { "4", .1, 1 }, { "4", .35, 2 }, { "4", .5, 1 },
        { "6", .2, 2 }, { "6", .55, 1 }, { "8", .2, 2 }, { "8", .53, 2 }, { "9", .15, 1 }, { "9", .5, 2 },
    };
    for (int heavy = 0; heavy < 2; heavy++) {
        double box[4], tall[4], left, right;
        const int style = OpticalSizing | Monospaced;
        const double weight = heavy ? .4 : 0;
        for (unsigned i = 0; i < G_N_ELEMENTS(rows); i++) {
            int strokes = mono_ink(rows[i].text, weight, rows[i].up, NULL, NULL);
            if (strokes == rows[i].strokes) continue;
            fprintf(stderr, "Monospaced %s at %.2f em, weight %.1f: %d strokes, expected %d\n",
                    rows[i].text, rows[i].up, weight, strokes, rows[i].strokes);
            bad++;
        }
        ink_box("0", style, weight, tall);
        check(fabs(tall[3] - tall[1] - .735) < .03);
        check(mono_ink("1", weight, .04, &left, &right) == 1 && right - left > .4 && mono_ink("1", weight, .4, &left, &right) == 1 && right - left < .16);
        /* The 3 reaches back past the centre, and the 5 has a sloping spine.
           The two bowls of the 8 meet in a waist narrower than either loop. */
        check(mono_ink("3", weight, .36, &left, &right) == 1 && left < .74 && right > .88);
        double lower, upper;
        mono_ink("5", weight, .36, &lower, NULL);
        mono_ink("5", weight, .58, &upper, NULL);
        check(upper > lower);
        check(mono_ink("8", weight, .37, &left, &right) == 1 && right - left < .35);
        /* Rotating the 6 into a 9 should preserve the centre of their common cell. */
        ink_box("6", style, weight, tall);
        ink_box("9", style, weight, box);
        check(fabs(tall[0] + box[2] - .618) < .005 && fabs(tall[2] + box[0] - .618) < .005);
        ink_box(".", style, weight, box);
        check(fabs((box[2] - box[0]) / (box[3] - box[1]) - 1) < .06 && box[2] - box[0] > .15);
        ink_box(",", style, weight, box);
        check(box[1] < -.13 && box[3] > .1);
    }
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
/* Increasing the glyph count leaves the final glyph without its own advance.
   Loading that copy must fail without changing the faces already in use. */
static void check_shared_advances(gchar *data, gsize size) {
    unsigned length;
    unsigned char *maxp = (unsigned char *)sfnt_table((unsigned char *)data, size, "maxp", &length);
    if (!maxp || length < 6) {
        fputs("Missing or short maxp table in the test font\n", stderr);
        exit(EXIT_FAILURE);
    }
    unsigned char *map = ui.map;
    put16(maxp + 4, get16(maxp + 4) + 1);
    gchar *copy = NULL;
    int fd = g_file_open_tmp("isim-shared-advances-XXXXXX.ttf", &copy, NULL);
    check(fd >= 0);
    if (fd >= 0) {
        close(fd);
        check(g_file_set_contents(copy, data, (gssize)size, NULL));
        check(!ui_faces_from(copy) && ui.map == map);
        unlink(copy);
    }
    g_free(copy);
}
/* Find the directory entry before shortening a copy of a bundled font table. */
static unsigned fixture_entry(const char *data, gsize size, const char *tag, unsigned *length) {
    const unsigned char *font = (const unsigned char *)data;
    if (sfnt_table(font, size, tag, length)) {
        unsigned end = 12 + 16 * get16(font + 4);
        for (unsigned at = 12; at < end; at += 16)
            if (!memcmp(data + at, tag, 4)) return at;
    }
    fprintf(stderr, "Missing or invalid %.4s table in the test font\n", tag);
    exit(EXIT_FAILURE);
}
/* Damaged outlines and variations: whatever the tables say, nothing outside of them is read or written. */
static void check_damaged_shapes(void) {
    gchar *path = g_build_filename(getenv("TEST_FONT_DIR"), "AdwaitaSans-Regular.ttf", NULL), *data;
    gsize size;
    if (!g_file_get_contents(path, &data, &size, NULL)) { g_free(path); return; }
    g_free(path);
    FT_Library lib; FT_Face face;
    unsigned ids[UIShapes] = { 0 };
    if (FT_Init_FreeType(&lib) || FT_New_Memory_Face(lib, (FT_Byte *)data, (FT_Long)size, 0, &face)) {
        fputs("FreeType could not load the Adwaita Sans test font\n", stderr);
        exit(EXIT_FAILURE);
    }
    unsigned head_length = 0;
    unsigned char *head = (unsigned char *)sfnt_table((const unsigned char *)data, size, "head", &head_length);
    check(ui_curve_source(head, head_length) && !ui_curve_source(head, 11));
    if (head && head_length >= 12) {
        head[8] ^= 1;  /* another font revision or repack must disable the curve table */
        check(!ui_curve_source(head, head_length));
        head[8] ^= 1;
    }
    ids[UIOne] = FT_Get_Char_Index(face, '1'); ids[UIDot] = FT_Get_Char_Index(face, 0xb7); ids[UIBullet] = FT_Get_Char_Index(face, 0x2022);
    ids[UITabularOne] = FT_Get_Name_Index(face, "one.tf"); ids[UITabularZero] = FT_Get_Name_Index(face, "zero.tf");
    FT_Done_Face(face); FT_Done_FreeType(lib);
    static const char *const tags[] = { "glyf", "loca", "gvar", "head" };
    for (unsigned t = 0; t < G_N_ELEMENTS(tags); t++) {
        unsigned length, at = fixture_entry(data, size, tags[t], &length);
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
    if (have_ui_faces) check_shared_advances(data, size); /* modifies the font in place */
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
            unsigned length, at = fixture_entry(data, size, tags[t], &length);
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

static int line_tops(cairo_surface_t *s, int *tops, int max_lines) {
    cairo_surface_flush(s);
    int n = 0, inked = 0;
    for (int y = 0; y < cairo_image_surface_get_height(s); y++) {
        const uint32_t *row = (const uint32_t *)(void *)(cairo_image_surface_get_data(s) + y * cairo_image_surface_get_stride(s));
        int ink = 0;
        for (int x = 0; x < cairo_image_surface_get_width(s); x++) ink |= row[x] >> 24 > 100;
        if (ink && !inked && n < max_lines) tops[n++] = y;
        inked = ink;
    }
    return n;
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
        int tops[8], n = line_tops(s, tops, 8);
        check(n == 4);
        for (int k = 1; k < n; k++) check(tops[k] - tops[0] == (int)lround(k * pitch * px_scale));
        cairo_destroy(c);
        cairo_surface_destroy(s);
    }
}
/* Plain labels keep the outer baselines of the drawing primitive and
   divide the intervening pixels evenly, including half-pixel ties. */
static void check_label_pitch(void) {
    const struct { const char *text; int count; double size; int extra; } cases[] = {
        { "H\nH", 2, 19, 0 }, { "H H H", 3, 17, 0 }, { "H\nH\nH", 3, 15, 0 },
        { "H\nH\nH\nH", 4, 14.5, 0 }, { "H H H H H", 5, 18, 0 }, { "H\nH\nH\nH\nH\nH", 6, 23.25, 0 },
        /* SwiftUI and explicit leading retain their own pitch. */
        { "H\nH\nH", 3, 17, Hyphenates }, { "H\nH\nH\nH", 4, 16, 26 * 512 }, { "H\nH\nH\nH", 4, 19, -84 * 512 }
    };
    const double black[4] = { 0, 0, 0, 1 };
    cairo_t *was = thread_cr;
    for (unsigned i = 0; i < G_N_ELEMENTS(cases); i++) {
        const char *text = cases[i].text;
        int gaps = cases[i].count - 1, style = OpticalSizing | cases[i].extra;
        double size = cases[i].size, w, h;
        isim_text_measure_f(text, NULL, size, 0, style, size, 0, &w, &h);
        for (int fractional = 0; fractional <= 1; fractional++) {
            double room = h + (fractional ? 3.5 : 4) / px_scale;
            int tops[2][8], counts[2];
            for (int label = 0; label <= 1; label++) {
                cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (int)ceil(size * px_scale), (int)ceil(room * px_scale));
                thread_cr = cairo_create(s);
                cairo_scale(cr, px_scale, px_scale);
                isim_text_draw_box(text, (double[4]){ 0, 0, size, room }, size, 0, style | (label ? BalanceLabel : 0), 0, 0, black);
                counts[label] = line_tops(s, tops[label], 8);
                cairo_destroy(thread_cr); thread_cr = was;
                cairo_surface_destroy(s);
            }
            check(counts[0] == gaps + 1 && counts[1] == gaps + 1);
            if (counts[0] != gaps + 1 || counts[1] != gaps + 1) continue;
            check(tops[1][0] == tops[0][0] && tops[1][gaps] == tops[0][gaps]);
            int span = tops[0][gaps] - tops[0][0];
            for (int k = 1; k <= gaps; k++) {
                int want = tops[0][0] + (span * k + gaps / 2) / gaps;
                check(tops[1][k] > tops[1][k - 1]);
                if (cases[i].extra) check(tops[1][k] == tops[0][k]);
                else check(abs(tops[1][k] - want) <= fractional);
            }
        }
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
        snap_glyphs(line, 2.4, 0, style_pens(&pens, sizes[i], 400, OpticalSizing, 0) ? &pens : NULL);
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
/* Each ASCII glyph in the system monospaced face advances one cell. In drawing, a pen
   just short of a pixel boundary still belongs to the preceding pixel. */
static void check_mono_grid(void) {
    if (!have_mono_faces) return;
    const char text[] = "Wi9:Z|W.5 3A?6.2 MM*4";
    measure_context();
    for (int size = 10; size <= 32; size++) {
        int scale = size <= 11 ? 2 : 1;
        double step = size * (1266 / 2048.);
        PangoLayout *l = layout_for_family(text, NULL, size, 0, OpticalSizing | Monospaced, 0, 1, 0);
        char markup[160];
        double width, height;
        snprintf(markup, sizeof markup, "<span font_family=\"system-ui mono\" size=\"%d\">%s</span>", size * PANGO_SCALE, text);
        isim_text_measure_markup(markup, 0, 1, ExactSize, 0, &width, &height);
        check(fabs(width - strlen(text) * step) < .001);
        PangoLayoutLine *line = pango_layout_get_line(l, 0);
        snap_glyphs(line, 0, 0, NULL);
        int pen = 0, n = 0;
        for (GSList *r = line->runs; r; r = r->next) {
            PangoGlyphString *s = ((PangoGlyphItem *)r->data)->glyphs;
            for (int i = 0; i < s->num_glyphs; i++, n++) {
                PangoGlyphGeometry *g = &s->glyphs[i].geometry;
                double x = (pen + g->x_offset) * px_scale / PANGO_SCALE;
                check(fabs(x - floor(n * step * px_scale * scale) / scale) < .002);
                pen += g->width;
            }
        }
        check(n == (int)strlen(text));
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
/* Adapted system-font advances. The design coordinates are fixed point. The
   final advance and custom spacing count even when no next glyph follows. */
static void check_fractional_advances(void) {
    if (!have_ui_faces) return;
    /* Core Text retains the original glyphs. Its cumulative rounded pens
       must agree with UIKit, including where the caret falls in the run. */
    if (isim_os_version() >= 260000) {
        const char *text = "West Pier";
        PangoLayout *line = pango_layout_new(optical_ctx);
        pango_layout_set_markup(line, "<span font_family=\"Adwaita Sans\" size=\"17408\" weight=\"400\">West Pier</span>", -1);
        isim_ct_system_line(line, 17, 400, 0);
        struct ui_pens pens;
        style_pens(&pens, 17, 400, 0, 0);
        PangoLayoutLine *ln = pango_layout_get_line_readonly(line, 0);
        PangoRectangle box;
        pango_layout_line_get_extents(ln, NULL, &box);
        check(box.width == lround(single_line_width(text, &pens) * PANGO_SCALE));
        int x, index, trailing;
        pango_layout_line_index_to_x(ln, 5, FALSE, &x);
        check(pango_layout_line_x_to_index(ln, x, &index, &trailing) && index == 5 && !trailing);
        g_object_unref(line);
    }
    /* A label must still fit at its own pixel-rounded width. */
    double original_scale = px_scale, width, height;
    px_scale = 1.1;
    const char *sample = "<span font_family=\"system-ui\" size=\"15872\" weight=\"500\" letter_spacing=\"-1088\">AVATAR</span>";
    isim_text_measure_markup(sample, 0, 0, 0, 0, &width, &height);
    check(fabs(width * px_scale - 56) < 1e-8);
    for (int limit = 0; limit <= 1; limit++) {
        PangoLayout *l = layout_markup(sample, width, limit, 0, 0);
        check(!pango_layout_is_wrapped(l) && !pango_layout_is_ellipsized(l));
        g_object_unref(l);
    }
    px_scale = original_scale;
    struct ui_pens pens;
    ui_pens_for(&pens, 21, 600, UIText, 0);
    check(pens.part[1] + pens.part[3] == 6256. / 16384);
    check(pens.part[2] + pens.part[3] == 5188. / 16384);
    check(ui_spacing(15, 1) == 15. * 15 / 2048);
    check(ui_step(&pens, 0, 0xe9, 'r') == ui_step(&pens, 0, 'e', 'r'));
    check(ui_step(&pens, 0, 0xa0, 'A') == ui_step(&pens, 0, ' ', 'A'));
    /* These need the layout's own advances and line breaks. */
    char many[MostPens + 1];
    memset(many, 'x', MostPens); many[MostPens] = 0;
    const char *unsupported[] = { many, "A\tB", "A\nB", "A\314\201", "A\xff", "A☕", "Aﬃ", "Aאב" };
    for (unsigned i = 0; i < G_N_ELEMENTS(unsupported); i++)
        check(single_line_width(unsupported[i], &pens) < 0);
    struct ui_pens invalid = pens;
    invalid.size = -1;
    check(single_line_width("A", &invalid) < 0);
    /* The last letter needs its fractional advance too. Check isolated letters
       so that no pair kerning or line wrapping can hide a rounding error. */
    const char *letters[] = { "g", "h", "y", "V" };
    struct ui_pens terminal;
    ui_pens_for(&terminal, 34, 700, UIText, 0);
    for (unsigned i = 0; i < G_N_ELEMENTS(letters); ++i) {
        PangoLayout *one = layout_for_family(letters[i], NULL, 34, .4, OpticalSizing, 0, 1, 0);
        double end = last_line_width(one, &terminal) / PANGO_SCALE;
        check(fabs(end - single_line_width(letters[i], &terminal)) < 1e-6);
        g_object_unref(one);
    }
    /* Uniform positive and negative tracking include the last letter. */
    double w, h;
    for (int extra = -512; extra <= 512; extra += 512) {
        char span[200];
        snprintf(span, sizeof span, "<span %s size=\"21504\" weight=\"600\" letter_spacing=\"%d\">Té</span>", family_tag, extra);
        isim_text_measure_markup(span, 0, 0, ExactSize, 0, &w, &h);
        double want = ui_step(&pens, 0, 'T', 'e') + ui_step(&pens, 'T', 'e', 0) + 2. * extra / PANGO_SCALE;
        check(fabs(w - want) < 1e-6);
    }
    const char *mixed = "<span font_family=\"system-ui\" size=\"17408\">A<span letter_spacing=\"512\">V</span></span>";
    const char *loose = "<span font_family=\"system-ui\" size=\"17408\" font_features=\"kern=0\" letter_spacing=\"0\">AV</span>";
    struct optical found;
    PangoLayout *layout = layout_markup_size(mixed, 0, 0, 0, 0, &found);
    check(!markup_pens(&pens, &found));
    g_object_unref(layout);
    layout = layout_markup_size(loose, 0, 0, 0, 0, &found);
    check(!markup_pens(&pens, &found));
    g_object_unref(layout);
    /* The "c" starts at 52.998 px, still in pixel 52. */
    if (px_scale == 3) {
        layout = layout_for_family("Back", NULL, 15, 0, OpticalSizing, 0, 0, 0);
        PangoLayoutLine *line = pango_layout_get_line(layout, 0);
        ui_pens_for(&pens, 15, 400, UIText, 0);
        snap_glyphs(line, 0, 0, &pens);
        const PangoGlyphString *s = ((PangoGlyphItem *)line->runs->data)->glyphs;
        check(s->num_glyphs == 4);
        if (s->num_glyphs == 4) {
            int x = s->glyphs[0].geometry.width + s->glyphs[1].geometry.width + s->glyphs[2].geometry.x_offset;
            check(fabs((double)x * px_scale / PANGO_SCALE - 52) < .002);
        }
        snap_undo(line);
        g_object_unref(layout);
    }
    /* Rounding each glyph to font units pushes this past 290 pt. Layout at the
       exact width still needs all the letters; a narrower offer must break. */
    const char *text = "Search settings";
    const char *span = "<span font_family=\"system-ui\" size=\"40960\" weight=\"700\">Search settings</span>";
    int style = OpticalSizing | BalanceLabel;
    isim_text_measure_f(text, NULL, 40, .4, style, 0, 0, &w, &h);
    check(w == 290);
    isim_text_measure_markup(span, 0, 0, ExactSize, 0, &w, &h);
    check(w == 290);
    for (int narrow = 0; narrow <= 1; narrow++) {
        double room = 290 - narrow * .25;
        for (int limit = 0; limit <= 1; limit++) {
            PangoLayout *plain = layout_for_family(text, NULL, 40, .4, style, room, limit, 0);
            PangoLayout *rich = layout_markup(span, room, limit, BalanceLabel, 0);
            check((pango_layout_is_wrapped(plain) || pango_layout_is_ellipsized(plain)) == narrow);
            check((pango_layout_is_wrapped(rich) || pango_layout_is_ellipsized(rich)) == narrow);
            g_object_unref(plain); g_object_unref(rich);
        }
        void *tl = isim_tl_create(span, room, 0, 0, 0, 0, NULL, NULL);
        check(isim_tl_line_count(tl) == 1 + narrow);
        isim_tl_free(tl);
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
        int exact = style_pens(&pens, size, pango_weight(0), style, 0);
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
/* Alignment uses the paragraph's bidi direction, including marks that have
   no ink and numbers whose script differs from the first strong character. */
static void check_script_direction(void) {
    static const struct { const char *text; PangoDirection direction; } cases[] = {
        { "١٢ رِحْلة 7 कि", PANGO_DIRECTION_RTL }, { "कि رِحْلة 7", PANGO_DIRECTION_LTR },
        { "١٢٣ Gate", PANGO_DIRECTION_LTR }, { "\u0651North", PANGO_DIRECTION_LTR },
        { "\u200eשלום", PANGO_DIRECTION_LTR }, { "\u200fGate", PANGO_DIRECTION_RTL },
        { "\U00010900 42", PANGO_DIRECTION_RTL }, { "12 قطار", PANGO_DIRECTION_RTL },
    };
    /* Reordering can move tracked letters or digits to a visual edge.
       Both signs of tracking must round-trip at the measured width. */
    examine(13, 400, "विश्व سفر 45");
    examine(21, 400, "हि سفر 45");
    examine(29, 400, "سار A अरुण");
    examine(29, 600, "قولاً \u202d123\u202c हिंदी");
    examine(19, 400, "x רופא 42");
    examine(19, 600, "A יְרוּשָׁלַיִם - 012");
    examine(27, 600, "חיפה 8:15 A");
    examine(14, 400, "بَيْت ٤٠١ B");
    examine(25, 600, "A سَفَر ١٧:٠٥");
    /* Both logical ends are tracked. The last visual run is Hebrew. */
    PangoLayout *mixed = layout_for_family("X דרך 32", NULL, 17, 0, OpticalSizing, 0, 1, 0);
    check(fabs(end_spacing(mixed) - .5 * system_spacing(17, 0)) < .001);
    int width;
    pango_layout_get_size(mixed, &width, NULL);
    double x, y;
    isim_text_end_point_f("X דרך 32", NULL, 17, 0, OpticalSizing, 200, &x, &y);
    check(fabs(x - width / (double)PANGO_SCALE - end_spacing(mixed)) < .001 && y == 0);
    g_object_unref(mixed);
    /* The caret starts at the top of the fitted line box. Extra ascent on
       earlier lines is removed in both measurement and drawing, including with explicit spacing. */
    for (int gap = 0; gap <= 2; gap += 2) {
        isim_text_end_point_f("A שלום\nहिन्दी\nกี่\nA 東京", NULL, 17, 0, OpticalSizing | ((gap * 64) << 9), 200, &x, &y);
        check(fabs(y - 3 * (17 * 2444 / 2048. + gap)) < .01);
    }
    check(text_base_dir("١٢٣") == PANGO_DIRECTION_NEUTRAL);
    for (unsigned i = 0; i < G_N_ELEMENTS(cases); i++) {
        check(text_base_dir(cases[i].text) == cases[i].direction);
        for (int align = 0; align < 3; align++) {
            char *markup = g_strdup_printf("<span %s size=\"17408\">%s</span>", family_tag, cases[i].text);
            PangoLayout *layouts[] = { layout_for_family(cases[i].text, NULL, 17, 0, OpticalSizing, 240, 1, align),
                                       layout_markup(markup, 240, 1, align, 0) };
            g_free(markup);
            for (unsigned k = 0; k < G_N_ELEMENTS(layouts); k++) {
                PangoLayout *l = layouts[k];
                PangoLayoutIter *it = pango_layout_get_iter(l);
                PangoRectangle box;
                pango_layout_iter_get_line_extents(it, NULL, &box);
                check(pango_layout_iter_get_line_readonly(it)->resolved_dir == cases[i].direction);
                check(abs(2 * box.x - align * (pango_layout_get_width(l) - box.width)) <= 2);
                pango_layout_iter_free(it);
                g_object_unref(l);
            }
        }
    }
}

/* Colour cells keep their own advance at text and display sizes.
   Only emoji presentations count as pictographs for line balancing. */
static void check_emoji_cells(void) {
    static const struct { int size, advance; } cells[] = { { 17, 23 }, { 18, 24 }, { 19, 24 }, { 32, 36 } };
    for (unsigned i = 0; i < G_N_ELEMENTS(cells); i++) {
        PangoLayout *l = layout_for_family("😀😀", NULL, cells[i].size, 0, OpticalSizing, 0, 1, 0);
        PangoGlyphItem *run = pango_layout_get_line_readonly(l, 0)->runs->data;
        if (colour_emoji(run)) {
            int width;
            pango_layout_get_size(l, &width, NULL);
            check(fabs(width / (2. * PANGO_SCALE) - cells[i].advance) < .05);
        }
        g_object_unref(l);
    }
    static const struct { const char *s; int icon; } tokens[] = {
        { "5\ufe0f\u20e3!", 1 }, { "👩🏻‍🎨", 1 }, { "🇵🇪.", 1 }, { "🪵log", 0 },
        { "🪵$", 0 }, { "🪵∑", 0 }, { "🪵☀︎", 0 }, { "🪵🐻", 1 },
        { "✈\ufe0e", 0 }, { "✈\ufe0f", 1 }, { "3\ufe0e", 0 }
    };
    for (unsigned i = 0; i < G_N_ELEMENTS(tokens); i++) {
        PangoLayout *l = layout_for_family(tokens[i].s, NULL, 17, 0, OpticalSizing, 0, 1, 0);
        const char *text = pango_layout_get_text(l);
        check(pictograph_word(l, text, text, text + strlen(text)) == tokens[i].icon);
        g_object_unref(l);
    }
    /* An emoji can stand alone. A single word followed by an emoji
       still brings down the word before it. */
    const char *prefix[] = { "Remember the blue bus", "Remember the blue" };
    const char *tail[] = { "🚌.", "blue bus 🚌." };
    for (int i = 0; i < 2; i++) {
        double room, height;
        isim_text_measure_f(prefix[i], NULL, 17, 0, OpticalSizing, 0, 0, &room, &height);
        PangoLayout *l = layout_for_family("Remember the blue bus 🚌.", NULL, 17, 0, OpticalSizing | BalanceLabel, room + 2, 0, 0);
        PangoLayoutLine *last = pango_layout_get_line_readonly(l, 1);
        check(pango_layout_get_line_count(l) == 2);
        check(last && !strcmp(pango_layout_get_text(l) + last->start_index, tail[i]));
        g_object_unref(l);
    }
    /* Balancing a short word before an icon must not force an extra
       line or truncate a label that fit in the proposed width. */
    const char *short_label = "Fresh sea-air now 🙂";
    /* Keep the original width unless the fallback needs three lines
       even without balancing. */
    double room = 100;
    if (!have_ui_faces) {
        double height;
        PangoLayout *plain = layout_for_family(short_label, NULL, 17, 0, OpticalSizing, room, 0, 0);
        if (pango_layout_get_line_count(plain) > 2)
            isim_text_measure_f("Fresh sea-air", NULL, 17, 0, OpticalSizing, 0, 0, &room, &height);
        g_object_unref(plain);
    }
    for (int limit = 0; limit <= 2; limit += 2) {
        int style = OpticalSizing | BalanceLabel;
        double w, h, again, high;
        isim_text_measure_f(short_label, NULL, 17, 0, style, room, limit, &w, &h);
        isim_text_measure_f(short_label, NULL, 17, 0, style, w, limit, &again, &high);
        check(again == w && high == h);
        PangoLayout *l = layout_for_family(short_label, NULL, 17, 0, style, room, limit, 0);
        check(pango_layout_get_line_count(l) == 2 && !pango_layout_is_ellipsized(l));
        g_object_unref(l);
    }
}

/* The whole grapheme gets the fallback family even at a span's first byte.
   Check the requested families without assuming which ones are installed. */
static void check_fallback_clusters(void) {
    static const struct { const char *text; enum other_face face; } cases[] = {
        { "✈", Emoji }, { "✈\ufe0e", OtherScript }, { "⚡\ufe0e", OtherScript },
        { "☀\ufe0f", Emoji }, { "5\u20e3", Emoji }, { "*\u20e3", Emoji }, { "#\ufe0f\u20e3", Emoji },
        { "🫨", Emoji }, { "🩶", Emoji }, { "🫎", Emoji }, { "\U0001faea", Emoji },
        { "A\ufe0f", SystemFace }, { "\U0001f210", SystemFace }, { "↩\ufe0f", Emoji },
        { "👩🏽‍🚀", Emoji }, { "🇨🇦", Emoji }, { "\U0001f3f3\u200d\U0001f308", Emoji },
        { "صَفّ", Arabic }, { "بـر", Arabic }, { "رٌ", ArabicReh }, { "क्\u200dषि", Devanagari }, { "फ़", Devanagari },
        { "क॑", Devanagari }, { "१२", Devanagari }, { "ขี่", Thai }, { "น้ำ", Thai }, { "๓๕", Thai },
        { "，", WideStop }, { "．", WideStop }, { "。", Ideographs }, { "？", Ideographs }, { "猫", Ideographs }, { "ず", Kana }, { "שׁ", Hebrew },
        { "2\u0301", SystemFace }, { "\U0001f130", SystemFace }, { "\U0001f0a1", SystemFace },
    };
    for (unsigned i = 0; i < G_N_ELEMENTS(cases); i++) {
        const char *s = cases[i].text;
        const char *family = other_families[cases[i].face];
        check((family != NULL) == (cases[i].face != SystemFace && cases[i].face != OtherScript));
        char *markup = g_strdup_printf("<span %s size=\"17408\">%s</span>", family_tag, s);
        PangoLayout *plain = layout_for_family(s, NULL, 17, 0, OpticalSizing, 0, 1, 0);
        PangoLayout *rich = layout_markup(markup, 0, 1, 0, 0);
        g_free(markup);
        int pw, rw;
        pango_layout_get_size(plain, &pw, NULL);
        pango_layout_get_size(rich, &rw, NULL);
        check(pw == rw);
        for (int k = 0; k < 2; k++) {
            PangoAttrIterator *it = pango_attr_list_get_iterator(pango_layout_get_attributes(k ? rich : plain));
            PangoAttrString *attr = (PangoAttrString *)pango_attr_iterator_get(it, PANGO_ATTR_FAMILY);
            check(family ? attr && !strcmp(attr->value, family) && attr->attr.end_index == strlen(s) : !attr);
            if (family) check(!pango_attr_iterator_get(it, PANGO_ATTR_LETTER_SPACING));
            if (cases[i].face == OtherScript) check(pango_attr_iterator_get(it, PANGO_ATTR_ABSOLUTE_LINE_HEIGHT));
            pango_attr_iterator_destroy(it);
        }
        g_object_unref(rich);
        g_object_unref(plain);
    }
    /* The range starts and ends are byte offsets in the decoded string.
       Coalesce adjacent emoji, leave the neighbours and explicit font alone. */
    const char *mixed = "α7\u20e3🇮🇪猫。カーブשׁQ✈";
    const char *parts[] = { "α", "7\u20e3🇮🇪", "猫。", "カーブ", "שׁ", "Q", "✈" };
    const enum other_face faces[] = { SystemFace, Emoji, Ideographs, Kana, Hebrew, SystemFace, SystemFace };
    PangoLayout *l = layout_markup("<span font_family=\"system-ui\" size=\"17408\">α7\u20e3🇮🇪猫。カーブשׁQ"
                                   "<span font_family=\"serif\">✈</span></span>", 0, 1, 0, 0);
    check(!strcmp(pango_layout_get_text(l), mixed));
    PangoAttrIterator *it = pango_attr_list_get_iterator(pango_layout_get_attributes(l));
    int start = 0, end = 0;
    for (unsigned i = 0; i < G_N_ELEMENTS(parts); i++) {
        int at = end;
        end += (int)strlen(parts[i]);
        int limit;
        do {
            pango_attr_iterator_range(it, &start, &limit);
        } while (limit <= at && pango_attr_iterator_next(it));
        PangoAttrString *attr = (PangoAttrString *)pango_attr_iterator_get(it, PANGO_ATTR_FAMILY);
        const char *family = i + 1 == G_N_ELEMENTS(parts) ? "serif" : other_families[faces[i]];
        check(family ? attr && !strcmp(attr->value, family) && (int)attr->attr.start_index == at &&
                       (int)attr->attr.end_index == end : !attr);
        if (faces[i] != SystemFace) check(!pango_attr_iterator_get(it, PANGO_ATTR_LETTER_SPACING));
    }
    pango_attr_iterator_destroy(it);
    g_object_unref(l);
    /* A keycap without a selector reaches the same ligature as an explicit
       emoji family where the font supplies it. Keep the original UTF-8. */
    const char *short_keycap = "5\u20e3";
    PangoLayout *b = layout_for_family(short_keycap, NULL, 17, 0, OpticalSizing, 0, 1, 0);
    PangoLayout *reference = sample_layout(short_keycap, "emoji", 400, 17);
    PangoGlyphItem *first = pango_layout_get_line_readonly(reference, 0)->runs->data;
    int nb, nr;
    unsigned gb = shaped_at(b, 0, &nb), gr = shaped_at(reference, 0, &nr);
    if (nr == 1 && first->glyphs->num_glyphs && first->glyphs->glyphs[0].attr.is_color) check(nb == 1 && gb == gr);
    check(!strcmp(pango_layout_get_text(b), short_keycap));
    /* Do not split a short keycap between the mono digit and a fallback mark.
       On hosts without an emoji font the requested family still matters. */
    PangoLayout *mono = layout_for_family(short_keycap, NULL, 17, 0, OpticalSizing | Monospaced, 0, 1, 0);
    PangoAttrIterator *mi = pango_attr_list_get_iterator(pango_layout_get_attributes(mono));
    PangoAttrString *family = (PangoAttrString *)pango_attr_iterator_get(mi, PANGO_ATTR_FAMILY);
    check(family && !strcmp(family->value, "emoji") && family->attr.end_index == strlen(short_keycap));
    pango_attr_iterator_destroy(mi);
    if (nr == 1 && first->glyphs->num_glyphs && first->glyphs->glyphs[0].attr.is_color) {
        int nm;
        check(shaped_at(mono, 0, &nm) == gr && nm == 1);
        int wm, wb;
        pango_layout_get_size(mono, &wm, NULL);
        pango_layout_get_size(b, &wb, NULL);
        check(abs(wm - wb) <= 3);
    }
    /* A text selector is invisible even at a line edge. Preserve both
       proportional tracking and the requested tabular digit width. */
    const char *digit = "1\ufe0e";
    check(tracking_cluster(digit, digit + strlen(digit), 1, PANGO_SCRIPT_COMMON) == TrackDigit);
    for (int tabular = 0; tabular <= 1; tabular++) {
        int style = OpticalSizing | (tabular ? TabularDigits : 0);
        double w, h, plain_w, plain_h;
        isim_text_measure_f("30", NULL, 19, 0, style, 0, 1, &plain_w, &plain_h);
        isim_text_measure_f("3\ufe0e0\ufe0e", NULL, 19, 0, style, 0, 1, &w, &h);
        check(w == plain_w && h == plain_h);
    }
    g_object_unref(mono);
    g_object_unref(reference);
    g_object_unref(b);
}

/* A single grapheme has the same hit rectangle at every UTF-8 offset.
   Include keycap and presentation-selector clusters with no characters
   from the supplementary planes, and emoji in a later RTL paragraph. */
static void check_emoji_indices(void) {
    static const char *const labels[] = { "1\ufe0f\u20e3", "2\u20e3", "❤\ufe0f", "👋🏽", "🏃\u200d♀\ufe0f" };
    for (unsigned i = 0; i < G_N_ELEMENTS(labels); i++) {
        const char *s = labels[i];
        char *markup = g_strdup_printf("<span font_family=\"system-ui\" size=\"17408\">%s</span>", s);
        PangoLayout *l = isim_tl_create(markup, 200, 0, 0, 0, 0, NULL, NULL);
        double first[4], current[4];
        isim_tl_index_rect(l, 0, first);
        check(first[2] > 0);
        for (int j = 1; j < (int)strlen(s); j++) {
            isim_tl_index_rect(l, j, current);
            for (int k = 0; k < 4; k++) check(first[k] == current[k]);
        }
        for (int side = 0; side <= 1; side++) {
            int trail;
            int index = isim_tl_index_at(l, first[0] + first[2] * (side ? .8 : .2), first[1] + first[3] / 2, &trail);
            check(g_utf8_offset_to_pointer(s + index, trail) == s + (side ? strlen(s) : 0));
        }
        pango_layout_set_text(l, "fresh", -1);
        isim_tl_index_rect(l, 1, current);
        check(current[0] > 0 && current[2] > 0);
        pango_layout_set_text(l, "Some text · 7\ufe0f\u20e3", -1);
        int start = (int)strlen("Some text · ");
        isim_tl_index_rect(l, start, first);
        isim_tl_index_rect(l, start + 2, current);
        check(first[0] == current[0] && first[2] == current[2]);
        isim_tl_free(l);
        g_free(markup);
    }
    const char *text = "Latin\r\n\nموعدنا \ufffc ثم\nLatin \ufffc text";
    PangoLayout *lines = pango_layout_new(optical_ctx);
    pango_layout_set_text(lines, text, -1);
    guint8 *levels = emoji_levels(lines, text);
    const char *p = strstr(text, "\ufffc");
    check(levels && (levels[g_utf8_pointer_to_offset(text, p)] & 1));
    p = strstr(g_utf8_next_char(p), "\ufffc");
    check(levels && !(levels[g_utf8_pointer_to_offset(text, p)] & 1));
    g_free(levels);
    g_object_unref(lines);

    /* A direction set on a private context also applies to a line
       containing just an emoji. Changing it invalidates cached levels. */
    PangoContext *context = pango_font_map_create_context(pango_context_get_font_map(optical_ctx));
    PangoLayout *plain = pango_layout_new(context);
    pango_layout_set_auto_dir(plain, FALSE);
    pango_layout_set_text(plain, "\ufffc", -1);
    for (int rtl = 0; rtl <= 1; rtl++) {
        pango_context_set_base_dir(context, rtl ? PANGO_DIRECTION_RTL : PANGO_DIRECTION_LTR);
        struct emoji_indices *saved = layout_indices(plain);
        check(!saved->levels);
        saved->levels = emoji_levels(plain, pango_layout_get_text(plain));
        check(saved->levels && (saved->levels[0] & 1) == rtl);
    }
    g_object_unref(plain);
    g_object_unref(context);
}

/* An emoji behaves like a neutral object between words and at the start
   of a paragraph. Older bidi tables can mistake it for a Latin letter.
   Compare to an older single-cell pictograph from the same font. */
static int single_colour_cell(const char *s) {
    PangoLayout *icon = layout_for_family(s, NULL, 17, 0, OpticalSizing, 0, 1, 0);
    PangoLayoutLine *line = pango_layout_get_line_readonly(icon, 0);
    PangoGlyphItem *run = line && line->runs ? line->runs->data : NULL;
    int single = run && !line->runs->next && run->glyphs->num_glyphs == 1 && colour_emoji(run);
    g_object_unref(icon);
    return single;
}
/* Unicode 17 pictographs are still strong letters in FriBidi 1.0.16, and
   hundreds more in the bundled 1.0.8. Find one this Pango gets wrong and the
   colour font draws, whatever the versions, to test the correction itself. */
static gunichar misread_pictograph(void) {
    static const gunichar likely[] = { 0x1face, 0x1fab4, 0x1faea, 0x1facd };
    for (unsigned i = 0; i < G_N_ELEMENTS(likely); i++) {
        char s[7] = "";
        g_unichar_to_utf8(likely[i], s);
        if (strong_pictograph(likely[i]) && single_colour_cell(s)) return likely[i];
    }
    for (gunichar c = 0x1f300; c < 0x1fb00; c++) {
        char s[7] = "";
        g_unichar_to_utf8(c, s);
        if (strong_pictograph(c) && single_colour_cell(s)) return c;
    }
    return 0;
}
/* Each line's runs from left to right: the first byte, and whether they are right to left. */
static char *visual_order(PangoLayout *l) {
    GString *out = g_string_new(NULL);
    for (GSList *p = pango_layout_get_lines_readonly(l); p; p = p->next) {
        for (GSList *r = ((PangoLayoutLine *)p->data)->runs; r; r = r->next) {
            const PangoItem *item = ((PangoGlyphItem *)r->data)->item;
            g_string_append_printf(out, "%d%c ", item->offset, item->analysis.level & 1 ? 'r' : 'l');
        }
        g_string_append_c(out, '\n');
    }
    return (g_string_free)(out, FALSE);      /* not the macro, which newer headers point at a newer GLib */
}
static void check_misread_pictographs(void) {
    if (!single_colour_cell("🌸")) return;
    gunichar c = misread_pictograph();
    if (!c) { puts("no misread pictograph to correct"); return; }
    char s[7] = "";
    g_unichar_to_utf8(c, s);
    /* The same places and sizes as an emoji every table knows, with either
       selector and at either end of a paragraph. */
    static const struct { const char *before, *selector, *after; } lines[] = {
        { "", "", " ثم موعد" }, { "", "\ufe0f", " ثم موعد" }, { "", "\ufe0e", " ثم موعد" },
        { "في ", "\ufe0f", " tonight" }, { "שלום ", "\ufe0f", " 37" }, { "שלום ", "\ufe0e", " 37" },
        { "Hello\n", "\ufe0f", " ثم" }, { "ثم\n", "\ufe0f", " שלום" },
        /* Arabic figures alone set no direction, but a neutral between them reads right to left. */
        { "١٢ ", "", " ٣٤" }, { "١٢ ", "\ufe0f", " ٣٤" },
    };
    for (unsigned i = 0; i < G_N_ELEMENTS(lines); i++) for (int align = 0; align <= 2; align += 2) {
        PangoRectangle box[2][2] = { 0 };
        double edge[2][2] = { 0 };
        for (int k = 0; k < 2; k++) {
            char *text = g_strconcat(lines[i].before, k ? s : "🌸", lines[i].selector, lines[i].after, NULL);
            PangoLayout *l = layout_for_family(text, NULL, 17, 400, OpticalSizing, 300, 0, align);
            const char *shown = pango_layout_get_text(l);
            int at = (int)strlen(lines[i].before), shaped = 0;
            /* The caller's emoji is drawn by its own cell in place of the stand-in. */
            if (k) {
                check(strcmp(shown, text) && strlen(shown) == strlen(text));
                check(g_utf8_get_char(shown + at) == 0x1f44b);
            } else check(!strcmp(shown, text));
            for (GSList *p = pango_layout_get_lines_readonly(l); p; p = p->next)
                for (GSList *r = ((PangoLayoutLine *)p->data)->runs; r; r = r->next) {
                    PangoGlyphItem *run = r->data;
                    if (run->item->offset != at) continue;
                    check(run->item->analysis.level & 1);
                    PangoLayout *cell = isolated_run(run);
                    if (cell) shaped = g_str_has_prefix(pango_layout_get_text(cell), s);
                }
            check(shaped == k);
            pango_layout_index_to_pos(l, at, &box[k][0]);
            pango_layout_index_to_pos(l, (int)strlen(text) - 1, &box[k][1]);
            int n = 0;
            PangoLayoutIter *it = pango_layout_get_iter(l);
            do {
                PangoRectangle line; pango_layout_iter_get_line_extents(it, NULL, &line);
                double left = line_start(l, pango_layout_iter_get_line_readonly(it), &line, align / 2);
                /* Every paragraph keeps to the edge that was asked for. */
                check(align ? left > 150 : left == 0);
                edge[k][n++] = left;
            } while (n < 2 && pango_layout_iter_next_line(it));
            pango_layout_iter_free(it);
            g_object_unref(l);
            g_free(text);
        }
        for (int j = 0; j < 2; j++) {
            check(abs(box[0][j].x - box[1][j].x) <= 3 && abs(box[0][j].width - box[1][j].width) <= 3);
            check(box[0][j].y == box[1][j].y && box[0][j].height == box[1][j].height);
            check(fabs(edge[0][j] - edge[1][j]) * PANGO_SCALE <= 3);
        }
    }
    /* A paragraph of its own stays left to right ahead of an Arabic one, and
       the words after a pictograph in the Arabic paragraph still follow it. */
    for (int align = 0; align <= 2; align += 2) {
        char *text = g_strdup_printf("%s!\n%s ثم موعد", s, s);
        PangoLayout *label = layout_for_family(text, NULL, 17, 400, OpticalSizing, 300, 0, align);
        char *order = visual_order(label);
        int second = (int)strlen(s) + 2;
        char *first = g_strdup_printf("0l %dl \n", (int)strlen(s));
        check(g_str_has_prefix(order, first));
        char *last = g_strdup_printf(" %dr \n", second);
        check(g_str_has_suffix(order, last));
        check(pango_layout_get_line_count(label) == 2);
        g_free(first); g_free(last); g_free(order);
        g_object_unref(label);
        g_free(text);
    }
    /* Nothing to correct: no copy of the layout. */
    const char *plain[] = { "%s", "%s!", "Hello %s there", "%s\nثم موعد", "ثم %s" };
    for (unsigned i = 0; i < G_N_ELEMENTS(plain); i++) {
        char *text = g_strdup_printf(plain[i], s);
        PangoLayout *l = layout_for_family(text, NULL, 17, 400, OpticalSizing, 300, 0, 0);
        check(!strcmp(pango_layout_get_text(l), text));
        g_object_unref(l);
        g_free(text);
    }
}
static void check_pictograph_direction(void) {
    static const char *const words[] = {"🫎", "🪴", "🧑🏿\u200d🦯\u200d➡\ufe0f"};
    static const char *const context[][2] = {
        {"", " ثم موعد"}, {"في القطار ", " tonight"}, {"תור ", " 37"},
        {"Update שלום ", " עם חברים"}, {"One\n", " ثم موعد"}, {"Left ", " right"},
    };
    if (single_colour_cell("🌸")) for (size_t i = 0; i < G_N_ELEMENTS(words); i++) {
        if (!single_colour_cell(words[i])) continue;
        for (size_t j = 0; j < G_N_ELEMENTS(context); j++) {
            double r[2][4];
            int at = (int)strlen(context[j][0]);
            for (int k = 0; k < 2; k++) {
                const char *s = k ? words[i] : "🌸";
                char *whole = g_strconcat(context[j][0], s, context[j][1], NULL);
                char *markup = g_strdup_printf("<span font_family=\"system-ui\" size=\"17408\">%s</span>", whole);
                PangoLayout *l = isim_tl_create(markup, 300, 0, 0, 0, 0, NULL, NULL);
                isim_tl_index_rect(l, at, r[k]);
                check(!strcmp(whole, pango_layout_get_text(l)));
                for (int end = 0; end <= 1; end++) {
                    int trailing;
                    int hit = isim_tl_index_at(l, r[k][0] + (end ? .8 : .2) * r[k][2], r[k][1] + r[k][3] / 2, &trailing);
                    check(g_utf8_offset_to_pointer(whole + hit, trailing) == whole + at + (end ? strlen(s) : 0));
                }
                pango_layout_set_text(l, "A", -1);
                check(isim_tl_line_count(l) == 1);
                double last[4]; isim_tl_index_rect(l, 0, last);
                check(last[2] > 0);
                isim_tl_free(l);
                g_free(markup);
                g_free(whole);
            }
            for (int k = 0; k < 4; k++) check(fabs(r[1][k] - r[0][k]) * PANGO_SCALE <= 3);
        }
    }
    /* A variation selector occupies no extra cell. The trailing half
       of the text glyph must return the byte after the selector. */
    const char *text = "🫖\ufe0e موعد";
    char *markup = g_strdup_printf("<span font_family=\"system-ui\" size=\"17408\">%s</span>", text);
    PangoLayout *l = isim_tl_create(markup, 250, 0, 0, 0, 0, NULL, NULL);
    double r[4], tail[4];
    isim_tl_index_rect(l, 0, r); isim_tl_index_rect(l, 4, tail);
    check(!memcmp(r, tail, sizeof r));
    int trailing;
    int hit = isim_tl_index_at(l, r[0] + .85 * r[2], r[1] + r[3] / 2, &trailing);
    check(g_utf8_offset_to_pointer(text + hit, trailing) == text + strlen("🫖\ufe0e"));
    isim_tl_free(l);
    g_free(markup);
}

/* A bidi break within a single colour glyph must not expand it to
   several cells or make the trailing half unreachable in TextKit. */
static void check_bidi_emoji(void) {
    static const char *const words[] = { "🧑🏿\u200d🦯\u200d➡\ufe0f", "🫱🏼\u200d🫲🏾", "🫷🏾" };
    for (unsigned i = 0; i < 2 * G_N_ELEMENTS(words); i++) {
        const char *before = i < G_N_ELEMENTS(words) ? "موعدنا " : "First line\nموعدنا ";
        const char *s = words[i % G_N_ELEMENTS(words)];
        PangoLayout *icon = layout_for_family(s, NULL, 17, 0, OpticalSizing, 0, 1, 0);
        PangoLayoutLine *line = pango_layout_get_line_readonly(icon, 0);
        PangoGlyphItem *run = line->runs->data;
        if (!line->runs->next && run->glyphs->num_glyphs == 1 && run->glyphs->glyphs[0].attr.is_color) {
            int width;
            pango_layout_get_size(icon, &width, NULL);
            char *whole = g_strconcat(before, s, " في المحطة", NULL);
            char *markup = g_strdup_printf("<span font_family=\"system-ui\" size=\"17408\">%s</span>", whole);
            void *l = isim_tl_create(markup, 300, 0, 0, 0, 0, NULL, NULL);
            check(!strcmp(whole, pango_layout_get_text(l)));
            int start = (int)strlen(before);
            double r[4];
            isim_tl_index_rect(l, start, r);
            check(fabs(r[2] * PANGO_SCALE + width) <= 3);
            for (int side = 0; side < 2; side++) {
                int tr, hit = isim_tl_index_at(l, r[0] + (side ? .8 : .2) * r[2], r[1] + .5 * r[3], &tr);
                check(g_utf8_offset_to_pointer(whole + hit, tr) == whole + start + (side ? strlen(s) : 0));
            }
            isim_tl_free(l);
            g_free(markup);
            g_free(whole);
        }
        g_object_unref(icon);
    }
    /* A font can lack a joined glyph. A fallback made of several
       pictures still has one grapheme and a reachable trailing edge. */
    const char *joined = "🚴🏼\u200d➡\ufe0f";
    char *markup = g_strdup_printf("<span font_family=\"system-ui\" size=\"17408\">%s</span>", joined);
    void *l = isim_tl_create(markup, 300, 0, 0, 0, 0, NULL, NULL);
    double w, h, r[4];
    isim_tl_size(l, &w, &h);
    isim_tl_index_rect(l, 0, r);
    if (!pango_layout_get_unknown_glyphs_count(l)) {
        check(w > 0 && fabs(r[2] - w) < .01);
        int tr, hit = isim_tl_index_at(l, .85 * w, h * .5, &tr);
        check(g_utf8_offset_to_pointer(joined + hit, tr) == joined + strlen(joined));
    }
    isim_tl_free(l);
    g_free(markup);
}

/* A colour change may divide a run for painting. Compare the shaped
   glyphs in visual order, including offsets of zero-advance marks. */
static int same_script_glyphs(PangoLayout *plain, PangoLayout *rich) {
    GSList *a = pango_layout_get_line_readonly(plain, 0)->runs, *b = pango_layout_get_line_readonly(rich, 0)->runs;
    int i = 0, j = 0;
    while (a || b) {
        PangoGlyphItem *x = a ? a->data : NULL, *y = b ? b->data : NULL;
        if (x && i == x->glyphs->num_glyphs) { a = a->next; i = 0; continue; }
        if (y && j == y->glyphs->num_glyphs) { b = b->next; j = 0; continue; }
        if (!x || !y) return 0;
        PangoGlyphInfo *g = &x->glyphs->glyphs[i], *h = &y->glyphs->glyphs[j];
        if (x->item->analysis.level != y->item->analysis.level ||
            x->item->offset + x->glyphs->log_clusters[i] != y->item->offset + y->glyphs->log_clusters[j] ||
            g->glyph != h->glyph || g->geometry.width != h->geometry.width ||
            g->geometry.x_offset != h->geometry.x_offset || g->geometry.y_offset != h->geometry.y_offset) return 0;
        i++; j++;
    }
    return 1;
}
static void check_joined_spans(void) {
    static const char *const words[] = { "שָׂ", "דֶּרֶךְ", "וֹ", "נִֽי", "٣١٠",
                                          "لَا", "بَت", "بـر", "ب\u200cرِ", "زَرْق", "कि", "क्षि", "र्क", "क्\u200dषि", "फ़",
                                          "\u1103\u1161\u11af", "\u1100\u1161\u302e", "か\u3099", "ハ\u309a", "ｶﾞ", "ปี่", "กุ้", "ต้ำ",
                                          "O\u030b", "α\u0314", "ω\u0314\u0342\u0345", "у\u030b",
                                          "अ॒", "क॒॑", "न\u0301\u0300", "เผื่อ", "ก\u0301", "฿๕๒", "₹२३", "क७3ข๘",
                                          "ب\u0301ي", "א\u0301ב", "A\u0301", "5\ufe0f\u20e3", "⚡\ufe0e", "™\ufe0f",
                                          "✌🏻", "🇮🇪", "👩\u200d💻", "🧑🏾\u200d🎨", "❤\ufe0f\u200d🔥",
                                          "\U0001f3f4\U000e0067\U000e0062\U000e0077\U000e006c\U000e0073\U000e007f" };
    for (unsigned i = 0; i < G_N_ELEMENTS(words); i++) {
        const char *word = words[i];
        char *text = g_strdup_printf("%s 42 A", word);
        PangoLayout *plain = layout_for_family(text, NULL, 17, 0, OpticalSizing, 0, 1, 0);
        for (const char *p = word; *p; p = g_utf8_next_char(p)) {
            const char *next = g_utf8_next_char(p);
            char *markup = g_strdup_printf("<span %s size=\"17408\">%.*s<span foreground=\"red\">%.*s</span>%s 42 A</span>",
                                           family_tag, (int)(p - word), word, (int)(next - p), p, next);
            PangoLayout *rich = layout_markup(markup, 0, 1, 0, 0);
            check(!strcmp(text, pango_layout_get_text(rich)));
            check(same_script_glyphs(plain, rich));
            g_object_unref(rich);
            g_free(markup);
        }
        g_object_unref(plain);
        g_free(text);
    }
    /* Mono skips script fitting, but still shapes complete emoji through
       span boundaries before applying the requested foreground colours. */
    static const char *const emoji[] = { "7\u20e3", "🇦🇺", "👨🏽\u200d🔧", "🏳\ufe0f\u200d⚧\ufe0f" };
    for (unsigned i = 0; i < G_N_ELEMENTS(emoji); i++) for (int italic = 0; italic <= 1; italic++) {
        const char *s = emoji[i], *p = g_utf8_next_char(s);
        char *markup = g_strdup_printf("<span font_family=\"system-ui mono\" size=\"17408\" style=\"%s\">"
                                       "%.*s<span foreground=\"blue\">%s</span></span>",
                                       italic ? "italic" : "normal", (int)(p - s), s, p);
        int style = OpticalSizing | Monospaced | (italic ? Italic : 0);
        PangoLayout *plain = layout_for_family(s, NULL, 17, 0, style, 0, 1, 0);
        PangoLayout *rich = layout_markup(markup, 0, 1, 0, 0);
        check(!strcmp(s, pango_layout_get_text(rich)) && same_script_glyphs(plain, rich));
        g_object_unref(plain);
        g_object_unref(rich);
        g_free(markup);
    }
    /* An isolated reh and its dots or marks have their own advance.
       An intervening vowel must not hide a join, or invent one. */
    static const struct { const char *text; enum other_face face; } tails[] = {
        { "رِ", ArabicReh }, { "دَر", ArabicReh }, { "وژ", ArabicReh }, { "ب\u200cز", ArabicReh },
        { "بَر", Arabic }, { "بـر", Arabic }, { "ب\u200dز", Arabic },
    };
    for (unsigned i = 0; i < G_N_ELEMENTS(tails); i++) {
        PangoLayout *l = layout_for_family(tails[i].text, NULL, 19, 0, OpticalSizing, 0, 1, 0);
        int index;
        const struct other_fit *fit = other_fit(tails[i].face, 400, &index);
        check(run_fit(pango_layout_get_line_readonly(l, 0)->runs->data) == fit);
        g_object_unref(l);
    }
    /* A genuine font or spacing change still owns its range. */
    PangoLayout *l = layout_markup("<span font_family=\"system-ui\" size=\"17408\">क<span size=\"24576\" "
                                   "letter_spacing=\"512\" foreground=\"red\">ग</span>क</span>", 0, 1, 0, 0);
    PangoAttrIterator *it = pango_attr_list_get_iterator(pango_layout_get_attributes(l));
    check(pango_attr_iterator_next(it));
    PangoAttrInt *spacing = (PangoAttrInt *)pango_attr_iterator_get(it, PANGO_ATTR_LETTER_SPACING);
    check(spacing && spacing->value == 512 && spacing->attr.start_index == 3 && spacing->attr.end_index == 6);
    check(pango_attr_iterator_get(it, PANGO_ATTR_FOREGROUND));
    PangoAttrInt *height = (PangoAttrInt *)pango_attr_iterator_get(it, PANGO_ATTR_ABSOLUTE_LINE_HEIGHT);
    check(height && height->value == 24 * PANGO_SCALE * 2444 / 2048);
    pango_attr_iterator_destroy(it);
    g_object_unref(l);
}

static void check_balanced_break(const char *text, const char *prefix, int width) {
    PangoLayout *row = layout_for_family(text, NULL, 17, 0, OpticalSizing | BalanceLabel, width, 0, 0);
    PangoLayoutLine *last = pango_layout_get_line_readonly(row, 1);
    check(pango_layout_get_line_count(row) == 2);
    check(last && last->start_index == (int)strlen(prefix));
    g_object_unref(row);
}

/* Final ideographic punctuation loses only its trailing half cell.
   Korean prefers word boundaries, but can still break a long word. */
static void check_east_asian_wrap(void) {
    int fitted;
    if (other_fit(Kana, 400, &fitted)->scale != 1 && fitted) {
        double w, h, other, high;
        isim_text_measure_f("が。", NULL, 20, 0, OpticalSizing, 0, 0, &w, &h);
        isim_text_measure_f("か\u3099。", NULL, 20, 0, OpticalSizing, 0, 0, &other, &high);
        check(other == w && high == h);
        examine(20, 400, "ひとつ、ふたつ。");
        /* Balance by whole cells, including the decomposed dakuten.
           Before digits, only one wide letter moves to join them. */
        check_balanced_break("XY しらかば", "XY しら", 66);
        check_balanced_break("XY しらかば", "XY しら", 79);
        check_balanced_break("XY しらかは\u3099", "XY しら", 79);
        check_balanced_break("ひらがな 28", "ひらが", 68);
        check_balanced_break("かたかば 28", "かたか", 68);
        check_balanced_break("かたかは\u3099 28", "かたか", 68);
    }
    if (other_fit(Ideographs, 400, &fitted)->scale != 1 && fitted) {
        double w, h;
        isim_text_measure_f("山川。", NULL, 20, 0, OpticalSizing, 0, 1, &w, &h);
        check(fabs(w - 2.5 * .9355 * 20) < 1);
        double other, high;
        isim_text_measure_f("山川。\u2029A", NULL, 20, 0, OpticalSizing, 0, 0, &other, &high);
        check(other == w);
        examine(20, 400, "山川。");
        /* An ellipsis gets its own advance after a paragraph cut.
           The preceding punctuation keeps its shortened cell. */
        int label = OpticalSizing | BalanceLabel;
        PangoLayout *cut = layout_for_family("山川。\n次", NULL, 17, 0, label, 200, 1, 0);
        check(!strcmp(pango_layout_get_text(cut), "山川。…"));
        PangoAttrList *attrs = pango_layout_get_attributes(cut);
        check(letter_spacing_at(attrs, strlen("山川")) < 0 && !letter_spacing_at(attrs, strlen("山川。")));
        PangoLayoutLine *line = pango_layout_get_line_readonly(cut, 0);
        PangoLayoutRun *dots = g_slist_last(line->runs)->data;
        check(!item_attr(dots->item, inset_class.type));
        g_object_unref(cut);
        /* A hidden stop must not shift the visible end ellipsis or
           change which letters fit in front of it. */
        isim_text_measure_f("New York 山川、", NULL, 17, 0, label, 45, 1, &w, &h);
        isim_text_measure_f("New York 山川海", NULL, 17, 0, label, 45, 1, &other, &high);
        check(w == other && h == high);
        /* A character found only in the second face gets extra
           advance, with the same line box and mixed-script gaps. */
        struct han_fonts fonts = { 0 };
        PangoFontDescription *desc = pango_font_description_from_string("Sans 18");
        double extra = han_tracking(&fonts, desc, 0x8f66, 18);
        if (fonts.kana && fonts.han && pango_font_has_char(fonts.kana, 0x8eca) &&
            !pango_font_has_char(fonts.kana, 0x8f66) && pango_font_has_char(fonts.han, 0x8f66)) {
            check(extra > .9 && extra < 1.1 && !han_tracking(&fonts, desc, 0x8eca, 18));
            int style = OpticalSizing | BalanceLabel;
            isim_text_measure_f("山水車道", NULL, 18, 0, style, 68, 0, &w, &h);
            isim_text_measure_f("山水车道", NULL, 18, 0, style, 68, 0, &other, &high);
            check(h < 24 && high > 40);
            PangoLayout *mixed = layout_for_family("A车9", NULL, 18, 0, style, 0, 0, 0);
            int gap = letter_spacing_at(pango_layout_get_attributes(mixed), 1);
            check(fabs(gap / (double)PANGO_SCALE - (4.5 + extra)) < .002);
            g_object_unref(mixed);
            examine(18, 400, "山水车道");
        }
        g_clear_object(&fonts.kana); g_clear_object(&fonts.han);
        pango_font_description_free(desc);
        /* A wide suffix already has several possible breaks. Moving a
           Latin word down would needlessly force a third line. */
        check_balanced_break("Go to M 山川海空", "Go to M ", 67);
    }
    if (other_fit(Syllables, 400, &fitted)->scale == 1 || !fitted) return;
    for (int chars = 0; chars < 2; chars++) {
        int style = OpticalSizing | (chars ? BreakCharacters : 0);
        PangoLayout *l = layout_for_family("학교 바닷가", NULL, 20, 0, style, 64, 0, 0);
        PangoLayoutLine *last = pango_layout_get_line_readonly(l, 1);
        check(pango_layout_get_line_count(l) == 2);
        check(last && last->start_index == (int)strlen(chars ? "학교 바" : "학교 "));
        g_object_unref(l);
    }
    const char *glue[] = { "\u00a0", "\u2011", "\u2060" };
    for (unsigned i = 0; i < G_N_ELEMENTS(glue); i++) {
        char *text = g_strconcat("산 학교", glue[i], "바다", NULL);
        PangoLayout *row = layout_for_family(text, NULL, 20, 0, OpticalSizing, 84, 0, 0);
        PangoLayoutLine *last = pango_layout_get_line_readonly(row, 1);
        int edge = (int)strlen("산 학교");
        check(last && last->start_index != edge && last->start_index != edge + (int)strlen(glue[i]));
        g_object_unref(row);
        g_free(text);
    }
    PangoLayout *l = layout_for_family("해바라기", NULL, 20, 0, OpticalSizing, 40, 0, 0);
    check(pango_layout_get_line_count(l) == 2);
    g_object_unref(l);
}
/* The gap lives on the full-width cell. Keep it across ink changes
   without changing the original UTF-8 or separating a keycap. */
static void check_ideographic_space(void) {
    static const struct { const char *left, *cell, *right; int gaps; } cases[] = {
        { "8", "人", "", 1 }, { "", "日", "7", 1 }, { "A", "カ", "B", 2 }, { "9", "か\u3099", "月", 1 },
        { "3 ", "回", "", 0 }, { "", "年", "3\ufe0f\u20e3", 0 }, { "3\u20e3", "月", "", 0 },
        { "6", "호", "", 0 }, { "A", "。", "B", 0 }
    };
    for (unsigned i = 0; i < G_N_ELEMENTS(cases); i++) {
        const char *left = cases[i].left, *cell = cases[i].cell, *right = cases[i].right;
        char *s = g_strconcat(left, cell, right, NULL);
        char *markup = g_strdup_printf("<span %s size=\"24576\">%s<span foreground=\"red\">%s</span>%s</span>",
                                       family_tag, left, cell, right);
        PangoLayout *plain = layout_for_family(s, NULL, 24, 0, OpticalSizing, 0, 0, 0);
        PangoLayout *rich = layout_markup(markup, 0, 0, 0, 0);
        int spacing = letter_spacing_at(pango_layout_get_attributes(plain), (int)strlen(left));
        check(abs(spacing - cases[i].gaps * 3 * PANGO_SCALE) <= 2);
        check(!strcmp(pango_layout_get_text(rich), s) && same_script_glyphs(plain, rich));
        examine(24, 400, s);
        g_object_unref(plain); g_object_unref(rich);
        g_free(s); g_free(markup);
    }
    /* At the reported width the ellipsis has the same advance, and
       a balanced final line must not take another wide character. */
    const char *text = "1時間以内に出発";
    for (int lines = 1; lines <= 2; lines++) {
        int style = OpticalSizing | BalanceLabel | (lines == 1 ? TruncateMiddle : 0);
        for (int width = 35; width < 120; width += 8) {
            double w, h, again, high;
            isim_text_measure_f(text, NULL, 17, 0, style, width, lines, &w, &h);
            isim_text_measure_f(text, NULL, 17, 0, style, w, lines, &again, &high);
            check(w == again && h == high);
        }
    }
}

/* Use the host's own composed syllables as the oracle. A label must
   wrap and hit-test at the same cells for each spelling, but keep the
   original byte indices even when the glyph belongs to three jamo. */
static void check_hangul_clusters(void) {
    const char *nfc = "X가달국Y", *jamo = "X\u1100\u1161\u1103\u1161\u11af구\u11a8Y";
    for (int bold = 0; bold < 2; bold++) {
        double weight = bold ? .3 : 0, width, height;
        isim_text_measure_f(nfc, NULL, 20, weight, OpticalSizing, 0, 0, &width, &height);
        PangoLayout *a = layout_for_family(nfc, NULL, 20, weight, OpticalSizing, width, 0, 0);
        PangoLayout *b = layout_for_family(jamo, NULL, 20, weight, OpticalSizing, width, 0, 0);
        check(!strcmp(pango_layout_get_text(b), jamo));
        if (!pango_layout_get_unknown_glyphs_count(a)) {
            double w, h;
            isim_text_measure_f(jamo, NULL, 20, weight, OpticalSizing, 0, 0, &w, &h);
            check(w == width && h == height && !pango_layout_is_wrapped(b));
            check(!pango_layout_get_unknown_glyphs_count(b));
            const int bytes[] = { 0, 1, 7, 16, 22 };
            for (int i = 0; i < 5; i++) {
                int x, y, line, other;
                int offset = (int)(g_utf8_offset_to_pointer(nfc, i) - nfc);
                pango_layout_index_to_line_x(a, offset, FALSE, &line, &x);
                pango_layout_index_to_line_x(b, bytes[i], FALSE, &other, &y);
                check(line == other && x == y);
                check(shaped_at(a, offset, NULL) == shaped_at(b, bytes[i], NULL));
            }
        }
        g_object_unref(a);
        g_object_unref(b);
    }
    /* A mark the syllable face lacks must still get normal fallback.
       The next syllable can use the same face again. */
    PangoLayout *a = layout_for_family("가\u0301가", NULL, 17, 0, OpticalSizing, 0, 1, 0);
    PangoLayout *b = layout_for_family("\u1100\u1161\u0301\u1100\u1161", NULL, 17, 0, OpticalSizing, 0, 1, 0);
    if (!pango_layout_get_unknown_glyphs_count(a)) {
        int wa, wb;
        pango_layout_get_size(a, &wa, NULL);
        pango_layout_get_size(b, &wb, NULL);
        check(wa == wb && !pango_layout_get_unknown_glyphs_count(b));
    }
    g_object_unref(a);
    g_object_unref(b);
    /* Neither an isolated jamo nor a real font change can be pinned. */
    PangoLayout *split = layout_markup("<span font_family=\"system-ui\" size=\"17408\">\u1100<span weight=\"700\">\u1161</span></span>",
                                       0, 1, 0, 0);
    PangoAttrIterator *it = pango_attr_list_get_iterator(pango_layout_get_attributes(split));
    do { check(!pango_attr_iterator_get(it, PANGO_ATTR_FALLBACK)); } while (pango_attr_iterator_next(it));
    pango_attr_iterator_destroy(it);
    g_object_unref(split);
}

/* The bundled face lacks some standalone accents that it can compose.
   Keep kerning around the cluster and the original UTF-8 caret indices. */
static void check_composed_letters(void) {
    if (!have_ui_faces) return;
    const char *nfc = "VḀVŐŰἁὁᾧӳ";
    char *nfd = g_utf8_normalize(nfc, -1, G_NORMALIZE_NFD);
    for (int size = 13; size <= 29; size += 8) {
        double weight = size == 21 ? .3 : 0;
        PangoLayout *a = layout_for_family(nfc, NULL, size, weight, OpticalSizing, 0, 1, 0);
        PangoLayout *b = layout_for_family(nfd, NULL, size, weight, OpticalSizing, 0, 1, 0);
        check(!strcmp(nfd, pango_layout_get_text(b)) && !pango_layout_get_unknown_glyphs_count(b));
        int wa, wb;
        pango_layout_get_size(a, &wa, NULL);
        pango_layout_get_size(b, &wb, NULL);
        check(wa == wb);
        for (const char *p = nfc, *q = nfd; *p && *q; p = g_utf8_next_char(p)) {
            int i = (int)(p - nfc), j = (int)(q - nfd), line, x, y;
            check(shaped_at(a, i, NULL) == shaped_at(b, j, NULL));
            pango_layout_index_to_line_x(a, i, FALSE, &line, &x);
            pango_layout_index_to_line_x(b, j, FALSE, &line, &y);
            check(x == y);
            do { q = g_utf8_next_char(q); } while (*q && g_unichar_ismark(g_utf8_get_char(q)));
        }
        g_object_unref(a);
        g_object_unref(b);
    }
    g_free(nfd);
    /* Uncomposable accents and deliberate changes of font still fall back. */
    PangoLayout *l = layout_markup("<span font_family=\"system-ui\" size=\"17408\">O\u030bX\u030b"
                                  "U<span weight=\"700\">\u030b</span></span>", 0, 1, 0, 0);
    PangoAttrIterator *it = pango_attr_list_get_iterator(pango_layout_get_attributes(l));
    do {
        int start, end;
        pango_attr_iterator_range(it, &start, &end);
        if (end > 4) check(!pango_attr_iterator_get(it, PANGO_ATTR_FALLBACK));
    } while (pango_attr_iterator_next(it));
    pango_attr_iterator_destroy(it);
    g_object_unref(l);
}

/* These letters share their base outlines with the Latin letters.
   Each retains its own character and glyph while sharing spacing. */
static void check_shared_script_metrics(void) {
    if (!have_ui_faces) return;
    static const char *const pairs[][2] = { { "ΑΒΕΖΗΙΚΜΝΟΡΤΥΧ", "ABEZHIKMNOPTYX" },
                                           { "аеорсху", "aeopcxy" }, { "АВЕМОСТХ", "ABEMOCTX" },
                                           { "όὁ", "oo" }, { "Ёёѐ", "Еее" }, { "ḀÅK", "AAK" } };
    for (unsigned i = 0; i < G_N_ELEMENTS(pairs); i++) {
        for (int size = 13; size <= 29; size += 8) {
            PangoLayout *a = layout_for_family(pairs[i][0], NULL, size, 0, OpticalSizing, 0, 1, 0);
            PangoLayout *b = layout_for_family(pairs[i][1], NULL, size, 0, OpticalSizing, 0, 1, 0);
            int wa, wb;
            pango_layout_get_size(a, &wa, NULL);
            pango_layout_get_size(b, &wb, NULL);
            check(wa == wb && shaped_at(a, 0, NULL) != shaped_at(b, 0, NULL));
            g_object_unref(a);
            g_object_unref(b);
        }
    }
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
/* Semibold Devanagari grows horizontally as well as in stroke weight.
   Thai keeps its body width. Both keep the system baseline with digits. */
static void check_indic_metrics(void) {
    const enum other_face faces[] = { Devanagari, Thai };
    for (unsigned i = 0; i < G_N_ELEMENTS(faces); i++) {
        enum other_face face = faces[i];
        double width[2];
        int covered = 1;
        for (int bold = 0; bold < 2; bold++) {
            int index;
            const struct other_fit *fit = other_fit(face, bold ? 600 : 400, &index);
            if (!index || fit->scale == 1) covered = 0;
            double h;
            isim_text_measure_f(other_faces[face].sample, NULL, 20, bold ? .3 : 0, OpticalSizing, 0, 1, &width[bold], &h);
            check(fabs(h - pixels_up(20 * 2444 / 2048.)) < .001);
        }
        if (covered) {
            double ratio = width[1] / width[0];
            if (face == Devanagari) {
                check(ratio > 1.04 && ratio < 1.12);
                /* Per-em advances contract between caption and body sizes,
                   then level off by 23 pt. Allow one pixel of rounding. */
                double caption, body, title, display, h;
                isim_text_measure_f(other_faces[face].sample, NULL, 13, 0, OpticalSizing, 0, 1, &caption, &h);
                isim_text_measure_f(other_faces[face].sample, NULL, 17, 0, OpticalSizing, 0, 1, &body, &h);
                isim_text_measure_f(other_faces[face].sample, NULL, 23, 0, OpticalSizing, 0, 1, &title, &h);
                isim_text_measure_f(other_faces[face].sample, NULL, 32, 0, OpticalSizing, 0, 1, &display, &h);
                double relative = (caption / 13) / (display / 32);
                check(relative > 1.05 && relative < 1.08);
                check(fabs(body - 17 * 1.044 * display / 32) < 1.1 / px_scale);
                check(fabs(title - 23 * display / 32) < 1.1 / px_scale);
            } else check(fabs(ratio - 1) < .03);
        }
    }
    const char *text = "กี่๗8क॑३";
    PangoLayout *l = layout_for_family(text, NULL, 17, .3, OpticalSizing | TabularDigits, 0, 1, 0);
    int index;
    const struct other_fit *thai = other_fit(Thai, 600, &index);
    const struct other_fit *deva = other_fit(Devanagari, 600, &index);
    int digit = (int)(strchr(text, '8') - text), found = 0;
    for (GSList *r = pango_layout_get_line_readonly(l, 0)->runs; r; r = r->next) {
        PangoGlyphItem *run = r->data;
        int at = run->item->offset;
        check(run_fit(run) == (at < digit ? thai : at == digit ? NULL : deva));
        if (at == digit) { check(run->item->length == 1); found++; }
    }
    check(found == 1);
    g_object_unref(l);
    examine(16, 400, "ข้าว ๑๗ / 23");
    examine(24, 600, "गाँव ०७ / 15");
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
    static const char *first[] = { "रु. ३", "ขี่ ๙A", "รื้อ", "رِيَال", "बाँस", "\u6771\u4eac", "H\u6771", "\ud55c\uac15", "\u0928\u092e", "\U0001f30d" };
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
/* A stem and a bar overlap on the top edge. The two corners inside the overlap must
   stay square to leave a continuous edge, even when the outside corners round off. */
static void check_rounded_join(void) {
    const int corners[][2] = { { 0, 0 }, { 0, 800 }, { 200, 800 }, { 200, 0 },
                               { 100, 600 }, { 100, 800 }, { 700, 800 }, { 700, 600 } };
    struct outline o = { 0 };
    for (unsigned i = 0; i < G_N_ELEMENTS(corners); i++) {
        outline_add(&o, FT_CURVE_TAG_ON, corners[i][0], corners[i][1]);
        if (i % 4 == 3) outline_close(NULL, &o, NULL, NULL);
    }
    round_stems(&o, 200);
    int joined = 0, square = 0;
    for (int i = 0; i < o.points; i++) if (o.tag[i] == FT_CURVE_TAG_ON && o.at[i].y == 800) {
        if (o.at[i].x == 0 || o.at[i].x == 700) square++;
        if (i <= o.end[0] && o.at[i].x == 200) joined |= 1;
        if (i > o.end[0] && o.at[i].x == 100) joined |= 2;
    }
    check(o.contours == 2 && joined == 3 && !square);
    outline_free(&o);
}
/* The rounded system I loses the corners at both ends but keeps the middle of the stem.
   Check what reaches the mask, including after switching back to the plain face. */
static void check_rounded_stems(void) {
    if (!have_ui_faces) return;
    measure_context();
    const int designs[] = { 0, RoundedDesign, 0 };
    for (int weight = 400; weight <= 700; weight += 300) for (unsigned i = 0; i < G_N_ELEMENTS(designs); i++) {
        struct mask *m = glyph_mask("I", 192 / px_scale, uifont_weight(weight), OpticalSizing | designs[i], px_scale);
        check(m->w > 14 && m->h > 100);
        check(mask_at(m, m->x + 1, m->y + m->h / 2) == 255);
        for (int k = 0; k < 2; k++) {
            int y = m->y + (k ? m->h - 2 : 1);
            /* A curved cap can still antialias the second scanline. Its centre must
               contain ink there and reach solid ink one scanline farther inside. */
            int centre = m->x + m->w / 2;
            check(mask_at(m, centre, y) > 0);
            check(mask_at(m, centre, y + (k ? -1 : 1)) == 255);
            check(mask_at(m, m->x + 1, y) == (designs[i] ? 0 : 255));
            check(mask_at(m, m->x + m->w - 2, y) == (designs[i] ? 0 : 255));
        }
        g_free(m);
    }
}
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
    /* A dense row can meet more than 64 edges. Every narrow stem still contributes
       on both sides of its edge, with clear space before the next one. */
    enum { Stems = 48 };
    double stems[Stems * 5];
    for (int i = 0; i < Stems; i++) {
        double *box = stems + 5 * i;
        box[0] = 3 * i + .25; box[1] = i % 2 ? -.25 : -.5;
        box[2] = 1; box[3] = 1 - box[1]; box[4] = 1;
    }
    m = shape_mask(stems, Stems);
    for (int i = 0; i < Stems; i++) {
        int x = i * 3, part = i % 2 ? 16 : 32;
        check(mask_at(m, x, -1) == 3 * part && mask_at(m, x + 1, -1) == part &&
              mask_at(m, x, 0) == 191 && mask_at(m, x + 1, 0) == 64 && !mask_at(m, x + 2, 0));
    }
    g_free(m);
    /* Each pair of diagonals exchanges sides halfway down the row. Both
       triangles contribute to the ramp, even on a row with over 200 edges. */
    struct edges bow = { .all = g_array_new(FALSE, FALSE, sizeof(struct edge)) };
    enum { Bows = 112 };
    for (int i = Bows - 1; i >= 0; i--) {
        int x = 9 * i;
        bow.x = x; bow.y = 0;
        edge_to(&bow, x + 8, 1); edge_to(&bow, x, 1); edge_to(&bow, x + 8, 0); edge_to(&bow, x, 0);
    }
    m = edges_mask(&bow);
    for (int i = 0; i < Bows; i++) {
        int x = 9 * i;
        for (int k = 0; k < 4; k++) {
            int alpha = (int)lround(255 * (k + .5) / 4);
            check(mask_at(m, x + k, 0) == alpha && mask_at(m, x + 7 - k, 0) == alpha);
        }
        check(!mask_at(m, x + 8, 0));
    }
    g_free(m); g_array_free(bow.all, TRUE);
    struct edges none = { .all = g_array_new(FALSE, FALSE, sizeof(struct edge)) };
    m = edges_mask(&none); check(!m->w && !m->h); g_free(m); g_array_free(none.all, TRUE);
}
/* The ink of a text drawn at x, y of a surface: its box in pixels, how much there is of it and how much of that is red. */
struct ink { int x0, y0, x1, y1; double sum, red; };
enum { DirectQuarterInk = -2 };
static struct ink aligned_ink(const char *text, double size, int style, double x, double y, double turn, int align) {
    cairo_t *was = thread_cr;
    enum { W = 900, H = 420 };
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
    struct ink k = { W, H, 0, 0, 0, 0 };
    thread_cr = cairo_create(surface);
    cairo_scale(cr, px_scale, px_scale);
    if (turn) { cairo_translate(cr, x + 70, y); cairo_rotate(cr, turn); cairo_translate(cr, -x, -y); }
    double black[4] = { 0, 0, 0, 1 }, box[4] = { x, y, 280, 60 };
    if (style == DirectQuarterInk) {
        black[3] = .25;
        isim_text_draw_f(text, NULL, x, y, 280, size, 0, OpticalSizing, align, 1, black);
    } else if (style < 0) {
        void *l = isim_tl_create(text, 280, 0, 0, 0, 0, NULL, NULL);
        isim_tl_draw(l, x, y, black);
        isim_tl_free(l);
    } else isim_text_draw_box(text, box, size, 0, style, align, 1, black);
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
static struct ink ink_of(const char *text, double size, int style, double x, double y, double turn) {
    return aligned_ink(text, size, style, x, y, turn, 0);
}
/* A width changes the outlines and advances together. Standard labels keep the old alignment ABI,
   including signed leading in the style word. */
static void check_font_widths(void) {
    check(!plain_stretch("system-ui wdth=750") && !plain_stretch("\037system-ui wdth=750 roman"));
    check(!plain_stretch("\037system-ui wdth=99999999999999999999") && !plain_stretch("\037system-ui wdth=-750"));
    int tag = IsimBoxStretch | (750 << IsimStretchShift);
    check(box_stretch(tag | 2) == 750 && !box_stretch(2) && !box_stretch(-1) && !box_stretch(tag | 7));
    check(!box_stretch(ExactSize | BalanceLabel | TruncateHead | 1) && !box_stretch(tag | ExactSize));
    const char *word = "Modern 84";
    double w, h, aw, ah, x, y;
    isim_text_measure_f(word, "\037system-ui wdth=750", 17, 0, 0, 0, 0, &w, &h);
    isim_text_measure_markup("<span size=\"17408\" font_desc=\"@wdth=75.0\">Modern 84</span>", 0, 0, 0, 0, &aw, &ah);
    check(fabs(w - aw) <= 1 && h == ah);
    if (!have_ui_faces) return;
    const int widths[] = {667, 750, 875, 1000, 1250};
    const double sizes[] = {12, 17, 32.5};
    for (unsigned k = 0; k < G_N_ELEMENTS(sizes); k++) {
        double size = sizes[k], weight = k == 2 ? .56 : 0, normal, height, previous = 0;
        int style = OpticalSizing | (k == 1 ? Italic : k == 2 ? TabularDigits : 0);
        isim_text_measure_f(word, NULL, size, weight, style, 0, 0, &normal, &height);
        for (unsigned j = 0; j < G_N_ELEMENTS(widths); j++) {
            int wide = widths[j];
            char family[64], markup[192];
            snprintf(family, sizeof family, "\037system-ui wdth=%d", wide);
            snprintf(markup, sizeof markup, "<span font_family=\"%s\" size=\"%d\" weight=\"%d\"%s>%s</span>",
                     family + 1, (int)(size * PANGO_SCALE), pango_weight(weight),
                     k == 1 ? " style=\"italic\"" : k == 2 ? " font_features=\"tnum\"" : "", word);
            isim_text_measure_f(word, family, size, weight, style, 0, 0, &w, &h);
            isim_text_measure_markup(markup, 0, 0, 0, 0, &aw, &ah);
            isim_text_end_point_f(word, family, size, weight, style, 0, &x, &y);
            check(w > previous && w == aw && h == ah && h == height && fabs(w - x) < 1.1);
            check(wide == 1000 ? w == normal : fabs(w / normal - wide / 1000.) < .04);
            previous = w;
            PangoLayout *l = layout_for_family(word, family, size, weight, style, w, 1, 0);
            check(!pango_layout_is_ellipsized(l) && !pango_layout_is_wrapped(l));
            g_object_unref(l);
        }
    }
    for (int direction = 0; direction < 2; direction++) {
        const char *label = direction ? "\u200fModern 84" : word;
        struct ink plain = aligned_ink(label, 24, OpticalSizing, 0, 0, 0, 0);
        int last = 0;
        for (int a = 0; a <= 2; a++) {
            struct ink narrow = aligned_ink(label, 24, OpticalSizing, 0, 0, 0, tag | a);
            check(narrow.x1 - narrow.x0 < plain.x1 - plain.x0 && narrow.sum > .65 * plain.sum && narrow.sum < .85 * plain.sum);
            check(abs(narrow.y0 - plain.y0) <= 1 && abs(narrow.y1 - plain.y1) <= 1);
            check(a == 0 ? narrow.x0 < 5 * px_scale : narrow.x0 > last);
            if (a == 1) check(fabs(narrow.x0 + narrow.x1 - 280 * px_scale) < 5 * px_scale);
            if (a == 2) check(narrow.x1 > 275 * px_scale);
            last = narrow.x0;
            int style = OpticalSizing | BalanceLabel | (-84 * 512) | (a == 0 ? TruncateHead : a == 1 ? TruncateMiddle : 0);
            PangoLayout *l = layout_for_family(label, NULL, 24, 0, style, 50, 1, tag | a);
            check(pango_layout_get_spacing(l) == -84 * (PANGO_SCALE / 64) && pango_layout_is_ellipsized(l));
            check(pango_layout_get_ellipsize(l) == (a == 0 ? PANGO_ELLIPSIZE_START : a == 1 ? PANGO_ELLIPSIZE_MIDDLE : PANGO_ELLIPSIZE_END));
            g_object_unref(l);
        }
    }
    /* A named family between two system runs has its own scale. A fallback script does too. */
    struct optical found;
    PangoLayout *mixed = layout_markup_size("<span size=\"17408\" font_family=\"system-ui wdth=750\">A"
        "<span font_family=\"Adwaita Sans\">B</span><span font_family=\"system-ui wdth=1250\">C</span></span>", 0, 0, 0, 0, &found);
    check(!found.same);
    int n = 0;
    for (GSList *r = pango_layout_get_line_readonly(mixed, 0)->runs; r; r = r->next, n++) {
        int sx, sy;
        hb_font_get_scale(pango_font_get_hb_font(((PangoLayoutRun *)r->data)->item->analysis.font), &sx, &sy);
        check(n < 3 && fabs(sx / (double)sy - (.75 + .25 * n)) < .001);
    }
    check(n == 3);
    g_object_unref(mixed);
    isim_text_measure_f("سلام", NULL, 17, 0, OpticalSizing, 0, 0, &w, &h);
    isim_text_measure_f("سلام", "\037system-ui wdth=750", 17, 0, OpticalSizing, 0, 0, &aw, &ah);
    check(w == aw && h == ah);
}
/* The italic starts with the scaled bundled outline, before upright capital
   stems are trimmed. For a polygon its area follows directly from the vertices,
   independent of both the shear and the rasterizer. Use the mask's 4x scale. */
static double straight_source_area(PangoFont *font, PangoGlyph glyph, double size, double weight) {
    struct outline o = { 0 };
    hb_draw_funcs_t *draw = hb_draw_funcs_create();
    hb_draw_funcs_set_move_to_func(draw, outline_point, NULL, NULL);
    hb_draw_funcs_set_line_to_func(draw, outline_point, NULL, NULL);
    hb_draw_funcs_set_close_path_func(draw, outline_close, NULL, NULL);
    hb_font_draw_glyph(pango_font_get_hb_font(font), glyph, draw, &o);
    hb_draw_funcs_destroy(draw);
    double part[6];
    ui_designs(size, pango_weight(weight), UIText, part);
    align_stems(&o, 0, size * PANGO_SCALE / 2048, size, part);
    double twice = 0;
    for (int n = 0, first = 0; n < o.contours; first = o.end[n++] + 1) {
        int last = o.end[n];
        for (int i = first, j = last; i <= last; j = i++)
            twice += (double)o.at[j].x * o.at[i].y - (double)o.at[i].x * o.at[j].y;
    }
    outline_free(&o);
    return fabs(twice) * .5 * 255 * 16 / (PANGO_SCALE * PANGO_SCALE);
}
/* Measure the lean of the ink independently of Fontconfig. A horizontal shear adds its slope to
   cov(x,y)/var(y) without changing the ink area. Report the horizontal offset from the cell centre in ems. */
struct italic_ink { double slope, x, area, source; };
static struct italic_ink measure_italic_ink(const char *text, double size, double weight, int style) {
    PangoLayout *l = layout_for_family(text, NULL, size, weight, OpticalSizing | style, 0, 0, 0);
    PangoGlyphItem *run = pango_layout_get_line_readonly(l, 0)->runs->data;
    PangoFont *font = run->item->analysis.font;
    PangoGlyph glyph = run->glyphs->glyphs[0].glyph;
    struct mask *m = letter_mask(font, glyph, NULL, 0, 4, 0);
    double sum = 0, x = 0, y = 0, yy = 0, xy = 0;
    for (int j = 0; j < m->h; j++) for (int i = 0; i < m->w; i++) {
        double a = m->px[j * m->w + i], u = m->x + i + .5, v = -(m->y + j + .5);
        sum += a; x += a * u; y += a * v; yy += a * v * v; xy += a * u * v;
    }
    double advance = hb_font_get_glyph_h_advance(pango_font_get_hb_font(font), glyph) / (double)PANGO_SCALE;
    double source = !style && *text == 'H' ? straight_source_area(font, glyph, size, weight) : sum;
    g_free(m);
    g_object_unref(l);
    assert(sum > 0 && yy * sum > y * y);
    return (struct italic_ink){ (xy * sum - x * y) / (yy * sum - y * y), (x / sum / 4 - advance / 2) / size, sum, source };
}
static void check_italic_bowls(void) {
    if (!have_ui_faces) return;
    measure_context();
    static const char *letters[] = { "H", "o", "O", "0" };
    for (int size = 17; size <= 28; size += 11) for (int w = 100; w <= 900; w += 100) {
        for (unsigned i = 0; i < G_N_ELEMENTS(letters); i++) {
            int style = *letters[i] == '0' ? TabularDigits : 0;
            struct italic_ink plain = measure_italic_ink(letters[i], size, uifont_weight(w), style);
            struct italic_ink italic = measure_italic_ink(letters[i], size, uifont_weight(w), style | Italic);
            double lean = italic.slope - plain.slope;
            /* A straight stem keeps its full 12 degrees. A round bowl still leans right, but less. */
            if (*letters[i] == 'H') check(fabs(lean - tan(12 * M_PI / 180)) < .005);
            else check(lean > .09 && lean < .19);
            check(fabs(italic.area / plain.source - 1) < .01);
            /* The lowercase body stays centred in its own advance, including at display sizes. */
            if (*letters[i] == 'o') check(fabs(italic.x - plain.x) < .0015);
        }
    }
}
/* Semibold grows the fitted advances of both scripts. A heavier
   fallback must not squeeze the sample back to its regular width. */
static void check_rtl_weights(void) {
    const enum other_face faces[] = { Arabic, Hebrew, ArabicDigit, ArabicNarrow };
    for (unsigned i = 0; i < G_N_ELEMENTS(faces); i++) {
        const char *sample = other_faces[faces[i]].sample;
        PangoLayout *normal = layout_for_family(sample, NULL, 20, 0, OpticalSizing, 0, 1, 0);
        PangoLayout *heavy = layout_for_family(sample, NULL, 20, .3, OpticalSizing, 0, 1, 0);
        if (!pango_layout_get_unknown_glyphs_count(normal) && !pango_layout_get_unknown_glyphs_count(heavy)) {
            int a, b;
            pango_layout_get_size(normal, &a, NULL);
            pango_layout_get_size(heavy, &b, NULL);
            check(b > a && b < 1.1 * a);
        }
        g_object_unref(normal);
        g_object_unref(heavy);
    }
}
/* A narrow figure keeps the baseline and height of a full figure. An
   explicit tabular request uses one fit throughout the number. Check
   selection even on hosts without coverage, advances only with a face. */
static void check_arabic_figures(void) {
    int index;
    const struct other_fit *slim = other_fit(ArabicNarrow, 400, &index);
    const struct other_fit *full = other_fit(ArabicDigit, 400, &index);
    for (int fixed = 0; fixed < 2; fixed++) {
        int style = OpticalSizing | (fixed ? TabularDigits : 0);
        PangoLayout *plain = layout_for_family("٠١٨٦", NULL, 20, 0, style, 0, 1, 0);
        char *markup = g_strdup_printf("<span %s size=\"20480\"%s>٠١٨٦</span>", family_tag,
                                       fixed ? " font_features=\"tnum\"" : "");
        PangoLayout *rich = layout_markup(markup, 0, 1, 0, 0);
        g_free(markup);
        check(same_script_glyphs(plain, rich));
        if (!fixed) {
            PangoLayout *off = layout_markup("<span font_family=\"system-ui\" size=\"20480\" font_features=\"tnum=0\">٠١٨٦</span>", 0, 1, 0, 0);
            check(same_script_glyphs(plain, off));
            g_object_unref(off);
        } else {
            PangoAttrIterator *it = pango_attr_list_get_iterator(pango_layout_get_attributes(plain));
            PangoAttrFontFeatures *features = (PangoAttrFontFeatures *)pango_attr_iterator_get(it, PANGO_ATTR_FONT_FEATURES);
            check(features && !strcmp(features->features, "tnum"));
            check(!pango_attr_iterator_get(it, PANGO_ATTR_LETTER_SPACING));
            pango_attr_iterator_destroy(it);
        }
        for (GSList *r = pango_layout_get_line_readonly(plain, 0)->runs; r; r = r->next) {
            PangoGlyphItem *run = r->data;
            check(run_fit(run) == (fixed || run->item->offset >= 4 ? full : slim));
            if (!fixed && run->item->offset < 4) check(run->item->offset + run->item->length <= 4);
        }
        g_object_unref(plain);
        g_object_unref(rich);
    }
    if (slim->scale == 1 || full->scale == 1) return;
    struct ink one = ink_of("١", 36, OpticalSizing, 10, 10, 0);
    struct ink two = ink_of("٢", 36, OpticalSizing, 10, 10, 0);
    check(abs(one.y0 - two.y0) <= 2 && abs(one.y1 - two.y1) <= 2);
    double narrow, wide, height;
    isim_text_measure_f("٠١", NULL, 24, 0, OpticalSizing, 0, 1, &narrow, &height);
    isim_text_measure_f("٢٣٤٥٦٧٨٩", NULL, 24, 0, OpticalSizing, 0, 1, &wide, &height);
    double ratio = (narrow / 2) / (wide / 8);
    check(ratio > .4 && ratio < .7);
}
/* A change of colour can split a cell run in Pango. Its two
   pieces must keep the same advances and placement. */
static void check_cell_positions(void) {
    measure_context();
    static const char *words[] = { "水火風空山川", "さくら水たまご", "바다와숲" };
    static const int sizes[] = { 15, 21, 32 };
    for (unsigned i = 0; i < G_N_ELEMENTS(words); ++i) for (unsigned j = 0; j < G_N_ELEMENTS(sizes); ++j) {
        PangoLayout *l = layout_for_family(words[i], NULL, sizes[j], .3, OpticalSizing, 0, 1, 0);
        for (int split = 0; split < 2; ++split) {
            if (split) {
                PangoAttrList *a = pango_attr_list_copy(pango_layout_get_attributes(l));
                add_text_attr(a, pango_attr_foreground_new(0, 0, 65535), 0, g_utf8_offset_to_pointer(words[i], 2) - words[i]);
                pango_layout_set_attributes(l, a);
                pango_attr_list_unref(a);
            }
            PangoLayoutLine *line = pango_layout_get_line(l, 0);
            int covered = 1, n = 0;
            PangoGlyphGeometry before[32];
            for (GSList *r = line->runs; r; r = r->next) {
                PangoGlyphItem *run = r->data;
                const struct other_fit *f = run_fit(run);
                int fixed;
                if (!f || (f->across <= 0 && f->up <= 0) || !has_outlines(run) ||
                    glyph_placement(run, &fixed) != GLYPH_WHOLE) { covered = 0; break; }
                for (int k = 0; k < run->glyphs->num_glyphs; ++k) {
                    if (n == 32) { covered = 0; break; }
                    before[n++] = run->glyphs->glyphs[k].geometry;
                }
            }
            if (!covered || !n) continue;
            snap_glyphs(line, .375, 0, NULL);
            int pos = 0, first = 0;
            for (GSList *r = line->runs; r; r = r->next) {
                PangoGlyphString *s = ((PangoGlyphItem *)r->data)->glyphs;
                for (int k = 0; k < s->num_glyphs; ++k, ++pos) {
                    PangoGlyphGeometry a = s->glyphs[k].geometry;
                    check(a.width == before[pos].width && a.y_offset == before[pos].y_offset);
                    int dx = a.x_offset - before[pos].x_offset;
                    if (pos == 0) first = dx;
                    check(abs(dx - first) <= 1);
                }
            }
            snap_undo(line);
            pos = 0;
            for (GSList *r = line->runs; r; r = r->next) {
                PangoGlyphString *s = ((PangoGlyphItem *)r->data)->glyphs;
                for (int k = 0; k < s->num_glyphs; ++k, ++pos)
                    check(s->glyphs[k].geometry.x_offset == before[pos].x_offset);
            }
        }
        g_object_unref(l);
    }
}

/* Condensing Arabic from text to display sizes should preserve height.
   Divide covered ink area by the shaped advance to factor out the width.
   This also counts antialiased tips in pointed faces at small sizes.
   A cached mask must survive intervening draws at another optical size. */
static void check_fitted_script_ink(void) {
    int index;
    if (other_fit(Arabic, 400, &index)->scale != 1 && index) {
        double reference = 0;
        const int sizes[] = { 13, 20, 30, 44, 64 };
        for (unsigned i = 0; i < G_N_ELEMENTS(sizes); i++) {
            double size = sizes[i];
            struct ink before = ink_of("ا", size, OpticalSizing, 20, 20, 0);
            struct ink word = ink_of("صَبَاح", size + 3, OpticalSizing, 20, 20, 0);
            struct ink after = ink_of("ا", size, OpticalSizing, 20, 20, 0);
            check(before.y0 == after.y0 && before.y1 == after.y1 && before.sum == after.sum);
            check(word.sum > before.sum);
            PangoLayout *l = layout_for_family("ا", NULL, size, 0, OpticalSizing, 0, 1, 0);
            int advance;
            pango_layout_get_size(l, &advance, NULL);
            g_object_unref(l);
            check(advance > 0 && before.sum > 0);
            double normalized = before.sum / (size * MAX(1, advance));
            if (i == 0) reference = normalized;
            else check(fabs(normalized - reference) < .015 * reference);
        }
    }
    static const struct { const char *word; int medial; } joins[] = {
        { "مَكْتَب", 1 }, { "دَوَاء", 0 }, { "بِت", 0 }, { "بِتك", 1 }, { "بِت\u200cك", 0 },
        { "ب\u200dت", 1 }, { "بـت", 1 },
    };
    for (unsigned i = 0; i < G_N_ELEMENTS(joins); i++) {
        const char *word = joins[i].word;
        /* With no measured terminals the only change is to runs with no medial joins. */
        double growth = arabic_run_growth(word, word + strlen(word), &(struct other_fit){ 0 }, 1);
        check(growth == (joins[i].medial ? 1 : .985));
    }
    /* Final yeh takes more space than an isolated yeh. Keep the join
       and the vowel marks and adjust the word as a unit. */
    {
        struct other_fit fit = { .yeh = .60 };
        const char *word = "كِتَابِي";
        double growth = arabic_run_growth(word, word + strlen(word), &fit, 1);
        check(growth > 1 && growth <= 1.09);
        const char *plain = "كتابي", *separated = "كتاب\u200cي";
        check(arabic_run_growth(plain, plain + strlen(plain), &fit, 1) == growth);
        check(arabic_run_growth(separated, separated + strlen(separated), &fit, 1) == 1);
    }
    /* Fullwidth stops keep a full cell next to kana and in isolation. */
    PangoLayout *stops = layout_for_family("．，", NULL, 24, 0, OpticalSizing, 0, 1, 0);
    if (!pango_layout_get_unknown_glyphs_count(stops)) {
        int width;
        pango_layout_get_size(stops, &width, NULL);
        check(fabs(width / (48. * PANGO_SCALE) - .965) < .01);
    }
    g_object_unref(stops);
    const char *const samples[] = { "בֵּית סֵפֶר", "มื้อเช้า", "छुट्टियाँ", "一緒，遠足．", "우체국" };
    for (unsigned i = 0; i < G_N_ELEMENTS(samples); i++) {
        examine(15, 400, samples[i]);
        examine(20, 600, samples[i]);
        examine(33, 400, samples[i]);
    }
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
    /* Both small and display strikes centre on the capital height. Drawing a
       retained layout must not move it again or change the advance. */
    static const int sizes[] = { 13, 17, 23, 32, 64, 96 };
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
            /* Measured centres fall 0.34–0.36 em above the baseline,
               including at body sizes where the unadjusted strike sits high. */
            double above = (centre + before.y_offset - g->geometry.y_offset) / (size * (double)PANGO_SCALE);
            check(above > .34 && above < .36);
            check(g->geometry.width == before.width && g->geometry.x_offset == before.x_offset);
            offset_emoji(line, 1);
            check(g->geometry.y_offset == before.y_offset && g->geometry.x_offset == before.x_offset);
            /* A tiny rotation disables TextKit pixel snapping without visibly moving the ink. */
            char globe[128];
            snprintf(globe, sizeof globe, "<span size=\"%d\" font_family=\"system-ui\">\U0001f30d</span>", size * PANGO_SCALE);
            struct ink flat = ink_of(globe, size, -1, 10, 10, 0), turned = ink_of(globe, size, -1, 10, 10, .00001);
            check(flat.sum > 0 && turned.sum > 0 && abs(flat.y0 - turned.y0) <= 1 && abs(flat.y1 - turned.y1) <= 1);
            /* The centre of the painted strike agrees with a capital in
               the same UIKit line box. Separate TextKit layouts may have
               different baselines, so compare those to their own query. */
            struct ink icon = ink_of("\U0001f30d", size, OpticalSizing, 10, 10, 0);
            struct ink italic = ink_of("\U0001f30d", size, OpticalSizing | Italic, 10, 10, 0);
            check(abs(icon.x0 - italic.x0) <= 1 && abs(icon.x1 - italic.x1) <= 1);
            struct ink capital = ink_of("H", size, OpticalSizing, 10, 10, 0);
            check(fabs(.5 * (icon.y0 + icon.y1 - capital.y0 - capital.y1)) <= 1.5 + .015 * size * px_scale);
            int start, len;
            double line_box[4], base;
            void *layout = isim_tl_create(globe, 280, 0, 0, 0, 0, NULL, NULL);
            isim_tl_line(layout, 0, &start, &len, line_box, &base);
            double distance = (base + 10) * px_scale - .5 * (flat.y0 + flat.y1);
            check(fabs(distance - .35 * size * px_scale) <= 1.5 + .015 * size * px_scale);
            isim_tl_free(layout);
            char faint[160];
            snprintf(faint, sizeof faint, "<span fgalpha=\"16384\" size=\"%d\" font_family=\"system-ui\">\U0001f30d</span>", size * PANGO_SCALE);
            struct ink quarter = ink_of(faint, size, -1, 10, 10, 0);
            check(quarter.sum > .24 * flat.sum && quarter.sum < .26 * flat.sum);
            struct ink direct = ink_of("\U0001f30d", size, DirectQuarterInk, 10, 10, 0);
            check(direct.sum > .24 * flat.sum && direct.sum < .26 * flat.sum);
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
    }
    PangoLayout *l = layout_for_family("one Hamburgers", NULL, 17, 0, OpticalSizing | BalanceLabel, 95, 0, 0);
    check(pango_layout_get_line_count(l) == 2 && pango_layout_get_line_readonly(l, 1)->start_index == 4);
    g_object_unref(l);
    l = layout_for_family("Ham\u00adburgers", NULL, 17, 0, OpticalSizing | BalanceLabel, 65, 0, 0);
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
/* Redrawing a two-line label must hide the same letters. Check a break
   forced by balancing and a natural break where the ellipsis alone moves. */
static void check_balanced_ellipsis(void) {
    static const struct { const char *text; double width; int must_cut; } labels[] = {
        { "Sunny 🌧\ufe0e outside", 70, 0 }, { "Wait on platform", 64, 0 },
        { "Wait on platform seven", 64, 1 }  /* Force a cut even with a narrower fallback. */
    };
    int style = OpticalSizing | BalanceLabel;
    for (unsigned k = 0; k < G_N_ELEMENTS(labels); k++) {
        const char *text = labels[k].text;
        double width = labels[k].width, w, h, again, high;
        isim_text_measure_f(text, NULL, 17, 0, style, width, 2, &w, &h);
        isim_text_measure_f(text, NULL, 17, 0, style, w, 2, &again, &high);
        check(w <= width && w == again && h == high);
        int cut[2] = { -1, -1 }, start[2];
        for (int i = 0; i < 2; i++) {
            PangoLayout *l = layout_for_family(text, NULL, 17, 0, style, i ? w : width, 2, 0);
            PangoLayoutLine *last = pango_layout_get_line_readonly(l, 1);
            check(pango_layout_get_line_count(l) == 2);
            start[i] = last ? last->start_index : -1;
            for (GSList *r = last ? last->runs : NULL; r; r = r->next) {
                PangoLayoutRun *run = r->data;
                if (run->item->analysis.flags & PANGO_ANALYSIS_FLAG_IS_ELLIPSIS) cut[i] = run->item->offset;
            }
            g_object_unref(l);
        }
        if (labels[k].must_cut) check(cut[0] >= 0);
        check(cut[0] == cut[1]);
        if (cut[0] >= 0) check(start[0] == start[1]);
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
    /* A moved syllable must not force an extra line for a pictograph.
       Measure the alternative locally so this also covers fallback fonts. */
    {
        const char *label = "Mountain 🚲 and sky";
        int style = OpticalSizing | BalanceLabel;
        for (int width = 46; width <= 64; width += 2) {
            PangoLayout *plain = layout_for_family(label, NULL, 17, 0, style, width, 0, 0);
            PangoLayout *split = layout_for_family(label, NULL, 17, 0, style | Hyphenates, width, 0, 0);
            check(pango_layout_get_line_count(split) <= pango_layout_get_line_count(plain));
            g_object_unref(plain); g_object_unref(split);
        }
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
    /* The colon separates two numeric fields. A decimal still counts as one word. */
    {
        double room;
        isim_text_measure_f("Boarding at", NULL, 17, 0, OpticalSizing, 0, 0, &room, &h);
        PangoLayout *time = layout_for_family("Boarding at 9:42.", NULL, 17, 0, OpticalSizing | BalanceLabel, room + 1, 0, 0);
        PangoLayout *number = layout_for_family("Boarding at 9.42.", NULL, 17, 0, OpticalSizing | BalanceLabel, room + 1, 0, 0);
        check(pango_layout_get_line_count(time) == 2 && pango_layout_get_line_readonly(time, 1)->start_index == 12);
        check(pango_layout_get_line_count(number) == 2 && pango_layout_get_line_readonly(number, 1)->start_index == 9);
        PangoLayout *code = layout_for_family("Boarding at 1:2a", NULL, 17, 0, OpticalSizing | BalanceLabel, room + 1, 0, 0);
        check(pango_layout_get_line_count(code) == 2 && pango_layout_get_line_readonly(code, 1)->start_index == 9);
        g_object_unref(time); g_object_unref(number); g_object_unref(code);
    }
    /* The raised colon opens a gap before the five. That gap counts
       when a final time just misses the measured line width. */
    if (have_ui_faces) {
        struct ui_pens pens;
        ui_pens_for(&pens, 17, 400, UIText, 0);
        double room = single_line_width("Arrives 9:52", &pens);
        const char *s = "Platform Arrives 9:52";
        int style = OpticalSizing | BalanceLabel | Hyphenates;
        PangoLayout *fit = layout_for_family(s, NULL, 17, 0, style, room, 0, 0);
        PangoLayout *narrow = layout_for_family(s, NULL, 17, 0, style, room - .1, 0, 0);
        PangoLayout *limited = layout_for_family(s, NULL, 17, 0, style, room - .1, 2, 0);
        check(pango_layout_get_line_count(fit) == 2);
        check(pango_layout_get_line_count(narrow) == 3 && pango_layout_get_line_readonly(narrow, 2)->start_index == 17);
        check(pango_layout_get_line_count(limited) == 2 && !pango_layout_is_ellipsized(limited));
        g_object_unref(fit); g_object_unref(narrow); g_object_unref(limited);
        /* Narrowing for the final time would move the first paragraph's
           break even though the second paragraph still starts at the same byte. */
        PangoLayout *two = layout_for_family("Arrives 9:52 at HQ\nArrives 9:52", NULL, 17, 0, style, room - .1, 0, 0);
        check(pango_layout_get_line_count(two) == 3 &&
              pango_layout_get_line_readonly(two, 1)->start_index == 13);
        g_object_unref(two);
    }
    /* The left and right edges stay visual when the paragraph direction changes.
       Test a digit with system spacing against both an untracked and a tracked Hebrew letter. */
    for (int align = 0; align <= 2; align += 2) {
        PangoLayout *l = layout_for_family("שער 4\nרציף 4\nGate 4", NULL, 17, 0, OpticalSizing, 200, 0, align);
        PangoLayoutIter *it = pango_layout_get_iter(l);
        do {
            PangoLayoutLine *line = pango_layout_iter_get_line_readonly(it);
            PangoRectangle box; pango_layout_iter_get_line_extents(it, NULL, &box);
            double digit = system_spacing(17, 0);
            double other = line->resolved_dir != PANGO_DIRECTION_RTL ? digit : line->start_index ? -84. * 17 / 2048 : 0;
            double spacing = (digit + other) / 2;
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
static const char *serif = "New York,Liberation Serif,Tinos,Times New Roman,Noto Serif,DejaVu Serif,serif";
static void check_serif_size(void) {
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
/* A serif label and the same attributed text share the system line box, even
   across fallback runs. Compare the ink with an independently placed baseline. */
static void check_serif_lines(void) {
    const struct { const char *text; double size, weight; int style; } samples[] = {
        { "H", 11, 0, 0 }, { "Été", 17, .3, 0 }, { "Δίκη", 22.5, .4, Italic },
        { "Буква", 34, 0, Italic }, { "A 東京", 17, .4, 0 }, { "A שלום", 19, 0, 0 }
    };
    cairo_t *was = thread_cr;
    enum { W = 480, H = 150 };
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
    thread_cr = cairo_create(surface);
    cairo_scale(cr, px_scale, px_scale);
    double black[] = { 0, 0, 0, 1 };
    for (unsigned i = 0; i < G_N_ELEMENTS(samples); i++) {
        const char *text = samples[i].text;
        double size = samples[i].size, weight = samples[i].weight, w, h, wm, hm;
        int style = OpticalSizing | samples[i].style;
        char span[512];
        snprintf(span, sizeof span, "<span font_family=\"system-ui\" size=\"%d\"><span font_family=\"%s\" weight=\"%d\"%s>%s</span></span>",
                 (int)(size * PANGO_SCALE), serif, pango_weight(weight), style & Italic ? " style=\"italic\"" : "", text);
        isim_text_measure_f(text, serif, size, weight, style, 0, 1, &w, &h);
        isim_text_measure_markup(span, 0, 1, 0, 0, &wm, &hm);
        check(w == wm && h == hm && h == pixels_up(2444 / 2048. * size));
        PangoLayout *l = layout_for_family(text, serif, size, weight, style, w, 1, 0);
        check(!pango_layout_is_wrapped(l) && !pango_layout_is_ellipsized(l));
        unsigned char *reference = NULL;
        for (int pass = 0; pass < 3; pass++) {
            cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR); cairo_paint(cr);
            cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
            if (!pass) {
                cairo_set_source_rgb(cr, 0, 0, 0);
                double base = 2 + pixel(1950 / 2048. * size);
                PangoLayoutLine *line = pango_layout_get_line_readonly(l, 0);
                if (pango_layout_get_context(l) == optical_ctx) {
                    double lead = .5 * letter_spacing_at(pango_layout_get_attributes(l), 0) / PANGO_SCALE;
                    show_line(line, 2 + lead, base);
                } else {
                    cairo_move_to(cr, 2, base);
                    pango_cairo_show_layout_line(cr, line);
                }
            } else if (pass == 1) isim_text_draw_f(text, serif, 2, 2, w, size, weight, style, 0, 1, black);
            else isim_text_draw_markup(span, 2, 2, w, 1, 0, 0, black);
            cairo_surface_flush(surface);
            unsigned char *px = cairo_image_surface_get_data(surface);
            size_t bytes = (size_t)cairo_image_surface_get_stride(surface) * H;
            if (!pass) reference = g_memdup2(px, bytes);
            else check(!memcmp(reference, px, bytes));
        }
        g_free(reference);
        g_object_unref(l);
    }
    cairo_destroy(thread_cr); cairo_surface_destroy(surface); thread_cr = was;
    double x, y, w, h;
    int style = OpticalSizing | (64 << 9);
    isim_text_end_point_f("A 東京\nB\n", serif, 17, 0, style, 0, &x, &y);
    isim_text_measure_f("A 東京\nB\n", serif, 17, 0, style, 0, 0, &w, &h);
    check(y == 2 * (2444 / 2048. * 17 + 1) && h == pixels_up(y + 2444 / 2048. * 17));
    /* A width between pixels can end in a break space. Count the same part of
       that space for the plain label and the attributed one at its own width. */
    const char *phrase = "Over the water and across two bridges";
    char markup[512];
    snprintf(markup, sizeof markup, "<span font_family=\"system-ui\" size=\"17408\" weight=\"400\"><span font_family=\"%s\">%s</span></span>", serif, phrase);
    /* Verify the cascade itself, even when a local serif face hides a fallback mismatch. */
    PangoLayout *plain = layout_for_family(phrase, serif, 17, 0, OpticalSizing, 0, 1, 0);
    PangoLayout *rich = layout_markup(markup, 0, 1, 0, 0);
    PangoAttrIterator *fonts = pango_attr_list_get_iterator(pango_layout_get_attributes(rich));
    PangoAttrString *family = (PangoAttrString *)pango_attr_iterator_get(fonts, PANGO_ATTR_FAMILY);
    check(family && !strcmp(family->value, pango_font_description_get_family(pango_layout_get_font_description(plain))));
    pango_attr_iterator_destroy(fonts);
    g_object_unref(rich); g_object_unref(plain);
    double wm, hm;
    isim_text_measure_f(phrase, serif, 17, 0, OpticalSizing, 87.25, 0, &w, &h);
    isim_text_measure_markup(markup, 87.25, 0, 0, 0, &wm, &hm);
    check(w == wm && h == hm && w <= 87.25);
    isim_text_measure_markup(markup, w, 0, 0, 0, &wm, &hm);
    check(h == hm);
    /* The effective family can change after the last serif span, or occur more than 64 times. */
    GString *many = g_string_new("<span font_family=\"system-ui\" size=\"25600\">");
    for (int i = 0; i < 70; i++) g_string_append_printf(many, "<span font_family=\"%s\" size=\"25600\">H</span>", serif);
    g_string_append(many, "<span font_family=\"monospace\">M</span></span>");
    PangoLayout *l = layout_markup(many->str, 0, 0, 0, 0);
    PangoAttrIterator *it = pango_attr_list_get_iterator(pango_layout_get_attributes(l));
    do {
        int from, end; pango_attr_iterator_range(it, &from, &end);
        if (from >= 71) break;
        PangoAttrSize *size = (PangoAttrSize *)pango_attr_iterator_get(it, PANGO_ATTR_SIZE);
        check(size && size->size == (int)(25600 * (from == 70 ? 1 : serif_scale(serif))));
    } while (pango_attr_iterator_next(it));
    pango_attr_iterator_destroy(it); g_object_unref(l); g_string_free(many, TRUE);
}
/* Return ink width in points and check that repeating the letter leaves a gap. */
static double serif_ink_width(const char *letter, double size, double weight) {
    PangoLayout *l = layout_for_family(letter, serif, size, weight, OpticalSizing, 0, 1, 0);
    PangoGlyphItem *run = pango_layout_get_line_readonly(l, 0)->runs->data;
    struct outline o = { 0 };
    letter_outline(&o, run->item->analysis.font, run->glyphs->glyphs[0].glyph, run_fit(run), size);
    double box[4], x, y;
    outline_box(&o, box);
    isim_text_end_point_f(letter, serif, size, weight, OpticalSizing, 0, &x, &y);
    check(box[2] > box[0] && box[2] - box[0] < x * PANGO_SCALE);
    outline_free(&o);
    g_object_unref(l);
    return (box[2] - box[0]) / PANGO_SCALE;
}
/* Different spacing on adjoining serif letters must not lose their pair.
   Compare unrounded pen distances, including a colour boundary and an
   explicitly unkerned span. */
static void check_serif_pairs(void) {
    if (serif_scale(serif) == 1) return;
    const char *pairs[] = { "ro", "te", "wa", "Ve", "Po" };
    const double weights[] = { 0, .3, .4 };
    double width, h, x, y;
    for (unsigned j = 0; j < G_N_ELEMENTS(weights); j++) {
        double weight = weights[j], size = 20 + 5 * j;
        for (unsigned i = 0; i < G_N_ELEMENTS(pairs); i++) {
            const char *pair = pairs[i];
            char left[] = { pair[0], 0 }, span[512];
            double a, b;
            isim_text_end_point_f(left, serif, size, weight, OpticalSizing, 0, &a, &y);
            isim_text_end_point_f(pair + 1, serif, size, weight, OpticalSizing, 0, &b, &y);
            isim_text_end_point_f(pair, serif, size, weight, OpticalSizing, 0, &x, &y);
            check(x < a + b - size * .01 && x > a + b - size * .06);
            snprintf(span, sizeof span, "<span font_family=\"system-ui\" size=\"%d\"><span font_family=\"%s\" weight=\"%d\" "
                                        "font_features=\"kern=0\">%s</span></span>",
                     (int)(size * PANGO_SCALE), serif, pango_weight(weight), pair);
            isim_text_measure_markup(span, 0, 1, ExactSize, 0, &width, &h);
            check(fabs(width - a - b) < .01);
            snprintf(span, sizeof span, "<span font_family=\"system-ui\" size=\"%d\"><span font_family=\"%s\" weight=\"%d\" "
                                        "letter_spacing=\"1024\">%c<span foreground=\"#883300\">%c</span></span></span>",
                     (int)(size * PANGO_SCALE), serif, pango_weight(weight), pair[0], pair[1]);
            isim_text_measure_markup(span, 0, 1, ExactSize, 0, &width, &h);
            check(fabs(width - x - 2) < .01);
        }
        /* Wide shoulders and short diagonal serifs both need
           clearance even after the outline has been expanded or shrunk. */
        serif_ink_width("m", size, weight);
        serif_ink_width("v", size, weight);
        /* Combining marks on either side of a pair do not interrupt it. */
        isim_text_end_point_f("řé", serif, size, weight, OpticalSizing, 0, &x, &y);
        isim_text_end_point_f("r\314\214e\314\201", serif, size, weight, OpticalSizing, 0, &width, &y);
        check(fabs(width - x) < .01);
    }
    /* Times gives c and e the same width. The open bowl needs less
       room in regular text. The difference adds up in a long label. */
    isim_text_end_point_f("cccccc", serif, 18, 0, OpticalSizing, 0, &x, &y);
    isim_text_end_point_f("eeeeee", serif, 18, 0, OpticalSizing, 0, &width, &y);
    check(width > x + 1 && width < x + 5);
}
/* The double diagonal needs room for both sets of serifs. Its ink
   should have more reach than the single diagonal, without colliding
   with the next copy. Test the shape and the layout independently. */
static void check_serif_diagonals(void) {
    if (serif_scale(serif) == 1) return;
    serif_ink_width("v", 40, 0);
    const double weights[] = { 0, .3, .4 };
    const char *sample = "Willows in bloom, wide windows over a snowy meadow.";
    const char *letters[] = { "v", "w", "W", "o" };
    for (unsigned j = 0; j < G_N_ELEMENTS(weights); j++) {
        double size = 17.5 + 6 * j, weight = weights[j], x, y, w, h;
        double ink[G_N_ELEMENTS(letters)];
        for (unsigned i = 0; i < G_N_ELEMENTS(letters); i++)
            ink[i] = serif_ink_width(letters[i], size, weight);
        check(ink[1] > 1.5 * ink[0] && ink[2] > ink[1]);
        /* With equal letters, the space between consecutive outlines is
           their pen distance less the ink width. Compare the actual pens
           at the top of two diagonals, including Pango's half tracking. */
        PangoLayout *pair = layout_for_family("ww", serif, size, weight, OpticalSizing, 0, 1, 0);
        double pens[2] = { 0 }, pen = 0;
        int count = 0;
        for (GSList *r = pango_layout_get_line_readonly(pair, 0)->runs; r; r = r->next) {
            const PangoGlyphString *glyphs = ((PangoGlyphItem *)r->data)->glyphs;
            for (int k = 0; k < glyphs->num_glyphs; k++) {
                PangoGlyphGeometry g = glyphs->glyphs[k].geometry;
                if (count < 2) pens[count] = pen + g.x_offset / (double)PANGO_SCALE;
                pen += g.width / (double)PANGO_SCALE;
                count++;
            }
        }
        check(count == 2 && pens[1] - pens[0] - ink[1] > size * .02);
        g_object_unref(pair);
        /* Kerning and capital spacing survive a change of Unicode spelling. */
        isim_text_end_point_f("ÉWÁ", serif, size, weight, OpticalSizing, 0, &x, &y);
        isim_text_end_point_f("E\314\201WA\314\201", serif, size, weight, OpticalSizing, 0, &w, &h);
        check(fabs(x - w) < .01);
        char markup[512];
        snprintf(markup, sizeof markup, "<span font_family=\"system-ui\" size=\"%d\"><span font_family=\"%s\" weight=\"%d\">%s</span></span>",
                 (int)(size * PANGO_SCALE), serif, pango_weight(weight), sample);
        isim_text_measure_f(sample, serif, size, weight, OpticalSizing, 12 * size, 0, &w, &h);
        isim_text_measure_markup(markup, w, 0, 0, 0, &x, &y);
        check(w == x && h == y && h > size * 2);
        PangoLayout *plain = layout_for_family(sample, serif, size, weight, OpticalSizing, w, 0, 0);
        PangoLayout *rich = layout_markup(markup, w, 0, 0, 0);
        check(pango_layout_get_line_count(plain) == pango_layout_get_line_count(rich));
        for (int i = 0; i < pango_layout_get_line_count(plain); i++) {
            PangoLayoutLine *a = pango_layout_get_line_readonly(plain, i), *b = pango_layout_get_line_readonly(rich, i);
            check(a && b && a->start_index == b->start_index && a->length == b->length);
        }
        g_object_unref(plain); g_object_unref(rich);
    }
}
/* Modern Latin serif text has fractional advances, including differences
   between semibold and bold even on a host with only two weights. */
static void check_serif_spacing(void) {
    if (serif_scale(serif) == 1) return;
    const double weights[] = { 0, .3, .4 };
    double previous = 0;
    for (unsigned i = 0; i < G_N_ELEMENTS(weights); i++) {
        double w, h, x, y;
        double size = 19, weight = weights[i];
        isim_text_end_point_f("nnnn", serif, size, weight, OpticalSizing, 0, &x, &y);
        check(x > previous && x > 4 * size * .60 && x < 4 * size * .68);
        previous = x;
        isim_text_measure_f("nnnn", serif, size, weight, OpticalSizing, 0, 0, &w, &h);
        check(w == pixels_up(x));
        /* Explicit tracking adds to the intrinsic correction once per letter. */
        char span[512];
        snprintf(span, sizeof span, "<span font_family=\"system-ui\" size=\"19456\"><span font_family=\"%s\" weight=\"%d\" letter_spacing=\"1536\">nnnn</span></span>",
                 serif, pango_weight(weight));
        isim_text_measure_markup(span, 0, 1, ExactSize, 0, &w, &h);
        check(fabs(w - x - 6) < .01);
        /* Italic tightens the word space only. Neither ro pair may kern across
           a change of face, and tracking still applies to all three clusters. */
        PangoLayout *italic = layout_for_family("o r", serif, size, weight, OpticalSizing | Italic, 0, 1, 0);
        PangoAttrList *attrs = pango_layout_get_attributes(italic);
        check(!letter_spacing_at(attrs, 0) && !letter_spacing_at(attrs, 2));
        check(letter_spacing_at(attrs, 1) == lround(size * (weight ? -.05 : -.04) * PANGO_SCALE));
        g_object_unref(italic);
        double left, right;
        isim_text_end_point_f("r", serif, size, weight, OpticalSizing, 0, &left, &y);
        isim_text_end_point_f("o", serif, size, weight, OpticalSizing, 0, &right, &y);
        isim_text_end_point_f("o r", serif, size, weight, OpticalSizing | Italic, 0, &x, &y);
        for (int kern = -1; kern <= 1; kern++) {
            snprintf(span, sizeof span, "<span font_family=\"system-ui\" size=\"19456\"><span font_family=\"%s\" weight=\"%d\">"
                     "r<span style=\"italic\" letter_spacing=\"%d\">o r</span>o</span></span>", serif, pango_weight(weight), kern * PANGO_SCALE);
            isim_text_measure_markup(span, 0, 1, ExactSize, 0, &w, &h);
            check(fabs(w - left - x - right - 3 * kern) < .01);
        }
        /* Combining marks do not receive a second advance. */
        isim_text_end_point_f("Cafe\314\201", serif, size, weight, OpticalSizing, 0, &x, &y);
        isim_text_end_point_f("Café", serif, size, weight, OpticalSizing, 0, &w, &h);
        check(fabs(x - w) < .01);
    }
    /* Tracking tightens in ems from captions to body text and through
       large titles. Semibold tightens even on the shared bold face. */
    const struct { double weight, small, large; } sizes[] = {
        { 0, 13, 17 }, { 0, 32, 40 }, { .3, 23, 32 },
    };
    for (unsigned i = 0; i < G_N_ELEMENTS(sizes); i++) {
        double small, large, y;
        isim_text_end_point_f("nnnn", serif, sizes[i].small, sizes[i].weight, OpticalSizing, 0, &small, &y);
        isim_text_end_point_f("nnnn", serif, sizes[i].large, sizes[i].weight, OpticalSizing, 0, &large, &y);
        check(small / sizes[i].small > large / sizes[i].large + .01);
    }
    /* A paragraph near a word boundary keeps the same break at the width
       it reports. The narrower unadjusted face fits this in one line. */
    const char *text = "Green apples and ripe oranges";
    double w, h;
    isim_text_measure_f(text, serif, 17, 0, OpticalSizing, 227, 0, &w, &h);
    check(h == pixels_up(2 * 2444 / 2048. * 17) && w <= 227);
    PangoLayout *l = layout_for_family(text, serif, 17, 0, OpticalSizing, w, 0, 0);
    check(pango_layout_get_line_count(l) == 2);
    PangoLayoutLine *last = pango_layout_get_line_readonly(l, 1);
    check(last && !strcmp(text + last->start_index, "oranges"));
    g_object_unref(l);
    /* The visually first letter can be in the middle of the UTF-8 string. */
    text = "שלום hello";
    isim_text_measure_f(text, serif, 17, 0, OpticalSizing, 0, 1, &w, &h);
    l = layout_for_family(text, serif, 17, 0, OpticalSizing, w, 1, 0);
    check(!pango_layout_is_wrapped(l) && !pango_layout_is_ellipsized(l));
    g_object_unref(l);
    /* Fractional line heights must not accumulate a rounding error.
       Compare a paragraph to four independently positioned labels. */
    cairo_t *saved = thread_cr;
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 360, 330);
    thread_cr = cairo_create(surface);
    cairo_scale(cr, px_scale, px_scale);
    double black[] = { 0, 0, 0, 1 };
    isim_text_draw_f("Noon\nNoon\nNoon\nNoon", serif, 2, 2, 108, 19, 0, OpticalSizing | (128 << 9), 0, 0, black);
    cairo_surface_flush(surface);
    size_t bytes = (size_t)cairo_image_surface_get_stride(surface) * 330;
    unsigned char *multi = g_memdup2(cairo_image_surface_get_data(surface), bytes);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR); cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    for (int i = 0; i < 4; i++) {
        double top = pixels_up(i * (2444 / 2048. * 19 + 2));
        isim_text_draw_f("Noon", serif, 2, 2 + top, 108, 19, 0, OpticalSizing, 0, 0, black);
    }
    cairo_surface_flush(surface);
    check(!memcmp(multi, cairo_image_surface_get_data(surface), bytes));
    g_free(multi);
    cairo_destroy(thread_cr); cairo_surface_destroy(surface); thread_cr = saved;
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
/* Moving a label half a pixel must not open a gap after its leading ellipsis.
   Compare the translated bitmap above with the fractional draw below. */
static void check_translated_ellipsis(void) {
    if (!have_ui_faces) return;
    const char *span = "<span font_family=\"system-ui\" size=\"20480\">Hello world! Hello there.</span>";
    const double black[] = { 0, 0, 0, 1 };
    int style = BalanceLabel | TruncateHead;
    double dx = .5 / px_scale;
    check(isim_gfx_offscreen_begin(120, 80, px_scale, 0));
    cairo_push_group(cr);
    isim_text_draw_markup(span, 20, 10, 75, 1, style, 0, black);
    cairo_pattern_t *label = cairo_pop_group(cr);
    isim_text_draw_markup(span, 20 + dx, 50, 75, 1, style, 0, black);
    cairo_translate(cr, dx, 0);
    cairo_pattern_set_filter(label, CAIRO_FILTER_BILINEAR);
    cairo_set_source(cr, label);
    cairo_paint(cr);
    cairo_pattern_destroy(label);
    cairo_surface_t *s = cairo_get_target(cr);
    cairo_surface_flush(s);
    size_t half = (size_t)cairo_image_surface_get_stride(s) * cairo_image_surface_get_height(s) / 2;
    const unsigned char *px = cairo_image_surface_get_data(s);
    check(memchr(px, 255, half));
    check(!memcmp(px, px + half, half));
    isim_gfx_offscreen_end();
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
                /* Without spaces the letters at a cut may kern differently. */
                int prefix = shorter && have_ui_faces && i != 2 ? (int)strlen(parts[i]) * 10 : 0;
                for (int at = 0; at < prefix; at++) {
                    PangoRectangle was, now;
                    pango_layout_index_to_pos(shorter, at, &was);
                    pango_layout_index_to_pos(l, at, &now);
                    check(was.x == now.x && was.y == now.y);
                }
                if (shorter) g_object_unref(l); else shorter = l;
            }
            g_object_unref(shorter);
            g_string_free(text, TRUE);
        }
}
static void check_selection_ranges(void) {
    double x[4] = { 0, 0, -1, -1 }, r[4];
    int rtl;
    PangoLayout *l = isim_tl_create("A אב 12", 200, 1, 0, 0, 0, NULL, NULL);
    /* The first digit touches the Latin prefix, not the Hebrew run. */
    check(isim_tl_ranges(l, 0, 0, 7, &rtl, x, 1) == 2 && !rtl && x[2] == -1);
    check(isim_tl_ranges(l, 0, 0, 7, &rtl, x, 2) == 2 && x[0] < x[1] && x[1] < x[2] && x[2] < x[3]);
    isim_tl_index_rect(l, 7, r);
    check(x[1] == r[0] + r[2]);
    check(isim_tl_tight_range(l, 0, 0, 7, &rtl, x) == -1 && !rtl);
    isim_tl_free(l);
    l = isim_tl_create("1 אב", 200, 2, 0, 0, 0, NULL, NULL);
    check(isim_tl_ranges(l, 0, 0, 0, &rtl, x, 1) == 1 && rtl);
    check(isim_tl_ranges(l, 0, 0, 0, &rtl, x, 0) == 0 && rtl);
    isim_tl_free(l);
    l = isim_tl_create("AéB", 200, 1, 0, 0, 0, NULL, NULL);
    check(isim_tl_ranges(l, 0, 2, 2, &rtl, x, 1) == 1);
    isim_tl_index_rect(l, 1, r);
    check(x[0] == r[0] && x[1] == r[0] + r[2] && x[1] > x[0]);
    /* A cached glyph range can extend past the reshaped run. */
    int n = isim_ct_run_glyphs(l, 0, 0, NULL, NULL, NULL, NULL, 0);
    isim_ct_run_ink(l, 0, 0, n - 1, 1, x);
    isim_ct_run_ink(l, 0, 0, n - 1, 2, r);
    check(x[2] > 0 && x[3] > 0);
    for (int i = 0; i < 4; i++) check(r[i] == x[i]);
    isim_ct_run_ink(l, 0, 0, n, 1, x);
    isim_ct_run_ink(l, 0, 0, -1, 2, r);
    for (int i = 0; i < 4; i++) check(x[i] == 0 && r[i] == 0);
    isim_tl_free(l);
    /* A ZWJ sequence with no ligature still owns every fallback glyph,
       including when the selected text continues into the next run. */
    for (int dir = 0; dir < 2; dir++) {
        const char *word = dir ? "א👩‍🐢ב" : "a👩‍🐢b";
        char *mk = g_strdup_printf("<span font_family=\"system-ui\" size=\"17408\">%s</span>", word);
        l = isim_tl_create(mk, 200, 2, 0, 0, 0, NULL, NULL);
        int at = dir ? 2 : 1;
        isim_tl_index_rect(l, at, r);
        check(isim_tl_ranges(l, 0, at, at, &rtl, x, 2) == 1 && rtl == dir);
        check(x[0] == MIN(r[0], r[0] + r[2]) && x[1] == MAX(r[0], r[0] + r[2]));
        check(isim_tl_ranges(l, 0, at, at + strlen("👩‍🐢"), &rtl, x, 2) == 1);
        isim_tl_free(l);
        g_free(mk);
    }
    /* The mark belongs to the lam. Adjacent selections share one edge. */
    l = isim_tl_create("<span font_family=\"system-ui\" size=\"17408\">لَا</span>", 200, 0, 0, 0, 0, NULL, NULL);
    check(isim_tl_ranges(l, 0, 0, 2, &rtl, x, 1) == 1);
    check(isim_tl_ranges(l, 0, 4, 4, &rtl, x + 2, 1) == 1 && x[0] == x[3]);
    check(isim_tl_tight_range(l, 0, 0, 2, &rtl, x) == -1 && rtl);
    isim_tl_free(l);
    /* A negative advance can move the selection back over an earlier cell. */
    l = isim_tl_create("<span font_family=\"system-ui\" size=\"18432\" letter_spacing=\"-10240\">WiWW</span>", 0, 0, 0, 0, 0, NULL, NULL);
    for (int last = 0; last < 4; last++) {
        check(isim_tl_tight_range(l, 0, 0, last, &rtl, x) == 1 && !rtl);
        for (int j = 0; j <= last; j++) {
            isim_tl_index_rect(l, j, r);
            check(x[0] <= MIN(r[0], r[0] + r[2]) && x[1] >= MAX(r[0], r[0] + r[2]));
        }
    }
    isim_tl_free(l);
}
/* TextKit reads a retained paragraph a line at a time, and can then
   change its tab stops. Compare each result with a fresh Pango iterator. */
static void check_retained_lines(void) {
    GString *s = g_string_new("<span font_family=\"system-ui\" size=\"17408\">");
    g_string_append(s, "  אב\n\n");
    for (int i = 0; i < 64; i++) g_string_append(s, "Café\t1234 سلام\n駅 1️⃣\tbus\n");
    g_string_append(s, "</span>");
    PangoLayout *l = isim_tl_create(s->str, 144, 1, 1.25, 0, 0, NULL, NULL);
    g_string_free(s, TRUE);
    for (int pass = 0; pass < 3; pass++) {
        if (pass == 1) isim_tl_set_tabs(l, 2, (const double[]){ 80, 120 }, (const int[]){ 0, 1 });
        if (pass == 2) pango_layout_set_width(l, 90 * PANGO_SCALE);
        PangoLayoutIter *it = pango_layout_get_iter(l);
        int i = 0;
        do {
            int start, length, y0, y1;
            double r[4], base;
            isim_tl_line(l, i++, &start, &length, r, &base);
            PangoLayoutLine *line = pango_layout_iter_get_line_readonly(it);
            PangoRectangle box; pango_layout_iter_get_line_extents(it, NULL, &box);
            pango_layout_iter_get_line_yrange(it, &y0, &y1);
            check(start == line->start_index && length == line->length);
            int rtl;
            isim_tl_ranges(l, i - 1, 0, 0, &rtl, r, 0);
            check(rtl == (pango_layout_line_get_resolved_direction(line) == PANGO_DIRECTION_RTL));
            check(r[0] * PANGO_SCALE == box.x && r[1] * PANGO_SCALE == y0);
            check(r[2] * PANGO_SCALE == box.width && r[3] * PANGO_SCALE == y1 - y0);
            check(base * PANGO_SCALE == pango_layout_iter_get_baseline(it));
            /* Count hard breaks and UTF-8 characters between line starts.
               Selecting just the accent must cover the whole e plus accent. */
            if (g_str_has_prefix(pango_layout_get_text(l) + start, "Café")) {
                double span[2] = {0}, cell[4];
                check(isim_tl_ranges(l, i - 1, start + 4, start + 4, &rtl, span, 1) == 1);
                isim_tl_index_rect(l, start + 3, cell);
                check(span[0] == cell[0] && span[1] == cell[0] + cell[2]);
            }
        } while (pango_layout_iter_next_line(it));
        check(i == isim_tl_line_count(l) && i > 100);
        pango_layout_iter_free(it);
    }
    isim_tl_free(l);
}
/* A caller can reuse a buffer. A repeated short label must still match
   an independently shaped layout after changes to style or context. */
static void check_short_labels(void) {
    char buf[128];
    for (int pass = 0; pass < 3; pass++) {
        if (pass == 2) pango_context_set_round_glyph_positions(optical_ctx, TRUE);
        g_strlcpy(buf, pass ? "12:31 Résumé 1️⃣" : "Edit", sizeof buf);
        for (int i = 0; i < 64; i++) {
            int style = OpticalSizing | (i & 1 ? TabularDigits : 0), lines = (i >> 1) & 1;
            static const double sizes[] = {17, 14, 22, 19};
            double size = sizes[((i >> 4) & 2) | ((i >> 2) & 1)], maxw = i & 8 ? 76 : 120, weight = i & 16 ? .3 : 0;
            double w, h;
            for (int j = 0; j < 2; j++) isim_text_measure_f(buf, NULL, size, weight, style, maxw, lines, &w, &h);
            PangoLayout *l = layout_for_family(buf, NULL, size, weight, style, maxw, lines, 0);
            PangoRectangle box; pango_layout_get_extents(l, NULL, &box);
            struct ui_pens pens; style_pens(&pens, size, pango_weight(weight), style, 0);
            check(w == optical_width(l, box.width / (double)PANGO_SCALE, maxw, &pens, 0));
            check(h == pixels_up(box.height / (double)PANGO_SCALE - lines_excess(l, size, 1)));
            g_object_unref(l);
        }
    }
    pango_context_set_round_glyph_positions(optical_ctx, FALSE);
}
/* Over the syllable limit a word breaks wherever it fits, even when
   surrounded by other words. No arbitrary hyphens are inserted. */
static void check_long_words(void) {
    char word[257];
    memset(word, 'a', sizeof word - 1); word[sizeof word - 1] = 0;
    for (int i = 0; i < 2; i++) {
        char *s = g_strdup_printf(i ? "Start %s end" : "%s", word);
        PangoLayout *l = layout_for_family(s, NULL, 17, 0, OpticalSizing | Hyphenates, 64, 0, 0);
        PangoLayout *plain = layout_for_family(s, NULL, 17, 0, OpticalSizing, 64, 0, 0);
        check(pango_layout_get_line_count(l) == pango_layout_get_line_count(plain));
        GSList *a = pango_layout_get_lines_readonly(l), *b = pango_layout_get_lines_readonly(plain);
        for (; a && b; a = a->next, b = b->next) {
            PangoLayoutLine *x = a->data, *y = b->data;
            PangoRectangle one, two;
            pango_layout_line_get_extents(x, NULL, &one); pango_layout_line_get_extents(y, NULL, &two);
            check(x->start_index == y->start_index && x->length == y->length && one.width == two.width);
        }
        g_object_unref(l); g_object_unref(plain); g_free(s);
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
    /* Standalone Greek and Cyrillic letters have no Latin component
       to inherit from, but still participate in optical spacing. */
    hb_font_t *font = hb_font_create(ui.face);
    const gunichar letters[] = { 0x03bb, 0x0416 };
    for (unsigned i = 0; i < G_N_ELEMENTS(letters); i++) {
        hb_codepoint_t glyph;
        check(hb_font_get_nominal_glyph(font, letters[i], &glyph) && glyph < ui.glyphs && ui.row[glyph] == UIOther);
    }
    hb_font_destroy(font);
    struct ui_pens pens;
    ui_pens_for(&pens, 21, 700, UIText, 0);
    const double *part = pens.part, black = part[2] + part[3], thin = part[4] + part[5], display = part[1] + part[3] + part[5], regular = 1 - black;
    int wrong = 0, kerned = 0;
    for (int a = 0; a < Chars; a++) {
        /* Scan the table once per leading letter. The first matching row wins. */
        const short *match[Chars] = { 0 };
        for (unsigned i = 0; i < G_N_ELEMENTS(ui_kerning); i++) {
            if (!g_utf8_strchr(ui_kerning[i].first, -1, ui_advances[a].c)) continue;
            for (int b = 0; b < Chars; b++)
                if (!match[b] && g_utf8_strchr(ui_kerning[i].second, -1, ui_advances[b].c)) match[b] = ui_kerning[i].by;
        }
        for (int b = 0; b < Chars; b++) {
            const short *by = match[b];
            double want = 0;
            if (by) {
                want = ((by[0] * (1 - display) + by[1] * display) * regular + (by[2] * (1 - display) + by[3] * display) * black + by[4] * thin) * pens.size / 2048;
                kerned++;
            }
            wrong += ui_pen_kern(&pens, ui_advances[a].c, ui_advances[b].c) != want;
        }
    }
    check(!wrong && kerned > 1000);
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
int main(void) {
    assert(getenv("TEST_FONT_DIR"));
    if (getenv("EXPECT_UI_FACES")) assert(have_ui_faces == atoi(getenv("EXPECT_UI_FACES")));
    check_letter_lookups();
    check_kerning_tables();
    check_raised_kerns();
    check_damaged_shapes();
    check_damaged_mono();
    check_stem_ends();
    check_cap_stems();
    check_fitted_strokes();
    check_curve_fitting();
    check_forms();
    check_curves();
    check_rounded_join();
    check_italic_bowls();
    FcConfigAppFontAddDir(FcConfigGetCurrent(), (const FcChar8 *)getenv("TEST_FONT_DIR"));
    /* These exercise shaping and break positions independently of the pixel grid. */
    measure_context();
    check_joined_text();
    check_mixed_spans();
    check_named_families();
    check_ft_pairs();
    check_prefix_tracking();
    check_repeated_pairs();
    check_serif_size();
    check_syllables();
    check_joined_spans();
    check_misread_pictographs();
    check_rtl_weights();
    check_composed_letters();
    check_shared_script_metrics();
    check_many_features();
    check_long_words();
    const char *examples[] = {"Won",     "Lost",    "east bay", "résumé 180",     "طريق ۱۲",
                              "Estação", "世界 27", "Øye",      "한",           "e\314\201tage",
                              "₹١٢٣",    "Café ☕", "𝄞 2026 ©", "item 220 title", "1",
                              "3",       NULL};
    for (int q = 1; q <= 3; q++) {
        px_scale = q;
        measure_context();
        check_caret_positions();
        check_markup_metrics();
        check_balanced_labels();
        check_tracked_limits();
        check_break_space();
        check_style_leading();
        check_label_pitch();
        check_drawn_again();
        check_mono_grid();
        check_small_letters();
        check_outline_alpha();
        check_rounded_stems();
        check_exact_widths();
        check_font_widths();
        check_fractional_advances();
        check_many_faces();
        check_label_lines();
        check_translated_ellipsis();
        check_whole_pixels();
        check_serif_lines(); check_serif_spacing(); check_serif_pairs(); check_serif_diagonals();
        check_balanced_ellipsis();
        check_hyphens(); check_line_rules(); check_broken_words(); check_odd_text(); check_exact_sizes();
        check_script_direction();
        check_fallback_clusters();
        check_emoji_cells();
        check_bidi_emoji();
        check_pictograph_direction();
        check_emoji_indices();
        check_arabic_figures();
        check_ideographic_space();
        check_east_asian_wrap();
        check_hangul_clusters();
        check_other_scripts();
        check_indic_metrics();
        check_script_lines();
        check_script_heights();
        check_fitted_script_ink();
        check_cell_positions();
        check_drawn_lines();
        check_selection_ranges(); check_retained_lines(); check_short_labels();
        for (int i = 0; examples[i]; i++)
            for (int j = 10; j <= 35; j++)
                for (int w = 400; w <= 600; w += 200)
                    examine(j, w, examples[i]);
        printf("%dx cumulative errors %d\n", q, bad);
        fflush(stdout);
    }
    check_face_slots();
    if (have_ui_faces) check_short_labels();
    return !!bad;
}
