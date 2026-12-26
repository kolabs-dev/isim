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

/* Cache-friendly 8x8 tiled byte transpose of src[y0..y1, x0..x1] into dst[x0..x1, y0..y1]. */
static void transpose_a8(const uint8_t *restrict src, size_t sstride, uint8_t *restrict dst, size_t dstride,
                         int x0, int x1, int y0, int y1) {
    int y = y0;
    for (; y + 7 < y1; y += 8) {
        int x = x0;
        for (; x + 7 < x1; x += 8) {
            const uint8_t *s0 = src + (size_t)y * sstride + x;
            uint8_t *d0 = dst + (size_t)x * dstride + y;
            for (int i = 0; i < 8; i++) {
                uint8_t *di = d0 + (size_t)i * dstride;
                di[0] = s0[0 * sstride + i]; di[1] = s0[1 * sstride + i];
                di[2] = s0[2 * sstride + i]; di[3] = s0[3 * sstride + i];
                di[4] = s0[4 * sstride + i]; di[5] = s0[5 * sstride + i];
                di[6] = s0[6 * sstride + i]; di[7] = s0[7 * sstride + i];
            }
        }
        for (; x < x1; x++) {
            const uint8_t *s0 = src + (size_t)y * sstride + x;
            uint8_t *di = dst + (size_t)x * dstride + y;
            for (int j = 0; j < 8; j++) di[j] = s0[(size_t)j * sstride];
        }
    }
    for (; y < y1; y++) {
        const uint8_t *sy = src + (size_t)y * sstride;
        for (int x = x0; x < x1; x++) dst[(size_t)x * dstride + y] = sy[x];
    }
}

/* Vectorizable vertical box blur of bytes (zero-padded outside [0..h)).
   For r <= 100 (win <= 201), uses 16-bit sums and ((uint32_t)(uint16_t)(s + bias) * M) >> (16 + sh),
   which compiles to SSE2 pmulhuw / NEON umulh (8 bytes per instruction) and is bit-exact for all
   sums up to 255 * (2*r + 1). */
static void blur_bytes_v_u16(const uint8_t *restrict src, size_t sstride, uint8_t *restrict dst, size_t dstride,
                             int h, int r, int y0, int y1, size_t x0, size_t x1, uint16_t *restrict sums,
                             uint16_t bias, uint16_t mul, int sh) {
    size_t span = x1 - x0;
    uint16_t *restrict sum = sums;
    memset(sum, 0, span * sizeof *sum);
    int init_lo = y0 - r > 0 ? y0 - r : 0;
    int init_hi = y0 + r < h - 1 ? y0 + r : h - 1;
    for (int ky = init_lo; ky <= init_hi; ky++) {
        const uint8_t *restrict sr = src + (size_t)ky * sstride + x0;
        for (size_t x = 0; x < span; x++) sum[x] = (uint16_t)(sum[x] + sr[x]);
    }
    for (int vy = y0; vy < y1; vy++) {
        uint8_t *restrict to = dst + (size_t)vy * dstride + x0;
        /* The last output needs no next sum. Its incoming row can lie outside the initialized strip. */
        int advance = vy + 1 < y1;
        int has_in = advance && vy + r + 1 < h, has_out = advance && vy >= r;
        if (has_in && has_out) {
            const uint8_t *restrict in = src + (size_t)(vy + r + 1) * sstride + x0;
            const uint8_t *restrict out = src + (size_t)(vy - r) * sstride + x0;
            for (size_t x = 0; x < span; x++) {
                uint16_t s = sum[x];
                uint16_t q = (uint16_t)(((uint32_t)(uint16_t)(s + bias) * (uint32_t)mul) >> 16);
                to[x] = (uint8_t)(q >> sh);
                sum[x] = (uint16_t)(s + (uint16_t)in[x] - (uint16_t)out[x]);
            }
        } else if (has_in) {
            const uint8_t *restrict in = src + (size_t)(vy + r + 1) * sstride + x0;
            for (size_t x = 0; x < span; x++) {
                uint16_t s = sum[x];
                uint16_t q = (uint16_t)(((uint32_t)(uint16_t)(s + bias) * (uint32_t)mul) >> 16);
                to[x] = (uint8_t)(q >> sh);
                sum[x] = (uint16_t)(s + (uint16_t)in[x]);
            }
        } else if (has_out) {
            const uint8_t *restrict out = src + (size_t)(vy - r) * sstride + x0;
            for (size_t x = 0; x < span; x++) {
                uint16_t s = sum[x];
                uint16_t q = (uint16_t)(((uint32_t)(uint16_t)(s + bias) * (uint32_t)mul) >> 16);
                to[x] = (uint8_t)(q >> sh);
                sum[x] = (uint16_t)(s - (uint16_t)out[x]);
            }
        } else {
            for (size_t x = 0; x < span; x++) {
                uint16_t q = (uint16_t)(((uint32_t)(uint16_t)(sum[x] + bias) * (uint32_t)mul) >> 16);
                to[x] = (uint8_t)(q >> sh);
            }
        }
    }
}

