/* host_uifont.inc: the system font's metrics on isim's own outlines (included by host.c).
 *
 * The bundled Adwaita Sans is close to iOS's system font in shape, but its letters advance and kern differently, so lines
 * wrap in other places and words drift apart. As metric-compatible fonts do, this derives faces with iOS's advances and
 * kerning (host_uimetrics.inc) and adjusted side bearings. The tabular one, middle dot and bullet reuse other glyphs.
 * iOS's metrics change with the size and the weight, so there is a face for each combination in use, made when the first
 * text needs it. They live in one in-memory font collection and share every table but hmtx and the start of GPOS. Only
 * UIKit's system text uses them; without them (no bundled font) it uses Adwaita Sans. */
#include <hb.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include "host_uimetrics.inc"

/* The first are upright, the others italic; the same face can hold any size and weight. Text whose size changes in steps
   can use up those for the sizes between the designs, but every weight always has a face at the designs' own two sizes,
   which are also those of all smaller and larger text (and of the rounded design, which has one). */
enum {
    UIWeights = 9,
    UIUpright = 160, UIItalicFaces = 64, UIFaces = UIUpright + UIItalicFaces,
    UIBetween = UIUpright - 3 * UIWeights,
    UIItalicBetween = UIItalicFaces - 2 * UIWeights
};
static int have_ui_faces, have_mono_faces;
static pthread_mutex_t ui_lock = PTHREAD_MUTEX_INITIALIZER;
static const double UIMonoWidth = 1.07;
/* the middle of iOS's middle dot and bullet above the baseline, in ems of the face, and the size of one to the other */
static const double UIDotHeight = .292, UIBulletScale = 1.64;
/* The straight stems of the system italic lean 12 degrees. */
static const double UISlant = .21255656;        /* tan(12 degrees) */
/* the rounded letters start further left than the upright ones, in 1/2048 of the size */
static const double UIRoundedShift = -24;

/* how far a size is from the text to the display design, which comes in unevenly */
static double ui_display(double size) {
    return size <= 19 ? fmax(0, size - 17) / 22 : size <= 24 ? (2 + 3.2 * (size - 19)) / 22 : fmin(22, 18 + size - 24) / 22;
}
/* the outlines' size relative to the UIFont's */
static double ui_scale(double size) { return .975 - .005 * ui_display(size); }
/* The faces come in steps of 1/8 pt between the designs' sizes; the tracking (see ui_spacing) keeps following the size. The
   rounded design is the same at every size. */
static double ui_face_size(double size, int rounded) { return rounded ? 28 : round(fmin(28, fmax(17, size)) * 8) / 8; }
/* the bundled face's optical size, in tenths, and weight that look like iOS's font */
static void ui_axes(double size, int weight, int *optical, int *bold) {
    double display = ui_display(size), at = fmin(8, fmax(0, weight / 100. - 1));
    int i = (int)fmin(7, at);
    double optic[2], heavy[2];
    for (int k = 0; k < 2; k++) {
        optic[k] = ui_axes_at[i + k].optical[0] * (1 - display) + ui_axes_at[i + k].optical[1] * display;
        heavy[k] = ui_axes_at[i + k].bold[0] * (1 - display) + ui_axes_at[i + k].bold[1] * display;
    }
    *optical = (int)lround(optic[0] + (optic[1] - optic[0]) * (at - i));
    *bold = (int)lround(heavy[0] + (heavy[1] - heavy[0]) * (at - i));
}
/* iOS's letter spacing at a size, in points */
static double ui_spacing(double size, int rounded) {
    const signed char *at = rounded ? ui_rounded_tracking : ui_tracking;
    int last = (int)(rounded ? sizeof ui_rounded_tracking : sizeof ui_tracking) - 1;
    double p = fmin(last, fmax(0, size - 6));
    int i = (int)fmin(last - 1, floor(p));
    return (at[i] + (at[i + 1] - at[i]) * (p - i)) * size / 2048;
}
/* Which part of each design a face has: regular text and display, black text and display, lightest text and display. A
   weight is a share of the black or the lightest design. */
typedef enum { UIText, UIItalic, UIRounded } UIKind;
static void ui_designs(double size, int weight, UIKind kind, double part[6]) {
    static const double heavy[2][6] = { { 0, .11 / .6, .19 / .6, .5, .46 / .6, 1 }, { 0, .18, .318, .5, .764, 1 } };
    static const double light[2][4] = { { .925, .725, .315, 0 }, { .93, .72, .31, 0 } };
    double display = ui_display(size);
    double at = fmin(9, fmax(1, weight / 100.)), black = 0, thin = 0;
    int own = kind != UIText, i = (int)at;
    if (at >= 4) black = i > 8 ? 1 : heavy[own][i - 4] + (heavy[own][i - 3] - heavy[own][i - 4]) * (at - i);
    else thin = light[own][i - 1] + (light[own][i] - light[own][i - 1]) * (at - i);
    /* As in OpenType, the coordinates of each variation axis are F2DOT14. Round before
       mixing the designs, keeping fractional font units in advances and kerning. */
    display = round(display * 16384) / 16384;
    black = round(black * 16384) / 16384;
    thin = round(thin * 16384) / 16384;
    for (int k = 0; k < 6; k++) part[k] = (k < 2 ? 1 - black - thin : k < 4 ? black : thin) * (k & 1 ? display : 1 - display);
}

static unsigned get16(const unsigned char *p) { return p[0] << 8 | p[1]; }
static unsigned get32(const unsigned char *p) { return (unsigned)get16(p) << 16 | get16(p + 2); }
static void put16(unsigned char *p, int v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }
static void put32(unsigned char *p, unsigned v) { put16(p, (int)(v >> 16)); put16(p + 2, (int)(v & 0xffff)); }
static const unsigned char *sfnt_table(const unsigned char *font, size_t size, const char *tag, unsigned *length) {
    if (size < 12) return NULL;
    unsigned n = get16(font + 4);
    if (12 + 16 * (size_t)n > size) return NULL;
    for (const unsigned char *r = font + 12; n--; r += 16) {
        unsigned at = get32(r + 8), len = get32(r + 12);
        if (!memcmp(r, tag, 4) && at <= size && len <= size - at) { *length = len; return font + at; }
    }
    return NULL;
}
/* the glyph's row in ui_advances, plus one; accented letters have their base letter's; UIOther if it was not measured */
enum { UITabular = -1, UIOther = -11 };          /* tabular digits: -1 for 0 to -10 for 9 */
static signed char ui_latin_rows[0x250];         /* kept for these characters (see ui_kerning_classes); 0: not yet */
static int ui_metrics_row(gunichar c) {
    if (c < sizeof ui_latin_rows && ui_latin_rows[c]) return ui_latin_rows[c];
    gunichar base, mark;
    /* Some canonical equivalents, e.g. the Angstrom sign, decompose
       first to a single letter. Follow that step as well. */
    while (g_unichar_decompose(c, &base, &mark)) c = base;
    if (c == 0xa0) c = ' ';
    for (int from = 0, to = sizeof ui_advances / sizeof *ui_advances; from < to;) {        /* in the characters' order */
        int i = (from + to) / 2;
        if (ui_advances[i].c == c) return i + 1;
        if (ui_advances[i].c < c) from = i + 1; else to = i;
    }
    return UIOther;
}
/* The glyph a character has in a font's cmap, changed where the subtable gives that character one of its own. */
static void ui_map_char(unsigned char *cmap, unsigned length, unsigned c, unsigned glyph) {
    for (unsigned i = 0, n = length >= 4 ? get16(cmap + 2) : 0; i < n && 12 + 8 * i <= length; i++) {
        unsigned at = get32(cmap + 8 + 8 * i);
        if (at > length || length - at < 16) continue;
        unsigned char *t = cmap + at, *end = cmap + length;
        if (get16(t) == 4 && c < 0xffff) {
            unsigned twice = get16(t + 6);                      /* the segments' ends, starts, deltas and offsets */
            if ((size_t)(end - t) < 16 + 4 * (size_t)twice) continue;
            for (unsigned k = 0; k + 1 < twice; k += 2) {
                if (c > get16(t + 14 + k)) continue;
                unsigned from = get16(t + 16 + twice + k), delta = get16(t + 16 + 2 * twice + k);
                unsigned char *offset = t + 16 + 3 * twice + k, *own = offset + get16(offset) + 2 * (size_t)(c - from);
                if (c >= from && get16(offset) && own + 2 <= end) put16(own, (int)((glyph - delta) & 0xffff));
                break;
            }
        } else if (get16(t) == 12) {
            unsigned groups = get32(t + 12);
            for (unsigned k = 0; k < groups && (size_t)(end - t) >= 28 + 12 * (size_t)k; k++) {
                unsigned char *g = t + 16 + 12 * k;
                if (get32(g) == c && get32(g + 4) == c) put32(g + 8, glyph);
            }
        }
    }
}
/* The bundled font shows "l" and its accented forms with a tail, a variant (.ss02) of the plain ones that iOS has. */
static void ui_plain_letters(unsigned char *font, size_t size) {
    unsigned length = 0;
    unsigned char *cmap = (unsigned char *)sfnt_table(font, size, "cmap", &length);
    FT_Library lib; FT_Face face;
    if (!cmap || FT_Init_FreeType(&lib)) return;
    if (!FT_New_Memory_Face(lib, font, (FT_Long)size, 0, &face)) {
        FT_UInt glyph;
        for (FT_ULong c = FT_Get_First_Char(face, &glyph); glyph && c < 0x1f00; c = FT_Get_Next_Char(face, c, &glyph)) {
            char name[64], *variant = FT_Get_Glyph_Name(face, glyph, name, sizeof name) ? NULL : strstr(name, ".ss02");
            if (!variant || variant[5]) continue;
            *variant = 0;
            unsigned plain = FT_Get_Name_Index(face, name);
            if (plain) ui_map_char(cmap, length, (unsigned)c, plain);
        }
        FT_Done_Face(face);
    }
    FT_Done_FreeType(lib);
}
/* the glyphs that ui_change_shapes redraws or copies, and the colon between digits */
enum { UIOne, UITabularOne, UITabularZero, UIDot, UIBullet, UIRaisedColon, UIShapes };
/* The rows for the font's glyphs; 0 for other scripts. *plain gets, for tabular punctuation, the ordinary glyph (iOS
   only makes the digits tabular). Alternates (colon.case) follow the glyph they are named after. */
