/*
 * libisim_host paint: stroke styles (caps, joins, miter limit, dashes), fill rules and gradients
 * (linear, radial, conic) for the current cairo path. Used by isim's SwiftUI shapes, gradients and
 * Canvas, and by Core Graphics (line dashes/caps/joins, even-odd fill and clip).
 */
#define _GNU_SOURCE
#include "guest_abi.h"
#include "host_paint.h"
#include <cairo.h>
#include <math.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

cairo_t *isim_host_cairo(void);
void isim_host_wide_gradient(cairo_pattern_t *shown, cairo_pattern_t *beyond, int whole);

/* stroke style of the current graphics state: cap 0 butt, 1 round, 2 square; join 0 miter, 1 round, 2 bevel
   (Core Graphics' enum values); dash lengths in points (ndash 0 = solid) */
ISIM_GUEST_ABI void isim_path_set_line_style(int cap, int join, double miter, const double *dash, int ndash, double phase) {
    cairo_t *cr = isim_host_cairo();
    cairo_set_line_cap(cr, cap == 1 ? CAIRO_LINE_CAP_ROUND : cap == 2 ? CAIRO_LINE_CAP_SQUARE : CAIRO_LINE_CAP_BUTT);
    cairo_set_line_join(cr, join == 1 ? CAIRO_LINE_JOIN_ROUND : join == 2 ? CAIRO_LINE_JOIN_BEVEL : CAIRO_LINE_JOIN_MITER);
    cairo_set_miter_limit(cr, miter > 0 ? miter : 10);
    int ok = ndash > 0 && dash;
    for (int i = 0; ok && i < ndash; i++) if (dash[i] < 0) ok = 0;
    double sum = 0; for (int i = 0; ok && i < ndash; i++) sum += dash[i];
    if (ok && sum > 0) cairo_set_dash(cr, dash, ndash, phase); else cairo_set_dash(cr, NULL, 0, 0);
}

/* fill rule for fills and clips of the current graphics state: 0 nonzero winding, 1 even-odd */
ISIM_GUEST_ABI void isim_path_set_fill_rule(int even_odd) {
    cairo_set_fill_rule(isim_host_cairo(), even_odd ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING);
}

static void color_at(int n, const double *locs, const double *rgba, double t, double out[4]) {
    if (n <= 0) { out[0] = out[1] = out[2] = out[3] = 0; return; }
    if (t <= locs[0]) { for (int k = 0; k < 4; k++) out[k] = rgba[k]; return; }
    for (int i = 1; i < n; i++) {
        if (t <= locs[i]) {
            double span = locs[i] - locs[i - 1], f = span > 1e-12 ? (t - locs[i - 1]) / span : 1;
            for (int k = 0; k < 4; k++) out[k] = rgba[4 * (i - 1) + k] + (rgba[4 * i + k] - rgba[4 * (i - 1) + k]) * f;
            return;
        }
    }
    for (int k = 0; k < 4; k++) out[k] = rgba[4 * (n - 1) + k];
}

