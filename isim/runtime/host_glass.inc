/* Liquid Glass selection, shape rendering and material sampling. Included by host.c
 * after its backdrop helpers, sharing the current Cairo target and pane history. */

/* three box blurs of colours in a small grid, whose edges go on outside; ping-pongs between `at` and `was`
   (zero full-grid memcpy) with branch-free interior horizontal and vertical loops. */
static int soften(float (*at)[3], int w, int h, int r) {
    size_t row = (size_t)w * 3;
    if (r < 1 || w < 1 || h < 1) return 1;
    float (*was)[3] = malloc(sizeof *was * (size_t)w * (size_t)h);
    double *sums = malloc(sizeof *sums * row), part = 1. / (2 * r + 1);
    if (!was || !sums) { free(was); free(sums); return 0; }
    int mid_lo = r < w ? r : w;
    int mid_hi = w - r - 1 > mid_lo ? w - r - 1 : mid_lo;
    for (int pass = 0; pass < 3; pass++) {
        /* Horizontal: at -> was */
        for (int j = 0; j < h; j++) {
            const float (*restrict a)[3] = at + (size_t)j * w;
            float (*restrict to)[3] = was + (size_t)j * w;
            double b = (double)a[0][0] * (r + 1), g = (double)a[0][1] * (r + 1), e = (double)a[0][2] * (r + 1);
            for (int i = 1; i <= r; i++) { const float *c = a[MIN(w - 1, i)]; b += c[0]; g += c[1]; e += c[2]; }
            int i = 0;
            for (; i < mid_lo; i++) {
                const float *in = a[MIN(w - 1, i + r + 1)];
                to[i][0] = (float)(b * part); to[i][1] = (float)(g * part); to[i][2] = (float)(e * part);
                b += in[0] - a[0][0]; g += in[1] - a[0][1]; e += in[2] - a[0][2];
            }
            for (; i < mid_hi; i++) {
                const float *in = a[i + r + 1], *out = a[i - r];
                to[i][0] = (float)(b * part); to[i][1] = (float)(g * part); to[i][2] = (float)(e * part);
                b += in[0] - out[0]; g += in[1] - out[1]; e += in[2] - out[2];
            }
            for (; i < w; i++) {
                const float *in = a[MIN(w - 1, i + r + 1)], *out = a[MAX(0, i - r)];
                to[i][0] = (float)(b * part); to[i][1] = (float)(g * part); to[i][2] = (float)(e * part);
                b += in[0] - out[0]; g += in[1] - out[1]; e += in[2] - out[2];
            }
        }
        /* Vertical: was -> at */
        const float *wflat = (const float *)was;
        for (size_t i = 0; i < row; i++) sums[i] = (double)wflat[i] * (r + 1);
        for (int j = 1; j <= r; j++) {
            const float *a = wflat + row * (size_t)MIN(h - 1, j);
            for (size_t i = 0; i < row; i++) sums[i] += a[i];
        }
        for (int j = 0; j < h; j++) {
            float *restrict to = at[(size_t)j * w];
            const float *restrict in = wflat + row * (size_t)MIN(h - 1, j + r + 1);
            const float *restrict out = wflat + row * (size_t)MAX(0, j - r);
            for (size_t i = 0; i < row; i++) { to[i] = (float)(sums[i] * part); sums[i] += in[i] - out[i]; }
        }
    }
    free(was);
    free(sums);
    return 1;
}
static int on_any_pane(double x, double y) {
    for (int i = 0; i < glass_ground.n; i++) { const double *q = glass_ground.pane[i].box; if (x > q[0] && x < q[2] && y > q[1] && y < q[3]) return 1; }
    return 0;
}
/* The pill of the selected tab on a bar's glass: it blurs the glass as it stands, also what is brighter than white, twice
   (what is behind stays there as a soft shape in a wide glow), and gives it more colour and less light. It sees 40 points
   along the bar and 12 up and down, and past the bar's edge as if the glass went on there: the page turned into what glass
   makes of it. Measured over pages of many colours in both appearances.
   `part` 0 to 1: how much of it is there while it turns into a lens. Ink on it is mixed in its own way (isim_host_pop_ink). */
static void glass_selection(double x, double y, double w, double h, double r, int dark, double part) {
    if (!(part > 0 && w > 0 && h > 0)) return;
    part = fmin(1, part);
    static const double full[2][3] = { { 1.098, -.1688, 1.212 }, { .877, -.0735, 1.221 } };           /* light's gain and offset, colour's gain */
    const double *f = full[!!dark], gain = 1 + (f[0] - 1) * part, offset = 255 * f[1] * part, more = 1 + (f[2] - 1) * part;
    static const double past_bar[2][3] = { { .6, .431, .75 }, { .8, .122, 1 } };                /* what glass makes of a page, likewise */
    const double *g = past_bar[!!dark];
    /* A tab may start between pixels when the bar divides unevenly.
       Its selection mask uses only complete columns at that origin. */
    double ux = 1, uy = 0;
    cairo_user_to_device_distance(cr, &ux, &uy);
    if (w > h && ux > 0 && uy == 0) w = fmax(h, floor(w * ux + 1e-6) / ux);
    int on = glass_pane_at(x, y, w, h), sw, sh, ss;
    double beyond = on ? 40 : 2, over = on ? 12 : 2;
    double scale = hypot(ux, uy);
    struct seen seen = sample_backdrop(x, y, w, h, beyond * scale, 1);
    cairo_surface_t *tgt = cairo_get_group_target(cr), *small = NULL;
    const uint32_t *px = surface_argb(tgt, &sw, &sh, &ss);
    double b[4], own[4], ox, oy;
    cairo_surface_get_device_offset(tgt, &ox, &oy);
    device_box(x, y, w, h, own);
    device_box(x - beyond, y - over, w + 2 * beyond, h + 2 * over, b);
    const double *bar = on ? glass_ground.pane[on - 1].box : NULL;
    double end = bar ? .5 * fmin(bar[2] - bar[0], bar[3] - bar[1]) : 0;
    double spread = fmin(5 * scale, end / 5);
    int cell = MAX(1, (int)lround(scale));
    int l = (int)fmax(0, floor(b[0] + ox)), t = (int)fmax(0, floor(b[1] + oy)), right = (int)fmin(sw, ceil(b[2] + ox)), bottom = (int)fmin(sh, ceil(b[3] + oy));
    int W = (right - l + cell - 1) / cell, H = (bottom - t + cell - 1) / cell;
    size_t cells = W > 0 && H > 0 ? (size_t)W * (size_t)H : 0;
    float (*at)[3] = px && cells ? malloc(sizeof *at * cells * 2) : NULL, (*wide)[3] = at ? at + cells : NULL;
    if (at) small = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
    int mw, mh, ms;
    uint32_t *to = small ? surface_argb(small, &mw, &mh, &ms) : NULL;
    double light = 0;                                                         /* of the pill itself */
    int lit = 0;
    if (to) {
        const struct glass_past *past = on ? glass_past_of(on) : NULL;
        for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) {
            int x0 = l + i * cell, y0 = t + j * cell, x1 = MIN(right, x0 + cell), y1 = MIN(bottom, y0 + cell);
            unsigned sum[3] = { 0 };
            for (int v = y0; v < y1; v++) for (int u = x0; u < x1; u++) for (int k = 0; k < 3; k++) sum[k] += px[(size_t)v * ss + u] >> 8 * k & 255;
            double off[3] = { 0 };
            if (past) glass_past_at(past, .5 * (x0 + x1 - 1) - ox, .5 * (y0 + y1 - 1) - oy, off);
            float *c = at[(size_t)j * W + i];
            for (int k = 0; k < 3; k++) c[k] = (float)(sum[k] / (double)((x1 - x0) * (y1 - y0)) + 255 * off[k]);
            double u = .5 * (x0 + x1) - ox, v = .5 * (y0 + y1) - oy;
            if (!bar) continue;
            double dx = bar[0] + end - u, dy = bar[1] + end - v;
            dx = MAX(0, MAX(dx, u - bar[2] + end)); dy = MAX(0, MAX(dy, v - bar[3] + end));
            if (dx + dy <= end - 1.5 * cell) continue;                        /* well inside of the bar */
            double out = hypot(dx, dy) - end;
            double page = fmin(1, fmax(0, out / cell + 1.5));                 /* the lit rim is not glass to look through */
            if (!(page > 0) || ((u < bar[0] || u > bar[2] || v < bar[1] || v > bar[3]) && on_any_pane(u, v))) continue;             /* other glass beside it */
            double luma = c[2] * .21 + c[1] * .72 + c[0] * .07;
            for (int k = 0; k < 3; k++) c[k] += (float)(page * (g[0] * luma + 255 * g[1] + g[2] * (c[k] - luma) - c[k]));
        }
        memcpy(wide, at, sizeof *at * cells);
        soften(at, W, H, (int)lround(3 * part * hypot(ux, uy) / cell));
        soften(wide, W, H, (int)lround(17 * part * hypot(ux, uy) / cell));
        /* only the cells the pill shows, and two more on each side for the filter */
        int i0 = (int)fmax(0, floor((own[0] + ox - l) / cell) - 2), i1 = (int)fmin(W, ceil((own[2] + ox - l) / cell) + 2);
        int j0 = (int)fmax(0, floor((own[1] + oy - t) / cell) - 2), j1 = (int)fmin(H, ceil((own[3] + oy - t) / cell) + 2);
        for (int j = j0; j < j1; j++) for (int i = i0; i < i1; i++) {
            float *c = at[(size_t)j * W + i];
            for (int k = 0; k < 3; k++) c[k] = .3f * c[k] + .7f * wide[(size_t)j * W + i][k];
            double luma = c[2] * .21 + c[1] * .72 + c[0] * .07;
            double u = l + (i + .5) * cell - ox, v2 = t + (j + .5) * cell - oy;
            /* The selection sits below the lip. The soft inner shade stays
               with the bar as the pill moves and falls a little below the
               rim. Keep its width in points on scaled surfaces. */
            double shade = 0;
            if (bar && !dark && spread > 0) {
                double dx = fmax(0, fmax(bar[0] + end - u, u - bar[2] + end));
                double sy = v2 - .8 * spread;
                double dy = fmax(0, fmax(bar[1] + end - sy, sy - bar[3] + end));
                double normal = hypot(dx, dy);
                double distance = (end - normal) / spread - 1.2;
                double facing = normal > 0 ? dy / normal : 0;
                /* Only the bright, diffuse backlight is attenuated. */
                double lightness = fmin(1, fmax(0, luma / 255));
                double bright = lightness * lightness;
                shade = .012 * part * bright * bright * (.4 + .6 * facing * facing) * exp(-.5 * distance * distance);
            }
            uint32_t v = 0xff000000u;
            for (int k = 0; k < 3; k++) v |= (uint32_t)lround(fmin(255, fmax(0, (gain * luma + offset + more * (c[k] - luma)) * (1 - shade)))) << 8 * k;
            to[(size_t)j * ms + i] = v;
            if (u > own[0] && u < own[2] && v2 > own[1] && v2 < own[3]) { light += luma; lit++; }
        }
        light = fmax(0, gain * light / MAX(1, lit) + offset) / 255;
        cairo_surface_mark_dirty(small);
        cairo_save(cr);
        cairo_new_path(cr);
        /* The flat selection has the continuous corners of a filled
           layer. The glass bar around it keeps its own panel contour. */
        rounded(x, y, w, h, r);
        cairo_identity_matrix(cr);
        cairo_pattern_t *p = cairo_pattern_create_for_surface(small);
        cairo_matrix_t m;
        cairo_matrix_init_scale(&m, 1. / cell, 1. / cell); cairo_matrix_translate(&m, ox - l, oy - t);
        cairo_pattern_set_matrix(p, &m);
        cairo_pattern_set_filter(p, CAIRO_FILTER_BILINEAR);
        cairo_pattern_set_extend(p, CAIRO_EXTEND_PAD);
        restore_before_fill(&seen);
        cairo_set_source(cr, p);
        cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
        cairo_fill(cr);
        cairo_restore(cr);
        cairo_pattern_destroy(p);
    }
    if (small) cairo_surface_destroy(small);
    free(at);
    see_own(&seen);
    if (!on || !to) return;
    struct glass_pane *pane = &glass_ground.pane[on - 1];
    device_box(x, y, w, h, pane->held.box);
    pane->held.light = light * part;
}
/* Liquid Glass (iOS 26+ material, isim's approximation), drawn from a signed distance field of the shapes:
 * - shapes closer than `spacing` merge into one (smooth union), like UIGlassContainerEffect / GlassEffectContainer;
 *   per-frame drawing of animated frames makes them morph as they move;
 * - a soft shadow, the backdrop lightly blurred (glass bends light; it is not a frosted material) and refracted
 *   (lensing: near the rim the backdrop is magnified toward the inside), a translucent body (tinted per shape),
 *   a faint glow and a specular rim along the edges that face up or down, and a thin line around the outside.
 * shapes: 5 doubles each (x, y, w, h, corner radius), user space; tints: 4 each (alpha 0: none) or NULL; pressed: per
 * shape (interactive highlight) or NULL. flags: 1 dark appearance, 2 clear (more transparent, used over media), 4 no
 * shadow, 8 all pressed, 16 (with 2) a held selection's lens, which magnifies what is behind it and gathers in its
 * surroundings at the rim; `spacing` is then how far it is lifted, 0 (invisible) to 1. Rotated or skewed transforms
 * fall back to isim_gfx_glass_path (no merging or refraction). */
ISIM_GUEST_ABI void isim_gfx_pop_group_shadow(const double *rgba, double radius, double dx, double dy);
/* the device's Liquid Glass settings, from the global preferences (Settings writes them; re-read when the file
 * changes) or the environment, which wins:
 * - tint (ISIMLiquidGlassTint, ISIM_GLASS_TINT): 0 the clearest .. 0.5 the default .. 1 the most tinted (iOS 26's
 *   Display & Brightness › Liquid Glass: Clear 0.5 / Tinted 1; iOS 27's Appearance › Liquid Glass slider);
 * - Reduce Transparency (ISIMReduceTransparency) makes the glass nearly opaque, Increase Contrast (ISIMIncreaseContrast)
 *   darkens its edge.
 * Early iOS 27 presets add a darker inner edge to compact controls. */
struct glass_style { double tint; int reduce, contrast, extra_edge; };
static int glass_pref_bool(const char *xml, const char *key) {
    char k[96]; snprintf(k, sizeof k, "<key>%s</key>", key);
    const char *p = strstr(xml, k);
    if (!p) return 0;
    p += strlen(k); p += strspn(p, " \t\r\n");
    return !strncmp(p, "<true/>", 7) || !strncmp(p, "<integer>1</integer>", 20);
}
static double glass_pref_number(const char *xml, const char *key, double fallback) {
    char k[96]; snprintf(k, sizeof k, "<key>%s</key>", key);
    const char *p = strstr(xml, k);
    if (!p) return fallback;
    p += strlen(k); p += strspn(p, " \t\r\n");
    if (!strncmp(p, "<real>", 6)) return atof(p + 6);
    if (!strncmp(p, "<integer>", 9)) return atof(p + 9);
    return fallback;
}
static struct glass_style glass_style(void) {
    static struct glass_style st;
    static struct timespec seen; static int loaded;
    char path[1100]; const char *data = getenv("ISIM_DATA"), *home = getenv("HOME");
    if (data && *data) snprintf(path, sizeof path, "%s/Library/Preferences/.GlobalPreferences.plist", data);
    else snprintf(path, sizeof path, "%s/.local/share/isim/Library/Preferences/.GlobalPreferences.plist", home ? home : "");
    struct stat sb;
    int have = stat(path, &sb) == 0;
    if (!loaded || (have ? (sb.st_mtim.tv_sec != seen.tv_sec || sb.st_mtim.tv_nsec != seen.tv_nsec) : seen.tv_sec != 0)) {
        loaded = 1;
        seen = have ? sb.st_mtim : (struct timespec){ 0, 0 };
        /* The measured rim already includes the inner edge on iOS 27.3.1.
           Keep the earlier 27.x approximation for presets before that reference. */
        int os = isim_os_version();
        st = (struct glass_style){ .tint = 0.5, .extra_edge = os >= 270000 && os < 270301 };
        FILE *f = have ? fopen(path, "r") : NULL;
        if (f) {
            static char buf[262144];
            size_t n = fread(buf, 1, sizeof buf - 1, f); fclose(f); buf[n] = 0;
            st.tint = glass_pref_number(buf, "ISIMLiquidGlassTint", 0.5);
            st.reduce = glass_pref_bool(buf, "ISIMReduceTransparency");
            st.contrast = glass_pref_bool(buf, "ISIMIncreaseContrast");
        }
    }
    struct glass_style r = st;
    const char *e;
    if ((e = getenv("ISIM_GLASS_TINT")) && *e) r.tint = atof(e);
    if ((e = getenv("ISIM_REDUCE_TRANSPARENCY")) && *e) r.reduce = atoi(e) != 0;
    if ((e = getenv("ISIM_INCREASE_CONTRAST")) && *e) r.contrast = atoi(e) != 0;
    r.tint = fmin(1, fmax(0, r.tint));
    return r;
}
/* the body's opacity for the tint: the clearest glass is about half as opaque as the default, the most tinted a
   frost; Reduce Transparency makes it nearly opaque */
static double glass_body(double base, struct glass_style g) {
    double f = g.tint <= 0.5 ? 0.45 + 0.55 * g.tint / 0.5 : 1 + 0.9 * (g.tint - 0.5) / 0.5;
    double a = fmin(0.9, base * f);
    return g.reduce ? fmax(a, 0.9) : a;
}
static void glass_path(double x, double y, double w, double h, double r, const double *tint, int flags) {
    int dark = flags & 1, clear = flags & 2;
    r = fmin(r, fmin(w, h) / 2);
    if (!(flags & 4)) {
        cairo_push_group(cr);
        rounded_panel(x, y, w, h, r); cairo_set_source_rgba(cr, 0, 0, 0, 1); cairo_fill(cr);
        double sh[4] = { 0, 0, 0, dark ? 0.12 : 0.06 };
        isim_gfx_pop_group_shadow(sh, 10, 0, 3);
    }
    struct glass_style gs = glass_style();
    isim_gfx_backdrop_blur(x, y, w, h, r, (clear ? 1.5 : 3.5) * (0.6 + 0.8 * gs.tint));
    cairo_save(cr);
    rounded_panel(x, y, w, h, r); cairo_clip(cr);
    double a = glass_body(clear ? 0.10 : (dark ? 0.24 : 0.42), gs);
    if (dark && !clear) cairo_set_source_rgba(cr, 0.15, 0.15, 0.16, a); else cairo_set_source_rgba(cr, 1, 1, 1, a);
    cairo_paint(cr);
    if (tint && tint[3] > 0) { cairo_set_source_rgba(cr, tint[0], tint[1], tint[2], tint[3] * (clear ? 0.55 : 0.88)); cairo_paint(cr); }
    if (flags & 8) { cairo_set_source_rgba(cr, 1, 1, 1, dark ? 0.12 : 0.25); cairo_paint(cr); }
    cairo_restore(cr);
    double lw = 1;
    rounded_panel(x + lw / 2, y + lw / 2, w - lw, h - lw, fmax(0, r - lw / 2));
    cairo_pattern_t *rim = cairo_pattern_create_linear(x, y, x, y + h);
    double hi = clear ? 0.42 : (dark ? 0.28 : 0.72), mid = clear ? 0.28 : (dark ? 0.04 : 0.22);
    cairo_pattern_add_color_stop_rgba(rim, 0, 1, 1, 1, hi);
    cairo_pattern_add_color_stop_rgba(rim, 0.5, 1, 1, 1, mid);
    cairo_pattern_add_color_stop_rgba(rim, 1, 1, 1, 1, hi);
    cairo_set_line_width(cr, lw); cairo_set_source(cr, rim); cairo_stroke(cr); cairo_pattern_destroy(rim);
}
/* Precompute in device pixels. A shape's thickness sets how far the
   background bends. Its shorter side is a useful, scale-independent proxy. */
struct glass_shape {
    double cx, cy, hx, hy, radius;
    double along[2];     /* how far its corners ease into the top and bottom, and into the sides: a radius, less where there is no room (glass_ease) */
    double join;         /* how far its join with the shapes before it reaches (glass_join_reach) */
    double turn;         /* how much the line outside it turns with the direction from its middle (glass_stroke_strength) */
    double centred;      /* how much its lens bends light towards its middle (glass_inward) */
    double reach, bow, wave;      /* how far its corners reach along the sides for the lens, the exponent of their curve (0: circles) and the size of what it is off by */
    double top, dim, band, bend, inner, outer, gather, tone[6], vivid[4], beside, dispersion, large, big, panel, sides, wall, shade, soft, inv_soft, edge_lim;      /* soft: the shadow's blur (sigma) */
    const double *tint;
    double tint_gain[3], tint_rest, tint_end;      /* how each tint channel follows the luma of the glass under it, where it is the tint itself, and the brightest that counts (glass_tint_partner) */
    double tinted;      /* 0 without a tint, up to 1 for an opaque one: fades between the two edge looks */
    int pressed;
};

static inline double clamp01(double v) { return v > 0 ? (v < 1 ? v : 1) : 0; }
/* e to the power -x for x >= 0, to a few parts in ten million: the light and the shadow of glass need it at most pixels. */
static inline double fading(double x) {
    if (!(x < 700)) return 0;
    x *= 1.4426950408889634;
    int64_t n = (int64_t)(x + .5); double f = n - x, whole;
    int64_t bits = (1023 - n) << 52; memcpy(&whole, &bits, sizeof whole);
    return whole * (1 + f * (.6931471805599453 + f * (.2402265069591007 + f * (.05550410866482158 + f * (.009618129107628477 + f * (.001333355814642844 + f * .0001540353039338161))))));
}
/* The part of a blurred edge's shadow left `t` standard deviations times the root of 2 beyond it: half of erfc(t). */
static float shadow_left[514];
static pthread_once_t shadow_once = PTHREAD_ONCE_INIT;
static void shadow_table(void) { for (int i = 0; i < 514; i++) shadow_left[i] = (float)(.5 * erfc(i / 64. - 4)); }
static inline double shadow_at(double t) {
    t = (t + 4) * 64;
    if (!(t > 0)) return 1;
    if (t >= 512) return 0;
    int i = (int)t;
    return shadow_left[i] + (shadow_left[i + 1] - shadow_left[i]) * (t - i);
}

/* Four channels at once: two registers, in the same doubles as one by one. */
typedef double glass_four __attribute__((vector_size(32)));
typedef int glass_ints __attribute__((vector_size(16)));
typedef unsigned char glass_bytes __attribute__((vector_size(4)));
/* Widen to doubles at the call site. Returning a 256-bit vector changes
   the calling convention between builds with and without AVX. */
static inline glass_ints glass_pixel_ints(uint32_t v) {
    glass_bytes b; memcpy(&b, &v, sizeof b);
    return __builtin_convertvector(b, glass_ints);
}
#define GLASS_WIDE(v) __builtin_convertvector(glass_pixel_ints(v), glass_four)
/* A pixel in premultiplied BGRA order, as in Cairo's native ARGB32. */
static inline __attribute__((always_inline)) void glass_unpack(double g[4], uint32_t v) {
    glass_four a = GLASS_WIDE(v) * (1. / 255); memcpy(g, &a, sizeof a);
}
static inline __attribute__((always_inline)) uint32_t glass_pack(const double g[4]) {
    glass_four a; memcpy(&a, g, sizeof a);
    a = a * 255 + .5;
    for (int c = 0; c < 4; c++) a[c] = dmin(255.5, dmax(0, a[c]));
    glass_bytes b = __builtin_convertvector(__builtin_convertvector(a, glass_ints), glass_bytes);
    uint32_t v; memcpy(&v, &b, sizeof v);
    return v;
}
/* Both the rim and its outer stroke can borrow light from a brighter
   blur. Limit it to the pixel's own alpha after mixing with the page. */
static inline uint32_t glass_pack_edge(double g[4]) {
    if (g[3] < 1) for (int c = 0; c < 3; c++) g[c] = dmin(g[c], g[3]);
    return glass_pack(g);
}
static inline __attribute__((always_inline)) void glass_over(double g[4], double r, double green, double b, double alpha) {
    g[0] += (b - g[0]) * alpha;
    g[1] += (green - g[1]) * alpha;
    g[2] += (r - g[2]) * alpha;
    g[3] += (1 - g[3]) * alpha;
}

/* Blur samples are centered on the native pixel or on a block of 2 x 2.
   Map the centers, including the half-pixel offset at the lower resolution. */
static inline __attribute__((always_inline)) void glass_sample_stride(double g[4], const uint32_t *src, int w, int h,
                                                                        int stride, double x, double y) {
    x = dmin(w - 1, dmax(0, x)); y = dmin(h - 1, dmax(0, y));
    int i = (int)x, j = (int)y;
    const uint32_t *row0 = src + (size_t)j * stride + i, *row1 = j + 1 < h ? row0 + stride : row0;
    int step = i + 1 < w;
    double u = x - i, v = y - j, u0 = 1 - u, v0 = 1 - v;
    uint32_t p00 = row0[0], p10 = row0[step], p01 = row1[0], p11 = row1[step];
    glass_four a = (GLASS_WIDE(p00) * u0 + GLASS_WIDE(p10) * u) * v0 + (GLASS_WIDE(p01) * u0 + GLASS_WIDE(p11) * u) * v;
    a *= 1. / 255; memcpy(g, &a, sizeof a);
    if ((p00 & p10 & p01 & p11) >= 0xff000000u) g[3] = 1;
}

static inline __attribute__((always_inline)) void glass_sample(double g[4], const uint32_t *src, int w, int h, double x, double y) {
    glass_sample_stride(g, src, w, h, w, x, y);
}