static int ui_glyph_rows(const unsigned char *font, size_t size, unsigned glyphs, short *row, unsigned short *plain, unsigned shapes[UIShapes]) {
    FT_Library lib; FT_Face face;
    if (FT_Init_FreeType(&lib)) return 0;
    int ok = !FT_New_Memory_Face(lib, font, (FT_Long)size, 0, &face);
    if (ok) {
        FT_UInt glyph;
        for (FT_ULong c = FT_Get_First_Char(face, &glyph); glyph; c = FT_Get_Next_Char(face, c, &glyph))
            if (c < 0x250 || (c >= 0x1e00 && c < 0x1f00) || (c >= 0x2010 && c < 0x2040) || (c >= 0x20a0 && c < 0x2300)) if (glyph < glyphs && !row[glyph]) row[glyph] = (short)ui_metrics_row(c);
        /* A Greek or Cyrillic letter can reuse a Latin outline, with
           additional components for accents. Share the metrics only
           when the base is unmodified and the advance is unchanged.
           A capital with a tonos on its left keeps its extra space. */
        for (FT_ULong c = FT_Get_First_Char(face, &glyph); glyph; c = FT_Get_Next_Char(face, c, &glyph)) {
            if (glyph >= glyphs || row[glyph]) continue;
            GUnicodeScript script = g_unichar_get_script(c);
            if ((script != G_UNICODE_SCRIPT_GREEK && script != G_UNICODE_SCRIPT_CYRILLIC) || !g_unichar_isalpha(c)) continue;
            /* Unshared letters still need the system face's average
               advance adjustment, just like unmeasured Latin letters. */
            row[glyph] = UIOther;
            if (FT_Load_Glyph(face, glyph, FT_LOAD_NO_RECURSE) || !face->glyph->num_subglyphs) continue;
            gunichar base, mark;
            if (face->glyph->num_subglyphs > 1 && !g_unichar_decompose(c, &base, &mark)) continue;
            int part, x, y;
            FT_UInt flags;
            FT_Matrix transform;
            if (!FT_Get_SubGlyph_Info(face->glyph, 0, &part, &flags, &x, &y, &transform) &&
                part > 0 && (unsigned)part < glyphs && row[part] > 0 && (flags & FT_SUBGLYPH_FLAG_ARGS_ARE_XY_VALUES) && !x && !y &&
                transform.xx == 65536 && transform.yy == 65536 && !transform.xy && !transform.yx &&
                g_unichar_isalnum(ui_advances[row[part] - 1].c)) {
                FT_Pos advance = face->glyph->metrics.horiAdvance;
                if (!FT_Load_Glyph(face, part, FT_LOAD_NO_RECURSE) && face->glyph->metrics.horiAdvance == advance)
                    row[glyph] = row[part];
            }
        }
        shapes[UIOne] = FT_Get_Char_Index(face, '1'); shapes[UIDot] = FT_Get_Char_Index(face, 0xb7); shapes[UIBullet] = FT_Get_Char_Index(face, 0x2022);
        shapes[UITabularOne] = FT_Get_Name_Index(face, "one.tf"); shapes[UITabularZero] = FT_Get_Name_Index(face, "zero.tf"); shapes[UIRaisedColon] = FT_Get_Name_Index(face, "colon.case");
        for (unsigned g = 0; g < glyphs; g++) {
            char name[64];
            if (row[g] || FT_Get_Glyph_Name(face, g, name, sizeof name)) continue;
            char *dot = strchr(name, '.');
            if (!dot || dot == name) continue;
            char *tabular = strstr(dot, ".tf");
            if (!strcmp(dot, ".case") || !strcmp(dot, ".tf") || !strcmp(dot, ".case.tf")) {
                *(tabular ? tabular : dot) = 0;
                unsigned base = FT_Get_Name_Index(face, name);
                *dot = 0;
                unsigned source = FT_Get_Name_Index(face, name);
                if (source >= glyphs || base >= glyphs) continue;
                int from = row[source];
                if (tabular && from > 0 && g_unichar_isdigit(ui_advances[from - 1].c)) row[g] = (short)(UITabular - (int)(ui_advances[from - 1].c - '0'));
                else { row[g] = (short)from; if (tabular && base) plain[g] = (unsigned short)base; }
            }
        }
        FT_Done_Face(face);
    }
    FT_Done_FreeType(lib);
    return ok;
}
/* a glyph's outline and its variations, in the copy of the font */
typedef struct { unsigned char *outline, *variations; unsigned length, varied; } UIGlyph;
static int ui_glyph(unsigned char *font, size_t size, unsigned g, UIGlyph *glyph) {
    unsigned glyf_len, loca_len, head_len, gvar_len;
    unsigned char *glyf = (unsigned char *)sfnt_table(font, size, "glyf", &glyf_len), *gvar = (unsigned char *)sfnt_table(font, size, "gvar", &gvar_len);
    const unsigned char *loca = sfnt_table(font, size, "loca", &loca_len), *head = sfnt_table(font, size, "head", &head_len);
    if (!g || !glyf || !loca || !head || head_len < 52 || !gvar || gvar_len < 20) return 0;
    unsigned wide = get16(head + 50) ? 4 : 2, wide_var = gvar[15] & 1 ? 4 : 2;
    if ((g + 2) * wide > loca_len || g >= get16(gvar + 12) || 20 + (g + 2) * wide_var > gvar_len) return 0;
    const unsigned char *at = loca + g * wide, *var = gvar + 20 + g * wide_var;
    unsigned from = wide == 4 ? get32(at) : 2 * get16(at), to = wide == 4 ? get32(at + 4) : 2 * get16(at + 2);
    if (from > to || to > glyf_len || to - from < 10) return 0;
    *glyph = (UIGlyph){ .outline = glyf + from, .length = to - from };
    from = wide_var == 4 ? get32(var) : 2 * get16(var); to = wide_var == 4 ? get32(var + 4) : 2 * get16(var + 2);
    unsigned base = get32(gvar + 16);
    if (from > to || base > gvar_len || to > gvar_len - base) return 0;
    glyph->variations = gvar + base + from; glyph->varied = to - from;
    return glyph->varied == 0 || glyph->varied >= 4;
}
static int ui_box(const UIGlyph *g, int i) { return (short)get16(g->outline + 2 + 2 * i); }      /* left, bottom, right, top */
/* Makes a glyph a scaled copy of another one, moved, where its own outline was; the copy varies as the other does. */
static void ui_copy_glyph(const UIGlyph *to, const UIGlyph *from, unsigned from_id, double scale, int dx, int dy) {
    if (to->length < 20) return;
    enum { Words = 1, Offsets = 2, Scaled = 8 };
    int box[4];
    for (int i = 0; i < 4; i++) box[i] = (int)lround(ui_box(from, i) * scale) + (i & 1 ? dy : dx);
    memset(to->outline, 0, to->length);
    int fields[] = { -1, box[0], box[1], box[2], box[3], Words | Offsets | Scaled, (int)from_id, dx, dy, (int)lround(scale * 16384) };
    for (int i = 0; i < 10; i++) put16(to->outline + 2 * i, fields[i]);
    if (to->varied) put16(to->variations, 0);
}
/* The glyphs that iOS draws differently: the tabular "1" is the ordinary one (which has no foot), .05 em left of where
   the zero is centred; the middle dot is lower; and the bullet is a larger middle dot. ids: 1, its tabular form, the
   tabular 0, the middle dot, the bullet. */
static void ui_change_shapes(unsigned char *font, size_t size, int units, const unsigned ids[UIShapes]) {
    UIGlyph g[UIShapes];
    int found[UIShapes];
    for (int i = 0; i < UIShapes; i++) found[i] = ui_glyph(font, size, ids[i], &g[i]);
    if (found[UIOne] && found[UITabularOne]) ui_copy_glyph(&g[UITabularOne], &g[UIOne], ids[UIOne], 1, 0, 0);
    /* the middle dot is a raised full stop (one component, with a word for each offset) */
    unsigned char *dot = found[UIDot] && g[UIDot].length >= 18 ? g[UIDot].outline : NULL;
    if (!dot || (short)get16(dot) != -1 || (get16(dot + 10) & 3) != 3) return;
    int middle = (int)lround(UIDotHeight * units), lower = middle - (ui_box(&g[UIDot], 1) + ui_box(&g[UIDot], 3)) / 2;
    put16(dot + 16, (short)get16(dot + 16) + lower);
    for (int i = 4; i <= 8; i += 4) put16(dot + i, (short)get16(dot + i) + lower);
    if (!found[UIBullet]) return;
    int centre = ui_box(&g[UIBullet], 0) + ui_box(&g[UIBullet], 2) - (int)lround(UIBulletScale * (ui_box(&g[UIDot], 0) + ui_box(&g[UIDot], 2)));
    ui_copy_glyph(&g[UIBullet], &g[UIDot], ids[UIDot], UIBulletScale, centre / 2, (int)lround(middle * (1 - UIBulletScale)));
}
/* The font's GPOS table. steps limits the entries visited in all, so wrong counts cannot stall the start: they multiply
   (lookups, their subtables, the ranges of each). The bundled faces take about 1300. */
typedef struct { unsigned char *data; size_t length; unsigned steps; } UITable;
static unsigned ui_get(const UITable *t, size_t at) { return t->length >= 2 && at <= t->length - 2 ? get16(t->data + at) : 0; }
/* whether an array lies within the table and going through it within the limit */
static int ui_array(UITable *t, size_t at, unsigned count, unsigned width) {
    if (at > t->length || (size_t)count * width > t->length - at) return 0;
    if (count > t->steps) { t->steps = 0; return 0; }
    t->steps -= count;
    return 1;
}
/* Whether a coverage table has the glyph (classes = 0), or the glyph's class in a class definition; 0 if malformed. The
   two share their list of ranges; the other formats list glyphs, or the classes of consecutive glyphs. */