static int cmp_double(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

/* a conic sweep as a mesh of thin triangles around the center, reaching `radius` */
static void conic_patch(cairo_pattern_t *mesh, double cx, double cy, double radius, double a0, double a1, const double c0[4], const double c1[4]) {
    cairo_mesh_pattern_begin_patch(mesh);
    cairo_mesh_pattern_move_to(mesh, cx, cy);
    cairo_mesh_pattern_line_to(mesh, cx + radius * cos(a0), cy + radius * sin(a0));
    cairo_mesh_pattern_line_to(mesh, cx + radius * cos(a1), cy + radius * sin(a1));
    cairo_mesh_pattern_set_corner_color_rgba(mesh, 0, c0[0], c0[1], c0[2], c0[3]);
    cairo_mesh_pattern_set_corner_color_rgba(mesh, 1, c0[0], c0[1], c0[2], c0[3]);
    cairo_mesh_pattern_set_corner_color_rgba(mesh, 2, c1[0], c1[1], c1[2], c1[3]);
    cairo_mesh_pattern_set_corner_color_rgba(mesh, 3, c1[0], c1[1], c1[2], c1[3]);
    cairo_mesh_pattern_end_patch(mesh);
}

/* The current group can be as small as a damage rectangle. Get the
   complete device bounds from the underlying image, even in a group. */
static int gradient_canvas(cairo_t *cr, double *l, double *t, double *r, double *b) {
    cairo_surface_t *root = cairo_get_target(cr);
    if (cairo_surface_get_type(root) != CAIRO_SURFACE_TYPE_IMAGE) return 0;
    double sx, sy, ox, oy;
    cairo_surface_get_device_scale(root, &sx, &sy);
    cairo_surface_get_device_offset(root, &ox, &oy);
    if (sx != 1 || sy != 1 || !isfinite(ox) || !isfinite(oy) || ox != floor(ox) || oy != floor(oy)) return 0;
    *l = -ox; *t = -oy;
    *r = *l + cairo_image_surface_get_width(root);
    *b = *t + cairo_image_surface_get_height(root);
    return 1;
}

/* Check both ends because any pixel can start a damage tile. */
static int gradient_coordinates(double l, double t, double r, double b) {
    return l > -32768 && t > -32768 && r <= 32768 && b <= 32768 &&
           r > l && b > t && r - l < 32768 && b - t < 32768;
}
/* Each image, including one retained for glass, stays within 16 MiB. */
enum { GradientImagePixels = 4096 * 1024 };
static int gradient_fits(double l, double t, double r, double b) {
    return gradient_coordinates(l, t, r, b) && (r - l) * (b - t) <= GradientImagePixels;
}

static cairo_pattern_t *make_conic(cairo_t *cr, const double *geom, int n, const double *locs, const double *rgba, int extend, const cairo_matrix_t *toUser) {
    double cx = geom[0], cy = geom[1], a0 = geom[2], a1 = geom[3];
    if (a1 <= a0) a1 = a0 + 2 * M_PI;
    if (a1 - a0 > 2 * M_PI) a0 = a1 - 2 * M_PI;           /* only the last complete turn is drawn */
    /* Outside the sampler's limits even small redraws use the mesh.
       Use the same radius for each tile of a padded sweep. */
    double x0, y0, x1, y1, px0, py0, px1, py1;
    double l, t, r, b;
    if (extend == 1 && gradient_canvas(cr, &l, &t, &r, &b) && !gradient_fits(l, t, r, b)) {
        double x[] = {l, r, l, r}, y[] = {t, t, b, b};
        for (int i = 0; i < 4; ++i) cairo_device_to_user(cr, &x[i], &y[i]);
        x0 = fmin(fmin(x[0], x[1]), fmin(x[2], x[3]));
        y0 = fmin(fmin(y[0], y[1]), fmin(y[2], y[3]));
        x1 = fmax(fmax(x[0], x[1]), fmax(x[2], x[3]));
        y1 = fmax(fmax(y[0], y[1]), fmax(y[2], y[3]));
    } else cairo_clip_extents(cr, &x0, &y0, &x1, &y1);
    cairo_path_extents(cr, &px0, &py0, &px1, &py1);
    if (px1 > px0 && py1 > py0) { x0 = fmax(x0, px0 - 64); y0 = fmax(y0, py0 - 64); x1 = fmin(x1, px1 + 64); y1 = fmin(y1, py1 + 64); }
    double xs[4] = { x0, x1, x0, x1 }, ys[4] = { y0, y0, y1, y1 }, radius = 1;
    cairo_matrix_t inv = *toUser;
    if (cairo_matrix_invert(&inv) != CAIRO_STATUS_SUCCESS) cairo_matrix_init_identity(&inv);
    for (int i = 0; i < 4; i++) {
        double x = xs[i], y = ys[i];
        cairo_matrix_transform_point(&inv, &x, &y);
        radius = fmax(radius, hypot(x - cx, y - cy));
    }
    radius = radius * 1.02 + 2;
    cairo_pattern_t *mesh = cairo_pattern_create_mesh();
    /* breakpoints: about one per degree plus every stop location */
    int steps = (int)ceil((a1 - a0) / (M_PI / 180)); if (steps < 4) steps = 4;
    double *ts = malloc(sizeof *ts * (size_t)(steps + 1 + n));
    int m = 0;
    for (int i = 0; i <= steps; i++) ts[m++] = (double)i / steps;
    for (int i = 0; i < n; i++) if (locs[i] > 0 && locs[i] < 1) ts[m++] = locs[i];
    qsort(ts, (size_t)m, sizeof *ts, cmp_double);
    for (int i = 0; i + 1 < m; i++) {
        double t0 = ts[i], t1 = ts[i + 1];
        if (t1 - t0 < 1e-9) continue;
        double c0[4], c1[4];
        color_at(n, locs, rgba, t0 + 1e-9, c0); color_at(n, locs, rgba, t1 - 1e-9, c1);
        conic_patch(mesh, cx, cy, radius, a0 + (a1 - a0) * t0, a0 + (a1 - a0) * t1, c0, c1);
    }
    free(ts);
    double gap = a0 + 2 * M_PI - a1;
    if (extend && gap > 1e-6) {                            /* the missing sector: last color, then first color halfway */
        double cl[4], cf[4];
        color_at(n, locs, rgba, 1, cl); color_at(n, locs, rgba, 0, cf);
        int k = (int)ceil(gap / (M_PI / 8));
        for (int i = 0; i < k; i++) {
            double s0 = a1 + gap * i / k, s1 = a1 + gap * (i + 1) / k, mid = a1 + gap / 2;
            if (s1 <= mid) conic_patch(mesh, cx, cy, radius, s0, s1, cl, cl);
            else if (s0 >= mid) conic_patch(mesh, cx, cy, radius, s0, s1, cf, cf);
            else { conic_patch(mesh, cx, cy, radius, s0, mid, cl, cl); conic_patch(mesh, cx, cy, radius, mid, s1, cf, cf); }
        }
    }
    return mesh;
}

/* Small overshoots are common when connecting in-gamut stops in Oklab.
   They do not warrant a separate extended-colour plane under a fill. */
static int extended_channel(double c) { return c < -.01 || c > 1.01; }

/* The sampled linear path can retain small excursions in smooth ramps.
   For vector gradients only change quantisation for colours such as those
   retained under glass. An Oklab overshoot in one channel should not bias the rest.
   Keep ordinary sRGB, translucent stops and flat fills on their usual paths. */
enum ramp_range { OrdinaryRamp, SlightOvershoot, ExtendedRamp };
static enum ramp_range ramp_range(int n, const double *rgba, double *excursion) {
    enum ramp_range range = OrdinaryRamp;
    int varying = 0;
    int first[3];
    for (int i = 0; i < n; i++) {
        const double *c = rgba + 4 * i;
        if (c[3] != 1) return OrdinaryRamp;
        for (int k = 0; k < 3; k++) {
            if (!isfinite(c[k])) return OrdinaryRamp;
            double clipped = fmin(1, fmax(0, c[k]));
            *excursion = fmax(*excursion, fabs(c[k] - clipped));
            if (extended_channel(c[k])) range = ExtendedRamp;
            else if (range == OrdinaryRamp && fabs(c[k] - clipped) > .5 / 65535) range = SlightOvershoot;
            int level = (int)(clipped * 65535 + .5);
            if (!i) first[k] = level;
            else if (level != first[k]) varying = 1;
        }
    }
    return varying ? range : OrdinaryRamp;
}

/* Cairo already takes the high byte for conic meshes. Linear and radial gradients
   round 255 * c. This affine change at the stops makes that floor((65535 * c + .5) / 256)
   between stops, up to Cairo's own stop precision and clipping at 0 and 1. */
static double gradient_channel(double c) {
    return c + (c - .5) / 256;
}

/* A wide ramp may leave sRGB and return. A Display P3 surface rounds the
   interpolated colour there first. Convert the rounded channels back using
   D65 primaries and the sRGB transfer function shared by both spaces. */
static double ramp_linear(double x) {
    return fabs(x) <= .04045 ? x / 12.92 : copysign(pow((fabs(x) + .055) / 1.055, 2.4), x);
}
static double ramp_code(double x) {
    if (x <= 0) return 0;
    if (x >= 1) return 1;
    return x < .0031308 ? 12.92 * x : 1.055 * pow(x, 1 / 2.4) - .055;
}
static int high8(double c) {
    return (int)(65535 * fmin(1, fmax(0, c)) + .5) >> 8;
}
static const double from_p3[][3] = {
    { 1.224940176, -.224940176, 0 },
    { -.042056955, 1.042056955, 0 },
    { -.019637555, -.078636046, 1.098273601 }
};
static void ramp_to_p3(const double c[3], double p3[3]) {
    double r = ramp_linear(c[0]), g = ramp_linear(c[1]), b = ramp_linear(c[2]);
    p3[0] = .822461969 * r + .177538031 * g;
    p3[1] = .033194199 * r + .966805801 * g;
    p3[2] = .017082631 * r + .072397441 * g + .910519928 * b;
}

/* On a surface converted from Display P3, a single step in a strong
   component can push a weak sRGB channel below black. Clipping is not
   symmetric: the average displayed value need not be the nominal code.
   Average over the eight corners of the enclosing P3 cell, with the
   trilinear weights, to approximate dither without adding visible noise. */
static int ramp_average(const double *c, double out[3], const double *levels) {
    if (!levels && c[0] > .06 && c[1] > .06 && c[2] > .06) return 0;
    double p3[3], level[3][2], u[3], base[3], lo[3], inv[3];
    ramp_to_p3(c, p3);
    for (int k = 0; k < 3; k++) {
        if (levels && !(p3[k] >= 0 && p3[k] <= 1)) return 0;
        double p = levels ? p3[k] : fmin(1, fmax(0, p3[k]));
        double v = ramp_code(p) * 255, low = floor(v);
        u[k] = v - low;
        level[k][0] = levels ? levels[(int)low] : ramp_linear(low / 255);
        level[k][1] = levels ? levels[(int)low + 1] : ramp_linear((low + 1) / 255);
        if (levels) {
            if (!(c[k] >= 0 && c[k] <= 1)) return 0;
            /* The fractional position within the enclosing sRGB byte is
               the probability of rounding up. Linearize just that step. */
            base[k] = floor(255 * c[k]);
            lo[k] = levels[(int)base[k]];
            inv[k] = 1 / (levels[(int)base[k] + 1] - lo[k]);
        }
        out[k] = 0;
    }
    for (int i = 0; i < 8; i++) {
        int r = i & 1, g = i >> 1 & 1, b = i >> 2;
        double w = (r ? u[0] : 1 - u[0]) * (g ? u[1] : 1 - u[1]) * (b ? u[2] : 1 - u[2]);
        for (int k = 0; k < 3; k++) {
            const double *m = from_p3[k];
            double v = m[0] * level[0][r] + m[1] * level[1][g] + m[2] * level[2][b];
            /* At black, clipping biases the mean. Average the displayed
               colour first and then cap its correction at a single code.
               Inside the gamut integrate the one-step probability. */
            if (!levels || base[k] == 0) out[k] += w * ramp_code(v);
            else out[k] += w * fmin(1, fmax(0, (v - lo[k]) * inv[k]));
        }
    }
    if (levels) for (int k = 0; k < 3; k++)
        out[k] = base[k] == 0 ? fmin(1.0 / 255, out[k]) : (base[k] + out[k]) / 255;
    return 1;
}

static double smooth_unit(double x) {
    double t = fmin(1, fmax(0, x));
    return t * t * (3 - 2 * t);
}

/* Sample half a 256-entry texture step inward from an unpadded held end,
   walking across tightly subdivided stops while stopping before any hard
   stop (zero-width discontinuity) and bounding steep transitions. */
static void endpoint_sample(int side, int n, const double *locs, const double *rgba, double out[3]) {
    int end = side ? n - 1 : 0, dir = side ? -1 : 1, k = end;
    const double *c = rgba + 4 * end;
    double start = locs[end], step = .5 / 256;
    while (side ? k > 0 : k + 1 < n) {
        int m = k + dir;
        double dt = fabs(locs[m] - locs[k]);
        const double *a = rgba + 4 * k, *b = rgba + 4 * m;
        if (dt <= 1e-12) {
            if (a[0] != b[0] || a[1] != b[1] || a[2] != b[2]) break;
            k = m;
            continue;
        }
        if (fabs(locs[m] - start) >= step) {
            double u = (step - fabs(locs[k] - start)) / dt;
            for (int j = 0; j < 3; j++) {
                double shift = a[j] + (b[j] - a[j]) * u - c[j];
                out[j] = c[j] + fmax(-1. / 255, fmin(1. / 255, shift));
            }
            return;
        }
        k = m;
    }
    const double *a = rgba + 4 * k;
    for (int j = 0; j < 3; j++)
        out[j] = c[j] + fmax(-1. / 255, fmin(1. / 255, a[j] - c[j]));
}

/* A padded ramp repeats its two outside samples. The nearest display
   quantiser rounds while an intermediate fixed-point texture may truncate.
   A quarter of a level splits the error in the smooth part of the ramp.
   At a held end, average over the P3 cell before clipping to sRGB. */
static void padded_average(int kind, const double *geom, int n, const double *locs, const double *rgba,
                           double excursion, int vector, double *result) {
    int partial = kind == 2 && geom[3] > geom[2] && geom[3] - geom[2] < 2 * M_PI;
    int hold = kind != 2 || partial;
    int flat[2];
    for (int side = 0; side <= 1; side++) {
        int end = side ? n - 1 : 0;
        const double *c = rgba + 4 * end, *next = c + (side ? -4 : 4);
        flat[side] = c[0] == next[0] && c[1] == next[1] && c[2] == next[2];
    }
    /* Fade smoothly across small excursions so sub-code perceptual overshoots
       do not jump, and keep held-end P3 toe averaging active across the
       extended-ramp threshold while fading out the interior rounding bias. */
    double w_toe = smooth_unit(excursion / (.75 / 255));
    double w_mid = w_toe * (1 - smooth_unit((excursion - .006) / .004));
    for (int i = 0; i < n; i++) {
        const double *c = rgba + 4 * i;
        int side = (flat[0] && i <= 1) || (hold && i == 0) ? 0
                 : (flat[1] && i >= n - 2) || (hold && i == n - 1) ? 1 : -1;
        double sample[3] = { c[0], c[1], c[2] };
        if (side >= 0 && !flat[side] && !(kind == 1 && side == 0 && geom[2] > 0))
            endpoint_sample(side, n, locs, rgba, sample);
        double avg[3];
        int has_avg = side >= 0 && ramp_average(sample, avg, NULL);
        double p3[3];
        if (vector && side < 0 && w_mid > 0) ramp_to_p3(c, p3);
        for (int j = 0; j < 3; j++) {
            double v = c[j];
            double v_base = v;
            if (v_base > 0 && v_base < 1 && w_mid > 0) {
                /* A rasterized strip has its own P3 resolve. On the
                   vector path, split the interior bias between a fixed
                   quarter code and half a code scaled by P3 intensity.
                   Taper to zero over the last fraction of a code. */
                double shift = side >= 0 ? .25 * v_base : vector ? .125 + .25 * ramp_code(p3[j]) : .25;
                v_base = fmax(0, v_base - w_mid * fmin(shift / 255, 1 - v_base));
                if (kind == 2) v_base += w_mid * ((.5 - v_base) / 257);
            }
            double base = fmax(0, v);
            double p3_lift = has_avg ? fmax(0, avg[j] - fmax(0, sample[j])) : 0;
            if (p3_lift > 0) {
                double target = base + w_toe * fmax(0, avg[j] - base);
                double cont = kind == 2 ? target + w_toe * ((.5 - target) / 257) : target;
                double u = smooth_unit(255 * w_toe * p3_lift);
                double q = floor(255 * target + .5) / 255;
                v = cont + u * (q - cont);
            } else {
                v = v_base;
            }
            result[i * 4 + j] = v;
        }
        result[i * 4 + 3] = 1;
    }
}

static uint32_t ramp_colour(const double c[3]) {
    double p3[3];
    ramp_to_p3(c, p3);
    double shown[3];
    /* Quantise only representable components. Clipping in P3 here would
       contaminate adjacent channels when the ramp exceeds both gamuts. */
    for (int i = 0; i < 3; i++)
        shown[i] = p3[i] <= 0 || p3[i] >= 1 ? p3[i] : ramp_linear(high8(ramp_code(p3[i])) / 255.);
    uint32_t colour = 255;
    for (int k = 0; k < 3; k++) {
        const double *m = from_p3[k];
        double light = 0, magnitude = 0, rounded = 0;
        for (int i = 0; i < 3; i++) {
            light += m[i] * p3[i];
            magnitude += fabs(m[i] * p3[i]);
            rounded += m[i] * shown[i];
        }
        /* Near the edge of the gamut opposing terms can nearly cancel. Amplifying
           their quantisation noise makes visible bands. Weight by the inverse squared
           condition number of this channel to suppress that extra variance. */
        double w = light > 0 && light < 1 && magnitude > 0 ? light / magnitude : 0;
        /* Keep the sRGB estimate continuous until the final quantisation.
           Near a gamut boundary, inverting an 8-bit P3 pixel can put a
           channel several levels outside the two bracketing sRGB codes.
           A wide colour should never create extra bands in an sRGB ramp. */
        double value = 255 * fmin(1, fmax(0, c[k]));
        double direct = 255 * gradient_channel(c[k]);
        double v = direct + w * w * (255 * ramp_code(rounded) - direct);
        colour = colour << 8 | (uint32_t)(fmin(ceil(value), fmax(floor(value), v)) + .5);
    }
    return colour;
}

/* Slope of the shared display transfer curve in the decoding direction.
   Reuse the already decoded value instead of evaluating a second power. */
static double ramp_slope(double x, double decoded) {
    return x <= .04045 ? 1 / 12.92 : 2.4 * decoded / (x + .055);
}

/* One sample per pixel of an opaque perceptual texture. Quantise the
   original colour in Display P3, keeping the padded estimate only as the
   smooth sRGB fallback and as a bound on visible jumps. */
static uint32_t axial_colour(const double c[3], const double raw[3]) {
    double p3[3], slope[3], shown[3], bias[3];
    ramp_to_p3(raw, p3);
    for (int i = 0; i < 3; i++) {
        if (p3[i] <= 0 || p3[i] >= 1) {
            slope[i] = bias[i] = 0;
            shown[i] = p3[i];
        } else {
            double x = ramp_code(p3[i]);
            slope[i] = ramp_slope(x, p3[i]);
            /* Approximate a ten-bit surface resolved to its high byte. */
            int code = (int)(1023 * x + .5) >> 2;
            shown[i] = ramp_linear(code / 255.);
            /* With two low bits discarded the corresponding continuous
               sRGB-scale code is 255*x + .75*(x - .5), before rounding. */
            bias[i] = .75 * (x - .5);
        }
    }
    uint32_t colour = 255;
    for (int k = 0; k < 3; k++) {
        const double *m = from_p3[k];
        double light = 0, variance = 0, rounded = 0, offset = 0;
        for (int i = 0; i < 3; i++) {
            light += m[i] * p3[i];
            double d = m[i] * slope[i];
            variance += d * d;
            offset += d * bias[i];
            rounded += m[i] * shown[i];
        }
        /* Independent half-code errors combine in quadrature. Trust the
           rounded P3 estimate only up to one sRGB code of uncertainty. */
        double limit = 2 * ramp_slope(raw[k], light);
        double v = 255 * gradient_channel(c[k]);
        if (variance <= limit * limit) v = 255 * ramp_code(rounded);
        else if (c[k] > 0 && c[k] <= .04045) {
            /* At black, clipping is asymmetric. Match the variance of
               the propagated rounding errors with a uniform interval
               and integrate the positive part over that interval. */
            double width = 12.92 * sqrt(variance);
            v = 255 * c[k] + 12.92 * offset;
            if (v < width / 2) {
                double t = fmax(0, v + width / 2);
                v = t * t / (2 * width);
            }
        }
        double nominal = 255 * fmin(1, fmax(0, c[k]));
        colour = colour << 8 | (uint32_t)(fmin(ceil(nominal), fmax(floor(nominal), v)) + .5);
    }
    return colour;
}

/* Store a smooth, opaque ramp as one row of pixels. Nearest filtering on
   the padded row leaves clipping, transforms and compositing to Cairo. */
static cairo_pattern_t *wide_linear(cairo_t *cr, const double *geom, int n, const double *locs, const double *rgba, enum ramp_range range, const double *texture) {
    int steps = 4096;
    double x = geom[0], y = geom[1], dx = geom[2] - x, dy = geom[3] - y, length = hypot(dx, dy);
    if (!(length >= 1 && length <= 32768 && fabs(x) < 32768 && fabs(y) < 32768) ||
        n < 2 || locs[0] != 0 || locs[n - 1] != 1) return NULL;
    /* A short span cannot show two pixels per output level. Keep small
       ramps and non-image targets in the vector renderer. */
    cairo_surface_t *target = cairo_get_group_target(cr);
    if (cairo_surface_get_type(target) != CAIRO_SURFACE_TYPE_IMAGE) return NULL;
    double sx, sy, ox, oy;
    cairo_surface_get_device_scale(target, &sx, &sy);
    cairo_surface_get_device_offset(target, &ox, &oy);
    if (sx != 1 || sy != 1 || ox != floor(ox) || oy != floor(oy)) return NULL;
    cairo_matrix_t m;
    cairo_get_matrix(cr, &m);
    double ax = dx, ay = dy;
    cairo_matrix_transform_distance(&m, &ax, &ay);
    double span_pixels = hypot(ax, ay);
    if (!(span_pixels >= 512 && span_pixels < 16384 && isfinite(m.x0) && isfinite(m.y0))) return NULL;
    for (int i = 1; i < n; i++) {
        double span = locs[i] - locs[i - 1];
        if (!(span > 0)) return NULL;
        /* Never sample a discontinuity or skip a byte level of a steep channel. */
        for (int k = 0; k < 3; k++) {
            int j = i * 4 + k;
            if (fabs(rgba[j - 4]) > 2 || fabs(rgba[j]) > 2) return NULL;
            /* For small overshoots, require two device pixels per byte
               level even in the steepest segment. Otherwise switching to
               P3 rounding adds noise without resolving more levels. */
            double levels = fabs(rgba[j] - rgba[j - 4]) * 256;
            if (range == SlightOvershoot && 2 * levels > span * span_pixels) return NULL;
            while (levels > span * steps) {
                if (steps >= 16384) return NULL;
                steps *= 2;
            }
        }
    }
    /* Axis-aligned ramps only need one sample per target pixel, plus a
       guard at either end for the clamped stop colour. The device origin
       is global, so repainting a tile gives the same row. */
    int axial = !m.xy && !m.yx && (!dx || !dy);
    int vertical = axial && !dx;
    int count = steps + 1;
    double start = 0, step = 1. / steps;
    if (axial) {
        double x0 = x, y0 = y;
        cairo_matrix_transform_point(&m, &x0, &y0);
        double first = vertical ? y0 : x0, last = first + (vertical ? ay : ax);
        if (!(fabs(first) < 32768)) return NULL;
        double pos = floor(fmin(first, last)) - 1;
        count = (int)(ceil(fmax(first, last)) + 1 - pos);
        step = 1 / (last - first);
        start = (pos + .5 - first) * step;
        /* Keep the constant coordinate in the single padded texel.
           A translated identity matrix would tile a one-pixel strip. */
        if (vertical) { m.y0 -= pos; m.x0 = .5; m.xx /= span_pixels; }
        else { m.x0 -= pos; m.y0 = .5; m.yy /= span_pixels; }
    } else {
        double a = dx * steps / (length * length), b = dy * steps / (length * length);
        cairo_matrix_init(&m, a, -dy / length, b, dx / length, .5 - x * a - y * b, .5);
    }
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, vertical ? 1 : count, vertical ? count : 1);
    if (cairo_surface_status(s)) { cairo_surface_destroy(s); return NULL; }
    unsigned char *data = cairo_image_surface_get_data(s);
    size_t stride = vertical ? (size_t)cairo_image_surface_get_stride(s) : sizeof(uint32_t);
    struct axial_band { int low, direction, split; } band[3] = {0};
    int i = 1;
    for (int j = 0; j < count; j++) {
        int k = step > 0 ? j : count - 1 - j;
        double t = fmin(1, fmax(0, start + k * step));
        while (locs[i] < t) i++;
        double u = (t - locs[i - 1]) / (locs[i] - locs[i - 1]);
        const double *a = rgba + 4 * (i - 1);
        double c[3];
        for (int l = 0; l < 3; l++) c[l] = a[l] + u * (a[l + 4] - a[l]);
        uint32_t pixel;
        if (axial && texture) {
            const double *b = texture + 4 * (i - 1);
            double raw[3];
            for (int l = 0; l < 3; l++) raw[l] = b[l] + u * (b[l + 4] - b[l]);
            pixel = axial_colour(c, raw);
            /* A P3 step in another component can turn a monotone ramp
               backwards by a code. Within each interval between adjacent
               sRGB levels, put those two levels in order, keeping their
               counts (and hence the mean colour) unchanged. */
            for (int l = 0; l < 3; l++) {
                int direction = (a[l + 4] > a[l]) - (a[l + 4] < a[l]);
                if (direction && (t == 0 || t == 1)) continue;
                int low = (int)(255 * fmin(1, fmax(0, c[l])));
                struct axial_band *run = &band[l];
                if (run->direction != direction || run->low != low)
                    *run = (struct axial_band){low, direction, -1};
                int shift = 8 * (2 - l);
                uint32_t mask = 255u << shift;
                if (!direction) {
                    pixel = (pixel & ~mask) | (uint32_t)high8(c[l]) << shift;
                } else if ((int)((pixel >> shift) & 255) != low + (direction < 0)) {
                    if (run->split < 0) run->split = k;
                } else if (run->split >= 0) {
                    uint32_t *prior = (uint32_t *)(data + run->split * stride);
                    uint32_t swap = (*prior ^ pixel) & mask;
                    *prior ^= swap;
                    pixel ^= swap;
                    run->split += step > 0 ? 1 : -1;
                }
            }
        } else pixel = ramp_colour(c);
        *(uint32_t *)(data + k * stride) = pixel;
    }
    cairo_surface_mark_dirty(s);
    cairo_pattern_t *p = cairo_pattern_create_for_surface(s);
    cairo_surface_destroy(s);
    cairo_pattern_set_extend(p, CAIRO_EXTEND_PAD);
    cairo_pattern_set_filter(p, CAIRO_FILTER_NEAREST);
    cairo_pattern_set_matrix(p, &m);
    if (cairo_pattern_status(p)) { cairo_pattern_destroy(p); return NULL; }
    return p;
}

