/* UIAlertController: iOS 17/18-style alerts (centered 270 pt card) and action sheets (bottom cards,
 * separate Cancel). Presented over the presenter with a dimming layer. With --os 26/27: the Liquid Glass alert
 * (wider glass card with large corners, leading-aligned text, capsule buttons; the preferred action filled with
 * the tint) and glass action sheet cards. */
#import "UIKitPrivate.h"
#import "UIKitInputPrivate.h"
#import "CAPrivate.h"
#import <objc/runtime.h>
#include <math.h>
#include "../../runtime/glass_color.h"

@interface UIPopoverPresentationController (IsimAnchor)
- (void)_isim_anchorOnly;
- (CGRect)_isim_anchorInView:(UIView *)container fallback:(nullable UIView *)fallback;
- (void)setArrowDirection:(UIPopoverArrowDirection)direction;
@end

@class __IsimAlertButton;
@interface UIAlertAction ()
@property (nonatomic, copy) void (^handler)(UIAlertAction *);
@property (nullable, nonatomic, readwrite) NSString *title;
@property (nonatomic, readwrite) UIAlertActionStyle style;
@property (nonatomic, weak) __IsimAlertButton *_isim_button;          /* enabling the action updates its button */
@end

@interface __IsimAlertButton : UIControl
@property (nonatomic, strong) UIAlertAction *action;
@property (nonatomic, strong) UILabel *label;
@property (nonatomic, strong) UIColor *onColor;
@property (nonatomic) BOOL capsule;                         /* iOS 26 capsule button */
@property (nonatomic, strong) UIColor *capsuleFill;
@property (nonatomic) BOOL adds;                            /* its fill, white or black, is added or taken away, not mixed */
@end
/* the iOS 26 alert card: glass under a mostly opaque body (alerts stay readable over any content) */
@interface __IsimGlassCard : UIView
@property (nonatomic) BOOL menu;
@property (nonatomic) UIPopoverArrowDirection arrow;
@property (nonatomic) CGFloat arrowOffset;
@end
/* two actions sit side by side only when both titles fit there; otherwise they stack (like iOS) */
static BOOL isim_alert_titles_fit(NSArray<UIAlertAction *> *actions, CGFloat width) {
    UIFont *f = [UIFont systemFontOfSize:17 weight:UIFontWeightSemibold];
    for (UIAlertAction *a in actions) if ([a.title ?: @"" sizeWithAttributes:@{ NSFontAttributeName: f }].width > width) return NO;
    return YES;
}
/* An alert or an anchored menu is glass, fitted to a phone in light and dark: it blurs its backdrop in cells of 2 2/3
   points, bends it inwards along a 20 point band as other glass does, and an outer lens brings in what lies beyond the
   nearest edge. That reaches .355 of the card's shorter side inwards and .367 outwards, in the shape of a circle. Both
   mix differently with darker and brighter colours: bright and colour are the outer lens's shares of brightness and
   colour, { at black, more by the backdrop's luma }; up and down the inner lens's for what gets brighter and darker.
   tone = { black, luma, luma^2, chroma gain }. inward: an alert's lenses lean this far to the sides. */
struct card_lens { double inward, tone[4]; };
struct card_share { double bright[2], colour[2], up, down; };
struct card_shade { struct card_lens lens; CGSize size; double corner, n; BOOL dark, menu;
    CGPoint arrow, point, origin; /* the middle of the pointer's base and the way it points (none: 0, 0); where the backdrop starts */
    CGPoint screen;                                      /* where that is on the screen */
    float *beyond;                                       /* what is brighter than white or darker than black, a point each */
    uint32_t *behind; int across, down; };               /* the blurred backdrop, a pixel per point */
static const struct card_lens card_lenses[2][2] = {
    { { .45, { .4105, 1.0229, -.4517, 1.0424 } }, { .45, { .1242, .7945, .0027, 1.2255 } } },   /* alert */
    { { 0, { .4519, .8682, -.3104, 1.0650 } }, { 0, { .1241, .8135, -.2702, 1.1607 } } },       /* menu */
};
static const struct card_share card_shares[2] = {
    { { -.6465, .9427 }, { -.4365, 1.0448 }, .414, .017 }, { { .2245, -.7604 }, { .3912, -1.2968 }, .057, .478 },
};
static const double card_reach = .355, card_gather = .367, card_cell = 8 / 3.;
static double card_luma(const double c[3]) { return .0722 * c[0] + .7152 * c[1] + .2126 * c[2]; }
/* How deep the point (u, v) from the card's centre lies under its edge, and the way out: straight to the nearest side,
   or across a continuous corner, which is close to the superellipse |dx|^n + |dy|^n = corner^n. */
static double card_depth(const struct card_shade *c, double u, double v, double *nx, double *ny) {
    double dx = fabs(u) - c->size.width / 2 + c->corner, dy = fabs(v) - c->size.height / 2 + c->corner, out = fmax(dx, dy);
    *nx = dx >= dy; *ny = !*nx;
    if (dx > 0 && dy > 0) {
        double a = pow(dx, c->n - 1), b = pow(dy, c->n - 1), length = sqrt(a * a + b * b);
        out = pow(a * dx + b * dy, 1 / c->n); *nx = a / length; *ny = b / length;
    }
    *nx = copysign(*nx, u); *ny = copysign(*ny, v);
    return c->corner - out;
}
/* The soft darker ring that all regular glass has along its outline, 8 points further down (glass_shade in host.c). */
static double card_ring(const struct card_shade *c, double u, double v) {
    double nx, ny, inside = (card_depth(c, u, v - 8, &nx, &ny) - 2) / 6.5;
    return .0175 * exp(-inside * inside);
}
/* The pointer's outline: how far out it reaches this far from its middle. Its tip is 12.9 points out, its base 32 wide. */
enum { PointerSteps = 12 };
static const double pointer_curves[2][4][2] = { { {0, 13.05}, {.9, 13.05}, {1.9, 12.15}, {3, 11} }, { {3, 11}, {9, 5}, {11, 0}, {16, 0} } };
static void pointer_outline(double at[2 * PointerSteps + 2][2]) {
    for (int k = 0; k < 2; k++) for (int i = 0; i <= PointerSteps; i++) {
        double t = (double)i / PointerSteps, q = 1 - t, b[] = {q * q * q, 3 * q * q * t, 3 * q * t * t, t * t * t}, *to = at[k * PointerSteps + i];
        to[0] = to[1] = 0;
        for (int j = 0; j < 4; j++) for (int c = 0; c < 2; c++) to[c] += b[j] * pointer_curves[k][j][c];
    }
    at[2 * PointerSteps + 1][0] = 40; at[2 * PointerSteps + 1][1] = 0;            /* the card's own edge goes on */
}
enum { PointerReach = 14, PointerRoom = 24 };                 /* it stays within these: outwards, and to each side */
static BOOL card_by_pointer(const struct card_shade *c, double u, double v, double *side, double *out) {
    if (c->point.x == 0 && c->point.y == 0) return NO;
    double x = u + c->size.width / 2 - c->arrow.x, y = v + c->size.height / 2 - c->arrow.y;
    *out = x * c->point.x + y * c->point.y; *side = y * c->point.x - x * c->point.y;
    return fabs(*side) < PointerRoom && *out > -8 && *out < PointerReach + 1;
}
/* card_depth for the card together with its pointer */
static double card_edge(const struct card_shade *c, double u, double v, double *nx, double *ny) {
    static _Thread_local double at[2 * PointerSteps + 2][2];
    double side, out, nearest = 1e9, px = 0, py = 0;
    if (!card_by_pointer(c, u, v, &side, &out)) return card_depth(c, u, v, nx, ny);
    if (!at[2 * PointerSteps + 1][0]) pointer_outline(at);
    double across = fabs(side); BOOL inside = NO;
    for (int i = 0; i <= 2 * PointerSteps; i++) {
        const double *a = at[i], *b = at[i + 1];
        double ex = b[0] - a[0], ey = b[1] - a[1], along = fmin(1, fmax(0, ((across - a[0]) * ex + (out - a[1]) * ey) / (ex * ex + ey * ey)));
        double qx = across - a[0] - along * ex, qy = out - a[1] - along * ey, d = qx * qx + qy * qy;
        if (across >= a[0] && across < b[0]) inside = out < a[1] + (across - a[0]) / ex * ey;
        if (d < nearest) { double length = sqrt(ex * ex + ey * ey); nearest = d; px = -ey / length; py = ex / length; }      /* the way out */
    }
    if (side < 0) px = -px;
    *nx = py * c->point.x - px * c->point.y; *ny = py * c->point.y + px * c->point.x;
    return inside ? sqrt(nearest) : -sqrt(nearest);
}
/* The backdrop as the phone blurs it: averaged into cells counted from the screen's corner, each then mixed with those up
   to two away by a round filter (the same as glass_cells in host.c). Between the cells it is interpolated. */