static unsigned ui_glyph_class(UITable *t, size_t at, unsigned glyph, int classes) {
    unsigned format = ui_get(t, at), n = ui_get(t, at + 2);
    if (format == 1 && classes) {
        unsigned count = ui_get(t, at + 4);
        return ui_array(t, at + 6, count, 2) && glyph >= n && glyph - n < count ? ui_get(t, at + 6 + 2 * (size_t)(glyph - n)) : 0;
    }
    if ((format != 1 && format != 2) || !ui_array(t, at + 4, n, format == 2 ? 6 : 2)) return 0;
    for (unsigned i = 0; i < n; i++) {
        size_t entry = at + 4 + (format == 2 ? 6 : 2) * (size_t)i;
        if (format == 1 && ui_get(t, entry) == glyph) return 1;
        if (format == 2 && ui_get(t, entry) <= glyph && glyph <= ui_get(t, entry + 2)) return classes ? ui_get(t, entry + 4) : 1;
    }
    return 0;
}
/* Scales the changes that the variations make to a glyph's points (see ui_shapes). The packed numbers keep their size. */
static void ui_scale_variations(unsigned char *v, unsigned length, unsigned points, unsigned axes, double wide, double high) {
    enum { SharedPoints = 0x8000, OwnPeak = 0x8000, Between = 0x4000, OwnPoints = 0x2000, Zeros = 0x80, Words = 0x40 };
    if (length < 4) return;
    unsigned count = get16(v), at = get16(v + 2), head = 4, all = points + 4, shared = all;
    /* how many points the packed list names, moving past it */
#define UI_POINTS(result) do { \
        if (at >= length) return; \
        unsigned n = v[at++], seen = 0; \
        if (n & 0x80) { if (at >= length) return; n = (n & 0x7f) << 8 | v[at++]; } \
        while (seen < n) { if (at >= length) return; unsigned run = (v[at] & 0x7f) + 1; at += 1 + run * (v[at] & 0x80 ? 2 : 1); seen += run; } \
        result = n ? n : all; \
    } while (0)
    if (count & SharedPoints) UI_POINTS(shared);
    for (unsigned t = count & 0xfff; t--;) {
        if (head + 4 > length) return;
        unsigned size = get16(v + head), index = get16(v + head + 2), next = at + size, named = shared;
        head += 4 + (index & OwnPeak ? 2 * axes : 0) + (index & Between ? 4 * axes : 0);
        if (next > length) return;
        if (index & OwnPoints) UI_POINTS(named);
        for (int y = 0; y < 2; y++) for (unsigned seen = 0; seen < named;) {
            if (at >= next) return;
            unsigned control = v[at++], run = (control & 0x3f) + 1;
            seen += run;
            if (control & Zeros) continue;
            unsigned width = control & Words ? 2 : 1;
            if (at + run * width > next) return;
            for (; run--; at += width) {
                double by = (width == 2 ? (short)get16(v + at) : (signed char)v[at]) * (y ? high : wide);
                if (width == 2) put16(v + at, (int)lround(by)); else v[at] = (unsigned char)(signed char)lround(fmax(-128, fmin(127, by)));
            }
        }
        at = next;
    }
#undef UI_POINTS
}
/* Appends a glyph's outline, scaled and moved up; 0 if it is malformed (then nothing is added). The parts of a compound
   glyph are drawn with their own scales. */
static int ui_append_shape(GByteArray *out, const unsigned char *g, unsigned length, double wide, double high, int up, unsigned *points, const signed char *shape, unsigned glyphs) {
    enum { Words = 1, Offsets = 2, OneScale = 8, More = 0x20, TwoScales = 0x40, Matrix = 0x80, ShortX = 2, ShortY = 4, Repeat = 8, SameX = 0x10, SameY = 0x20 };
    unsigned char two[2];
#define UI_PUT(value) do { put16(two, value); g_byte_array_append(out, two, 2); } while (0)
    int contours = (short)get16(g);
    unsigned start = out->len, at = 10;
    UI_PUT(contours);
    for (int i = 0; i < 4; i++) UI_PUT((int)lround((short)get16(g + 2 + 2 * i) * (i & 1 ? high : wide)) + (i & 1 ? up : 0));
    *points = 0;
    if (contours < 0) {
        for (unsigned flags = More; flags & More; ++*points) {
            if (at + 4 > length) goto bad;
            flags = get16(g + at);
            unsigned size = flags & Words ? 4 : 2;
            if (!(flags & Offsets) || flags & (OneScale | TwoScales | Matrix) || at + 4 + size > length) goto bad;
            int dx = flags & Words ? (short)get16(g + at + 4) : (signed char)g[at + 4], dy = flags & Words ? (short)get16(g + at + 6) : (signed char)g[at + 5];
            UI_PUT((int)((flags & More) | Words | Offsets | TwoScales | (flags & 0x200))); UI_PUT((int)get16(g + at + 2));
            UI_PUT((int)lround(dx * wide)); UI_PUT((int)lround(dy * high) + up);
            unsigned part = get16(g + at + 2);
            int own = part < glyphs ? shape[part] : -1;
            UI_PUT((int)lround(wide * 16384 / (own < 0 ? 1 : ui_shapes[own].wide / 1000.))); UI_PUT((int)lround(high * 16384 / (own < 0 ? 1 : ui_shapes[own].high / 1000.)));
            at += 4 + size;
        }
    } else {
        if (!contours || at + 2 * (unsigned)contours + 2 > length) goto bad;
        unsigned n = get16(g + at + 2 * (contours - 1)) + 1, skip = get16(g + at + 2 * contours);
        g_byte_array_append(out, g + at, 2 * (guint)contours);
        UI_PUT(0);                                                              /* no instructions: text is not hinted */
        at += 2 * (unsigned)contours + 2 + skip;
        unsigned flags_at = out->len;
        while (out->len - flags_at < n) {
            if (at >= length) goto bad;
            unsigned char flag = g[at++]; unsigned times = 1;
            if (flag & Repeat) { if (at >= length) goto bad; times += g[at++]; }
            while (times-- && out->len - flags_at < n) g_byte_array_append(out, &flag, 1);
        }
        for (int y = 0; y < 2; y++) {
            int from = 0, to = 0;
            unsigned small = y ? ShortY : ShortX, same = y ? SameY : SameX;
            for (unsigned i = 0; i < n; i++) {
                unsigned flag = out->data[flags_at + i], size = flag & small ? 1 : flag & same ? 0 : 2;
                if (at + size > length) goto bad;
                from += size == 1 ? (flag & same ? g[at] : -g[at]) : size ? (short)get16(g + at) : 0;
                at += size;
                int now = (int)lround(from * (y ? high : wide)) + (y ? up : 0);
                UI_PUT(now - to);
                to = now;
            }
        }
        for (unsigned i = 0; i < n; i++) out->data[flags_at + i] &= 1 | 0x40;    /* on the curve, overlaps; full words */
        *points = n;
    }
    while (out->len % 4) g_byte_array_append(out, (const guint8 *)"", 1);
    return 1;
bad:
    g_byte_array_set_size(out, start);
    return 0;
#undef UI_PUT
}
/* Builds the glyf and loca tables with the letters reshaped (see ui_shapes), and scales the letters' variations in the
   font. */
static int ui_reshape(unsigned char *font, size_t size, unsigned glyphs, const short *row, GByteArray *glyf, GByteArray *loca) {
    unsigned gvar_len, loca_len, head_len;
    const unsigned char *gvar = sfnt_table(font, size, "gvar", &gvar_len), *old = sfnt_table(font, size, "loca", &loca_len), *head = sfnt_table(font, size, "head", &head_len);
    if (!gvar || gvar_len < 20 || !old || !head || head_len < 52 || !get16(head + 50) || loca_len < 4 * ((size_t)glyphs + 1)) return 0;
    signed char *shape = malloc(glyphs);
    if (!shape) return 0;
    for (unsigned g = 0; g < glyphs; g++) {
        gunichar c = row[g] > 0 ? ui_advances[row[g] - 1].c : row[g] && row[g] > UIOther ? (gunichar)('0' + UITabular - row[g]) : 0;
        shape[g] = -1;
        for (unsigned i = 0; c && i < sizeof ui_shapes / sizeof *ui_shapes; i++)
            if (ui_shapes[i].c == c && (ui_shapes[i].wide != 1000 || ui_shapes[i].high != 1000 || ui_shapes[i].up)) shape[g] = (signed char)i;
        UIGlyph glyph;
        /* accented letters are mostly made of theirs, and tabular digits of the ordinary ones */
        if (shape[g] >= 0 && ui_glyph(font, size, g, &glyph) && (short)get16(glyph.outline) < 0 && glyph.length >= 14) {
            unsigned part = get16(glyph.outline + 12);
            if (row[g] < 0 || (part < glyphs && part != g && row[part] == row[g])) shape[g] = -1;
        }
    }
    for (unsigned g = 0; g <= glyphs; g++) {
        unsigned char at[4];
        put32(at, glyf->len);
        g_byte_array_append(loca, at, 4);
        UIGlyph glyph;
        unsigned points = 0;
        if (g == glyphs || !ui_glyph(font, size, g, &glyph)) continue;
        const int i = shape[g];
        if (i >= 0 && ui_append_shape(glyf, glyph.outline, glyph.length, ui_shapes[i].wide / 1000., ui_shapes[i].high / 1000., ui_shapes[i].up, &points, shape, glyphs))
            ui_scale_variations(glyph.variations, glyph.varied, points, get16(gvar + 4), ui_shapes[i].wide / 1000., ui_shapes[i].high / 1000.);
        else g_byte_array_append(glyf, glyph.outline, glyph.length);
        while (glyf->len % 4) g_byte_array_append(glyf, (const guint8 *)"", 1);
    }
    free(shape);
    return 1;
}
/* The collection: the header and each face's directory, then for each face its hmtx and the start of its GPOS, then the
   whole bundled font. A face's own parts are written when it is first used, before anything opens it. */
static struct {
    unsigned char *map, *font;                      /* the collection, and the bundled font in it */
    size_t size, gpos, hmtx;                        /* the bundled font, and its own tables' places in it */
    size_t dirs, dir, metrics, step, kerning, room; /* the directories; the faces' hmtx and GPOS, and the space for each */
    int graded;                                    /* the contour table matches this font */
    unsigned glyphs, gpos_length, raised;           /* raised: the glyph of the colon between digits */
    int units, count[2], between[2];                /* upright and italic faces in use, and those of them between the designs */
    int firsts, seconds;                            /* kerning classes */
    short *row;
    unsigned short *plain;
    short *left;                                    /* where each glyph's own outline starts */
    hb_face_t *face;                                /* the bundled font */
    unsigned char first[sizeof ui_advances / sizeof *ui_advances], second[sizeof ui_advances / sizeof *ui_advances];
    unsigned char pair[sizeof ui_kerning / sizeof *ui_kerning];                 /* the class of its first characters */
    unsigned short *kern;                           /* for each two classes, the row of ui_kerning, plus one */
    struct { double size, italic_shift; int weight; UIKind kind; } faces[UIFaces];
} ui;

