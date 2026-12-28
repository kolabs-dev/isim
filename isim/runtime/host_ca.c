/*
 * libisim_host Core Animation helpers: perspective (projective) image warps for CATransform3D layers and
 * blurred drop shadows (CALayer shadows, shadowPath).
 *
 *  - isim_image_draw_quad: maps a raster image onto a quadrilateral of the current user space with the
 *    homography that sends the image's corners to the quad's corners (a true perspective warp, bilinear
 *    sampling, computed per device pixel inside the quad's bounding box and the clip).
 *  - isim_gfx_pop_group_shadow: pops a group whose alpha is the shadow's shape and paints it blurred
 *    (3-pass box blur ~ a Gaussian), tinted and offset, under whatever is drawn next.
 */
#define _GNU_SOURCE
#include "guest_abi.h"
#include <cairo.h>
#include <math.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <pthread.h>
#include <string.h>

cairo_t *isim_host_cairo(void);
void isim_host_effect_popped(cairo_pattern_t *pat, double alpha, int changed, cairo_pattern_t *mask);    /* host.c */
void isim_host_paint_group(cairo_t *ctx, cairo_surface_t *group, double alpha);    /* host.c */
struct backdrop_layer *isim_host_backdrop_layers(cairo_surface_t *group, int x, int y, int w, int h);    /* host.c */
uint32_t isim_host_backdrop_pixel(const struct backdrop_layer *layer, int x, int y, uint32_t p);
cairo_surface_t *isim_host_intrinsic_mask(cairo_surface_t *s);    /* host.c, borrowed */
cairo_t *isim_host_swap_cairo(cairo_t *n);
cairo_surface_t *isim_image_surface(int handle);      /* host_image.c: raster surface of a handle (NULL otherwise) */

/* homography H (3x3, row-major) with H * (u, v, 1) ~ (x, y, 1) for the unit square corners (0,0) (1,0) (1,1) (0,1) */
static int square_to_quad(const double q[8], double H[9]) {
    double x0 = q[0], y0 = q[1], x1 = q[2], y1 = q[3], x2 = q[4], y2 = q[5], x3 = q[6], y3 = q[7];
    double dx1 = x1 - x2, dx2 = x3 - x2, dy1 = y1 - y2, dy2 = y3 - y2;
    double sx = x0 - x1 + x2 - x3, sy = y0 - y1 + y2 - y3;
    double g = 0, h = 0;
    if (fabs(sx) > 1e-9 || fabs(sy) > 1e-9) {
        double den = dx1 * dy2 - dx2 * dy1;
        if (!isfinite(den) || fabs(den) < 1e-12) return 0;
        g = (sx * dy2 - dx2 * sy) / den;
        h = (dx1 * sy - sx * dy1) / den;
    }
    H[0] = x1 - x0 + g * x1; H[1] = x3 - x0 + h * x3; H[2] = x0;
    H[3] = y1 - y0 + g * y1; H[4] = y3 - y0 + h * y3; H[5] = y0;
    H[6] = g; H[7] = h; H[8] = 1;
    return 1;
}
static int invert3(const double m[9], double o[9]) {
    double det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
    if (!isfinite(det) || fabs(det) < 1e-15) return 0;
    o[0] = (m[4] * m[8] - m[5] * m[7]) / det; o[1] = (m[2] * m[7] - m[1] * m[8]) / det; o[2] = (m[1] * m[5] - m[2] * m[4]) / det;
    o[3] = (m[5] * m[6] - m[3] * m[8]) / det; o[4] = (m[0] * m[8] - m[2] * m[6]) / det; o[5] = (m[2] * m[3] - m[0] * m[5]) / det;
    o[6] = (m[3] * m[7] - m[4] * m[6]) / det; o[7] = (m[1] * m[6] - m[0] * m[7]) / det; o[8] = (m[0] * m[4] - m[1] * m[3]) / det;
    return 1;
}

/* Draws raster image `handle` onto the quad (x0 y0 = image top-left, x1 y1 top-right, x2 y2 bottom-right, x3 y3
   bottom-left; current user space) with a perspective warp. */
ISIM_GUEST_ABI void isim_image_draw_quad(int handle, const double *quad, double alpha) {
    cairo_t *cr = isim_host_cairo();
    cairo_surface_t *src = isim_image_surface(handle);
    if (!cr || !src || !quad || !(alpha > 0)) return;
    cairo_surface_flush(src);
    int sw = cairo_image_surface_get_width(src), sh = cairo_image_surface_get_height(src), sstride = cairo_image_surface_get_stride(src) / 4;
    if (sw <= 0 || sh <= 0) return;
    const uint32_t *spx = (const uint32_t *)cairo_image_surface_get_data(src);
    /* the quad in device space */
    double d[8];
    for (int i = 0; i < 4; i++) {
        d[2 * i] = quad[2 * i]; d[2 * i + 1] = quad[2 * i + 1];
        cairo_user_to_device(cr, &d[2 * i], &d[2 * i + 1]);
        if (!isfinite(d[2 * i]) || !isfinite(d[2 * i + 1])) return;
    }
    double H[9], Hi[9];
    if (!square_to_quad(d, H) || !invert3(H, Hi)) return;
    double bx0 = d[0], by0 = d[1], bx1 = d[0], by1 = d[1];
    for (int i = 1; i < 4; i++) { bx0 = fmin(bx0, d[2 * i]); bx1 = fmax(bx1, d[2 * i]); by0 = fmin(by0, d[2 * i + 1]); by1 = fmax(by1, d[2 * i + 1]); }
    /* limit to the clip (device space) */
    double cx0, cy0, cx1, cy1;
    cairo_save(cr); cairo_identity_matrix(cr); cairo_clip_extents(cr, &cx0, &cy0, &cx1, &cy1); cairo_restore(cr);
    bx0 = fmax(bx0, cx0); by0 = fmax(by0, cy0); bx1 = fmin(bx1, cx1); by1 = fmin(by1, cy1);
    if (!(bx1 > bx0 && by1 > by0) || bx0 < INT_MIN || by0 < INT_MIN || bx1 > INT_MAX || by1 > INT_MAX) return;
    int X0 = (int)floor(bx0), Y0 = (int)floor(by0), X1 = (int)ceil(bx1), Y1 = (int)ceil(by1);
    if (((double)X1 - X0) * ((double)Y1 - Y0) > 40000000) return;
    int W = X1 - X0, Hh = Y1 - Y0;
    cairo_surface_t *dst = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, Hh);
    if (cairo_surface_status(dst) != CAIRO_STATUS_SUCCESS) { cairo_surface_destroy(dst); return; }
    uint32_t *dpx = (uint32_t *)cairo_image_surface_get_data(dst); int dstride = cairo_image_surface_get_stride(dst) / 4;
    typedef double ca_d4 __attribute__((vector_size(32)));
    typedef int ca_i4 __attribute__((vector_size(16)));
    typedef uint8_t ca_u8x4 __attribute__((vector_size(4)));
    for (int y = 0; y < Hh; y++) {
        double py = Y0 + y + 0.5;
        uint32_t *drow = dpx + (size_t)y * dstride;
        for (int x = 0; x < W; x++) {
            double px = X0 + x + 0.5;
            double wn = Hi[6] * px + Hi[7] * py + Hi[8];
            if (fabs(wn) < 1e-12) { drow[x] = 0; continue; }
            double u = (Hi[0] * px + Hi[1] * py + Hi[2]) / wn, v = (Hi[3] * px + Hi[4] * py + Hi[5]) / wn;
            if (!(u >= 0 && u <= 1 && v >= 0 && v <= 1)) { drow[x] = 0; continue; }
            /* Interpolate the four premultiplied channels together. Round only after the vertical pass. */
            double fx = u * sw - 0.5, fy = v * sh - 0.5;
            int ix = (int)floor(fx), iy = (int)floor(fy);
            double ax = fx - ix, ay = fy - iy;
            double ax0 = 1.0 - ax, ay0 = 1.0 - ay;
            int x0 = ix < 0 ? 0 : ix >= sw ? sw - 1 : ix, x1 = ix + 1 < 0 ? 0 : ix + 1 >= sw ? sw - 1 : ix + 1;
            int y0 = iy < 0 ? 0 : iy >= sh ? sh - 1 : iy, y1 = iy + 1 < 0 ? 0 : iy + 1 >= sh ? sh - 1 : iy + 1;
            ca_u8x4 b00, b10, b01, b11;
            memcpy(&b00, &spx[(size_t)y0 * sstride + x0], 4);
            memcpy(&b10, &spx[(size_t)y0 * sstride + x1], 4);
            memcpy(&b01, &spx[(size_t)y1 * sstride + x0], 4);
            memcpy(&b11, &spx[(size_t)y1 * sstride + x1], 4);
            ca_d4 v00 = __builtin_convertvector(__builtin_convertvector(b00, ca_i4), ca_d4);
            ca_d4 v10 = __builtin_convertvector(__builtin_convertvector(b10, ca_i4), ca_d4);
            ca_d4 v01 = __builtin_convertvector(__builtin_convertvector(b01, ca_i4), ca_d4);
            ca_d4 v11 = __builtin_convertvector(__builtin_convertvector(b11, ca_i4), ca_d4);
            ca_d4 val = (v00 * ax0 + v10 * ax) * ay0 + (v01 * ax0 + v11 * ax) * ay + 0.5;
            ca_u8x4 ob = __builtin_convertvector(__builtin_convertvector(val, ca_i4), ca_u8x4);
            memcpy(&drow[x], &ob, 4);
        }
    }
    cairo_surface_mark_dirty(dst);
    cairo_save(cr);
    cairo_identity_matrix(cr);
    cairo_set_source_surface(cr, dst, X0, Y0);
    if (alpha >= 0.999) cairo_paint(cr); else cairo_paint_with_alpha(cr, alpha);
    cairo_restore(cr);
    cairo_surface_destroy(dst);
}