/* A row of the blur between its rows, for all the pixels of one row that look straight through; then a place along it. */
struct glass_line { double (*at)[4]; int n; };
static void glass_line_fill(struct glass_line *l, const uint32_t *src, int h, double y) {
    y = dmin(h - 1, dmax(0, y));
    int j = (int)y; double v = y - j;
    const uint32_t *row0 = src + (size_t)j * l->n, *row1 = j + 1 < h ? row0 + l->n : row0;
    for (int i = 0; i < l->n; i++) {
        glass_four a = GLASS_WIDE(row0[i]) * (1. / 255), b = GLASS_WIDE(row1[i]) * (1. / 255);
        a += (b - a) * v; memcpy(l->at[i], &a, sizeof a);
        if ((row0[i] & row1[i]) >= 0xff000000u) l->at[i][3] = 1;
    }
}
static inline __attribute__((always_inline)) void glass_line_at(double g[4], const struct glass_line *l, double x) {
    x = dmin(l->n - 1, dmax(0, x));
    int i = (int)x; double u = x - i;
    const double *a = l->at[i], *b = l->at[i + (i + 1 < l->n)];
    for (int c = 0; c < 4; c++) g[c] = a[c] + (b[c] - a[c]) * u;
}

/* The midpoint of two bilinear taps is exact inside a cell. Across
   a cell centre the slope changes. Only skip the sample if that
   change costs at most two channel levels before tone mapping. */
static inline int glass_crosses_slope_change(const struct glass_line *line, double x, double sampling) {
    if (!line->at) return 0;
    int i = (int)(x + .5);
    double span = sampling - fabs(x - i);
    if (span <= 0 || i < 0 || i >= line->n) return 0;
    /* A clip shifts the grid origin. Treat a two-level tie consistently
       despite roundoff in the translated sampling coordinates. */
    const double *l = line->at[MAX(i - 1, 0)], *m = line->at[i], *r = line->at[MIN(i + 1, line->n - 1)];
    for (int c = 0; c < 4; c++)
        if (fabs(l[c] + r[c] - 2 * m[c]) * span > 4. / 255 + 1e-10) return 1;
    return 0;
}

/* Exact dyadic bilinear sample for ds == 2 unbent taps: weights in {1/4, 3/4}
   sum to 16, so integer weights * (1 / 4080) are bit-identical to glass_sample. */
static inline __attribute__((always_inline)) void glass_sample_ds2(double g[4], const uint32_t *src, const uint32_t *r0,
    const uint32_t *r1, int w, int h, int sx, int sy, int vh) {
    if (sx > 0 && sx < 2 * w - 1 && vh >= 0) {
        int si = (sx - 1) >> 1;
        uint32_t u1 = (sx & 1) ? 1u : 3u, u0 = 4u - u1, uvh = (uint32_t)vh, uvl = 4u - uvh;
        uint32_t w00 = u0 * uvh, w10 = u1 * uvh, w01 = u0 * uvl, w11 = u1 * uvl;
        uint32_t p00 = r0[si], p10 = r0[si + 1], p01 = r1[si], p11 = r1[si + 1];
        g[0] = (w00 * (p00 & 255) + w10 * (p10 & 255) + w01 * (p01 & 255) + w11 * (p11 & 255)) * (1. / 4080);
        g[1] = (w00 * ((p00 >> 8) & 255) + w10 * ((p10 >> 8) & 255) + w01 * ((p01 >> 8) & 255) + w11 * ((p11 >> 8) & 255)) * (1. / 4080);
        g[2] = (w00 * ((p00 >> 16) & 255) + w10 * ((p10 >> 16) & 255) + w01 * ((p01 >> 16) & 255) + w11 * ((p11 >> 16) & 255)) * (1. / 4080);
        g[3] = (p00 & p10 & p01 & p11) >= 0xff000000u ? 1.0
             : (w00 * (p00 >> 24) + w10 * (p10 >> 24) + w01 * (p01 >> 24) + w11 * (p11 >> 24)) * (1. / 4080);
        return;
    }
    glass_sample(g, src, w, h, (sx + .5) * .5 - .5, (sy + .5) * .5 - .5);
}

/* The same from full pixels that were themselves enlarged from the blocks of 2 x 2, as the lens of clear glass sees them: what
   it bends is a little softer than what it leaves in place. x, y: in pixels; up to three blocks each way add up. */
static inline int glass_blocks(double at, int n, int to[3], double part[3]) {
    int k = (int)floor(at), i = (k - 1) >> 1; double f = at - k;
    if (k & 1) { part[0] = .75 - .5 * f; part[1] = .25 + .5 * f; part[2] = 0; }
    else { part[0] = .25 - .25 * f; part[1] = .75; part[2] = .25 * f; }
    for (int j = 0; j < 3; j++) to[j] = MIN(n - 1, MAX(0, i + j));
    return part[2] > 0 ? 3 : 2;
}
static void glass_sample_twice(double g[4], const uint32_t *src, int w, int h, double x, double y) {
    int ix[3], iy[3]; double px[3], py[3];
    int nx = glass_blocks(dmin(2. * w, dmax(-1, x)), w, ix, px), ny = glass_blocks(dmin(2. * h, dmax(-1, y)), h, iy, py);
    glass_four sum = { 0 };
    uint32_t all = 0xff000000u;
    for (int j = 0; j < ny; j++) {
        const uint32_t *row = src + (size_t)iy[j] * w;
        glass_four line = GLASS_WIDE(row[ix[0]]) * px[0] + GLASS_WIDE(row[ix[1]]) * px[1];
        all &= row[ix[0]] & row[ix[1]];
        if (nx > 2) { line += GLASS_WIDE(row[ix[2]]) * px[2]; all &= row[ix[2]]; }
        sum += line * py[j];
    }
    sum *= 1. / 255; memcpy(g, &sum, sizeof sum);
    if (all == 0xff000000u) g[3] = 1;
}

/* What sRGB clipped from the gradients behind the glass, on a coarse grid: the colour each shows and, scaled as in
   host_paint.c, the part beyond it. The lattice belongs to the surface.
   A clipped redraw must sample the same hidden colours near the rim. */
struct glass_wide {
    float (*at)[6]; int w, h; double inv; int dx, dy; unsigned char *filtered;
    int x0, y0;
    const struct wide_list *masked;    /* borrowed for this draw */
};
static struct glass_wide glass_wide_samples(cairo_surface_t *tgt, int x0, int y0, int rW, int rH, double sc, int blurred) {
    const struct wide_list *l = cairo_surface_get_user_data(tgt, &wide_key);
    /* An isolated sampled gradient has a continuous colour before
       its final half-float rounding. Use a finer lattice for these
       colours. Stacked backdrops retain their composite estimate. */
    double rgb[3];
    cairo_matrix_t user[G_N_ELEMENTS(l->at)];
    unsigned texture = 0;
    for (int k = 0; blurred && l && k < l->n; k++) {
        const struct wide_gradient *w = &l->at[k];
        if (!w->beyond || w->x0 >= x0 + rW || w->x1 <= x0 || w->y0 >= y0 + rH || w->y1 <= y0 || !wide_isolated(l, w)) continue;
        user[k] = w->m;
        if (!cairo_matrix_invert(&user[k]) && isim_host_gradient_sample(w->shown, 0, 0, rgb, 1)) texture |= 1u << k;
    }
    int cell = MAX(4, (int)lround((texture ? 2 : 4) * sc));
    int dx = x0 % cell, dy = y0 % cell;
    if (dx < 0) dx += cell;
    if (dy < 0) dy += cell;
    x0 -= dx; y0 -= dy; rW += dx; rH += dy;
    struct glass_wide g = { NULL, rW / cell + 2, rH / cell + 2, 1. / cell, dx, dy, NULL, x0 + dx, y0 + dy, NULL };
    for (int k = 0; l && k < l->n; k++) {
        const struct wide_gradient *w = &l->at[k];
        if (w->x0 >= x0 + rW || w->x1 <= x0 || w->y0 >= y0 + rH || w->y1 <= y0 || (!g.at && !w->beyond)) continue;
        if (!g.at) {
            size_t nodes = (size_t)g.w * g.h;
            if (!(g.at = calloc(nodes, sizeof *g.at + !!texture))) return g;
            if (texture) g.filtered = (unsigned char *)(g.at + nodes);
        }
        if (w->covered) g.masked = l;
        cairo_surface_t *s[2];
        int ok = 1;
        for (int i = 0; i < 2; i++) {
            s[i] = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, g.w, g.h);
            cairo_t *c = cairo_create(s[i]);
            cairo_translate(c, .5, .5); cairo_scale(c, g.inv, g.inv); cairo_translate(c, -x0, -y0);
            cairo_transform(c, &w->m);
            if (!isim_host_gradient_band(c, i ? w->beyond : w->shown, i)) {
                if (i && !w->beyond) cairo_set_source_rgb(c, .5, .5, .5);
                else cairo_set_source(c, i ? w->beyond : w->shown);
                cairo_paint(c);
            }
            ok = ok && cairo_status(c) == CAIRO_STATUS_SUCCESS;
            cairo_destroy(c);
            cairo_surface_flush(s[i]);
        }
        const uint32_t *a = (const uint32_t *)cairo_image_surface_get_data(s[0]), *b = (const uint32_t *)cairo_image_surface_get_data(s[1]);
        int stride = cairo_image_surface_get_stride(s[0]) / 4;
        /* On a smooth sampled ramp the material sees the filtered
           texture, before display rounding. Retain the difference
           from the visible colour in all three channels. */
        for (int y = 0; ok && y < g.h; y++) for (int x = 0; x < g.w; x++) {
            /* the last nodes lie past the region and stand for its edge */
            double px = x0 + MIN(x * cell, rW - 1) + .5, py = y0 + MIN(y * cell, rH - 1) + .5;
            uint32_t p = a[(size_t)y * stride + x], e = b[(size_t)y * stride + x];
            if (px < w->x0 || px > w->x1 || py < w->y0 || py > w->y1 || p >> 24 < 255) continue;
            double hx = px, hy = py;
            cairo_matrix_transform_point(&w->cover, &hx, &hy);
            if (w->covered && cairo_region_contains_point(w->covered, (int)floor(hx), (int)floor(hy))) continue;
            float *q = g.at[(size_t)y * g.w + x];
            for (int c = 0; c < 3; c++) {
                q[c] = (float)((p >> 8 * c & 255) * (1. / 255));
                q[c + 3] = w->beyond ? (float)(((e >> 8 * c & 255) * (1. / 255) - .5) * .5) : 0;
            }
            if (texture & (1u << k)) {
                cairo_matrix_transform_point(&user[k], &px, &py);
                if (isim_host_gradient_sample(w->shown, px, py, rgb, 1)) {
                    g.filtered[(size_t)y * g.w + x] = k + 1;
                    for (int c = 0; c < 3; c++) q[c + 3] = (float)(rgb[2 - c] - q[c]);
                }
            }
        }
        cairo_surface_destroy(s[0]); cairo_surface_destroy(s[1]);
        if (!ok) { free(g.at); return (struct glass_wide){ 0 }; }
    }
    return g;
}
static struct glass_wide glass_wide_grid(cairo_surface_t *tgt, int x0, int y0, int rW, int rH, double sc) {
    return glass_wide_samples(tgt, x0, y0, rW, rH, sc, 0);
}
/* sample_backdrop copies a backdrop into a transparent group, but its
   extended colours still belong to the underlying surface. Recover
   these only if nothing in the group has covered that backdrop. */
static struct glass_wide glass_backdrop_wide(cairo_surface_t *tgt, int x0, int y0, int w, int h, double sc, int first_pass) {
    const struct seen *saved = glass_seen;
    /* A temporary canvas stores only pixels. Use the gradient history of
       the actual group, or its unobstructed parent in the nested pass. */
    cairo_surface_t *group = cairo_get_group_target(cr);
    if (group == tgt && (first_pass || !saved || saved->group != group || cairo_surface_get_user_data(group, &wide_key)))
        return glass_wide_samples(group, x0, y0, w, h, sc, 1);
    cairo_surface_t *under = cairo_surface_get_user_data(group, &wide_key) ? group :
        !first_pass && saved && saved->group == group ? saved->backdrop : NULL;
    if (!under || !cairo_surface_get_user_data(under, &wide_key)) return (struct glass_wide){ 0 };
    double ox, oy, ux, uy;
    cairo_surface_get_device_offset(tgt, &ox, &oy);
    cairo_surface_get_device_offset(under, &ux, &uy);
    double x = x0 + ux - ox, y = y0 + uy - oy;
    if (!(x > -w && x < cairo_image_surface_get_width(under) && y > -h && y < cairo_image_surface_get_height(under)) ||
        floor(x) != x || floor(y) != y) return (struct glass_wide){ 0 };
    return glass_wide_samples(under, (int)x, (int)y, w, h, sc, 1);
}

/* Give a backdrop sample at (x, y) its clipped part back, unless something else covers the gradient there. */
static __attribute__((noinline)) void glass_restore_gradient(double g[4], const struct glass_wide *wide, double x, double y, int interior) {
    /* An opaque matching pixel in a narrow hole can lie between all four nodes. */
    if (wide->masked && !gradient_wide_visible(wide->masked, wide->x0 + x, wide->y0 + y)) return;
    x = dmin(wide->w - 1.001, dmax(0, (x + wide->dx) * wide->inv));
    y = dmin(wide->h - 1.001, dmax(0, (y + wide->dy) * wide->inv));
    int i = (int)x, j = (int)y;
    size_t at = (size_t)j * wide->w + i;
    int filtered = 0;
    if (wide->filtered) {
        /* Only interpolate between nodes from the same sampled ramp.
           Zero denotes the ordinary composite estimate. */
        const unsigned char *owner = wide->filtered + at;
        filtered = owner[0];
        if (owner[1] != filtered || owner[wide->w] != filtered || owner[wide->w + 1] != filtered || (!filtered && interior)) return;
    }
    const float (*q)[6] = (const float (*)[6])wide->at + at, (*n)[6] = q + wide->w;
    double u = x - i, v = y - j, w00 = (1 - u) * (1 - v), w10 = u * (1 - v), w01 = (1 - u) * v, w11 = u * v, e[6], off = 0;
    for (int c = 0; c < 6; c++) e[c] = q[0][c] * w00 + q[1][c] * w10 + n[0][c] * w01 + n[1][c] * w11;
    for (int c = 0; c < 3; c++) off = dmax(off, fabs(g[c] - e[c]));
    double part = clamp01(2 - 50 * off);
    if (filtered) {
        /* Account for the loss from rounding the screen and the blur
           separately. Preserve edges and unrelated overlaid colours. */
        double restore = clamp01(2 - (255. / 2) * off);
        for (int c = 0; c < 3; c++) g[c] += part * (e[c + 3] + restore * (e[c] - g[c]));
    } else for (int c = 0; c < 3; c++) g[c] += e[c + 3] * part;
}
/* Keep the common path small: each pane samples several rays per pixel. */
static inline __attribute__((always_inline)) void glass_widen(double g[4], const struct glass_wide *wide, double x, double y) {
    if (!wide->at || g[3] < 1) return;
    /* A rounded P3 component can affect several dark sRGB levels even
       a little way inside the gamut. */
    int interior = dmin(g[0], dmin(g[1], g[2])) > .02 && dmax(g[0], dmax(g[1], g[2])) < .98;
    if (interior && (!wide->filtered || dmin(g[0], dmin(g[1], g[2])) > .12)) return;
    glass_restore_gradient(g, wide, x, y, interior);
}

/* The same for what is drawn over such a gradient and lets it through: the grid of a region, or NULL where there is none;
   the mix of premultiplied ink and `rest` of an opaque pixel under it, or 0 if that is not beyond sRGB. */
static struct glass_wide *wide_under(cairo_surface_t *tgt, int x0, int y0, int w, int h) {
    const struct wide_list *l = cairo_surface_get_user_data(tgt, &wide_key);
    if (!l || !l->n || w < 1 || h < 1) return NULL;
    cairo_matrix_t m; cairo_get_matrix(cr, &m);
    struct glass_wide g = glass_wide_grid(tgt, x0, y0, w, h, sqrt(m.xx * m.xx + m.yx * m.yx)), *wide = g.at ? malloc(sizeof *wide) : NULL;
    if (wide) *wide = g; else free(g.at);
    return wide;
}
static uint32_t wide_mix(const struct glass_wide *wide, int x, int y, uint32_t under, const double ink[3], double rest) {
    double g[4], was[3], away = 0;
    if (under >> 24 < 255) return 0;
    glass_unpack(g, under);
    memcpy(was, g, sizeof was);
    glass_widen(g, wide, x, y);
    for (int c = 0; c < 3; c++) { away = dmax(away, fabs(g[c] - was[c])); g[c] = clamp01(ink[c] + rest * g[c]); }
    return away > 0 ? glass_pack(g) | 0xff000000u : 0;
}
static void wide_done(struct glass_wide *wide) { free(wide->at); free(wide); }

/* The highest channel each kind of glass reaches over sRGB white. */
static const double ClearMost = 1.0852, RegularWhite = 1.0333, DarkMost = 1.1247;
static inline double glass_lit(double most, double b, double g, double r) { return .2126 * dmin(most, r) + .7152 * dmin(most, g) + .0722 * dmin(most, b); }
/* Clear glass over plain light. */
static inline double glass_clear_lit(const double g[4]) {
    double l = .2126 * g[2] + .7152 * g[1] + .0722 * g[0], out = .1253 + .956 * l;
    return glass_lit(ClearMost, out + 1.0667 * (g[0] - l), out + 1.0667 * (g[1] - l), out + 1.0667 * (g[2] - l));
}

/* A tint lies on the finished glass, and follows only how light that is (`lit`: its luma, each channel cut off where the glass
   itself is). So a strong colour behind the glass counts no further than the glass can show it, and the pane's own shade counts
   too. The tint moves along a straight line in encoded sRGB, the same one on a small control and on a wide pane. */
static inline __attribute__((always_inline)) void glass_tint(double tone[3], const struct glass_shape *s, double lit) {
    const double *t = s->tint;
    lit = dmin(s->tint_end, lit);
    for (int c = 0; c < 3; c++) tone[c] = dmax(dmin(0, t[c]), dmin(dmax(1, t[c]), t[c] + s->tint_gain[c] * (lit - s->tint_rest)));
}
/* The other end of that line is the tint itself with its HSL lightness and saturation scaled, cut off at black and white. In
   dark mode the tint is itself on the darkest glass and turns a little lighter and paler up to a luma of .75. In light mode,
   and on clear glass in both, it is itself on white and turns darker and fuller towards black. Measured from where the 8-bit
   colours of a phone's panes step, for six system colours: free fits land on these round numbers. */
static void glass_tint_partner(struct glass_shape *s, int dark, int clear) {
    int lighter = dark && !clear;
    double t[3], most = 0, least = 1, black = .15, white = lighter ? .75 : 1;       /* the luma of the glass at either end */
    for (int c = 0; c < 3; c++) { t[c] = clamp01(s->tint[c]); most = dmax(most, t[c]); least = dmin(least, t[c]); }
    double range = most - least, sum = most + least, room = 1 - fabs(sum - 1);
    double light = .5 * sum * (lighter ? 1.1 : .6), full = room > 0 ? range / room * (lighter ? .95 : 1.2) : 0;
    double reach = full * dmax(0, 1 - fabs(2 * light - 1));
    s->tint_rest = lighter ? black : white;
    s->tint_end = lighter ? white : 2;      /* dark glass gets no lighter than that. Light glass can pass white */
    for (int c = 0; c < 3; c++) {
        double other = clamp01(light + (range > 0 ? reach * ((t[c] - least) / range - .5) : 0));      /* the hue is kept */
        s->tint_gain[c] = (lighter ? other - t[c] : t[c] - other) / (white - black);
    }
}

/* The line beside a pane deepens the colours it is on: each channel is multiplied by itself, so black stays black, bright
   channels lose about a third and the hue gets stronger. Where nothing is drawn yet it is a grey line. In dark mode it is
   darker still over a bright backdrop, from lower brightness on and by more beside large glass (`big`, 0 to 1), but not beside clear glass (`dark` 0). */
static inline __attribute__((always_inline)) void glass_burn(double bg[4], const double seen[4], double amount, double dark, double big) {
    double a = seen[3], keep = 1;
    if (a > 0 && dark > 0) {
        double over = (.0722 * seen[0] + .7152 * seen[1] + .2126 * seen[2]) / a - .6 + .18 * big;
        if (over > 0) keep = 1 - dark * (.6 + .4 * big) * (1 - fading(2.4 * over));
    }
    for (int c = 0; c < 3; c++) bg[c] += amount * ((a > 0 ? seen[c] * keep * dmin(1, .095 + .605 * seen[c] / a) : 0) - bg[c]);
    bg[3] += (1 - bg[3]) * .4 * amount;
}
/* The corners of glass begin half a radius before a circle's would and are drawn in from it by up to a sixtieth of the radius,
   as measured around a phone's panes of 20 and 22 points and at the ends of its capsules. In radii, by the place on the
   straight side (below 0, in radii) or, on the arc, by the tangent of the angle from where it begins. */
enum { GlassEases = 29 };
static const float glass_ease_corner[GlassEases] = { 0, 0, .0001f, .0005f, .0013f, .0024f, .0035f, .0045f, .0056f, .0070f, .0088f, .0110f, .0134f, .0156f, .0168f, .0168f, .0155f,
                                .0135f, .0113f, .0087f, .0062f, .0042f, .0027f, .0015f, .0008f, .0003f, .0001f, 0, 0 };
/* A capsule's end has no straight side to begin on. Beyond the diagonal it still takes on a thousandth of the radius. */
static const float glass_ease_end[GlassEases] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, .00025f, .00065f, .00090f, .00097f, .00091f, .00075f, .00057f, .00040f, .00025f, .00013f, .00006f, 0 };
static double glass_ease(const float *in, double t) {
    t = (t + .6) * 20;
    if (!(t > 1 && t < 27)) return 0;
    int i = (int)t; const float *p = in + i; t -= i;
    return p[0] + .5 * t * (p[1] - p[-1] + t * (2 * p[-1] - 5 * p[0] + 4 * p[1] - p[2] + t * (3 * (p[0] - p[1]) + p[2] - p[-1])));
}
/* The distance from a shape's edge; dx, dy: from its corner circle's centre, outwards. */
static inline __attribute__((always_inline)) double glass_distance(const struct glass_shape *s, double dx, double dy) {
    double larger = dmax(dx, dy), smaller = dmin(dx, dy), ease = s->along[dx > dy], other = s->along[dx <= dy];
    double v = smaller <= 0 ? larger : sqrt(dx * dx + dy * dy);
    if (dmax(ease, other) > 0 && smaller > -.55 * s->radius && smaller < .75 * larger) {
        double t = smaller <= 0 ? smaller / s->radius : smaller / larger;
        if (ease > 0) v += ease * glass_ease(glass_ease_corner, t);
        if (other > ease) v += (other - ease) * glass_ease(glass_ease_end, t);
    }
    return v - s->radius;
}
/* How much closer to the pane the line outside is at (x, y) from its middle, in points: a little at a corner that begins on a
   straight side, whatever its radius, and not at all around a circle. */
static double glass_stroke_inset(const struct glass_shape *s, double x, double y) {
    double dx = fabs(x) - s->hx, dy = fabs(y) - s->hy, larger = dmax(dx, dy), smaller = dmin(dx, dy), ease = s->along[dx > dy];
    if (!(ease > 0 && larger > 0)) return 0;
    double t = smaller <= 0 ? smaller / s->radius : smaller / larger;
    return .022 * ease / s->radius * clamp01((t + .45) * 5) * clamp01((.7 - t) * 5);
}

/* The panes behind a glass control. `all`: how much of a nested look it has, 0 to 1. Each pane supplies its share of that. */
enum { GlassNests = 4 };
struct glass_nest { double all; int n; struct { int on; double share; } at[GlassNests]; };
/* A second pane shades the original highlights of its backing glass.
   A channel above white can stay white under a faint shadow. The
   drawing thread supplies a stable history for all the row workers. */
struct glass_shadow_base {
    const struct pane_history *history;
    const struct glass_nest *nest;
    const struct glass_past *past[GlassNests];
    double x0, y0;
};
static int glass_shadow_under(double g[4], uint32_t v, const struct glass_shadow_base *b, int i, int j) {
    if (v >> 24 != 255 || ((v & 255) != 255 && (v >> 8 & 255) != 255 && (v >> 16 & 255) != 255)) return 0;
    double x = b->x0 + i, y = b->y0 + j, off[3] = { 0 };
    const struct pane_history *h = b->history;
    for (int m = 0; m < b->nest->n; m++) {
        double part[3];
        int on = b->nest->at[m].on, over = 0;
        const struct glass_pane *p = &h->pane[on - 1];
        if (x < p->box[0] || x >= p->box[2] || y < p->box[1] || y >= p->box[3] || !b->past[m] || !glass_past_at(b->past[m], x, y, part)) continue;
        for (int k = h->n - 1; k >= on && !over; k--) {    /* a later lens hides the backing pane */
            const double *q = h->pane[k].box;
            over = x >= q[0] && x < q[2] && y >= q[1] && y < q[3];
        }
        for (int k = 0; k < h->covers && !over; k++) over = h->cover[k].batch >= p->batch && hidden_at(h->cover[k].px, x, y);
        if (!over) for (int c = 0; c < 3; c++) off[c] += b->nest->at[m].share * part[c];
    }
    int bright = 0;
    glass_unpack(g, v);
    for (int c = 0; c < 3; c++) if (g[c] == 1 && off[c] > 0) {
        g[c] += off[c];
        bright = 1;
    }
    return bright;
}
/* The outer edge of the line beside a pane, `beyond` projected pixels inside it. A pixel the edge halves keeps a little
   more than half of its coverage and takes less than its share of the ink, at every angle and over every colour. */