/* The classes of the kerning table: ui_kerning's characters are the same or have none in common between any two of its
   rows, for the first ones; the second ones are split into the characters that always occur together. Also keeps what is
   looked up for every letter that is measured. */
static void ui_kerning_classes(void) {
    enum { Chars = sizeof ui_advances / sizeof *ui_advances, Pairs = sizeof ui_kerning / sizeof *ui_kerning };
    for (unsigned c = 0; c < sizeof ui_latin_rows; c++) ui_latin_rows[c] = (signed char)ui_metrics_row(c);
    ui.firsts = ui.seconds = 1;                     /* 0: none */
    for (int i = 0; i < Pairs; i++) {
        if (i && !strcmp(ui_kerning[i].first, ui_kerning[i - 1].first)) { ui.pair[i] = ui.pair[i - 1]; continue; }
        ui.pair[i] = (unsigned char)ui.firsts++;
        for (int c = 0; c < Chars; c++) if (g_utf8_strchr(ui_kerning[i].first, -1, ui_advances[c].c)) ui.first[c] = ui.pair[i];
    }
    static unsigned char in[Chars][(Pairs + 7) / 8];
    for (int i = 0; i < Pairs; i++) for (int c = 0; c < Chars; c++)
        if (g_utf8_strchr(ui_kerning[i].second, -1, ui_advances[c].c)) in[c][i / 8] |= (unsigned char)(1 << i % 8);
    for (int c = 0; c < Chars; c++) {
        for (int other = 0; other < c && !ui.second[c]; other++) if (!memcmp(in[c], in[other], sizeof *in)) ui.second[c] = ui.second[other];
        if (!ui.second[c]) ui.second[c] = (unsigned char)ui.seconds++;
    }
    ui.kern = g_new0(unsigned short, (gsize)ui.firsts * (gsize)ui.seconds);
    for (int i = Pairs; i--;) for (int c = 0; c < Chars; c++)                   /* the first row that has a pair counts */
        if (in[c][i / 8] & 1 << i % 8) ui.kern[ui.pair[i] * ui.seconds + ui.second[c]] = (unsigned short)(i + 1);
}
/* the character whose metrics a glyph has: its index in ui_advances, or -1 */
static int ui_glyph_char(unsigned g) { return ui.row[g] > 0 ? ui.row[g] - 1 : -1; }
/* What a row of the kerning table adds, in 1/2048 of the size. Italics were only measured in one label (at nine sizes on
   an iPhone), where text ones move the "e" of "We" half as far. */
static double ui_pair(int i, const double part[6], UIKind kind) {
    const short *by = ui_kerning[i].by;
    double black = part[2] + part[3], thin = part[4] + part[5], display = part[1] + part[3] + part[5], text = by[0];
    if (kind == UIItalic) text += by[5];
    return (text * (1 - display) + by[1] * display) * (1 - black) + (by[2] * (1 - display) + by[3] * display) * black + by[4] * thin;
}
/* Writes a pair adjustment subtable with iOS's kerning for the measured characters. It comes first in its lookup, so the
   bundled font's own pairs only apply after other glyphs. Returns its length, or 0 without room. */
static size_t ui_write_pairs(unsigned char *t, size_t room, const double part[6], UIKind kind, double em) {
    int rows = ui.firsts, columns = ui.seconds;
    size_t at = 16 + 2 * (size_t)rows * columns, classes = 6 + 2 * (size_t)ui.glyphs, ranges = 0;
    if (at > room) return 0;
    memset(t, 0, at);
    /* As in ui_kerning_classes, the first matching row takes precedence. */
    for (int i = (int)G_N_ELEMENTS(ui_kerning); i--;) {
        double k = ui_pair(i, part, kind);
        for (const char *p = ui_kerning[i].second; *p; p = g_utf8_next_char(p)) {
            int c = ui_metrics_row(g_utf8_get_char(p)) - 1;
            if (c >= 0) put16(t + 16 + 2 * ((size_t)ui.pair[i] * columns + ui.second[c]), (int)lround(k * em));
        }
    }
    put16(t, 2); put16(t + 4, 4); put16(t + 12, rows); put16(t + 14, columns);  /* by class; the first one's advance */
    for (int second = 0; second < 2; second++) {
        put16(t + 8 + 2 * second, (int)at);
        if (at + classes > room) return 0;
        put16(t + at, 1); put16(t + at + 2, 0); put16(t + at + 4, (int)ui.glyphs);
        for (unsigned g = 0; g < ui.glyphs; g++) {
            int c = ui_glyph_char(g);
            put16(t + at + 6 + 2 * g, c < 0 || (g == ui.raised && !second) ? 0 : (second ? ui.second : ui.first)[c]);
        }
        at += classes;
    }
    put16(t + 2, (int)at);                                                      /* the glyphs it is for */
    size_t list = at; at += 4;
    for (unsigned g = 0, covered = 0; g < ui.glyphs; g++) {
        if (!ui.row[g] || ui.row[g] == UIOther) continue;
        unsigned from = g;
        while (g + 1 < ui.glyphs && ui.row[g + 1] && ui.row[g + 1] != UIOther) g++;
        if (at + 6 > room) return 0;
        put16(t + at, (int)from); put16(t + at + 2, (int)g); put16(t + at + 4, (int)covered);
        covered += g - from + 1; at += 6; ranges++;
    }
    put16(t + list, 2); put16(t + list + 2, (int)ranges);
    return at > 0xffff ? 0 : at;
}
/* A list of tagged tables (scripts, languages, features), written with its tables behind it; tables holds what each is:
   scripts have a default language and a list of others; languages and features end in a list of indices. *end moves past
   what is written. */
enum { UIIndices = 0, UILanguages = 1 };
static int ui_copy_list(unsigned char *out, size_t room, size_t *end, size_t to, UITable *t, size_t from, size_t own, size_t origin, int inside, unsigned fixed) {
    unsigned count = ui_get(t, from);
    if (!ui_array(t, from + 2, count, 6) || to + 2 + 6 * (size_t)count > room) return 0;
    memcpy(out + to, t->data + from, 2 + 6 * (size_t)count);
    if (*end < to + 2 + 6 * (size_t)count) *end = to + 2 + 6 * (size_t)count;
    for (unsigned i = 0; i < count; i++) {
        size_t old = origin + ui_get(t, from + 6 + 6 * (size_t)i), at = *end;
        if (at - own > 0xffff) return 0;
        put16(out + to + 6 + 6 * i, (int)(at - own));
        if (inside == UIIndices) {
            unsigned indices = ui_get(t, old + fixed);
            size_t length = fixed + 2 + 2 * (size_t)indices;
            if (!ui_array(t, old, (unsigned)(length / 2), 2) || length > room - at) return 0;
            memcpy(out + at, t->data + old, length);
            *end = at + length;
        } else {
            size_t head = 4 + 6 * (size_t)ui_get(t, old + 2), plain = ui_get(t, old);
            if (head > room - at) return 0;
            *end = at + head;
            if (!ui_copy_list(out, room, end, at + 2, t, old + 2, at, old, UIIndices, 4)) return 0;
            put16(out + at, plain ? (int)(*end - at) : 0);
            if (plain) {
                size_t length = 6 + 2 * (size_t)ui_get(t, old + plain + 4);
                if (!ui_array(t, old + plain, (unsigned)(length / 2), 2) || length > room - *end) return 0;
                memcpy(out + *end, t->data + old + plain, length);
                *end += length;
            }
        }
    }
    return 1;
}
/* Writes the start of a face's GPOS table: the bundled one's scripts and features, and lookups that point to its
   subtables, further on in the collection, after the face's own pairs. The table reaches to the end of the bundled one. */