/* One surface and one shared blur workspace per drawing thread. Retained or
   nested surfaces keep their own backing store and are never handed out again. */
struct ca_scratch {
    cairo_surface_t *shadow;
    uint8_t *buf;
    size_t capacity;
};
static pthread_key_t ca_scratch_key;
static pthread_once_t ca_scratch_once = PTHREAD_ONCE_INIT;
static int ca_scratch_ready;
static void ca_scratch_free(void *p) {
    struct ca_scratch *sc = p;
    if (sc->shadow) cairo_surface_destroy(sc->shadow);
    free(sc->buf);
    free(sc);
}
static void ca_scratch_init(void) {
    ca_scratch_ready = pthread_key_create(&ca_scratch_key, ca_scratch_free) == 0;
}
static struct ca_scratch *ca_scratch_get(void) {
    pthread_once(&ca_scratch_once, ca_scratch_init);
    if (!ca_scratch_ready) return NULL;
    struct ca_scratch *sc = pthread_getspecific(ca_scratch_key);
    if (!sc && (sc = calloc(1, sizeof *sc)) && pthread_setspecific(ca_scratch_key, sc)) {
        free(sc);
        return NULL;
    }
    return sc;
}
static uint8_t *blur_workspace(size_t need, int *owned) {
    struct ca_scratch *sc = need <= 16u * 1024u * 1024u ? ca_scratch_get() : NULL;
    if (sc && need > sc->capacity) {
        uint8_t *buf = malloc(need);
        if (!buf) return NULL;
        free(sc->buf);
        sc->buf = buf;
        sc->capacity = need;
    }
    *owned = !sc;
    return sc ? sc->buf : malloc(need);
}

/* Horizontal box sums in groups of eight channels. For each channel, the new window
   differs by one incoming byte minus one outgoing byte. Prefix-sum those differences
   within each group and add the last sum(s) of the preceding group. One lane is a
   pixel for A8, four interleaved lanes for ARGB. The unsigned differences wrap mod
   65536, but even 201 taps of 255 plus the rounding bias fit in 16 bits. The
   reciprocal of the window is exact up to that radius of 100, not at 101. */
typedef uint8_t ca_bytes __attribute__((vector_size(8)));
typedef uint16_t ca_sums __attribute__((vector_size(16)));
typedef uint32_t ca_wide __attribute__((vector_size(32)));
static inline ca_sums ca_expand(const uint8_t *p) {
    ca_bytes bytes;
    memcpy(&bytes, p, sizeof bytes);
    return __builtin_convertvector(bytes, ca_sums);
}
static inline ca_bytes ca_average(ca_sums sum, uint16_t mul, int sh) {
    ca_wide products = __builtin_convertvector(sum, ca_wide) * (uint32_t)mul;
    ca_sums hi = __builtin_convertvector(products >> 16, ca_sums);
    return __builtin_convertvector(hi >> sh, ca_bytes);
}
static inline void blur_row(const uint8_t *restrict line, uint8_t *restrict dst, size_t span,
                            int channels, int r, uint16_t bias, uint16_t mul, int sh) {
    ca_sums carry = { 0 }, zero = { 0 };
    int win = 2 * r + 1;
    /* Start at x = -1 in the padded row. The first difference advances to x = 0. */
    if (channels == 1) {
        uint16_t s = bias;
        for (int k = 0; k < win; k++) s += line[k];
        carry += s;
    } else {
        carry += bias;
        for (int k = 0; k < win; k++) carry += ca_expand(line + 4 * k);
        carry = __builtin_shufflevector(carry, carry, 0, 1, 2, 3, 0, 1, 2, 3);
    }
    const uint8_t *add = line + win * channels;
    for (size_t x = 0; x < span; x += 8) {
        ca_sums d = ca_expand(add + x) - ca_expand(line + x);
        if (channels == 1) {
            d += __builtin_shufflevector(zero, d, 0, 8, 9, 10, 11, 12, 13, 14);
            d += __builtin_shufflevector(zero, d, 0, 1, 8, 9, 10, 11, 12, 13);
        }
        d += __builtin_shufflevector(zero, d, 0, 1, 2, 3, 8, 9, 10, 11);
        d += carry;
        carry = channels == 1 ? __builtin_shufflevector(d, d, 7, 7, 7, 7, 7, 7, 7, 7)
                              : __builtin_shufflevector(d, d, 4, 5, 6, 7, 4, 5, 6, 7);
        ca_bytes pixels = ca_average(d, mul, sh);
        memcpy(dst + x, &pixels, sizeof pixels); /* private ring rows have room for the last vector */
    }
}

/* Stream horizontally filtered rows into the vertical window. The original row is
   no longer needed when we write the row r positions above it. The ring holds
   at most one window. Shadows expand from a known transparent border. Backdrops
   repeat the edge and round. Filtered ARGB truncates and may repeat the edge. */
enum blur_kind { ShadowMask, BackdropBlur, FilterBlur };
static int blur_stream(uint8_t *px, int w, int h, size_t stride, int base, int wider,
                       int border, enum blur_kind kind, int clamp) {
    int channels = kind == ShadowMask ? 1 : 4;
    int max_win = 2 * (base + (wider != 0)) + 1;
    size_t pitch = ((size_t)w * channels + 15) & ~(size_t)15;
    size_t rows = h < max_win ? (size_t)h : (size_t)max_win;
    /* Two pitches for 16-bit sums, one for zero padding, one for the saved
       input row. Give that row the padded window and the final vector load. */
    size_t need = (rows + 4) * pitch + (size_t)max_win * channels + 8;
    int owned;
    uint8_t *buf = blur_workspace(need, &owned);
    if (!buf) return 0;
    uint16_t *sums = (uint16_t *)buf;
    uint8_t *zero = buf + 2 * pitch, *ring = zero + pitch, *line = ring + rows * pitch;
    memset(zero, 0, pitch);
    for (int pass = 0; pass < 3; pass++) {
        int r = base + (pass < wider);
        if (!r) break;
        int first = border, end = h - first;
        border = first > r ? first - r : 0;
        if (first >= w - first || first >= end) continue;
        size_t span = (size_t)(w - 2 * border) * channels;
        uint32_t win = 2u * (uint32_t)r + 1u;
        int sh = 31 - __builtin_clz(win - 1u);
        uint16_t mul = (uint16_t)(((1u << (16 + sh)) + win - 1u) / win);
        uint8_t *centre = line + (size_t)(r + 1) * channels;
        memset(line, 0, span + win * channels + 8);
        uint16_t bias = kind == FilterBlur ? 0 : (uint16_t)r;
        for (size_t x = 0; x < span; x++) sums[x] = bias;
        size_t same = 0, bytes = (size_t)(w - 2 * first) * channels;
        uint8_t *saved = centre + (size_t)(first - border) * channels;
        for (int y = first; y < h - border + r; y++) {
            const uint8_t *in;
            if (y < end) {
                const uint8_t *src = px + (size_t)y * stride + (size_t)first * channels;
                uint8_t *to = ring + (y % rows) * pitch;
                if (same && !memcmp(saved, src, bytes)) {
                    /* Long straight edges recur in shadows. Once the ring is full of the
                       same row, both vertical windows are identical and the sums stay put. */
                    if (++same > rows) {
                        uint8_t *dst = px + (size_t)(y - r) * stride + (size_t)border * channels;
                        memcpy(dst, dst - stride, span);
                        continue;
                    }
                    memcpy(to, ring + ((y - 1) % rows) * pitch, span);
                } else {
                    same = 1;
                    memcpy(saved, src, bytes);
                    if (clamp) {
                        for (int k = 0; k <= r; k++) memcpy(line + 4 * k, src, 4);
                        for (int k = 0; k < r; k++) memcpy(centre + span + 4 * k, src + span - 4, 4);
                    }
                    blur_row(line, to, span, channels, r, bias, mul, sh);
                }
                in = to;
            } else in = clamp ? ring + ((h - 1) % rows) * pitch : zero;
            /* Build up the first window. Then add its last row, write the
               average and subtract its first row to advance by one. */
            if (y < border + r) {
                uint16_t times = (uint16_t)(clamp && !y ? r + 1 : 1);
                for (size_t x = 0; x < span; x++) sums[x] = (uint16_t)(sums[x] + times * in[x]);
                continue;
            }
            const uint8_t *out = y - 2 * r >= first ? ring + ((y - 2 * r) % rows) * pitch : clamp ? ring : zero;
            uint8_t *restrict dst = px + (size_t)(y - r) * stride + (size_t)border * channels;
            size_t x = 0;
            for (; x + 8 <= span; x += 8) {
                ca_sums sum;
                memcpy(&sum, sums + x, sizeof sum);
                sum += ca_expand(in + x);
                ca_bytes pixels = ca_average(sum, mul, sh);
                memcpy(dst + x, &pixels, sizeof pixels);
                sum -= ca_expand(out + x);
                memcpy(sums + x, &sum, sizeof sum);
            }
            for (; x < span; x++) {
                uint16_t sum = (uint16_t)(sums[x] + in[x]);
                dst[x] = (uint8_t)((uint16_t)(((uint32_t)sum * mul) >> 16) >> sh);
                sums[x] = (uint16_t)(sum - out[x]);
            }
        }
    }
    if (owned) free(buf);
    return 1;
}