/* A diagonal shares samples along lines of constant colour. Bound the
   derivative of a * (colour - backdrop) for any backdrop in [0,1].
   Nearest sampling then costs at most a quarter byte before rounding.
   Leave sharper ramps and discontinuities to the vector renderer. */
static int diagonal_steps(int n, const double *locs, const double *rgba) {
    int steps = 4096;
    for (int i = 1; i < n; i++) {
        const double *a = rgba + (size_t)4 * (i - 1), *b = a + 4;
        double span = locs[i] - locs[i - 1], da = fabs(a[3] - b[3]);
        for (int k = 0; k < 3; k++) {
            double dc = fabs(a[k] - b[k]);
            double range = fmax(1, fmax(1 - fmin(a[k], b[k]), fmax(a[k], b[k])));
            while (512 * (da * range + dc * fmax(a[3], b[3])) > span * steps) {
                if (steps >= GradientSampleLimit / 2) return 0;
                steps *= 2;
            }
        }
    }
    return steps;
}

ISIM_GUEST_ABI int isim_os_version(void);

/* Perceptual textures store both coverage and premultiplied cone
   response at half precision. Filter before unpremultiplying. Small
   changes in these correlated channels can produce signed sRGB, even
   on a fade to clear. Preserve them through source-over. */
static inline float ramp_half(float);
static void cone_response(const double c[3], double out[3]);
static void cone_rgb(const float cone[3], double c[3]);
static double extended_code(double);
static double ramp_resolve_slope(double code, double light);

/* As for opaque ramps, one byte addresses a texel and one its
   interpolation fraction. Keep the adaptive grid for alpha itself. */
enum { AlphaTexels = 256, AlphaFractions = 256, AlphaSteps = AlphaTexels * AlphaFractions };
struct matte_pair {
    uint16_t low[3], high[3], sample;
    unsigned char ready;
    float filtered_delta[3], texel_delta[3];     /* signed, premultiplied sRGB code units */
};

/* Near black, integrate the positive part of a triangular distribution.
   The half-width is the same 1.5 display codes as for the opaque path,
   projected into sRGB through the local transfer slopes. */
static double matte_radius(const double c[3], int k) {
    double p3[3], variance = 0;
    ramp_to_p3(c, p3);
    for (int j = 0; j < 3; j++) {
        double s = from_p3[k][j] * ramp_resolve_slope(ramp_code(p3[j]), p3[j]);
        variance += s * s;
    }
    return 1.5 * 12.92 * sqrt(variance);
}

static double clipped_mean(double radius, double signed_code) {
    double t = fmax(0, 1 - fabs(signed_code) / radius);
    return fmax(0, signed_code) + radius * t * t * t / 6;
}

static void gradient_matte(const struct gradient_sample *p, double backdrop, const struct matte_pair *m,
                           const double *levels, uint16_t out[3]) {
    double c[3], avg[3], direct[3];
    for (int k = 0; k < 3; k++) {
        direct[k] = p->src[k] + 255 * p->rest * backdrop;
        c[k] = fmin(1, fmax(0, (direct[k] + m->filtered_delta[k]) / 255));
    }
    int ok = ramp_average(c, avg, levels);
    /* Limit storage and filtering to one code each, and each to a
       quarter of the separation between mattes. That keeps the response
       ordered for all greys, including after truncating to 8.8. */
    double range = fmin(1, .25 * 255 * p->rest);
    double limit = range - 1. / 256;
    for (int k = 0; k < 3; k++) {
        double v = 255 * (ok ? avg[k] : c[k]);
        double smooth = direct[k] + m->texel_delta[k];
        if (c[k] < 1. / 255 || smooth < 1) {
            double radius = matte_radius(c, k);
            if (c[k] < 1. / 255)
                v += (clipped_mean(radius, direct[k] + m->filtered_delta[k]) - v) * (1 - 255 * c[k]);
            if (smooth < 1) {
                double x = fmax(0, smooth);
                smooth = x + (clipped_mean(radius, smooth) - x) * (1 - x);
            }
        }
        smooth = direct[k] + fmin(range, fmax(-range, smooth - direct[k]));
        v = smooth + fmin(limit, fmax(-limit, v - smooth));
        out[k] = (uint16_t)fmin(255 * 256, fmax(0, v * 256));
    }
}

static uint32_t neutral_over(uint32_t gray, const struct gradient_sample *p, struct matte_pair *m, const double *levels) {
    if (gray < 255 && !(m->ready & 1)) {
        gradient_matte(p, 0, m, levels, m->low);
        m->ready |= 1;
    }
    if (gray > 0 && !(m->ready & 2)) {
        gradient_matte(p, 1, m, levels, m->high);
        m->ready |= 2;
    }
    /* Carry eight fractional bits between mattes. */
    uint32_t pixel = 255;
    for (int k = 0; k < 3; k++) {
        uint32_t v = (255 - gray) * m->low[k] + gray * m->high[k];
        pixel = pixel << 8 | (v + 255 * 128) / (255 * 256);
    }
    return pixel;
}

static inline uint32_t diagonal_over(uint32_t dst, const struct gradient_sample *p, struct matte_pair *m, const double *levels) {
    if (!m || (dst >> 24) != 255 || p->rest < 1.0 / 255 || p->src[3] < 1)
        return gradient_over(dst, p);
    uint32_t gray = dst & 255;
    if (dst == (0xff000000u | gray * 0x010101u)) {
        /* A neutral ramp on grey cannot acquire chroma. */
        if (p->src[0] == p->src[1] && p->src[1] == p->src[2]) return gradient_over(dst, p);
        return neutral_over(gray, p, m, levels);
    }
    /* The tinted destination is already resolved. Weight the half-code
       display compression by the new source's coverage. */
    uint32_t out = 255;
    for (int k = 0; k < 3; k++) {
        double direct = p->src[k] + p->rest * (dst >> (16 - 8 * k) & 255);
        double v = (direct + m->filtered_delta[k]) * (1 - p->src[3] * (.5 / (255 * 255)));
        double smooth = direct + m->texel_delta[k];
        v = smooth + fmax(-1, fmin(1, v - smooth));
        out = out << 8 | (uint32_t)(fmin(255, fmax(0, v)) + .5);
    }
    return out;
}

/* A filtered tap is nonnegative and close to [0,1]. For normal
   binary16 values the exponent already fits. Drop 13 mantissa bits
   with round-to-nearest-even. Compilers can otherwise emit two
   conversion calls for each channel at each step of the filter. */
static inline float filtered_half(float x) {
#if defined(__FLT16_MANT_DIG__) && __FLT_RADIX__ == 2 && __FLT_MANT_DIG__ == 24 \
    && __FLT_MAX_EXP__ == 128 && __SIZEOF_FLOAT__ == 4
    if (x >= 0x1p-14f) {
        uint32_t bits;
        memcpy(&bits, &x, sizeof bits);
        bits = (bits + 4095 + ((bits >> 13) & 1)) & ~8191u;
        memcpy(&x, &bits, sizeof bits);
        return x;
    }
#endif
    return ramp_half(x);
}

static inline float matte_taps(int phase, int *left, int *right) {
    int x = phase + AlphaFractions / 2, j = x / AlphaFractions;
    *left = j ? j - 1 : 0;
    *right = j < AlphaTexels ? j : AlphaTexels - 1;
    return (float)(x % AlphaFractions) / AlphaFractions;
}

/* The adaptive grid contains all the texel centres. The palette is
   sampled independently of the destination and the damage region. */
static int matte_texture(const struct gradient_sample *ramp, struct matte_pair *m, int steps,
                         uint32_t under, const double *levels, uint32_t *solid, double low, double high) {
    float texel[AlphaTexels][4], shift[AlphaTexels][3] = {0};
    int stride = steps / AlphaTexels;
    double peak = 0;
    for (int i = 0; i < AlphaTexels; i++) {
        const struct gradient_sample *p = ramp + stride * i + stride / 2;
        double a = p->src[3] / 255, c[3], v[3];
        for (int k = 0; k < 3; k++) c[k] = a > 0 ? p->src[k] / p->src[3] : 0;
        cone_response(c, v);
        for (int k = 0; k < 3; k++) texel[i][k] = ramp_half((float)(a * v[k]));
        texel[i][3] = ramp_half((float)a);
        if (texel[i][3] >= 1.f / 255) {
            float color[3];
            for (int k = 0; k < 3; k++) color[k] = texel[i][k] / texel[i][3];
            cone_rgb(color, c);
            /* Bound the signed drift at each texel. Interpolating the
               bound as well as the colour limits visible banding. */
            for (int k = 0; k < 3; k++) {
                double d = p->src[3] * extended_code(c[k]) - p->src[k];
                peak = fmax(peak, fabs(d));
                shift[i][k] = (float)fmin(1, fmax(-1, d));
            }
        }
    }
    /* The adaptive grid suffices within its quarter-code tolerance.
       Fade in full precision between a quarter and half a code. */
    double strength = smooth_unit(4 * peak - 1);
    int phases = strength > 0 ? AlphaSteps : steps;
    int ratio = phases / steps;
    float last[4] = {0};
    double c[3] = {0};
    /* Only the projection of the damaged region can be sampled. Leave
       one extra phase on each end for rounding at the pixel centres. */
    int begin = (int)fmax(0, low * ratio - 1);
    int end = (int)fmin(phases, high * ratio + 1);
    for (int i = begin; i <= end; i++) {
        int sample = (i + ratio / 2) / ratio;
        m[i] = (struct matte_pair){ .sample = sample };
        const struct gradient_sample *p = ramp + sample;
        if (strength > 0) {
            int l, r;
            float f = matte_taps(i, &l, &r), v[4];
            int same = 1;
            for (int k = 0; k < 4; k++) {
                v[k] = filtered_half(texel[l][k] + f * (texel[r][k] - texel[l][k]));
                if (v[k] != last[k]) same = 0;
            }
            /* Reuse the previous resolve only if both the sampled colour
               and its nominal coverage and limits are identical. */
            if (i > begin && same && m[i - 1].sample == sample) {
                m[i] = m[i - 1];
                solid[i] = solid[i - 1];
                continue;
            }
            if (!same) {
                for (int k = 0; k < 4; k++) last[k] = v[k];
                if (v[3] >= 1.f / 255) {
                    for (int k = 0; k < 3; k++) v[k] /= v[3];
                    cone_rgb(v, c);
                    for (int k = 0; k < 3; k++) c[k] = extended_code(c[k]);
                }
            }
            if (v[3] >= 1.f / 255) {
                float u = matte_taps(sample * ratio, &l, &r);
                for (int k = 0; k < 3; k++) {
                    m[i].filtered_delta[k] = (float)(strength * (p->src[3] * c[k] - p->src[k]));
                    m[i].texel_delta[k] = (float)(strength * (shift[l][k] + u * (shift[r][k] - shift[l][k])));
                }
            }
        }
        solid[i] = diagonal_over(under, p, m + i, levels);
    }
    return phases;
}

struct faded_ramp;
static void fade_linear(struct faded_ramp *, double, double [4]);
static void conic_colour(int, const double *, const double *, double, int *, double [4]);

static inline void prepare_sample(struct gradient_sample *p, struct faded_ramp *texture, double u) {
    if (texture) fade_linear(texture, u, p->src);
    /* Premultiply once per sample, including on textured backdrops. */
    p->rest = 1 - p->src[3];
    for (int c = 0; c < 3; c++) p->src[c] = 255 * p->src[c] * p->src[3];
    p->src[3] *= 255;
}

/* A padded axial gradient needs just one signed sample per row or column.
   Intersect the fill with its actual clip. Process whole-pixel rectangles
   directly and leave edge coverage to Cairo. */