struct card_cells { float (*at)[3]; int w, h; double x, y; };       /* x, y: where the snapshot starts, in cells */
static BOOL card_blur(struct card_cells *c, const uint32_t *px, int w, int h, int stride, double size, double x, double y) {
    static const float mix[3][3] = { { 440 / 4096.f, 355 / 4096.f, 225 / 4096.f }, { 355 / 4096.f, 308 / 4096.f, 13 / 4096.f }, { 225 / 4096.f, 13 / 4096.f, 0 } };
    double x0 = floor(x / size), y0 = floor(y / size);
    c->x = x / size - x0; c->y = y / size - y0;
    c->w = (int)ceil(c->x + w / size); c->h = (int)ceil(c->y + h / size);
    size_t n = (size_t)c->w * c->h;
    float (*sum)[3] = calloc(n, sizeof *sum), *part = calloc(n, sizeof *part);
    c->at = malloc(n * sizeof *c->at);
    if (!sum || !part || !c->at) { free(sum); free(part); free(c->at); c->at = NULL; return NO; }
    for (int j = 0; j < h; j++) {
        const uint32_t *from = px + (size_t)j * stride;
        double top = c->y + j / size, end = c->y + (j + 1) / size;
        int l = (int)top, next = MIN(c->h - 1, l + 1); float low = (float)fmax(0, end - l - 1), high = (float)(end - top) - low;
        for (int i = 0; i < w; i++) {
            double left = c->x + i / size, right = c->x + (i + 1) / size;
            int k = (int)left, also = MIN(c->w - 1, k + 1); float later = (float)fmax(0, right - k - 1), now = (float)(right - left) - later;
            const size_t to[4] = { (size_t)l * c->w + k, (size_t)l * c->w + also, (size_t)next * c->w + k, (size_t)next * c->w + also };
            const float share[4] = { high * now, high * later, low * now, low * later };
            for (int q = 0; q < 4; q++) if (share[q] > 0) {
                for (int b = 0; b < 3; b++) sum[to[q]][b] += share[q] * (from[i] >> 8 * b & 255);
                part[to[q]] += share[q];
            }
        }
    }
    for (size_t i = 0; i < n; i++) for (int b = 0; b < 3; b++) sum[i][b] /= fmaxf(part[i], 1e-6f);
    for (int j = 0; j < c->h; j++) for (int i = 0; i < c->w; i++) for (int b = 0; b < 3; b++) {
        float all = 0;
        for (int v = -2; v <= 2; v++) for (int u = -2; u <= 2; u++)
            all += mix[abs(v)][abs(u)] * sum[(size_t)MIN(c->h - 1, MAX(0, j + v)) * c->w + MIN(c->w - 1, MAX(0, i + u))][b];
        c->at[(size_t)j * c->w + i][b] = all;
    }
    free(sum); free(part);
    return YES;
}
/* x, y: in points from the snapshot's corner. The screen ends where the snapshot does; beyond it the backdrop is mirrored. */
static void card_look(double to[3], const struct card_cells *c, double size, double w, double h, double x, double y) {
    x = fmin(fabs(x), 2 * w - x) / size + c->x - .5; y = fmin(fabs(y), 2 * h - y) / size + c->y - .5;
    x = fmin(c->w - 1, fmax(0, x)); y = fmin(c->h - 1, fmax(0, y));
    int i = (int)x, j = (int)y, right = i + 1 < c->w, down = j + 1 < c->h ? c->w : 0;
    const float (*b)[3] = (const float (*)[3])c->at + (size_t)j * c->w + i;
    for (int k = 0; k < 3; k++) {
        double top = b[0][k] + (b[right][k] - b[0][k]) * (x - i);
        to[k] = top + (b[down][k] + (b[down + right][k] - b[down][k]) * (x - i) - top) * (y - j);
    }
}
/* the group holds the backdrop, a pixel per point is enough */
static void card_bend(void *ctx, uint32_t *px, int w, int h, int stride, double x0, double y0, double scale) {
    struct card_shade *c = ctx;
    const struct card_lens *q = &c->lens;
    const struct card_share *part = &card_shares[c->dark];
    double hx = c->size.width / 2, hy = c->size.height / 2, shorter = 2 * fmin(hx, hy), arrow = PointerReach, W = w / scale, H = h / scale;
    struct card_cells cells;
    uint32_t *behind = malloc((size_t)w * h * sizeof *behind);
    if (!behind || !card_blur(&cells, px, w, h, stride, card_cell * scale, c->screen.x * scale, c->screen.y * scale)) { free(behind); return; }
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        double x = (i + .5) / scale, y = (j + .5) / scale, u = c->origin.x + x - hx, v = c->origin.y + y - hy, nx, ny, was[3], c0[3], c1[3];
        card_look(was, &cells, card_cell, W, H, x, y);
        uint32_t pixel = 255u << 24;
        for (int k = 0; k < 3; k++) { c0[k] = was[k]; pixel |= (uint32_t)(was[k] + .5) << 8 * k; }
        behind[(size_t)j * w + i] = pixel;
        if (fabs(u) > hx + arrow || fabs(v) > hy + arrow) continue;
        double depth = card_depth(c, u, v, &nx, &ny), under = card_luma(was);
        double side, out;
        if (card_by_pointer(c, u, v, &side, &out)) depth = fmax(0, card_edge(c, u, v, &nx, &ny));
        else if ((c->point.x != 0 || c->point.y != 0) && out < 0 && fabs(side) < 16)       /* below its pointer the card has no edge: the nearest is beside it */
            depth = -out < shorter / 2 ? sqrt(out * out + (16 - fabs(side)) * (16 - fabs(side))) : depth;
        if (q->inward > 0) {
            nx += q->inward * u / hx; ny += q->inward * v / hy;
            double length = sqrt(nx * nx + ny * ny);
            if (length > 1e-9) { nx /= length; ny /= length; }
        }
        double fade = fmin(1, 1 - depth / 20);
        if (fade > 0) {
            double shift = 60 * (1 - sqrt(1 - fade * fade));
            card_look(c1, &cells, card_cell, W, H, x - nx * shift, y - ny * shift);
            for (int k = 0; k < 3; k++) c0[k] += (c1[k] - c0[k]) * (c1[k] > c0[k] ? part->up : part->down);
        }
        double luma = card_luma(c0);
        fade = fmin(1, 1 - depth / (card_reach * shorter));
        if (fade > 0) {
            double shift = card_gather * shorter * (1 - sqrt(1 - fade * fade)), l = under / 255;
            card_look(c1, &cells, card_cell, W, H, x + nx * shift, y + ny * shift);
            double away = card_luma(c1), more = fmax(0, part->bright[0] + part->bright[1] * l) * (away - under), colour = fmax(0, part->colour[0] + part->colour[1] * l);
            for (int k = 0; k < 3; k++) c0[k] += more + colour * (c1[k] - away - was[k] + under);
            luma += more;
        }
        double l = luma / 255, lift = 255 * (q->tone[0] + l * (q->tone[1] - q->tone[3] + l * q->tone[2])) + .5;
        lift -= card_ring(c, u, v) * (lift - .5 + q->tone[3] * luma);
        int bx = (int)floor(u + hx), by = (int)floor(v + hy), bw = (int)ceil(2 * hx);
        float *beyond = c->beyond && bx >= 0 && by >= 0 && bx < bw && by < (int)ceil(2 * hy) ? c->beyond + 3 * ((size_t)by * bw + bx) : NULL;
        pixel = 255u << 24;
        for (int k = 0; k < 3; k++) {
            double exact = lift + q->tone[3] * c0[k], shown = fmin(255, fmax(0, exact));
            pixel |= (uint32_t)shown << 8 * k;
            if (beyond) beyond[k] = (float)((fmax(0, exact - 255.5) + fmin(0, exact - .5)) / 255);
        }
        px[(size_t)j * stride + i] = pixel;
    }
    free(cells.at);
    c->behind = behind; c->across = w; c->down = h;
}
static double p3_decode(double v) { v = fmin(1, fmax(0, v)); return v <= .04045 ? v / 12.92 : pow((v + .055) / 1.055, 2.4); }
static double p3_encode(double v) { double a = fabs(v); return copysign(a <= .0031308 ? 12.92 * a : 1.055 * pow(a, 1 / 2.4) - .055, v); }
/* Light along the edges that face up or down, the same as on other regular glass (glass_bevel in host.c): it comes from
   nearly a quarter of the card's shorter side away, takes its colour and adds up in Display P3. Then a faint tail. */