/* Backdrops need rounded averages. For these radii the reciprocal gives
   exactly (sum + r) / win. Keep the small and very wide kernels in host.c. */
int isim_host_blur_backdrop(uint32_t *px, int w, int h, int stride, int r) {
    if (r < 5 || r > 100 || w < 1 || h < 1 || stride < w) return 0;
    return blur_stream((uint8_t *)px, w, h, 4u * (size_t)stride, r, 0, 0, BackdropBlur, 1);
}

/* Fallback for very large radii (r > 100, up to 2048). */
static void blur_a8_large(uint8_t *px, int w, int h, int stride, int base, int wider) {
    size_t row = (size_t)w;
    uint8_t *tmp = malloc(row * (size_t)h);
    uint32_t *sums = malloc(row * sizeof *sums);
    if (!tmp || !sums) { free(tmp); free(sums); return; }
    for (int pass = 0; pass < 3; pass++) {
        int r = base + (pass < wider);
        uint32_t win = 2u * (uint32_t)r + 1u, half = (uint32_t)r;
        uint64_t part = (1ull << 32) / win + 1;
        for (int y = 0; y < h; y++) {
            const uint8_t *restrict src = px + (size_t)y * stride;
            uint8_t *restrict dst = tmp + (size_t)y * row;
            uint32_t sum = 0;
            for (int k = 0; k <= r && k < w; k++) sum += src[k];
            for (int i = 0; i < w; i++) {
                dst[i] = (uint8_t)(((sum + half) * part) >> 32);
                sum += (i + r + 1 < w ? src[i + r + 1] : 0u) - (i >= r ? src[i - r] : 0u);
            }
        }
        memset(sums, 0, row * sizeof *sums);
        for (int y = 0; y <= r && y < h; y++) {
            const uint8_t *sr = tmp + (size_t)y * row;
            for (size_t x = 0; x < row; x++) sums[x] += sr[x];
        }
        for (int y = 0; y < h; y++) {
            uint8_t *restrict to = px + (size_t)y * stride;
            const uint8_t *in = y + r + 1 < h ? tmp + (size_t)(y + r + 1) * row : NULL;
            const uint8_t *out = y >= r ? tmp + (size_t)(y - r) * row : NULL;
            for (size_t x = 0; x < row; x++) {
                uint32_t s = sums[x];
                to[x] = (uint8_t)(((s + half) * part) >> 32);
                sums[x] = s + (in ? in[x] : 0u) - (out ? out[x] : 0u);
            }
        }
    }
    free(tmp);
    free(sums);
}

static void blur_a8_3pass(uint8_t *px, int w, int h, int stride, int base, int wider, int pad) {
    if ((base < 1 && !wider) || w < 1 || h < 1) return;
    if (base > 100 || (base == 100 && wider > 0)) { blur_a8_large(px, w, h, stride, base > 2047 ? 2047 : base, wider); return; }
    blur_stream(px, w, h, (size_t)stride, base, wider, pad, ShadowMask, 0);
}

static inline uint32_t shadow_blend(uint32_t v, unsigned m, const float *alut, float i0, float i1, float i2) {
    float a = alut[m];
    float b0 = (float)(v & 255u), b1 = (float)((v >> 8) & 255u), b2 = (float)((v >> 16) & 255u);
    return 0xff000000u
             | (uint32_t)(b0 + (i0 - b0) * a + .5f)
             | ((uint32_t)(b1 + (i1 - b1) * a + .5f) << 8)
             | ((uint32_t)(b2 + (i2 - b2) * a + .5f) << 16);
}

/* Four opaque pixels with the same float interpolation and single rounding
   as shadow_blend. The mask and destination can both start between vectors. */
static void shadow_row(uint32_t *to, const uint32_t *from, const uint8_t *mask, int span,
                       const float *alut, float i0, float i1, float i2) {
    typedef int shadow_i4 __attribute__((vector_size(16)));
    typedef float shadow_f4 __attribute__((vector_size(16)));
    typedef uint32_t shadow_u4 __attribute__((vector_size(16)));
    const float ink[3] = { i0, i1, i2 };
    int x = 0;
    for (; x + 4 <= span; x += 4) {
        uint32_t m;
        memcpy(&m, mask + x, sizeof m);
        if (!m) {
            if (to != from) memcpy(to + x, from + x, sizeof(shadow_u4));
            continue;
        }
        shadow_f4 a = { alut[mask[x]], alut[mask[x + 1]], alut[mask[x + 2]], alut[mask[x + 3]] };
        shadow_u4 src, dst = { 0 };
        memcpy(&src, from + x, sizeof src);
        dst |= 0xff000000u;
        for (int k = 0; k < 3; k++) {
            shadow_f4 c = __builtin_convertvector((shadow_i4)((src >> (8 * k)) & 255u), shadow_f4);
            shadow_i4 v = __builtin_convertvector(c + (ink[k] - c) * a + .5f, shadow_i4);
            dst |= (shadow_u4)v << (8 * k);
        }
        memcpy(to + x, &dst, sizeof dst);
    }
    for (; x < span; x++) to[x] = shadow_blend(from[x], mask[x], alut, i0, i1, i2);
}

/* Paints rgba through the mask at (left, top) of the target, each pixel rounded once: cairo keeps the product of a faint
   shadow and its mask in 8 bits, which shows as steps. Only over opaque pixels; returns 0 when it drew nothing. */
static int shade_exact(cairo_t *cr, cairo_surface_t *mask, double left, double top, const double *rgba) {
    cairo_surface_t *to = cairo_get_group_target(cr);
    if (cairo_get_operator(cr) != CAIRO_OPERATOR_OVER || cairo_surface_get_type(to) != CAIRO_SURFACE_TYPE_IMAGE || cairo_image_surface_get_format(to) != CAIRO_FORMAT_ARGB32) return 0;
    double ox, oy, cx0, cy0, cx1, cy1;
    cairo_surface_get_device_offset(to, &ox, &oy);
    /* Cairo interpolates a mask between pixels. Direct blending needs a one-to-one mapping. */
    if (left + ox != round(left + ox) || top + oy != round(top + oy)) return 0;
    cairo_clip_extents(cr, &cx0, &cy0, &cx1, &cy1);
    int mx = (int)lround(left + ox), my = (int)lround(top + oy), mw = cairo_image_surface_get_width(mask), mh = cairo_image_surface_get_height(mask);
    int x0 = (int)fmax(fmax(0, mx), floor(cx0 + ox)), y0 = (int)fmax(fmax(0, my), floor(cy0 + oy));
    int x1 = (int)fmin(fmin(cairo_image_surface_get_width(to), mx + mw), ceil(cx1 + ox)), y1 = (int)fmin(fmin(cairo_image_surface_get_height(to), my + mh), ceil(cy1 + oy));
    if (x1 <= x0 || y1 <= y0) return 1;
    float ink[4];
    for (int k = 0; k < 4; k++) ink[k] = (float)fmin(1, fmax(0, rgba[k]));        /* as cairo does */
    float alut[256];
    for (int i = 0; i < 256; i++) alut[i] = ink[3] * (float)i / 255.f;
    float i0 = 255.f * ink[2], i1 = 255.f * ink[1], i2 = 255.f * ink[0];
    cairo_surface_flush(to);
    unsigned char *from = cairo_image_surface_get_data(to);
    const unsigned char *cover = cairo_image_surface_get_data(mask);
    int fs = cairo_image_surface_get_stride(to), cs = cairo_image_surface_get_stride(mask);
    int span = x1 - x0;

    /* For an integer-aligned single-rectangle clip, verify opacity and blend directly in-place:
       avoids allocating a multi-MB temporary ARGB32 surface and painting it back through Cairo. */
    cairo_rectangle_list_t *clip = cairo_copy_clip_rectangle_list(cr);
    int direct = 0;
    if (clip->status == CAIRO_STATUS_SUCCESS && clip->num_rectangles == 1) {
        const cairo_rectangle_t *rc = &clip->rectangles[0];
        double rx0 = rc->x + ox, ry0 = rc->y + oy, rx1 = rx0 + rc->width, ry1 = ry0 + rc->height;
        if (rx0 <= x0 && ry0 <= y0 && rx1 >= x1 && ry1 >= y1) direct = 1;
    }
    cairo_rectangle_list_destroy(clip);

    /* Check opacity before writing anything or allocating an intermediate
       surface. A translucent target must fall back to the caller's mask. */
    for (int y = y0; y < y1; y++) {
        const uint32_t *f = (const uint32_t *)(from + (size_t)y * fs) + x0;
        uint32_t all = 0xff000000u;
        for (int x = 0; x < span; x++) all &= f[x];
        if (all != 0xff000000u) return 0;
    }
    cairo_surface_t *mixed = NULL;
    unsigned char *out = NULL;
    int os = 0;
    if (!direct) {
        mixed = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, span, y1 - y0);
        if (cairo_surface_status(mixed) != CAIRO_STATUS_SUCCESS) { cairo_surface_destroy(mixed); return 0; }
        out = cairo_image_surface_get_data(mixed);
        os = cairo_image_surface_get_stride(mixed);
    }
    for (int y = y0; y < y1; y++) {
        uint32_t *f = (uint32_t *)(from + (size_t)y * fs) + x0;
        const uint8_t *c = cover + (size_t)(y - my) * cs + (x0 - mx);
        uint32_t *o = direct ? f : (uint32_t *)(out + (size_t)(y - y0) * os);
        shadow_row(o, f, c, span, alut, i0, i1, i2);
    }
    if (direct) cairo_surface_mark_dirty_rectangle(to, x0, y0, span, y1 - y0);
    else {
        cairo_surface_mark_dirty(mixed);
        cairo_set_source_surface(cr, mixed, x0 - ox, y0 - oy);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
        cairo_paint(cr);                           /* a fill would take the caller's path with it */
        cairo_surface_destroy(mixed);
    }
    return 1;
}
static void shadow_of_group(cairo_t *cr, cairo_pattern_t *pat, int reusable, const double *rgba, double radius, double dx, double dy);
static double shadow_scale(cairo_t *cr) {
    cairo_matrix_t m; cairo_get_matrix(cr, &m);
    double s = sqrt(fabs(m.xx * m.yy - m.xy * m.yx));
    return s > 0 ? s : 1;
}
/* A group for a shadow's shape that is as much larger than the clip as the shadow reaches: a cairo group ends at the clip and
   at the surface's edges, so a box running past them (or lying outside) would cast the shadow of what is left of it. */