static int translucent_linear(cairo_t *cr, int mode, const double *g, int n, const double *locs,
                              const double *rgba, int sampled, struct faded_ramp *texture) {
    if ((mode != 0 && mode != 2) || cairo_get_operator(cr) != CAIRO_OPERATOR_OVER ||
        n < 2 || locs[0] != 0 || locs[n - 1] != 1) return 0;
    for (int k = 0; k < 4; k++) if (!isfinite(g[k])) return 0;
    int wide = 0, translucent = 0, opaque = 0, varying = 0;
    for (int i = 0; i < n; i++) {
        const double *c = rgba + (size_t)4 * i;
        if (!(c[3] >= 0 && c[3] <= 1)) return 0;
        /* SwiftUI may supply two hues at a shared clear endpoint. */
        if (i && !(locs[i] - locs[i - 1] > 1e-12 || (locs[i] == locs[i - 1] && c[-1] == 0 && c[3] == 0))) return 0;
        if (c[3] < 1) translucent = 1; else opaque = 1;
        for (int k = 0; k < 4; k++) if (c[k] != rgba[k]) varying = 1;
        for (int k = 0; k < 3; k++) {
            if (!(fabs(c[k]) <= 2)) return 0;
            if (c[k] < -.5 / 65535 || c[k] > 1 + .5 / 65535) wide = 1;
        }
    }
    int diagonal = g[0] != g[2] && g[1] != g[3];
    if (!translucent || (!wide && !diagonal)) return 0;
    cairo_surface_t *s = cairo_get_group_target(cr);
    if (cairo_surface_get_type(s) != CAIRO_SURFACE_TYPE_IMAGE || cairo_image_surface_get_format(s) != CAIRO_FORMAT_ARGB32) return 0;
    double sx, sy, ox, oy;
    cairo_surface_get_device_scale(s, &sx, &sy);
    cairo_surface_get_device_offset(s, &ox, &oy);
    cairo_matrix_t m;
    cairo_get_matrix(cr, &m);
    if (sx != 1 || sy != 1 || ox != floor(ox) || oy != floor(oy)) return 0;
    int turned = m.xy || m.yx;
    if (turned) {
        if (!sampled || !wide) return 0;
        diagonal = 1;
    }
    int vertical = g[0] == g[2];
    double first = vertical ? m.yy * g[1] + m.y0 : m.xx * g[0] + m.x0;
    double span = vertical ? m.yy * (g[3] - g[1]) : m.xx * (g[2] - g[0]);
    int steps = 0;
    double ax = 0, ay = 0, origin = 0;
    if (diagonal) {
        /* Sampled wide colours must stay signed until source-over.
           A single retained pixel cannot change the rule for the fill.
           Other diagonal gradients keep the window's existing history. */
        if (!(sampled && wide) && isim_host_has_gradient_history(mode == 2)) return 0;
        /* Project in gradient space, including for a non-uniform scale.
           Use absolute device positions so damage clips give identical
           samples. Wide colours need signed blending even on short
           diagonals. Only resolve the phases a small fill visits. */
        double dx = g[2] - g[0], dy = g[3] - g[1], length = hypot(dx, dy);
        if (!(length > 0 && isfinite(length))) return 0;
        if (turned) {
            /* Project each device step back onto the gradient. Even a
               slight rotation must keep the signed source-over rule.
               The inverse also handles shear and non-uniform scaling. */
            cairo_matrix_t inv = m;
            if (cairo_matrix_invert(&inv)) return 0;
            ax = (dx * inv.xx + dy * inv.yx) / length / length;
            ay = (dx * inv.xy + dy * inv.yy) / length / length;
        } else {
            ax = dx / length / length / m.xx;
            ay = dy / length / length / m.yy;
        }
        double pixels = 1 / hypot(ax, ay);
        if (!(pixels >= (sampled && wide ? 1 : 512) && pixels < 1e6)) return 0;
        steps = diagonal_steps(n, locs, rgba);
        if (!steps) return 0;
        /* Use the same phases as the opaque texture all the way up to
           its endpoint. A coarser grid can miss a rounding boundary. */
        if (texture) steps = AlphaSteps;
        ax *= steps;
        ay *= steps;
        double x0 = g[0], y0 = g[1];
        cairo_matrix_transform_point(&m, &x0, &y0);
        x0 += ox; y0 += oy;
        if (!(fabs(x0) < 1e6 && fabs(y0) < 1e6)) return 0;
        origin = (.5 - x0) * ax + (.5 - y0) * ay;
    } else if (!(fabs(first) < 1e6 && fabs(span) >= 1 && fabs(span) < 1e6)) return 0;

    cairo_save(cr);
    if (!mode) cairo_clip_preserve(cr);
    cairo_identity_matrix(cr);
    cairo_rectangle_list_t *list = cairo_copy_clip_rectangle_list(cr);
    int grouped = list->status == CAIRO_STATUS_CLIP_NOT_REPRESENTABLE && sampled && wide;
    int rows = 0, ok = 0, painted = 0, masked;
    cairo_pattern_t *result;
    double l = 0, t = 0, r = 0, b = 0;
    cairo_path_t *path = NULL;
    if (grouped) {
        if (!gradient_canvas(cr, &l, &t, &r, &b) || !gradient_coordinates(l, t, r, b)) goto done;
        /* A small card still fits in one temporary image on a large
           screen. Bound the group by its actual clip. For larger masks,
           divide the work at integer rows, just as for damage tiles. */
        if (!gradient_fits(l, t, r, b)) {
            cairo_clip_extents(cr, &l, &t, &r, &b);
            l = floor(l); t = floor(t); r = ceil(r); b = ceil(b);
            if (!gradient_coordinates(l, t, r, b)) goto done;
            if (!gradient_fits(l, t, r, b)) {
                path = cairo_copy_path(cr);
                if (path->status) goto done;
                rows = GradientImagePixels / (int)(r - l);
            }
        }
    }
    cairo_surface_t *target = s;
    double tx = ox, ty = oy, phase = origin;
next_band:
    ok = masked = 0;
    result = NULL;
    if (rows) {
        cairo_save(cr);
        cairo_new_path(cr);
        cairo_rectangle(cr, l, t, r - l, fmin(b - t, rows));
        cairo_clip(cr);
        double x0, y0, x1, y1;
        cairo_clip_extents(cr, &x0, &y0, &x1, &y1);
        if (!(x1 > x0 && y1 > y0)) { ok = 1; goto finish; }
    }
    /* Solve source-over on the original backdrop inside a temporary
       group. Cairo applies the actual edge coverage once on copy back. */
    if (grouped) {
        cairo_push_group_with_content(cr, CAIRO_CONTENT_COLOR_ALPHA);
        masked = 1;
        cairo_reset_clip(cr);
        cairo_set_source_surface(cr, s, 0, 0);
        cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
        cairo_paint(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        s = cairo_get_group_target(cr);
        double px = ox, py = oy;
        cairo_surface_get_device_offset(s, &ox, &oy);
        origin += (px - ox) * ax + (py - oy) * ay;
        cairo_rectangle_list_destroy(list);
        list = cairo_copy_clip_rectangle_list(cr);
    }
    if (list->status || list->num_rectangles < 1 || cairo_status(cr)) goto finish;
    int width = cairo_image_surface_get_width(s), height = cairo_image_surface_get_height(s);
    int stride = cairo_image_surface_get_stride(s) / 4;
    if (stride < width) goto finish;

    /* Validate all of Cairo's disjoint rectangles before writing any. A hole
       or a second damaged area must not change the colours in the first. */
    double area = 0;
    int low = vertical ? height : width, high = 0;
    for (int k = 0; k < list->num_rectangles; k++) {
        cairo_rectangle_t box = list->rectangles[k];
        double l = box.x + ox, t = box.y + oy;
        if (!(l >= 0 && t >= 0 && box.width >= 1 && box.height >= 1 &&
            l + box.width <= width && t + box.height <= height) ||
            l != floor(l) || t != floor(t) || box.width != floor(box.width) || box.height != floor(box.height)) goto finish;
        area += box.width * box.height;
        int start = vertical ? (int)t : (int)l, end = start + (int)(vertical ? box.height : box.width);
        if (start < low) low = start;
        if (end > high) high = end;
    }
    int count = diagonal ? steps + 1 : high - low;
    int limit = texture && diagonal ? AlphaSteps + 1 : GradientSampleLimit;
    if (count > limit) goto finish;
    cairo_surface_flush(s);
    unsigned char *data = cairo_image_surface_get_data(s);
    if (!data || (uintptr_t)data % _Alignof(uint32_t) || cairo_surface_status(s)) goto finish;

    /* Walk the stops in order, using global centres so repaints agree.
       Store the solid response contiguously for the inner loop. The
       display tables are bounded independently of surface dimensions. */
    int display = sampled && diagonal && !wide && varying && isim_os_version() >= 260000;
    /* Translucent destinations keep the original blend. Pick a cache key
       from the opaque part, even if the first clipped pixel is clear. */
    double start = steps, end = 0;
    uint32_t backing = 0;
    if (display) {
        for (int k = 0; k < list->num_rectangles; k++) {
            cairo_rectangle_t box = list->rectangles[k];
            int l = (int)(box.x + ox), t = (int)(box.y + oy), w = (int)box.width, h = (int)box.height;
            double x1 = ax * l, x2 = ax * (l + w - 1), y1 = ay * t, y2 = ay * (t + h - 1);
            start = fmin(start, origin + fmin(y1, y2) + fmin(x1, x2));
            end = fmax(end, origin + fmax(y1, y2) + fmax(x1, x2));
            for (int y = 0; !backing && y < h; y++) {
                const uint32_t *row = (const uint32_t *)data + (size_t)(t + y) * stride + l;
                for (int x = 0; x < w; x++)
                    if ((row[x] >> 24) == 255) { backing = row[x]; break; }
            }
        }
        if (!backing) display = 0;
    }
    size_t extra = display ? (AlphaSteps + 1) * (sizeof(struct matte_pair) + sizeof(uint32_t)) : 0;
    int sparse = diagonal && sampled && wide && area < count;
    struct gradient_sample *ramp = sparse ? calloc(count, sizeof *ramp) : malloc((size_t)count * sizeof *ramp + extra);
    if (!ramp) goto finish;
    struct matte_pair *mattes = display ? (struct matte_pair *)(ramp + count) : NULL;
    uint32_t *solid = display ? (uint32_t *)(mattes + AlphaSteps + 1) : NULL;
    double levels[257];
    if (display) for (int j = 0; j <= 256; j++) levels[j] = ramp_linear(j / 255.);
    int i = 1;
    for (int j = 0; !sparse && j < count; j++) {
        int pos = (diagonal || span > 0) ? j : count - 1 - j;
        double u = diagonal ? (double)pos / steps : (low + pos - (vertical ? oy : ox) + .5 - first) / span;
        while (i < n - 1 && locs[i] < u) i++;
        struct gradient_sample *p = ramp + pos;
        color_at(2, locs + i - 1, rgba + (size_t)4 * (i - 1), u, p->src);
        prepare_sample(p, texture, u);
    }
    /* A fresh mask group has no retained colour of its own. */
    if (!masked && !diagonal && isim_host_gradient_history(list, mode == 2, vertical, low, count, ramp)) {
        free(ramp);
        ok = 1;
        goto finish;
    }
    uint32_t under = 0;
    int phases = 0;
    for (int k = 0; k < list->num_rectangles; k++) {
        cairo_rectangle_t box = list->rectangles[k];
        int l = (int)(box.x + ox), t = (int)(box.y + oy), w = (int)box.width, h = (int)box.height;
        uint32_t *base = (uint32_t *)data + (size_t)t * stride + l;
        if (diagonal) {
            /* One cache key for the whole table, independent of clip fragmentation. */
            if (!k) {
                under = *base;
                if (mattes) phases = matte_texture(ramp, mattes, steps, backing, levels, solid, start, end);
                if (!sparse && (!mattes || (under >> 24) != 255))
                    for (int j = 0; j < count; j++) ramp[j].over = gradient_over(under, ramp + j);
            }
            int factor = phases / steps;
            for (int y = 0; y < h; y++) {
                uint32_t *row = base + (size_t)y * stride;
                double line = origin + (t + y) * ay;
                for (int x = 0; x < w; x++) {
                    double u = line + (l + x) * ax;
                    if (mattes && (row[x] >> 24) == 255) {
                        int j = (int)fmin(phases, fmax(0, u * factor + .5));
                        struct matte_pair *m = mattes + j;
                        row[x] = row[x] == backing ? solid[j] : diagonal_over(row[x], ramp + m->sample, m, levels);
                    } else {
                        int j = (int)fmin(steps, fmax(0, u + .5));
                        struct gradient_sample *p = ramp + j;
                        /* After resolving a phase, alpha and its complement
                           cannot both be zero. Reuse samples across tiles. */
                        if (sparse && p->rest == 0 && p->src[3] == 0) {
                            double phase = (double)j / steps;
                            conic_colour(n, locs, rgba, phase, &i, p->src);
                            prepare_sample(p, texture, phase);
                            p->over = gradient_over(under, p);
                        }
                        row[x] = row[x] == under ? p->over : gradient_over(row[x], p);
                    }
                }
            }
            cairo_surface_mark_dirty_rectangle(s, l, t, w, h);
            continue;
        }
        struct gradient_sample *samples = ramp + ((vertical ? t : l) - low);
        for (int j = 0; j < (vertical ? h : w); j++) {
            struct gradient_sample *p = samples + j;
            p->under = base[(size_t)j * (vertical ? stride : 1)];
            p->over = gradient_over(p->under, p);
        }
        for (int y = 0; y < h; y++) {
            uint32_t *row = base + (size_t)y * stride;
            for (int x = 0; x < w; x++) {
                const struct gradient_sample *p = samples + (vertical ? y : x);
                row[x] = row[x] == p->under ? p->over : gradient_over(row[x], p);
            }
        }
        cairo_surface_mark_dirty_rectangle(s, l, t, w, h);
    }
    if (opaque && sampled && wide && (masked || diagonal)) {
        /* The original clip and history belong to the enclosing surface. */
        if (masked) result = cairo_pop_group(cr);
        if (!cairo_status(cr))
            isim_host_gradient_cover(list, masked, vertical, low, ramp, steps, ax, ay, origin, ox, oy);
    }
    free(ramp);
    ok = 1;
finish:
    if (masked) {
        if (!result) result = cairo_pop_group(cr);
        if (ok) {
            cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
            cairo_set_source(cr, result);
            cairo_paint(cr);
            painted = 1;
        }
        cairo_pattern_destroy(result);
    }
    if (rows) {
        cairo_restore(cr);
        if (ok && (t += rows) < b) {
            s = target; ox = tx; oy = ty; origin = phase;
            goto next_band;
        }
        /* The path is not part of the saved Cairo graphics state. */
        cairo_new_path(cr);
        cairo_append_path(cr, path);
    }
done:
    if (path) cairo_path_destroy(path);
    cairo_rectangle_list_destroy(list);
    cairo_restore(cr);
    /* A late allocation failure must not composite a second time over
       bands that were already painted. */
    return ok || painted;
}

/* Cairo clips the colour of each stop before interpolation. Split opaque
   ramps where a channel crosses a gamut boundary, so the vector path
   agrees with wide_linear and the retained excess starts and ends exactly
   where the visible channel clips. Cairo orders stops within the span. */
static double gradient_excess(double c) {
    return .5 + 2 * (c - fmin(1, fmax(0, c)));
}
static double gradient_channel_blend(double c, double high_byte) {
    return c + high_byte * (c - .5) / 256;
}
static void gradient_crossings(cairo_pattern_t *p, double left, double right, const double *a, int excess, double high_byte) {
    const double *b = a + 4;
    const double limits[] = { 0, 1, -.25, 1.25 };   /* last two bound the excess encoding */
    for (int i = 0; i < 3; i++) for (int j = 0; j < (excess ? 4 : 2); j++) {
        double edge = limits[j];
        if (!(fmin(a[i], b[i]) < edge && edge < fmax(a[i], b[i]))) continue;
        double u = (edge - a[i]) / (b[i] - a[i]);
        if (!(u > 0 && u < 1)) continue;
        double t = left + (right - left) * u;
        if (!(t > left && t < right)) continue;
        double c[3];
        for (int k = 0; k < 3; k++) {
            double v = a[k] * (1 - u) + b[k] * u;
            c[k] = excess ? gradient_excess(v) : gradient_channel_blend(v, high_byte);
        }
        cairo_pattern_add_color_stop_rgb(p, t, c[0], c[1], c[2]);
    }
}

/* The padded ends of a partial SwiftUI sweep meet half way through
   the unused angle. Like a hard stop in a perceptual gradient, that
   join spans two adjacent sample centres in a 256-sample turn.
   Linear interpolation in Oklab is equivalent to interpolating the
   cube roots of LMS directly (the final Lab transform is linear). */
static void conic_lms(const double c[3], double lms[3]) {
    double r = ramp_linear(c[0]), g = ramp_linear(c[1]), b = ramp_linear(c[2]);
    lms[0] = cbrt(.4122214708*r + .5363325363*g + .0514459929*b);
    lms[1] = cbrt(.2119034982*r + .6806995451*g + .1073969566*b);
    lms[2] = cbrt(.0883024619*r + .2817188376*g + .6299787005*b);
}

static void conic_join(const double last[3], const double first[3], double t, double c[3]) {
    double v[3];
    for (int k = 0; k < 3; k++) {
        double u = last[k] + t * (first[k] - last[k]);
        v[k] = u * u * u;
    }
    c[0] = 4.0767416621*v[0] - 3.3077115913*v[1] + .2309699292*v[2];
    c[1] = -1.2684380046*v[0] + 2.6097574011*v[1] - .3413193965*v[2];
    c[2] = -.0041960863*v[0] - .7034186147*v[1] + 1.7076147010*v[2];
    for (int k = 0; k < 3; k++)
        c[k] = copysign(fabs(c[k]) <= .0031308 ? 12.92 * fabs(c[k]) : 1.055 * pow(fabs(c[k]), 1/2.4) - .055, c[k]);
}

/* For an opaque perceptual fill the device samples a one-dimensional
   half-precision texture. Interpolation happens in a nonlinear three-cone
   space, before conversion to display RGB. Sampling extended sRGB directly
   loses the correlated steps near a gamut edge. The six independent
   coefficients below are estimated from step widths on smooth ramps.
   Each row sums to one and the inverse preserves the neutral axis. */
enum { RampTexels = 256, RampSteps = RampTexels * 256 };
struct ramp_source {
    float texel[RampTexels][3];
    double x, y, dx, dy;
    cairo_matrix_t inverse;
    int kind;
};
static cairo_user_data_key_t ramp_key;

static inline float ramp_half(float x) {
#ifdef __FLT16_MANT_DIG__
    return (float)(_Float16)x;
#else
    int e;
    frexpf(x, &e);
    int shift = e < -13 ? 24 : 11 - e;
    return ldexpf(nearbyintf(ldexpf(x, shift)), -shift);
#endif
}

static void cone_response(const double c[3], double out[3]) {
    double r = ramp_linear(c[0]), g = ramp_linear(c[1]), b = ramp_linear(c[2]);
    out[0] = pow(fmax(0, .418670 * r + .562964 * g + .018366 * b), 1 / 2.2);
    out[1] = pow(fmax(0, .2224945 * r + .7168955 * g + .060610 * b), 1 / 2.2);
    out[2] = pow(fmax(0, .0909535 * r + .2933055 * g + .615741 * b), 1 / 2.2);
}

static void cone_rgb(const float cone[3], double c[3]) {
    double l = pow(cone[0], 2.2), m = pow(cone[1], 2.2), s = pow(cone[2], 2.2);
    c[0] = 4.09927374 * l - 3.30203618 * m + .20276244 * s;
    c[1] = -1.27228856 * l + 2.47828779 * m - .20599923 * s;
    c[2] = .00052934 * l - .69276480 * m + 1.69223546 * s;
}
static double extended_code(double v) {
    return copysign(fabs(v) <= .0031308 ? 12.92 * fabs(v) : 1.055 * pow(fabs(v), 1 / 2.4) - .055, v);
}

/* Use the Oklab midpoint of each adjacent pair. The texture covers a
   full turn or the full radius, even if the stops start farther in. */
static int cone_texture(struct ramp_source *src, int kind, const double *g, int n, const double *loc, const double *colors,
                        const cairo_matrix_t *matrix) {
    if (n < 2 || n > 128 || loc[0] != 0 || loc[n - 1] != 1 || kind < 0 || kind > 2) return 0;
    if (!(loc[1] > 0 && loc[n-2] < 1)) return 0;
    double start = 0, end = 1;
    src->kind = kind;
    src->inverse = *matrix;
    if (cairo_matrix_invert(&src->inverse)) return 0;
    src->x = g[0]; src->y = g[1];
    if (kind == 0) {
        double dx = g[2] - g[0], dy = g[3] - g[1], sq = dx * dx + dy * dy;
        if (!(sq > 0 && isfinite(sq))) return 0;
        src->dx = dx / sq;
        src->dy = dy / sq;
    } else if (kind == 1) {
        if (!(g[2] >= 0 && g[5] > g[2] && g[0] == g[3] && g[1] == g[4])) return 0;
        start = g[2] / g[5];
        src->dx = 1 / g[5]; src->dy = 0;
    } else {
        end = (g[3] - g[2]) / (2 * M_PI);
        if (!(end > 0 && end <= 1 + 1e-12)) return 0;
        src->dx = remainder(g[2], 2 * M_PI);
        src->dy = (1 + end) / 2;
    }
    if (!(isfinite(src->x) && isfinite(src->y) && isfinite(src->dx) && isfinite(src->dy))) return 0;
    for (int i = 0; i < n; i++) {
        if (!(colors[4*i+3] > .875 && colors[4*i+3] <= 1) || (i && loc[i] != loc[i-1] &&
            !((loc[i] - loc[i-1]) * (end-start) * RampTexels >= 2))) return 0;
        for (int k = 0; k < 3; k++) if (!(colors[4*i+k] > -.0625 && colors[4*i+k] < 1.0625)) return 0;
    }
    int right = 0;
    double a[3], b[3], mid[3];
    for (int j = 0; j < RampTexels; j++) {
        double pos = (j + .5) / RampTexels;
        if (kind == 2 && pos > src->dy) pos = 0;
        double t = fmin(1, fmax(0, (pos - start) / (end - start)));
        if (!right || loc[right] < t || loc[right-1] > t) {
            if (!right || loc[right-1] > t) right = 1;
            while (loc[right] < t) right++;
            const double *first = colors + 4 * (right - 1), *last = first + 4;
            double x[3], y[3], c[3];
            conic_lms(first, x); conic_lms(last, y);
            conic_join(x, y, .5, c);
            cone_response(first, a); cone_response(last, b); cone_response(c, mid);
        }
        double u = 2 * (t - loc[right - 1]) / (loc[right] - loc[right - 1]);
        const double *from = u < 1 ? a : mid, *to = u < 1 ? mid : b;
        if (u >= 1) u -= 1;
        for (int k = 0; k < 3; k++) src->texel[j][k] = ramp_half((float)(from[k] + u * (to[k] - from[k])));
    }
    return 1;
}

static inline double cone_parameter(const struct ramp_source *s, double x, double y) {
    double a = s->inverse.xx*x + s->inverse.xy*y + s->inverse.x0 - s->x;
    double b = s->inverse.yx*x + s->inverse.yy*y + s->inverse.y0 - s->y;
    if (!s->kind) return a*s->dx + b*s->dy;
    if (s->kind == 1) return sqrt(a*a + b*b)*s->dx;
    double angle = (atan2(b,a) - s->dx) / (2*M_PI);
    return angle - floor(angle);
}

static inline void cone_sample(const struct ramp_source *s, int step, float color[3], int smooth) {
    int i = (step + RampSteps - 128) >> 8;
    int l = i & 255, r = (i+1) & 255;
    if (s->kind != 2) {
        if (step <= 128) l = r = 0;
        if (step >= RampSteps - 128) l = r = 255;
    }
    float f = ((step + 128) & 255) * (1.f/256);
    for (int k = 0; k < 3; k++) {
        float v = s->texel[l][k] + f * (s->texel[r][k] - s->texel[l][k]);
        color[k] = smooth ? v : ramp_half(v);
    }
}
static inline int cone_step(double t) { return (int)nearbyint(fmin(1, fmax(0, t)) * RampSteps); }

int isim_host_gradient_sample(cairo_pattern_t *p, double x, double y, double rgb[3], int smooth) {
    const struct ramp_source *s = p ? cairo_pattern_get_user_data(p, &ramp_key) : NULL;
    if (!s) return 0;
    float v[3];
    cone_sample(s, cone_step(cone_parameter(s, x, y)), v, smooth);
    cone_rgb(v, rgb);
    for (int k = 0; k < 3; k++) rgb[k] = extended_code(rgb[k]);
    return 1;
}

struct ramp_pair { uint32_t shown, beyond; };
/* Both the decoded byte and the half-store transition depend on one
   integer only. Memoize within this paint. All nonzero indices produce
   positive values, so an unfilled entry is distinguishable from black. */
struct display_table { double decode[256], edge[256]; };
static inline double display_light(struct display_table *d, int code) {
    if (!d->decode[code] && code) d->decode[code] = ramp_linear(code / 255.);
    return d->decode[code];
}
/* A wide component can lose precision while several strong components
   remain smooth. Integrate the uncertainty of the three P3 converters.
   A triangular dither spans four neighbouring quantization cells. */
static void ramp_levels(double code, double weight[4], double light[4], struct display_table *table) {
    double prev = 0;
    for (int j = 0; j < 4; j++) {
        double level = floor(code) + (j - 1);
        double d = level - code + .5;
        double x = fmax(0, 1 - fabs(d) / 1.5);
        double cdf = .5 * x * x;
        if (d > 0) cdf = 1 - cdf;
        weight[j] = cdf - prev;
        light[j] = display_light(table, (int)fmin(255, fmax(0, level)));
        prev = cdf;
    }
}

/* Prefer a representative of a dense cluster over an average between
   clusters. A smooth shoulder discounts small neighbours, and the tail
   penalizes large departures even when the colour distribution is skewed. */
static double ramp_center(const double code[3], const double m[3], double center, struct display_table *table) {
    double w[3][4], light[3][4];
    for (int k = 0; k < 3; k++) {
        ramp_levels(254.25 * code[k], w[k], light[k], table);
        for (int j = 0; j < 4; j++) light[k][j] *= m[k];
    }
    int start = (int)fmax(0, floor(center) - 3), end = (int)fmin(255, floor(center) + 4);
    double error[8] = {0};
    for (int j = 0; j < 4; j++) for (int k = 0; k < 4; k++) {
        double ab = light[0][j] + light[1][k], p = w[0][j] * w[1][k];
        for (int l = 0; l < (m[2] ? 4 : 1); l++) {
            double prob = m[2] ? p * w[2][l] : p;
            if (prob <= 0) continue;
            double v = 255 * ramp_code(ab + light[2][l]);
            for (int a = start; a <= end; a++) {
                double d = fabs(v - a);
                double shoulder = smooth_unit((d - 1.75) / 1.5);
                double tail = fmax(0, d - 4);
                error[a - start] += prob * (d + 4 * shoulder + .1875 * tail * tail);
            }
        }
    }
    /* Blend adjacent alternatives continuously near a tie. Limit the
       change to the neighbourhood affected by display precision. */
    double best = error[0];
    for (int a = start; a <= end; a++) best = fmin(best, error[a - start]);
    double sum = 0, weight = 0;
    for (int a = start; a <= end; a++) {
        double t = exp(-6 * (error[a - start] - best));
        sum += (a - center) * t;
        weight += t;
    }
    return fmin(2, fmax(-2, sum / weight));
}

/* A continuous slope estimate across the small derivative jump at the
   sRGB knee keeps the uncertainty estimate smooth on moving ramps. */
static double ramp_resolve_slope(double code, double light) {
    return fmax(1 / 12.92, 2.4 * light / (code + .055));
}

/* Resolve nominal sRGB paint using a phase-independent colour estimate.
   The mean upward shift at black is one quarter of the dither width
   expressed in single component units. At high contrast a residual
   of the rounded P3 channels can be several sRGB levels. */
static uint32_t ramp_dithered_srgb(const double p3[3], struct display_table *table) {
    double code[3], slope[3];
    for (int i = 0; i < 3; i++) {
        double x = fmax(0, fmin(1, p3[i]));
        code[i] = ramp_code(x);
        slope[i] = ramp_resolve_slope(code[i], x);
    }
    uint32_t color = 255;
    for (int k = 0; k < 3; k++) {
        const double *m = from_p3[k];
        double light = m[0] * p3[0] + m[1] * p3[1] + m[2] * p3[2];
        double x = ramp_code(light), unit = ramp_resolve_slope(x, light);
        double variance = 0;
        for (int i = 0; i < 3; i++) {
            double a = m[i] * slope[i];
            variance += a * a;
        }
        double width = sqrt(variance) / unit;
        double v = fmax(254.5 * x, .25 * width);
        if (width > 1.5 && v > .25 * width && x < 1) {
            double support = fmin(1, (v - .25 * width) / 3) * fmin(1, 2 * width - 3);
            v += support * ramp_center(code, m, v, table);
        }
        color = color << 8 | (uint32_t)(fmax(0, fmin(255, v)) + .5);
    }
    return color;
}

/* Before the display truncates to a byte, each transfer-coded channel
   passes through a binary16 store. Find the actual changeover between
   adjacent high bytes. The incoming fragment can be on either side of
   that edge within half the largest spacing in the unit range. */
static double display_edge(int cut) {
    double boundary = (256 * cut - .5) / 65535;
    double level = ramp_half((float)boundary);
    int e;
    double m = frexp(level, &e);
    int above = high8(level) >= cut;
    if (above && m == .5) e--;  /* spacing below a power of two */
    return level + ldexp(above ? -.5 : .5, e - 11);
}

/* Display P3 has a wide primary triangle. In a saturated corner the
   difference of two rounded P3 components can move a weak sRGB channel
   several codes. In that case integrate the two adjacent display levels
   across the rounding interval. Keep the high byte when the result is
   well conditioned. The nominal conversion is exact on the grey axis. */
static uint32_t ramp_wide_display(const double p3[3], struct display_table *table) {
    double t[3], level[3][2], chosen[3], slope[3];
    int uncertain = 0;
    for (int k = 0; k < 3; k++) {
        double v = ramp_code(p3[k]);
        int cut = (int)fmin(255, fmax(1, floor(256 * v + .5)));
        slope[k] = ramp_resolve_slope(v, fmax(0, fmin(1, p3[k])));
        if (!table->edge[cut]) table->edge[cut] = display_edge(cut);
        t[k] = fmin(1, fmax(0, .5 + 2048 * (v - table->edge[cut])));
        int high = high8(ramp_half((float)v));
        chosen[k] = display_light(table, high);
        for (int j = 0; j < 2; j++)
            level[k][j] = display_light(table, cut - 1 + j);
        if (t[k] > 0 && t[k] < 1) uncertain = 1;
    }
    uint32_t pixel = 255;
    for (int k = 0; k < 3; k++) {
        const double *row = from_p3[k];
        double exact = row[0]*chosen[0] + row[1]*chosen[1] + row[2]*chosen[2];
        double byte = floor(255 * ramp_code(exact) + .5);
        if (uncertain) {
            double light = 0, scale = 0;
            for (int j = 0; j < 3; j++) {
                light += row[j] * fmax(0, fmin(1, p3[j]));
                scale += fabs(row[j]) * slope[j];
            }
            double sensitivity = scale / ramp_resolve_slope(ramp_code(light), light);
            double gain = smooth_unit((sensitivity - 1.5) / 1.5);
            if (gain > 0) {
                double mean = 0;
                for (int a = 0; a < 2; a++) for (int b = 0; b < 2; b++)
                for (int c = 0; c <= (row[2] != 0); c++) {
                    double mass = (a ? t[0] : 1-t[0]) * (b ? t[1] : 1-t[1]);
                    if (row[2]) mass *= c ? t[2] : 1-t[2];
                    if (!mass) continue;
                    double x = row[0]*level[0][a] + row[1]*level[1][b] + row[2]*level[2][c];
                    double d = floor(255 * ramp_code(x) + .5);
                    mean += d * mass;
                }
                byte += fmin(2, fmax(-2, (mean - byte) * gain));
            }
        }
        pixel = pixel << 8 | (uint32_t)(byte + .5);
    }
    return pixel;
}

static void ramp_display_p3(const double rgb[3], double p3[3]) {
    p3[0] = .822461969 * rgb[0] + .177538031 * rgb[1];
    p3[1] = .033194199 * rgb[0] + .966805801 * rgb[1];
    p3[2] = .017082631 * rgb[0] + .072397441 * rgb[1] + .910519928 * rgb[2];
}

static struct ramp_pair cone_pixel(const float v[3], double wide, struct display_table *table) {
    double linear[3], p3[3];
    cone_rgb(v, linear);
    uint32_t small = 0;
    if (wide < 1) {
        ramp_display_p3(linear, p3);
        small = ramp_dithered_srgb(p3, table);
        if (!wide) return (struct ramp_pair){small, 0xff808080};
    }
    /* Linear light and transfer-coded storage are both half precision.
       The store extends the linear toe through negative values. Retain
       the signed original for filtered layers and the glass backdrop. */
    double stored[3];
    for (int k = 0; k < 3; k++) {
        double code = ramp_half((float)extended_code(ramp_half((float)linear[k])));
        stored[k] = code <= .04045 ? code / 12.92 : ramp_linear(code);
    }
    ramp_display_p3(stored, p3);
    uint32_t large = ramp_wide_display(p3, table);
    struct ramp_pair pixel = {255,255};
    for (int k = 0; k < 3; k++) {
        int shift = (2 - k) * 8;
        double lo = small >> shift & 255, hi = large >> shift & 255;
        pixel.shown = pixel.shown << 8 | (uint32_t)(lo + wide * (hi - lo) + .5);
        double extra = gradient_excess(extended_code(linear[k]));
        pixel.beyond = pixel.beyond << 8 | high8(.5 + wide * (extra - .5));
    }
    return pixel;
}

/* The original vector samples give both the coverage and the limiting
   curve as a ramp leaves the display texture path. Cross-fade colours
   before multiplying by coverage, so over an arbitrary backdrop the
   edge of the path is still painted only once. */
struct ramp_transition {
    int n, cursor;
    const double *locs, *colors;
    double strength, shoulder, offset, span;
};
static struct ramp_pair ramp_cross(struct ramp_pair pair, struct ramp_transition *blend, int step) {
    if (blend->strength == 1) return pair;
    double phase = (double)step / RampSteps;
    double t = (phase - blend->offset) / blend->span;
    double c[4];
    /* Outside a partial turn, the two held ends meet in a one-texel
       transition. Reproduce the fallback's feather on both colour and
       coverage while mixing it with the texture. */
    double join = .5 * (1 + blend->span);
    if (t > 1 && blend->span <= 1 - 1. / RampTexels && fabs(phase - join) < .5 / RampTexels) {
        double f = .5 + (phase - join) * RampTexels;
        const double *start = blend->colors, *end = start + 4 * (blend->n - 1);
        double first[3], last[3];
        conic_lms(start, first);
        conic_lms(end, last);
        conic_join(last, first, f, c);
        c[3] = end[3] + f * (start[3] - end[3]);
    } else {
        if (t > 1 && phase > join) t = 0;
        conic_colour(blend->n, blend->locs, blend->colors, fmin(1, fmax(0, t)), &blend->cursor, c);
    }
    double a = fmin(1, fmax(0, c[3]));
    uint32_t out = (uint32_t)(255 * a + .5), beyond = 255;
    for (int k = 0; k < 3; k++) {
        int shift = 8 * (2 - k);
        double x = 255 * fmin(1, fmax(0, c[k]));
        double d = (pair.shown >> shift & 255) - x;
        double weight = blend->strength + blend->shoulder * (1 - smooth_unit(c[k]));
        out = out << 8 | (uint32_t)((x + weight * d) * a + .5);
        /* The signed plane can hold only [-.25, .25] beyond the
           gamut. Saturate the vector endpoint before mixing bytes,
           as in the standalone vector gradient. */
        double extra = 255 * fmin(1, fmax(0, gradient_excess(c[k])));
        double e = (pair.beyond >> shift & 255) - extra;
        beyond = beyond << 8 | (uint32_t)(extra + blend->strength * e + .5);
    }
    return (struct ramp_pair){out, beyond};
}

/* A translucent linear ramp can have negative components between
   two in-gamut stops. In a signed blend these darken the background.
   Move from that same source to the display sample before multiplying
   by alpha. Clamping first would expose as much as an eighth of the
   background in one frame when a texture becomes available. */
struct faded_ramp {
    const struct ramp_source *source;
    double wide, strength, shoulder;
    struct display_table table;
    float previous[3];
    uint32_t color;
};

static void fade_linear(struct faded_ramp *r, double t, double c[4]) {
    float v[3];
    cone_sample(r->source, cone_step(t), v, 0);
    if (!r->color || v[0] != r->previous[0] || v[1] != r->previous[1] || v[2] != r->previous[2]) {
        r->color = cone_pixel(v, r->wide, &r->table).shown;
        memcpy(r->previous, v, sizeof v);
    }
    for (int k = 0; k < 3; k++) {
        double value = (r->color >> (16 - 8*k) & 255) / 255.;
        double weight = r->strength + r->shoulder * (1 - smooth_unit(c[k]));
        c[k] += weight * (value - c[k]);
    }
}

struct sweep_sampler {
    cairo_matrix_t inv;
    double cx, cy, start, span, join, feather;
    double first[3], last[3];
    uint32_t begin, end;
    const double *locs, *rgba;
    int n, excess;
};
static uint32_t sweep_pixel(const struct sweep_sampler *, int *, double, double);

/* Large fills use the same samples as small fills. Keep a bounded band
   for Cairo and the projection for resampling under glass. */
struct gradient_band {
    cairo_matrix_t device;
    int x, y, w, h;
    struct ramp_source projection;
    struct ramp_pair *grid;
    struct sweep_sampler sweep;
};
static cairo_user_data_key_t band_key;

static uint32_t band_pixel(const struct gradient_band *b, double x, double y, int extra, int *cursor) {
    if (!b->grid) return sweep_pixel(&b->sweep, cursor, x, y);
    int j = cone_step(cone_parameter(&b->projection, x, y));
    return extra ? b->grid[j].beyond : b->grid[j].shown;
}

static void free_band(void *ptr) {
    struct gradient_band *b = ptr;
    free(b->grid);
    free(b);
}

/* A material requests only its own coarse grid. Match NEAREST and
   PAD on the original device grid, including a translated group. */
int isim_host_gradient_band(cairo_t *c, cairo_pattern_t *p, int extra) {
    const struct gradient_band *b = p ? cairo_pattern_get_user_data(p, &band_key) : NULL;
    if (!b) return 0;
    cairo_surface_t *s = cairo_get_target(c);
    if (cairo_status(c) || cairo_surface_get_type(s) != CAIRO_SURFACE_TYPE_IMAGE ||
        cairo_image_surface_get_format(s) != CAIRO_FORMAT_ARGB32) return 0;
    int cursor = 1;
    cairo_matrix_t inv, m;
    cairo_get_matrix(c, &inv);
    if (cairo_matrix_invert(&inv)) return 0;
    cairo_matrix_multiply(&m, &inv, &b->device);
    /* Cairo converts its image transform to 16.16 fixed point. */
    m.xx = nearbyint(65536 * m.xx) / 65536;
    m.yy = nearbyint(65536 * m.yy) / 65536;
    m.xy = nearbyint(65536 * m.xy) / 65536;
    m.yx = nearbyint(65536 * m.yx) / 65536;
    m.x0 = nearbyint(65536 * m.x0) / 65536;
    m.y0 = nearbyint(65536 * m.y0) / 65536;
    cairo_surface_flush(s);
    int w = cairo_image_surface_get_width(s), h = cairo_image_surface_get_height(s);
    for (int y = 0; y < h; y++) {
        uint32_t *row = (uint32_t *)(cairo_image_surface_get_data(s) + (size_t)y * cairo_image_surface_get_stride(s));
        for (int x = 0; x < w; x++) {
            double u = x + .5, v = y + .5;
            cairo_matrix_transform_point(&m, &u, &v);
            /* A copied backdrop can place the material grid between
               boundaries. NEAREST takes the preceding pixel at a tie. */
            u = fmin(b->x + b->w, fmax(b->x + 1, ceil(u))) - .5;
            v = fmin(b->y + b->h, fmax(b->y + 1, ceil(v))) - .5;
            row[x] = band_pixel(b, u, v, extra, &cursor);
        }
    }
    cairo_surface_mark_dirty(s);
    return 1;
}

static cairo_pattern_t *band_pattern(cairo_t *cr, int x, int y, int w, int h, size_t storage,
                                     struct gradient_band **out) {
    struct gradient_band *b = calloc(1, sizeof *b + storage);
    if (!b) return NULL;
    b->x = x; b->y = y; b->w = w; b->h = h;
    cairo_get_matrix(cr, &b->device);
    /* ARGB32, no more than 1 MiB even on the widest Cairo image. */
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, (int)fmin(h, 262144 / w));
    cairo_pattern_t *p = cairo_pattern_create_for_surface(s);
    cairo_surface_destroy(s);
    if (cairo_pattern_status(p) || cairo_pattern_set_user_data(p, &band_key, b, free_band)) {
        cairo_pattern_destroy(p); free(b); return NULL;
    }
    cairo_pattern_set_filter(p, CAIRO_FILTER_NEAREST);
    *out = b;
    return p;
}