static inline double glass_stroke(double beyond) {
    double part = clamp01(.582 + beyond);
    return part * (1 - .3256 * (1 - part));
}
/* How strong the line is at (x, y) from the pane's middle, where the edge faces up or down by `ny`. It is strongest beside an
   upright edge and ends 15 degrees from a level one. On light glass a faint line goes on around it. Beside a large pane it
   turns with the radial direction in the pane's unit ellipse, as the inner lens does (glass_inward). `slope`: how fast the
   distance grows, below 1 where shapes join. */
static double glass_stroke_strength(const struct glass_shape *s, double x, double y, double ny, int single, double slope, int faint) {
    ny = fabs(ny);
    if (single && s->turn > 0 && ny > 0) {
        double nx = sqrt(dmax(0, 1 - ny * ny));
        nx += s->turn * fabs(x) / (s->hx + s->radius); ny += s->turn * fabs(y) / (s->hy + s->radius);
        ny /= sqrt(nx * nx + ny * ny);
    }
    double past = dmax(0, .966 - ny), side = slope * slope * (1 - ny * ny) * dmin(1, 1.17 * past / (past + .018));
    return faint ? side + (1 - side) * (.13 + .122 * clamp01((.9965 - ny) * 38)) : side;
}
static inline __attribute__((always_inline)) void glass_shadow_px(uint32_t *px, double behind, double distance,
    double contact, double sc, double ny, double from_x, double from_y, int single, double slope, double lift, int dark, int clear, const struct glass_shape *s, const double seen[4],
    const struct glass_shadow_base *base, int x, int y, double covered) {
    double shade = s->shade * shadow_at(behind * s->inv_soft), bg[4];
    int bright = base->nest && shade > .0001 && glass_shadow_under(bg, *px, base, x, y);
    if (distance < contact) {
        /* A tint colours the stroke. Its half-point outer edge spans one projected pixel,
           the sum of the absolute components of the normal. Where shapes join it is wider and weaker. */
        double upright = dmax(0, 1 - ny * ny);
        double ramp = (fabs(ny) + sqrt(upright)) * slope;
        double beyond = (.5 * sc - distance - (distance < .5 * sc + .83 ? sc * glass_stroke_inset(s, from_x, from_y) : 0)) / ramp;
        double line = glass_stroke(beyond);
        double strength = line > 0 ? glass_stroke_strength(s, from_x, from_y, ny, single, slope, !dark && !clear) : 0;
        /* The stroke recedes under a partially covered edge. */
        strength *= 1 - covered * (clear ? .38 : .5);
        double burn = (dark ? 1 : 1 - s->tinted) * line * strength * lift;
        if (s->tinted > 0 && !dark && line > 0) {
            double a = s->tinted, wide = clamp01(.5 + (.532 * sc - distance) / ramp) * a * lift, under, deeper;
            if (!bright) glass_unpack(bg, *px);
            under = .2126 * seen[2] + .7152 * seen[1] + .0722 * seen[0]; deeper = dmax(0, (clear ? .39 : .42) - under * (.38 * (1 - upright) + .27 * upright * under));
            glass_over(bg, 0, 0, 0, shade * lift);
            double ink[4] = { seen[0], seen[1], seen[2], seen[3] };
            glass_over(ink, 0, 0, 0, shade * lift);
            /* On broad glass the coloured stroke covers its share of the
               dark line below. Undo that second attenuation and let the
               tint deepen only the remaining fraction of the line. */
            double amount = burn + .23 * wide;
            if (!clear && wide < 1) {
                double line_ink = burn / (1 - wide);
                amount += s->sides * (line_ink + (1 - line_ink) * .23 * wide - amount);
            }
            glass_burn(bg, ink, amount, 0, s->big);
            deeper *= 2.5;      /* the tint's own line, past the glass's darkest */
            glass_over(bg, dmax(0, s->tint[0] - deeper * s->tint_gain[0]), dmax(0, s->tint[1] - deeper * s->tint_gain[1]), dmax(0, s->tint[2] - deeper * s->tint_gain[2]), wide);
            *px = glass_pack_edge(bg);
            return;
        }
        if (burn > .0001) {
            double ink[4] = { seen[0], seen[1], seen[2], seen[3] };
            if (!bright) glass_unpack(bg, *px);
            glass_over(bg, 0, 0, 0, shade * lift); glass_over(ink, 0, 0, 0, shade * lift);
            glass_burn(bg, ink, burn, dark && !clear, s->big);
            *px = glass_pack_edge(bg);
            return;
        }
    }
    shade *= lift;
    if (shade > .0001) {
        if (bright) {
            glass_over(bg, 0, 0, 0, shade);
            *px = glass_pack(bg);
            return;
        }
        uint32_t v = *px;
        double keep = 1 - shade;
        glass_four a = GLASS_WIDE(v) * keep + (glass_four){ .5, .5, .5, 255 * shade + .5 };
        glass_bytes b = __builtin_convertvector(__builtin_convertvector(a, glass_ints), glass_bytes);
        uint32_t o; memcpy(&o, &b, sizeof o);
        *px = o;
    }
}

/* What the glass sees at a pixel of its backdrop, premultiplied: the line outside it is laid over that, not over the page itself. */
static inline void glass_seen_at(double g[4], const uint32_t *blur, int bw, int bh, double sampling, const struct glass_wide *wide, int x, int y, uint32_t page) {
    if (!blur) { glass_unpack(g, page); return; }
    glass_sample(g, blur, bw, bh, (x + .5) * sampling - .5, (y + .5) * sampling - .5);
    glass_widen(g, wide, x, y);
}

#undef GLASS_WIDE

/* Regular glass is a little darker in a soft ring along its outline, or rather along that outline 8 points further down: most of
   all 10 points below its upper edge, 2 points inside its sides, and not at its lower edge. `inside`: that outline's, in points. */
static inline double glass_shade(const struct glass_shape *s, double inside) {
    double v = (inside - 2) * (1 / 6.5);
    return v * v < 8 ? 1 - s->dim * fading(v * v) : 1;
}

/* Colours that glass makes brighter than sRGB can show are cut off where the phone's Display P3 screen ends instead. In sRGB
   that also raises the channels that are not cut off: pure green behind clear glass comes out paler, not just lighter. */
static pthread_once_t p3_once = PTHREAD_ONCE_INIT;
static float p3_linear[513], p3_coded[513];
static float p3_light[256], p3_step[257];      /* the light of each 8-bit code, and the encoded value from which a phone shows it */
static void p3_tables(void) {
    for (int i = 0; i <= 512; i++) {
        double v = i / 256., q = i / 512. * 1.25, l = q * q;
        p3_linear[i] = (float)(v <= .04045 ? v / 12.92 : pow((v + .055) / 1.055, 2.4));
        p3_coded[i] = (float)(l <= .0031308 ? l * 12.92 : 1.055 * pow(l, 1 / 2.4) - .055);
    }
    /* A colour is kept in half precision, then in 16 bits, and the screen shows the upper 8 of those. So a dark code comes up to
       half a step later than in plain rounding, and a bright one up to half a step sooner. */
    p3_step[0] = -2; p3_step[256] = 2;
    for (int i = 0; i < 256; i++) {
        double v = i / 255.;
        p3_light[i] = (float)(v <= .04045 ? v / 12.92 : pow((v + .055) / 1.055, 2.4));
        if (!i) continue;
        int e; frexp(v = (256 * i - .501) / 65535, &e);
        double unit = ldexp(1, e - 11);      /* between neighbouring half-precision values, just below this one */
        p3_step[i] = (float)((ceil(v / unit) - .5) * unit);
    }
}
static inline double p3_at(const float *t, double x) {
    x = dmin(511.99, x); int i = (int)x;
    return t[i] + (t[i + 1] - t[i]) * (x - i);
}
static inline double p3_decode(double v) { return copysign(p3_at(p3_linear, fabs(v) * 256), v); }
static inline double p3_encode(double l) { return l <= 0 ? 0 : p3_at(p3_coded, sqrt(l) * (512 / 1.25)); }

/* Black vibrancy takes light away in the display colour space, before
   the display clamps its channels. On a bright pane even full coverage
   can leave a little colour in a highlight. */
static uint32_t glass_black_ink(uint32_t pixel, const double beyond[3], double alpha) {
    double rgb[3], p3[3];
    pthread_once(&p3_once, p3_tables);
    for (int i = 0; i < 3; i++)
        rgb[2 - i] = p3_decode((pixel >> (8 * i) & 255) / 255. + (beyond ? beyond[i] : 0));
    glass_linear_p3(p3, rgb[0], rgb[1], rgb[2]);
    for (int i = 0; i < 3; i++) p3[i] = p3_decode(clamp01(p3_encode(p3[i]) - alpha));
    glass_linear_srgb(rgb, p3[0], p3[1], p3[2]);
    uint32_t result = 0xff000000u;
    for (int i = 0; i < 3; i++) result |= (uint32_t)lround(255 * clamp01(p3_encode(rgb[2 - i]))) << (8 * i);
    return result;
}

static __attribute__((noinline)) void p3_clip_chroma(double *r, double *g, double *b, double limit) {
    double x = p3_decode(dmin(limit, *r)), y = p3_decode(dmin(limit, *g)), z = p3_decode(dmin(limit, *b));
    double p[3], rgb[3];
    glass_linear_p3(p, x, y, z);
    if (dmin(p[0], dmin(p[1], p[2])) >= 0 && dmax(p[0], dmax(p[1], p[2])) <= 1) return;      /* the screen shows it */
    glass_linear_srgb(rgb, clamp01(p[0]), clamp01(p[1]), clamp01(p[2]));
    *r = p3_encode(rgb[0]); *g = p3_encode(rgb[1]); *b = p3_encode(rgb[2]);
}
static inline __attribute__((always_inline)) void p3_clip(double *r, double *g, double *b) {
    if (*r == *g && *g == *b) { *r = *g = *b = clamp01(*r); return; }        /* a grey is cut off at white and black in both */
    p3_clip_chroma(r, g, b, 1.13);
}

/* Show a colour as the 8-bit Display P3 screen does. Leave extended colours as they are.
   One step of a strong P3 channel can be several levels of a weak sRGB one, so the step is spread over a quarter of itself.
   Inside it is a mix of the colours on either side as they are shown, that is after what is below black is cut off. Channels
   that step together do so in the mix too, which keeps a grey grey. */
static void glass_tint_surface(double tone[3], double amount) {
    for (int c = 0; c < 3; c++) if (!(tone[c] >= 0 && tone[c] <= 1)) return;
    double p[3], part[3], shown[3] = { 0 };
    int code[3];
    glass_linear_p3(p, p3_decode(tone[0]), p3_decode(tone[1]), p3_decode(tone[2]));
    for (int c = 0; c < 3; c++) {
        double v = clamp01(p3_encode(p[c]));
        code[c] = (int)(v * (65535. / 256) + .5);      /* the nearest step */
        part[c] = clamp01((v - p3_step[code[c]]) * (4 * 255) + .5);
    }
    for (double from = 0, to; from < 1; from = to) {
        double rgb[3];
        to = 1;
        for (int c = 0; c < 3; c++) if (part[c] > from) to = dmin(to, part[c]);
        for (int c = 0; c < 3; c++) p[c] = p3_light[part[c] > from ? code[c] : code[c] - 1];
        glass_linear_srgb(rgb, p[0], p[1], p[2]);
        for (int c = 0; c < 3; c++) shown[c] += (to - from) * dmin(1, p3_encode(rgb[c]));
    }
    for (int c = 0; c < 3; c++) tone[c] += amount * (shown[c] - tone[c]);
}

/* The display rounds the finished colour of tinted glass, with the light on
   its edge already in it. The backlight there moves so slowly that the
   rounding can be followed. The light on the edge of a small control is not known
   to a step, so there the rounding fades in over that edge (`depth_pt` from it).
   What is beyond sRGB stays there. */
static void glass_tint_finish(double g[4], const struct glass_shape *s, double depth_pt) {
    if (!s->tint || g[3] <= 0) return;
    double tone[3], seen[3];
    for (int c = 0; c < 3; c++) tone[c] = seen[c] = clamp01(g[2 - c] / g[3]);
    glass_tint_surface(tone, s->tinted * (s->large + (1 - s->large) * clamp01(depth_pt * (1. / 9))));
    for (int c = 0; c < 3; c++) g[2 - c] += (tone[c] - seen[c]) * g[3];
}

/* The light on the edge of clear glass is made of what is behind it too: a brighter and more colourful version of that, cut off
   at the same brightness, shines through by `glow`, and `shine` of another is added to it. So a colour that is as bright as
   it gets has no glow. Both are exact to a level over the greys and the six pure colours of a phone's panes. */
static void glass_shine(double *c0, double *c1, double *c2, double v0, double v1, double v2, double l, double glow, double shine, double covered) {
    double lit = .3864 + (1.3328 - 1.5372) * l, more = .9552 + (1.2613 - 1.672) * l, *c[3] = { c0, c1, c2 }, v[3] = { v0, v1, v2 };
    /* Both reflections use the unlit channel. The narrow reflection
       fades as it runs out of room, more steeply than the soft glow.
       Only the covered part of the body uses that room. Together the
       reflections can exceed the white of the glass itself. */
    for (int i = 0; i < 3; i++) {
        double light = dmin(more + 1.672 * v[i], 3.6 * (ClearMost - covered * *c[i]));
        *c[i] += glow * (dmin(ClearMost, lit + 1.5372 * v[i]) - *c[i]) + shine * light;
    }
}
/* How much of each there is `depth` points inside an edge that faces up or down by `facing` (1: level, 0: upright): the glow
   fades within a few points and to the sides, the other is a line of one point that reaches further around the corners. */
static inline double glass_glow(double depth, double facing) { return .5737 * fading(depth * (1 / 1.9) + 7.2 * (1 - facing)); }
static inline double glass_line_end(double depth, double sc) { return clamp01(4 * (1 - depth) * sc); }
/* A broad reflection wraps around the ends of a control. A second,
   much narrower one lights the horizontal edge. */
static inline double glass_specular(double facing) {
    return .3755 * fading(29.8 * (1 - facing)) + .6245 * facing * facing * (3 - 2 * facing);
}
static inline double glass_line(double depth, double facing, double sc) {
    double u = dmax(0, 1 - depth * (1 / 1.88));
    /* The inner edge of the fine line has a much shorter transition
       than the glow. It is gone a point inside, including at fractional
       pixel positions. */
    double edge = clamp01((1.15 - depth) * sc) * glass_line_end(depth, sc);
    return .381 * u * u * edge * glass_specular(facing);
}

static inline double glass_luma(const double g[3]) { return .2126 * g[2] + .7152 * g[1] + .0722 * g[0]; }
/* Glass bends the backdrop's luma along a curve and scales its colour
   differences. The curves are fitted to a phone's glass over flat and
   photographic backdrops: large panes and small lenses differ, and dark glass
   loses chroma as the backdrop gets brighter. On large panes they are within half
   a level of a phone's over black, white and the six pure colours. */
static const double GlassTone[2][3][6] = {        /* small, medium and large panes, by powers of the luma */
    { { .5255, .4755, .0275 }, { .5255, .5232, -.0171 }, { .5333, .5307, .0695, -.1134 } },
    { { .1255, .997, -.411 }, { .1255, .9728, -.5121, -.0176 }, { .1255, .7713, .3422, -1.7704, 1.4836, -.4777 } } };
static const double GlassVivid[2][2][4] = { { { .958 }, { .987, -.0473, .1583 } }, { { 1.302, -.4215 }, { 1.2515, -.4225, -.2836 } } };
/* On a striped backdrop the diffuse filter has four-pixel cells at 128 pt
   and six at 150 pt (3x). The light tone curve follows the same transition.
   Dark glass reaches its full contrast earlier. */
static double glass_diffusion(double size) { return clamp01((size - 100) / 50); }
static void glass_tones(struct glass_shape *s, double size, int dark) {
    /* The first row is a 66-point lens. A dark one is already on its way to
       the darker, broader material by then: the same line goes on down to
       64 points, and smaller controls stay as they are there. */
    double over = dark ? dmax(size, 64) - 66 : dmax(0, size - 66);
    double mid = dmin(1, over / 23), most = dark ? clamp01((size - 89) / 18) : glass_diffusion(size);
    double all = dmin(1, over / 38);
    /* Colour strength rises in the same two stages as the outer lens. */
    if (!dark) { most *= most * (3 - 2 * most); all = .43 * mid + .57 * most; }
    for (int i = 0; i < 6; i++) {
        const double *small = GlassTone[dark][0], *between = GlassTone[dark][1], *large = GlassTone[dark][2];
        s->tone[i] = small[i] + (between[i] - small[i]) * mid + (large[i] - between[i]) * most;
    }
    for (int i = 0; i < 4; i++) s->vivid[i] = GlassVivid[dark][0][i] + (GlassVivid[dark][1][i] - GlassVivid[dark][0][i]) * all;
}
static inline void glass_press(double g[4], int dark, float *past) {
    double white = dark ? .18 : .35;
    if (past) for (int c = 0; c < 3; c++) {
        /* Pressing lays white over the whole colour. A negative channel
           carried in g uses up some of the white before becoming visible.
           Do not subtract that same part again from later ink. */
        double left = past[c] * (1 - white);
        if (left < 0 && g[c] < 0) left = dmin(0, left + dmin(white, -(float)g[c] * (1 - white)));
        past[c] = (float)left;
    }
    glass_over(g, 1, 1, 1, white);
}
/* Optionally keep the material before tinting for the narrow reflection.
   Saving it here also works when the tint is nearly opaque. */
static inline __attribute__((always_inline)) void glass_tone_base(double g[4], int dark, int clear, const struct glass_shape *s,
    int reduce, double shade, double more, double amount, double mix, double min_alpha, double glow, double shine, double edge_coverage, float *past, double base[4]) {
    int whole = edge_coverage > 0;
    double alpha = g[3], v0 = g[0], v1 = g[1], v2 = g[2];
    if (alpha > 0 && alpha < 1) { double inv = 1 / alpha; v0 *= inv; v1 *= inv; v2 *= inv; }
    double l = .2126 * v2 + .7152 * v1 + .0722 * v0, out, chroma, lit = 0;
    if (clear) {
        out = .1253 + .956 * l;
        chroma = 1.0667;
    } else {
        const double *t = s->tone, *c = s->vivid;
        out = (t[0] + l * (t[1] + l * (t[2] + l * (t[3] + l * (t[4] + l * t[5]))))) * shade;
        chroma = c[0] + l * (c[1] + l * (c[2] + l * c[3]));
        if (!dark) { out = l + (out - l) * (1 - .36 * s->panel) * (1 + .45 * more); chroma -= .5 * more; }
        /* The darker ring near the raised edge attenuates colour
           differences as well as luma. On small dark controls the
           colour is much less affected. */
        chroma *= 1 + (shade - 1) * (dark ? s->large : .8);
    }
    double c0 = out + chroma * (v0 - l), c1 = out + chroma * (v1 - l), c2 = out + chroma * (v2 - l), more0 = 0, more1 = 0, more2 = 0;
    if (s->tint) lit = glass_lit(clear ? ClearMost : dark ? DarkMost : RegularWhite, c0, c1, c2);      /* before the light on its edge */
    if (clear) {
        c0 = dmin(ClearMost, c0); c1 = dmin(ClearMost, c1); c2 = dmin(ClearMost, c2);
        if (glow > 0) glass_shine(&c0, &c1, &c2, v0, v1, v2, l, glow, shine, edge_coverage);
        if (!whole) {
            c0 = dmin(ClearMost, c0); c1 = dmin(ClearMost, c1); c2 = dmin(ClearMost, c2);
            if (dmax(c0, dmax(c1, c2)) > 1.002) {
                double blue = c0, green = c1, red = c2;
                p3_clip(&c2, &c1, &c0);
                /* Black ink on light glass subtracts before this clip.
                   On dark clear glass white ink adds to the visible colour. */
                if (!dark) { more0 = blue - c0; more1 = green - c1; more2 = red - c2; }
            }
        }
    } else if (dmax(c0, dmax(c1, c2)) > 1.002) {
        double most = dark ? DarkMost : RegularWhite;                                  /* regular glass's own limits */
        c0 = dmin(most, c0); c1 = dmin(most, c1); c2 = dmin(most, c2);
        more0 = c0; more1 = c1; more2 = c2;
        if (!whole) p3_clip(&c2, &c1, &c0);
        more0 -= c0; more1 -= c1; more2 -= c2;
    }
    if (past) {                                               /* the part beyond sRGB, for what is drawn on the glass */
        /* A tint leaves the uncovered fraction of the backdrop for later ink. */
        double kept = dmin(1, amount) * (1 - s->tinted);
        past[0] = (float)((more0 + c0 - clamp01(c0)) * kept); past[1] = (float)((more1 + c1 - clamp01(c1)) * kept); past[2] = (float)((more2 + c2 - clamp01(c2)) * kept);
    }
    /* What is below 0 stays there: the light on the edge is added to it, and only the result is cut off. */
    double limit = whole ? 2 : 1;
    v0 += (dmin(limit, c0) - v0) * amount;
    v1 += (dmin(limit, c1) - v1) * amount;
    v2 += (dmin(limit, c2) - v2) * amount;
    alpha = dmax(alpha, min_alpha);
    if (mix != 0 || reduce) {
        double b0 = dark ? .17 : 1, b1 = dark ? .16 : 1;
        v0 += (b0 - v0) * mix; v1 += (b1 - v1) * mix; v2 += (b1 - v2) * mix;
        if (reduce) { v0 += ((dark ? b0 : .96) - v0) * .88; v1 += ((dark ? b1 : .96) - v1) * .88; v2 += ((dark ? b1 : .96) - v2) * .88; }
    }
    g[0] = v0 * alpha; g[1] = v1 * alpha; g[2] = v2 * alpha; g[3] = alpha;
    if (base) {
        memcpy(base, g, 4 * sizeof *g);
        if (s->pressed) glass_press(base, dark, NULL);
    }
    if (s->tint) {
        double tone[3];
        glass_tint(tone, s, lit);
        glass_over(g, tone[0], tone[1], tone[2], s->tinted);
        /* A tint can reveal what the display clipped, up to the room the tint
           opens in the channel. Only the remainder is for later ink. A whole
           edge already has the full colour in g. */
        if (s->tinted < 1 && (!whole || past)) {
            double uncovered = alpha * (1 - s->tinted);
            const double raw[] = { c0, c1, c2 }, clipped[] = { more0, more1, more2 }, body[] = { v0, v1, v2 };
            for (int c = 0; c < 3; c++) {
                double beyond = clipped[c] + raw[c] - clamp01(raw[c]);
                if (beyond == 0 || (clear && raw[c] <= 1)) continue;
                double left = beyond * amount * uncovered;
                double room = s->tinted * (clamp01(body[c]) - tone[2 - c]);
                double shown = left > 0 ? dmin(left, dmax(0, room)) : dmax(left, dmin(0, room));
                if (!whole) {
                    /* Some or all of a negative channel is already in g,
                       depending on the accessibility wash. Keep any part
                       still below zero for the bevel. */
                    double carried = dmin(0, body[c]) * uncovered;
                    g[c] += shown < 0 ? dmin(0, shown - carried) : shown;
                }
                if (past) past[c] = (float)(left - shown);
            }
        }
    }
    if (s->pressed) glass_press(g, dark, past);
}
static inline __attribute__((always_inline)) void glass_tone(double g[4], int dark, int clear, const struct glass_shape *s,
    int reduce, double shade, double more, double amount, double mix, double min_alpha, double glow, double shine, double edge_coverage, float *past) {
    glass_tone_base(g, dark, clear, s, reduce, shade, more, amount, mix, min_alpha, glow, shine, edge_coverage, past, NULL);
}

/* What surrounds the glass, for the light on its edge: averages over cells of
   8 points, aligned to the screen so that neither the clip nor a group can change them. */
struct glass_around { float (*at)[3]; double cell, ox, oy; int x0, y0, w, h; };
static struct glass_around glass_around_grid(const uint32_t *px, int stride, int sw, int sh, double ox, double oy, double x0, double y0, double x1, double y1, double sc) {
    struct glass_around a = { NULL, dmax(1, 8 * sc), ox, oy, 0, 0, 0, 0 };
    a.x0 = (int)floor((dmax(0, x0) - ox) / a.cell); a.y0 = (int)floor((dmax(0, y0) - oy) / a.cell);
    a.w = (int)ceil((dmin(sw, x1) - ox) / a.cell) - a.x0; a.h = (int)ceil((dmin(sh, y1) - oy) / a.cell) - a.y0;
    if (a.w < 1 || a.h < 1 || !(a.at = malloc(sizeof *a.at * (size_t)a.w * a.h))) return a;
    for (int j = 0; j < a.h; j++)
        for (int i = 0; i < a.w; i++) {
            /* At integral scale the taps lie between four pixels. A
               nearest tap consistently chooses the lower right one
               and reflects a narrow stripe differently at either end. */
            double sum[3] = { 0 };
            for (int k = 0; k < 16; k++) {
                double x = (a.x0 + i + ((k & 3) + .5) * .25) * a.cell + ox - .5;
                double y = (a.y0 + j + ((k >> 2) + .5) * .25) * a.cell + oy - .5;
                double sample[4];
                glass_sample_stride(sample, px, sw, sh, stride, x, y);
                for (int c = 0; c < 3; c++) sum[c] += sample[c];
            }
            for (int c = 0; c < 3; c++) a.at[(size_t)j * a.w + i][c] = (float)(sum[c] / 16);
        }
    return a;
}
static void glass_around_at(double g[3], const struct glass_around *a, double x, double y) {
    x = dmax(0, dmin(a->w - 1, (x - a->ox) / a->cell - a->x0 - .5)); y = dmax(0, dmin(a->h - 1, (y - a->oy) / a->cell - a->y0 - .5));
    int i = (int)x, j = (int)y, r = i + 1 < a->w, d = j + 1 < a->h ? a->w : 0;
    const float (*p)[3] = (const float (*)[3])a->at + (size_t)j * a->w + i;
    x -= i; y -= j;
    for (int c = 0; c < 3; c++) g[c] = (p[0][c] * (1 - x) + p[r][c] * x) * (1 - y) + (p[d][c] * (1 - x) + p[d + r][c] * x) * y;
}