static void card_rim(void *ctx, uint32_t *px, int w, int h, int stride, double x0, double y0, double scale) {
    const struct card_shade *c = ctx;
    double hx = c->size.width / 2, hy = c->size.height / 2, deep = 6.5, reach = glass_light_reach(fmin(hx, hy));
    for (int j = 0; j < h; j++) {
        double v = y0 + (j + .5) / scale - hy;
        BOOL beside = c->point.x != 0 && fabs(v + hy - c->arrow.y) < PointerRoom;
        if (fabs(v) < hy - c->corner && !beside) continue;
        for (int i = 0; i < w; i++) {
            double u = x0 + (i + .5) / scale - hx, nx, ny, dx = fabs(u) - hx + c->corner, dy = fabs(v) - hy + c->corner, side, out;
            if (!card_by_pointer(c, u, v, &side, &out) && dx * dx * (dx > 0) + dy * dy * (dy > 0) < (c->corner - deep) * (c->corner - deep)) continue;      /* certainly too deep */
            double depth = card_edge(c, u, v, &nx, &ny), rest = (deep - depth) / (deep - 1);
            if (depth < 0 || rest <= 0) continue;
            double up = fabs(ny), square = up * up, fourth = square * square;
            double level = fourth * fourth * fourth * fourth * fourth;
            double tail = level * fourth * fmin(1, rest) * (c->dark ? .06 : .55 * fmin(1, rest));
            double rim = 1 - depth / 1.18;
            uint32_t *p = px + (size_t)j * stride + i, pixel = *p & 255u << 24;
            double rgb[3];
            for (int k = 0; k < 3; k++) { double was = (*p >> (16 - 8 * k)) & 255; rgb[k] = (was + (255 - was) * tail) / 255; }
            if (rim > 0 && c->behind) {
                double away = reach + depth, x = u + hx + nx * away - c->origin.x, y = v + hy + ny * away - c->origin.y;
                uint32_t far = c->behind[(size_t)fmin(c->down - 1, fmax(0, y)) * c->across + (size_t)fmin(c->across - 1, fmax(0, x))];
                double from[3], under[3];
                glass_linear_p3(from, p3_decode((far >> 16 & 255) / 255.), p3_decode((far >> 8 & 255) / 255.), p3_decode((far & 255) / 255.));
                glass_linear_p3(under, p3_decode(rgb[0]), p3_decode(rgb[1]), p3_decode(rgb[2]));
                for (int k = 0; k < 3; k++) {
                    from[k] = p3_encode(from[k]);
                    under[k] = p3_encode(under[k]);
                }
                rim *= .7 * up * sqrt(up) + .3 * level;
                if (!c->menu) rim *= c->dark ? 1.14 - .63 * fabs(u) / hx : 1.1 - .4 * fabs(u) / hx;
                glass_edge_light(under, from, rim, c->dark);
                glass_linear_srgb(rgb, p3_decode(under[0]), p3_decode(under[1]), p3_decode(under[2]));
                for (int k = 0; k < 3; k++) rgb[k] = p3_encode(rgb[k]);
            }
            for (int k = 0; k < 3; k++) pixel |= (uint32_t)(255 * fmin(1, fmax(0, rgb[k])) + .5) << (16 - 8 * k);
            *p = pixel;
        }
    }
}
/* The thin line around the outside, as beside other glass (glass_burn): it deepens what it is on, most on the upright
   sides, above and below only in light mode and an eighth as strong. */