static int ui_kern(unsigned char *out, size_t room, const double part[6], UIKind kind, double em) {
    unsigned char *gpos = ui.font + ui.gpos;
    UITable table = { gpos, ui.gpos_length, 1 << 16 }, *t = &table;
    size_t was = ui_get(t, 8), at = 10, mine = 0;
    unsigned lookups = ui_get(t, was), letter = 0;
    if (room < 10 || ui_get(t, 0) != 1 || !was || !ui_array(t, was + 2, lookups, 2)) return 0;
    memset(out, 0, 10); put16(out, 1);
    for (int i = 0; i < 2; i++) {                                               /* scripts, features */
        size_t list = at;
        put16(out + 4 + 2 * i, (int)list);
        if (!ui_copy_list(out, room, &at, list, t, ui_get(t, 4 + 2 * (size_t)i), list, ui_get(t, 4 + 2 * (size_t)i), i ? UIIndices : UILanguages, 2)) return 0;
    }
    size_t list = at;
    if (list + 2 + 2 * (size_t)lookups > room) return 0;
    put16(out + 8, (int)list); put16(out + list, (int)lookups);
    at += 2 + 2 * (size_t)lookups;
    for (unsigned g = 0; g < ui.glyphs && !letter; g++) if (ui_glyph_char(g) >= 0 && ui_advances[ui_glyph_char(g)].c == 'T') letter = g;
    for (unsigned i = 0; i < lookups; i++) {
        size_t lookup = was + ui_get(t, was + 2 + 2 * (size_t)i), subs[64];
        unsigned type = ui_get(t, lookup), flag = ui_get(t, lookup + 2), count = ui_get(t, lookup + 4), pairs = 0;
        if (count > 64 || !ui_array(t, lookup + 6, count, 2)) return 0;
        for (unsigned j = 0; j < count; j++) {
            subs[j] = lookup + ui_get(t, lookup + 6 + 2 * (size_t)j);
            if (type == 9) subs[j] += (size_t)ui_get(t, subs[j] + 4) << 16 | ui_get(t, subs[j] + 6);
        }
        if (type == 9 && count) type = ui_get(t, lookup + ui_get(t, lookup + 6) + 2);
        if (type == 2) for (unsigned j = 0; j < count; j++) pairs |= ui_glyph_class(t, subs[j] + ui_get(t, subs[j] + 2), letter, 0);
        /* the pairs go with the letters' own; the bundled font adjusts punctuation in further lookups, which would add to them */
        if (type == 2 && !pairs) count = 0;
        pairs = pairs && !mine;
        unsigned all = count + pairs, head = 6 + 2 * all + (flag & 0x10 ? 2 : 0);
        if (at + head + 8 * (size_t)all > room || at - list > 0xffff) return 0;
        put16(out + list + 2 + 2 * i, (int)(at - list));
        unsigned char *l = out + at;
        put16(l, 9); put16(l + 2, (int)flag); put16(l + 4, (int)all);
        if (flag & 0x10) put16(l + 6 + 2 * all, (int)ui_get(t, lookup + 6 + 2 * (size_t)ui_get(t, lookup + 4)));
        for (unsigned j = 0; j < all; j++) {
            size_t sub = at + head + 8 * (size_t)j;
            put16(l + 6 + 2 * j, (int)(sub - at));
            put16(out + sub, 1); put16(out + sub + 2, (int)type);
            if (pairs && !j) mine = sub;
            else put32(out + sub + 4, (unsigned)(gpos + subs[j - pairs] - (out + sub)));
        }
        at += head + 8 * (size_t)all;
    }
    if (!mine || !ui_write_pairs(out + at, room - at, part, kind, em)) return 0;
    put32(out + mine + 4, (unsigned)(at - mine));
    return 1;
}
/* Writes a face's own tables: iOS's advances and kerning at a size and weight, and the bearings. */
static void ui_write_face(int k, double size, int weight, UIKind kind) {
    double part[6], right[6], em = ui.units / 2048. / ui_scale(size), others = 0;   /* em: from 1/2048 of the UIFont's size to the font's units */
    int optical, bold;
    ui_designs(size, weight, kind, part); ui_designs(size, weight, UIText, right);
    ui_axes(size, weight, &optical, &bold);
    hb_font_t *font = hb_font_create(ui.face);
    const hb_variation_t axes[] = { { HB_TAG('o', 'p', 's', 'z'), optical / 10.f }, { HB_TAG('w', 'g', 'h', 't'), (float)bold } };
    hb_font_set_scale(font, ui.units, ui.units);
    hb_font_set_variations(font, axes, 2);
    enum { Chars = sizeof ui_advances / sizeof *ui_advances };
    double advance[Chars];                                                      /* in units of the bundled font */
    for (int i = 0; i < Chars; i++) {
        advance[i] = 0;
        for (int p = 0; p < 6; p++)
            advance[i] += part[p] * (kind == UIText ? ui_advances[i].text[p] : kind == UIItalic ? ui_advances[i].italic[p] : ui_advances[i].rounded[p / 2]);
        advance[i] *= em;
    }
    double digit = 0;
    for (int p = 0; p < 6; p++) digit += part[p] * (kind == UIRounded ? ui_tabular_rounded[p / 2] : ui_tabular[p]) * em;
    unsigned char *m = ui.map + ui.metrics + k * ui.step;
    const unsigned char *hmtx = ui.font + ui.hmtx;
    memcpy(m, hmtx, 4 * (size_t)ui.glyphs);
    int letters = 0;
    for (int i = 0; i < Chars; i++) {
        gunichar c = ui_advances[i].c; hb_codepoint_t glyph;
        if (c < 'a' || c > 'z' || !hb_font_get_nominal_glyph(font, c, &glyph)) continue;
        others += advance[i] - hb_font_get_glyph_h_advance(font, glyph); letters++;
    }
    if (letters) others /= letters;
    double display = ui_display(size), shift = kind == UIRounded ? UIRoundedShift * em : 0;
    if (kind == UIItalic) {
        /* Centre the shear on the lowercase body. Its height varies with both optical size and weight.
           HarfBuzz already reports this in font units at the selected axes. */
        hb_position_t xheight;
        hb_ot_metrics_get_position_with_fallback(font, HB_OT_METRICS_TAG_X_HEIGHT, &xheight);
        shift = -UISlant * xheight / 2;
        ui.faces[k].italic_shift = shift / em;
    }
    for (unsigned g = 0; g < ui.glyphs; g++) {
        unsigned from = ui.plain[g] && ui.plain[g] < ui.glyphs ? ui.plain[g] : g;
        int row = ui.row[g];
        if (!row && from == g && kind != UIItalic) continue;
        /* the variations change the advance by as much as before, whatever hmtx has */
        int own = (short)get16(hmtx + 4 * g), left = ui.left[from], varied = hb_font_get_glyph_h_advance(font, g) - own;
        double width = hb_font_get_glyph_h_advance(font, from), start = shift;
        int tabular = row < 0 && row > UIOther ? UITabular - row : -1;
        if (row > 0 || tabular >= 0) {
            double to = row > 0 ? advance[row - 1] : digit, ordinary_width = width;
            /* The tabular figures use the ordinary outlines with extra space on either side. Keep their optical
               bearings by splitting only the change in that extra space. The 1 lost its foot in ui_change_shapes,
               so its original bearings no longer apply. */
            if (tabular >= 0 && tabular != 1) {
                gunichar c = '0' + (gunichar)tabular;
                hb_codepoint_t ordinary;
                int base = ui_metrics_row(c);
                if (base > 0 && hb_font_get_nominal_glyph(font, c, &ordinary)) {
                    ordinary_width = hb_font_get_glyph_h_advance(font, ordinary);
                    double extra = width - ordinary_width;
                    row = base;
                    start += (digit - advance[row - 1] - extra) / 2;
                }
            }
            const short *by = tabular == 1 ? ui_tabular_one_right : NULL;
            gunichar c = row > 0 ? ui_advances[row - 1].c : 0;
            int wide = 0;
            for (unsigned i = 0; c && i < G_N_ELEMENTS(ui_shapes); i++) if (ui_shapes[i].c == c) {
                by = ui_shapes[i].right;
                wide = ui_shapes[i].wide;
                break;
            }
            if (kind == UIText && wide && (c == '0' || c == '6' || c == '8' || c == '9')) {
                /* The round figures have equal side bearings in the bundled face.
                   Its widths vary nonlinearly with weight. Centre the scaled cell
                   at the actual axes, keeping the small opposite optical offsets
                   of the system display design's 6 and 9. */
                start += (advance[row - 1] - ordinary_width * wide / 1000.) / 2;
                start += (c == '6' ? -12 : c == '9' ? 12 : 0) * part[1] * em;
            } else if (by) {
                start += (by[0] * (1 - display) + by[1] * display + (by[2] * (1 - display) + by[3] * display) * (right[2] + right[3]) + by[4] * (right[4] + right[5])) * em;
                /* the same letter in the other designs is as wide more or less on both sides */
                if (row > 0 && kind != UIText) for (int p = 0; p < 6; p++) start -= right[p] * ui_advances[row - 1].text[p] * em / 2;
                if (row > 0 && kind != UIText) start += advance[row - 1] / 2;
            } else start += (to - width) / 2;
            width = to;
        } else if (row == UIOther && width > 0) { width += others; start += others / 2; }
        put16(m + 4 * g, MAX(0, (int)lround(width) - varied));
        put16(m + 4 * g + 2, left + (int)lround(start));
    }
    hb_font_destroy(font);
    unsigned char *d = ui.map + ui.dirs + k * ui.dir, *own = ui.map + ui.kerning + k * ui.room;
    int kerned = ui_kern(own, ui.room, part, kind, em);
    for (unsigned i = 0, n = get16(d + 4); i < n; i++) {
        unsigned char *r = d + 12 + 16 * i;
        if (!memcmp(r, "GPOS", 4) && kerned) { put32(r + 8, (unsigned)(own - ui.map)); put32(r + 12, (unsigned)(ui.font + ui.gpos + ui.gpos_length - own)); }
    }
}
/* The family list for system text. Without a free face, one that is close in weight and size has to do. The lock
   protects face allocation and publication only. It does not synchronise Pango layout or drawing. */
static const char *ui_family(double size, int weight, UIKind kind, char *buf, size_t cap) {
    if (!have_ui_faces) return SYSTEM_SANS;
    int italic = kind == UIItalic, start = italic ? UIUpright : 0, best = -1;
    double nearest = HUGE_VAL;
    size = ui_face_size(size, kind == UIRounded);
    int between = (size != 17 && size != 28) || weight % 100 || weight < 100 || weight > 100 * UIWeights;
    pthread_mutex_lock(&ui_lock);
    for (int k = start; k < start + ui.count[italic]; k++) {
        double away = fabs(ui.faces[k].size - size) + abs(ui.faces[k].weight - weight) / 10. + (ui.faces[k].kind != kind ? 100 : 0);
        if (away < nearest) { nearest = away; best = k; }
    }
    if (nearest > 0 && (!between || ui.between[italic] < (italic ? UIItalicBetween : UIBetween))) {
        best = start + ui.count[italic]++;
        ui.between[italic] += between;
        ui.faces[best].size = size; ui.faces[best].weight = weight; ui.faces[best].kind = kind;
        ui_write_face(best, size, weight, kind);
    }
    pthread_mutex_unlock(&ui_lock);
    snprintf(buf, cap, "isim UI %d," SYSTEM_SANS, best);
    return buf;
}
struct ui_pens { double size, part[6], tracking; UIKind kind; int tabular; };
static void ui_pens_for(struct ui_pens *p, double size, int weight, UIKind kind, int tabular) {
    double face = ui_face_size(size, kind == UIRounded);
    p->size = size; p->kind = kind; p->tabular = tabular;
    p->tracking = ui_spacing(size, kind == UIRounded);
    ui_designs(face, weight, kind, p->part);
}
/* iOS's kerning between two characters, in points; 0 when there is none or one was not measured */
static double ui_pen_kern(const struct ui_pens *p, gunichar c, gunichar next) {
    if (!have_ui_faces) return 0;
    int row = c ? ui_metrics_row(c) - 1 : -1, second = next ? ui_metrics_row(next) - 1 : -1;
    int pair = row < 0 || second < 0 ? 0 : ui.kern[ui.first[row] * ui.seconds + ui.second[second]];
    if (!pair) return 0;
    return ui_pair(pair - 1, p->part, p->kind) * p->size / 2048;
}
/* The colon between digits is another one, raised, with small kerns of its own before some of them ("9:30"). The layout
   has none there. */