static void glass_cut(double g[4], int clear, int dark, double depth, double vertical, double tint) {
    if (dmax(g[0], dmax(g[1], g[2])) <= 1.002 * g[3]) return;
    double inv = 1 / g[3], c0 = g[0] * inv, c1 = g[1] * inv, c2 = g[2] * inv;
    /* Only the narrow specular highlight adds headroom to the
       untinted light body. Too much green for the screen to display
       would otherwise bleed into red, especially on a cyan edge. */
    double glint = clamp01(1 - depth) * vertical * vertical;
    /* Resolve clear highlights in Display P3 before limiting them to
       white. Clipping an intense green in sRGB also loses visible red. */
    double limit = clear ? ClearMost + (2 - ClearMost) * (1 - tint) : dark ? 1.1247 :
        RegularWhite + (1.13 - RegularWhite) * (tint + (1 - tint) * glint * glint * glint);
    c0 = dmin(limit, c0); c1 = dmin(limit, c1); c2 = dmin(limit, c2);
    if (clear) p3_clip_chroma(&c2, &c1, &c0, limit);
    else p3_clip(&c2, &c1, &c0);
    g[0] = c0 * g[3]; g[1] = c1 * g[3]; g[2] = c2 * g[3];
}
/* The highlight adds to sRGB values beyond 0 and 1, so that a pure colour's missing channels stay as low as they are. */
static void glass_rim(double g[4], const double from[3], double part, double side, double line,
                      int dark, double broad, double sides, double rim) {
    double inv = 1 / g[3], under = (.0722 * g[0] + .7152 * g[1] + .2126 * g[2]) * inv, around = .0722 * from[0] + .7152 * from[1] + .2126 * from[2];
    /* A wide pane reflects less light as its surroundings or the
       glass itself become bright. On dark glass this loss grows with
       the incoming light. The upright band (sides) and this diffuse
       reflection develop together. More of the material's own colour
       shows towards the inside of the rim. */
    double depth = .5 - rim;
    double lift = dark ? .22 - .48 * under + around * (.8 * (1 - under) - .175 * around) - .02 * depth
                       : .14 * (.77 - under) + .02 * (.5 - around);
    /* A broad pane reflects more diffuse light, reducing colour
       contrast. Keep the neutral side reflection independent of hue. */
    for (int c = 0; c < 3; c++) {
        double own = g[c] * inv, shine;
        if (dark) {
            /* On compact glass a saturated channel has room for the
               thin white line alone. A broad lens scatters more light
               across the whole rim. */
            double reflection = .262 + .834 * from[c] - .429 * around - .293 * own - .342 * under;
            if (sides > 0) {
                /* The source's colour fades with its brilliance. Across
                   the rim the reflected colour yields to the material. */
                double source = 1 - .125 * under - around / 3 - .1 * depth;
                double body = .2 * under - .25 - .05 * around + .6 * depth;
                double diffuse = lift + source * (from[c] - around) + body * (own - under);
                reflection += sides * (diffuse - reflection);
            }
            reflection = dmax(0, reflection);
            double room = dmax(0, 1.1247 - own);
            reflection -= (1 - broad) * dmax(0, reflection - room);
            shine = part * reflection + line;
        }
        else {
            double reflection = .493 + .889 * from[c] - .589 * around - .275 * own - .224 * under;
            reflection += broad * (.09 * (around - from[c]) + .03 * (under - own) + .04 * (around - under) - .02 * under);
            double diffuse = lift + .05 * (around - from[c] + own - under)
                             + depth * (.08 - .17 * dmax(0, reflection) + .2 * (own - under));
            shine = part * dmax(0, reflection + sides * diffuse);
        }
        if (dark) shine += side * (.035 + .286 * from[c] - .09 * around - .355 * own + .08 * under);
        else shine += side * (.4 + .513 * from[c] - .278 * around - .434 * own - .192 * under +
                              broad * (.05 * (around - from[c]) + .08 * (under - own)));
        g[c] += shine * g[3];
    }
}

/* The edge catches light where it faces up or down and none on upright sides:
   a thin highlight over a soft glow, white and far stronger on clear glass.
   On regular glass the light comes from what lies outside the edge, nearly a
   quarter of the glass's shorter side away, and takes its colour (`around`). It wraps
   around the corners and is strongest where the edge is level, on large glass
   also towards the middle (`aside`: 0 there, 1 at the sides). The less
   there is under and around the edge, the more of it shows; it adds up in
   Display P3. The sides of large regular panes turn paler in
   light mode and darker in dark mode, a little of it well into the glass. A
   tint colours its own highlight. Depth is in points. */
static inline __attribute__((always_inline)) void glass_bevel_base(double g[4], double depth, double vertical, int clear, int dark,
                              const struct glass_shape *s, const struct glass_style *style, const double around[3], double behind, double aside, double covered, double sc, int held, int whole, const double base[4]) {
    /* Fade the control bevel into the flatter profile of large panes. */
    double edge = style->contrast ? .32 : style->extra_edge ? (dark ? .22 : .10) * (1 - s->large) : 0;
    double dim = edge && !s->pressed ? edge * clamp01(1 - (depth - 1.1) / 3) : 0;
    if (dim) glass_over(g, 0, 0, 0, dim);
    double facing = vertical * vertical, tint = s->tinted, plain = 1 - tint;
    double scatter[3] = { 0 };
    double rim = clamp01(1 - depth / (clear ? 1.18 : dark ? 1. : 1.085)), glow = clamp01(1 - depth / (clear ? 8 : 9)), light, own = 0;
    if (!clear && !dark) rim *= 1 - s->large * (1 - glass_line_end(depth, sc));
    double most = covered < 1 || whole ? 4 : g[3];       /* the edge's own pixels are mixed before the light is cut off at white */
    if (clear) {
        double luma = .2126 * g[2] + .7152 * g[1] + .0722 * g[0];
        if (!held) plain = 0;                          /* (glass_shine has been there) */
        if (covered < 1) rim *= .55;
        light = plain * ((.105 + .05 * luma) * glow * glow * (.6 + .4 * glow) + .33 * rim) * facing;
        own = plain * .47 * rim * facing;              /* the thin highlight takes up some of the colour below */
    }
    else {
        double turned = vertical < 1 && s->sides > 0 && ((dark && s->wall > 0) || rim > 0) ? plain * (vertical == 0 ? 1 : pow(1 - vertical, dark ? .255 : .92)) * s->sides : 0;
        double halo = vertical < 1 ? fading(8.4 * (1 - vertical)) : 1;
        double up = plain * halo;
        /* A broad pane's glow falls off towards either end of the long
           edge. The rounded cap is already shaded by its normal. */
        double run = s->hx > 0 ? dmin(aside, s->hx / (s->hx + s->radius)) : 0;
        double falloff = 1 - (dark ? .67 : .47) * s->centred * run * run;
        /* Only broad panels have a dark band behind the upright rim.
           Compact controls keep their body colour there. Fade the band
           to zero by the end of the bevel, even on a straight wall. */
        double band = 0;
        if (dark && turned > 0 && s->wall > 0) {
            band = turned * .04 * s->wall * s->wall * clamp01((9 - depth) / 3);
            for (int c = 0; c < 3; c++) g[c] -= g[c] * band;
        }
        light = up * (dark ? .0595 - .027 * s->large : .0574) * glow * glow * glow;
        if (dark) own = up * .0324 * s->large * s->large * glow * glow * glow;
        /* The narrow rim reflects its surroundings. Just inside it the softer glow
           follows the glass's own colour, with the same falloff as on clear glass.
           A channel near white has little room to brighten. Dark glass also scatters
           some neutral light over black. Work in premultiplied channels and let the
           rim's neutral highlight give way to this glow across its width. */
        double neutral = 0;
        if (plain > 0) {
            double open = 1 - rim, part = open * open * open;
            double luma = glass_luma(g);
            double veil = dark ? s->tone[0] * (g[3] - luma) : 0;
            /* On dark neutral material the white edge remains visible. Blend in
               coloured scatter as the channel spread overtakes the neutral veil.
               Both quantities are premultiplied, including on antialiased edges. */
            if (veil > 0) {
                double spread = dmax(g[0], dmax(g[1], g[2])) - dmin(g[0], dmin(g[1], g[2]));
                double u = dmin(spread / veil, 1);
                double chroma = u * u * (3 - 2 * u);
                part *= chroma;
                neutral = (1 - chroma) * (1 - s->large);
            }
            double diffuse = plain * part * glass_glow(dmax(0, depth), vertical) * falloff;
            /* The stronger colour on a dark pane replaces part of the
               neutral reflection. Keep at least three quarters of the
               veil, and never subtract more than the added luma. */
            double boost = (dark ? .055 : .012) * s->large;
            /* The glow is more saturated than the body. Let the weak
               channel recede and leave the brighter one some headroom.
               A large dark pane already has this colour in its veil. */
            double range = dmax(g[0], dmax(g[1], g[2])) - dmin(g[0], dmin(g[1], g[2]));
            double chroma = g[3] > 0 ? clamp01(2 * range / g[3]) : 0;
            chroma *= chroma * (3 - 2 * chroma);
            double vivid = dark ? (1 - s->large) * chroma : s->large + (1 - s->large) * chroma;
            double colour = .18 + boost + (dark ? 0 : (.018 - .03 * s->large) * vivid);
            double white = RegularWhite + (dark ? .045 * s->large : 0) + .025 * vivid;
            if (dark) veil -= dmin(.24 * s->large * veil, boost * luma);
            for (int c = 0; c < 3; c++) {
                double reflected = colour * g[c] + veil + .06 * vivid * (g[c] - luma);
                scatter[c] = diffuse * dmax(0, dmin(white * g[3] - g[c], reflected));
            }
            light *= 1 - part;
            own *= 1 - part;
        }
        /* The white reflection outlasts the coloured rim on a dark
           neutral control. Elsewhere it ends at the same point as the
           fine line on clear glass. */
        double end = glass_line_end(depth, sc);
        double line = dark ? clamp01((1.19 - depth) * sc) * (end + neutral * (1 - end)) : 0;
        if ((rim > 0 || line > 0) && plain > 0 && g[3] > 0) {
            /* The reflection wraps farther around the corner as the
               upright band forms. */
            double slope = dark ? 1.8 - 1.18 * s->sides + .3 * neutral : 2.15 - 1.23 * s->sides;
            /* The extra reflection forms on the inward-facing part
               of a compact edge. A pixel centred on the outline
               still receives the ordinary broad reflection. */
            double inside = dmax(0, 2 * covered - 1);
            double vpow = vertical;
            if (vertical > 0 && vertical < 1) {
                vpow = pow(vertical, slope);
                /* In dark mode a little of the broad glint persists
                   until the upright reflection has formed. In light
                   mode a compact control carries a narrower peak too.
                   Both terms meet at full strength on a level edge. */
                if (dark && s->sides < 1) {
                    double broad = (.15 + .2 * s->centred) * (1 - s->sides) * inside;
                    vpow += broad * (glass_specular(vertical) - vpow);
                } else if (!dark && s->large < 1) {
                    double peak = vertical * halo;
                    vpow += .5 * (1 - s->large) * (glass_specular(vertical) - vpow);
                    vpow += .2 * rim * (1 - s->large) * inside * (peak - vpow);
                }
            }
            /* A wide pane reflects light off the regular material below
               the tint. Its share of the reflection is applied once. */
            double split = base ? s->sides : 0;
            double part = plain * (plain + split * tint) * vpow;
            /* The surroundings matter most on a large pane. The pixel
               itself will be mixed by coverage again after lighting. */
            double scene = glass_luma(around);
            double centre = dark ? .22 - .14 * scene : .115 - .12 * (1 - scene);
            /* On dark neutral controls a pixel centred outside catches
               half the reflection. The rest builds up as the pixel
               moves inside. Apply actual coverage after lighting. */
            double lit = 1;
            if (covered < 1) {
                double root = sqrt(covered);
                lit = dark ? root + neutral * (.5 * (1 + inside * inside) - root)
                           : covered + s->large * (root - covered);
            }
            part *= lit * (1 + s->large * (centre - (dark ? .739 : .38) * dmin(1, aside)));
            double side = turned * covered * rim * (dark ? 1.1 + .4 * rim : 1);
            // On broad panes the white component recedes where the
            // surrounding reflection is strongest, towards the centre.
            double wash = s->large * (1 - dmin(1, aside * aside));
            line *= part * (.0417 + .0416 * s->large * behind * behind) * (1 - .16 * wash);
            /* Set the tint aside for the reflected light alone. Its
               own highlight and the softer glow still use the mixture. */
            double coat[3];
            if (base) {
                /* glass_rim divides by the mixed alpha. Express the
                   material at that alpha too, after the dark wash. */
                double scale = (1 - band) * (1 - dim) * g[3] / (base[3] + (1 - base[3]) * dim);
                for (int i = 0; i < 3; i++) {
                    coat[i] = split * (g[i] - base[i] * scale);
                    g[i] -= coat[i];
                }
            }
            glass_rim(g, around, part * rim, side, line, dark, s->large, s->sides, rim);
            if (base) for (int i = 0; i < 3; i++) g[i] += coat[i];
            if (!whole) glass_cut(g, 0, dark, depth, vertical, tint);
        }
    }
    if (tint > 0) {
        if (clear) {
            /* The tint has its own glow and narrow line. Light the tint before
               mixing with the already lit backdrop. A translucent backdrop
               changes the mixture's alpha, while the tint's own colour is opaque. */
            double coat[4], *body = g;
            if (tint < 1 && !held) {
                double tone[3];
                glass_tint(tone, s, behind);
                coat[0] = tone[2]; coat[1] = tone[1]; coat[2] = tone[0]; coat[3] = 1;
                if (s->pressed) glass_press(coat, dark, NULL);
                if (dim) glass_over(coat, 0, 0, 0, dim);
                body = coat;
            }
            double luma = .2126 * body[2] + .7152 * body[1] + .0722 * body[0];
            double in = dmax(0, depth), inner = tint * glass_glow(in, vertical);
            double line = tint * glass_line(in, vertical, sc) * covered * (dark ? sqrt(covered) : covered);
            double lit = .25 * body[3] - .22 * luma;
            double pale = dmin(.22 * body[3], dmax(0, luma - .30 * body[3]));
            double white = .82 * body[3] + 4 * pale * dmax(0, 1 - in);
            for (int c = 0; c < 3; c++) {
                double soft = dmin(ClearMost * body[3] - body[c], lit + .5372 * body[c]);
                g[c] += inner * soft + line * (white + .95 * body[c]);
            }
        }
        else {                                       /* its own light and what surrounds it, in the tint's colours, the same in both modes */
            double bright = (.0722 * g[0] + .7152 * g[1] + .2126 * g[2]) / g[3];
            /* The glow of clear glass, which ends where the light does. It lifts every channel alike and makes the colour a little
               stronger, so a channel the tint has little of gains less under a bright colour than under a dark one. */
            double soft = dmax(0, glass_glow(dmax(0, depth), vertical) - glass_glow(9, vertical));
            /* The tinted rim highlight follows a quadratic decay over the outer
               point and terminates cleanly at 1 pt, matching clear and dark rims. */
            double u = dmax(0, 1 - dmax(0, depth) / 1.8);
            double line = u * u * glass_line_end(depth, sc) * covered;
            if (line > 0) {
                double turn = vertical == 1 || vertical == 0 ? vertical : pow(vertical, 2 - 1.5 * s->large);
                line *= turn;
                line *= 1 - .9 * bright;
                line *= 1 - .52 * s->large * dmin(1, aside);
            }
            double wall = dark ? 0 : .219 * s->wall * (1 - facing) * clamp01(1 - depth / 1.1) * glass_line_end(depth, sc) * covered * covered;
            for (int c = 0; c < 3; c++) {
                double t = s->tint[2 - c], own_c = g[c] / g[3], room = clamp01((1.02 - own_c) / .17);
                g[c] += tint * (room * (soft * (.141 + .32 * (own_c - bright)) + wall * own_c)
                                + line * (.113 + .57 * t + .13 * t * around[c])) * g[3];
            }
        }
    }
    for (int c = 0; c < 3; c++) g[c] = dmax(0, dmin(most, g[c] + own * g[c] + light * g[3] + scatter[c]));
}
static inline __attribute__((always_inline)) void glass_bevel(double g[4], double depth, double vertical, int clear, int dark,
                              const struct glass_shape *s, const struct glass_style *style, const double around[3], double behind, double aside, double covered, double sc, int held, int whole) {
    glass_bevel_base(g, depth, vertical, clear, dark, s, style, around, behind, aside, covered, sc, held, whole, NULL);
}

static void glass_shapes(int n, const double *shapes, const double *tints, const int *pressed, double spacing, int flags, const struct glass_nest *given);
/* Copies the gradients that `from` knows (see wide_gradient) to a surface it was drawn into by m, for glass_wide_grid. */
static void wide_copy(cairo_surface_t *from, cairo_surface_t *to, const cairo_matrix_t *m) {
    const struct wide_list *l = cairo_surface_get_user_data(from, &wide_key);
    struct wide_list *copy = l && l->n ? calloc(1, sizeof *copy) : NULL;
    if (!copy) return;
    cairo_matrix_t back = *m;
    if (cairo_matrix_invert(&back) != CAIRO_STATUS_SUCCESS) { free(copy); return; }
    for (int i = 0; i < l->n; i++) {
        struct wide_gradient w = l->at[i];
        double x0 = INFINITY, y0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY;
        for (int k = 0; k < 4; k++) {
            double x = k & 1 ? w.x1 : w.x0, y = k & 2 ? w.y1 : w.y0;
            cairo_matrix_transform_point(m, &x, &y);
            x0 = fmin(x0, x); y0 = fmin(y0, y); x1 = fmax(x1, x); y1 = fmax(y1, y);
        }
        w.x0 = x0; w.y0 = y0; w.x1 = x1; w.y1 = y1;
        cairo_matrix_multiply(&w.m, &w.m, m);
        cairo_pattern_reference(w.shown); if (w.beyond) cairo_pattern_reference(w.beyond);
        if (w.covered) w.covered = cairo_region_copy(w.covered);
        cairo_matrix_multiply(&w.cover, &back, &w.cover);
        copy->at[copy->n++] = w;
    }
    if (cairo_surface_set_user_data(to, &wide_key, copy, wide_free) != CAIRO_STATUS_SUCCESS) wide_free(copy);
}
/* Allow a cell beyond the edge-light sample for interpolation. The fixed
   minimum covers refraction and blur on smaller panes. */
static double glass_backdrop_margin(double minimum, double w, double h) {
    return fmax(minimum, .25 * fmin(w, h) + 8);
}
/* The lens has wider corners than the outline: they reach 1.528 radii along the sides, as those of iOS's continuous curve do.
   Its depth follows that curve, and light bends towards the middle of the circle that is as wide. x, y: from the shape's middle. */
static inline void glass_corner(const struct glass_shape *s, int clear, double x, double y, double *depth, double *nx, double *ny) {
    double qx = fabs(x) - (s->hx + s->radius - s->reach), qy = fabs(y) - (s->hy + s->radius - s->reach);
    if (!(qx > 0 && qy > 0)) return;
    double most = dmax(qx, qy), len = sqrt(qx * qx + qy * qy);
    double s2 = 2 * qx * qy / (len * len), s4 = 2 * s2 * (most * most * 2 / (len * len) - 1), wave = s4 * (.0056 * (1 - 2 * s2 * s2) - .0016 * s4);      /* sines of 2, 4 and 8 times the angle */
    double in = s->reach - most * pow(1 + pow(dmin(qx, qy) / most, s->bow), 1 / s->bow) - s->wave * wave;
    if (clear) {
        /* Clear glass shows the bent sample directly. At the rim the lens must end at the visible outline:
           even a fraction of a pixel of extra depth can move the sample several points. Stripe and grid
           measurements show a slightly steeper slope between the axes and diagonals, and a gentler falloff
           towards the centre on the diagonals. Both corrections fade as the corner becomes circular. */
        double shape = s->wave / s->reach, turn = s4 * s4, diagonal = s2 * s2;
        double rim = *depth * (1 + .035 * shape * turn * turn);
        in += .022 * shape * diagonal * diagonal * len * (len / s->reach - 5. / 6);
        in = dmin(in, rim);
    }
    *depth = dmax(0, in);
    *nx = copysign(qx / len, x); *ny = copysign(qy / len, y);
}
/* How far the edge at (x, y) faces up or down, 0 to 1: light and the dark line outside turn along the lens's corner. `other`: elsewhere. */
static inline double glass_facing(const struct glass_shape *s, double x, double y, double other) {
    double qx = fabs(x) - (s->hx + s->radius - s->reach), qy = fabs(y) - (s->hy + s->radius - s->reach);
    return qx > 0 && qy > 0 ? qy / sqrt(qx * qx + qy * qy) : fabs(other);
}
/* The inner lens bisects the angle between the edge normal and the radial direction
   in the pane's unit ellipse. Give both vectors equal length before adding them.
   The outer lens weights the radial direction by distance from the centre. */
static inline void glass_inward(const struct glass_shape *s, double x, double y, double *nx, double *ny, int inner) {
    /* The outer ray follows the same extended corner as the inner
       ray. The normal of the visible outline flips abruptly where
       the two sides are equally close. */
    if (!inner && s->bow) {
        double qx = fabs(x) - (s->hx + s->radius - s->reach), qy = fabs(y) - (s->hy + s->radius - s->reach);
        if (qx > 0 && qy > 0) {
            double len = sqrt(qx * qx + qy * qy);
            *nx = copysign(qx / len, x); *ny = copysign(qy / len, y);
        }
    }
    x /= s->hx + s->radius; y /= s->hy + s->radius;
    double r = inner ? sqrt(x * x + y * y) : 1;
    double dx = *nx * r + s->centred * x, dy = *ny * r + s->centred * y, len = sqrt(dx * dx + dy * dy);
    if (len > 1e-9) { *nx = dx / len; *ny = dy / len; }
}
/* What a large pane's outer lens shows at (x, y) on the surface, `depth` inside the edge whose normal is (nx, ny): the blurred
   backdrop from beyond the edge, mirrored where the screen ends. The blur's first pixel is the surface's (rx0, ry0). */
static inline __attribute__((always_inline)) void glass_outside(double to[4], const uint32_t *blur, int bW, int bH, double sampling, const struct glass_wide *wide,
                                                                const struct glass_shape *s, double depth, double nx, double ny, double x, double y,
                                                                int rx0, int ry0, double sw, double sh) {
    double u = clamp01(1 - depth / s->outer), shift = s->gather * (1 - sqrt(1 - u * u));
    x += nx * shift; y += ny * shift;
    x = dmin(fabs(x), 2 * sw - x) - rx0; y = dmin(fabs(y), 2 * sh - y) - ry0;
    glass_sample(to, blur, bW, bH, x * sampling - .5, y * sampling - .5);
    glass_widen(to, wide, x - .5, y - .5);
}
/* On compact lenses the upright part of the rim picks up colour
   beyond the edge, before the material's tone curve. Compare the
   reflected image with only the visible part of the incoming colour.
   The wide backdrop can still carry a channel below black. */
static inline void glass_side(double g[4], const double from[3], const struct glass_shape *s,
                              double depth, double facing, double coverage, int dark) {
    double rim = clamp01(1 - depth / (dark ? 1 : 1.085));
    double part = .5 * rim * (1 - facing * facing) * (1 - s->centred) * (1 - s->tinted) * coverage;
    for (int c = 0; c < 3; c++) g[c] += part * (from[c] * g[3] - dmax(0, dmin(g[c], g[3])));
}
/* The diffuse backdrop sets the strength of the outer lens. Mix its colour
   with the colour already there after inner refraction. Otherwise the two
   lenses add their changes independently and oversaturate crossing edges. */
static inline __attribute__((always_inline)) void glass_beside(double g[4], double diffuse, const double beside[4], const struct glass_shape *s, int dark) {
    double away = glass_luma(beside), bent = glass_luma(g);
    /* The inner ray has already darkened or brightened this sample.
       Account for that light before adding the outer reflection. The
       chroma response on a light pane follows the square of its diffuse
       light. Dark panes lose the least colour in shadows, with a weaker
       reflection in highlights. These are empirical gains measured over
       a range of backdrops. A uniform field is unchanged. */
    double outer = away - diffuse, inner = bent - diffuse;
    double bright, colour;
    if (dark) {
        double offset = diffuse - .66;
        bright = .1 * (1 - diffuse) + .025 * outer - .16 * inner;
        colour = .045 + .48 * offset * offset - .028 * outer;
    } else {
        /* The outer ray modulates the diffuse field. A fully
           absorbing backdrop reflects no additional light through it.
           Fade the highlight response over the darkest fifth. */
        double light = clamp01(5 * diffuse);
        bright = light * light * (3 - 2 * light) * (.023 + diffuse * (.163 * diffuse - .074));
        colour = .059 + diffuse * (.053 + .43 * diffuse) + .336 * inner;
    }
    bright = s->beside * outer * bright;
    colour = (s->beside - s->dispersion) * colour;
    /* glass_tone_base divides by the diffuse alpha before applying the
       tone curve. Premultiply the lens correction by that same alpha so
       a faint backdrop cannot amplify it. At zero there is no division. */
    if (g[3] > 0 && g[3] < 1) {
        bright *= g[3];
        colour *= g[3];
    }
    for (int c = 0; c < 3; c++) g[c] += bright + colour * (beside[c] - away - g[c] + bent);
}
static inline __attribute__((always_inline)) void glass_put(uint32_t *to, const double g[4], double opacity) {
    double all[4], bg[4];
    if (opacity < 1) { glass_unpack(bg, *to); for (int i = 0; i < 4; i++) all[i] = bg[i] + (g[i] - bg[i]) * opacity; g = all; }
    *to = glass_pack(g);
}
/* Glass in a rotated view: light, bends and edges turn with the view. It is drawn upright over a turned copy of what is
   behind it, and the result is turned back. 0 if the transform does more than rotate and scale. */