static void card_line(void *ctx, uint32_t *px, int w, int h, int stride, double x0, double y0, double scale) {
    const struct card_shade *c = ctx;
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        double u = x0 + (i + .5) / scale - c->size.width / 2, v = y0 + (j + .5) / scale - c->size.height / 2, nx, ny;
        uint32_t *p = px + (size_t)j * stride + i, pixel = 0;
        if (fabs(u) > c->size.width / 2 - c->corner || fabs(v) > c->size.height / 2 - 1) {
            double out = -card_edge(c, u, v, &nx, &ny) * scale, line = out > 0 ? fmin(1, fmax(0, .5 * scale + .5 - out)) : 0;
            line *= c->dark ? nx * nx : nx * nx + .133 * ny * ny;
            if (line > 0) {
                pixel = 255u << 24;
                double over = c->dark ? (.0722 * (*p & 255) + .7152 * (*p >> 8 & 255) + .2126 * (*p >> 16 & 255)) / 255 - .42 : 0, keep = over > 0 ? exp(-2.4 * over) : 1;
                for (int k = 0; k < 24; k += 8) { double was = (*p >> k) & 255; pixel |= (uint32_t)(was * (1 - line * (1 - keep * (.095 + .605 * was / 255))) + .5) << k; }
            }
        }
        *p = pixel;
    }
}
@implementation __IsimGlassCard
/* The outline of a rounded pointer with its tip on the source side: the same one, turned to each of the four edges. */
- (BOOL)_arrowPath:(BOOL)closed {
    CGSize size = self.bounds.size;
    isim_gfx_save();
    switch (_arrow) {
    case UIPopoverArrowDirectionLeft: isim_gfx_translate(0, _arrowOffset); break;
    case UIPopoverArrowDirectionRight: isim_gfx_translate(size.width, _arrowOffset); isim_gfx_rotate(M_PI); break;
    case UIPopoverArrowDirectionUp: isim_gfx_translate(_arrowOffset, 0); isim_gfx_rotate(M_PI_2); break;
    case UIPopoverArrowDirectionDown: isim_gfx_translate(_arrowOffset, size.height); isim_gfx_rotate(-M_PI_2); break;
    default: isim_gfx_restore(); return NO;
    }
    isim_path_begin();
    isim_path_move(0, -16);
    isim_path_curve(0, -11, -5, -9, -11, -3);
    isim_path_curve(-12.15, -1.9, -13.05, -.9, -13.05, 0);
    isim_path_curve(-13.05, .9, -12.15, 1.9, -11, 3);
    isim_path_curve(-5, 9, 0, 11, 0, 16);
    if (closed) { isim_path_line(1, 16); isim_path_line(1, -16); isim_path_close(); }
    isim_gfx_restore();
    return YES;
}
- (BOOL)_drawLens:(BOOL)dark over:(int)behind in:(CGRect)r {
    CGSize size = self.bounds.size;
    BOOL side = _arrow == UIPopoverArrowDirectionLeft || _arrow == UIPopoverArrowDirectionRight;
    BOOL end = _arrow == UIPopoverArrowDirectionRight || _arrow == UIPopoverArrowDirectionDown;
    double radius = self.layer.cornerRadius, corner = MIN(1.25 * radius, MIN(size.width, size.height) / 2), white[] = {1, 1, 1, 1};
    if (!(corner > 0)) return NO;
    struct card_shade shade = { card_lenses[_menu][dark], size, corner, -M_LN2 / log(1 - (1 - M_SQRT1_2) * radius / corner), dark, _menu,
                                side ? CGPointMake(end ? size.width : 0, _arrowOffset) : CGPointMake(_arrowOffset, end ? size.height : 0),
                                _arrow == 0 ? CGPointZero : side ? CGPointMake(end ? 1 : -1, 0) : CGPointMake(0, end ? 1 : -1), r.origin,
                                [self convertPoint:r.origin toView:nil], NULL, NULL, 0, 0 };
    int columns = (int)ceil(size.width), rows = (int)ceil(size.height);
    if (!isim_gfx_offscreen_begin(r.size.width, r.size.height, 1, 1)) return NO;
    isim_gfx_push_group();
    isim_image_draw(behind, 0, 0, r.size.width, r.size.height, NULL, 1);
    shade.beyond = calloc((size_t)columns * rows, 3 * sizeof *shade.beyond);
    isim_gfx_pop_group_shaded(card_bend, &shade, 0, 1, 0, 0, r.size.width, r.size.height);
    int lens = isim_gfx_offscreen_snapshot();
    isim_gfx_offscreen_end();
    if (!lens) { free(shade.beyond); free(shade.behind); return NO; }
    double border = _arrow ? PointerReach : 1;
    int under = isim_gfx_screen_snapshot(-border, -border, size.width + 2 * border, size.height + 2 * border);      /* with the shadow */
    if (under) {
        /* Only the card and its border, or its pointer, need a backing surface. */
        isim_gfx_save();
        isim_gfx_clip_rounded(-border, -border, size.width + 2 * border, size.height + 2 * border, 0);
        isim_gfx_push_group();
        isim_image_draw(under, -border, -border, size.width + 2 * border, size.height + 2 * border, NULL, 1);
        isim_gfx_pop_group_shaded(card_line, &shade, border, 1, 0, 0, size.width, size.height);
        isim_gfx_restore();
        isim_image_free(under);
    }
    isim_gfx_save();
    isim_path_begin(); isim_path_rect(-PointerReach, -PointerReach, size.width + 2 * PointerReach, size.height + 2 * PointerReach, 0); isim_gfx_clip_path();   /* limits the groups */
    isim_gfx_push_group();
    isim_gfx_push_group();
    isim_image_draw(lens, r.origin.x, r.origin.y, r.size.width, r.size.height, NULL, 1);
    isim_gfx_pop_group_shaded(card_rim, &shade, _arrow ? PointerReach : 0, 1, 0, 0, size.width, size.height);
    isim_gfx_push_group();
    isim_gfx_fill_rounded(0, 0, size.width, size.height, radius, white);
    if ([self _arrowPath:YES]) isim_path_fill(white);
    isim_gfx_pop_group_masked(1);
    isim_gfx_restore();
    isim_image_free(lens);
    isim_gfx_glass_ground(0, 0, columns, rows, dark, shade.beyond, columns, rows);
    free(shade.beyond); free(shade.behind);
    return YES;
}
- (void)_isim_drawContent {
    BOOL dark = isim_ui_style() == UIUserInterfaceStyleDark, reduce = UIAccessibilityIsReduceTransparencyEnabled();
    CGFloat w = self.bounds.size.width, h = self.bounds.size.height, r = self.layer.cornerRadius;
    if (!(w > 0 && h > 0)) return;
    int curve = isim_gfx_corner_curve(2);
    /* The backdrop snapshot is axis aligned. Use the ordinary glass path for a rotated or sheared card. */
    BOOL turned = NO;
    for (UIView *p = self; p && !turned; p = p.superview) {
        CGAffineTransform t = p.transform;
        turned = t.b || t.c || t.a <= 0 || t.d <= 0;
    }
    BOOL glass = turned || reduce || UIAccessibilityIsDarkerSystemColorsEnabled();
    CGFloat margin = ceil(card_gather * MIN(w, h)) + 9;
    CGRect around = CGRectInset(self.bounds, -margin, -margin);
    if (self.window) around = CGRectIntersection(around, [self convertRect:self.window.bounds fromView:nil]);     /* nothing to bend beyond the screen */
    if (glass) around = self.bounds;
    int behind = turned || CGRectIsEmpty(around) ? 0 : isim_gfx_screen_snapshot(around.origin.x, around.origin.y, around.size.width, around.size.height);
    /* A wide, faint shadow. The card is drawn over it from what was there before, so that it never darkens the content. */
    double shade[] = {0, 0, 0, dark ? .18 : .12}, solid[] = {0, 0, 0, 1};
    if (!self.clipsToBounds) {
        isim_gfx_push_group();
        isim_gfx_fill_rounded(0, 0, w, h, r, solid);
        isim_gfx_pop_group_shadow(shade, _menu ? 32 : 36.6, 0, 8);
        if (_arrow) {                                                       /* the pointer has its own */
            shade[3] *= 1.2;
            isim_gfx_push_group();
            if ([self _arrowPath:YES]) isim_path_fill(solid);
            isim_gfx_pop_group_shadow(shade, 23, 0, 0);
        }
    }
    if (glass) {
        if (behind && !self.clipsToBounds) {
            isim_gfx_save();
            isim_gfx_clip_rounded(0, 0, w, h, r);
            isim_image_draw(behind, 0, 0, w, h, NULL, 1);
            isim_gfx_restore();
        }
        isim_ui_draw_glass(self.bounds, r, nil, 4);
        double tone = reduce ? (dark ? .16 : .96) : (dark ? .13 : 1), fill[] = {tone, tone, tone, reduce ? .92 : (dark ? .52 : .62)};
        if ([self _arrowPath:YES]) isim_path_fill(fill);
    }
    BOOL lens = !glass && behind && [self _drawLens:dark over:behind in:around];
    if (!glass) {
        if (!lens) {
            /* A PDF or exhausted offscreen stack may have no readable backdrop. */
            double tone = dark ? .16 : .96, fill[] = {tone, tone, tone, 1};
            isim_gfx_fill_rounded(0, 0, w, h, r, fill);
            if ([self _arrowPath:YES]) isim_path_fill(fill);
        }
    }
    if (behind) isim_image_free(behind);
    double ink[] = {dark, dark, dark, .20};
    if (!lens && [self _arrowPath:NO]) isim_path_stroke(.5, ink);
    isim_gfx_corner_curve(curve);
}
@end
@implementation __IsimAlertButton
- (void)setHighlighted:(BOOL)h { [super setHighlighted:h]; if (self.capsule) { isim_ui_set_needs_display(); return; } self.backgroundColor = h ? [UIColor colorWithWhite:0.5 alpha:0.18] : nil; }
- (void)_isim_drawContent {
    if (!self.capsule) return;
    CGSize s = self.bounds.size; double c[4];
    isim_ui_rgba(self.capsuleFill ?: UIColor.tertiarySystemFillColor, c);
    if (self.highlighted) c[3] *= 0.7;
    if (self.adds) { isim_gfx_set_blend(c[0] > .5 ? 1 : 6); c[0] = c[1] = c[2] = c[3]; c[3] = 1; }
    isim_gfx_fill_rounded(0, 0, s.width, s.height, MIN(24, s.height / 2), c);
    if (self.adds) isim_gfx_set_blend(0);
}
- (void)setEnabled:(BOOL)e { [super setEnabled:e]; self.label.textColor = e ? self.onColor : UIColor.tertiaryLabelColor; }
@end

/* An alert's message lightens the card by the same amount in every colour, or darkens it (Core Animation's "plus lighter"
   and "plus darker"), measured on a phone. */
@interface __IsimAlertMessage : UILabel
@end
@implementation __IsimAlertMessage
- (void)_isim_drawContent {
    isim_gfx_set_blend(isim_ui_style() == UIUserInterfaceStyleDark ? 1 : 6);      /* for the group */
    isim_gfx_push_group();
    isim_gfx_set_blend(0);
    [super _isim_drawContent];
    isim_gfx_pop_group(1);
    isim_gfx_set_blend(0);
}
@end

@implementation UIAlertAction
+ (instancetype)actionWithTitle:(NSString *)title style:(UIAlertActionStyle)style handler:(void (^)(UIAlertAction *))handler {
    UIAlertAction *a = [self new]; a.title = title; a.style = style; a.handler = handler; a.enabled = YES; return a;
}
- (void)setEnabled:(BOOL)e { _enabled = e; self._isim_button.enabled = e; }
- (id)copyWithZone:(NSZone *)z { return self; }
@end