static int ui_raised_colon(gunichar before, gunichar c, gunichar next) { return c == ':' && g_unichar_isdigit(before) && g_unichar_isdigit(next); }
static double ui_raised_kern(const struct ui_pens *p, gunichar next) {
    double by = 0;
    for (int i = 0; i < 6 && p->kind == UIText && next >= '0' && next <= '9'; i++) by += p->part[i] * ui_raised_kerning[next - '0'][i];
    return by * p->size / 2048;
}
/* How far the pen goes from a character to the next one, in points and not rounded, as iOS adds it up; the faces hold whole
   units of the bundled font. No character before or next: 0. Less than 0 when the character was not measured. */
static double ui_step(const struct ui_pens *p, gunichar before, gunichar c, gunichar next) {
    int row = c ? ui_metrics_row(c) - 1 : -1;
    if (!have_ui_faces || row < 0) return -1;     /* same base letters as ui_glyph_rows, including accents */
    double sum = 0;
    int digit = p->tabular && c >= '0' && c <= '9';
    for (int i = 0; i < 6; i++)
        sum += p->part[i] * (digit ? p->kind == UIRounded ? ui_tabular_rounded[i / 2] : ui_tabular[i] :
                             p->kind == UIText ? ui_advances[row].text[i] : p->kind == UIItalic ? ui_advances[row].italic[i] : ui_advances[row].rounded[i / 2]);
    int kerns = !digit && !(p->tabular && next >= '0' && next <= '9');
    return sum * p->size / 2048 + p->tracking + (!kerns ? 0 : ui_raised_colon(before, c, next) ? ui_raised_kern(p, next) : ui_pen_kern(p, c, next));
}
/* The contour data is specific to the bundled Adwaita Sans build. A new
   revision or a repacked font needs a fresh check before applying it. */
static int ui_curve_source(const unsigned char *head, unsigned length) {
    return head && length >= 12 && get32(head + 4) == 0x00040042 && get32(head + 8) == 0x4cfd0caf;
}
/* Makes the collection for one bundled file and adds a family "isim UI n" for each face, copying the patterns fontconfig
   has for the file, so nothing is scanned again. */
static int ui_faces_from(const char *path) {
    FcFontSet *set = FcConfigGetFonts(FcConfigGetCurrent(), FcSetApplication);
    gchar *data = NULL; gsize size = 0;
    if (!set || !g_file_get_contents(path, &data, &size, NULL)) return 0;
    unsigned char *font = (unsigned char *)data;
    unsigned n = size > 12 ? get16(font + 4) : 0, hhea_len = 0, hmtx_len = 0, head_len = 0, gpos_len = 0, maxp_len = 0;
    const unsigned char *hhea = sfnt_table(font, size, "hhea", &hhea_len), *hmtx = sfnt_table(font, size, "hmtx", &hmtx_len),
                        *head = sfnt_table(font, size, "head", &head_len), *gpos = sfnt_table(font, size, "GPOS", &gpos_len),
                        *maxp = sfnt_table(font, size, "maxp", &maxp_len);
    unsigned glyphs = hhea && hhea_len >= 36 ? get16(hhea + 34) : 0;
    int added = 0;
    /* a font whose last glyphs share an advance (more glyphs than hmtx has) stays as it is: the tables made here have one for each */
    if (maxp_len < 6 || get16(maxp + 4) != glyphs) glyphs = 0;
    if (hmtx && head && gpos && head_len >= 20 && glyphs && hmtx_len >= 4 * glyphs && size < 1u << 30) {
        size_t round = 3, rows = 0;
        ui_kerning_classes();
        rows = 2 * (size_t)ui.firsts * ui.seconds;
        ui.glyphs = glyphs; ui.size = size; ui.units = get16(head + 18);
        ui.hmtx = (size_t)(hmtx - font); ui.gpos = (size_t)(gpos - font); ui.gpos_length = gpos_len;
        ui.row = calloc(glyphs, sizeof *ui.row); ui.plain = calloc(glyphs, sizeof *ui.plain); ui.left = calloc(glyphs, sizeof *ui.left);
        ui.dirs = 12 + 4 * UIFaces; ui.dir = 12 + 16 * (size_t)n;
        ui.metrics = (ui.dirs + UIFaces * ui.dir + round) & ~round; ui.step = (hmtx_len + round) & ~round;
        ui.kerning = ui.metrics + UIFaces * ui.step; ui.room = (rows + 4 * (size_t)glyphs + 8192 + round) & ~round;
        unsigned shapes[UIShapes] = { 0 };
        ui_plain_letters(font, size);
        GByteArray *glyf = g_byte_array_new(), *loca = g_byte_array_new();
        int reshaped = ui.row && ui.plain && ui.left && ui_glyph_rows(font, size, glyphs, ui.row, ui.plain, shapes);
        ui.raised = shapes[UIRaisedColon];
        if (reshaped) { ui_change_shapes(font, size, ui.units, shapes); reshaped = ui_reshape(font, size, glyphs, ui.row, glyf, loca); }
        size_t body = ui.kerning + UIFaces * ui.room, drawn = body + ((size + round) & ~round), total = drawn + glyf->len + loca->len;
        int memory = reshaped ? isim_shm_create("isim-ui-font", total) : -1;
        char file[64];
        ui.map = memory >= 0 ? isim_shm_map(memory, total, 1) : NULL;
        if (ui.map && isim_shm_path(memory, file, sizeof file)) {
            unsigned char *out = ui.map;
            ui.graded = ui_curve_source(head, head_len);
            ui.font = out + body;
            memcpy(ui.font, font, size);
            memcpy(out + drawn, glyf->data, glyf->len); memcpy(out + drawn + glyf->len, loca->data, loca->len);
            for (unsigned g = 0; g < glyphs; g++) {
                unsigned from = get32(loca->data + 4 * g), to = get32(loca->data + 4 * g + 4);
                if (to - from >= 10) ui.left[g] = (short)get16(glyf->data + from + 2);
            }
            hb_blob_t *blob = hb_blob_create((const char *)ui.font, (unsigned)size, HB_MEMORY_MODE_READONLY, NULL, NULL);
            ui.face = hb_face_create(blob, 0);
            hb_blob_destroy(blob);
            memcpy(out, "ttcf\0\1\0\0", 8);
            put32(out + 8, UIFaces);
            for (int k = 0; k < UIFaces; k++) {
                unsigned char *d = out + ui.dirs + k * ui.dir;
                put32(out + 12 + 4 * k, (unsigned)(d - out));
                memcpy(d, font, ui.dir);
                for (unsigned i = 0; i < n; i++) {
                    unsigned char *r = d + 12 + 16 * i;
                    put32(r + 8, memcmp(r, "hmtx", 4) ? (unsigned)(get32(r + 8) + body) : (unsigned)(ui.metrics + k * ui.step));
                    if (!memcmp(r, "glyf", 4)) { put32(r + 8, (unsigned)drawn); put32(r + 12, glyf->len); }
                    if (!memcmp(r, "loca", 4)) { put32(r + 8, (unsigned)(drawn + glyf->len)); put32(r + 12, loca->len); }
                }
            }
            for (int i = 0, count = set->nfont; i < count; i++) {
                FcChar8 *of;
                if (FcPatternGetString(set->fonts[i], FC_FILE, 0, &of) != FcResultMatch || strcmp((const char *)of, path)) continue;
                FcBool variable = FcFalse;
                FcPatternGetBool(set->fonts[i], FC_VARIABLE, 0, &variable);
                if (!variable) continue;                                    /* not the named instances */
                for (int k = 0; k < UIFaces; k++) {
                    FcPattern *p = FcPatternDuplicate(set->fonts[i]);
                    char family[32]; snprintf(family, sizeof family, "isim UI %d", k);
                    FcPatternDel(p, FC_FILE); FcPatternAddString(p, FC_FILE, (const FcChar8 *)file);
                    FcPatternDel(p, FC_FAMILY); FcPatternAddString(p, FC_FAMILY, (const FcChar8 *)family);
                    FcPatternDel(p, FC_FULLNAME); FcPatternDel(p, FC_POSTSCRIPT_NAME);
                    /* Pango drops every variation of a face with an index unless the index names an instance (above bit 16);
                       system_font sets all the axes, so which instance does not matter */
                    FcPatternDel(p, FC_INDEX); FcPatternAddInteger(p, FC_INDEX, 1 << 16 | k);
                    /* of the face's contextual forms iOS only has the raised colon (see system_font): "->" stays as typed,
                       and brackets and hyphens keep their height next to capitals */
                    FcPatternDel(p, FC_FONT_FEATURES); FcPatternAddString(p, FC_FONT_FEATURES, (const FcChar8 *)"calt=0");
                    if (k >= UIUpright) {
                        FcMatrix slant = { 1, UISlant, 0, 1 };
                        FcPatternDel(p, FC_SLANT); FcPatternAddInteger(p, FC_SLANT, FC_SLANT_ITALIC);
                        FcPatternDel(p, FC_MATRIX);
                        /* Width variants share the face but leave its matrix to system_width_matrix, which
                           combines the slant with the requested scale. Keep the ordinary italic unmodified. */
                        for (int i = 0; i < 2; i++) {
                            FcPattern *variant = FcPatternDuplicate(p);
                            if (!variant) continue;
                            FcPatternDel(variant, FC_WIDTH);
                            FcPatternAddInteger(variant, FC_WIDTH, i ? FC_WIDTH_CONDENSED : FC_WIDTH_EXPANDED);
                            if (!FcFontSetAdd(set, variant)) FcPatternDestroy(variant);
                        }
                        FcPatternAddMatrix(p, FC_MATRIX, &slant);
                    }
                    if (FcFontSetAdd(set, p)) added++; else FcPatternDestroy(p);
                }
            }
        } else {
            isim_shm_unmap(ui.map, total);
            free(ui.row); free(ui.plain); free(ui.left); g_free(ui.kern);
            memset(&ui, 0, sizeof ui);
            if (memory >= 0) close(memory);
        }
        g_byte_array_free(glyf, TRUE); g_byte_array_free(loca, TRUE);
    }
    g_free(data);
    return added;
}
/* An outline being drawn, in the bundled monospaced font's units (1000 to the em) */
typedef struct { double x[256], y[256]; unsigned char on[256]; unsigned short ends[8]; int points, contours; } MonoShape;
static void mono_point(MonoShape *m, double x, double y, int on) {
    if (m->points < 256) { m->x[m->points] = x; m->y[m->points] = y; m->on[m->points++] = (unsigned char)on; }
}
static void mono_close(MonoShape *m) { if (m->contours < 8) m->ends[m->contours++] = (unsigned short)(m->points - 1); }
static void mono_polygon(MonoShape *m, int count, const double at[][2]) {
    for (int i = 0; i < count; i++) mono_point(m, at[i][0], at[i][1], 1);
    mono_close(m);
}
/* An oval between two corners; power is 2 for an ellipse, and more for one with straighter sides. A hole runs the other way. */
static void mono_oval(MonoShape *m, double left, double bottom, double right, double top, double power, int hole) {
    enum { Arcs = 16 };
    double at[2 * Arcs + 1][2];
    for (int i = 0; i <= 2 * Arcs; i++) {
        double turn = (hole ? 1 : -1) * M_PI * i / Arcs, c = cos(turn), s = sin(turn);
        at[i][0] = (left + right) / 2 + (right - left) / 2 * copysign(pow(fabs(c), 2 / power), c);
        at[i][1] = (bottom + top) / 2 + (top - bottom) / 2 * copysign(pow(fabs(s), 2 / power), s);
    }
    for (int i = 0; i < 2 * Arcs; i += 2) {
        mono_point(m, at[i][0], at[i][1], 1);
        mono_point(m, 2 * at[i + 1][0] - (at[i][0] + at[i + 2][0]) / 2, 2 * at[i + 1][1] - (at[i][1] + at[i + 2][1]) / 2, 0);
    }
    mono_close(m);
}
/* A slightly squared quarter ellipse from the previous point to (x, y). The two controls lie on
   the tangents at the ends. TrueType supplies the point halfway between them on the curve. */