static int glass_turned(int n, const double *shapes, const double *tints, const int *pressed, double spacing, int flags,
                        const cairo_matrix_t *m, cairo_surface_t *tgt) {
    double sc = hypot(m->xx, m->yx), left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
    if (!isfinite(sc) || sc <= 1e-6 || fabs(m->xx - m->yy) > 1e-6 * sc || fabs(m->xy + m->yx) > 1e-6 * sc) return 0;
    double margin = 70;
    for (int i = 0; i < n; i++) {
        const double *q = shapes + (size_t)5 * i;
        if (!(q[2] > 0 && q[3] > 0)) continue;
        margin = glass_backdrop_margin(margin, q[2], q[3]);
        left = fmin(left, q[0]); top = fmin(top, q[1]); right = fmax(right, q[0] + q[2]); bottom = fmax(bottom, q[1] + q[3]);
    }
    if (!(right > left)) return 1;
    double pad = margin * sc, x0 = floor(left * sc - pad), y0 = floor(top * sc - pad), w = ceil(right * sc + pad) - x0, h = ceil(bottom * sc + pad) - y0;
    if (!isfinite(w + h) || w > 8192 || h > 8192) return 0;
    double co = m->xx / sc, si = m->yx / sc, ox, oy;
    int quarter = fabs(co) < 1e-6 || fabs(si) < 1e-6;
    if (quarter) { co = round(co); si = round(si); }
    tgt = backdrop_source(tgt, glass_seen);
    cairo_surface_get_device_offset(tgt, &ox, &oy);
    /* the copy's corner lies on a corner of the surface's pixels, so a quarter turn moves whole pixels */
    double dx = round(co * x0 - si * y0 + m->x0 + ox) - ox, dy = round(si * x0 + co * y0 + m->y0 + oy) - oy;
    /* The upright copy reads a rotated rectangle, including bilinear taps.
       Keep a border pixel even for offscreen rectangles (EXTEND_PAD). */
    if (glass_seen && tgt == glass_seen->extended) {
        int sw = cairo_image_surface_get_width(tgt), sh = cairo_image_surface_get_height(tgt);
        double x = dx + ox, y = dy + oy;
        int l = (int)fmax(0, fmin(sw - 1, floor(x + fmin(0, co * w) + fmin(0, -si * h) - 2)));
        int t = (int)fmax(0, fmin(sh - 1, floor(y + fmin(0, si * w) + fmin(0, co * h) - 2)));
        int r = (int)fmin(sw, fmax(1, ceil(x + fmax(0, co * w) + fmax(0, -si * h) + 2)));
        int b = (int)fmin(sh, fmax(1, ceil(y + fmax(0, si * w) + fmax(0, co * h) + 2)));
        if (!backdrop_read(tgt, glass_seen, l, t, r, b)) return 0;
    }
    double ex = dx - m->x0, ey = dy - m->y0;
    x0 = co * ex + si * ey; y0 = co * ey - si * ex;
    cairo_surface_t *flat = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (int)w, (int)h), *before = NULL;
    cairo_t *c = cairo_create(flat), *saved = thread_cr;
    cairo_matrix_t turn;                                   /* from the target's user space to the copy */
    cairo_matrix_init(&turn, co, -si, si, co, -(co * dx + si * dy), -(co * dy - si * dx));
    cairo_filter_t filter = quarter ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_BILINEAR;
    cairo_set_matrix(c, &turn);
    cairo_set_source_surface(c, tgt, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(c), filter); cairo_pattern_set_extend(cairo_get_source(c), CAIRO_EXTEND_PAD);
    cairo_set_operator(c, CAIRO_OPERATOR_SOURCE); cairo_paint(c); cairo_set_operator(c, CAIRO_OPERATOR_OVER);
    if (cairo_status(c) != CAIRO_STATUS_SUCCESS) { cairo_destroy(c); cairo_surface_destroy(flat); return 0; }
    cairo_matrix_t device;
    cairo_surface_t *group = cairo_get_group_target(cr);
    /* As for upright glass, an empty group borrows the visible parent's
       gradient history. Transform it using that surface's own origin. */
    cairo_surface_t *wide = group;
    if (!cairo_surface_get_user_data(group, &wide_key) && glass_seen &&
        glass_seen->group == group && glass_seen->backdrop) wide = glass_seen->backdrop;
    cairo_surface_get_device_offset(wide, &ox, &oy);
    cairo_matrix_init(&device, 1, 0, 0, 1, -ox, -oy);
    cairo_matrix_multiply(&device, &device, &turn);
    wide_copy(wide, flat, &device);
    if (!quarter) {
        before = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (int)w, (int)h);
        cairo_t *b = cairo_create(before);
        cairo_set_source_surface(b, flat, 0, 0); cairo_set_operator(b, CAIRO_OPERATOR_SOURCE); cairo_paint(b); cairo_destroy(b);
    }
    cairo_matrix_init(&device, sc, 0, 0, sc, -x0, -y0);
    cairo_set_matrix(c, &device);
    thread_cr = c;
    glass_shapes(n, shapes, tints, pressed, spacing, flags, NULL);
    thread_cr = saved;
    free(glass_past.at); glass_past.at = NULL;             /* it is in the copy's pixels, not the target's */
    cairo_surface_flush(flat);
    if (!quarter) {
        /* Cairo centres its 16.16 sampling error on the clip. Anchor both
           return passes to the copy's centre, measured from its pixel-aligned
           corner. As in image_bilinear_round, avoid ties at half-pixel clips. */
        double x = (co * w - si * h) / 2, y = (si * w + co * h) / 2;
        double a = nearbyint(co * 65536), b = nearbyint(si * 65536);
        double tx = nearbyint(w * 32768 - a * x - b * y) + .25;
        double ty = nearbyint(h * 32768 + b * x - a * y) + .25;
        cairo_matrix_init(&turn, a / 65536, -b / 65536, b / 65536, a / 65536,
                          (tx - a * dx - b * dy) / 65536, (ty + b * dx - a * dy) / 65536);
    }
    cairo_matrix_invert(&turn);                            /* and back: from the copy to the target */
    cairo_matrix_t back = turn;
    cairo_save(cr);
    if (quarter && glass_seen && glass_seen->group == group) {
        /* Rounding the upright copy and then turning it can add a border
           pixel. Never stamp the sampled canvas outside the saved group. */
        cairo_surface_get_device_offset(group, &ox, &oy);
        cairo_identity_matrix(cr);
        cairo_new_path(cr);
        cairo_rectangle(cr, glass_seen->x - ox, glass_seen->y - oy, glass_seen->w, glass_seen->h);
        cairo_clip(cr);
    }
    if (!quarter) {
        /* Turning blurs a little: outside the panes only their shadow is drawn, over what is there. */
        cairo_surface_flush(before);
        int stride = cairo_image_surface_get_stride(flat) / 4;
        const uint32_t *a = (const uint32_t *)cairo_image_surface_get_data(flat);
        uint32_t *b = (uint32_t *)cairo_image_surface_get_data(before);
        for (size_t i = 0, count = b ? (size_t)stride * (size_t)h : 0; i < count; i++) {
            unsigned was = (b[i] & 255) + (b[i] >> 8 & 255) + (b[i] >> 16 & 255), is = (a[i] & 255) + (a[i] >> 8 & 255) + (a[i] >> 16 & 255);
            b[i] = is < was ? (255 * (was - is) + was / 2) / was << 24 : 0;
        }
        cairo_surface_mark_dirty(before);
        cairo_set_matrix(cr, &back); cairo_set_source_surface(cr, before, 0, 0);
        cairo_paint(cr);
        cairo_set_matrix(cr, m);
        cairo_new_path(cr);
        for (int i = 0; i < n; i++) {
            const double *q = shapes + (size_t)5 * i;
            double out = .5 / sc;                          /* half a pixel for the edge's own softness */
            if (q[2] > 0 && q[3] > 0) rounded_panel(q[0] - out, q[1] - out, q[2] + 2 * out, q[3] + 2 * out, q[4] + out);
        }
        cairo_clip(cr);
    }
    cairo_set_matrix(cr, &back);
    cairo_set_source_surface(cr, flat, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), filter);
    if (quarter) cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_new_path(cr); cairo_rectangle(cr, 0, 0, w, h); cairo_fill(cr);
    cairo_restore(cr);
    cairo_destroy(c);
    cairo_surface_destroy(flat);
    if (before) cairo_surface_destroy(before);
    return 1;
}

/* All four channels fit in 32 bits each throughout the filter:
   even 65535 times the weight sum (4096) plus rounding does. */
static inline glass_ints glass_cell_at(const uint16_t *p) {
    uint16_t v __attribute__((vector_size(8)));
    memcpy(&v, p, sizeof v);
    return __builtin_convertvector(v, glass_ints);
}
static void glass_cell_row(uint32_t *out, const uint16_t *cell, int w, int h, int j) {
    const uint16_t *r0 = cell + 4 * (size_t)w * (MAX(j - 2, 0) % 5);
    const uint16_t *r1 = cell + 4 * (size_t)w * (MAX(j - 1, 0) % 5);
    const uint16_t *r2 = cell + 4 * (size_t)w * (j % 5);
    const uint16_t *r3 = cell + 4 * (size_t)w * (MIN(j + 1, h - 1) % 5);
    const uint16_t *r4 = cell + 4 * (size_t)w * (MIN(j + 2, h - 1) % 5);
    uint32_t *orow = out + (size_t)j * w;
    for (int i = 0; i < w; i++) {
        int m = 4 * i;
        int a = m - 8, b = m - 4, d = m + 4, e = m + 8;
        if (i < 2 || i >= w - 2) {
            a = MAX(a, 0); b = MAX(b, 0);
            d = MIN(d, 4 * (w - 1)); e = MIN(e, 4 * (w - 1));
        }
        glass_ints v = 440 * glass_cell_at(r2 + m)
            + 355 * (glass_cell_at(r2 + b) + glass_cell_at(r2 + d) + glass_cell_at(r1 + m) + glass_cell_at(r3 + m))
            + 308 * (glass_cell_at(r1 + b) + glass_cell_at(r1 + d) + glass_cell_at(r3 + b) + glass_cell_at(r3 + d))
            + 225 * (glass_cell_at(r2 + a) + glass_cell_at(r2 + e) + glass_cell_at(r0 + m) + glass_cell_at(r4 + m))
            + 13 * (glass_cell_at(r1 + a) + glass_cell_at(r1 + e) + glass_cell_at(r3 + a) + glass_cell_at(r3 + e)
                  + glass_cell_at(r0 + b) + glass_cell_at(r0 + d) + glass_cell_at(r4 + b) + glass_cell_at(r4 + d));
        glass_bytes p = __builtin_convertvector((v + (1 << 18)) >> 19, glass_bytes);
        orow[i] = (uint32_t)p[3] << 24 | p[2] << 16 | p[1] << 8 | p[0];
    }
}
/* The backdrop of a large pane as the phone blurs it: averaged into cells of `size` pixels, then every cell mixed with those up
   to two away by a round filter. It is enlarged linearly where it is shown. (x0, y0) may lie outside the picture. */
static uint32_t *glass_cells(const uint32_t *px, int stride, int x0, int y0, int x1, int y1, int size, int w, int h) {
    /* Emit each row as soon as its last neighbour is available. Only
       the five input rows under the filter need the extra precision. */
    uint16_t *cell = malloc(sizeof *cell * 4 * (size_t)w * MIN(h, 5));
    uint32_t *out = malloc(sizeof *out * (size_t)w * h), *sum = malloc(sizeof *sum * 4 * (size_t)w);
    if (!cell || !out || !sum) { free(cell); free(out); free(sum); return NULL; }
    int left = MAX(x0, 0);
    /* With a cell side up to 64, the largest rounded numerator times
       the divisor fits in 40 bits. Use ordinary division for larger scales. */
    uint32_t full_n = size <= 64 ? (uint32_t)size * (uint32_t)size : 1;
    uint32_t full_half = full_n / 2;
    uint64_t full_rec = ((UINT64_C(1) << 40) + full_n - 1) / full_n;
    int full_i0 = x0 >= 0 ? 0 : (-x0 + size - 1) / size;
    int full_i1 = (x1 - x0) / size;
    if (full_i1 > w) full_i1 = w;
    if (full_i0 > full_i1) full_i0 = full_i1;
    for (int j = 0; j < h; j++) {
        int top = MAX(y0 + j * size, 0), end = MIN(y0 + (j + 1) * size, y1);
        /* A packed 16-bit channel holds at most 257 white pixels.
           At extreme zoom even a cell's scaled sum can exceed 32 bits. */
        if (size > 257) {
            uint16_t *crow = cell + 4 * (size_t)(j % 5) * w;
            for (int i = 0; i < w; i++) {
                int lo = MAX(0, x0 + i * size), hi = MIN(x1, x0 + (i + 1) * size);
                uint64_t n = (uint64_t)(hi - lo) * (end - top), total[4] = { 0 };
                for (int y = top; y < end; y++) for (int x = lo; x < hi; x++) {
                    uint32_t value = px[(size_t)y * stride + x];
                    for (int c = 0; c < 4; c++) total[c] += value >> (8 * c) & 255;
                }
                for (int c = 0; c < 4; c++) crow[4 * i + c] = n ? (uint16_t)((total[c] * 128 + n / 2) / n) : 0;
            }
            if (j >= 2) glass_cell_row(out, cell, w, h, j - 2);
            continue;
        }
        memset(sum, 0, sizeof *sum * 4 * (size_t)w);
        for (int y = top; y < end; y++) {
            const uint32_t *row = px + (size_t)y * stride;
            uint32_t *to = sum;
            int x = left, next = x0 + size;
            for (; x < x1 && next <= x1; next += size, to += 4) {
                uint32_t even = 0, odd = 0;
                for (; x < next; x++) { even += row[x] & 0x00ff00ffu; odd += row[x] >> 8 & 0x00ff00ffu; }
                to[0] += even & 0xffff; to[1] += odd & 0xffff; to[2] += even >> 16; to[3] += odd >> 16;
            }
            if (x < x1) {
                uint32_t even = 0, odd = 0;
                for (; x < x1; x++) { even += row[x] & 0x00ff00ffu; odd += row[x] >> 8 & 0x00ff00ffu; }
                to[0] += even & 0xffff; to[1] += odd & 0xffff; to[2] += even >> 16; to[3] += odd >> 16;
            }
        }
        uint16_t *crow = cell + 4 * (size_t)(j % 5) * w;
        int full_row = size <= 64 && (end - top) == size;
        int i = 0;
        if (full_row) {
            for (; i < full_i0; i++) {
                int n = (MIN(x0 + (i + 1) * size, x1) - MAX(x0 + i * size, 0)) * size;
                for (int c = 0; c < 4; c++) crow[4 * i + c] = (uint16_t)(n > 0 ? (sum[4 * i + c] * 128u + (unsigned)n / 2) / (unsigned)n : 0);
            }
            for (; i < full_i1; i++) {
                for (int c = 0; c < 4; c++)
                    crow[4 * i + c] = (uint16_t)(((sum[4 * i + c] * 128u + full_half) * full_rec) >> 40);
            }
        }
        for (; i < w; i++) {
            int n = (MIN(x0 + (i + 1) * size, x1) - MAX(x0 + i * size, 0)) * (end - top);
            for (int c = 0; c < 4; c++) crow[4 * i + c] = (uint16_t)(n > 0 ? (sum[4 * i + c] * 128u + (unsigned)n / 2) / (unsigned)n : 0);
        }
        if (j >= 2) glass_cell_row(out, cell, w, h, j - 2);
    }
    for (int j = MAX(h - 2, 0); j < h; j++) glass_cell_row(out, cell, w, h, j);
    free(sum);
    free(cell);
    return out;
}

/* A control in the corner of a circle's frame may lie outside
   its rounded outline. */
static int glass_inside_pane(const struct glass_pane *p, double x, double y, double inset) {
    double a = dmin(x - p->box[0], p->box[2] - x), b = dmin(y - p->box[1], p->box[3] - y);
    if (a <= inset || b <= inset) return 0;
    double r = p->radius;
    if (a >= r || b >= r) return 1;
    return (r - a) * (r - a) + (r - b) * (r - b) < (r - inset) * (r - inset);
}

/* The part of rounded box `a` that lies inside rounded box `b`. Each row's overlap is exact, and the rows span
   only the common height, so the result follows any motion smoothly and is exactly 1 inside. */
static double glass_overlap(const double a[4], double ar, const double b[4], double br) {
    enum { ROWS = 32 };
    double area[2] = { 0 };
    for (int common = 0; common < 2; common++) {
        double top = common ? dmax(a[1], b[1]) : a[1], end = common ? dmin(a[3], b[3]) : a[3];
        if (!(end > top)) return 0;
        for (int i = 0; i < ROWS; i++) {
            double y = top + (end - top) * (i + .5) / ROWS, u = ar - dmin(y - a[1], a[3] - y), v = br - dmin(y - b[1], b[3] - y);
            double in = u > 0 ? ar - sqrt(dmax(0, ar * ar - u * u)) : 0, left = a[0] + in, right = a[2] - in;
            if (common) {
                in = v > 0 ? br - sqrt(dmax(0, br * br - v * v)) : 0;
                left = dmax(left, b[0] + in); right = dmin(right, b[2] - in);
            }
            area[common] += dmax(0, right - left) * (end - top);
        }
    }
    return area[0] > 0 ? area[1] / area[0] : 0;
}
/* How much of box `a` a region covers. */
static double glass_covered(const cairo_region_t *px, const double a[4]) {
    double area = 0;
    for (int i = px ? cairo_region_num_rectangles(px) - 1 : -1; i >= 0; i--) {
        cairo_rectangle_int_t r;
        cairo_region_get_rectangle(px, i, &r);
        area += dmax(0, dmin(a[2], r.x + r.width) - dmax(a[0], r.x)) * dmax(0, dmin(a[3], r.y + r.height) - dmax(a[1], r.y));
    }
    return area / ((a[2] - a[0]) * (a[3] - a[1]));
}
/* How nested a control is in pane `on`: entirely when it lies inside, and not at all once half of it is outside, when its
   middle reaches the edge. In between, and while the pane fades, it changes in proportion. The same goes for opaque fills
   on the pane: they count from half of the control on. A repaint of the same pane is no nested glass, so the two sizes
   must differ, by two points for the full effect. */
static double glass_nested_in(int on, const double a[4], double radius, double sc) {
    const struct glass_pane *p = &glass_ground.pane[on - 1];
    const double *b = p->box;
    double room = dmax(0, (b[2] - b[0]) - (a[2] - a[0])) + dmax(0, (b[3] - b[1]) - (a[3] - a[1]));
    if (!(p->shown > 0 && room > 0 && a[0] < b[2] && a[2] > b[0] && a[1] < b[3] && a[3] > b[1])) return 0;
    double part = 2 * glass_overlap(a, radius, b, p->radius) - 1;
    if (!(part > 0)) return 0;
    cairo_region_t *hidden = glass_hidden(on, a[0], a[1], a[2], a[3]);
    if (p->lost) {
        if (!hidden) hidden = cairo_region_copy(p->lost);
        else cairo_region_union(hidden, p->lost);
    }
    double visible = 2 * (1 - glass_covered(hidden, a));
    cairo_region_destroy(hidden);
    return part * p->shown * clamp01(visible) * dmin(1, room / (2 * sc));
}
/* The panes under every member of the group, from the front one on. Compare the full bounds in device coordinates, even on
   a partial redraw. Stay in the range of Cairo's integer regions. */
static struct glass_nest glass_backing(const double *shapes, int n) {
    struct glass_nest nest = { 0 };
    if (glass_ground.on != cr || !glass_ground.n || cairo_get_operator(cr) != CAIRO_OPERATOR_OVER) return nest;
    double left = 1, ux = 1, uy = 0;
    cairo_user_to_device_distance(cr, &ux, &uy);
    double sc = hypot(ux, uy);
    for (int on = glass_ground.n; on > 0 && left > 0 && nest.n < GlassNests; on--) {
        double part = 1;
        int any = 0;
        for (int i = 0; i < n && part > 0; i++) {
            const double *q = shapes + (size_t)i * 5;
            if (!(q[2] > 0 && q[3] > 0)) continue;
            double a[4];
            device_box(q[0], q[1], q[2], q[3], a);
            if (!(a[0] > -INT32_MAX / 2 && a[1] > -INT32_MAX / 2 && a[2] < INT32_MAX / 2 && a[3] < INT32_MAX / 2)) return (struct glass_nest){ 0 };
            part = dmin(part, glass_nested_in(on, a, dmin(dmax(0, q[4]) * sc, .5 * dmin(a[2] - a[0], a[3] - a[1])), sc));
            any = 1;
        }
        if (!any) return nest;
        if (!(part > 0)) continue;
        nest.at[nest.n].on = on; nest.at[nest.n++].share = left * part;
        nest.all += left * part;
        left *= 1 - part;
    }
    for (int i = 0; i < nest.n; i++) nest.at[i].share /= nest.all;
    nest.all = round(256 * nest.all) / 256;                 /* a smaller step cannot be seen */
    return nest;
}

/* A lens looks through a composited Display P3 layer. Quantize its
   straight colour before diffusion. The blur and the local image
   share the same linear-light samples and retain the original alpha. */
static void glass_layer_light(double p[3], const double color[4]) {
    double inv = 1 / color[3];
    glass_linear_p3(p, p3_decode(color[2] * inv), p3_decode(color[1] * inv), p3_decode(color[0] * inv));
    for (int c = 0; c < 3; c++) {
        double encoded = clamp01(p3_encode(p[c]));
        p[c] = p3_decode((int)(encoded * 255 + .5) * (1. / 255));
    }
}

/* The diffuse part of nested glass comes from its enclosing panes. Exclude
   neighbouring controls and the pane's bright rim, and average in linear
   light with the coverage as weight. Preserve the local backdrop alpha. */
static void glass_scatter(uint32_t *blur, int w, int h, double x0, double y0, int step, int radius, const struct glass_nest *nest, int clear) {
    size_t total = (size_t)w * h;
    float (*light)[3] = calloc(total, 2 * sizeof *light);
    if (!light) return;
    float (*weight)[3] = light + total;
    const struct pane_history *history = pane_history_current();
    pthread_once(&p3_once, p3_tables);
    /* The quantized local light depends only on the packed pixel.
       Equal neighbours reuse it even where pane coverage varies.
       Transparent pixels are skipped, so zero starts an empty cache. */
    uint32_t previous = 0;
    double local[3];
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        double x = x0 + (i + .5) * step, y = y0 + (j + .5) * step;
        double part = 0;
        for (int m = 0; m < nest->n; m++) {
            int on = nest->at[m].on;
            if (!glass_inside_pane(&history->pane[on - 1], x, y, 2 * step)) continue;
            double seen = nest->at[m].share;
            for (int k = on; k < history->n && seen > 0; k++)
                if (glass_inside_pane(&history->pane[k], x, y, -step)) seen *= 1 - history->pane[k].shown;
            part += seen;
        }
        if (!(part > 0)) continue;
        size_t p = (size_t)j * w + i;
        double color[4]; glass_unpack(color, blur[p]);
        if (color[3] <= 0) continue;
        weight[p][0] = (float)(color[3] * part);
        if (blur[p] != previous) {
            glass_layer_light(local, color);
            previous = blur[p];
        }
        for (int c = 0; c < 3; c++) light[p][c] = (float)(color[3] * part * local[c]);
    }
    if (!soften(light, w, h, radius) || !soften(weight, w, h, radius)) {
        free(light);
        return;
    }
    for (size_t p = 0; p < total; p++) {
        /* Past the panes' edge there is less and less of that light. */
        double most = dmin(1, weight[p][0] * 20), far = .75 * most;
        if (!(most > .002)) continue;
        double color[4]; glass_unpack(color, blur[p]);
        if (color[3] <= 0) continue;
        double p3[3], rgb[3];
        if (blur[p] != previous) {
            glass_layer_light(local, color);
            previous = blur[p];
        }
        for (int c = 0; c < 3; c++) p3[c] = (1 - far) * local[c] + far * light[p][c] / weight[p][0];
        glass_linear_srgb(rgb, p3[0], p3[1], p3[2]);
        for (int c = 0; c < 3; c++) color[c] = color[3] * clamp01(p3_encode(rgb[2 - c]));
        /* A clear layer lets a little of the backing pane's scattered
           light back through. It grows with the illuminance, and must
           not change the local coverage. */
        if (clear) {
            double l = glass_luma(color), light_back = .008 * most * l * l / color[3];
            for (int c = 0; c < 3; c++) color[c] = dmin(color[3], color[c] + light_back);
        }
        blur[p] = glass_pack(color);
    }
    free(light);
}