static _Thread_local struct { cairo_t *own, *under; } shadow_groups[16];
static _Thread_local int shadow_depth;
static cairo_surface_t *shadow_surface(int w, int h) {
    struct ca_scratch *sc = ca_scratch_get();
    if (sc && sc->shadow && cairo_image_surface_get_width(sc->shadow) == w &&
        cairo_image_surface_get_height(sc->shadow) == h) {
        cairo_surface_t *s = sc->shadow;
        sc->shadow = NULL;
        return s;
    }
    return cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
}
void isim_host_forget_gradients(cairo_surface_t *s);      /* host.c */
static void recycle_shadow(cairo_surface_t *s, int first, int last) {
    struct ca_scratch *sc = ca_scratch_get();
    if (!sc) return;
    isim_host_forget_gradients(s);
    size_t stride = cairo_image_surface_get_stride(s);
    if (last >= first) {
        memset(cairo_image_surface_get_data(s) + first * stride, 0, (last - first + 1) * stride);
        cairo_surface_mark_dirty(s);
    }
    if (sc->shadow) cairo_surface_destroy(sc->shadow);
    sc->shadow = cairo_surface_reference(s);
}

ISIM_GUEST_ABI void isim_gfx_push_shadow_group(double radius, double dx, double dy) {
    cairo_t *cr = isim_host_cairo(), *own = NULL;
    if (shadow_depth >= 16) { shadow_depth++; cairo_push_group(cr); return; }
    cairo_matrix_t m; cairo_get_matrix(cr, &m);
    double x0, y0, x1, y1, pad = fmin(4096, ceil(1.5 * radius * shadow_scale(cr)) + 3);
    cairo_user_to_device_distance(cr, &dx, &dy);
    cairo_save(cr); cairo_identity_matrix(cr); cairo_clip_extents(cr, &x0, &y0, &x1, &y1); cairo_restore(cr);
    if (x1 > x0 && y1 > y0) {
        x0 = floor(x0 - pad - fmax(dx, 0)); x1 = ceil(x1 + pad - fmin(dx, 0));
        y0 = floor(y0 - pad - fmax(dy, 0)); y1 = ceil(y1 + pad - fmin(dy, 0));
        int sw = (int)(x1 - x0), sh = (int)(y1 - y0);
        if (sw > 0 && sh > 0 && sw <= 16384 && sh <= 16384) {
            cairo_surface_t *s = shadow_surface(sw, sh);
            cairo_surface_set_device_offset(s, -x0, -y0);
            own = cairo_create(s); cairo_surface_destroy(s);
            if (cairo_status(own) != CAIRO_STATUS_SUCCESS) { cairo_destroy(own); own = NULL; }
        }
    }
    /* Keep NULL for the screen so a later resize can replace its context. */
    cairo_t *under = NULL;
    if (own) { cairo_set_matrix(own, &m); under = isim_host_swap_cairo(own); } else cairo_push_group(cr);
    shadow_groups[shadow_depth].own = own; shadow_groups[shadow_depth++].under = under;
}
ISIM_GUEST_ABI void isim_gfx_pop_shadow_group(const double *rgba, double radius, double dx, double dy) {
    cairo_t *own = NULL, *cr = isim_host_cairo();
    if (shadow_depth > 16) shadow_depth--;
    else if (shadow_depth > 0) own = shadow_groups[--shadow_depth].own;
    if (!own) { shadow_of_group(cr, cairo_pop_group(cr), 0, rgba, radius, dx, dy); return; }
    isim_host_swap_cairo(shadow_groups[shadow_depth].under);
    cr = isim_host_cairo();
    cairo_surface_t *s = cairo_get_target(own);
    cairo_pattern_t *pat = cairo_pattern_create_for_surface(s);
    cairo_destroy(own);
    shadow_of_group(cr, pat, 1, rgba, radius, dx, dy);
}
/* Pops the group pushed with isim_gfx_push_group (its alpha is the shadow shape) and paints a shadow of it:
   colour rgba, Gaussian-like blur of `radius` points (twice its sigma, as in Core Graphics; a CALayer.shadowRadius is the
   sigma), offset (dx, dy) in user space. */
ISIM_GUEST_ABI void isim_gfx_pop_group_shadow(const double *rgba, double radius, double dx, double dy) {
    cairo_t *cr = isim_host_cairo();
    shadow_of_group(cr, cairo_pop_group(cr), 0, rgba, radius, dx, dy);
}
/* A filtered shadow blurs the actual layer alpha. Three box passes
   flatten the centre of the Gaussian and leave visible contours around
   overlapping shadows. Keep both passes in float until the final A8.
   On wide kernels, reduce the grid with a triangular filter and linearly
   interpolate back. Each contributes (step^2 - 1)/6 variance on average
   in source pixels. Subtract both before computing the Gaussian. */
static int gaussian_a8(uint8_t *px, int w, int h, int stride, double sigma) {
    if (w <= 0 || h <= 0) return 1;
    if (sigma < .25) return 1;  /* all off-centre taps together round to zero */
    enum { SamplesPerSigma = 6 };
    int step = (int)fmax(1, floor(sigma / SamplesPerSigma));
    double variance = (sigma * sigma - (step * step - 1) / 3.) / (step * step);
    int r = (int)ceil(3 * sqrt(variance));
    float kernel[6 * SamplesPerSigma + 1];  /* sigma / step < 2 * SamplesPerSigma */
    double sum = 0;
    for (int i = 0; i <= r; i++) {
        kernel[i] = (float)exp(-.5 * i * i / variance);
        sum += (i ? 2 : 1) * kernel[i];
    }
    for (int i = 0; i <= r; i++) kernel[i] /= sum;

    /* When reducing, an extra node lets us interpolate the last pixel.
       Outside the mask the input is transparent, including partial blocks. */
    int cols = step == 1 ? w : (w - 1) / step + 2;
    int rows = step == 1 ? h : (h - 1) / step + 2;
    int owned;
    size_t bytes = (size_t)cols * sizeof(float);
    if ((size_t)(rows + 2) > SIZE_MAX / bytes) return 0;
    float *grid = (float *)blur_workspace((rows + 2) * bytes, &owned);
    if (!grid) return 0;
    float *line = grid + (size_t)rows * cols;
    double area = (double)step * step;
    for (int y = 0; y < rows; y++) {
        int sy = y * step;
        if (step == 1) {
            for (int x = 0; x < w; x++) line[x] = px[(size_t)y * stride + x];
        } else for (int x = 0; x < cols; x++) {
            int sx = x * step;
            double total = 0;
            for (int j = sy < step ? 0 : sy - step + 1; j < h && j < sy + step; j++) {
                const uint8_t *p = px + (size_t)j * stride;
                int v = 0;
                for (int i = sx < step ? 0 : sx - step + 1; i < w && i < sx + step; i++)
                    v += p[i] * (step - abs(i - sx));
                total += (double)v * (step - abs(j - sy));
            }
            line[x] = (float)(total / (area * area));
        }
        float *restrict dst = grid + (size_t)y * cols;
        memset(dst, 0, bytes);
        for (int i = -r; i <= r; i++) {
            float weight = kernel[abs(i)];
            int last = i > 0 ? cols - i : cols;
            for (int x = i < 0 ? -i : 0; x < last; x++) dst[x] += line[x + i] * weight;
        }
    }
    /* Two rows suffice for reconstructing the vertical pass. */
    float *prev = line + cols;
    for (int y = 0; y < rows; y++) {
        memset(line, 0, bytes);
        for (int i = y < r ? 0 : y - r; i < rows && i <= y + r; i++) {
            const float *restrict src = grid + (size_t)i * cols;
            float weight = kernel[abs(i - y)];
            for (int x = 0; x < cols; x++) line[x] += src[x] * weight;
        }
        if (step == 1) {
            for (int x = 0; x < w; x++) px[(size_t)y * stride + x] = (uint8_t)(line[x] + .5f);
            continue;
        }
        if (y) for (int j = 0; j < step && (y - 1) * step + j < h; j++) {
            uint8_t *p = px + (size_t)((y - 1) * step + j) * stride;
            float t = (float)j / step;
            for (int x = 0, k = 0; x < w; x += step, k++) {
                float a = prev[k] + (line[k] - prev[k]) * t;
                float b = prev[k + 1] + (line[k + 1] - prev[k + 1]) * t;
                float slope = (b - a) / step;
                int count = w - x < step ? w - x : step;
                for (int i = 0; i < count; i++) p[x + i] = (uint8_t)(a + slope * i + .5f);
            }
        }
        float *swap = line; line = prev; prev = swap;
    }
    if (owned) free(grid);
    return 1;
}

