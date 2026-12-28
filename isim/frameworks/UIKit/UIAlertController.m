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
@property (nonatomic, strong) UIColor *capsuleFill;      /* nil inherits the current accent */
@property (nonatomic) BOOL adds;                            /* its fill, white or black, is added or taken away, not mixed */
@end
@interface __IsimMenuLabel : UILabel
@property (nonatomic, strong) NSData *highlights;
@property (nonatomic) CGRect sampleRect;
@end

/* the iOS 26 alert card: glass under a mostly opaque body (alerts stay readable over any content) */
@interface __IsimGlassCard : UIView
@property (nonatomic) BOOL menu;
@property (nonatomic) UIPopoverArrowDirection arrow;
@property (nonatomic) CGFloat arrowOffset;
@property (nonatomic, weak) __IsimMenuLabel *heading;
@end
/* two actions sit side by side only when both titles fit there; otherwise they stack (like iOS) */
static BOOL isim_alert_titles_fit(NSArray<UIAlertAction *> *actions, CGFloat width) {
    UIFont *f = [UIFont systemFontOfSize:17 weight:UIFontWeightSemibold];
    for (UIAlertAction *a in actions) if ([a.title ?: @"" sizeWithAttributes:@{ NSFontAttributeName: f }].width > width) return NO;
    return YES;
}
/* Alerts and anchored menus blur the backdrop in cells of 2 2/3 points. As on other glass, the inner lens bends
   inwards over 20 points. The outer lens sees beyond the edge along a circular arc of radius 35% of the shorter side.
   A centred alert leans the lenses out to the sides by 'inward'. The tone curve maps luma, chroma scales the colour
   differences. Each share of outer brightness and colour varies linearly with backdrop luma. The inner share depends
   on whether the sample gets brighter or darker. A small diffuse
   reflection remains even when the linear share falls to zero. */
struct card_lens { double inward, tone[6], chroma; };
struct card_share { double bright[2], colour[2], up, down; };
struct card_cells { float (*at)[3]; int w, h; double x, y; };       /* x, y: where the snapshot starts, in cells */
struct card_shade { struct card_lens lens; CGSize size; double radius, span; BOOL dark, menu, shadow;
    CGPoint arrow, point, origin; /* the middle of the pointer's base and the way it points (none: 0, 0); where the backdrop starts */
    CGPoint screen;                                      /* where that is on the screen */
    float *beyond;                                       /* what is brighter than white or darker than black, a point each */
    struct card_cells cells; CGSize extent; };            /* shared by the lens, the outline and the highlights */
static const struct card_lens card_lenses[2][2] = {
    { { 1, { .4105, 1.0229, -.4517 }, 1.0424 }, { 1, { .1242, .807, -.214 }, 1.2255 } },   /* alert */
    /* A dark menu has the same bright-end roll-off as a large pane (GlassTone in host_glass.inc). */
    { { 0, { .4519, .8682, -.3104 }, 1.0650 }, { 0, { .1241, .7713, .3422, -1.7704, 1.4836, -.4777 }, 1.1607 } },
};
static const struct card_share card_shares[2] = {
    { { -.47, .68 }, { -.185, .75 }, .46, .07 }, { { .232, -.84 }, { .4, -1.425 }, .044, .47 },
};
static const double card_outer = .35, card_cell = 8 / 3.;
static double card_luma(const double c[3]) { return .0722 * c[0] + .7152 * c[1] + .2126 * c[2]; }
/* The corner in diagonal coordinates, in units of its radius. As in
   host.c, min(x,y) on the boundary is a function of d = |x - y|.
   Each knot gives d, inset and slope. The two profiles follow
   continuous_inset (alert) and the panel cubic in corner_half (menu). */
static const double card_corner_reach = 1.528665;
struct card_knot { double d, inset, slope; };
static const struct card_knot alert_corner[] = {
    {0, 1 - M_SQRT1_2, -.5}, {.5, .0925, -.285}, {1, .01295, -.053}, {1.25, .0046, -.020}, {1.528665, 0, 0}
};
static const struct card_knot menu_corner[] = {
    {0, .291507, -.5}, {.5, .090808, -.29475}, {.75, .035136, -.168365}, {1, .008214, -.057367},
    {1.25, .000864, -.010419}, {1.528665, 0, 0}
};
/* Project onto the closest point of that profile. The ray, coverage
   and contact stroke should all use the same normal, even in a corner. */