/* At full resolution a narrow regular pane shows two different spreads of a step, even
   straight through its middle. The refracted image has a one-pixel shoulder. The diffuse
   image reaches three pixels each way. Fade both in from three unit boxes as the lens
   turns towards the centre. Work in premultiplied channels and keep flat colours exact.
   The rounded sum is at most 255 * 256 + 128, so eight channels fit in one 128-bit vector. */
typedef uint8_t glass_eight __attribute__((vector_size(8)));
typedef uint16_t glass_sums __attribute__((vector_size(16)));
static inline glass_sums glass_channels(const uint8_t *p) {
    glass_eight v; memcpy(&v, p, sizeof v);
    return __builtin_convertvector(v, glass_sums);
}
static void glass_spread_row(uint8_t *restrict to, const uint8_t *const from[7], size_t n, const int w[4]) {
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        glass_sums sum = glass_channels(from[3] + i) * (uint16_t)w[0];
        for (int k = 1; k <= 3; k++)
            sum += (glass_channels(from[3 - k] + i) + glass_channels(from[3 + k] + i)) * (uint16_t)w[k];
        glass_eight v = __builtin_convertvector((sum + 128) >> 8, glass_eight);
        memcpy(to + i, &v, sizeof v);
    }
    for (; i < n; i++)
        to[i] = (uint8_t)((w[0] * from[3][i] + w[1] * (from[2][i] + from[4][i]) + w[2] * (from[1][i] + from[5][i])
                          + w[3] * (from[0][i] + from[6][i]) + 128) >> 8);
}
static uint32_t *glass_spreads(uint32_t *blur, const uint32_t *src, int stride, int w, int h, double amount) {
    uint32_t *focus = malloc(sizeof *focus * (size_t)w * h), *row = malloc(sizeof *row * ((size_t)w + 6));
    if (!focus || !row) { free(focus); free(row); return NULL; }
    const uint8_t *vert[7], *horiz[7];
    for (int k = 0; k < 7; k++) horiz[k] = (const uint8_t *)(row + k);
    for (int sharp = 0; sharp < 2; sharp++) {
        uint32_t *out = sharp ? focus : blur;
        /* Measured step differences at distances 1, 2 and 3, in 256ths per tap. */
        const double box[] = { 6. / 27, 3. / 27, 1. / 27 };
        const int spread[2][3] = { { 54, 42, 8 }, { 64, 0, 0 } };
        int taps[4] = { 256 };
        for (int k = 0; k < 3; k++) {
            taps[k + 1] = (int)lround((1 - amount) * 256 * box[k] + amount * spread[sharp][k]);
            taps[0] -= 2 * taps[k + 1];
        }
        for (int y = 0; y < h; y++) {
            for (int k = 0; k < 7; k++) vert[k] = (const uint8_t *)(src + (size_t)MIN(h - 1, MAX(0, y + k - 3)) * stride);
            glass_spread_row((uint8_t *)(row + 3), vert, (size_t)w * 4, taps);
            for (int k = 0; k < 3; k++) { row[k] = row[3]; row[w + 3 + k] = row[w + 2]; }
            glass_spread_row((uint8_t *)(out + (size_t)y * w), horiz, (size_t)w * 4, taps);
        }
    }
    free(row);
    return focus;
}

/* Small panes mix brightness on a slightly bent scale: v + bend v (1 - v), and `back` from it. An even colour comes out as it was. */
static void glass_bend(uint32_t *px, size_t n, double bend, int back) {
    uint8_t to[256];
    for (int i = 0; i < 256; i++) {
        double v = i / 255., b = 1 + bend;
        to[i] = (uint8_t)(255 * clamp01(back ? 2 * v / (b + sqrt(b * b - 4 * bend * v)) : v * (b - bend * v)) + .5);
    }
    for (size_t i = 0; i < n; i++) px[i] = (px[i] & 0xff000000u) | (uint32_t)to[px[i] >> 16 & 255] << 16 | (uint32_t)to[px[i] >> 8 & 255] << 8 | to[px[i] & 255];
}

/* The radii of up to three box blurs whose variances, r (r + 1) / 3 each, add up to nearest `var`; the smallest that do. */
static void box_radii(int r[3], double var) {
    double best = INFINITY;
    for (int a = 1; best == INFINITY || a * (a + 1) <= 3 * var + a; a++)
        for (int b = 0; b <= a; b++)
            for (int c = 0; c <= b; c++) {
                double off = fabs((a * (a + 1) + b * (b + 1) + c * (c + 1)) / 3. - var);
                if (off < best - .01) { best = off; r[0] = a; r[1] = b; r[2] = c; }
            }
}

/* The rows of a pane do not depend on each other: a large one is worked out by a few threads, a small one by its own. */
struct glass_rows {
    const struct glass_shape *shapes_px;
    const uint32_t *px;
    uint32_t *out;
    const uint32_t *blur, *focus;
    const float *d;
    const int *near;
    float *past;
    struct glass_wide wide;
    struct glass_around around;
    struct glass_shadow_base backing;
    struct glass_style gs;
    int stride, pitch, w, h, W, above, offset, cx0, cy0, rx0, ry0, sw, sh, bW;
    int bH, ds, dark, clear, shadow, lens, single, reduce, half, odd, first_x, end_x, layer;
    double sc, inv, sampling, lift, opacity, shrink, drop, max_soft, contact, lined, more, amount, mix, min_alpha, from;
    atomic_int next;
};
enum { GLASS_ROWS = 16 };
static void *glass_rows(void *job) {
    struct glass_rows *j = job;
    const struct glass_shape *shapes_px = j->shapes_px;
    const uint32_t *px = j->px;
    uint32_t *out = j->out;
    const uint32_t *blur = j->blur, *focus = j->focus;
    const float *d = j->d;
    const int *near = j->near;
    float *past = j->past;
    struct glass_wide wide = j->wide;
    struct glass_around around = j->around;
    struct glass_style gs = j->gs;
    const int stride = j->stride, pitch = j->pitch, w = j->w, h = j->h, W = j->W, above = j->above, offset = j->offset;
    const int cx0 = j->cx0, cy0 = j->cy0, rx0 = j->rx0, ry0 = j->ry0, sw = j->sw, sh = j->sh, bW = j->bW;
    const int bH = j->bH, ds = j->ds, dark = j->dark, clear = j->clear, shadow = j->shadow, lens = j->lens, single = j->single;
    const int reduce = j->reduce, half = j->half, odd = j->odd, first_x = j->first_x, end_x = j->end_x, layer = j->layer;
    const double sc = j->sc, inv = j->inv, sampling = j->sampling, lift = j->lift, opacity = j->opacity, shrink = j->shrink;
    const double drop = j->drop, max_soft = j->max_soft, contact = j->contact, lined = j->lined, more = j->more, amount = j->amount;
    const double mix = j->mix, min_alpha = j->min_alpha, from = j->from;
    struct glass_line line = { 0 };
    if (ds > 2 && blur) {                                     /* rows between the cells' own, interpolated once */
        line.n = bW;
        if (!(line.at = malloc(sizeof *line.at * (size_t)bW))) return NULL;
    }
    for (int from_y; (from_y = atomic_fetch_add(&j->next, GLASS_ROWS)) < h;)
    for (int y = from_y; y < h && y < from_y + GLASS_ROWS; y++) {
        uint32_t *row = out + (size_t)y * pitch;
        if (layer) memcpy(row, px + (size_t)(cy0 + y) * stride + cx0, w * sizeof *row);
        size_t start = (size_t)(y + above) * W + 2;
        const float *dr = d + start, *up = dr - W, *down = dr + W;
        const float *behind = offset ? d + (size_t)y * W + 2 : dr;
        int src_y = cy0 - ry0 + y, vh = -1;
        const uint32_t *brow0 = NULL, *brow1 = NULL;
        const struct glass_shape *shaded = NULL;
        double shade = 1;
        float at_shade = INFINITY;
        uint32_t flat = 0;
        double flat_g[4], last_g[4], done[4];                   /* results: of an even backdrop, of `last`, of the pixel before */
        int done_x = -9, mean_x = -9;
        float flat_past[3], *mean_kept = NULL;
        double beside[4] = { 0 }, last[7] = { -1 };             /* for glass's outer lens */
        int pair = -2;
        int flat_ready = 0;
        int edge_x = -9;
        double edge_depth = 0, edge_color[4];
        if (blur) {
            if (ds == 1) { if (src_y >= 0 && src_y < bH) brow0 = blur + (size_t)src_y * bW; }
            else if (2 * src_y + 1 >= ds && 2 * src_y + 1 < (2 * bH - 1) * ds) {
                vh = (src_y & 1) ? 3 : 1;
                brow0 = blur + (size_t)((2 * src_y + 1 - ds) / (2 * ds)) * bW; brow1 = brow0 + bW;
            }
            if (line.at) glass_line_fill(&line, blur, bH, (src_y + .5) * sampling - .5);
        }
        for (int x = first_x; x < end_x; x++) {
            if (half) {
                const struct glass_shape *s = &shapes_px[near ? near[start + x] : 0];
                if (-dr[x] < from) { if (x < 0 || x >= w) continue; }
                else if (((odd + x) & 1) && done_x == x - 1 && s == shaded && -dr[x + 1] >= from && (!near || near[start + x + 1] == near[start + x])
                         && !glass_crosses_slope_change(&line, (cx0 - rx0 + x + .5) * sampling - .5, sampling)) {
                    mean_x = x; mean_kept = past && !((x | y) & 3) ? past + 3 * ((size_t)(y >> 2) * ((w + 3) >> 2) + (x >> 2)) : NULL;
                    continue;
                }
            }
            int inside = x >= 0 && x < w;
            double distance = dr[x], ramp = 1, slope = 1;
            /* The outline is smoothed over a pixel's width along its normal's larger part, as a GPU does it. Where shapes
               join, their distance grows by less than a pixel from one to the next: by `slope`. */
            if (!lens && (fabs(distance) < .71 || (!single && fabs(distance) < 9 * sc))) {
                double nx = fabs(dr[x + 1] - dr[x - 1]), ny = fabs(down[x] - up[x]), len = sqrt(nx * nx + ny * ny);
                if (len > 1e-9 && fabs(distance) < .71) ramp = (nx + ny) / len;
                if (!single && len < 1.99) slope = dmax(.05, .5 * len);
            }
            if (distance >= .5 * ramp * slope) {
                if (!shadow || (behind[x] >= max_soft && distance >= contact)) continue;
                double ny = 0;
                if (distance < contact) {
                    double nx = dr[x + 1] - dr[x - 1]; ny = down[x] - up[x];
                    if (nx == 0) { if (ny > 1e-9) ny = 1; else if (ny < -1e-9) ny = -1; }
                    else if (ny != 0) { double len = sqrt(nx * nx + ny * ny); if (len > 1e-9) ny /= len; }
                }
                const struct glass_shape *s = &shapes_px[near ? near[start + x] : 0];
                if (!lens && s->bow && single && distance < contact) ny = glass_facing(s, cx0 + x + .5 - s->cx, cy0 + y + .5 - s->cy, ny);
                double seen[4] = { 0 };
                if (distance < lined) glass_seen_at(seen, blur, bW, bH, sampling, &wide, cx0 - rx0 + x, src_y, row[x]);
                glass_shadow_px(&row[x], behind[x], distance, contact, sc, ny, cx0 + x + .5 - s->cx, cy0 + y + .5 - s->cy, single, slope, lift, dark, clear, s, seen, &j->backing, x, y, 0);
                continue;
            }
            const struct glass_shape *s = &shapes_px[near ? near[start + x] : 0];
            if (s != shaded) { shaded = s; flat_ready = 0; edge_x = -9; last[0] = -1; pair = -2; at_shade = INFINITY; }
            if (s->dim > 0) {
                float lower = shadow && offset ? behind[x] : (float)glass_distance(s, fabs(cx0 + x + .5 - s->cx) - s->hx, fabs(cy0 + y + .5 - drop * sc - s->cy) - s->hy);
                if (lower != at_shade) {
                    double now = glass_shade(s, -lower * inv);
                    at_shade = lower;
                    if (now != shade) { shade = now; flat_ready = 0; edge_x = -9; last[0] = -1; }
                }
            } else shade = 1;
            double depth = -distance, depth_pt = depth * inv / slope;
            int src_x = cx0 - rx0 + x;
            float *kept = mean_x == x - 1 && mean_kept ? mean_kept : inside && past && !((x | y) & 3) ? past + 3 * ((size_t)(y >> 2) * ((w + 3) >> 2) + (x >> 2)) : NULL;
            int far = s->outer > 0 && depth >= 3 * sc && depth < s->edge_lim;
            if (far) {        /* What the outer lens sees changes slowly here: it is looked up for two pixels at once, always the same two. */
                int first = x - ((odd + x) & 1);
                if (first != pair) {
                    double nx = 2 * (dr[first + 1] - dr[first]), ny = .5 * (down[first] - up[first] + down[first + 1] - up[first + 1]), len = sqrt(nx * nx + ny * ny);
                    if (len > 1e-9) { nx /= len; ny /= len; }
                    if (s->centred > 0 && single) glass_inward(s, cx0 + first + 1 - s->cx, cy0 + y + .5 - s->cy, &nx, &ny, 0);
                    glass_outside(beside, blur, bW, bH, sampling, &wide, s, -.5 * (dr[first] + dr[first + 1]), nx, ny, cx0 + first + 1, cy0 + y + .5, rx0, ry0, sw, sh);
                    pair = first;
                }
            }
            double g[4];
            /* Where the spreads disagree, mix both images even without a displacement.
               Flat pixels can still reuse the straight-through path. */
            int split = focus && focus[(size_t)src_y * bW + src_x] != brow0[src_x];
            if (!split && depth >= s->edge_lim) {
                /* Over an even backdrop the last pixel's result still holds. */
                int even = 0, tap = (2 * src_x + 1 - ds) / (2 * ds);
                if (!lens && !wide.at && (ds == 1 || (2 * src_x + 1 >= ds && 2 * src_x + 1 < (2 * bW - 1) * ds && vh >= 0))) {
                    even = ds == 1 || (brow0[tap] == brow0[tap + 1] && brow0[tap] == brow1[tap] && brow0[tap] == brow1[tap + 1]);
                    if (even && flat_ready && brow0[tap] == flat) {
                        if (kept) memcpy(kept, flat_past, sizeof flat_past);
                        memcpy(g, flat_g, sizeof g);
                        goto soft;
                    }
                }
                if (lens) {
                    double sx = src_x - shrink * (cx0 + x + .5 - s->cx), sy = src_y - shrink * (cy0 + y + .5 - s->cy);
                    glass_sample(g, blur, bW, bH, (sx + .5) * sampling - .5, (sy + .5) * sampling - .5);
                    glass_widen(g, &wide, sx, sy);
                } else {
                    if (ds == 1) glass_unpack(g, brow0[src_x]);
                    else if (ds == 2) glass_sample_ds2(g, blur, brow0, brow1, bW, bH, src_x, src_y, vh);
                    else glass_line_at(g, &line, (src_x + .5) * sampling - .5);
                    glass_widen(g, &wide, src_x, src_y);
                }
                glass_tone(g, dark, clear, s, reduce, shade, more, amount, mix, min_alpha, 0, 0, 0, past ? flat_past : NULL);
                /* A wide tint can exceed premultiplied white on a translucent
                   target. Apply the same limit as the outer lens before reuse. */
                for (int c = 0; c < 3; c++) g[c] = dmin(g[3], g[c]);
                glass_tint_finish(g, s, 9);      /* the edge is far */
                if (kept) memcpy(kept, flat_past, sizeof flat_past);
                if (even) { flat = brow0[tap]; memcpy(flat_g, g, sizeof g); flat_ready = 1; }
                goto soft;
            }
            if (!split && s->outer > 0 && depth >= s->inner) {
                /* Past the inner lens and the light, only the outer lens is left, and often all is as it was for the last pixel. */
                if (ds == 1) glass_unpack(g, brow0[src_x]);
                else if (ds == 2) glass_sample_ds2(g, blur, brow0, brow1, bW, bH, src_x, src_y, vh);
                else glass_line_at(g, &line, (src_x + .5) * sampling - .5);
                glass_widen(g, &wide, src_x, src_y);
                if (!kept && last[0] == g[0] && last[1] == g[1] && last[2] == g[2] && last[3] == g[3] &&
                    last[4] == beside[0] && last[5] == beside[1] && last[6] == beside[2]) { memcpy(g, last_g, sizeof g); goto soft; }
                memcpy(last, g, sizeof g); memcpy(last + 4, beside, 3 * sizeof *beside);
                glass_beside(g, glass_luma(g), beside, s, dark);
                glass_tone(g, dark, clear, s, reduce, shade, more, amount, mix, min_alpha, 0, 0, 0, kept);
                for (int c = 0; c < 3; c++) g[c] = dmin(g[3], g[c]);
                glass_tint_finish(g, s, 9);      /* the edge is far */
                memcpy(last_g, g, sizeof g);
            soft:
                if (half) {
                    if (mean_x == x - 1) {
                        for (int i = 0; i < 4; i++) done[i] = .5 * (done[i] + g[i]);
                        glass_put(&row[x - 1], done, opacity);
                    }
                    memcpy(done, g, sizeof g); done_x = x;
                }
                if (inside) glass_put(&row[x], g, opacity);
                continue;
            }
            double coverage = clamp01(.5 - distance / (ramp * slope)), nx = 0, ny = 0;
            if (depth < s->edge_lim) {
                nx = dr[x + 1] - dr[x - 1]; ny = down[x] - up[x];
                if (nx == 0) { if (ny > 1e-9) ny = 1; else if (ny < -1e-9) ny = -1; }
                else if (ny == 0) { if (nx > 1e-9) nx = 1; else if (nx < -1e-9) nx = -1; }
                else { double len = sqrt(nx * nx + ny * ny); if (len > 1e-9) { nx /= len; ny /= len; } }
            }
            double glow = 0, shine = 0, facing = fabs(ny);
            if (!lens && depth_pt < 9 && s->bow && single) facing = glass_facing(s, cx0 + x + .5 - s->cx, cy0 + y + .5 - s->cy, ny);
            uint32_t page = 0;
            /* At tiny scales an interpolation sample can still touch the rim.
               Its colour is needed, but only destination pixels receive a shadow. */
            if (inside && coverage < 1 && shadow) {
                page = row[x];
                double seen[4];
                glass_seen_at(seen, blur, bW, bH, sampling, &wide, src_x, src_y, row[x]);
                glass_shadow_px(&row[x], behind[x], distance, contact, sc, facing, cx0 + x + .5 - s->cx, cy0 + y + .5 - s->cy, single, slope, lift, dark, clear, s, seen, &j->backing, x, y, coverage);
            }
            if (lens) {
                double u = clamp01(1 - depth / s->band), shift = s->bend * u * u;
                double sx = src_x + nx * shift - shrink * (cx0 + x + .5 - s->cx);
                double sy = src_y + ny * shift - shrink * (cy0 + y + .5 - s->cy);
                glass_sample(g, blur, bW, bH, (sx + .5) * sampling - .5, (sy + .5) * sampling - .5);
                glass_widen(g, &wide, sx, sy);
            } else {
                double bent[4], tx = nx, ty = ny, in = depth;
                if (s->bow && single && in < s->band * 1.2) glass_corner(s, clear, cx0 + x + .5 - s->cx, cy0 + y + .5 - s->cy, &in, &tx, &ty);
                double u = clamp01(1 - in / s->band), shift = s->bend * (1 - sqrt(1 - u * u)), mx = nx, my = ny;
                if (s->centred > 0 && single) {
                    if (shift) glass_inward(s, cx0 + x + .5 - s->cx, cy0 + y + .5 - s->cy, &tx, &ty, 1);
                    if (s->outer > 0 && !far) glass_inward(s, cx0 + x + .5 - s->cx, cy0 + y + .5 - s->cy, &mx, &my, 0);
                }
                /* A refracted clear pixel has no diffuse sample. Only read g
                   for the outer lens after the straight-through lookup. */
                double diffuse = 0;
                if (!clear || !shift) {
                    if (ds == 1) glass_unpack(g, brow0[src_x]);
                    else if (ds == 2) glass_sample_ds2(g, blur, brow0, brow1, bW, bH, src_x, src_y, vh);
                    else glass_line_at(g, &line, (src_x + .5) * sampling - .5);
                    glass_widen(g, &wide, src_x, src_y);
                    if (s->outer > 0) diffuse = glass_luma(g);
                }
                if (shift || split) {
                    double sx = src_x - tx * shift, sy = src_y - ty * shift, *to = clear ? g : bent;
                    if (!shift) glass_unpack(to, focus[(size_t)src_y * bW + src_x]);
                    else if (clear && ds == 2) glass_sample_twice(to, blur, bW, bH, sx, sy);
                    else glass_sample(to, focus ? focus : blur, bW, bH, (sx + .5) * sampling - .5, (sy + .5) * sampling - .5);
                    glass_widen(to, &wide, sx, sy);
                    if (!clear && bent[3] > 0) {
                        /* Keep the diffuse alpha. Compare colours premultiplied by that same alpha. */
                        double scale = g[3] == bent[3] ? 1 : g[3] / bent[3];
                        /* A wide blur carries more of the darker image
                           at low contrast. A bright crossing keeps the
                           original attenuation. */
                        double up = dark ? .056 : .49, down = dark ? .51 - .05 * s->beside : .05;
                        if (dark && s->wall > 0) {
                            double contrast = fabs(glass_luma(bent) * scale - glass_luma(g));
                            down += .10 * s->wall * s->wall * clamp01(1 - 2 * contrast);
                        }
                        for (int c = 0; c < 3; c++) { double v = bent[c] * scale - g[c]; g[c] += v * (v > 0 ? up : down); }
                    }
                }
                if (s->outer > 0 && depth < s->edge_lim) {
                    if (!far) { glass_outside(beside, blur, bW, bH, sampling, &wide, s, depth, mx, my, cx0 + x + .5, cy0 + y + .5, rx0, ry0, sw, sh); pair = -2; }
                    glass_beside(g, diffuse, beside, s, dark);
                }
            }
            /* Match depth in points because the slope can vary at a join.
               Exclude position-dependent glow and the rim, and
               always calculate the samples retained for later ink. */
            if (!lens && (clear || !s->centred || s->tinted == 1) && facing == 1 && depth >= 1 && depth_pt >= 1.3 && depth < from) {
                if (!kept && edge_x == x - 1 && edge_depth == depth_pt && !memcmp(g, edge_color, sizeof g)) {
                    edge_x = x;
                    row[x] = row[x - 1];
                    continue;
                }
                edge_x = x;
                edge_depth = depth_pt;
                memcpy(edge_color, g, sizeof g);
            }
            if (clear && !lens && depth_pt < 9 && s->tinted < 1) {
                /* glass_tone composites the tint over this light, applying its opacity once. */
                glow = glass_glow(dmax(0, depth_pt), facing); shine = glass_line(dmax(0, depth_pt), facing, sc);
                /* A wider lens spreads the line farther around the corner.
                   Both lobes still vanish on an upright wall. */
                shine *= 1 + s->wall * (1 - facing) * (.4 + .8 * (1 - facing));
                if (coverage < 1) {
                    /* A diagonal cut spans more of the narrow reflection.
                       Approach the uncut line continuously at full coverage. */
                    double turn = clamp01((ramp - 1) * (1 + M_SQRT2));
                    double part = dmax(turn * coverage, clamp01(4 * coverage - 3));
                    shine *= 1 - (.7 - .27 * coverage) * (1 - part);
                }
            }
            /* Regular glass reflects the same material at every backdrop
               opacity. Clip only after lighting and edge coverage. */
            int whole = !lens && depth_pt < 1.3 && (!clear || g[3] == 1);
            double light[3] = { 0 };
            if (around.at && depth_pt < 1.19) {
                double out = glass_light_reach(dmin(s->hx, s->hy) + s->radius) + depth;
                /* The reflected ray turns outward on a broad pane.
                   Its projection lies between the normal and the
                   direction sampled by the outer lens. */
                double dx = nx, dy = ny;
                if (s->centred > 0 && single && s->tinted < 1) {
                    double turn = .8 * (1 - s->tinted);
                    glass_inward(s, cx0 + x + .5 - s->cx, cy0 + y + .5 - s->cy, &dx, &dy, 0);
                    dx = nx + turn * (dx - nx); dy = ny + turn * (dy - ny);
                }
                glass_around_at(light, &around, cx0 + x + .5 + dx * out, cy0 + y + .5 + dy * out);
                if (whole) glass_side(g, light, s, depth_pt, facing, coverage, dark);
            }
            double behind = .2126 * g[2] + .7152 * g[1] + .0722 * g[0];
            if (clear && s->tinted > 0 && s->tinted < 1) {        /* the bevel lights the tint on its own: how light the glass under it is */
                double seen[4] = { g[0], g[1], g[2], 1 };
                if (g[3] > 0 && g[3] < 1) for (int c = 0; c < 3; c++) seen[c] /= g[3];
                behind = glass_clear_lit(seen);
            }
            double base[4];
            double *untinted = whole && !clear && s->sides > 0 && s->tinted > 0 && s->tinted < 1 ? base : NULL;
            glass_tone_base(g, dark, clear, s, reduce, shade, more, amount, mix, min_alpha, glow, shine, whole ? coverage : 0, kept, untinted);
            if (depth_pt < 9) {
                glass_bevel_base(g, depth_pt, facing, clear, dark, s, &gs, light, behind, fabs(cx0 + x + .5 - s->cx) / (s->hx + s->radius), coverage, sc, lens, whole, untinted);
            }
            else for (int c = 0; c < 3; c++) g[c] = dmin(g[3], g[c]);      /* no light is left, only the bevel's limit */
            if (!whole) glass_tint_finish(g, s, depth_pt);      /* a whole edge keeps its precision until coverage is applied */
            if (depth >= from) goto soft;
            if (coverage < 1 || opacity < 1) {
                double bg[4]; glass_unpack(bg, row[x]);
                if (whole) {
                    /* Restore the hidden part of a gradient on the
                       uncovered side too. At a fractional edge it mixes
                       with the light before the screen clips it. Match
                       the gradient against the page before the stroke. */
                    if (wide.at && coverage < 1) {
                        double under[4];
                        glass_unpack(under, shadow ? page : row[x]);
                        glass_widen(under, &wide, src_x, src_y);
                        for (int i = 0; i < 3; i++) bg[i] += (under[i] - clamp01(under[i])) * (1 - s->tinted);
                    }
                    for (int i = 0; i < 4; i++) g[i] = bg[i] + (g[i] - bg[i]) * coverage;
                    coverage = 1;
                    glass_cut(g, clear, dark, depth_pt, facing, s->tinted);
                }
                for (int i = 0; i < 4; i++) g[i] = bg[i] + (g[i] - bg[i]) * coverage * opacity;
            } else if (whole) glass_cut(g, clear, dark, depth_pt, facing, s->tinted);
            row[x] = glass_pack_edge(g);
        }
    }
    free(line.at);
    return NULL;
}
/* Shapes that join do so along an arc, as an iPhone's do: `gap` is how much closer than the reach k the distances to
   them are. */