@implementation UIAlertController { NSMutableArray<UIAlertAction *> *_actions; UIView *_dim; NSMutableArray<UIView *> *_cards; NSMutableArray<UITextField *> *_fields;
    BOOL _isimActed;
    UIPopoverPresentationController *_phoneSource;
    BOOL _floating;
    UIColor *_backdrop;
    UIScrollView *_menuScroll;
    CGSize _menuSize;
    CGFloat _menuWidthLimit;
    BOOL _menuWraps, _menuBold;
}
/* Keep an explicit phone source rectangle without opting into the iPad presentation path. */
- (UIPopoverPresentationController *)popoverPresentationController {
    if (self.modalPresentationStyle == UIModalPresentationPopover || !isim_ui_glass() ||
        _preferredStyle != UIAlertControllerStyleActionSheet) return [super popoverPresentationController];
    if (!_phoneSource) {
        _phoneSource = [[UIPopoverPresentationController alloc] initWithPresentedViewController:self presentingViewController:nil];
        [_phoneSource _isim_anchorOnly];
    }
    return _phoneSource;
}
- (void)addTextFieldWithConfigurationHandler:(void (^)(UITextField *))h {
    if (_preferredStyle != UIAlertControllerStyleAlert) return;            /* UIKit raises: text fields are for alerts */
    if (!_fields) _fields = [NSMutableArray array];
    UITextField *f = [UITextField new];
    f.font = [UIFont systemFontOfSize:13];
    f.borderStyle = UITextBorderStyleNone;
    f.accessibilityIdentifier = [NSString stringWithFormat:@"alert-field-%lu", (unsigned long)_fields.count];
    [_fields addObject:f];
    if (h) h(f);
}
- (NSArray *)textFields { return [_fields copy]; }
- (BOOL)_isim_wantsMenu {
    if (!_phoneSource || _actions.count < 2 || _actions.count > 6 || self.modalPresentationStyle == UIModalPresentationPopover) return NO;
    id item = _phoneSource.sourceItem;
    if ([item isKindOfClass:[UIView class]] && ![(UIView *)item window]) item = nil;
    return _phoneSource.sourceView.window || _phoneSource.barButtonItem || item;
}
/* The card is 240 points wide and grows with its longest action, up to 11 points inside of the layout margins (351 of 393
   points on a phone). A longer title shrinks on one line, down to 58 % of its size (the phone's own minimumScaleFactor). */
static const CGFloat kMinMenuWidth = 240, kMenuInset = 11, kMenuTitleInset = 12, kMenuMinScale = 0.58;
- (CGRect)_isim_menuBounds {
    CGRect safe = UIEdgeInsetsInsetRect(self.view.bounds, self.view.safeAreaInsets);
    CGRect area = UIEdgeInsetsInsetRect(safe, _phoneSource.popoverLayoutMargins);
    /* Preserve a tappable action and its horizontal padding even when
       the supplied margins consume the safe area. */
    if (area.size.width < 96 || area.size.height < 44) return safe;
    return area;
}
/* A long action must not disqualify the only permitted arrow when
   a normal-width card still fits beside its source. Measure the labels
   at that width before deciding if vertical scrolling is necessary. */
- (CGFloat)_isim_menuLimit:(CGRect)area anchor:(CGRect)anchor {
    CGFloat limit = MAX(MIN(kMinMenuWidth, area.size.width), area.size.width - 2 * kMenuInset);
    if (CGRectIsNull(anchor)) return limit;
    UIPopoverArrowDirection directions = _phoneSource.permittedArrowDirections;
    CGFloat left = (directions & UIPopoverArrowDirectionRight) ? CGRectGetMinX(anchor) - CGRectGetMinX(area) : 0;
    CGFloat right = (directions & UIPopoverArrowDirectionLeft) ? CGRectGetMaxX(area) - CGRectGetMaxX(anchor) : 0;
    CGFloat side = MAX(left, right);
    return side >= kMinMenuWidth ? MIN(limit, side) : limit;
}
- (BOOL)_isim_menuIsStale:(CGRect)area anchor:(CGRect)anchor {
    return [self _isim_menuLimit:area anchor:anchor] != _menuWidthLimit || _menuBold != UIAccessibilityIsBoldTextEnabled() ||
           _menuWraps != UIContentSizeCategoryIsAccessibilityCategory(isim_ui_content_size_category());
}
/* The height of an action's capsule. Its title shrinks to fit on one line. It wraps at full size instead where that
   would make it too small, where it has lines of its own, and for people who use an accessibility text size. */