static double card_depth(const struct card_shade *c, double u, double v, double *nx, double *ny) {
    double x = c->size.width / 2 - fabs(u), y = c->size.height / 2 - fabs(v), r = c->radius;
    double near = x <= y ? x : y, far = x <= y ? y : x;
    *nx = copysign(x <= y, u); *ny = copysign(y < x, v);
    if (far >= card_corner_reach * r || near > r) return near;
    double room = (x > y ? c->size.width : c->size.height) / 2;
    double ease = fmin(1, fmax(0, (room / r - 1) / (card_corner_reach - 1)));
    double d = fmin(card_corner_reach, (far - near) / r);
    for (int step = 0; ; step++) {
        int i = d < .5 ? 0 : d < 1 ? 1 : d < 1.25 ? 2 : 3;
        if (c->menu && d >= .75) i++;
        const struct card_knot *a = (c->menu ? menu_corner : alert_corner) + i, *b = a + 1;
        double length = b->d - a->d, t = (d - a->d) / length, slope = (b->inset - a->inset) / length;
        double q = 3 * slope - 2 * a->slope - b->slope, k = a->slope + b->slope - 2 * slope;
        double inset = a->inset + t * length * (a->slope + t * (q + t * k));
        double h = -(a->slope + t * (2 * q + 3 * k * t)), curve = (2 * q + 6 * k * t) / length;
        /* Short edges ease only as far as they have room for. */
        if (ease < 1) {
            double arc = d < 1 ? sqrt(2 - d * d) : 1;
            inset = ease * inset + (1 - ease) * (d < 1 ? 1 - .5 * (d + arc) : 0);
            h = ease * h + (1 - ease) * (d < 1 ? .5 * (1 - d / arc) : 0);
            curve = ease * curve + (1 - ease) * (d < 1 ? 1 / (arc * arc * arc) : 0);
        }
        /* In (far, near) coordinates the tangent is (1 - h, -h)
           and the inward normal is (h, 1 - h), before normalising. */
        double l = 1 - h, norm = h * h + l * l;
        double dx = far / r - d - inset, dy = near / r - inset;
        /* Two Newton corrections to the diagonal intersection. Limit
           the step near the centre where the closest point can change. */
        if (step < 2) {
            double denom = norm - (dx + dy) * curve;
            double delta = (dx * l - dy * h) / MAX(.05, denom);
            if (fabs(delta) > .00005) {
                d = fmin(card_corner_reach, fmax(0, d + delta));
                continue;
            }
        }
        double inv = 1 / sqrt(norm);
        *nx = copysign((x > y ? h : l) * inv, u);
        *ny = copysign((x > y ? l : h) * inv, v);
        return (dx * h + dy * l) * inv * r;
    }
}
/* The pointer's outline: how far out it reaches this far from its middle. Its tip is 13.05 points out, its base 32 wide. */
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
/* The pointer is part of the glass. Only a pointer across the shorter
   dimension extends the span of the lens (up to the other dimension). */
static double card_span(CGSize size, UIPopoverArrowDirection arrow) {
    BOOL side = arrow == UIPopoverArrowDirectionLeft || arrow == UIPopoverArrowDirectionRight;
    double tip = arrow ? pointer_curves[0][0][1] : 0;
    return fmin(size.width + (side ? tip : 0), size.height + (side ? 0 : tip));
}
static BOOL card_by_pointer(const struct card_shade *c, double u, double v, double *side, double *out) {
    if (c->point.x == 0 && c->point.y == 0) return NO;
    double x = u + c->size.width / 2 - c->arrow.x, y = v + c->size.height / 2 - c->arrow.y;
    *out = x * c->point.x + y * c->point.y; *side = y * c->point.x - x * c->point.y;
    /* A ray from inside sees the shoulders of the pointer through the full
       refracting band, until another wall is closer. */
    double room = c->point.x ? c->size.height / 2 - fabs(v) : c->size.width / 2 - fabs(u);
    return fabs(*side) < (*out <= 0 ? 16 : PointerRoom) &&
           *out > -fmin(room, fmax(20, c->span * card_outer)) && *out < PointerReach + 1;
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
        if (d < nearest) {
            nearest = d;
            /* A joint belongs to both segments. Take the direction to the closest point,
               using the segment normal only exactly on the outline. */
            if (d > 1e-16) { px = qx; py = qy; }
            else { px = -ey; py = ex; }
        }
    }
    double distance = sqrt(nearest);
    double factor = nearest > 1e-16 ? (inside ? -1 : 1) / distance : 1 / sqrt(px * px + py * py);
    px *= factor; py *= factor;
    if (side < 0) px = -px;
    *nx = py * c->point.x - px * c->point.y; *ny = py * c->point.y + px * c->point.x;
    return inside ? distance : -distance;
}
/* The soft darker ring that all regular glass has along its outline, 8 points further down (glass_shade in host.c). */
static double card_ring(const struct card_shade *c, double u, double v) {
    if (fabs(u) < c->size.width / 2 - 32 && fabs(v - 8) < c->size.height / 2 - 32) return 0;
    double nx, ny, inside = (card_edge(c, u, v - 8, &nx, &ny) - 2) / 6.5;
    return inside * inside < 8 ? .0175 * exp(-inside * inside) : 0;
}
/* The backdrop as the phone blurs it: averaged into cells counted from the screen's corner, each then mixed with those up
   to two away by a round filter (the same as glass_cells in host.c). Between the cells it is interpolated. */