/* Fallback single-pass blur for very large radii (r > 100, up to 2047). */
static void blur_a8_large(uint8_t *px, int w, int h, int stride, int r) {
    uint32_t win = 2u * (uint32_t)r + 1u, half = (uint32_t)r;
    uint64_t part = (1ull << 32) / win + 1;
    size_t row = (size_t)w;
    uint8_t *tmp = malloc(row * (size_t)h);
    uint32_t *sums = malloc(row * sizeof *sums);
    if (!tmp || !sums) { free(tmp); free(sums); return; }
    for (int pass = 0; pass < 3; pass++) {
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

/* 3-pass separable box blur of an A8 buffer. For r <= 100 (covers up to ~33 pt at 3x), transposes
   active regions so both H and V passes execute the 8-wide SIMD vertical blur (pmulhuw), and shrinks
   early passes to the non-zero support inside `pad`. Bit-exact with 3x H+V rounded box averages. */
static void blur_a8_3pass(uint8_t *px, int w, int h, int stride, int r, int pad) {
    if (r < 1 || w < 1 || h < 1) return;
    if (r > 2047) r = 2047;
    if (r > 100) { blur_a8_large(px, w, h, stride, r); return; }
    uint32_t win = 2u * (uint32_t)r + 1u;
    int sh = 31 - __builtin_clz(win - 1u);
    uint16_t mul = (uint16_t)(((1u << (16 + sh)) + win - 1u) / win);
    uint16_t bias = (uint16_t)r;
    size_t wt = ((size_t)w + 15u) & ~15u;
    size_t ht = ((size_t)h + 15u) & ~15u;
    size_t max_dim = wt > ht ? wt : ht;
    size_t sz_tr = (size_t)w * ht;
    size_t sz_nm = (size_t)h * wt;
    /* The transposed input is dead once the first blur finishes. Reuse it for the normal orientation. */
    size_t sz_t1 = sz_tr > sz_nm ? sz_tr : sz_nm;
    size_t sums_off = sz_t1 + sz_tr;  /* both strides already padded to 16 bytes */
    size_t need = sums_off + max_dim * sizeof(uint16_t);
    int owned;
    uint8_t *buf = blur_workspace(need, &owned);
    if (!buf) return;
    uint8_t *t1 = buf;
    uint8_t *t2 = buf + sz_t1;
    uint16_t *sums = (uint16_t *)(buf + sums_off);

    for (int pass = 0; pass < 3; pass++) {
        int in_m = pad > pass * r ? pad - pass * r : 0;
        int out_m = pad > (pass + 1) * r ? pad - (pass + 1) * r : 0;
        int ix0 = in_m, ix1 = w - in_m, iy0 = in_m, iy1 = h - in_m;
        int ox0 = out_m, ox1 = w - out_m, oy0 = out_m, oy1 = h - out_m;
        if (ix0 >= ix1 || iy0 >= iy1) continue;
        /* Zero only the border strips of t1 that blur_bytes_v_u16 reads outside [ix0..ix1). */
        int rlo = ox0 - r > 0 ? ox0 - r : 0;
        int rhi = ox1 + r < w ? ox1 + r : w;
        for (int ky = rlo; ky < ix0; ky++) memset(t1 + (size_t)ky * ht + iy0, 0, (size_t)(iy1 - iy0));
        for (int ky = ix1; ky < rhi; ky++) memset(t1 + (size_t)ky * ht + iy0, 0, (size_t)(iy1 - iy0));
        /* H blur via transpose -> vertical SIMD blur -> transpose back (reusing t1) */
        transpose_a8(px, (size_t)stride, t1, ht, ix0, ix1, iy0, iy1);
        blur_bytes_v_u16(t1, ht, t2, ht, w, r, ox0, ox1, (size_t)iy0, (size_t)iy1, sums, bias, mul, sh);
        int vlo = oy0 - r > 0 ? oy0 - r : 0;
        int vhi = oy1 + r < h ? oy1 + r : h;
        for (int ky = vlo; ky < iy0; ky++) memset(t1 + (size_t)ky * wt + ox0, 0, (size_t)(ox1 - ox0));
        for (int ky = iy1; ky < vhi; ky++) memset(t1 + (size_t)ky * wt + ox0, 0, (size_t)(ox1 - ox0));
        transpose_a8(t2, ht, t1, wt, iy0, iy1, ox0, ox1);
        /* V blur directly into px */
        blur_bytes_v_u16(t1, wt, px, (size_t)stride, h, r, oy0, oy1, (size_t)ox0, (size_t)ox1, sums, bias, mul, sh);
    }
    if (owned) free(buf);
}

static inline uint32_t shadow_blend(uint32_t v, unsigned m, const float *alut, float i0, float i1, float i2) {
    float a = alut[m];
    float b0 = (float)(v & 255u), b1 = (float)((v >> 8) & 255u), b2 = (float)((v >> 16) & 255u);
    return 0xff000000u
             | (uint32_t)(b0 + (i0 - b0) * a + .5f)
             | ((uint32_t)(b1 + (i1 - b1) * a + .5f) << 8)
             | ((uint32_t)(b2 + (i2 - b2) * a + .5f) << 16);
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

    if (direct) {
        uint32_t all = 0xff000000u;
        for (int y = y0; y < y1; y++) {
            const uint32_t *f = (const uint32_t *)(from + (size_t)y * fs) + x0;
            for (int x = 0; x < span; x++) all &= f[x];
        }
        if (all != 0xff000000u) return 0;
        for (int y = y0; y < y1; y++) {
            uint32_t *restrict f = (uint32_t *)(from + (size_t)y * fs) + x0;
            const unsigned char *restrict c = cover + (size_t)(y - my) * cs + (x0 - mx);
            int x = 0;
            for (; x + 7 < span; x += 8) {
                uint64_t m8;
                memcpy(&m8, c + x, sizeof m8);
                if (!m8) continue;
                for (int j = 0; j < 8; j++) {
                    unsigned m = c[x + j];
                    if (!m) continue;
                    uint32_t v = f[x + j];
                    f[x + j] = shadow_blend(v, m, alut, i0, i1, i2);
                }
            }
            for (; x < span; x++) {
                unsigned m = c[x];
                if (!m) continue;
                uint32_t v = f[x];
                f[x] = shadow_blend(v, m, alut, i0, i1, i2);
            }
        }
        cairo_surface_mark_dirty_rectangle(to, x0, y0, span, y1 - y0);
        return 1;
    }

    cairo_surface_t *mixed = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, span, y1 - y0);
    if (cairo_surface_status(mixed) != CAIRO_STATUS_SUCCESS) { cairo_surface_destroy(mixed); return 0; }
    unsigned char *out = cairo_image_surface_get_data(mixed);
    int os = cairo_image_surface_get_stride(mixed);
    uint32_t all = 0xff000000u;
    for (int y = y0; y < y1; y++) {
        const uint32_t *restrict f = (const uint32_t *)(from + (size_t)y * fs) + x0;
        const unsigned char *restrict c = cover + (size_t)(y - my) * cs + (x0 - mx);
        uint32_t *restrict o = (uint32_t *)(out + (size_t)(y - y0) * os);
        for (int x = 0; x < span; x++) {
            uint32_t v = f[x];
            unsigned m = c[x];
            all &= v;
            if (!m) { o[x] = v | 0xff000000u; continue; }
            o[x] = shadow_blend(v, m, alut, i0, i1, i2);
        }
    }
    int opaque = all == 0xff000000u;
    if (opaque) {
        cairo_surface_mark_dirty(mixed);
        cairo_set_source_surface(cr, mixed, x0 - ox, y0 - oy);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
        cairo_paint(cr);                           /* a fill would take the caller's path with it */
    }
    cairo_surface_destroy(mixed);
    return opaque;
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
/* takes pat */
static void shadow_of_group(cairo_t *cr, cairo_pattern_t *pat, int reusable, const double *rgba, double radius, double dx, double dy) {
    cairo_surface_t *s = NULL;
    if (cairo_pattern_get_surface(pat, &s) != CAIRO_STATUS_SUCCESS || cairo_surface_get_type(s) != CAIRO_SURFACE_TYPE_IMAGE) { cairo_pattern_destroy(pat); return; }
    cairo_surface_flush(s);
    double ox, oy; cairo_surface_get_device_offset(s, &ox, &oy);
    int sw = cairo_image_surface_get_width(s), sh = cairo_image_surface_get_height(s), ss = cairo_image_surface_get_stride(s) / 4;
    const uint32_t *spx = (const uint32_t *)cairo_image_surface_get_data(s);
    double rad = radius * shadow_scale(cr);
    int r = (int)lround((sqrt(rad * rad + 1) - 1) / 2);   /* three box passes of width 2r+1 ~ a Gaussian with sigma = radius / 2 */
    int pad = 3 * r + 2;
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
        cairo_pattern_destroy(pat);
        return;
    }
    int W = maxx - minx + 1 + 2 * pad, H = maxy - miny + 1 + 2 * pad;
    cairo_surface_t *a8 = cairo_image_surface_create(CAIRO_FORMAT_A8, W, H);
    if (cairo_surface_status(a8) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(a8);
        cairo_pattern_destroy(pat);
        return;
    }
    /* Cairo already cleared the padding around the shape. */
    uint8_t *apx = cairo_image_surface_get_data(a8); int as = cairo_image_surface_get_stride(a8);
    for (int y = miny; y <= maxy; y++) {
        const uint32_t *src_row = spx + (size_t)y * ss + minx;
        uint8_t *dst_row = apx + (size_t)(y - miny + pad) * as + pad;
        int span = maxx - minx + 1;
        for (int x = 0; x < span; x++) dst_row[x] = (uint8_t)(src_row[x] >> 24);
    }
    if (recycle) recycle_shadow(s, dirty_y0, dirty_y1);
    blur_a8_3pass(apx, W, H, as, r, pad);
    cairo_surface_mark_dirty(a8);
    double ddx = dx, ddy = dy; cairo_user_to_device_distance(cr, &ddx, &ddy);
    double left = minx - pad - ox + ddx, top = miny - pad - oy + ddy;
    cairo_save(cr);
    cairo_identity_matrix(cr);
    if (!shade_exact(cr, a8, left, top, rgba)) {
        cairo_set_source_rgba(cr, rgba[0], rgba[1], rgba[2], rgba[3]);
        cairo_mask_surface(cr, a8, left, top);
    }
    cairo_restore(cr);
    cairo_surface_destroy(a8);
    cairo_pattern_destroy(pat);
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
    if (rgba && cairo_pattern_get_surface(pat, &s) == CAIRO_STATUS_SUCCESS && cairo_surface_get_type(s) == CAIRO_SURFACE_TYPE_IMAGE) {
        cairo_surface_flush(s);
        int w = cairo_image_surface_get_width(s), h = cairo_image_surface_get_height(s), st = cairo_image_surface_get_stride(s) / 4;
        uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
        double m[4] = { rgba[2] * rgba[3], rgba[1] * rgba[3], rgba[0] * rgba[3], rgba[3] };   /* B G R A in memory order */
        double k[4];
        for (int c = 0; c < 4; c++) k[c] = fmin(1, fmax(0, m[c]));
        if (k[0] != 1.0 || k[1] != 1.0 || k[2] != 1.0 || k[3] != 1.0) {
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
    cairo_pattern_destroy(pat);
}

static void transpose_u32(const uint32_t *restrict src, size_t sstride, uint32_t *restrict dst, size_t dstride, int w, int h) {
    int y = 0;
    for (; y + 7 < h; y += 8) {
        int x = 0;
        for (; x + 7 < w; x += 8) {
            const uint32_t *s0 = src + (size_t)y * sstride + x;
            uint32_t *d0 = dst + (size_t)x * dstride + y;
            for (int i = 0; i < 8; i++) {
                uint32_t *di = d0 + (size_t)i * dstride;
                di[0] = s0[0 * sstride + i]; di[1] = s0[1 * sstride + i];
                di[2] = s0[2 * sstride + i]; di[3] = s0[3 * sstride + i];
                di[4] = s0[4 * sstride + i]; di[5] = s0[5 * sstride + i];
                di[6] = s0[6 * sstride + i]; di[7] = s0[7 * sstride + i];
            }
        }
        for (; x < w; x++) {
            const uint32_t *s0 = src + (size_t)y * sstride + x;
            uint32_t *di = dst + (size_t)x * dstride + y;
            for (int j = 0; j < 8; j++) di[j] = s0[(size_t)j * sstride];
        }
    }
    for (; y < h; y++) {
        const uint32_t *sy = src + (size_t)y * sstride;
        for (int x = 0; x < w; x++) dst[(size_t)x * dstride + y] = sy[x];
    }
}

/* Vectorizable vertical box blur of ARGB bytes (edge-clamped when `pad`, zero-padded otherwise) for r <= 100. */
static void blur_argb_v_u16(const uint8_t *restrict src, size_t sstride, uint8_t *restrict dst, size_t dstride,
                            size_t row_bytes, int h, int r, int pad, uint16_t *restrict sums, uint16_t mul, int sh) {
    const uint8_t *first_r = src, *last_r = src + (size_t)(h - 1) * sstride;
    if (pad) {
        uint16_t mult = (uint16_t)(r + 1);
        for (size_t x = 0; x < row_bytes; x++) sums[x] = (uint16_t)((uint16_t)first_r[x] * mult);
    } else {
        for (size_t x = 0; x < row_bytes; x++) sums[x] = (uint16_t)first_r[x];
    }
    for (int k = 1; k <= r; k++) {
        const uint8_t *kr = k < h ? src + (size_t)k * sstride : (pad ? last_r : NULL);
        if (!kr) break;
        for (size_t x = 0; x < row_bytes; x++) sums[x] = (uint16_t)(sums[x] + kr[x]);
    }
    for (int y = 0; y < h; y++) {
        uint8_t *restrict to = dst + (size_t)y * dstride;
        const uint8_t *add_r = y + r + 1 < h ? src + (size_t)(y + r + 1) * sstride : (pad ? last_r : NULL);
        const uint8_t *sub_r = y >= r ? src + (size_t)(y - r) * sstride : (pad ? first_r : NULL);
        if (add_r && sub_r) {
            for (size_t x = 0; x < row_bytes; x++) {
                uint16_t s = sums[x];
                to[x] = (uint8_t)((uint16_t)(((uint32_t)s * (uint32_t)mul) >> 16) >> sh);
                sums[x] = (uint16_t)(s + (uint16_t)add_r[x] - (uint16_t)sub_r[x]);
            }
        } else if (add_r) {
            for (size_t x = 0; x < row_bytes; x++) {
                uint16_t s = sums[x];
                to[x] = (uint8_t)((uint16_t)(((uint32_t)s * (uint32_t)mul) >> 16) >> sh);
                sums[x] = (uint16_t)(s + (uint16_t)add_r[x]);
            }
        } else if (sub_r) {
            for (size_t x = 0; x < row_bytes; x++) {
                uint16_t s = sums[x];
                to[x] = (uint8_t)((uint16_t)(((uint32_t)s * (uint32_t)mul) >> 16) >> sh);
                sums[x] = (uint16_t)(s - (uint16_t)sub_r[x]);
            }
        } else {
            for (size_t x = 0; x < row_bytes; x++)
                to[x] = (uint8_t)((uint16_t)(((uint32_t)sums[x] * (uint32_t)mul) >> 16) >> sh);
        }
    }
}

/* 3-pass separable box blur of premultiplied ARGB pixels (transparent outside, or edge repeated when `pad`). */
static void blur_argb_3pass(uint32_t *px, int w, int h, int stride, int r, int pad) {
    if (r < 1 || w < 1 || h < 1) return;
    if (r > 32767) r = 32767;
    if (r <= 100) {
        uint32_t win = 2u * (uint32_t)r + 1u;
        int sh = 31 - __builtin_clz(win - 1u);
        uint16_t mul = (uint16_t)(((1u << (16 + sh)) + win - 1u) / win);
        size_t max_bytes = 4u * (size_t)(w > h ? w : h);
        size_t npix = (size_t)w * (size_t)h;
        size_t sz_buf = npix * sizeof(uint32_t);
        size_t sums_off = (2u * sz_buf + 15u) & ~15u;
        size_t need = sums_off + max_bytes * sizeof(uint16_t);
        int owned;
        uint8_t *buf = blur_workspace(need, &owned);
        if (!buf) return;
        uint32_t *t1 = (uint32_t *)buf;
        uint32_t *t2 = (uint32_t *)(buf + sz_buf);
        uint16_t *sums = (uint16_t *)(buf + sums_off);
        for (int pass = 0; pass < 3; pass++) {
            transpose_u32(px, (size_t)stride, t1, (size_t)h, w, h);
            blur_argb_v_u16((const uint8_t *)t1, 4u * (size_t)h, (uint8_t *)t2, 4u * (size_t)h, 4u * (size_t)h, w, r, pad, sums, mul, sh);
            transpose_u32(t2, (size_t)h, t1, (size_t)w, h, w);
            blur_argb_v_u16((const uint8_t *)t1, 4u * (size_t)w, (uint8_t *)px, 4u * (size_t)stride, 4u * (size_t)w, h, r, pad, sums, mul, sh);
        }
        if (owned) free(buf);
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
    cairo_pattern_destroy(pat);
}

/* SwiftUI-style visual effects on a group pushed with isim_gfx_push_group (the content of one view):
   v[0..19]  4x5 colour matrix, rows R G B A, columns r g b a bias, on unpremultiplied 0..1 values (v[29] flag 1)
   v[20]     blur radius in points (Gaussian-like: three box passes); v[29] flag 4 = opaque (edges repeat, no fade)
   v[21]     blend mode: 0 normal, 1 multiply, 2 screen, 3 overlay, 4 darken, 5 lighten, 6 colour dodge, 7 colour
             burn, 8 soft light, 9 hard light, 10 difference, 11 exclusion, 12 hue, 13 saturation, 14 colour,
             15 luminosity, 16 source atop, 17 destination over, 18 destination out, 19 plus darker, 20 plus lighter
   v[22..25] shadow colour (rgba; alpha 0 = no shadow), v[26] shadow radius (sigma), v[27] v[28] shadow offset (points)
   The effects apply inside `rect` (the view's bounds, user space) widened by what the blur and shadow need, then
   the group is painted with `alpha` and the blend mode. */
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
    if (v && cairo_pattern_get_surface(pat, &s) == CAIRO_STATUS_SUCCESS && cairo_surface_get_type(s) == CAIRO_SURFACE_TYPE_IMAGE) {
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
            /* A failed shadow allocation must still let the group's content through. */
            cairo_surface_t *a8 = shadowA > 0 ? cairo_image_surface_create(CAIRO_FORMAT_A8, W, H) : NULL;
            if (a8 && cairo_surface_status(a8) == CAIRO_STATUS_SUCCESS) {
                uint8_t *apx = cairo_image_surface_get_data(a8); int as = cairo_image_surface_get_stride(a8);
                for (int yy = 0; yy < H; yy++) for (int xx = 0; xx < W; xx++) apx[yy * as + xx] = px[(yy + Y0) * ss + xx + X0] >> 24;
                int r = (int)lround((sqrt(4 * srad * srad + 1) - 1) / 2);
                blur_a8_3pass(apx, W, H, as, r, 0);
                cairo_surface_mark_dirty(a8);
                double ddx = v[27], ddy = v[28]; cairo_user_to_device_distance(cr, &ddx, &ddy);
                cairo_save(cr);
                cairo_identity_matrix(cr);
                cairo_set_operator(cr, ops[blend]);
                const double shade[4] = { v[22], v[23], v[24], v[25] * alpha };
                if (blend || !shade_exact(cr, a8, X0 - ox + ddx, Y0 - oy + ddy, shade)) {
                    cairo_set_source_rgba(cr, v[22], v[23], v[24], v[25] * alpha);
                    cairo_mask_surface(cr, a8, X0 - ox + ddx, Y0 - oy + ddy);
                }
                cairo_restore(cr);
            }
            if (a8) cairo_surface_destroy(a8);
        }
    }
    cairo_save(cr);
    cairo_set_operator(cr, ops[blend]);
    cairo_set_source(cr, pat);
    if (alpha >= 0.999) cairo_paint(cr); else cairo_paint_with_alpha(cr, alpha);
    cairo_restore(cr);
    cairo_pattern_destroy(pat);
}