static void paint_bands(cairo_t *cr, int whole, cairo_pattern_t *p, const struct gradient_band *b) {
    cairo_surface_t *s;
    cairo_pattern_get_surface(p, &s);
    int rows = cairo_image_surface_get_height(s), cursor = 1;
    /* OVER outside the band sees transparent black. Leave the
       original path and clip in place for antialiased coverage. */
    cairo_save(cr);
    cairo_identity_matrix(cr);
    for (int top = 0; top < b->h; top += rows) {
        cairo_surface_flush(s);
        for (int j = 0; j < rows; j++) {
            uint32_t *row = (uint32_t *)(cairo_image_surface_get_data(s) + (size_t)j * cairo_image_surface_get_stride(s));
            if (top + j >= b->h) memset(row, 0, (size_t)b->w * 4);
            else for (int i = 0; i < b->w; i++)
                row[i] = band_pixel(b, b->x + i + .5, b->y + top + j + .5, 0, &cursor);
        }
        cairo_surface_mark_dirty(s);
        cairo_matrix_t m;
        cairo_matrix_init_translate(&m, -b->x, -b->y - top);
        cairo_pattern_set_matrix(p, &m);
        cairo_set_source(cr, p);
        if (whole) cairo_paint(cr); else cairo_fill_preserve(cr);
    }
    cairo_restore(cr);
    cairo_pattern_set_extend(p, CAIRO_EXTEND_PAD);
}