static inline double glass_join(double gap, double k) {
    double h = gap / k;
    return .5 * k * (1 + h - sqrt(1 + h * (2 - h)));
}
/* How far a shape's join with those before it reaches. It begins when the space between two of them is their container's
   spacing, and draws in as they approach: circles 2 and 14 points apart, spaced 22, join over 15.6 and 19.5 points. */
static double glass_join_reach(const struct glass_shape *shapes, int i, double spacing) {
    double least = spacing;
    for (const struct glass_shape *s = shapes + i, *q = shapes; q < s; q++) {
        double dx = dmax(0, fabs(s->cx - q->cx) - s->hx - q->hx), dy = dmax(0, fabs(s->cy - q->cy) - s->hy - q->hy);
        least = dmin(least, dmax(0, sqrt(dx * dx + dy * dy) - s->radius - q->radius));
    }
    return i ? spacing - .318 * (spacing - least) : 0;
}
struct glass_sdf_job {
    const struct glass_shape *shapes_px;
    const double *dx_all;
    float *d;
    int *near;
    int count, w, h, W, H, above, offset, cx0, cy0, shadow, clear, lens, parallel;
    double limit, shadow_lim, contact_lim, lim_k, k, max_soft;
    float seen_lim;
    atomic_int next;
    atomic_int gx0, gy0, gx1, gy1;
};
static void *glass_sdf_rows(void *arg) {
    struct glass_sdf_job *j = arg;
    const struct glass_shape *shapes_px = j->shapes_px;
    const double *dx_all = j->dx_all;
    float *d = j->d;
    int *near = j->near;
    const int count = j->count, w = j->w, h = j->h, W = j->W, H = j->H;
    const int above = j->above, offset = j->offset, cx0 = j->cx0, cy0 = j->cy0;
    const int shadow = j->shadow, clear = j->clear, lens = j->lens, parallel = j->parallel;
    const double limit = j->limit, shadow_lim = j->shadow_lim, contact_lim = j->contact_lim;
    const double lim_k = j->lim_k, k = j->k, max_soft = j->max_soft;
    const float seen_lim = j->seen_lim;
    double dy_s[32], *dy_h = NULL;
    double *dy_a = count <= 32 ? dy_s : (dy_h = malloc(sizeof *dy_h * (size_t)count));
    double dyb_s[32], *dyb_h = NULL;
    double *dy_beh = count <= 32 ? dyb_s : (dyb_h = malloc(sizeof *dyb_h * (size_t)count));
    if (count > 1 && (!dy_a || !dy_beh)) { free(dy_h); free(dyb_h); return NULL; }
    /* In the middle of a wide pane dx is too far inside to ease the
       corners. For a stack take the common span where dx <= dy for
       every row as well, including the ones used by the shadow. There
       the distances, their smooth minimum and the closest pane depend
       only on y. Find the ends once from the same dx used below. */
    int mid0 = 0, mid1 = dx_all ? W : 0;
    for (int i = 0; i < count && mid0 < mid1; i++) {
        const double *dx = dx_all + (size_t)i * W;
        double cut = -.55 * shapes_px[i].radius;
        if (count > 1) cut = dmin(cut, -shapes_px[i].hy);
        while (mid0 < mid1 && dx[mid0] > cut) mid0++;
        while (mid0 < mid1 && dx[mid1 - 1] > cut) mid1--;
    }
    int lgx0 = w, lgy0 = h, lgx1 = -1, lgy1 = -1;
    for (int from_y; (from_y = atomic_fetch_add(&j->next, GLASS_ROWS)) < H;)
    for (int y = from_y; y < H && y < from_y + GLASS_ROWS; y++) {
        double cy = cy0 + y - (y < above - 1 ? offset : above) + .5;
        double row_need = (y < h || !offset) ? shadow_lim : contact_lim;
        float *dr = d + (size_t)y * W;
        if (count == 1) {
            const struct glass_shape *s = shapes_px;
            double dy = fabs(cy - s->cy) - s->hy, far = dmin(limit, row_need) + s->radius, r = s->radius;
            if (dy >= far || dy <= -.55 * r) {
                for (int x = 0; x < W; x++) {
                    double dx = dx_all ? dx_all[x] : fabs((cx0 + x - 1.5) - s->cx) - s->hx;
                    dr[x] = (float)(dmax(dx, dy) - r);
                }
            } else {
                for (int x = 0; x < W; x++) {
                    if (x == mid0 && x < mid1) {
                        for (; x < mid1; x++) dr[x] = (float)(dy - r);
                        if (x == W) break;
                    }
                    double dx = dx_all ? dx_all[x] : fabs((cx0 + x - 1.5) - s->cx) - s->hx;
                    dr[x] = (float)(dmax(dx, dy) >= far ? dmax(dx, dy) - r : glass_distance(s, dx, dy));
                }
            }
        } else {
            int chk_beh = shadow && (!clear || lens) && offset > 0 && y >= above && y < h + above;
            const float *beh_r = chk_beh && !parallel ? d + (size_t)(y - above) * W : NULL;
            double cy_beh = chk_beh && parallel ? cy0 + (y - above) - ((y - above) < above - 1 ? offset : above) + .5 : 0;
            for (int i = 0; i < count; i++) {
                dy_a[i] = fabs(cy - shapes_px[i].cy) - shapes_px[i].hy;
                if (chk_beh && parallel) dy_beh[i] = fabs(cy_beh - shapes_px[i].cy) - shapes_px[i].hy;
            }
            int *nr = near + (size_t)y * W;
            double beh_cut = max_soft + .3 * k * (count - 1);
            for (int x = 0; x < W; x++) {
                if (x == mid0 + 1 && x < mid1) {
                    float v = dr[mid0];
                    int shape = nr[mid0];
                    for (; x < mid1; x++) { dr[x] = v; nr[x] = shape; }
                    if (x == W) break;
                }
                double cx = cx0 + x - 1.5, u_lb = INFINITY, min_beh = INFINITY;
                int start_i = 0;
                for (int i = 0; i < count; i++) {
                    double dx = dx_all ? dx_all[(size_t)i * W + x] : fabs(cx - shapes_px[i].cx) - shapes_px[i].hx;
                    double dy = dy_a[i], larger = dmax(dx, dy), r = shapes_px[i].radius, lb = larger - r;
                    if (chk_beh && parallel) min_beh = dmin(min_beh, dmax(dx, dy_beh[i]) - r);
                    if (i > 0 && (dx > 0 && dy > 0 ? dx + dy : larger) - .98 * r < u_lb - k - 1e-6 * (1 + fabs(u_lb))) start_i = i;
                    double join = shapes_px[i].join, gap = join - fabs(u_lb - lb);
                    u_lb = dmin(u_lb, lb);
                    if (gap > 0) u_lb -= glass_join(gap, join);
                }
                if (u_lb >= row_need + 1e-6) {
                    int skip = 1;
                    if (beh_r) {
                        if (beh_r[x] < max_soft) skip = 0;
                    } else if (chk_beh && min_beh < beh_cut) {
                        double ub = INFINITY;
                        for (int i = 0; i < count; i++) {
                            double dx = dx_all ? dx_all[(size_t)i * W + x] : fabs(cx - shapes_px[i].cx) - shapes_px[i].hx;
                            double lb = dmax(dx, dy_beh[i]) - shapes_px[i].radius;
                            double join = shapes_px[i].join, gap = join - fabs(ub - lb);
                            ub = dmin(ub, lb);
                            if (gap > 0) ub -= glass_join(gap, join);
                        }
                        if (ub < max_soft) skip = 0;
                    }
                    if (skip) { dr[x] = (float)u_lb; nr[x] = 0; continue; }
                }
                double best = INFINITY, u = INFINITY;
                int closest = start_i;
                for (int i = start_i; i < count; i++) {
                    const struct glass_shape *s = &shapes_px[i];
                    double dx = dx_all ? dx_all[(size_t)i * W + x] : fabs(cx - s->cx) - s->hx;
                    double dy = dy_a[i], larger = dmax(dx, dy), lb = larger - s->radius;
                    if (lb >= best && lb >= u + k) continue;
                    double v = larger >= lim_k + s->radius ? lb : glass_distance(s, dx, dy);
                    if (v < best) { best = v; closest = i; }
                    double gap = s->join - fabs(u - v);
                    u = dmin(u, v);
                    if (gap > 0) u -= glass_join(gap, s->join);
                }
                dr[x] = (float)u; nr[x] = closest;
            }
        }
        if (y >= above && y < h + above) {
            /* Only the two outermost visible samples can widen the footprint. */
            int left = 0, right = w - 1;
            while (left < w && !(dr[left + 2] < seen_lim)) left++;
            if (left == w) continue;
            while (right > left && !(dr[right + 2] < seen_lim)) right--;
            lgx0 = MIN(lgx0, left); lgx1 = MAX(lgx1, right);
            lgy0 = MIN(lgy0, y - above); lgy1 = MAX(lgy1, y - above);
        }
    }
    int cur;
    cur = atomic_load(&j->gx0); while (lgx0 < cur && !atomic_compare_exchange_weak(&j->gx0, &cur, lgx0)) {}
    cur = atomic_load(&j->gy0); while (lgy0 < cur && !atomic_compare_exchange_weak(&j->gy0, &cur, lgy0)) {}
    cur = atomic_load(&j->gx1); while (lgx1 > cur && !atomic_compare_exchange_weak(&j->gx1, &cur, lgx1)) {}
    cur = atomic_load(&j->gy1); while (lgy1 > cur && !atomic_compare_exchange_weak(&j->gy1, &cur, lgy1)) {}
    free(dy_h); free(dyb_h);
    return NULL;
}
static void glass_sdf_run(struct glass_sdf_job *j) {
    enum { MOST = 4 };
    pthread_t more[MOST];
    int n = 0, want = (int)((size_t)j->W * (size_t)j->H * (size_t)j->count / 350000);
    if (want > 1) {
        int available = isim_available_cpus();
        want = MIN(want, MIN(available, MOST));
        sigset_t all, was;
        sigfillset(&all);
        pthread_sigmask(SIG_SETMASK, &all, &was);
        if (want > 1) j->parallel = 1;
        while (n < want - 1 && !pthread_create(&more[n], NULL, glass_sdf_rows, j)) n++;
        pthread_sigmask(SIG_SETMASK, &was, NULL);
    }
    glass_sdf_rows(j);
    while (n) pthread_join(more[--n], NULL);
}
static void glass_run(struct glass_rows *j) {
    enum { MOST = 4 };
    pthread_t more[MOST];
    int n = 0, want = (int)((size_t)j->w * (size_t)j->h / 20000);          /* a thread costs about as much as a thousand pixels */
    if (want > 1) {
        int available = isim_available_cpus();
        want = MIN(want, MIN(available, MOST));
        sigset_t all, was;
        sigfillset(&all);
        pthread_sigmask(SIG_SETMASK, &all, &was);              /* signals are for the threads that know the app */
        while (n < want - 1 && !pthread_create(&more[n], NULL, glass_rows, j)) n++;
        pthread_sigmask(SIG_SETMASK, &was, NULL);
    }
    glass_rows(j);
    while (n) pthread_join(more[--n], NULL);
}
/* A control that is only partly on glass, or on glass that fades, is between two materials with a different grid and spread.
   Draw both over the same page and mix them. (x, y, w, h): all that the clip lets them change, on the surface. */
static int glass_between(int n, const double *shapes, const double *tints, const int *pressed, double spacing, int flags,
                         struct glass_nest nest, cairo_surface_t *tgt, int x, int y, int w, int h) {
    /* One copy of the affected pixels, bounded to 64 MiB on very large
       targets. The caller can draw the nearer state without a copy. */
    if (w <= 0 || h <= 0 || w > 16 * 1024 * 1024 / h) return 0;
    if (x < 0 || y < 0 || x > cairo_image_surface_get_width(tgt) - w || y > cairo_image_surface_get_height(tgt) - h) return 0;
    cairo_surface_flush(tgt);
    int stride = cairo_image_surface_get_stride(tgt) / 4;
    unsigned char *data = cairo_image_surface_get_data(tgt);
    if (!data || stride <= 0) return 0;
    size_t row = (size_t)w * sizeof(uint32_t);
    uint32_t *page = malloc(row * h);
    if (!page) return 0;
    uint32_t *px = (uint32_t *)data + (size_t)y * stride + x;
    for (int j = 0; j < h; j++) memcpy(page + (size_t)j * w, px + (size_t)j * stride, row);
    uint32_t part = (uint32_t)lround(256 * nest.all);
    free(glass_past.at); glass_past.at = NULL;
    glass_shapes(n, shapes, tints, pressed, spacing, flags, &(struct glass_nest){ 0 });
    struct glass_past past = glass_past;
    glass_past.at = NULL;
    cairo_surface_flush(tgt);
    /* Restore the backdrop while keeping the plain draw in its place. */
    for (int j = 0; j < h; j++) {
        uint32_t *saved = page + (size_t)j * w, *live = px + (size_t)j * stride;
        for (int i = 0; i < w; i++) {
            uint32_t original = saved[i];
            saved[i] = live[i];
            live[i] = original;
        }
    }
    cairo_surface_mark_dirty_rectangle(tgt, x, y, w, h);
    nest.all = 1;
    glass_shapes(n, shapes, tints, pressed, spacing, flags, &nest);
    cairo_surface_flush(tgt);
    for (int j = 0; j < h; j++) {
        const uint32_t *from = page + (size_t)j * w;
        uint32_t *to = px + (size_t)j * stride;
        for (int i = 0; i < w; i++) {
            uint32_t a = from[i], b = to[i];
            uint32_t even = (a & 0xff00ff) * (256 - part) + (b & 0xff00ff) * part + 0x800080;
            uint32_t odd = (a >> 8 & 0xff00ff) * (256 - part) + (b >> 8 & 0xff00ff) * part + 0x800080;
            to[i] = (even >> 8 & 0xff00ff) | (odd & 0xff00ff00);
        }
    }
    cairo_surface_mark_dirty_rectangle(tgt, x, y, w, h);
    if (past.at && glass_past.at) for (size_t i = 0; i < (size_t)past.w * past.h * 3; i++)
        glass_past.at[i] += (float)((256 - part) / 256. * (past.at[i] - glass_past.at[i]));
    free(past.at);
    free(page);
    return 1;
}
/* Estimate the affected area on both axes. The shadow uses the geometric
   mean of their scales, so measuring only one can leave a visible seam. */
static double glass_max_scale(const cairo_matrix_t *m) {
    return fmax(hypot(m->xx, m->yx), hypot(m->xy, m->yy));
}
/* Three blur boxes of radius 5, a drop of 3 and a fixed allowance
   in device pixels for rounding and the blur grid. */
static double glass_path_pad(double scale) { return 18 * scale + 8; }
/* The path fallback blurs its own shadow. Clipping either the mask or
   the shadow before blurring leaves a seam inside a dirty rectangle.
   Stage only the panes and their sampling margin. Return -1 for a miss,
   0 to draw directly and 1 to composite through the original clip. */