static void mono_quarter(MonoShape *m, double x, double y, int horizontal) {
    double from_x = m->x[m->points - 1], from_y = m->y[m->points - 1], k = .44;
    double dx = (x - from_x) * k, dy = (y - from_y) * k;
    mono_point(m, from_x + (horizontal ? dx : 0), from_y + (horizontal ? 0 : dy), 0);
    mono_point(m, x - (horizontal ? 0 : dx), y - (horizontal ? dy : 0), 0);
    mono_point(m, x, y, 1);
}
/* Draw the monospaced figures with a common cap height, overshoot and stroke weight. The digits that
   have the same basic form in the bundled font still differ in the slope of the 5, the reach of the 3's
   middle bar, the counters of the 8 and the terminals of the 2. stem and bar are the widths of upright and
   level strokes. The extra reach of the heavier digits is given by more. */
static int mono_shape(MonoShape *m, gunichar c, double stem, double bar, double more) {
    /* 1443/2048 em high in a cell of 1266/2048 em, in the scaled face's units. */
    const double top = 734, middle = 301, overshoot = 15, dot = .5 * (stem + 89), height = 1.08 * dot;
    memset(m, 0, sizeof *m);
    switch (c) {
    case '0': {
        double left = 70 - more, right = 532 + more, low = -16, high = top + 16, lean = 1.1, half = .65 * stem, x = (left + right) / 2, y = (low + high) / 2;
        double reach = (right - left) / 2 - .75 * stem;
        mono_oval(m, left, low, right, high, 2.32, 0);
        mono_oval(m, left + stem, low + bar, right - stem, high - bar, 2.36, 1);
        mono_polygon(m, 4, (const double[][2]){ { x - reach, y + (half - reach) / lean }, { x + reach, y + (half + reach) / lean }, { x + reach, y + (reach - half) / lean }, { x - reach, y - (half + reach) / lean } });
        return 1;
    }
    case '1': {
        double right = 325 + stem / 2;
        mono_polygon(m, 8, (const double[][2]){ { right - stem, 0 }, { right - stem, top - 1.25 * bar }, { 80 - more, 498 - more }, { 80 - more, 498 - more + 1.17 * bar }, { right - stem + 4, top }, { right, top }, { right, 0 }, { right - 1, 0 } });
        mono_polygon(m, 4, (const double[][2]){ { 81 - more, 0 }, { 81 - more, bar }, { 558 + more, bar }, { 558 + more, 0 } });
        return 1;
    }
    case '2': {
        double left = 83 - more, right = 508 + more, apex = 295, high = top + overshoot;
        double turn = 542, tip = 524, foot = left + 3, rise = 65, slope = .85;
        mono_point(m, left, tip, 1);
        mono_quarter(m, apex, high, 0); mono_quarter(m, right, turn, 1);
        /* The head turns into a diagonal that ends in a flat foot. */
        double corner = foot + 1.22 * stem + (bar - rise) * slope;
        mono_point(m, right, bar + (right - corner) / slope, 0);
        mono_point(m, right - 112, bar + (right - 112 - corner) / slope, 1);
        mono_point(m, corner, bar, 1); mono_point(m, right + 12, bar, 1); mono_point(m, right + 12, 0, 1);
        mono_point(m, foot, 0, 1); mono_point(m, foot, rise, 1);
        mono_point(m, right - stem - 80, rise + (right - stem - 80 - foot) / slope, 1);
        mono_point(m, right - stem, rise + (right - stem - foot) / slope, 0);
        mono_point(m, right - stem, turn, 1);
        mono_quarter(m, apex, high - bar, 0); mono_quarter(m, left + stem, tip, 1);
        mono_close(m);
        return 1;
    }
    case '3': {
        double left = 67 - more, right = 536 + more, crown = right - 31, centre = 298;
        double high = top + overshoot, low = -overshoot, waist = 379, half = .48 * bar;
        mono_point(m, left + 14, 543, 1);
        mono_quarter(m, centre, high, 0); mono_quarter(m, crown, 556, 1);
        mono_point(m, crown, 432, 0); mono_point(m, 384, waist + 8, 1);
        mono_point(m, right, 339, 0); mono_point(m, right, 202, 1);
        mono_quarter(m, centre, low, 0); mono_quarter(m, left, 195, 1);
        mono_point(m, left + stem, 195, 1);
        mono_quarter(m, centre, low + bar, 0); mono_quarter(m, right - stem, 202, 1);
        mono_quarter(m, 293, waist - half, 0);
        mono_point(m, 217 - more, waist - half, 1); mono_point(m, 217 - more, waist + half, 1); mono_point(m, 293, waist + half, 1);
        mono_quarter(m, crown - stem, 556, 1);
        mono_quarter(m, centre, high - bar, 0); mono_quarter(m, left + 14 + stem, 543, 1);
        mono_close(m);
        return 1;
    }
    case '4': {
        double left = 69 - more, right = 563 + more, wide = 1.02 * stem, lean = .468, foot = left - 1, low = 194 - .49 * bar, high = low + .98 * bar, x = 420, half = .46 * stem;
        mono_polygon(m, 7, (const double[][2]){ { left, low }, { left, high }, { foot + lean * (top - high), top }, { foot + lean * (top - high) + wide, top }, { foot + wide + 2, high }, { right, high }, { right, low } });
        mono_polygon(m, 4, (const double[][2]){ { x - half, 0 }, { x - half, 442 }, { x + half, 442 }, { x + half, 0 } });
        return 1;
    }
    case '5': {
        double left = 72 - more, right = 529 + more, low = -overshoot, tip = 195, turn = 231;
        double spine = left + 10, slope = .08, high = 478 + more, join = 320, shoulder = 420;
        mono_point(m, left, tip, 1); mono_point(m, left + stem, tip, 1);
        mono_quarter(m, 299, low + bar, 0); mono_quarter(m, right - stem, turn, 1);
        mono_quarter(m, 299, high - .97 * bar, 0);
        mono_point(m, 203, high - .97 * bar, 0); mono_point(m, spine + stem, join, 1);
        mono_point(m, spine, join, 1); mono_point(m, spine + (top - join) * slope, top, 1);
        mono_point(m, right - 38, top, 1); mono_point(m, right - 38, top - bar, 1);
        mono_point(m, spine + .9 * stem + (top - bar - join) * slope, top - bar, 1);
        mono_point(m, spine + .9 * stem + (shoulder - join) * slope, shoulder, 1);
        mono_point(m, 222, high, 0); mono_point(m, 316, high, 1);
        mono_quarter(m, right, turn, 1); mono_quarter(m, 299, low, 0); mono_quarter(m, left, tip, 1);
        mono_close(m);
        return 1;
    }
    case '6': case '9': {
        double left = 70 - more, right = 536 + more, low = -overshoot, high = 467 + more, x = 317 - more, wide = 1.14 * stem;
        /* The straight stroke becomes the bowl's left side. */
        double lean = .675, side = (low + high) / 2, turn = top - (x - left) / lean;
        double after = 2 * turn - side, low_end = high - .45 * bar;
        mono_oval(m, left, low, right, high, 2.04, 0);
        /* The bowl's crown leans right, leaving a notch where it meets the rising stroke. */
        for (int i = 0; i < m->points; i++) if (m->y[i] > side) m->x[i] += 25 * pow((m->y[i] - side) / (high - side), 2);
        mono_oval(m, left + stem, low + bar, right - stem, high - .87 * bar, 2.09, 1);
        mono_point(m, left, side, 1); mono_point(m, left, turn, 0); mono_point(m, left + lean * (after - turn), after, 1);
        mono_point(m, x, top, 1); mono_point(m, x + wide, top, 1); mono_point(m, x + wide - lean * (top - low_end), low_end, 1);
        mono_close(m);
        /* Rotate about the cell centre for a 9. */
        for (int i = 0; c == '9' && i < m->points; i++) { m->x[i] = 2 * middle - m->x[i]; m->y[i] = top - m->y[i]; }
        return 1;
    }
    case '7': {
        double left = 75 - more, right = 533 + more, wide = 1.06 * stem, x = 181 - wide / 2, y = top - bar;
        mono_polygon(m, 7, (const double[][2]){ { x, 0 }, { right - .99 * stem, y }, { left, y }, { left, top }, { right, top }, { right, y - 6 }, { x + wide, 0 } });
        return 1;
    }
    case '8': {
        /* Overlap the two loops at the waist and cut both counters clear of the join. */
        double bottom = -16, high = top + 16, waist = 384, half = .49 * bar;
        double lower = 62 - more, upper = 89 - more, cx = 303;
        mono_oval(m, lower, bottom, 2 * cx - lower, waist + .25 * bar, 2.1, 0);
        mono_oval(m, upper, waist - .22 * bar, 2 * cx - upper, high, 2.1, 0);
        mono_oval(m, lower + 1.02 * stem, bottom + .97 * bar, 2 * cx - lower - 1.02 * stem, waist - half, 2.1, 1);
        mono_oval(m, upper + stem, waist + half, 2 * cx - upper - stem, high - .97 * bar, 2.1, 1);
        return 1;
    }
    case ',': case ';': {
        const double at = -170, wide = .93 * stem;                              /* wider at the top */
        mono_polygon(m, 4, (const double[][2]){ { 256 - wide, at }, { 240 - (stem - 83) / 2, at + 331 }, { 347 + (stem - 83) / 2, at + 331 }, { 256, at } });
        if (c == ',') return 1;
        mono_oval(m, middle - dot, 482 - height, middle + dot, 482 + height, 2, 0);
        return 1;
    }
    case ':': mono_oval(m, middle - dot, 482 - height, middle + dot, 482 + height, 2, 0);     /* and the lower one */
        /* fall through */
    case '.': mono_oval(m, middle - dot, 91 - height, middle + dot, 91 + height, 2, 0); return 1;
    }
    return 0;
}
/* Appends an outline to a glyf table; returns its left edge. */
static int mono_append(GByteArray *out, const MonoShape *m) {
    unsigned char two[2];
#define MONO_PUT(value) do { put16(two, value); g_byte_array_append(out, two, 2); } while (0)
    int box[4] = { 32767, 32767, -32768, -32768 };
    for (int i = 0; i < m->points; i++) {
        int x = (int)lround(m->x[i]), y = (int)lround(m->y[i]);
        box[0] = MIN(box[0], x); box[1] = MIN(box[1], y); box[2] = MAX(box[2], x); box[3] = MAX(box[3], y);
    }
    MONO_PUT(m->contours);
    for (int i = 0; i < 4; i++) MONO_PUT(box[i]);
    for (int i = 0; i < m->contours; i++) MONO_PUT(m->ends[i]);
    MONO_PUT(0);
    for (int i = 0; i < m->points; i++) g_byte_array_append(out, &m->on[i], 1);
    for (int i = 0, from = 0; i < m->points; i++) { int x = (int)lround(m->x[i]); MONO_PUT(x - from); from = x; }
    for (int i = 0, from = 0; i < m->points; i++) { int y = (int)lround(m->y[i]); MONO_PUT(y - from); from = y; }
#undef MONO_PUT
    while (out->len & 3) g_byte_array_append(out, (const guint8 *)"", 1);
    return box[0];
}
/* Makes a copy in memory of a bundled monospaced file with those characters redrawn, and names it in file. */
static int mono_redraw(const char *path, char *file, size_t cap) {
    static const char redrawn[] = "0123456789.,:;";
    gchar *data = NULL; gsize size = 0;
    if (!g_file_get_contents(path, &data, &size, NULL)) return 0;
    unsigned char *font = (unsigned char *)data;
    unsigned glyf_len = 0, loca_len = 0, head_len = 0, hhea_len = 0, hmtx_len = 0, done = 0;
    const unsigned char *glyf = sfnt_table(font, size, "glyf", &glyf_len), *loca = sfnt_table(font, size, "loca", &loca_len), *hhea = sfnt_table(font, size, "hhea", &hhea_len);
    unsigned char *head = (unsigned char *)sfnt_table(font, size, "head", &head_len), *hmtx = (unsigned char *)sfnt_table(font, size, "hmtx", &hmtx_len);
    FT_Library lib; FT_Face face;
    if (glyf && loca && head && hhea && hmtx && head_len >= 52 && hhea_len >= 36 && size < 1u << 28 && get16(head + 18) == 1000 && !FT_Init_FreeType(&lib)) {
        if (!FT_New_Memory_Face(lib, font, (FT_Long)size, 0, &face)) {
            unsigned glyphs = (unsigned)face->num_glyphs, words = get16(head + 50) ? 4 : 2, widths = get16(hhea + 34), ids[sizeof redrawn - 1];
            int box[2][4] = { { 0 } };                                          /* the 1 and the 7: a stem, and a bar over a thinner part */
            GByteArray *shapes = g_byte_array_new(), *places = g_byte_array_new();
            int ok = widths && widths <= glyphs && loca_len >= (glyphs + 1) * words && hmtx_len >= 4 * widths + 2 * (glyphs - widths);
            for (unsigned i = 0; i < sizeof ids / sizeof *ids; i++) ok &= (ids[i] = FT_Get_Char_Index(face, (FT_ULong)redrawn[i])) && ids[i] < glyphs;
            /* the widths of a heavy file's strokes: the 1 is its stem at the foot, and the 7's bar ends where its left side does */
            for (int i = 0; ok && i < 2; i++) {
                if (FT_Load_Char(face, i ? '7' : '1', FT_LOAD_NO_SCALE) || face->glyph->format != FT_GLYPH_FORMAT_OUTLINE) { ok = 0; break; }
                const FT_Outline *o = &face->glyph->outline;
                FT_BBox all; FT_Outline_Get_CBox(o, &all);
                box[i][0] = i ? (int)all.yMin : (int)all.xMax;
                for (int k = 0; k < o->n_points; k++) {
                    if (!i && o->points[k].y == all.yMin) box[i][0] = MIN(box[i][0], (int)o->points[k].x);
                    if (i && o->points[k].x == all.xMin) box[i][0] = box[i][0] == all.yMin ? (int)o->points[k].y : MIN(box[i][0], (int)o->points[k].y);
                }
                box[i][1] = i ? (int)all.yMax : (int)all.xMax;
            }
            double stem = box[0][1] - box[0][0] + 1, bar = (box[1][1] - box[1][0]) * 1.1;
            ok &= stem > 20 && stem < 200 && bar > 20 && bar < 200;
            unsigned char four[4];
            for (unsigned g = 0; ok && g <= glyphs; g++) {
                put32(four, shapes->len); g_byte_array_append(places, four, 4);
                if (g == glyphs) break;
                MonoShape shape;
                const unsigned *mine = NULL;
                for (unsigned i = 0; i < sizeof ids / sizeof *ids; i++) if (ids[i] == g) mine = &ids[i];
                if (mine && mono_shape(&shape, (gunichar)redrawn[mine - ids], stem, bar, (stem - 83) / 5)) {
                    put16(hmtx + (g < widths ? 4 * g + 2 : 4 * widths + 2 * (g - widths)), mono_append(shapes, &shape));
                    continue;
                }
                const unsigned char *at = loca + g * words;
                unsigned from = words == 4 ? get32(at) : 2 * get16(at), to = words == 4 ? get32(at + 4) : 2 * get16(at + 2);
                if (from > to || to > glyf_len) { ok = 0; break; }
                g_byte_array_append(shapes, glyf + from, to - from);
                while (shapes->len & 3) g_byte_array_append(shapes, (const guint8 *)"", 1);
            }
            size_t body = (size + 3) & ~(size_t)3, total = body + shapes->len + places->len;
            int memory = ok ? isim_shm_create("isim-mono-font", total) : -1;
            unsigned char *map = memory >= 0 ? isim_shm_map(memory, total, 1) : NULL;
            if (map && isim_shm_path(memory, file, cap)) {
                put16(head + 50, 1);                                            /* places take four bytes */
                memcpy(map, font, size);
                memcpy(map + body, shapes->data, shapes->len); memcpy(map + body + shapes->len, places->data, places->len);
                for (unsigned i = 0, n = get16(map + 4); i < n; i++) {
                    unsigned char *r = map + 12 + 16 * i;
                    if (!memcmp(r, "glyf", 4)) { put32(r + 8, (unsigned)body); put32(r + 12, shapes->len); }
                    if (!memcmp(r, "loca", 4)) { put32(r + 8, (unsigned)(body + shapes->len)); put32(r + 12, places->len); }
                }
                done = 1;
            }
            isim_shm_unmap(map, total);                                         /* the file stays, for fontconfig */
            if (!done && memory >= 0) close(memory);
            g_byte_array_free(shapes, TRUE); g_byte_array_free(places, TRUE);
            FT_Done_Face(face);
        }
        FT_Done_FreeType(lib);
    }
    g_free(data);
    return (int)done;
}
/* iOS's monospaced letters are wider than the bundled ones in the same advance, and some are drawn in another way; without
   those, the bundled zero with a slash comes closest */