/* Choose the sampler for the entire visible shape, then allocate just
   the intersection with the damage clip. */
static int sampled_bounds(cairo_t *cr, int mode, double *x, double *y, double *w, double *h, double *inset, int *large) {
    double l, t, r, b, x0, y0, x1, y1;
    if (!gradient_canvas(cr, &l, &t, &r, &b)) return 0;
    if (mode == 1) {
        /* The stroke can extend outside the path, or be an open line.
           Measure with the original transform for width, caps and joins. */
        cairo_stroke_extents(cr, &x0, &y0, &x1, &y1);
        double xs[] = {x0, x1, x0, x1}, ys[] = {y0, y0, y1, y1};
        for (int i = 0; i < 4; i++) cairo_user_to_device(cr, &xs[i], &ys[i]);
        l = fmax(l, floor(fmin(fmin(xs[0], xs[1]), fmin(xs[2], xs[3]))));
        t = fmax(t, floor(fmin(fmin(ys[0], ys[1]), fmin(ys[2], ys[3]))));
        r = fmin(r, ceil(fmax(fmax(xs[0], xs[1]), fmax(xs[2], xs[3]))));
        b = fmin(b, ceil(fmax(fmax(ys[0], ys[1]), fmax(ys[2], ys[3]))));
    }
    cairo_save(cr);
    cairo_identity_matrix(cr);
    cairo_clip_extents(cr, &x0, &y0, &x1, &y1);
    if (mode == 0) {
        double xl, yt, xr, yb;
        cairo_fill_extents(cr, &xl, &yt, &xr, &yb);
        if (inset) *inset = fmax(fmax(xl - l, yt - t), fmax(r - xr, b - yb));
        l = fmax(l, floor(xl)); t = fmax(t, floor(yt));
        r = fmin(r, ceil(xr)); b = fmin(b, ceil(yb));
    }
    cairo_restore(cr);
    if (!gradient_coordinates(l, t, r, b)) return 0;
    *large = !gradient_fits(l, t, r, b);
    *x = fmax(l, floor(x0)); *y = fmax(t, floor(y0));
    *w = fmin(r, ceil(x1)) - *x; *h = fmin(b, ceil(y1)) - *y;
    return *w > 0 && *h > 0;
}