static int glass_path_stage(int n, const double *shapes, cairo_surface_t *tgt, const cairo_matrix_t *m, cairo_rectangle_t *box) {
    cairo_surface_t *group = cairo_get_group_target(cr), *under = cairo_surface_get_user_data(group, &under_key);
    if (glass_seen && glass_seen->group == group && under == cairo_get_target(cr)
        && cairo_surface_get_type(under) == CAIRO_SURFACE_TYPE_IMAGE && cairo_image_surface_get_format(under) == CAIRO_FORMAT_ARGB32)
        tgt = under;
    int sw = cairo_image_surface_get_width(tgt), sh = cairo_image_surface_get_height(tgt);
    double l, t, r, b, ox, oy;
    cairo_save(cr);
    cairo_identity_matrix(cr);
    int simple = wide_area(1, &l, &t, &r, &b);
    if (!simple) cairo_clip_extents(cr, &l, &t, &r, &b);
    cairo_restore(cr);
    if (r <= l || b <= t) return -1;
    if (simple && r - l >= sw && b - t >= sh) return 0;
    double x0 = INFINITY, y0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY;
    for (int i = 0; i < n; i++) {
        const double *q = shapes + (size_t)5 * i;
        if (!(q[2] > 0 && q[3] > 0)) continue;
        double d[4]; device_box(q[0], q[1], q[2], q[3], d);
        x0 = fmin(x0, d[0]); y0 = fmin(y0, d[1]); x1 = fmax(x1, d[2]); y1 = fmax(y1, d[3]);
    }
    double pad = glass_path_pad(glass_max_scale(m));
    cairo_surface_get_device_offset(tgt, &ox, &oy);
    x0 = fmax(0, floor(x0 + ox - pad)) - ox; y0 = fmax(0, floor(y0 + oy - pad)) - oy;
    x1 = fmin(sw, ceil(x1 + ox + pad)) - ox; y1 = fmin(sh, ceil(y1 + oy + pad)) - oy;
    if (!(x1 > l && y1 > t && x0 < r && y0 < b)) return -1;
    if (simple && l <= x0 && t <= y0 && r >= x1 && b >= y1) return 0;
    /* Keep the target origin for Cairo's gradient rounding. Only copy
       and paint the affected region and cap the group at 32 MiB. */
    if ((x1 + ox) * (y1 + oy) > 8 * 1024 * 1024) return 0;
    *box = (cairo_rectangle_t){x0, y0, x1 - x0, y1 - y0};
    /* Resetting the clip cannot expand an existing cropped group. */
    cairo_surface_t *stage = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (int)(x1 + ox), (int)(y1 + oy));
    cairo_surface_set_device_offset(stage, ox, oy);
    if (under && cairo_surface_set_user_data(stage, &under_key, under, NULL)) {
        cairo_surface_destroy(stage);
        return 0;
    }
    cairo_t *c = cairo_create(stage);
    cairo_surface_destroy(stage);
    if (cairo_status(c)) { cairo_destroy(c); return 0; }
    cairo_set_operator(c, cairo_get_operator(cr));
    cairo_set_antialias(c, cairo_get_antialias(cr));
    cairo_set_tolerance(c, cairo_get_tolerance(cr));
    thread_cr = c;
    cairo_rectangle(cr, x0, y0, box->width, box->height); cairo_clip(cr);
    cairo_save(cr);
    cairo_set_source_surface(cr, tgt, 0, 0);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_paint(cr);
    if (group != tgt) backdrop_group(cr, group, glass_seen);
    cairo_restore(cr);
    cairo_set_matrix(cr, m);
    return 1;
}
/* `given`: draw all or nothing of that nested look. NULL: find out what is behind. */
static void glass_shapes(int n, const double *shapes, const double *tints, const int *pressed, double spacing, int flags, const struct glass_nest *given) {
    cairo_matrix_t m; cairo_get_matrix(cr, &m);
    cairo_surface_t *group = cairo_get_group_target(cr), *tgt = group;
    if ((fabs(m.xy) > 1e-6 || fabs(m.yx) > 1e-6 || m.xx < 0) && cairo_surface_get_type(tgt) == CAIRO_SURFACE_TYPE_IMAGE
        && cairo_image_surface_get_format(tgt) == CAIRO_FORMAT_ARGB32 && glass_turned(n, shapes, tints, pressed, spacing, flags, &m, tgt)) return;
    if (fabs(m.xy) > 1e-6 || fabs(m.yx) > 1e-6 || m.xx <= 0 || m.yy <= 0 ||
        cairo_surface_get_type(tgt) != CAIRO_SURFACE_TYPE_IMAGE || cairo_image_surface_get_format(tgt) != CAIRO_FORMAT_ARGB32) {
        cairo_rectangle_t box;
        cairo_t *saved = thread_cr;
        int staged = !(flags & 4) && cairo_surface_get_type(tgt) == CAIRO_SURFACE_TYPE_IMAGE &&
            cairo_image_surface_get_format(tgt) == CAIRO_FORMAT_ARGB32 ? glass_path_stage(n, shapes, tgt, &m, &box) : 0;
        if (staged < 0) return;
        for (int i = 0; i < n; i++) {
            const double *q = shapes + (size_t)5 * i;
            if (q[2] > 0 && q[3] > 0) glass_path(q[0], q[1], q[2], q[3], q[4],
                tints ? tints + (size_t)4 * i : NULL, flags | (pressed && pressed[i] ? 8 : 0));
        }
        if (staged) {
            cairo_t *stage = thread_cr;
            thread_cr = saved;
            if (cairo_status(stage) || cairo_surface_status(cairo_get_target(stage))) {
                cairo_destroy(stage);
                return;
            }
            cairo_save(cr);
            cairo_identity_matrix(cr);
            cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
            cairo_set_source_surface(cr, cairo_get_target(stage), 0, 0);
            cairo_new_path(cr);
            cairo_rectangle(cr, box.x, box.y, box.width, box.height);
            cairo_fill(cr);
            cairo_restore(cr);
            cairo_destroy(stage);
        }
        return;
    }

    tgt = backdrop_source(group, glass_seen);
    int dark = flags & 1, clear = flags & 2, shadow = !(flags & 4), lens = flags & 16;
    double sc = sqrt(m.xx * m.yy), ox, oy, lift = 1, opacity = 1, shrink = 0;
    if (lens) {
        lift = clamp01(spacing); spacing = 0;
        if (!lift) return;
        opacity = fmin(1, 3 * lift);
        shrink = 1 - 1 / (1 + .14 * lift);        /* towards the center, as a fraction of the distance to it */
    }
    cairo_surface_get_device_offset(tgt, &ox, &oy);
    int sw = cairo_image_surface_get_width(tgt), sh = cairo_image_surface_get_height(tgt);
    if (sw <= 0 || sh <= 0 || !isfinite(sc) || sc <= 0) return;
    /* A pushed group is only as big as the current clip. Use the original
       canvas for limits so clipping cannot change scale or merge distance. */
    cairo_surface_t *canvas = cairo_get_target(cr);
    double extent = cairo_surface_get_type(canvas) == CAIRO_SURFACE_TYPE_IMAGE
        ? fmax(cairo_image_surface_get_width(canvas), cairo_image_surface_get_height(canvas)) : 32767;
    sc = fmin(sc, extent);
    struct glass_shape *shapes_px = calloc((size_t)n, sizeof *shapes_px);
    if (!shapes_px) return;
    int count = 0;
    double bx0 = INFINITY, by0 = INFINITY, bx1 = -INFINITY, by1 = -INFINITY;
    double max_blur = 0, max_bent = 0, max_bend = 0, max_gather = 0, max_soft = 0, drop = 0;
    for (int i = 0; i < n; i++) {
        const double *q = shapes + (size_t)5 * i;
        if (!(q[2] > 0 && q[3] > 0)) continue;
        double x = m.xx * q[0] + m.x0 + ox, y = m.yy * q[1] + m.y0 + oy;
        double w = m.xx * q[2], h = m.yy * q[3];
        if (!isfinite(x + w) || !isfinite(y + h)) continue;
        struct glass_shape *s = &shapes_px[count++];
        double half = fmin(w, h) * .5, r = fmin(fmax(0, q[4]) * sc, half);
        s->top = y; s->cx = x + .5 * w; s->cy = y + .5 * h;
        s->radius = r; s->hx = .5 * w - r; s->hy = .5 * h - r;
        s->along[0] = fmin(r, 2 * s->hx); s->along[1] = fmin(r, 2 * s->hy);
        s->reach = fmin(1.528 * r, half);
        s->wave = (s->reach - r) * (1.528 / .528);
        if (s->reach > r) s->bow = 2 + 1.22 * (M_LN2 / -log(1 - (1 - M_SQRT1_2) * r / s->reach) - 2);      /* 3.54 with room for all of it */

        double size = fmin(q[2], q[3]);
        if (!clear) glass_tones(s, size, dark);
        s->large = clamp01((size - 66) / 45); s->big = clamp01((size - 60) / 45);
        s->turn = clear ? 0 : .82 * clamp01((size - 66) / 12);         /* the phone: 0 at 62 points, .78 at 78, .82 at 90 and 151 */
        s->centred = clear ? 0 : clamp01((size - 66) / 23);     /* the phone: 0 at 56 points, 1 at 89 and 150 */
        s->panel = clamp01((size - 160) / 120);
        s->wall = .55 * clamp01((size - 100) / 50);
        s->sides = clamp01((size - 89) / 36);
        /* A control's faint shadow falls 8 points below it, with a spread
           of about 2.7 points. The spread and density grow together from
           64 to 160 points. Clear glass casts no shadow. */
        double rise = clamp01((size - 64) / 96), reach = 8;
        rise += s->large * (clamp01((size - 66) / 94) - rise);
        s->shade = clear ? 0 : .011 + (dark ? .169 : .109) * rise + .0008 * (1 - s->large);
        s->soft = (2 + 15 * rise + .7 * (1 - s->large)) * sc;
        if (lens) { rise = clamp01((size - 66) / 85); s->shade = (.018 + .087 * pow(rise, .6)) * (dark ? 1.48 : 1); s->soft = .8 * (5 + 10 * rise) * sc; reach = 3 + 5 * rise; }
        s->inv_soft = s->soft > 0 ? 1 / (M_SQRT2 * s->soft) : 0; max_soft = fmax(max_soft, 2.7 * s->soft); drop = fmax(drop, reach);
        s->band = fmin(20, (clear ? .36 : .25) * size) * sc;
        s->bend = fmin(60, (clear ? .65 : .5) * size) * sc;
        if (lens) { s->band = .2 * size * sc; s->bend = .22 * lift * size * sc; }
        /* A large pane also bends in what lies outside it, faintly and from far wider: its colour, and in dark mode its
           brightness. The phone has this at 151 points and not up to 78; it is taken to come in with the blur. */
        if (!clear && !lens && size > 66) {
            /* The outer lens reaches full colour strength with the large
               spread at 150 pt. Luma settles sooner, which matters where
               a bright stripe crosses a dark one. */
            double rise = clamp01((size - 89) / 50);
            s->beside = .43 * s->centred + .57 * rise;
            s->dispersion = .57 * (rise - clamp01((size - 89) / (150 - 89)));
            s->outer = fmin(52, .346 * size) * sc;
            s->gather = fmin(53, .35 * size) * sc;
        }
        max_gather = fmax(max_gather, s->gather);
        s->inner = dmax(s->band, 9 * sc);
        s->edge_lim = dmax(dmax(s->inner, s->outer), .5);
        s->pressed = (flags & 8) || (pressed && pressed[i]);
        if (tints && tints[(size_t)4 * i + 3] > 0) {
            s->tint = tints + (size_t)4 * i;
            s->tinted = clamp01(s->tint[3]);
            glass_tint_partner(s, dark, clear);
        }
        s->dim = clear || lens ? 0 : .0175;      /* a tint sees it too, by how light the glass is there */
        max_bent = fmax(max_bent, s->centred);
        max_blur = fmax(max_blur, glass_diffusion(size));
        max_bend = fmax(max_bend, s->bend + .5 * shrink * fmax(w, h));
        bx0 = fmin(bx0, x); by0 = fmin(by0, y); bx1 = fmax(bx1, x + w); by1 = fmax(by1, y + h);
    }
    if (!count) { free(shapes_px); return; }
    /* Limit the blend radius before multiplying to avoid inf/inf. */
    double k = isfinite(spacing) ? fmin(fmax(0, spacing), extent / (2 * sc)) * (2 * sc) : 0;
    for (int i = 0; k > 0 && i < count; i++) shapes_px[i].join = glass_join_reach(shapes_px, i, k);
    double pad = 2 * sc + (shadow && (!clear || lens) ? drop * sc + max_soft : 0) + k / 2, limit = pad + 2;
    double left, top, right, bottom;
    cairo_save(cr);
    cairo_identity_matrix(cr);
    cairo_clip_extents(cr, &left, &top, &right, &bottom);
    cairo_rectangle_list_t *clip = cairo_copy_clip_rectangle_list(cr);
    int simple = clip->status == CAIRO_STATUS_SUCCESS && clip->num_rectangles == 1;
    cairo_rectangle_list_destroy(clip);
    cairo_restore(cr);
    /* Keep the clip, distance field and source footprint separate. A
       partial redraw must give the same result anywhere inside its clip. */
    double xmin = floor(fmax(0, bx0 - pad)), ymin = floor(fmax(0, by0 - pad));
    double xmax = ceil(fmin(sw, bx1 + pad)), ymax = ceil(fmin(sh, by1 + pad));
    left = fmax(xmin, left + ox); top = fmax(ymin, top + oy);
    right = fmin(xmax, right + ox); bottom = fmin(ymax, bottom + oy);
    if (right <= left || bottom <= top) { free(shapes_px); return; }
    int cx0 = (int)floor(left), cy0 = (int)floor(top), cx1 = (int)ceil(right), cy1 = (int)ceil(bottom);

    /* Evaluate the shape beyond the surface too. Normals need one sample
       on either side, shadows one per row at the drop offset. For a very
       thin clip, skip the unused gap between these two sets of rows. */
    int w = cx1 - cx0, h = cy1 - cy0;
    struct glass_nest nest = given ? *given : lens ? (struct glass_nest){ 0 } : glass_backing(shapes, n);
    if (!given && nest.all > 0 && nest.all < 1) {
        /* Both passes sample the same backdrop but mix their results in group coordinates. */
        double gx, gy;
        cairo_surface_get_device_offset(group, &gx, &gy);
        if (glass_between(n, shapes, tints, pressed, spacing, flags, nest, group, cx0 + (int)lround(gx - ox), cy0 + (int)lround(gy - oy), w, h)) {
            free(shapes_px);
            return;
        }
        if (nest.all < .5) nest = (struct glass_nest){ 0 };
        else nest.all = 1;
    }
    int offset = shadow ? (int)lround(drop * sc) : 0;
    int above = MAX(1, MIN(offset, h + 1));
    int W = w + 4, H = h + above + 1;                         /* two at each end: every second pixel may look one further */

    cairo_surface_flush(tgt);
    uint32_t *px = (uint32_t *)cairo_image_surface_get_data(tgt);
    int stride = cairo_image_surface_get_stride(tgt) / 4;
    uint32_t *blur = NULL, *focus = NULL;
    struct glass_wide wide = { 0 };
    struct glass_around around = { 0 };
    float *d = malloc(sizeof *d * (size_t)W * H);
    int *near = count > 1 ? malloc(sizeof *near * (size_t)W * H) : NULL;
    if (!px || !d || (count > 1 && !near)) goto finish;

    /* Evaluate the SDF before blurring so shadow-only clips skip the blur
       and single-shape glass tightens the blur footprint. Cache 1D dx
       (capped at <= 2 MiB) and hoist dy per row. */
    double contact = dmax(1.4 * sc, .5 * sc + .83), contact_lim = dmax(.5, contact) + 2;
    double shadow_lim = shadow && (!clear || lens) ? dmax(max_soft, contact_lim) : contact_lim;
    double lim_k = count == 1 ? limit : limit + k;
    double *dx_all = (size_t)count <= 262144u / (size_t)W ? malloc(sizeof *dx_all * (size_t)count * (size_t)W) : NULL;
    for (int i = 0; dx_all && i < count; i++) {
        const struct glass_shape *s = &shapes_px[i];
        double *dxr = dx_all + (size_t)i * W;
        for (int x = 0; x < W; x++) dxr[x] = fabs((cx0 + x - 1.5) - s->cx) - s->hx;
    }

    /* A circular smooth minimum joins nearby shapes. The closest
       original shape supplies the tint and interaction state. */
    double lined = shadow ? .5 * sc + .83 : 0;          /* the line outside shows the blurred backdrop too */
    float seen_lim = (float)dmax(.71, lined);
    struct glass_sdf_job sjob = {
        .shapes_px = shapes_px, .dx_all = dx_all, .d = d, .near = near,
        .count = count, .w = w, .h = h, .W = W, .H = H, .above = above, .offset = offset,
        .cx0 = cx0, .cy0 = cy0, .shadow = shadow, .clear = clear, .lens = lens,
        .limit = limit, .shadow_lim = shadow_lim, .contact_lim = contact_lim,
        .lim_k = lim_k, .k = k, .max_soft = max_soft, .seen_lim = seen_lim,
        .next = 0, .gx0 = w, .gy0 = h, .gx1 = -1, .gy1 = -1
    };
    glass_sdf_run(&sjob);
    int gx0 = atomic_load(&sjob.gx0), gy0 = atomic_load(&sjob.gy0);
    int gx1 = atomic_load(&sjob.gx1), gy1 = atomic_load(&sjob.gy1);
    free(dx_all);
    /* No worker could allocate the per-row geometry. Do not read an unfilled distance map. */
    if (atomic_load(&sjob.next) < H) goto finish;

    struct glass_style gs = glass_style();
    if (lens) { gs.reduce = 0; gs.tint = fmin(.5, gs.tint); }      /* it covers the labels: keep them readable */
    /* Clear glass normally shows the backdrop at half its resolution.
       Within another pane, both styles show a narrow image and a wider
       glow. About a quarter of the local contrast survives. */
    int nested = nest.all > 0 && !gs.reduce;
    int first_pass = given && !given->all;
    int single = k == 0 || count == 1;
    double sigma_pt = nested ? 2 * 1.169 : clear ? .28 : .4714 + 1.8667 * max_blur;
    /* On a regular pane at 3x, stripes resolve four-pixel cells at 128 pt
       and six at 135 pt. Ease into the two-point grid between them so the
       per-pixel blur at 1x and the cell rounding at higher scales can use
       their intermediate spreads. Keep the tone ramp independent. */
    if (!nested && !clear && !lens && single) {
        double start = glass_diffusion(128), end = glass_diffusion(135);
        double t = clamp01((max_blur - start) / (end - start));
        sigma_pt += t * (2 * 1.169 - sigma_pt);
    }
    double sigma_px = sigma_pt * sc * (.6 + .8 * gs.tint);
    int cells = (clear && !nested) || lens ? 0 : (int)lround(sigma_px / 1.169);
    if (nested) cells = MIN(64, MAX(3, cells));         /* also filter at live preview scale */
    else if (cells < 3) cells = 0;
    int ds = cells ? cells : sigma_px >= 3.5 || (clear && sc >= 2) ? 2 : 1, rx0 = 0, ry0 = 0, bW = 0, bH = 0;
    /* The broad image is tighter in dark mode. Three radius-r
       box blurs give a spread of about r + .5 cells. */
    double spread = dark ? 15 : 21;
    int soft = nested ? MAX(1, (int)lround(spread * sc / ds - .5)) : 0;
    if (gx0 <= gx1) {
        /* Allow for all three passes and bilinear taps beyond the maximum
           displacement. Align the downsample grid to the surface, not the clip. */
        double margin = ceil(sigma_px * 3) + (2 + 3 * soft) * ds;
        /* A lens samples outwards even without a shadow. Bound its source by the displacement
           and the surface, independently of the destination's padding. */
        if (lens) { xmin = ymin = 0; xmax = sw; ymax = sh; }
        double far = dmax(max_bend, max_gather);
        if (max_gather > 0) {
            xmin = dmin(xmin, dmax(0, floor(bx0 - max_gather))); ymin = dmin(ymin, dmax(0, floor(by0 - max_gather)));
            xmax = dmax(xmax, dmin(sw, ceil(bx1 + max_gather))); ymax = dmax(ymax, dmin(sh, ceil(by1 + max_gather)));
        }
        int inward = !lens && !(max_gather > 0) && count == 1 && max_bend <= .5 * (bx1 - bx0) && max_bend <= .5 * (by1 - by0);
        rx0 = (int)dmax(0, floor(dmax(inward ? dmax(xmin, floor(bx0 - 1)) : xmin, (cx0 + gx0 - (ds > 2)) - far) - margin));
        ry0 = (int)dmax(0, floor(dmax(inward ? dmax(ymin, floor(by0 - 1)) : ymin, (cy0 + gy0) - far) - margin));
        int rx1 = (int)dmin(sw, ceil(dmin(inward ? dmin(xmax, ceil(bx1 + 1)) : xmax, (cx0 + gx1 + 1 + (ds > 2)) + far) + margin));
        int ry1 = (int)dmin(sh, ceil(dmin(inward ? dmin(ymax, ceil(by1 + 1)) : ymax, (cy0 + gy1 + 1) + far) + margin));
        if (ds > 1) {       /* its pixels are counted from the corner of the screen, also in a group */
            int gx = rx0 - (int)lround(ox), gy = ry0 - (int)lround(oy);
            rx0 -= (gx % ds + ds) % ds; ry0 -= (gy % ds + ds) % ds;
        }
        /* The layer reads every output row. Edge lighting also samples
           the whole outer cell and a bilinear neighbour on each side. */
        int l = MIN(cx0, rx0), t = MIN(cy0, ry0), r = MAX(cx1, rx1), b = MAX(cy1, ry1);
        double reach = 0;
        if (!clear && !gs.reduce) {
            for (int i = 0; i < count; i++)
                reach = dmax(reach, .5 * (dmin(shapes_px[i].hx, shapes_px[i].hy) + shapes_px[i].radius));
            reach += 8 * sc;
            double pad = reach + dmax(1, 8 * sc) + 2;
            l = MIN(l, (int)dmax(0, floor(cx0 + gx0 - pad))); t = MIN(t, (int)dmax(0, floor(cy0 + gy0 - pad)));
            r = MAX(r, (int)dmin(sw, ceil(cx0 + gx1 + pad))); b = MAX(b, (int)dmin(sh, ceil(cy0 + gy1 + pad)));
        }
        if (!backdrop_read(tgt, glass_seen, l, t, r, b)) goto finish;
        int rW = rx1 - rx0, rH = ry1 - ry0;
        bW = (rW + ds - 1) / ds; bH = (rH + ds - 1) / ds;
        blur = cells ? glass_cells(px, stride, rx0, ry0, rx1, ry1, ds, bW, bH) : malloc(sizeof *blur * (size_t)bW * bH);
        if (!blur) goto finish;
        double sig_ds = sigma_px / ds;
        int radii[3] = { 0 };
        if (!cells && sig_ds >= .7) box_radii(radii, sig_ds * sig_ds - (ds == 2 ? .30 : 0));
        /* Both spreads belong to the backdrop. Each shape applies its tint afterwards. */
        if (!lens && ds == 1 && max_bent > 0 && radii[0] == 1 && radii[2] == 1)
            focus = glass_spreads(blur, px + (size_t)ry0 * stride + rx0, stride, bW, bH, max_bent);
        if (ds == 1 && !focus) {
            for (int y = 0; y < rH; y++)
                memcpy(blur + (size_t)y * bW, px + (size_t)(ry0 + y) * stride + rx0, sizeof *blur * (size_t)bW);
        } else if (ds == 2) {
            for (int y = 0; y < bH; y++) {
                int sy0 = ry0 + y * 2, sy1 = sy0 + 1 < ry1 ? sy0 + 1 : sy0;
                const uint32_t *r0 = px + (size_t)MAX(0, sy0) * stride, *r1 = px + (size_t)sy1 * stride;
                uint32_t *dst = blur + (size_t)y * bW;
                for (int x = 0; x < bW; x++) {
                    int x0 = rx0 + x * 2, x1 = x0 + 1 < rx1 ? x0 + 1 : x0;
                    x0 = MAX(0, x0);
                    uint32_t p00 = r0[x0], p10 = r0[x1], p01 = r1[x0], p11 = r1[x1];
                    uint32_t lo = ((p00 & 0x00ff00ffu) + (p10 & 0x00ff00ffu) + (p01 & 0x00ff00ffu) + (p11 & 0x00ff00ffu) + 0x00020002u) >> 2;
                    uint32_t hi = (((p00 >> 8) & 0x00ff00ffu) + ((p10 >> 8) & 0x00ff00ffu) + ((p01 >> 8) & 0x00ff00ffu) + ((p11 >> 8) & 0x00ff00ffu) + 0x00020002u) >> 2;
                    dst[x] = (lo & 0x00ff00ffu) | ((hi & 0x00ff00ffu) << 8);
                }
            }
        }
        if (soft) glass_scatter(blur, bW, bH, rx0 - ox, ry0 - oy, ds, soft, &nest, clear);
        if (radii[0] && !focus) {
            double bend = lens ? 0 : (dark ? .16 : -.154) * max_bent;
            if (bend != 0) glass_bend(blur, (size_t)bW * bH, bend, 0);
            for (int pass = 0; pass < 3; pass++) if (radii[pass]) {
                box_blur_pass(blur, bW, bH, bW, radii[pass], 1);
                box_blur_pass(blur, bW, bH, bW, radii[pass], 0);
            }
            if (bend != 0) glass_bend(blur, (size_t)bW * bH, bend, 1);
        }
        if (reach > 0)
            around = glass_around_grid(px, stride, sw, sh, ox, oy, cx0 + gx0 - reach, cy0 + gy0 - reach, cx0 + gx1 + reach, cy0 + gy1 + reach, sc);
        /* The plain pass of a mixed draw sees only the group's own gradients. */
        wide = glass_backdrop_wide(tgt, rx0, ry0, rW, rH, sc, first_pass);
    } else if (!backdrop_read(tgt, glass_seen, cx0, cy0, cx1, cy1)) goto finish;
    pthread_once(&p3_once, p3_tables);
    if (shadow) pthread_once(&shadow_once, shadow_table);
    float *past = !lens ? calloc((size_t)((w + 3) >> 2) * ((h + 3) >> 2), 3 * sizeof *past) : NULL;
    if (past) {
        free(glass_past.at);
        glass_past.at = past; glass_past.step = 4; glass_past.x = cx0 - ox; glass_past.y = cy0 - oy; glass_past.w = (w + 3) >> 2; glass_past.h = (h + 3) >> 2;
    }

    /* Only update in place when reading from the destination itself.
       Otherwise paint just the affected pixels through the original clip,
       including any fractional coverage at its edges. */
    cairo_surface_t *layer = NULL;
    uint32_t *out = px + (size_t)cy0 * stride + cx0;
    int pitch = stride;
    if (!simple || group != tgt) {
        layer = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
        if (cairo_surface_status(layer) != CAIRO_STATUS_SUCCESS) {
            cairo_surface_destroy(layer);
            goto finish;
        }
        out = (uint32_t *)cairo_image_surface_get_data(layer);
        pitch = cairo_image_surface_get_stride(layer) / 4;
    }
    double inv = 1 / sc, sampling = 1. / ds;
    double more = dmax(0, gs.tint - .5), amount = dmin(1, clear ? .5 + gs.tint : 2 * gs.tint);
    double mix = clear || dark ? 1.1 * more : 0, min_alpha = dmax(clear ? .30 : .70, gs.reduce ? .92 : 0);
    int reduce = gs.reduce;
    /* In smooth areas of the pane we estimate every second pixel from its neighbours.
       They are always the same ones on the surface, so a clip needs one more pixel at its ends. */
    double from = 9 * sc;                                     /* no light of the edge is left there */
    int half = ds > 2 && !lens, odd = (cx0 - (int)lround(ox)) & 1, first_x = half ? -odd : 0, end_x = w + (half && !((odd + w) & 1));
    struct glass_rows job = { .shapes_px = shapes_px, .px = px, .out = out, .blur = blur, .focus = focus, .d = d, .near = near, .past = past, .wide = wide, .around = around, .gs = gs,
        .stride = stride, .pitch = pitch, .w = w, .h = h, .W = W, .above = above, .offset = offset, .cx0 = cx0,
        .cy0 = cy0, .rx0 = rx0, .ry0 = ry0, .sw = sw, .sh = sh, .bW = bW, .bH = bH, .ds = ds,
        .dark = dark, .clear = clear, .shadow = shadow, .lens = lens, .single = single, .reduce = reduce, .half = half, .odd = odd,
        .first_x = first_x, .end_x = end_x, .layer = layer != NULL,
        .sc = sc, .inv = inv, .sampling = sampling, .lift = lift, .opacity = opacity, .shrink = shrink, .drop = drop,
        .max_soft = max_soft, .contact = contact, .lined = lined, .more = more, .amount = amount, .mix = mix, .min_alpha = min_alpha,
        .from = from };
    if (shadow && !clear && nest.all > 0) {
        job.backing = (struct glass_shadow_base){ .history = pane_history_current(), .nest = &nest, .x0 = cx0 - ox, .y0 = cy0 - oy };
        for (int i = 0; i < nest.n; i++) job.backing.past[i] = glass_past_of(nest.at[i].on);
    }
    glass_run(&job);
    if (layer) {
        cairo_surface_mark_dirty(layer);
        cairo_save(cr);
        cairo_identity_matrix(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
        cairo_set_source_surface(cr, layer, cx0 - ox, cy0 - oy);
        cairo_new_path(cr);
        cairo_rectangle(cr, cx0 - ox, cy0 - oy, cx1 - cx0, cy1 - cy0);
        cairo_fill(cr);
        cairo_restore(cr);
        cairo_surface_destroy(layer);
    } else cairo_surface_mark_dirty_rectangle(tgt, cx0, cy0, cx1 - cx0, cy1 - cy0);
    /* In a two-pass draw the second pass supplies the coverage. */
    if (!first_pass && glass_seen && glass_seen->group == group) {
        cairo_surface_t *in = cairo_image_surface_create(CAIRO_FORMAT_A8, w, h);
        unsigned char *to = cairo_image_surface_get_data(in);
        int step = cairo_image_surface_get_stride(in);
        for (int y = 0; to && y < h; y++) for (int x = 0; x < w; x++) to[(size_t)y * step + x] = d[(size_t)(y + above) * W + 2 + x] < .5f ? 255 : 0;
        cairo_surface_mark_dirty(in);
        see_cover(glass_seen, in, cx0 - ox, cy0 - oy);
        cairo_surface_destroy(in);
    }
finish:
    free(d);
    free(near);
    free(blur); free(focus);
    free(wide.at);
    free(around.at);
    free(shapes_px);
}
ISIM_GUEST_ABI void isim_gfx_glass_shapes(int n, const double *shapes, const double *tints, const int *pressed, double spacing, int flags) {
    if (n <= 0 || !shapes || !cr) return;
    if (flags & 32) {                                         /* pills on glass, `spacing` how much of them is there */
        for (int i = 0; i < n; i++) { const double *q = shapes + (size_t)5 * i; glass_selection(q[0], q[1], q[2], q[3], q[4], flags & 1, spacing); }
        return;
    }
    double left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
    /* Cover the join and the maximum shadow pad (2 + 8 + 2.7 * 17).
       A lens uses spacing for lift, without extending the footprint. */
    double margin = 80;
    if (!(flags & 16) && isfinite(spacing)) margin = fmax(margin, 56 + spacing);
    for (int i = 0; i < n; i++) {
        const double *q = shapes + (size_t)5 * i;
        if (!(q[2] > 0 && q[3] > 0)) continue;
        margin = glass_backdrop_margin(margin, q[2], q[3]);
        left = fmin(left, q[0]); top = fmin(top, q[1]); right = fmax(right, q[0] + q[2]); bottom = fmax(bottom, q[1] + q[3]);
    }
    struct seen seen = { 0 };
    cairo_matrix_t m; cairo_get_matrix(cr, &m);
    if (right > left) {
        double scale = glass_max_scale(&m);
        double reach = fmax(margin * scale, glass_path_pad(scale));
        seen = sample_backdrop(left, top, right - left, bottom - top, reach, 1);
    }
    struct seen *outer = glass_seen;
    glass_seen = &seen;
    glass_shapes(n, shapes, tints, pressed, spacing, flags, NULL);
    glass_seen = outer;
    if (seen.group && !seen.cover && (fabs(m.xy) > 1e-6 || fabs(m.yx) > 1e-6 || m.xx <= 0 || m.yy <= 0) && !(flags & 16 && !(spacing > 0))) {
        cairo_new_path(cr);                                                   /* a turned view's shapes, before they merge */
        for (const double *q = shapes; q < shapes + 5 * (size_t)n; q += 5) if (q[2] > 0 && q[3] > 0) rounded_panel(q[0], q[1], q[2], q[3], q[4]);
        see_cover(&seen, NULL, 0, 0);
        cairo_new_path(cr);
    }
    see_own(&seen);
    if (flags & 16) return;                                                   /* a lens lies over the ink */
    struct glass_past drawn = glass_past;
    glass_past.at = NULL;
    if (!glass_begin_batch()) { free(drawn.at); return; }
    for (int i = 0; i < n; i++) {
        const double *q = shapes + 5 * (size_t)i;
        glass_ground_add(q[0], q[1], q[2], q[3], q[4], flags & 1, flags & 2);
    }
    /* one map for all of them; the last holds it, and the others are only looked at where it is not */
    if (glass_ground.on == cr && glass_ground.n && drawn.at) glass_ground.pane[glass_ground.n - 1].past = drawn; else free(drawn.at);
}
/* Tells that a view has drawn glass of its own over a box, for what is drawn on it (isim_host_on_glass, glass_past).
   beyond: how far each of nx by ny equal parts of the box is outside of 0...1 in blue, green and red, or NULL */
ISIM_GUEST_ABI void isim_gfx_glass_ground(double x, double y, double w, double h, int dark, const float *beyond, int nx, int ny);
ISIM_GUEST_ABI void isim_gfx_glass_ground(double x, double y, double w, double h, int dark, const float *beyond, int nx, int ny) {
    cairo_matrix_t m;
    if (!cr || !(w > 0 && h > 0)) return;
    if (!glass_begin_batch()) return;
    glass_ground_add(x, y, w, h, 0, dark, 0);
    cairo_get_matrix(cr, &m);
    if (!beyond || nx < 1 || ny < 1 || nx > 4096 || ny > 4096 || m.xy || m.yx || !(m.xx > 0 && m.yy > 0)) return;
    double step = w * m.xx / nx;
    if (fabs(h * m.yy / ny - step) > .02 * step) return;                       /* parts are square */
    size_t size = (size_t)nx * ny * 3 * sizeof *beyond;
    float *at = malloc(size);
    if (!at) return;
    memcpy(at, beyond, size);
    glass_ground.pane[glass_ground.n - 1].past = (struct glass_past){ at, x * m.xx + m.x0 + .5 * step - .5, y * m.yy + m.y0 + .5 * step - .5, step, nx, ny };
}