- (CGFloat)_isim_fitMenuTitle:(UILabel *)label width:(CGFloat)width {
    UIFont *smallest = [label.font fontWithSize:kMenuMinScale * label.font.pointSize];
    BOOL lines = [label.text rangeOfCharacterFromSet:NSCharacterSet.newlineCharacterSet].location != NSNotFound;
    if (!lines && isim_ui_measure(label.text, _menuWraps ? label.font : smallest, 0, 1).width <= width) {
        label.adjustsFontSizeToFitWidth = YES;
        label.minimumScaleFactor = kMenuMinScale;
        return 48;
    }
    label.numberOfLines = 0;
    return MAX(48, ceil([label sizeThatFits:CGSizeMake(width, CGFLOAT_MAX)].height) + 16);
}
- (void)_isim_rebuildCards {
    for (UIView *v in _cards) [v removeFromSuperview];
    [_dim removeFromSuperview];
    _dim = nil;
    _menuScroll = nil;
    self.view.backgroundColor = _backdrop;
    [self _isim_buildCards];
}
- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    _isimActed = NO;
    /* Resolve the presentation when it appears, including a late source.
       Keep that mode during reflow. A cell disappearing while its menu is
       open should leave a centred, dismissible menu, not a bottom sheet. */
    BOOL menu = [self _isim_wantsMenu];
    if (_floating != menu) { _floating = menu; [self _isim_rebuildCards]; }
    if (_floating) [self.view setNeedsLayout];
}
/* the first field is focused; the card stays above the keyboard */
- (void)viewDidAppear:(BOOL)a {
    [super viewDidAppear:a];
    if (_floating) [self.view layoutIfNeeded];  /* resolve a moved source with the final safe area */
    if (_fields.count) {
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(_isim_keyboard:) name:UIKeyboardDidChangeFrameNotification object:nil];
        [_fields.firstObject becomeFirstResponder];
    }
}
- (void)viewWillDisappear:(BOOL)a { [super viewWillDisappear:a]; [NSNotificationCenter.defaultCenter removeObserver:self]; for (UITextField *f in _fields) [f resignFirstResponder]; }
- (void)_isim_keyboard:(NSNotification *)n { [self.view setNeedsLayout]; }
@dynamic title;
+ (instancetype)alertControllerWithTitle:(NSString *)title message:(NSString *)message preferredStyle:(UIAlertControllerStyle)style {
    UIAlertController *a = [self new];
    a.title = title; a.message = message; a->_preferredStyle = style; a->_actions = [NSMutableArray array];
    /* like iOS: an action sheet on iPad is a popover (the app gives it a sourceView / barButtonItem) */
    if (style == UIAlertControllerStyleActionSheet && UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad) a.modalPresentationStyle = UIModalPresentationPopover;
    return a;
}
- (void)addAction:(UIAlertAction *)a { [_actions addObject:a]; }
- (NSArray *)actions { return [_actions copy]; }
- (void)loadView {
    UIView *v = [[UIView alloc] initWithFrame:UIScreen.mainScreen.bounds];
    v.backgroundColor = [UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *t) {
        return [UIColor colorWithWhite:0 alpha:isim_ui_glass() && t.userInterfaceStyle == UIUserInterfaceStyleDark ? 0.48 : 0.2];
    }];
    _backdrop = v.backgroundColor;
    v.accessibilityIdentifier = @"isim-alert";
    self.view = v;
}
static UIColor *card_color(void) {
    return [UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *t) {
        return t.userInterfaceStyle == UIUserInterfaceStyleDark ? [UIColor colorWithWhite:0.17 alpha:0.98] : [UIColor colorWithWhite:0.96 alpha:0.98]; }];
}
- (__IsimAlertButton *)_button:(UIAlertAction *)a bold:(BOOL)bold sheet:(BOOL)sheet {
    __IsimAlertButton *b = [__IsimAlertButton new];
    b.action = a;
    b.label = [UILabel new];
    b.label.text = a.title;
    b.label.textAlignment = NSTextAlignmentCenter;
    b.label.font = [UIFont systemFontOfSize:sheet ? 20 : 17 weight:bold ? UIFontWeightSemibold : UIFontWeightRegular];
    b.onColor = a.style == UIAlertActionStyleDestructive ? UIColor.systemRedColor : self.view.tintColor;
    b.label.textColor = a.enabled ? b.onColor : UIColor.tertiaryLabelColor;
    b.label.userInteractionEnabled = NO;
    [b addSubview:b.label];
    b.enabled = a.enabled;
    a._isim_button = b;
    b.accessibilityIdentifier = [@"alert-" stringByAppendingString:a.title ?: @""];
    [b addTarget:self action:@selector(_tap:) forControlEvents:UIControlEventTouchUpInside];
    return b;
}
- (UIView *)_hairline { UIView *h = [UIView new]; h.backgroundColor = UIColor.separatorColor; return h; }
/* iOS 26+ alert: glass card, corner 34, leading text, capsule buttons (two side by side, more stacked) */
- (void)_isim_buildGlassAlert {
    __IsimGlassCard *card = [__IsimGlassCard new];
    card.layer.cornerRadius = 34; card.layer.cornerCurve = kCACornerCurveContinuous; [card.layer _isim_setPanelCurve:YES];
    [self.view addSubview:card]; [_cards addObject:card];
    BOOL menu = _floating;
    card.menu = menu;
    CGFloat W = MIN(320, self.view.bounds.size.width - 20), pad = 30, y = 22, px = isim_ui_device()->scale;
    if (menu) {
        CGRect anchor = [_phoneSource _isim_anchorInView:self.view fallback:nil];
        _menuWidthLimit = [self _isim_menuLimit:[self _isim_menuBounds] anchor:anchor];
        CGFloat minWidth = kMinMenuWidth;
        UIFont *font = [UIFont systemFontOfSize:17 weight:UIFontWeightMedium];
        for (UIAlertAction *a in _actions) if (a.style != UIAlertActionStyleCancel)
            minWidth = MAX(minWidth, [a.title sizeWithAttributes:@{NSFontAttributeName: font}].width + 2 * (16 + kMenuTitleInset));
        W = MIN(_menuWidthLimit, ceil(minWidth));
        _menuWraps = UIContentSizeCategoryIsAccessibilityCategory(isim_ui_content_size_category());
        _menuBold = UIAccessibilityIsBoldTextEnabled();
    }
    if (self.title.length) {
        UILabel *t = [UILabel new]; t.text = self.title; t.numberOfLines = 0; t.textAlignment = NSTextAlignmentLeft;
        t.font = [UIFont systemFontOfSize:17 weight:UIFontWeightSemibold]; t.textColor = UIColor.labelColor;
        if (menu && !self.message.length) { t.font = [UIFont systemFontOfSize:17]; t.textAlignment = NSTextAlignmentCenter; }
        CGSize s = [t sizeThatFits:CGSizeMake(W - 2 * pad, 1000)];
        t.frame = CGRectMake(pad, y, W - 2 * pad, s.height); [card addSubview:t]; y += s.height + (self.message.length ? 7 + 2 / 3. : menu ? 2 : 6);
    }
    if (self.message.length) {
        BOOL plain = menu || UIAccessibilityIsDarkerSystemColorsEnabled();
        UILabel *m = plain ? [UILabel new] : [__IsimAlertMessage new]; m.text = self.message; m.numberOfLines = 0; m.textAlignment = NSTextAlignmentLeft;
        m.font = [UIFont systemFontOfSize:15];
        m.textColor = plain ? UIColor.secondaryLabelColor : [UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *t) {
            return [UIColor colorWithWhite:t.userInterfaceStyle == UIUserInterfaceStyleDark ? .302 : .402 alpha:1];
        }];
        if (!menu) {
            NSMutableParagraphStyle *paragraph = [NSMutableParagraphStyle new];
            paragraph.lineSpacing = 2;             /* subheadline: 20 points from line to line */
            m.attributedText = [[NSAttributedString alloc] initWithString:self.message
                attributes:@{NSParagraphStyleAttributeName: paragraph, NSForegroundColorAttributeName: m.textColor, NSFontAttributeName: m.font}];
        }
        CGSize s = [m sizeThatFits:CGSizeMake(W - 2 * pad, 1000)];
        m.frame = CGRectMake(pad, y, W - 2 * pad, menu ? ceil(s.height) : s.height);
        [card addSubview:m]; y += menu ? ceil(s.height) + 4 + 1 / 3. : ceil(s.height * px) / px + 2 + 1 / 3.;
    }
    if (menu) y = self.title.length || self.message.length ? y + 10 : 10;     /* the actions keep their own 16 pt */
    else y += 18;
    if (_fields.count) {
        CGFloat fh = 36;
        for (UITextField *f in _fields) {
            UIView *box = [UIView new]; box.backgroundColor = UIColor.tertiarySystemFillColor; box.layer.cornerRadius = fh / 2; box.clipsToBounds = YES;
            box.frame = CGRectMake(pad - 6, y, W - 2 * pad + 12, fh);
            f.frame = CGRectMake(14, 0, box.frame.size.width - 28, fh);
            [box addSubview:f]; [card addSubview:box]; y += fh + 8;
        }
        y += 6;
    }
    NSMutableArray *order = [NSMutableArray array]; UIAlertAction *cancel = nil;
    for (UIAlertAction *a in _actions) { if (a.style == UIAlertActionStyleCancel && !cancel) cancel = a; else [order addObject:a]; }
    if (menu) {
        UIControl *outside = [[UIControl alloc] initWithFrame:self.view.bounds];
        outside.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        [outside addTarget:self action:@selector(_dismissMenu) forControlEvents:UIControlEventTouchUpInside];
        _dim = outside;
        [self.view insertSubview:outside belowSubview:card];
        self.view.backgroundColor = UIColor.clearColor;
        y += 6;
    } else if (cancel) { if (order.count == 1) [order insertObject:cancel atIndex:0]; else [order addObject:cancel]; }
    CGFloat bh = 48, gap = 8, inner = W - 32;
    BOOL row = !menu && order.count == 2 && isim_alert_titles_fit(order, (inner - gap) / 2 - 20);
    for (NSUInteger i = 0; i < order.count; i++) {
        UIAlertAction *a = order[i];
        BOOL prominent = a == _preferredAction && a.style != UIAlertActionStyleDestructive;
        __IsimAlertButton *b = [self _button:a bold:a == _preferredAction sheet:NO];
        b.capsule = YES; b.backgroundColor = nil;
        b.capsuleFill = prominent ? self.view.tintColor : menu ? UIColor.tertiarySystemFillColor : [UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *t) {
            BOOL dark = t.userInterfaceStyle == UIUserInterfaceStyleDark;
            return [UIColor colorWithWhite:dark alpha:dark ? .11 : .12];
        }];
        b.adds = !prominent && !menu;
        b.onColor = a.style == UIAlertActionStyleDestructive ? UIColor.systemRedColor : prominent ? UIColor.whiteColor : UIColor.labelColor;
        b.label.textColor = a.enabled ? b.onColor : UIColor.tertiaryLabelColor;
        b.label.font = [UIFont systemFontOfSize:17 weight:prominent ? UIFontWeightSemibold : UIFontWeightMedium];
        if (row) {
            CGFloat scale = MAX(1, UIScreen.mainScreen.scale), left = 16 + i * (inner + gap) / 2;
            b.frame = CGRectMake(floor(left * scale + .5) / scale, y, (inner - gap) / 2, bh);
        }
        else {
            CGFloat h = menu ? [self _isim_fitMenuTitle:b.label width:inner - 2 * kMenuTitleInset] : bh;
            b.frame = CGRectMake(16, y, inner, h);
            y += h + gap;
        }
        /* the title has its own size, in the middle and on whole pixels, halves right and down (phone view tree) */
        double scale = MAX(1, UIScreen.mainScreen.scale), dx = b.frame.origin.x, dy = b.frame.origin.y;
        CGRect room = CGRectInset(b.bounds, menu ? kMenuTitleInset : 10, 0);
        CGSize own = [b.label sizeThatFits:room.size];
        own.width = MIN(own.width, room.size.width); own.height = MIN(own.height, room.size.height);
        b.label.frame = CGRectMake(floor((dx + CGRectGetMidX(room) - own.width / 2) * scale + .51) / scale - dx,
                                   floor((dy + CGRectGetMidY(room) - own.height / 2) * scale + .51) / scale - dy, own.width, own.height);
        [card addSubview:b];
    }
    if (row) y += bh + gap;
    y += 16 - gap;
    card.frame = CGRectMake(0, 0, W, y);
    if (menu) _menuSize = card.frame.size;
}
- (void)_dismissMenu {
    if (_isimActed) return;
    _isimActed = YES;
    for (UIAlertAction *a in _actions) if (a.enabled && a.style == UIAlertActionStyleCancel) {
        [self dismissViewControllerAnimated:YES completion:^{ if (a.handler) a.handler(a); }];
        return;
    }
    [self dismissViewControllerAnimated:YES completion:nil];
}
- (void)viewDidLoad {
    [super viewDidLoad];
    _floating = [self _isim_wantsMenu];
    [self _isim_buildCards];
}
- (void)_isim_buildCards {
    _cards = [NSMutableArray array];
    BOOL sheet = _preferredStyle == UIAlertControllerStyleActionSheet;
    if (!sheet && isim_ui_glass()) { [self _isim_buildGlassAlert]; return; }
    if (sheet && self.modalPresentationStyle == UIModalPresentationPopover) { [self _isim_buildPopoverSheet]; return; }
    if (sheet && _floating) {
        [self _isim_buildGlassAlert];
        return;
    }
    UIView *card = sheet && isim_ui_glass() ? [__IsimGlassCard new] : [UIView new];
    if (![card isKindOfClass:[__IsimGlassCard class]]) card.backgroundColor = card_color();
    [card.layer _isim_setPanelCurve:isim_ui_glass()];
    card.layer.cornerRadius = isim_ui_glass() ? 28 : sheet ? 13 : 14; card.layer.cornerCurve = kCACornerCurveContinuous; card.clipsToBounds = YES;
    [self.view addSubview:card]; [_cards addObject:card];
    CGFloat W = sheet ? MIN(UIScreen.mainScreen.bounds.size.width - 16, 400) : 270, y = 0;
    if (self.title.length || self.message.length) {
        y = sheet ? 14 : 19;
        if (self.title.length) {
            UILabel *t = [UILabel new]; t.text = self.title; t.numberOfLines = 0; t.textAlignment = NSTextAlignmentCenter;
            t.font = sheet ? [UIFont systemFontOfSize:13 weight:UIFontWeightSemibold] : [UIFont systemFontOfSize:17 weight:UIFontWeightSemibold];
            t.textColor = sheet ? UIColor.secondaryLabelColor : UIColor.labelColor;
            CGSize s = [t sizeThatFits:CGSizeMake(W - 32, 1000)];
            t.frame = CGRectMake(16, y, W - 32, ceil(s.height)); [card addSubview:t]; y += ceil(s.height) + 2;
        }
        if (self.message.length) {
            UILabel *m = [UILabel new]; m.text = self.message; m.numberOfLines = 0; m.textAlignment = NSTextAlignmentCenter;
            m.font = [UIFont systemFontOfSize:13]; m.textColor = sheet ? UIColor.secondaryLabelColor : UIColor.labelColor;
            CGSize s = [m sizeThatFits:CGSizeMake(W - 32, 1000)];
            m.frame = CGRectMake(16, y + 2, W - 32, ceil(s.height)); [card addSubview:m]; y += ceil(s.height) + 2;
        }
        y += sheet ? 14 : 18;
    }
    if (_fields.count) {                                   /* text fields: one bordered group, hairlines between */
        if (y == 0) y = 16;
        CGFloat fh = 30;
        UIView *group = [UIView new];
        group.backgroundColor = UIColor.systemBackgroundColor;
        group.layer.cornerRadius = 7; group.layer.borderWidth = 0.5; group.layer.borderColor = UIColor.separatorColor.CGColor; group.clipsToBounds = YES;
        group.frame = CGRectMake(16, y, W - 32, fh * _fields.count);
        for (NSUInteger i = 0; i < _fields.count; i++) {
            UITextField *f = _fields[i];
            f.frame = CGRectMake(6, i * fh, W - 32 - 12, fh);
            [group addSubview:f];
            if (i) { UIView *h = [self _hairline]; h.frame = CGRectMake(0, i * fh, W - 32, 0.5); [group addSubview:h]; }
        }
        [card addSubview:group];
        y += group.frame.size.height + 16;
    }
    NSMutableArray *main = [NSMutableArray array]; UIAlertAction *cancel = nil;
    for (UIAlertAction *a in _actions) { if (a.style == UIAlertActionStyleCancel && !cancel) cancel = a; else [main addObject:a]; }
    CGFloat rowH = sheet ? 57 : 44;
    if (!sheet) {
        /* alerts: two actions side by side (cancel on the left), otherwise stacked (cancel last) */
        NSMutableArray *order = [main mutableCopy];
        if (cancel) { if (order.count == 1) [order insertObject:cancel atIndex:0]; else [order addObject:cancel]; }
        if (order.count == 2 && isim_alert_titles_fit(order, W / 2 - 12)) {
            UIView *h = [self _hairline]; h.frame = CGRectMake(0, y, W, 0.5); [card addSubview:h];
            for (NSUInteger i = 0; i < 2; i++) {
                UIAlertAction *a = order[i];
                __IsimAlertButton *b = [self _button:a bold:a == cancel || a == _preferredAction sheet:NO];
                b.frame = CGRectMake(i * W / 2, y + 0.5, W / 2, rowH); b.label.frame = CGRectInset(b.bounds, 6, 0);
                [card addSubview:b];
            }
            UIView *v = [self _hairline]; v.frame = CGRectMake(W / 2, y, 0.5, rowH + 0.5); [card addSubview:v];
            y += rowH + 0.5;
        } else for (UIAlertAction *a in order) {
            UIView *h = [self _hairline]; h.frame = CGRectMake(0, y, W, 0.5); [card addSubview:h];
            __IsimAlertButton *b = [self _button:a bold:a == cancel || a == _preferredAction sheet:NO];
            b.frame = CGRectMake(0, y + 0.5, W, rowH); b.label.frame = CGRectInset(b.bounds, 12, 0);
            [card addSubview:b]; y += rowH + 0.5;
        }
        card.frame = CGRectMake(0, 0, W, y);
    } else {
        for (UIAlertAction *a in main) {
            if (y > 0) { UIView *h = [self _hairline]; h.frame = CGRectMake(0, y, W, 0.5); [card addSubview:h]; }
            __IsimAlertButton *b = [self _button:a bold:a == _preferredAction sheet:YES];
            b.frame = CGRectMake(0, y + 0.5, W, rowH); b.label.frame = CGRectInset(b.bounds, 12, 0);
            [card addSubview:b]; y += rowH + 0.5;
        }
        card.frame = CGRectMake(0, 0, W, y);
        if (cancel) {
            UIView *c = [UIView new];
            c.backgroundColor = [UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *t) { return t.userInterfaceStyle == UIUserInterfaceStyleDark ? [UIColor colorWithWhite:0.17 alpha:1] : UIColor.whiteColor; }];
            [c.layer _isim_setPanelCurve:isim_ui_glass()];
            c.layer.cornerRadius = isim_ui_glass() ? 28 : 13; c.layer.cornerCurve = kCACornerCurveContinuous; c.clipsToBounds = YES;
            __IsimAlertButton *b = [self _button:cancel bold:YES sheet:YES];
            b.frame = CGRectMake(0, 0, W, rowH); b.label.frame = b.bounds;
            [c addSubview:b];
            c.frame = CGRectMake(0, 0, W, rowH);
            [self.view addSubview:c]; [_cards addObject:c];
        }
    }
}
/* an iPad action sheet in its popover: title, message and the actions in one list; no Cancel button (tapping
   outside the popover cancels, like iOS) */