static void retain_ramp_source(cairo_pattern_t *p, const struct ramp_source *source) {
    struct ramp_source *copy = malloc(sizeof *copy);
    if (!copy) return;
    *copy = *source;
    if (cairo_pattern_set_user_data(p, &ramp_key, copy, free)) free(copy);
}

/* The filter has 256 phases per texel. Tabulate the display conversion
   once and reuse it across the paint, including clipped or tiled draws.
   Axial ramps need only a strip of device-centred samples. */
static __attribute__((noinline)) int paint_cones(cairo_t *cr, int whole, int kind, const double *g, int count,
                       int n, const double *loc, const double *rgba, const cairo_matrix_t *matrix,
                       int direct, double *scale) {
    if (cairo_get_operator(cr) != CAIRO_OPERATOR_OVER || n < 2 || n > GradientSampleLimit ||
        count < 2 || count > 128 || loc[0] != 0 || loc[n - 1] != 1) return 0;
    double alpha = 1, excursion = 0, outside = 0, headroom[3] = {0};
    double spread = 0;
    for (int i = 0; i < n + count; i++) {
        if (i && i < n && !(loc[i] >= loc[i-1])) return 0;
        const double *c = rgba + (size_t)4 * i;
        if (!(c[3] > .875 && c[3] <= 1)) return 0;
        alpha = fmin(alpha, c[3]);
        for (int k = 0; k < 3; k++) {
            if (!isfinite(c[k])) return 0;
            double d = fmax(-c[k], c[k] - 1);
            if (i < n) {
                spread = fmax(spread, fabs(c[k] - rgba[k]));
                headroom[k] = fmax(headroom[k], fabs(1 - c[k]));
                excursion = fmax(excursion, d);
            } else outside = fmax(outside, d);
        }
    }
    /* A primary can sit along a face of the gamut for an entire
       colour transition. At that edge conversion to the display
       primaries can amplify rounding in a much darker channel even
       without clipping. Preserve the high channel's vector limit. */
    double face = fmin(headroom[0], fmin(headroom[1], headroom[2]));
    double grazing = smooth_unit(1 - 255 * face);
    if (!spread) return 0;
    if (!(excursion > .5 / 65535 || grazing > 0)) {
        /* A standalone gradient fills a rectangle. Approximate its
           intermediate sRGB resolve as in ramp_dithered_srgb. A shape
           fill has a coverage mask and keeps Cairo's ordinary rounding. */
        if (!whole && kind != 2) {
            cairo_path_t *path = cairo_copy_path(cr);
            int rectangle = host_rectangular_path(path);
            cairo_path_destroy(path);
            if (!rectangle) return 0;
            double strength = smooth_unit(255 * spread) * smooth_unit(1 - 8 * (1 - alpha))
                            * smooth_unit(255 * face - 1);
            *scale = 1 - strength * (.5 / 255);
        }
        return 0;
    }
    struct ramp_source source;
    if (!cone_texture(&source, kind, g, count, loc + n, rgba + (size_t)4 * n, matrix)) return 0;
    /* Match the coverage and gamut shoulders of the SwiftUI fallback. */
    double weight = smooth_unit(1 - fmax(16 * outside, 8 * (1 - alpha)));
    double extended = smooth_unit(255 * (excursion - .5 / 65535));
    double offset = kind == 1 ? g[2] / g[5] : 0;
    double span = kind == 2 ? (g[3] - g[2]) / (2 * M_PI) : 1 - offset;
    cairo_surface_t *target = cairo_get_group_target(cr);
    if (cairo_surface_get_type(target) != CAIRO_SURFACE_TYPE_IMAGE) return 0;
    double sx, sy, ox, oy;
    cairo_surface_get_device_scale(target, &sx, &sy);
    cairo_surface_get_device_offset(target, &ox, &oy);
    if (sx != 1 || sy != 1 || ox != floor(ox) || oy != floor(oy)) return 0;
    cairo_matrix_t m, inv;
    cairo_get_matrix(cr, &m);
    inv = m;
    if (cairo_matrix_invert(&inv)) return 0;
    struct ramp_source device = source;
    cairo_matrix_multiply(&device.inverse, &inv, &source.inverse);
    double dx = device.inverse.xx * source.dx + device.inverse.yx * source.dy;
    double dy = device.inverse.xy * source.dx + device.inverse.yy * source.dy;
    int axial = !kind && (dx == 0 || dy == 0);
    /* A few extended levels should not make every other channel jump
       to a new rounding policy at once. Centre the transition on the
       same gamut boundary as vector paint, over two display levels. */
    double wide = smooth_unit(.5 + (excursion - .01) * 127.5);
    if (!kind) {
        double rate = hypot(dx, dy);
        if (!(rate > 0 && rate < 1./32)) return 0;
        weight *= smooth_unit(1 / (32 * rate) - 1);
    }
    if (!(weight > 0)) return 0;
    struct ramp_transition blend = {n, 1, loc, rgba, weight * extended, weight * (1 - extended) * grazing, offset, span};
    double x0, y0, w, h, inset = 0;
    int large;
    if (!sampled_bounds(cr, whole ? 2 : 0, &x0, &y0, &w, &h, &inset, &large)) return 0;
    /* A full backing fills the display directly. Resolve smaller
       in-gamut fills on their intermediate sRGB surface instead. */
    wide += (1 - wide) * smooth_unit(1 - inset * .5);
    if (alpha < 1 && !kind && direct && excursion > .5 / 65535) {
        struct faded_ramp fade = { .source = &source, .wide = wide, .strength = blend.strength,
                                   .shoulder = blend.shoulder };
        if (translucent_linear(cr, whole ? 2 : 0, g, n, loc, rgba, 1, &fade)) return 1;
    }
    double constant_span = dx ? h : w;
    if (axial && !dx) w = 1;
    if (axial && !dy) h = 1;

    int bands = large && !axial;
    cairo_surface_t *shown = bands ? NULL : cairo_image_surface_create(alpha < 1 ? CAIRO_FORMAT_ARGB32 : CAIRO_FORMAT_RGB24, (int)w, (int)h);
    cairo_surface_t *beyond = !bands && wide && alpha == 1 ? cairo_image_surface_create(CAIRO_FORMAT_RGB24, (int)w, (int)h) : NULL;
    int sparse = !bands && !axial && w * h < RampSteps;
    struct ramp_pair *grid = axial ? NULL : sparse ? calloc(RampSteps + 1, sizeof *grid) :
                                             malloc((RampSteps + 1) * sizeof *grid);
    if ((shown && cairo_surface_status(shown)) || (beyond && cairo_surface_status(beyond)) || (!axial && !grid)) {
        free(grid);
        cairo_surface_destroy(shown);
        cairo_surface_destroy(beyond);
        return 0;
    }
    struct display_table table = {0};
    if (grid) {
        int first = 0, last = RampSteps;
        if (sparse) {
            /* On small clips, mark only sampled phases and briefly keep
               their indices in the unpainted surface. This works for
               all three projections, even across angular wraparound. */
            first = RampSteps; last = 0;
            for (int y = 0; y < (int)h; ++y) {
                uint32_t *row = (uint32_t *)(cairo_image_surface_get_data(shown) + (size_t)y * cairo_image_surface_get_stride(shown));
                for (int x = 0; x < (int)w; ++x) {
                    int j = cone_step(cone_parameter(&device, x0+x+.5, y0+y+.5));
                    row[x] = j;
                    grid[j].shown = 1;
                    if (j < first) first = j;
                    if (j > last) last = j;
                }
            }
        }
        float prev[3] = {-1,-1,-1};
        int prior = -1;
        struct ramp_pair pair = {0};
        for (int j = first; j <= last; j++) {
            if (sparse && !grid[j].shown) continue;
            /* Each interpolated channel is monotonic between two texel
               centres. If the last rounded tuple of the next eight equals
               the previous tuple, all eight have the same texture sample.
               A cross-fade still has varying coverage or fallback colour. */
            if (!sparse && blend.strength == 1 && j && !(j & 7) && j < RampSteps && (j & 255) != 128) {
                float end[3];
                cone_sample(&source, j+7, end, 0);
                if (end[0] == prev[0] && end[1] == prev[1] && end[2] == prev[2]) {
                    for (int k = 0; k < 8; ++k) grid[j+k] = pair;
                    j += 7;
                    continue;
                }
            }
            float v[3];
            cone_sample(&source, j, v, 0);
            if (prior < 0 || v[0]!=prev[0] || v[1]!=prev[1] || v[2]!=prev[2]) {
                pair = cone_pixel(v, wide, &table);
                prior = j;
                for (int k = 0; k < 3; k++) prev[k] = v[k];
            }
            grid[j] = ramp_cross(pair, &blend, j);
        }
    }
    if (bands) {
        struct gradient_band *b;
        cairo_pattern_t *p = band_pattern(cr, x0, y0, w, h, 0, &b);
        if (!p) { free(grid); return 0; }
        b->grid = grid;
        b->projection = device;
        paint_bands(cr, whole, p, b);
        if (alpha == 1) {
            if (blend.strength == 1) retain_ramp_source(p, &source);
            /* Both planes live in the same phase table. */
            isim_host_wide_gradient(p, wide ? p : NULL, whole);
        }
        cairo_pattern_destroy(p);
        return 1;
    }
    /* Padded ends of an axial strip can reuse their preceding phase. */
    int previous = -1;
    struct ramp_pair last = {0};
    for (int y = 0; y < (int)h; y++) {
        uint32_t *row = (uint32_t *)(cairo_image_surface_get_data(shown)+(size_t)y*cairo_image_surface_get_stride(shown));
        uint32_t *ext = beyond ? (uint32_t *)(cairo_image_surface_get_data(beyond)+(size_t)y*cairo_image_surface_get_stride(beyond)) : NULL;
        for (int x = 0; x < (int)w; x++) {
            int j = sparse ? (int)row[x] : cone_step(cone_parameter(&device, x0+x+.5, y0+y+.5));
            struct ramp_pair pair;
            if (grid) pair = grid[j];
            else if (j == previous) pair = last;
            else {
                float v[3];
                cone_sample(&source, j, v, 0);
                pair = ramp_cross(cone_pixel(v, wide, &table), &blend, j);
                previous = j;
                last = pair;
            }
            row[x] = pair.shown;
            if (ext) ext[x] = pair.beyond;
        }
    }
    free(grid);
    cairo_surface_mark_dirty(shown);
    if (beyond) cairo_surface_mark_dirty(beyond);
    cairo_pattern_t *p = cairo_pattern_create_for_surface(shown);
    cairo_pattern_t *ex = beyond ? cairo_pattern_create_for_surface(beyond) : NULL;
    cairo_surface_destroy(shown); cairo_surface_destroy(beyond);
    m.x0 -= x0; m.y0 -= y0;
    cairo_pattern_set_matrix(p, &m);
    cairo_pattern_set_filter(p, CAIRO_FILTER_NEAREST);
    cairo_pattern_set_extend(p, CAIRO_EXTEND_PAD);
    if (ex) {
        cairo_pattern_set_matrix(ex, &m);
        cairo_pattern_set_filter(ex, CAIRO_FILTER_NEAREST);
        cairo_pattern_set_extend(ex, CAIRO_EXTEND_PAD);
    }
    int ok = !cairo_pattern_status(p) && (!ex || !cairo_pattern_status(ex));
    if (ok) {
        if (blend.strength == 1 && alpha == 1) retain_ramp_source(p, &source);
        /* PAD makes the one-pixel axis constant. Map the full device
           span into that pixel so Cairo can scale the strip instead of
           fetching its padded edge for every pixel. Keep the varying
           coordinate and the retained gradient's matrix unchanged. */
        if (axial && alpha == 1) {
            cairo_matrix_t fill = m;
            if (!dx) {
                fill.xx /= constant_span; fill.xy /= constant_span; fill.x0 /= constant_span;
            } else {
                fill.yx /= constant_span; fill.yy /= constant_span; fill.y0 /= constant_span;
            }
            cairo_matrix_t check = fill;
            if (!cairo_matrix_invert(&check)) cairo_pattern_set_matrix(p, &fill);
        }
        cairo_save(cr);
        cairo_set_source(cr, p);
        if (whole) cairo_paint(cr); else cairo_fill_preserve(cr);
        cairo_restore(cr);
        if (axial && alpha == 1) cairo_pattern_set_matrix(p, &m);
        if (alpha == 1) isim_host_wide_gradient(p, ex, whole);
    }
    cairo_pattern_destroy(p); cairo_pattern_destroy(ex);
    return ok;
}