struct filtered_blur { double sigma, dx, dy; };
/* A layout rect need not contain its drawing (offset children, transforms and
   nested shadows). Use the group's actual alpha support, plus a transparent border. */
static cairo_surface_t *shadow_mask(cairo_surface_t *s, int reusable, int r, int wider, int pad,
                                    const struct filtered_blur *filter, double *left, double *top) {
    if (cairo_image_surface_get_format(s) != CAIRO_FORMAT_ARGB32) return NULL;
    cairo_surface_flush(s);
    double ox, oy; cairo_surface_get_device_offset(s, &ox, &oy);
    int sw = cairo_image_surface_get_width(s), sh = cairo_image_surface_get_height(s), ss = cairo_image_surface_get_stride(s) / 4;
    const uint32_t *spx = (const uint32_t *)cairo_image_surface_get_data(s);
    int recycle = reusable && (size_t)ss * sh <= 4u * 1024u * 1024u && cairo_surface_get_reference_count(s) == 1;
    /* only the non-empty part of the group */
    int minx = sw, miny = sh, maxx = -1, maxy = -1;
    int dirty_y0 = sh, dirty_y1 = -1;
    for (int y = 0; y < sh; y++) {
        const uint32_t *line = spx + (size_t)y * ss;
        uint32_t any = 0;
        for (int x = 0; x < sw; x++) any |= line[x];
        if (recycle && any) {
            if (y < dirty_y0) dirty_y0 = y;
            dirty_y1 = y;
        }
        if (!(any >> 24)) continue;
        int from = 0, to = sw - 1;
        while (!(line[from] >> 24)) from++;
        while (!(line[to] >> 24)) to--;
        if (from < minx) minx = from;
        if (to > maxx) maxx = to;
        if (y < miny) miny = y;
        maxy = y;
    }
    if (maxx < 0) {
        if (recycle) recycle_shadow(s, dirty_y0, dirty_y1);
        return NULL;
    }
    int l = pad, t = pad, right = pad, bottom = pad;
    if (filter) {
        /* A filtered group's surface bounds the destination. Intersect
           the blur's support with that box in *unshifted* mask space,
           retaining all input alpha. Clipping before undoing the offset
           cuts off a wide shadow at the translated edge of the group. */
        l = (int)fmin(pad, fmax(0, ceil(minx + filter->dx)));
        t = (int)fmin(pad, fmax(0, ceil(miny + filter->dy)));
        right = (int)fmin(pad, fmax(0, ceil(sw - maxx - 1 - filter->dx)));
        bottom = (int)fmin(pad, fmax(0, ceil(sh - maxy - 1 - filter->dy)));
    }
    int W = maxx - minx + 1 + l + right, H = maxy - miny + 1 + t + bottom;
    cairo_surface_t *a8 = cairo_image_surface_create(CAIRO_FORMAT_A8, W, H);
    if (cairo_surface_status(a8) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(a8);
        return NULL;
    }
    /* Cairo already cleared the padding around the shape. */
    uint8_t *apx = cairo_image_surface_get_data(a8); int as = cairo_image_surface_get_stride(a8);
    for (int y = miny; y <= maxy; y++) {
        const uint32_t *src_row = spx + (size_t)y * ss + minx;
        uint8_t *dst_row = apx + (size_t)(y - miny + t) * as + l;
        int span = maxx - minx + 1;
        for (int x = 0; x < span; x++) dst_row[x] = (uint8_t)(src_row[x] >> 24);
    }
    if (recycle) recycle_shadow(s, dirty_y0, dirty_y1);
    if (!filter || !gaussian_a8(apx, W, H, as, filter->sigma))
        blur_a8_3pass(apx, W, H, as, r, wider, filter ? 0 : pad);
    cairo_surface_mark_dirty(a8);
    *left = minx - l - ox;
    *top = miny - t - oy;
    return a8;
}

/* takes pat */
static void shadow_of_group(cairo_t *cr, cairo_pattern_t *pat, int reusable, const double *rgba, double radius, double dx, double dy) {
    if (!reusable) isim_host_effect_popped(pat, 0, 0, NULL);
    cairo_surface_t *s = NULL;
    if (cairo_pattern_get_surface(pat, &s) != CAIRO_STATUS_SUCCESS || cairo_surface_get_type(s) != CAIRO_SURFACE_TYPE_IMAGE) { cairo_pattern_destroy(pat); return; }
    double rad = radius * shadow_scale(cr), left, top;
    int r = (int)lround((sqrt(rad * rad + 1) - 1) / 2);   /* three boxes with sigma = radius / 2 */
    cairo_surface_t *a8 = shadow_mask(s, reusable, r, 0, 3 * r + 2, NULL, &left, &top);
    cairo_pattern_destroy(pat);
    if (!a8) return;
    cairo_user_to_device_distance(cr, &dx, &dy);
    left += dx; top += dy;
    cairo_save(cr);
    cairo_identity_matrix(cr);
    if (!shade_exact(cr, a8, left, top, rgba)) {
        cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]);
        cairo_mask_surface(cr, a8, left, top);
    }
    cairo_restore(cr);
    cairo_surface_destroy(a8);
}

/* A copy of what is on the drawing target under the rect (user space; between frames: the last frame shown),
   as an image handle (CATransition's "before" picture). */
int isim_image_from_surface(cairo_surface_t *src);
ISIM_GUEST_ABI int isim_gfx_screen_snapshot(double x, double y, double w, double h) {
    cairo_t *cr = isim_host_cairo();
    if (!cr || w <= 0 || h <= 0) return 0;
    cairo_surface_t *tgt = cairo_get_target(cr);
    if (cairo_surface_get_type(tgt) != CAIRO_SURFACE_TYPE_IMAGE) return 0;
    double x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    cairo_user_to_device(cr, &x0, &y0); cairo_user_to_device(cr, &x1, &y1);
    int W = (int)ceil(fabs(x1 - x0)), H = (int)ceil(fabs(y1 - y0));
    if (W <= 0 || H <= 0 || (long)W * H > 40000000L) return 0;
    cairo_surface_flush(tgt);
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
    cairo_t *c = cairo_create(s);
    cairo_set_source_surface(c, tgt, -fmin(x0, x1), -fmin(y0, y1));
    cairo_set_operator(c, CAIRO_OPERATOR_SOURCE);
    cairo_paint(c);
    cairo_destroy(c);
    int hd = isim_image_from_surface(s);
    cairo_surface_destroy(s);
    return hd;
}

/* Bit-exact with (uint8_t)lround(x) for finite x in [0, 255], without libm PLT calls. */
static inline uint8_t round_u8(double x) {
    int f = (int)x;
    return (uint8_t)(f + (x - f >= 0.5));
}

/* Apply the matrix to straight RGBA components, then premultiply for Cairo. */
static inline uint32_t matrix_pixel(const double *v, double r, double g, double b, double a) {
    double o[4];
    for (int k = 0; k < 4; k++) {
        const double *m = v + 5 * k;
        double value = m[0] * r + m[1] * g + m[2] * b + m[3] * a + m[4];
        o[k] = value > 0 ? (value < 1 ? value : 1) : 0;
    }
    return ((uint32_t)round_u8(o[3] * 255) << 24)
         | ((uint32_t)round_u8(o[0] * o[3] * 255) << 16)
         | ((uint32_t)round_u8(o[1] * o[3] * 255) << 8)
         | round_u8(o[2] * o[3] * 255);
}