- (void)_isim_buildPopoverSheet {
    self.view.backgroundColor = card_color();          /* the popover (and its arrow) take this fill */
    UIView *card = [UIView new];
    [self.view addSubview:card]; [_cards addObject:card];
    CGFloat W = 304, y = 0;
    if (self.title.length || self.message.length) {
        y = 14;
        for (NSString *text in @[self.title ?: @"", self.message ?: @""]) {
            if (!text.length) continue;
            UILabel *l = [UILabel new]; l.text = text; l.numberOfLines = 0; l.textAlignment = NSTextAlignmentCenter;
            l.font = text == self.title ? [UIFont systemFontOfSize:13 weight:UIFontWeightSemibold] : [UIFont systemFontOfSize:13];
            l.textColor = UIColor.secondaryLabelColor;
            CGSize s = [l sizeThatFits:CGSizeMake(W - 32, 1000)];
            l.frame = CGRectMake(16, y, W - 32, ceil(s.height)); [card addSubview:l]; y += ceil(s.height) + 2;
        }
        y += 12;
    }
    for (UIAlertAction *a in _actions) {
        if (a.style == UIAlertActionStyleCancel) continue;
        if (y > 0) { UIView *h = [self _hairline]; h.frame = CGRectMake(0, y, W, 0.5); [card addSubview:h]; }
        __IsimAlertButton *b = [self _button:a bold:a == _preferredAction sheet:YES];
        b.backgroundColor = nil;
        b.frame = CGRectMake(0, y + 0.5, W, 57); b.label.frame = CGRectInset(b.bounds, 12, 0);
        [card addSubview:b]; y += 57.5;
    }
    card.frame = CGRectMake(0, 0, W, y);
    self.preferredContentSize = CGSizeMake(W, y);
}
- (void)viewDidDisappear:(BOOL)a {
    [super viewDidDisappear:a];
    [_phoneSource setArrowDirection:UIPopoverArrowDirectionUnknown];
    if (_isimActed || self.modalPresentationStyle != UIModalPresentationPopover) return;
    _isimActed = YES;                                  /* dismissed from outside the popover: the cancel action runs */
    for (UIAlertAction *x in _actions) if (x.style == UIAlertActionStyleCancel) { if (x.handler) x.handler(x); break; }
}
- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    CGRect b = self.view.bounds; UIEdgeInsets safe = self.view.safeAreaInsets;
    if (_preferredStyle == UIAlertControllerStyleActionSheet && self.modalPresentationStyle == UIModalPresentationPopover) {
        UIView *card = _cards.firstObject; card.frame = CGRectMake(0, 0, b.size.width, card.frame.size.height);
        return;
    }
    if (_floating) {
        CGRect avail = [self _isim_menuBounds];
        CGRect anchor = [_phoneSource _isim_anchorInView:self.view fallback:nil];
        /* Fit the labels again if the source moved, or the usable width or a text setting changed. */
        if ([self _isim_menuIsStale:avail anchor:anchor]) [self _isim_rebuildCards];
        __IsimGlassCard *card = (__IsimGlassCard *)_cards.firstObject;
        CGSize size = _menuSize;
        size.height = MIN(size.height, MAX(1, avail.size.height));
        if (!_menuScroll && !CGSizeEqualToSize(size, _menuSize)) {
            _menuScroll = [UIScrollView new];
            _menuScroll.layer.cornerRadius = card.layer.cornerRadius;
            _menuScroll.clipsToBounds = YES;
            for (UIView *v in [card.subviews copy]) [_menuScroll addSubview:v];
            _menuScroll.contentSize = _menuSize;
            [card addSubview:_menuScroll];
        }
        _menuScroll.frame = (CGRect){CGPointZero, size};
        UIPopoverArrowDirection allowed = _phoneSource.permittedArrowDirections;
        if (CGRectIsNull(anchor) || CGRectGetMaxX(anchor) < CGRectGetMinX(b) || CGRectGetMinX(anchor) > CGRectGetMaxX(b) ||
            CGRectGetMaxY(anchor) < CGRectGetMinY(b) || CGRectGetMinY(anchor) > CGRectGetMaxY(b)) {
            anchor = avail;
            allowed = 0;
        }
        CGFloat mx = CGRectGetMidX(anchor), my = CGRectGetMidY(anchor);
        CGFloat x = floor(mx - size.width / 2), y = my - size.height / 2;
        /* The pointer touches the source: the card keeps 13 points away. Where that would bring it closer than 11
           points to the usable edge it slides back, at most until it overlaps the source by one point. */
        CGFloat left = CGRectGetMinX(anchor) + 1, right = CGRectGetMaxX(anchor) - 1;
        CGFloat above = CGRectGetMinY(anchor) + 1, below = CGRectGetMaxY(anchor) - 1;
        card.arrow = 0;
        if (allowed) {
            if ((allowed & UIPopoverArrowDirectionLeft) && right + size.width <= CGRectGetMaxX(avail)) {
                card.arrow = UIPopoverArrowDirectionLeft; x = MAX(right, MIN(right + 14, CGRectGetMaxX(avail) - 11 - size.width));
            } else if ((allowed & UIPopoverArrowDirectionRight) && left - size.width >= CGRectGetMinX(avail)) {
                card.arrow = UIPopoverArrowDirectionRight; x = MIN(left - size.width, MAX(left - 14 - size.width, CGRectGetMinX(avail) + 11));
            } else if ((allowed & UIPopoverArrowDirectionUp) && below + size.height <= CGRectGetMaxY(avail)) {
                card.arrow = UIPopoverArrowDirectionUp; y = MAX(below, MIN(below + 14, CGRectGetMaxY(avail) - 11 - size.height));
            } else if ((allowed & UIPopoverArrowDirectionDown) && above - size.height >= CGRectGetMinY(avail)) {
                card.arrow = UIPopoverArrowDirectionDown; y = MIN(above - size.height, MAX(above - 14 - size.height, CGRectGetMinY(avail) + 11));
            }
        }
        x = MAX(CGRectGetMinX(avail), MIN(CGRectGetMaxX(avail) - size.width, x));
        y = MAX(CGRectGetMinY(avail), MIN(CGRectGetMaxY(avail) - size.height, y));
        BOOL side = card.arrow == UIPopoverArrowDirectionLeft || card.arrow == UIPopoverArrowDirectionRight;
        CGFloat span = side ? size.height : size.width;
        CGFloat inset = MIN(card.layer.cornerRadius + 15, span / 2);
        CGFloat px = isim_ui_device()->scale;
        x = round(x * px) / px; y = ceil(y * px - .01) / px;
        card.arrowOffset = MAX(inset, MIN(span - inset, floor((side ? my : mx) * px + .51) / px - (side ? y : x)));      /* on a whole pixel (measured) */
        [_phoneSource setArrowDirection:card.arrow ?: UIPopoverArrowDirectionUnknown];
        card.frame = CGRectMake(x, y, size.width, size.height);
        return;
    }
    if (_preferredStyle == UIAlertControllerStyleAlert) {
        UIView *card = _cards.firstObject; CGSize s = card.frame.size;
        CGRect kb = isim_ui_keyboard_frame();
        CGFloat avail = b.size.height + (isim_ui_glass() ? safe.top - safe.bottom : 0);
        if (!CGRectIsEmpty(kb) && self.view.window) avail = fmin(avail, [self.view convertRect:kb fromView:nil].origin.y);   /* above the keyboard */
        CGFloat px = isim_ui_device()->scale;
        card.frame = CGRectMake(round((b.size.width - s.width) / 2 * px) / px, round(fmax(safe.top, (avail - s.height) / 2) * px) / px, s.width, s.height);
    } else {
        CGFloat y = b.size.height - MAX(safe.bottom, 8);
        for (UIView *c in _cards.reverseObjectEnumerator) {
            CGSize s = c.frame.size; y -= s.height;
            c.frame = CGRectMake((b.size.width - s.width) / 2, y, s.width, s.height);
            y -= 8;
        }
    }
}
- (void)_tap:(__IsimAlertButton *)b {
    if (_isimActed || !b.action.enabled) return;
    UIAlertAction *a = b.action;
    _isimActed = YES;
    UIViewController *presenter = self.presentingViewController;
    [presenter ?: self dismissViewControllerAnimated:YES completion:^{ if (a.handler) a.handler(a); }];
}
@end

static char kSeverity;
@implementation UIAlertController (UIAlertControllerSeverity)
- (UIAlertControllerSeverity)severity { return [objc_getAssociatedObject(self, &kSeverity) integerValue]; }
- (void)setSeverity:(UIAlertControllerSeverity)s { objc_setAssociatedObject(self, &kSeverity, @(s), OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
@end
/* system alerts (permission prompts: notifications, camera, photos, location, paste, ...): on iOS SpringBoard shows
 * them, not the app; isim presents them in the app (adapted) and marks them so XCUITest finds them under
 * XCUIApplication(bundleIdentifier: "com.apple.springboard") instead of the app (UIAXSnapshot.m) */
@implementation UIAlertController (IsimSystemAlert)
static char system_alert_key;
- (void)_isim_markSystemAlert { objc_setAssociatedObject(self, &system_alert_key, @YES, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
- (BOOL)_isim_isSystemAlert { return [objc_getAssociatedObject(self, &system_alert_key) boolValue]; }
@end