/* Reuse the previous interval along a scanline. A stop itself belongs
   to the interval on its left, even across a tile boundary. */
static void conic_colour(int n, const double *locs, const double *rgba, double t, int *i, double c[4]) {
    if (locs[*i - 1] >= t || t > locs[*i]) {
        int lo = 0, hi = n - 1;
        while (hi - lo > 1) {
            int mid = lo + (hi - lo) / 2;
            if (locs[mid] < t) lo = mid; else hi = mid;
        }
        *i = hi;
    }
    color_at(2, locs + *i - 1, rgba + 4 * (*i - 1), t, c);
}

static uint32_t conic_pixel(const double c[4], int excess) {
    uint32_t alpha = (uint32_t)(255 * c[3] + .5), p = alpha;
    for (int k = 0; k < 3; k++) {
        unsigned v = high8(excess ? gradient_excess(c[k]) : c[k]);
        p = p << 8 | (alpha == 255 ? v : (v * alpha + 127) / 255);
    }
    return p;
}

static uint32_t sweep_pixel(const struct sweep_sampler *s, int *cursor, double x, double y) {
    double dx = x - s->cx, dy = y - s->cy;
    double a = atan2(s->inv.yx * dx + s->inv.yy * dy, s->inv.xx * dx + s->inv.xy * dy) - s->start;
    if (a < 0) a += 2 * M_PI;
    if (a >= 2 * M_PI) a -= 2 * M_PI;
    double c[4];
    if (a < s->span) conic_colour(s->n, s->locs, s->rgba, a / s->span, cursor, c);
    else if (fabs(a - s->join) < s->feather) {
        double f = .5 + (a - s->join) / (2 * s->feather);
        conic_join(s->last, s->first, f, c);
        double alpha = s->rgba[4 * (s->n - 1) + 3];
        c[3] = alpha + f * (s->rgba[3] - alpha);
    } else return a < s->join ? s->end : s->begin;
    return conic_pixel(c, s->excess);
}

/* Mesh triangles share the pole and overwrite one another there. Sample
   the inverse transform at device pixel centres instead, independent of
   the damaged area. Cairo still applies the path, clip and operator. */
static cairo_pattern_t *sampled_conic(cairo_t *cr, int mode, const double *g, int n, const double *locs,
                                       const double *rgba, const cairo_matrix_t *toUser, int excess) {
    cairo_surface_t *target = cairo_get_group_target(cr);
    double span = g[3] - g[2];
    if (cairo_surface_get_type(target) != CAIRO_SURFACE_TYPE_IMAGE || n < 2 ||
        !(span > 0 && span <= 2 * M_PI + 1e-12) || locs[0] != 0 || locs[n - 1] != 1) return NULL;
    int translucent = 0;
    for (int i = 0; i < n; i++) {
        const double *c = rgba + 4 * i;
        if (!(c[3] >= 0 && c[3] <= 1) || (i && !(locs[i] >= locs[i - 1]))) return NULL;
        if (c[3] < 1) translucent = 1;
        for (int k = 0; k < 3; k++) if (!(fabs(c[k]) <= 2)) return NULL;
    }
    double sx, sy, ox, oy;
    cairo_surface_get_device_scale(target, &sx, &sy);
    cairo_surface_get_device_offset(target, &ox, &oy);
    if (sx != 1 || sy != 1 || ox != floor(ox) || oy != floor(oy)) return NULL;
    cairo_matrix_t m, inv;
    cairo_get_matrix(cr, &m);
    cairo_matrix_multiply(&inv, toUser, &m);
    double cx = g[0], cy = g[1];
    cairo_matrix_transform_point(&inv, &cx, &cy);
    if (!(isfinite(cx) && isfinite(cy)) || cairo_matrix_invert(&inv)) return NULL;

    double x0, y0, w, h;
    int large;
    if (!sampled_bounds(cr, mode, &x0, &y0, &w, &h, NULL, &large)) return NULL;
    struct sweep_sampler sweep = { .inv = inv, .cx = cx, .cy = cy, .start = remainder(g[2], 2 * M_PI),
        .span = span, .join = M_PI + span / 2, .locs = locs, .rgba = rgba, .n = n, .excess = excess,
        .begin = conic_pixel(rgba, excess), .end = conic_pixel(rgba + 4 * (n - 1), excess) };
    if (sweep.join - span >= M_PI / 256 && isim_os_version() >= 260000) {
        sweep.feather = M_PI / 256;
        conic_lms(rgba, sweep.first);
        conic_lms(rgba + 4 * (n - 1), sweep.last);
    }
    if (large) {
        if (mode == 1 || n > GradientSampleLimit || cairo_get_operator(cr) != CAIRO_OPERATOR_OVER) return NULL;
        struct gradient_band *b;
        size_t bytes = (size_t)n * sizeof *locs;
        cairo_pattern_t *p = band_pattern(cr, x0, y0, w, h, 5 * bytes, &b);
        if (!p) return NULL;
        double *stops = (double *)(b + 1);
        b->sweep = sweep;
        b->sweep.locs = memcpy(stops, locs, bytes);
        b->sweep.rgba = memcpy(stops + n, rgba, 4 * bytes);
        return p;
    }
    /* A fading sweep must keep the same pole and seam as its opaque
       limit. Mesh triangles choose a different side of the join. */
    cairo_surface_t *s = cairo_image_surface_create(translucent ? CAIRO_FORMAT_ARGB32 : CAIRO_FORMAT_RGB24, (int)w, (int)h);
    if (cairo_surface_status(s)) { cairo_surface_destroy(s); return NULL; }
    unsigned char *data = cairo_image_surface_get_data(s);
    int stride = cairo_image_surface_get_stride(s);
    int i = 1;
    for (int y = 0; y < h; y++) {
        uint32_t *row = (uint32_t *)(data + (size_t)y * stride);
        for (int x = 0; x < w; x++) row[x] = sweep_pixel(&sweep, &i, x0 + x + .5, y0 + y + .5);
    }
    cairo_surface_mark_dirty(s);
    cairo_pattern_t *p = cairo_pattern_create_for_surface(s);
    cairo_surface_destroy(s);
    m.x0 -= x0; m.y0 -= y0;
    cairo_pattern_set_matrix(p, &m);
    cairo_pattern_set_filter(p, CAIRO_FILTER_NEAREST);
    cairo_pattern_set_extend(p, CAIRO_EXTEND_PAD);
    if (cairo_pattern_status(p)) { cairo_pattern_destroy(p); return NULL; }
    return p;
}

static cairo_pattern_t *make_gradient(cairo_t *cr, int mode, int kind, const double *geom, int n, const double *locs, const double *rgba,
                                      int extend, const cairo_matrix_t *toUser, int split, double high_byte, const double *original, double scale) {
    cairo_pattern_t *p;
    if (kind == 2 && extend == 1) {
        p = sampled_conic(cr, mode, geom, n, locs, original ? original : rgba, toUser, original != NULL);
        if (p) return p;
    }
    if (kind == 2) p = make_conic(cr, geom, n, locs, rgba, extend, toUser);
    else {
        p = kind == 1 ? cairo_pattern_create_radial(geom[0], geom[1], fmax(0, geom[2]), geom[3], geom[4], fmax(0, geom[5]))
                      : cairo_pattern_create_linear(geom[0], geom[1], geom[2], geom[3]);
        for (int i = 0; i < n; i++) {
            const double *c = rgba + 4 * i;
            double t = fmin(1, fmax(0, locs[i]));
            if (i && (split || original) && locs[i - 1] >= 0 && locs[i] <= 1 && locs[i - 1] < locs[i])
                gradient_crossings(p, locs[i - 1], locs[i], (original ? original : rgba) + 4 * (i - 1), original != NULL, high_byte);
            if (high_byte > 0) cairo_pattern_add_color_stop_rgb(p, t, gradient_channel_blend(c[0], high_byte),
                                                                      gradient_channel_blend(c[1], high_byte),
                                                                      gradient_channel_blend(c[2], high_byte));
            else cairo_pattern_add_color_stop_rgba(p, t, scale * c[0], scale * c[1], scale * c[2], c[3]);
        }
        cairo_pattern_set_extend(p, extend == 1 ? CAIRO_EXTEND_PAD : extend == 2 ? CAIRO_EXTEND_REPEAT : extend == 3 ? CAIRO_EXTEND_REFLECT : CAIRO_EXTEND_NONE);
    }
    cairo_matrix_t inv = *toUser;
    if (cairo_matrix_invert(&inv) == CAIRO_STATUS_SUCCESS) cairo_pattern_set_matrix(p, &inv);
    return p;
}
/* An opaque gradient through colours outside sRGB is clipped on screen, but glass over it works from the full
   colours, as a wide-gamut display does. Hand it what the clipping removes, stored as .5 + 2 x the difference.
   Other opaque gradients hide what was there. */
static void keep_wide(cairo_t *cr, cairo_pattern_t *shown, int whole, int kind, const double *geom, int n, const double *locs, const double *rgba, int extend, const cairo_matrix_t *toUser) {
    int wide = 0;
    for (int i = 0; i < 4 * n; i++) {
        if (i % 4 == 3 ? rgba[i] < 1 : !isfinite(rgba[i])) return;
        if (i % 4 < 3 && extended_channel(rgba[i])) wide = 1;
    }
    double *beyond = wide && cairo_get_operator(cr) == CAIRO_OPERATOR_OVER ? malloc(sizeof *beyond * 4 * (size_t)n) : NULL;
    for (int i = 0; beyond && i < 4 * n; i++) beyond[i] = i % 4 == 3 ? 1 : gradient_excess(rgba[i]);
    cairo_pattern_t *p = beyond ? make_gradient(cr, whole ? 2 : 0, kind, geom, n, locs, beyond, extend, toUser, 1, 0, rgba, 1) : NULL;
    isim_host_wide_gradient(shown, p, whole);
    cairo_pattern_destroy(p);
    free(beyond);
}

/* Paints the current path (kept) with a gradient: mode 0 fill, 1 stroke (line width lw), 2 paint the clip area.
   kind 0 linear (geom x0 y0 x1 y1), 1 radial (cx0 cy0 r0 cx1 cy1 r1), 2 conic (cx cy startAngle endAngle; radians,
   y-down, so increasing angles turn clockwise on screen). n stops: locations locs[n] (ascending, 0...1) and
   rgba[4n] (straight alpha). extend: 0 none, 1 pad, 2 repeat, 3 reflect. matrix: optional [a b c d tx ty] mapping
   gradient space to user space (elliptical gradients). */
ISIM_GUEST_ABI void isim_path_gradient(int mode, int kind, const double *geom, int n, const double *locs, const double *rgba, int extend, double lw, const double *matrix) {
    cairo_t *cr = isim_host_cairo();
    if (n <= 0 || !geom || !locs || !rgba) return;
    cairo_matrix_t toUser;
    if (matrix) cairo_matrix_init(&toUser, matrix[0], matrix[1], matrix[2], matrix[3], matrix[4], matrix[5]);
    else cairo_matrix_init_identity(&toUser);
    /* The SwiftUI bridge tags padded perceptual textures with bit 2.
       Ordinary gradients and hand-authored layer stops retain their
       normal rounding, even when consecutive stops have equal colors. */
    int source = 0;
    if (extend > 5 && (extend & 7) == 5) {
        source = extend >> 3;
        if (source >= n) return;
        n -= source;
        extend = 5;
    }
    int sampled = extend == 5;
    if (sampled) extend = 1;
    double excursion = 0;
    enum ramp_range range = kind == 2 && !sampled ? OrdinaryRamp : ramp_range(n, rgba, &excursion);
    double scale = 1;
    if (source && mode != 1 && isim_os_version() >= 260000 &&
        paint_cones(cr, mode == 2, kind, geom, source, n, locs, rgba, &toUser, !matrix, &scale)) return;
    if (range == OrdinaryRamp && kind == 0 && !matrix && extend == 1 &&
        translucent_linear(cr, mode, geom, n, locs, rgba, sampled, NULL)) return;
    int strip = range != OrdinaryRamp && kind == 0 && !matrix && extend == 1;
    double *soft = sampled && range != OrdinaryRamp && mode != 1 && extend == 1 && n > 2 && n <= GradientSampleLimit
                   && isim_os_version() >= 260000 ? malloc(4 * sizeof *rgba * (size_t)n) : NULL;
    if (soft) padded_average(kind, geom, n, locs, rgba, excursion, !strip, soft);
    const double *shown = soft ? soft : rgba;
    if (kind == 2) range = OrdinaryRamp;
    cairo_save(cr);
    if (mode == 1) cairo_set_line_width(cr, lw);
    cairo_pattern_t *p = strip ? wide_linear(cr, geom, n, locs, shown, range, sampled ? rgba : NULL) : NULL;
    if (!p) {
        if (soft && strip) padded_average(kind, geom, n, locs, rgba, excursion, 1, soft);
        /* Split gamut crossings for any opaque overshoot so Cairo does not pre-clip
           stops before interpolation; keep slight overshoots (<= .01) on ordinary
           rounding and fade high-byte quantisation smoothly over (.01, .02]. */
        double hb = range == ExtendedRamp ? smooth_unit((excursion - .01) / .01) : 0;
        p = make_gradient(cr, mode, kind, geom, n, locs, shown, extend, &toUser, range != OrdinaryRamp, hb, NULL, scale);
    }
    free(soft);
    const struct gradient_band *band = kind == 2 ? cairo_pattern_get_user_data(p, &band_key) : NULL;
    if (band) {
        cairo_restore(cr);
        paint_bands(cr, mode == 2, p, band);
        keep_wide(cr, p, mode == 2, kind, geom, n, locs, rgba, extend, &toUser);
        cairo_pattern_destroy(p);
        return;
    }
    cairo_set_source(cr, p);
    if (mode == 1) cairo_stroke_preserve(cr);
    else if (mode == 2) cairo_paint(cr);
    else cairo_fill_preserve(cr);
    cairo_restore(cr);
    if (mode != 1) keep_wide(cr, p, mode == 2, kind, geom, n, locs, rgba, extend, &toUser);
    cairo_pattern_destroy(p);
}