/* Pops a group and paints it with each pixel multiplied by rgba (CAReplicatorLayer instance colours) and alpha. */
ISIM_GUEST_ABI void isim_gfx_pop_group_tinted(const double *rgba, double alpha) {
    cairo_t *cr = isim_host_cairo();
    cairo_pattern_t *pat = cairo_pop_group(cr);
    cairo_surface_t *s = NULL;
    int changed = 0;
    if (rgba && cairo_pattern_get_surface(pat, &s) == CAIRO_STATUS_SUCCESS && cairo_surface_get_type(s) == CAIRO_SURFACE_TYPE_IMAGE) {
        cairo_surface_flush(s);
        int w = cairo_image_surface_get_width(s), h = cairo_image_surface_get_height(s), st = cairo_image_surface_get_stride(s) / 4;
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        double m[4] = { rgba[2] * rgba[3], rgba[1] * rgba[3], rgba[0] * rgba[3], rgba[3] };   /* B G R A in memory order */
        double k[4];
        for (int c = 0; c < 4; c++) k[c] = fmin(1, fmax(0, m[c]));
        if (k[0] != 1.0 || k[1] != 1.0 || k[2] != 1.0 || k[3] != 1.0) {
            changed = 1;
            /* Below 256 pixels a full four-channel table costs more than the pixels themselves. */
            if ((size_t)w * (size_t)h < 256u) {
                for (int y = 0; y < h; y++) {
                    uint32_t *row = px + (size_t)y * st;
                    for (int x = 0; x < w; x++) {
                        uint32_t v = row[x];
                        if (!v) continue;
                        row[x] = (uint32_t)round_u8((v & 255u) * k[0])
                               | ((uint32_t)round_u8(((v >> 8) & 255u) * k[1]) << 8)
                               | ((uint32_t)round_u8(((v >> 16) & 255u) * k[2]) << 16)
                               | ((uint32_t)round_u8((v >> 24) * k[3]) << 24);
                    }
                }
            } else {
                uint8_t lut[4][256];
                for (int c = 0; c < 4; c++)
                    for (int i = 0; i < 256; i++) lut[c][i] = round_u8(i * k[c]);
                for (int y = 0; y < h; y++) {
                    uint32_t *row = px + (size_t)y * st;
                    /* Groups can cover the whole clip even for a small drawing. */
                    static const uint32_t clear[16] = {0};
                    int x = 0;
                    while (w - x >= 16 && !memcmp(row + x, clear, sizeof clear)) x += 16;
                    for (; x < w; x++) {
                        uint32_t v = row[x];
                        if (!v) continue;
                        row[x] = (uint32_t)lut[0][v & 255u]
                               | ((uint32_t)lut[1][(v >> 8) & 255u] << 8)
                               | ((uint32_t)lut[2][(v >> 16) & 255u] << 16)
                               | ((uint32_t)lut[3][v >> 24] << 24);
                    }
                }
            }
            cairo_surface_mark_dirty(s);
        }
    }
    cairo_set_source(cr, pat);
    if (alpha >= 0.999) cairo_paint(cr); else cairo_paint_with_alpha(cr, alpha);
    isim_host_effect_popped(pat, alpha, changed, NULL);
    cairo_pattern_destroy(pat);
}

/* 3-pass separable box blur of premultiplied ARGB pixels (transparent outside, or edge repeated when `pad`). */
static void blur_argb_3pass(uint32_t *px, int w, int h, int stride, int r, int pad) {
    if (r < 1 || w < 1 || h < 1) return;
    if (r > 32767) r = 32767;
    if (r <= 100) {
        blur_stream((uint8_t *)px, w, h, 4u * (size_t)stride, r, 0, 0, FilterBlur, pad);
        return;
    }
    uint32_t win = 2u * (uint32_t)r + 1u;
    uint64_t rec = ((UINT64_C(1) << 40) + win - 1) / win;
    uint32_t *tmp = malloc(sizeof *tmp * (size_t)w * (size_t)h);
    uint32_t *sums = malloc(sizeof *sums * 4u * (size_t)w);
    if (!tmp || !sums) { free(tmp); free(sums); return; }
    uint32_t *s0 = sums, *s1 = sums + w, *s2 = sums + 2 * (size_t)w, *s3 = sums + 3 * (size_t)w;
    for (int pass = 0; pass < 3; pass++) {
        for (int y = 0; y < h; y++) {
            const uint32_t *restrict src = px + (size_t)y * stride;
            uint32_t *restrict dst = tmp + (size_t)y * w;
            uint32_t first = pad ? src[0] : 0u, last = pad ? src[w - 1] : 0u;
            uint32_t a0 = pad ? (first & 255u) * (uint32_t)(r + 1) : (src[0] & 255u);
            uint32_t a1 = pad ? ((first >> 8) & 255u) * (uint32_t)(r + 1) : ((src[0] >> 8) & 255u);
            uint32_t a2 = pad ? ((first >> 16) & 255u) * (uint32_t)(r + 1) : ((src[0] >> 16) & 255u);
            uint32_t a3 = pad ? (first >> 24) * (uint32_t)(r + 1) : (src[0] >> 24);
            for (int k = 1; k <= r; k++) {
                uint32_t v = k < w ? src[k] : last;
                a0 += v & 255u; a1 += (v >> 8) & 255u; a2 += (v >> 16) & 255u; a3 += v >> 24;
            }
            for (int i = 0; i < w; i++) {
                dst[i] = (uint32_t)((a0 * rec) >> 40) | ((uint32_t)((a1 * rec) >> 40) << 8)
                       | ((uint32_t)((a2 * rec) >> 40) << 16) | ((uint32_t)((a3 * rec) >> 40) << 24);
                uint32_t add = i + r + 1 < w ? src[i + r + 1] : last;
                uint32_t sub = i >= r ? src[i - r] : first;
                a0 += (add & 255u) - (sub & 255u); a1 += ((add >> 8) & 255u) - ((sub >> 8) & 255u);
                a2 += ((add >> 16) & 255u) - ((sub >> 16) & 255u); a3 += (add >> 24) - (sub >> 24);
            }
        }
        const uint32_t *first_r = tmp, *last_r = tmp + (size_t)(h - 1) * w;
        uint32_t mult = pad ? (uint32_t)(r + 1) : 1u;
        for (int x = 0; x < w; x++) {
            uint32_t v = first_r[x];
            s0[x] = (v & 255u) * mult; s1[x] = ((v >> 8) & 255u) * mult;
            s2[x] = ((v >> 16) & 255u) * mult; s3[x] = (v >> 24) * mult;
        }
        for (int k = 1; k <= r; k++) {
            const uint32_t *kr = k < h ? tmp + (size_t)k * w : (pad ? last_r : NULL);
            if (!kr) break;
            for (int x = 0; x < w; x++) {
                uint32_t v = kr[x];
                s0[x] += v & 255u; s1[x] += (v >> 8) & 255u; s2[x] += (v >> 16) & 255u; s3[x] += v >> 24;
            }
        }
        for (int y = 0; y < h; y++) {
            uint32_t *restrict dst = px + (size_t)y * stride;
            const uint32_t *add_r = y + r + 1 < h ? tmp + (size_t)(y + r + 1) * w : (pad ? last_r : NULL);
            const uint32_t *sub_r = y >= r ? tmp + (size_t)(y - r) * w : (pad ? first_r : NULL);
            for (int x = 0; x < w; x++) {
                dst[x] = (uint32_t)((s0[x] * rec) >> 40) | ((uint32_t)((s1[x] * rec) >> 40) << 8)
                       | ((uint32_t)((s2[x] * rec) >> 40) << 16) | ((uint32_t)((s3[x] * rec) >> 40) << 24);
                uint32_t add = add_r ? add_r[x] : 0u, sub = sub_r ? sub_r[x] : 0u;
                s0[x] += (add & 255u) - (sub & 255u); s1[x] += ((add >> 8) & 255u) - ((sub >> 8) & 255u);
                s2[x] += ((add >> 16) & 255u) - ((sub >> 16) & 255u); s3[x] += (add >> 24) - (sub >> 24);
            }
        }
    }
    free(tmp);
    free(sums);
}

/* a guest pixel shader over a group pushed with isim_gfx_push_group (SwiftUI's colorEffect, layerEffect and
   distortionEffect, swift/overlays/SwiftUI): pops the group, calls fn with the premultiplied ARGB pixels of `rect`
   (user space) widened by `margin` points and clipped to the surface (x0, y0: the user-space offset of the first
   pixel's corner from the rect's origin; scale: pixels per point), then paints the group with alpha */