static void add_mono_faces(void) {
    FcFontSet *set = FcConfigGetFonts(FcConfigGetCurrent(), FcSetApplication);
    const FcMatrix wide = { UIMonoWidth, 0, 0, 1 };
    for (int i = 0, count = set ? set->nfont : 0; i < count; i++) {
        FcChar8 *family, *of;
        char file[64];
        if (FcPatternGetString(set->fonts[i], FC_FAMILY, 0, &family) != FcResultMatch || strcmp((const char *)family, "Adwaita Mono")) continue;
        FcPattern *p = FcPatternDuplicate(set->fonts[i]);
        int redrawn = FcPatternGetString(p, FC_FILE, 0, &of) == FcResultMatch && mono_redraw((const char *)of, file, sizeof file);
        FcPatternDel(p, FC_FAMILY); FcPatternAddString(p, FC_FAMILY, (const FcChar8 *)"isim UI Mono");
        FcPatternDel(p, FC_FULLNAME); FcPatternDel(p, FC_POSTSCRIPT_NAME);
        FcPatternDel(p, FC_MATRIX); FcPatternAddMatrix(p, FC_MATRIX, &wide);
        if (redrawn) { FcPatternDel(p, FC_FILE); FcPatternAddString(p, FC_FILE, (const FcChar8 *)file); }
        else { FcPatternDel(p, FC_FONT_FEATURES); FcPatternAddString(p, FC_FONT_FEATURES, (const FcChar8 *)"zero"); }
        if (FcFontSetAdd(set, p)) have_mono_faces = 1; else FcPatternDestroy(p);
    }
}
static void add_ui_faces(const char *dir) {
    char path[PATH_MAX + 64];
    gchar *plain = g_canonicalize_filename(dir, NULL);       /* as fontconfig names the files */
    snprintf(path, sizeof path, "%s/AdwaitaSans-Regular.ttf", plain); have_ui_faces = ui_faces_from(path) > 0;
    add_mono_faces();
    g_free(plain);
}