static BOOL card_blur(struct card_cells *c, const uint32_t *px, int w, int h, int stride, double size, double x, double y) {
    static const float mix[3][3] = { { 440 / 4096.f, 355 / 4096.f, 225 / 4096.f }, { 355 / 4096.f, 308 / 4096.f, 13 / 4096.f }, { 225 / 4096.f, 13 / 4096.f, 0 } };
    if (fabs(x - round(x)) < 1e-7) x = round(x);
    if (fabs(y - round(y)) < 1e-7) y = round(y);
    double x0 = floor(x / size), y0 = floor(y / size);
    c->x = x / size - x0; c->y = y / size - y0;
    c->w = (int)ceil(c->x + w / size); c->h = (int)ceil(c->y + h / size);
    size_t n = (size_t)c->w * c->h;
    float (*sum)[3] = calloc(n, sizeof *sum), *part = calloc(n, sizeof *part);
    c->at = malloc(n * sizeof *c->at);
    if (!sum || !part || !c->at) { free(sum); free(part); free(c->at); c->at = NULL; return NO; }
    if (size >= 1 && size == floor(size) && size <= 32 && x == floor(x) && y == floor(y)) {
        /* Exact integral cells. A native pixel can only enter one sum. */
        int step = (int)size, ox = (int)lround(c->x * size), oy = (int)lround(c->y * size);
        for (int v = 0; v < c->h; v++) for (int u = 0; u < c->w; u++) {
            int first = MAX(0, u * step - ox), last = MIN(w, (u + 1) * step - ox);
            int top = MAX(0, v * step - oy), end = MIN(h, (v + 1) * step - oy);
            int b = 0, g = 0, r = 0;
            for (int j = top; j < end; j++) {
                const uint32_t *from = px + (size_t)j * stride;
                for (int i = first; i < last; i++) {
                    uint32_t z = from[i];
                    b += z & 255; g += (z >> 8) & 255; r += (z >> 16) & 255;
                }
            }
            size_t k = (size_t)v * c->w + u;
            sum[k][0] = b; sum[k][1] = g; sum[k][2] = r; part[k] = (last - first) * (end - top);
        }
    } else for (int j = 0; j < h; j++) {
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
static void card_look(double to[3], const struct card_shade *pane, double x, double y) {
    const struct card_cells *c = &pane->cells;
    double w = pane->extent.width, h = pane->extent.height, size = card_cell;
    x = (x > w ? 2 * w - x : fabs(x)) / size + c->x - .5;
    y = (y > h ? 2 * h - y : fabs(y)) / size + c->y - .5;
    if (x < 0) x = 0; else if (x > c->w - 1) x = c->w - 1;
    if (y < 0) y = 0; else if (y > c->h - 1) y = c->h - 1;
    int i = (int)x, j = (int)y, right = i + 1 < c->w, down = j + 1 < c->h ? c->w : 0;
    const float (*b)[3] = (const float (*)[3])c->at + (size_t)j * c->w + i;
    for (int k = 0; k < 3; k++) {
        double top = b[0][k] + (b[right][k] - b[0][k]) * (x - i);
        to[k] = top + (b[down][k] + (b[down + right][k] - b[down][k]) * (x - i) - top) * (y - j);
    }
}
/* Build the backdrop grid at its real device scale. Sampling the source
   down to points first can displace the boundary between adjacent cells. */
static BOOL card_read(struct card_shade *c, int image, CGSize size) {
    double pw = 0, ph = 0;
    isim_image_pixel_size(image, &pw, &ph);
    if (!(size.width > 0 && size.height > 0 && pw >= 1 && ph >= 1 && pw * ph <= 40000000)) return NO;
    /* Screen snapshots round their dimensions up. Recover the integer
       backing scale when it fits, allowing fractional UI transforms. */
    double scale = fmin(pw / size.width, ph / size.height), whole = round(scale);
    if (fabs(pw - whole * size.width) < 1 && fabs(ph - whole * size.height) < 1) scale = whole;
    if (!(scale * card_cell >= 1) || !isfinite(scale)) return NO;
    int w = (int)pw, h = (int)ph;
    uint32_t *px = malloc((size_t)w * h * sizeof *px);
    if (!px) return NO;
    BOOL ready = isim_image_read_bgra(image, 0, 0, w, h, (unsigned char *)px) &&
        card_blur(&c->cells, px, w, h, w, card_cell * scale, c->screen.x * scale, c->screen.y * scale);
    free(px);
    if (!ready) return NO;
    /* The reflection turns at the edge of the downsampled image. A
       partial last cell shifts that edge by up to half a cell. */
    c->extent.width = card_cell * (fmax(1, round(c->cells.x + size.width / card_cell)) - c->cells.x);
    c->extent.height = card_cell * (fmax(1, round(c->cells.y + size.height / card_cell)) - c->cells.y);
    return YES;
}
/* Across the eased part of a centred panel, the direction of
   the reflection turns with the wider sweep of its lens. */
static double card_facing(const struct card_shade *c, double u, double v, double ny) {
    if (c->menu) return fabs(ny);
    double r = fmin(card_corner_reach * c->radius, .5 * c->span);
    double x = fabs(u) + r - .5 * c->size.width, y = fabs(v) + r - .5 * c->size.height;
    return x > 0 && y > 0 ? y / sqrt(x * x + y * y) : fabs(ny);
}
/* A soft glow and a narrow reflection of the scene about a quarter of
   the card's span away. Towards vertical, the rim switches to a much
   fainter side reflection that can darken as well as lighten. */
static void card_light(double rgb[3], const struct card_shade *c, double u, double v, double depth,
                       double nx, double ny, double coverage, double scale) {
    double hx = c->size.width / 2, hy = c->size.height / 2, deep = 9, reach = glass_light_reach(c->span / 2);
    double up = card_facing(c, u, v, ny), square = up * up, fourth = square * square;
    double level = fourth * fourth * fourth * fourth * fourth;  /* narrow horizontal highlight */
    double glow = 1 - depth / deep;
    double scatter = c->menu ? fmin(1, depth) : fmax(0, 1 - 1.4 * (fabs(u) / hx) * (fabs(u) / hx));
    double tail = (c->dark ? .0595 : .0574) * exp(-8.4 * (1 - up)) * glow * glow * glow;
    if (!c->menu) {
        if (c->dark) tail += fmin(1, depth * depth) * (.083 * exp(-depth / 1.9 - 7.2 * (1 - up)) - tail);
        tail *= .59 + .41 * scatter;
    }
    double rim = fmax(0, 1 - depth / (c->dark ? 1 : 1.085));
    double under = card_luma(rgb), light[3];
    double diffuse = c->menu ? exp(-depth / 1.9 - 7.2 * (1 - up)) : 0;
    for (int k = 0; k < 3; k++) {
        double reflect = c->dark ? .66 * (.11 * (1 - under) + .245 * rgb[k])
                                 : fmin(.096, fmax(.070, .096 + .32 * (under - .97)));
        light[k] = c->menu ? tail + scatter * (reflect * diffuse - tail) : tail;
    }
    if (rim > 0) {
        double away = reach + depth, x = u + hx + nx * away - c->origin.x, y = v + hy + ny * away - c->origin.y;
        double far[3];
        card_look(far, c, x, y);
        double around = card_luma(far) / 255;
        double facing = (c->menu ? .85 * up + .15 * level : pow(up, c->dark ? .62 : .92)) * sqrt(coverage);
        if (!c->menu) facing *= c->dark ? 1.13 - .63 * fabs(u) / hx : 1.1 - .37 * fabs(u) / hx;
        if (c->dark && c->menu) {
            double veil = fmax(0, 1 - 4 * (under - .12));
            facing *= 1 - .08 * veil * rim * rim * rim;
        }
        double line = c->dark ? .0417 * fmin(1, fmax(0, (1.19 - depth) * scale)) : 0;
        for (int k = 0; k < 3; k++) {
            double from = far[k] / 255;
            double shine = c->dark ? .262 + .834 * from - .429 * around - .293 * rgb[k] - .342 * under
                                   : .493 + .889 * from - .589 * around - .275 * rgb[k] - .224 * under;
            /* A dark menu takes up some of its own colour in place
               of the more saturated reflection. */
            if (c->menu && c->dark) shine += .21 * (rgb[k] - under) - .16 * (from - around);
            double side = c->dark ? (.058 - .37 * rgb[k] - (c->menu ? .11 : .035) * under + .32 * from) * (1.1 + .4 * rim)
                                  : .544 - .23 * rgb[k] - .52 * under + .15 * from + .05 * around;
            rgb[k] += facing * (rim * fmax(0, shine) + line) + side * (1 - up) * rim * coverage;
        }
    }
    for (int k = 0; k < 3; k++) rgb[k] += light[k];
}
/* Refract at the destination pixel, leaving the surroundings transparent. */
static void card_bend(void *ctx, uint32_t *px, int w, int h, int stride, double x0, double y0, double scale) {
    struct card_shade *c = ctx;
    const struct card_lens *q = &c->lens;
    const struct card_share *part = &card_shares[c->dark];
    double hx = c->size.width / 2, hy = c->size.height / 2, outer = card_outer * c->span;
    int bw = (int)ceil(2 * hx), bh = (int)ceil(2 * hy);
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        double u = x0 + (i + .5) / scale - hx, v = y0 + (j + .5) / scale - hy, nx, ny, c0[3], c1[3];
        double x = u + hx - c->origin.x, y = v + hy - c->origin.y;
        if (fabs(u) > hx + 1 || fabs(v) > hy + 1) {
            double side, out;
            if (!card_by_pointer(c, u, v, &side, &out)) continue;
        }
        double depth = card_edge(c, u, v, &nx, &ny), gx = nx, gy = ny;
        if (depth * scale <= -M_SQRT1_2) continue;
        double coverage = depth * scale >= M_SQRT1_2 ? 1 : fmin(1, .5 + depth * scale / (fabs(nx) + fabs(ny)));
        if (coverage <= 0) continue;
        depth = fmax(0, depth);
        card_look(c0, c, x, y);
        double under = card_luma(c0);
        if (q->inward > 0 && (depth < outer || depth < 20)) {
            nx += q->inward * u / hx; ny += q->inward * v / hy;
            double length = sqrt(nx * nx + ny * ny);
            if (length > 1e-9) { nx /= length; ny /= length; }
        }
        double fade = 1 - depth / 20;
        if (fade > 0) {
            double shift = 60 * (1 - sqrt(1 - fade * fade));
            card_look(c1, c, x - nx * shift, y - ny * shift);
            for (int k = 0; k < 3; k++) c0[k] += (c1[k] - c0[k]) * (c1[k] > c0[k] ? part->up : part->down);
        }
        double luma = card_luma(c0);
        fade = 1 - depth / outer;
        if (fade > 0) {
            double shift = outer * (1 - sqrt(1 - fade * fade)), l = under / 255;
            card_look(c1, c, x + nx * shift, y + ny * shift);
            double away = card_luma(c1), more = fmax(c->dark ? .07 : .02, part->bright[0] + part->bright[1] * l) * (away - under);
            double colour = fmax(c->dark ? .13 : .05, part->colour[0] + part->colour[1] * l);
            /* The outer lens mixes its colour with the already refracted sample. */
            for (int k = 0; k < 3; k++) c0[k] += more + colour * (c1[k] - away - c0[k] + luma);
            luma += more;
        }
        const double *t = q->tone;
        double l = luma / 255, light = t[0] + l * (t[1] + l * (t[2] + l * (t[3] + l * (t[4] + l * t[5]))));
        double chroma = q->chroma;
        if (c->dark) chroma = fmin(chroma, 1.2515 - l * (.4225 + .2836 * l));  /* GlassVivid */
        double lift = light * (1 - card_ring(c, u, v)) - chroma * l, rgb[3];
        for (int k = 0; k < 3; k++) rgb[k] = lift + chroma * c0[k] / 255;
        if (depth < 9 && (depth < 1.1 || gy != 0)) card_light(rgb, c, u, v, depth, gx, gy, coverage, scale);
        int bx = (int)floor(u + hx), by = (int)floor(v + hy);
        if (c->beyond && bx >= 0 && by >= 0 && bx < bw && by < bh &&
            i == (int)floor((bx + .5 - x0) * scale) && j == (int)floor((by + .5 - y0) * scale)) {
            float *beyond = c->beyond + 3 * ((size_t)by * bw + bx);
            for (int k = 0; k < 3; k++) beyond[k] = (float)(fmax(0, rgb[k] - 1) + fmin(0, rgb[k]));
        }
        double alpha = 255 * coverage;
        uint32_t pixel = (uint32_t)(alpha + .5) << 24;
        for (int k = 0; k < 3; k++) {
            double channel = rgb[k] < 0 ? 0 : rgb[k] > 1 ? 1 : rgb[k];
            pixel |= (uint32_t)(alpha * channel + .5) << 8 * k;
        }
        px[(size_t)j * stride + i] = pixel;
    }
}
/* The shadow follows the edge as on other glass. Blurring the filled shape loses density near the corners.
   Keep the shadow and the darker outline on a transparent layer, sampling the same blurred cells as the lens. */
enum { ShadowOffset = 8, ShadowInset = 16, ShadowReach = 48, ShadowSteps = 4 };
static void card_line(void *ctx, uint32_t *px, int w, int h, int stride, double x0, double y0, double scale) {
    const struct card_shade *c = ctx;
    const double hx = c->size.width / 2, hy = c->size.height / 2, r = card_corner_reach * c->radius;
    const double sigma = c->menu ? 16 : 18, opacity = c->dark ? .18 : .12;
    const double contact = .5 * scale + M_SQRT1_2;
    const BOOL pointer = c->point.x || c->point.y;
    double drop[(ShadowInset + ShadowReach) * ShadowSteps + 1];
    if (c->shadow) for (int i = 0; i <= (ShadowInset + ShadowReach) * ShadowSteps; i++)
        drop[i] = .5 * opacity * erfc(((double)i / ShadowSteps - ShadowInset) * M_SQRT1_2 / sigma);
    for (int j = 0; j < h; j++) {
        double v = y0 + (j + .5) / scale - hy;
        for (int i = 0; i < w; i++) {
            double u = x0 + (i + .5) / scale - hx, nx, ny;
            uint32_t *p = px + (size_t)j * stride + i;
            double dx = fabs(u) - hx, dy = fabs(v) - hy;
            if (dx < -1 && dy < -1 && (dx < -r || dy < -r)) continue;
            double away = fmax(dx, dy), shade = 0;
            if (c->shadow) {
                double x = fmax(0, dx + c->radius), y = fmax(0, fabs(v - ShadowOffset) - hy + c->radius);
                double d = sqrt(x * x + y * y) - c->radius;
                if (pointer) {
                    x = u + hx - c->arrow.x; y = v - ShadowOffset + hy - c->arrow.y;
                    d = fmin(d, sqrt(x * x + y * y) - pointer_curves[0][0][1]);
                }
                if (d < ShadowReach) shade = drop[(int)fmax(0, (d + ShadowInset) * ShadowSteps + .5)];
            }
            double line = 0, across, outside;
            if (away < contact / scale || (pointer && card_by_pointer(c, u, v, &across, &outside))) {
                /* The thin line around the outside is stronger along upright edges. */
                double out = -card_edge(c, u, v, &nx, &ny) * scale;
                if (out > -M_SQRT1_2 && out < contact) {
                    double up = card_facing(c, u, v, ny), side = 1 - up * up;
                    double strength = side + (c->dark ? 0 : (.133 + .24 * side) * up * up);
                    if (!c->menu) {
                        double aside = fmin(1, fabs(u) / hx);
                        strength += .867 * up * up * fmax(0, (c->dark ? .866 : 1) - 1 / sqrt(1 + aside * aside));
                    }
                    if (!c->menu && !c->dark) strength *= .975;
                    double ramp = fabs(nx) + fabs(ny);
                    double coverage = fmin(1, fmax(0, .5 - out / ramp));
                    strength *= 1 - coverage * (c->dark ? .38 : .52 * nx * nx);
                    line = fmin(1, fmax(0, .5 + (.5 * scale - .015 * nx * nx - out) / ramp)) * strength;
                }
            }
            if (line == 0) {
                *p = (uint32_t)(shade * 255 + .5) << 24;
                continue;
            }
            /* Apply the burn to the blurred colours under the shadow (glass_burn in host_glass.inc). */
            double x = u + hx - c->origin.x, y = v + hy - c->origin.y;
            double was[3];
            card_look(was, c, x, y);
            double over = c->dark ? (1 - shade) * card_luma(was) / 255 - .42 : 0;
            double keep = over > 0 ? exp(-2.4 * over) : 1;
            uint32_t pixel = (uint32_t)(255 * (line + (1 - line) * shade) + .5) << 24;
            for (int k = 0; k < 24; k += 8) {
                double value = (1 - shade) * was[k / 8];
                pixel |= (uint32_t)(line * value * keep * (.095 + .605 * value / 255) + .5) << k;
            }
            *p = pixel;
        }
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
    double half = MIN(size.width, size.height) / 2, radius = MIN(self.layer.cornerRadius, half);
    if (!(radius > 0)) return NO;
    struct card_shade shade = {
        .lens = card_lenses[_menu][dark], .size = size, .radius = radius, .span = card_span(size, _arrow),
        .dark = dark, .menu = _menu, .shadow = !self.clipsToBounds,
        .arrow = side ? CGPointMake(end ? size.width : 0, _arrowOffset) : CGPointMake(_arrowOffset, end ? size.height : 0),
        .point = !_arrow ? CGPointZero : side ? CGPointMake(end ? 1 : -1, 0) : CGPointMake(0, end ? 1 : -1),
        .origin = r.origin, .screen = [self convertPoint:r.origin toView:nil],
    };
    int columns = (int)ceil(size.width), rows = (int)ceil(size.height);
    if (!card_read(&shade, behind, r.size)) return NO;
    shade.beyond = calloc((size_t)columns * rows, 3 * sizeof *shade.beyond);
    double border = (shade.shadow ? ShadowOffset + ShadowReach : 1) + (_arrow ? PointerReach : 0);
    isim_gfx_save();
    isim_gfx_clip_rounded(-border, -border, size.width + 2 * border, size.height + 2 * border, 0);
    isim_gfx_push_group();
    isim_gfx_pop_group_shaded(card_line, &shade, border, 1, 0, 0, size.width, size.height);
    isim_gfx_restore();
    isim_gfx_save();
    isim_gfx_clip_rounded(-PointerReach, -PointerReach, size.width + 2 * PointerReach, size.height + 2 * PointerReach, 0);
    isim_gfx_push_group();
    isim_gfx_pop_group_shaded(card_bend, &shade, _arrow ? PointerReach : 0, 1, 0, 0, size.width, size.height);
    isim_gfx_restore();
    isim_gfx_glass_ground(0, 0, columns, rows, dark, shade.beyond, columns, rows);
    /* Keep only the strip under the heading, including glyph overhangs.
       Action titles sit on a filled button instead of the bare material. */
    __IsimMenuLabel *heading = _heading;
    if (heading && shade.beyond) {
        CGPoint offset = [heading convertPoint:CGPointZero toView:self];
        double em = heading.font.pointSize;
        int top = MAX(0, (int)floor(offset.y - em));
        int end = MIN(rows, (int)ceil(offset.y + heading.bounds.size.height + em));
        if (end > top) {
            heading.sampleRect = CGRectMake(-offset.x, top - offset.y, columns, end - top);
            heading.highlights = [[NSData alloc] initWithBytes:shade.beyond + 3 * (size_t)top * columns
                                                      length:3 * sizeof(float) * columns * (end - top)];
        }
    }
    free(shade.beyond); free(shade.cells.at);
    return YES;
}
- (void)_isim_drawContent {
    _heading.highlights = nil;
    BOOL dark = isim_ui_style() == UIUserInterfaceStyleDark, reduce = UIAccessibilityIsReduceTransparencyEnabled();
    CGFloat w = self.bounds.size.width, h = self.bounds.size.height, r = self.layer.cornerRadius;
    if (!(w > 0 && h > 0)) return;
    int curve = isim_gfx_corner_curve(2);
    /* The backdrop snapshot is axis aligned. Use the ordinary glass path for a rotated, sheared or stretched card. */
    BOOL turned = NO;
    for (UIView *p = self; p && !turned; p = p.superview) {
        CGAffineTransform t = p.transform;
        turned = t.b || t.c || t.a <= 0 || t.d <= 0 || fabs(t.a - t.d) > 1e-6;
    }
    BOOL glass = turned || reduce || UIAccessibilityIsDarkerSystemColorsEnabled();
    CGFloat margin = ceil(card_outer * card_span(self.bounds.size, _arrow)) + 9;
    CGRect around = CGRectInset(self.bounds, -margin, -margin);
    if (self.window) around = CGRectIntersection(around, [self convertRect:self.window.bounds fromView:nil]);     /* nothing to bend beyond the screen */
    if (glass) around = self.bounds;
    int behind = turned || CGRectIsEmpty(around) ? 0 : isim_gfx_screen_snapshot(around.origin.x, around.origin.y, around.size.width, around.size.height);
    if (!glass && behind && [self _drawLens:dark over:behind in:around]) {
        isim_image_free(behind);
        isim_gfx_corner_curve(curve);
        return;
    }
    /* Ordinary glass or an opaque fallback still needs its shadow. */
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
    } else {
        /* A PDF or exhausted offscreen stack may have no readable backdrop. */
        double tone = dark ? .16 : .96, fill[] = {tone, tone, tone, 1};
        isim_gfx_fill_rounded(0, 0, w, h, r, fill);
        if ([self _arrowPath:YES]) isim_path_fill(fill);
    }
    if (behind) isim_image_free(behind);
    double ink[] = {dark, dark, dark, .20};
    if ([self _arrowPath:NO]) isim_path_stroke(.5, ink);
    isim_gfx_corner_curve(curve);
}
@end
@implementation __IsimAlertButton
- (void)setHighlighted:(BOOL)h { [super setHighlighted:h]; if (self.capsule) { isim_ui_set_needs_display(); return; } self.backgroundColor = h ? [UIColor colorWithWhite:0.5 alpha:0.18] : nil; }
- (void)_isim_drawContent {
    if (!self.capsule) return;
    CGSize s = self.bounds.size; double c[4];
    isim_ui_rgba(self.capsuleFill ?: self.tintColor, c);
    if (self.highlighted) c[3] *= 0.7;
    if (self.adds) { isim_gfx_set_blend(c[0] > .5 ? 1 : 6); c[0] = c[1] = c[2] = c[3]; c[3] = 1; }
    isim_gfx_fill_rounded(0, 0, s.width, s.height, MIN(24, s.height / 2), c);
    if (self.adds) isim_gfx_set_blend(0);
}
- (void)setEnabled:(BOOL)e { [super setEnabled:e]; self.label.textColor = e ? self.onColor : UIColor.tertiaryLabelColor; }
@end

/* In an anchored menu the heading and action titles use normal ink. Isolate them
   from the panel's plus-darker/plus-lighter vibrancy, including when a highlight
   is brighter than the display. Preserve any channel beyond display range
   until after mixing a partly covered glyph with its background. */
struct menu_backing { const float *at; CGPoint origin; int width, height; };
static void menu_ink(void *ctx, uint32_t *px, int w, int h, int stride, double x0, double y0, double scale) {
    const struct menu_backing *c = ctx;
    for (int j = 0; j < h; j++) {
        int y = (int)floor(c->origin.y + y0 + (j + .5) / scale);
        if (y < 0 || y >= c->height) continue;
        for (int i = 0; i < w; i++) {
            uint32_t *p = px + (size_t)j * stride + i, ink = *p, alpha = ink >> 24;
            if (alpha == 0 || alpha == 255) continue;
            int x = (int)floor(c->origin.x + x0 + (i + .5) / scale);
            if (x < 0 || x >= c->width) continue;
            const float *extra = c->at + 3 * ((size_t)y * c->width + x);
            uint32_t mixed = alpha << 24;
            for (int k = 0; k < 3; k++) {
                double shade = ((ink >> 8 * k) & 255) + extra[k] * (255 - alpha);
                mixed |= (uint32_t)(fmin(alpha, fmax(0, shade)) + .5) << 8 * k;
            }
            *p = mixed;
        }
    }
}

@implementation __IsimMenuLabel
- (void)_isim_drawContent {
    CGFloat em = self.font.pointSize;
    CGRect room = CGRectInset(self.bounds, -em, -em);
    isim_gfx_save();
    isim_gfx_clip_rounded(room.origin.x, room.origin.y, room.size.width, room.size.height, 0);
    isim_gfx_push_group();
    [super _isim_drawContent];
    if (_highlights) {
        CGPoint origin = CGPointMake(-_sampleRect.origin.x, -_sampleRect.origin.y);
        struct menu_backing backing = {_highlights.bytes, origin, (int)_sampleRect.size.width, (int)_sampleRect.size.height};
        isim_gfx_pop_group_shaded(menu_ink, &backing, em, 1, 0, 0, self.bounds.size.width, self.bounds.size.height);
    } else isim_gfx_pop_group(1);
    isim_gfx_restore();
}
@end

/* A menu centres a fitted action title with its top inset rounded up to a point. */
@interface __IsimMenuActionLabel : __IsimMenuLabel
@end
@implementation __IsimMenuActionLabel
- (BOOL)_isim_usesWholePointTitleInset { return YES; }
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
    BOOL _isimActed, _cardsNeedUpdate;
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
/* A client can load the view before providing the actions or change
   the heading afterwards. Coalesce those updates into the next layout.
   Enabling/disabling the same action still updates its button directly. */
- (void)_isim_invalidateCards {
    if (!_cards) return;
    _cardsNeedUpdate = YES;
    [self.viewIfLoaded setNeedsLayout];
}
- (void)setTitle:(NSString *)title {
    NSString *previous = self.title;
    if (previous == title || [previous isEqualToString:title]) return;
    [super setTitle:title];
    [self _isim_invalidateCards];
}
- (void)setMessage:(NSString *)message {
    if (_message == message || [_message isEqualToString:message]) return;
    _message = [message copy];
    [self _isim_invalidateCards];
}
- (void)setPreferredAction:(UIAlertAction *)action {
    if (_preferredAction == action) return;
    _preferredAction = action;
    [self _isim_invalidateCards];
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
    [self _isim_invalidateCards];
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
    _cardsNeedUpdate = NO;
    /* Moving a field out of its window ends editing. Leave the form
       attached, including its input containers, selection and focus.
       Recreate only the headings, buttons and separators around it. */
    UIView *form = _fields.firstObject.superview.superview;
    if (form && ![_cards containsObject:form]) form = nil;
    for (UIView *v in _cards) if (v != form) [v removeFromSuperview];
    for (UIView *row in form.subviews) {
        BOOL hasField = NO;
        for (UITextField *field in _fields) if (field.superview == row) { hasField = YES; break; }
        if (!hasField) [row removeFromSuperview];
    }
    [_dim removeFromSuperview];
    _dim = nil;
    _menuScroll = nil;
    self.view.backgroundColor = _backdrop;
    [self _isim_buildCardsKeeping:form];
}
- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    _isimActed = NO;
    /* Resolve the presentation when it appears, including a late source.
       Keep that mode during reflow. A cell disappearing while its menu is
       open should leave a centred, dismissible menu, not a bottom sheet. */
    BOOL menu = [self _isim_wantsMenu];
    if (_floating != menu || _cardsNeedUpdate) { _floating = menu; [self _isim_rebuildCards]; }
    if (_floating) [self.view setNeedsLayout];
}
/* the first field is focused; the card stays above the keyboard */
- (void)viewDidAppear:(BOOL)a {
    [super viewDidAppear:a];
    if (_floating) [self.view layoutIfNeeded];  /* resolve a moved source with the final safe area */
    if (_preferredStyle == UIAlertControllerStyleAlert) {
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(_isim_keyboard:) name:UIKeyboardDidChangeFrameNotification object:nil];
        [_fields.firstObject becomeFirstResponder];
    }
}
- (void)viewWillDisappear:(BOOL)a { [super viewWillDisappear:a]; [NSNotificationCenter.defaultCenter removeObserver:self]; for (UITextField *f in _fields) [f resignFirstResponder]; }
- (void)_isim_keyboard:(NSNotification *)n { if (_fields.count) [self.view setNeedsLayout]; }
@dynamic title;
+ (instancetype)alertControllerWithTitle:(NSString *)title message:(NSString *)message preferredStyle:(UIAlertControllerStyle)style {
    UIAlertController *a = [self new];
    a.title = title; a.message = message; a->_preferredStyle = style; a->_actions = [NSMutableArray array];
    /* like iOS: an action sheet on iPad is a popover (the app gives it a sourceView / barButtonItem) */
    if (style == UIAlertControllerStyleActionSheet && UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad) a.modalPresentationStyle = UIModalPresentationPopover;
    return a;
}
- (void)addAction:(UIAlertAction *)a { [_actions addObject:a]; [self _isim_invalidateCards]; }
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
    b.label = _floating ? [__IsimMenuActionLabel new] : [UILabel new];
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
- (void)_isim_buildGlassAlertKeeping:(__IsimGlassCard *)form {
    __IsimGlassCard *card = form ?: [__IsimGlassCard new];
    card.layer.cornerRadius = 34; card.layer.cornerCurve = kCACornerCurveContinuous; [card.layer _isim_setPanelCurve:YES];
    [self.view addSubview:card]; [_cards addObject:card];
    BOOL menu = _floating;
    card.menu = menu;
    CGFloat W = MIN(320, self.view.bounds.size.width - 20), pad = 30, y = 22, px = isim_ui_device()->scale;
    if (menu) {
        CGRect anchor = [_phoneSource _isim_anchorInView:self.view fallback:nil];
        _menuWidthLimit = [self _isim_menuLimit:[self _isim_menuBounds] anchor:anchor];
        CGFloat minWidth = kMinMenuWidth;
        UIFont *normal = [UIFont systemFontOfSize:17 weight:UIFontWeightMedium];
        for (UIAlertAction *a in _actions) if (a.style != UIAlertActionStyleCancel) {
            BOOL preferred = a == _preferredAction && a.style != UIAlertActionStyleDestructive;
            UIFont *font = preferred ? [UIFont systemFontOfSize:17 weight:UIFontWeightSemibold] : normal;
            minWidth = MAX(minWidth, [a.title sizeWithAttributes:@{NSFontAttributeName: font}].width + 2 * (16 + kMenuTitleInset));
        }
        W = MIN(_menuWidthLimit, ceil(minWidth));
        _menuWraps = UIContentSizeCategoryIsAccessibilityCategory(isim_ui_content_size_category());
        _menuBold = UIAccessibilityIsBoldTextEnabled();
    }
    if (self.title.length) {
        UILabel *t = menu ? [__IsimMenuLabel new] : [UILabel new];
        if (menu) card.heading = (__IsimMenuLabel *)t;
        t.text = self.title; t.numberOfLines = 0; t.textAlignment = NSTextAlignmentLeft;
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
            UIView *box = f.superview.superview == card ? f.superview : [UIView new];
            box.backgroundColor = UIColor.tertiarySystemFillColor; box.layer.cornerRadius = fh / 2; box.clipsToBounds = YES;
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
        b.capsuleFill = prominent ? nil : menu ? UIColor.tertiarySystemFillColor : [UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *t) {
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
    [self _isim_buildCardsKeeping:nil];
}
- (void)_isim_buildCardsKeeping:(UIView *)form {
    _cards = [NSMutableArray array];
    BOOL sheet = _preferredStyle == UIAlertControllerStyleActionSheet;
    if (!sheet && isim_ui_glass()) { [self _isim_buildGlassAlertKeeping:(__IsimGlassCard *)form]; return; }
    if (sheet && self.modalPresentationStyle == UIModalPresentationPopover) { [self _isim_buildPopoverSheet]; return; }
    if (sheet && _floating) {
        [self _isim_buildGlassAlertKeeping:nil];
        return;
    }
    UIView *card = form ?: (sheet && isim_ui_glass() ? [__IsimGlassCard new] : [UIView new]);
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
        UIView *group = form ? _fields.firstObject.superview : [UIView new];
        for (UIView *item in group.subviews) if (![item isKindOfClass:[UITextField class]]) [item removeFromSuperview];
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
    if (_cardsNeedUpdate) [self _isim_rebuildCards];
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