typedef void (ISIM_GUEST_CALLBACK *isim_shade_fn)(void *ctx, uint32_t *px, int w, int h, int stride, double x0, double y0, double scale);
ISIM_GUEST_ABI void isim_gfx_pop_group_shaded(isim_shade_fn fn, void *ctx, double margin, double alpha, double x, double y, double w, double h);
ISIM_GUEST_ABI void isim_gfx_pop_group_shaded(isim_shade_fn fn, void *ctx, double margin, double alpha, double x, double y, double w, double h) {
    cairo_t *cr = isim_host_cairo();
    cairo_pattern_t *pat = cairo_pop_group(cr);
    cairo_surface_t *s = NULL;
    if (fn && cairo_pattern_get_surface(pat, &s) == CAIRO_STATUS_SUCCESS && cairo_surface_get_type(s) == CAIRO_SURFACE_TYPE_IMAGE) {
        cairo_surface_flush(s);
        double ox, oy; cairo_surface_get_device_offset(s, &ox, &oy);
        int sw = cairo_image_surface_get_width(s), sh = cairo_image_surface_get_height(s), ss = cairo_image_surface_get_stride(s) / 4;
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        cairo_matrix_t m; cairo_get_matrix(cr, &m);
        double scale = sqrt(fabs(m.xx * m.yy - m.xy * m.yx)); if (scale <= 0) scale = 1;
        double xs[4] = { x - margin, x + w + margin, x - margin, x + w + margin }, ys[4] = { y - margin, y - margin, y + h + margin, y + h + margin };
        double bx0 = 1e18, by0 = 1e18, bx1 = -1e18, by1 = -1e18;
        for (int i = 0; i < 4; i++) { cairo_user_to_device(cr, &xs[i], &ys[i]); bx0 = fmin(bx0, xs[i]); by0 = fmin(by0, ys[i]); bx1 = fmax(bx1, xs[i]); by1 = fmax(by1, ys[i]); }
        int X0 = (int)floor(bx0 + ox), Y0 = (int)floor(by0 + oy), X1 = (int)ceil(bx1 + ox), Y1 = (int)ceil(by1 + oy);
        if (X0 < 0) X0 = 0;
        if (Y0 < 0) Y0 = 0;
        if (X1 > sw) X1 = sw;
        if (Y1 > sh) Y1 = sh;
        if (X1 > X0 && Y1 > Y0) {
            double ux = X0 - ox, uy = Y0 - oy;
            cairo_device_to_user(cr, &ux, &uy);
            fn(ctx, px + (size_t)Y0 * ss + X0, X1 - X0, Y1 - Y0, ss, ux - x, uy - y, scale);
            cairo_surface_mark_dirty(s);
        }
    }
    cairo_save(cr);
    cairo_set_source(cr, pat);
    if (alpha >= 0.999) cairo_paint(cr); else cairo_paint_with_alpha(cr, alpha);
    cairo_restore(cr);
    isim_host_effect_popped(pat, alpha, fn != NULL, NULL);
    cairo_pattern_destroy(pat);
}

static void filtered_shadow(cairo_t *cr, cairo_surface_t *s, const double *v, int isolate) {
    double sigma = fmin(2047, fmax(0, v[26] * shadow_scale(cr)));
    /* Keep the low-memory box fallback. Each pass contributes r(r+1)/3
       variance; mix adjacent odd widths to approximate sigma^2. */
    double ideal = (sqrt(4 * sigma * sigma + 1) - 1) / 2;
    int r = (int)floor(ideal);
    int wider = (int)lround(3 * (sigma * sigma - r * (r + 1)) / (2 * (r + 1)));
    if (r >= 100) { r = (int)lround(ideal); wider = 0; }
    double left, top, dx = v[27], dy = v[28];
    cairo_user_to_device_distance(cr, &dx, &dy);
    int pad = (int)ceil(3 * sigma);
    if (!(fabs(dx) < cairo_image_surface_get_width(s) + pad && fabs(dy) < cairo_image_surface_get_height(s) + pad)) return;
    const struct filtered_blur filter = { sigma, dx, dy };
    cairo_surface_t *a8 = shadow_mask(s, 0, r, wider, pad, &filter, &left, &top);
    if (!a8) return;
    /* Opacity and blend apply once to the combined result. Reuse the popped group
       for isolation. At full opacity keep the single-rounding path on opaque pixels. */
    cairo_t *dst = isolate ? cairo_create(s) : cr;
    cairo_save(dst);
    cairo_identity_matrix(dst);
    cairo_set_operator(dst, isolate ? CAIRO_OPERATOR_DEST_OVER : CAIRO_OPERATOR_OVER);
    if (isolate || !shade_exact(dst, a8, left + dx, top + dy, v + 22)) {
        cairo_set_source_rgba(dst, v[22], v[23], v[24], v[25]);
        cairo_mask_surface(dst, a8, left + dx, top + dy);
    }
    cairo_restore(dst);
    if (isolate) cairo_destroy(dst);
    else {
        /* The mask also bounds the unshifted source. Reuse that scan to avoid
           compositing an entire screen of transparent pixels for a small view. */
        cairo_path_t *path = cairo_copy_path(cr);
        if (path->status == CAIRO_STATUS_SUCCESS && !path->num_data) {
            cairo_matrix_t m; cairo_get_matrix(cr, &m);
            cairo_identity_matrix(cr);
            cairo_rectangle(cr, left, top, cairo_image_surface_get_width(a8), cairo_image_surface_get_height(a8));
            cairo_clip(cr);
            cairo_set_matrix(cr, &m);
        }
        cairo_path_destroy(path);
    }
    cairo_surface_destroy(a8);
}

/* A template can include artwork supplied by a fallback renderer.
   Its opaque pixels cannot be translucent secondary ink. Elsewhere
   allow one byte for premultiplication and antialiased coverage. */
static int material_ink_matches(uint32_t pixel, uint32_t tint) {
    int a = pixel >> 24;
    if (a == 255) return 0;
    for (int k = 0; k < 24; k += 8) {
        int channel = pixel >> k & 255, expected = tint >> k & 255;
        if (abs(channel * 255 - expected * a) > 255) return 0;
    }
    return 1;
}

/* A foreground with vibrancy is a mask on the material behind it. Feed
   matrix_pixel the backdrop RGB and the foreground's coverage. The original
   ink is the fallback if the accumulated backdrop is still translucent
   or the target cannot be read. */
static void backdrop_matrix(cairo_t *cr, cairo_surface_t *mask, const double *v) {
    cairo_surface_t *dst = cairo_get_group_target(cr);
    if (cairo_surface_get_type(dst) != CAIRO_SURFACE_TYPE_IMAGE ||
        cairo_image_surface_get_format(dst) != CAIRO_FORMAT_ARGB32) return;
    int w = cairo_image_surface_get_width(mask), h = cairo_image_surface_get_height(mask);
    int dw = cairo_image_surface_get_width(dst), dh = cairo_image_surface_get_height(dst);
    double mx, my, dx, dy;
    cairo_surface_get_device_offset(mask, &mx, &my);
    cairo_surface_get_device_offset(dst, &dx, &dy);
    dx -= mx; dy -= my;
    /* A Cairo group inherits the device scale. Its origin is the clip's
       integral device-pixel origin, including inside another group. */
    if (!(dx >= 0 && dy >= 0 && dx <= dw - w && dy <= dh - h &&
          dx == floor(dx) && dy == floor(dy))) return;
    cairo_surface_flush(dst);
    cairo_surface_flush(mask);
    int ms = cairo_image_surface_get_stride(mask) / 4, ds = cairo_image_surface_get_stride(dst) / 4;
    uint32_t *ink = (uint32_t *)cairo_image_surface_get_data(mask);
    const uint32_t *base = (const uint32_t *)cairo_image_surface_get_data(dst);
    if (!ink || !base) return;
    cairo_surface_t *art = isim_host_intrinsic_mask(mask);
    if (art) cairo_surface_flush(art);
    const uint32_t *preserve = art ? (const uint32_t *)cairo_image_surface_get_data(art) : NULL;
    int stride = art ? cairo_image_surface_get_stride(art) / 4 : 0;
    struct backdrop_layer *layers = NULL;
    int tried = 0;
    uint32_t last = 0, mapped = 0;
    unsigned coverage = 0;
    unsigned tint = v[30] >= 0x1000000 && v[30] < 0x2000000 ? (unsigned)v[30] : 0;
    for (int y = 0; y < h; y++) {
        uint32_t *row = ink + (size_t)y * ms;
        const uint32_t *behind = base + (size_t)(y + (int)dy) * ds + (int)dx;
        for (int x = 0; x < w; x++) {
            uint32_t color = row[x];
            if (!(color >> 24)) continue;
            uint32_t fixed = preserve ? preserve[(size_t)y * stride + x] : 0;
            if (fixed) {
                /* Intrinsic paint and the remaining visible ink are
                   additive in premultiplied space. If later artwork covered
                   the recorded colour, keep the composite intact. */
                if ((fixed >> 24) >= (color >> 24) || (fixed & 255) > (color & 255) ||
                    (fixed & 0xff00) > (color & 0xff00) || (fixed & 0xff0000) > (color & 0xff0000)) continue;
                color -= fixed;
            }
            if (tint && !material_ink_matches(color, tint)) continue;
            unsigned a = color >> 24;
            uint32_t p = behind[x];
            if ((p >> 24) != 255) {
                if (!tried) {
                    layers = isim_host_backdrop_layers(dst, (int)dx, (int)dy, w, h);
                    tried = 1;
                }
                if (!layers) continue;
                p = isim_host_backdrop_pixel(layers, x, y, p);
                if ((p >> 24) != 255) continue;
            }
            /* A run of full-coverage ink on a level material repeats
               exactly the same matrix input, as does a hairline. */
            if (p != last || a != coverage) {
                last = p; coverage = a;
                mapped = matrix_pixel(v, ((p >> 16) & 255) / 255., ((p >> 8) & 255) / 255., (p & 255) / 255., a / 255.);
            }
            uint32_t visible = mapped;
            if (fixed && (mapped >> 24) > 255 - (fixed >> 24)) {
                /* Accumulated strokes may saturate. Limit only the ink,
                   leaving the intrinsic coverage available. */
                unsigned room = 255 - (fixed >> 24), opacity = mapped >> 24;
                visible = room << 24;
                for (int k = 0; k < 24; k += 8)
                    visible |= (((mapped >> k & 255) * room + opacity / 2) / opacity) << k;
            }
            row[x] = fixed + visible;
        }
    }
    free(layers);
    cairo_surface_mark_dirty(mask);
}

/* SwiftUI-style visual effects on a group pushed with isim_gfx_push_group (the content of one view):
   v[0..19]  4x5 colour matrix, rows R G B A, columns r g b a bias, on unpremultiplied 0..1 values (v[29] flag 1)
             flag 2 takes RGB from the backdrop and alpha from the group instead.
             Optional v[30] = 0x01RRGGBB restricts it to the specified foreground ink
   v[20]     blur radius in points (Gaussian-like: three box passes); v[29] flag 4 = opaque (edges repeat, no fade)
   v[21]     blend mode: 0 normal, 1 multiply, 2 screen, 3 overlay, 4 darken, 5 lighten, 6 colour dodge, 7 colour
             burn, 8 soft light, 9 hard light, 10 difference, 11 exclusion, 12 hue, 13 saturation, 14 colour,
             15 luminosity, 16 source atop, 17 destination over, 18 destination out, 19 plus darker, 20 plus lighter
   v[22..25] shadow colour (rgba; alpha 0 = no shadow), v[26] shadow radius (sigma), v[27] v[28] shadow offset (points)
   Matrix and blur apply within the widened view rect. The shadow follows the resulting group alpha.
   The group is painted with `alpha` and the blend mode. */
ISIM_GUEST_ABI void isim_gfx_pop_group_filtered(const double *v, double alpha, double x, double y, double w, double h) {
    cairo_t *cr = isim_host_cairo();
    cairo_pattern_t *pat = cairo_pop_group(cr);
    cairo_surface_t *s = NULL;
    static const cairo_operator_t ops[] = { CAIRO_OPERATOR_OVER, CAIRO_OPERATOR_MULTIPLY, CAIRO_OPERATOR_SCREEN, CAIRO_OPERATOR_OVERLAY,
        CAIRO_OPERATOR_DARKEN, CAIRO_OPERATOR_LIGHTEN, CAIRO_OPERATOR_COLOR_DODGE, CAIRO_OPERATOR_COLOR_BURN, CAIRO_OPERATOR_SOFT_LIGHT,
        CAIRO_OPERATOR_HARD_LIGHT, CAIRO_OPERATOR_DIFFERENCE, CAIRO_OPERATOR_EXCLUSION, CAIRO_OPERATOR_HSL_HUE, CAIRO_OPERATOR_HSL_SATURATION,
        CAIRO_OPERATOR_HSL_COLOR, CAIRO_OPERATOR_HSL_LUMINOSITY, CAIRO_OPERATOR_ATOP, CAIRO_OPERATOR_DEST_OVER, CAIRO_OPERATOR_DEST_OUT,
        CAIRO_OPERATOR_MULTIPLY, CAIRO_OPERATOR_ADD };
    int blend = v ? (int)v[21] : 0;
    if (blend < 0 || blend > 20) blend = 0;
    int flags = v ? (int)v[29] : 0;
    double shadowA = v ? v[25] : 0;
    int image = v && cairo_pattern_get_surface(pat, &s) == CAIRO_STATUS_SUCCESS &&
                cairo_surface_get_type(s) == CAIRO_SURFACE_TYPE_IMAGE && cairo_image_surface_get_format(s) == CAIRO_FORMAT_ARGB32;
    if (image && (flags & 2)) backdrop_matrix(cr, s, v);
    if (image && ((flags & 1) || v[20] > 0)) {
        cairo_surface_flush(s);
        double ox, oy; cairo_surface_get_device_offset(s, &ox, &oy);
        int sw = cairo_image_surface_get_width(s), sh = cairo_image_surface_get_height(s), ss = cairo_image_surface_get_stride(s) / 4;
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        cairo_matrix_t m; cairo_get_matrix(cr, &m);
        double scale = sqrt(fabs(m.xx * m.yy - m.xy * m.yx)); if (scale <= 0) scale = 1;
        double blur = v[20] > 0 ? v[20] * scale : 0, srad = shadowA > 0 ? v[26] * scale : 0;
        double margin = 3 * blur + 3 * srad + (shadowA > 0 ? (fabs(v[27]) + fabs(v[28])) * scale : 0) + 2;
        /* the view's rect in surface pixels */
        double xs[4] = { x, x + w, x, x + w }, ys[4] = { y, y, y + h, y + h }, bx0 = 1e18, by0 = 1e18, bx1 = -1e18, by1 = -1e18;
        for (int i = 0; i < 4; i++) { cairo_user_to_device(cr, &xs[i], &ys[i]); bx0 = fmin(bx0, xs[i]); by0 = fmin(by0, ys[i]); bx1 = fmax(bx1, xs[i]); by1 = fmax(by1, ys[i]); }
        int vx0 = (int)floor(bx0 + ox), vy0 = (int)floor(by0 + oy), vx1 = (int)ceil(bx1 + ox), vy1 = (int)ceil(by1 + oy);
        int X0 = (int)floor(bx0 + ox - margin), Y0 = (int)floor(by0 + oy - margin), X1 = (int)ceil(bx1 + ox + margin), Y1 = (int)ceil(by1 + oy + margin);
        if (X0 < 0) X0 = 0;
        if (Y0 < 0) Y0 = 0;
        if (X1 > sw) X1 = sw;
        if (Y1 > sh) Y1 = sh;
        if (X1 > X0 && Y1 > Y0) {
            int W = X1 - X0, H = Y1 - Y0;
            if (flags & 1) {                           /* colour matrix */
                double u8d[256];
                for (int i = 0; i < 256; i++) u8d[i] = i / 255.0;
                /* An alpha bias can make transparent input visible. */
                uint32_t zero_out = matrix_pixel(v, 0, 0, 0, 0);
                for (int yy = Y0; yy < Y1; yy++) {
                    uint32_t *row = px + (size_t)yy * ss;
                    for (int xx = X0; xx < X1; xx++) {
                        uint32_t p = row[xx];
                        if (!p) { if (zero_out) row[xx] = zero_out; continue; }
                        unsigned ai = p >> 24;
                        double a = u8d[ai], r = 0, g = 0, b = 0;
                        if (ai == 255u) {
                            r = u8d[(p >> 16) & 255u]; g = u8d[(p >> 8) & 255u]; b = u8d[p & 255u];
                        } else if (ai > 0u) {
                            r = u8d[(p >> 16) & 255u] / a; g = u8d[(p >> 8) & 255u] / a; b = u8d[p & 255u] / a;
                        }
                        row[xx] = matrix_pixel(v, r, g, b, a);
                    }
                }
            }
            if (blur > 0) {                            /* three box passes ~ a Gaussian with sigma = radius */
                int r = (int)lround(blur * 0.9);
                if (flags & 4) {                       /* opaque: inside the view only, edges repeated */
                    int ax0 = vx0 < 0 ? 0 : vx0, ay0 = vy0 < 0 ? 0 : vy0, ax1 = vx1 > sw ? sw : vx1, ay1 = vy1 > sh ? sh : vy1;
                    if (ax1 > ax0 && ay1 > ay0)
                        blur_argb_3pass(px + ay0 * ss + ax0, ax1 - ax0, ay1 - ay0, ss, r, 1);
                } else
                    blur_argb_3pass(px + Y0 * ss + X0, W, H, ss, r, 0);
            }
            cairo_surface_mark_dirty(s);
        }
    }
    cairo_save(cr);
    if (image && shadowA > 0) filtered_shadow(cr, s, v, blend || alpha < 0.999);
    cairo_set_operator(cr, ops[blend]);
    cairo_set_source(cr, pat);
    if (image && !blend && !(shadowA > 0)) isim_host_paint_group(cr, s, alpha >= .999 ? 1 : alpha);
    else if (alpha >= 0.999) cairo_paint(cr); else cairo_paint_with_alpha(cr, alpha);
    /* A shadow underneath leaves the original shape and colour intact. */
    isim_host_effect_popped(pat, blend ? 0 : alpha, image && ((flags & 3) || v[20] > 0), NULL);
    cairo_restore(cr);
    cairo_pattern_destroy(pat);
}
