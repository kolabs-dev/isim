// UIBezierPath's rounded rects (UIKitPathsTest.app): corners ease into their edges from 1.528665 radii away, less where an
// edge is too short for that, and end as half circles; CGPathAddRoundedRect keeps circular arcs. And the width of shadows.
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#include <math.h>
#include <stdio.h>

static int checks, failures;
#define CHECK(cond, ...) do { checks++; char what_[200]; snprintf(what_, sizeof what_, __VA_ARGS__); \
    if (cond) printf("PASS  %s\n", what_); else { failures++; printf("FAIL  %s  (%s:%d)\n", what_, __FILE__, __LINE__); } } while (0)

/* how far below the top edge the path starts at x */
static double depth(CGPathRef p, CGRect r, double x) {
    double lo = 0, hi = r.size.height / 2;
    for (int i = 0; i < 40; i++) {
        double mid = (lo + hi) / 2;
        if (CGPathContainsPoint(p, NULL, CGPointMake(r.origin.x + x, r.origin.y + mid), false)) hi = mid; else lo = mid;
    }
    return hi;
}
static double arc(double r, double x) { return x >= r ? 0 : r - sqrt(r * r - (r - x) * (r - x)); }

/* how dark a black shadow is on white, d points below a wide black box's lower edge; its blur is given as a layer's radius or as
   Core Graphics' blur */
static double shade(CGFloat radius, CGFloat blur, int d) {
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, 300, 200, 8, 1200, rgb, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(rgb);
    CGContextTranslateCTM(c, 0, 200); CGContextScaleCTM(c, 1, -1);
    CGContextSetRGBFillColor(c, 1, 1, 1, 1); CGContextFillRect(c, CGRectMake(0, 0, 300, 200));
    if (blur > 0) {
        CGContextSetShadowWithColor(c, CGSizeZero, blur, UIColor.blackColor.CGColor);
        CGContextSetRGBFillColor(c, 0, 0, 0, 1); CGContextFillRect(c, CGRectMake(50, 50, 200, 80));
    } else {
        CALayer *page = [CALayer layer], *box = [CALayer layer];
        page.frame = CGRectMake(0, 0, 300, 200); box.frame = CGRectMake(50, 50, 200, 80); box.backgroundColor = UIColor.blackColor.CGColor;
        box.shadowOpacity = 1; box.shadowRadius = radius; box.shadowOffset = CGSizeZero; box.shadowColor = UIColor.blackColor.CGColor;
        [page addSublayer:box]; [page renderInContext:c];
    }
    const unsigned char *px = CGBitmapContextGetData(c);
    double v = 1 - px[(130 + d) * CGBitmapContextGetBytesPerRow(c) + 150 * 4] / 255.;
    CGContextRelease(c);
    return v;
}

/* layers drawn into a bitmap of 100 x 80 points, y down; returns the pixel at x, y as 0xRRGGBBAA */
static unsigned drawn(CALayer *l, int x, int y) {
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, 100, 80, 8, 400, rgb, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(rgb);
    CGContextTranslateCTM(c, 0, 80); CGContextScaleCTM(c, 1, -1);
    [l renderInContext:c];
    const unsigned char *p = (const unsigned char *)CGBitmapContextGetData(c) + y * 400 + x * 4;
    unsigned v = (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
    CGContextRelease(c);
    return v;
}
static CALayer *shadowed(CGRect box, CGFloat radius, CGSize offset) {
    CALayer *page = [CALayer layer], *l = [CALayer layer];
    page.frame = CGRectMake(0, 0, 100, 80); l.frame = box; l.backgroundColor = UIColor.redColor.CGColor;
    l.shadowOpacity = 1; l.shadowRadius = radius; l.shadowOffset = offset; l.shadowColor = UIColor.blackColor.CGColor;
    [page addSublayer:l];
    return page;
}
/* draws a red bar near its top, and what `other` is drawn as meanwhile */
@interface Bar : CALayer @property (nonatomic, strong) CALayer *other; @property (nonatomic) unsigned seen; @end
@implementation Bar
- (void)drawInContext:(CGContextRef)c {
    if (_other) _seen = drawn(_other, 15, 10);
    CGContextSetRGBFillColor(c, 1, 0, 0, 1); CGContextFillRect(c, CGRectMake(10, 5, 20, 10));
}
@end

int main(void) {
    @autoreleasepool {
        CGRect r = CGRectMake(10, 20, 200, 120);
        UIBezierPath *p = [UIBezierPath bezierPathWithRoundedRect:r cornerRadius:20];
        CHECK(CGRectEqualToRect(CGRectIntegral(p.bounds), r), "the path fills its rect");
        CHECK(depth(p.CGPath, r, 22) > .05 && depth(p.CGPath, r, 31) < .001, "the corner starts 1.53 radii along the edge (%g)", depth(p.CGPath, r, 22));
        CHECK(fabs(depth(p.CGPath, r, 20 * (1 - M_SQRT1_2)) - 20 * (1 - M_SQRT1_2)) < .15, "and passes the arc's middle");
        int same = 1;
        for (double x = 1; x < 60; x += 2.5) {
            double d = depth(p.CGPath, r, x);
            CGPoint at[3] = { { 200 - x, d }, { x, 120 - d }, { 200 - x, 120 - d } };
            for (int i = 0; i < 3; i++) {
                double in = i ? -.02 : .02;
                same &= CGPathContainsPoint(p.CGPath, NULL, CGPointMake(10 + at[i].x, 20 + at[i].y + in), false) &&
                        (d < .03 || !CGPathContainsPoint(p.CGPath, NULL, CGPointMake(10 + at[i].x, 20 + at[i].y - in), false));
            }
        }
        CHECK(same, "all four corners are alike");

        CGPathRef cg = CGPathCreateWithRoundedRect(r, 20, 20, NULL);
        double off = 0;
        for (double x = 4; x < 30; x++) off = fmax(off, fabs(depth(cg, r, x) - arc(20, x)));
        CHECK(off < .06, "Core Graphics' corners are arcs (%g)", off);
        CGPathRelease(cg);

        off = 0;
        CGRect dot = CGRectMake(0, 0, 60, 60);
        p = [UIBezierPath bezierPathWithRoundedRect:dot cornerRadius:100];
        for (double x = 4; x < 30; x++) off = fmax(off, fabs(depth(p.CGPath, dot, x) - arc(30, x)));
        CHECK(off < .1, "a square with no straight edge left is a circle (%g)", off);

        p = [UIBezierPath bezierPathWithRoundedRect:CGRectMake(210, 140, -200, -120) cornerRadius:20];
        CHECK(CGRectEqualToRect(CGRectIntegral(p.bounds), r), "a rect of negative size is the same one");
        p = [UIBezierPath bezierPathWithRoundedRect:r cornerRadius:0];
        CHECK(CGPathContainsPoint(p.CGPath, NULL, CGPointMake(10.01, 20.01), false), "radius 0 has square corners");
        p = [UIBezierPath bezierPathWithRoundedRect:CGRectZero cornerRadius:8];
        CHECK(!isnan(p.bounds.size.width) && p.bounds.size.width == 0, "an empty rect is an empty path");

        /* a layer's shadow radius is its Gaussian's sigma, Core Graphics' blur is two of them */
        off = 0;
        double other = 0;
        for (int d = 1; d < 20; d += 3) {
            double want = erfc((d + .5) / 8 / M_SQRT2) / 2;
            off = fmax(off, fabs(shade(8, 0, d) - want)); other = fmax(other, fabs(shade(0, 16, d) - want));
        }
        CHECK(off < .025, "a layer's shadow of radius 8 is a Gaussian of sigma 8 (%g)", off);
        CHECK(other < .025, "and so is Core Graphics' of blur 16 (%g)", other);
        /* a shadow is that of the whole layer, not of what the bitmap shows of it */
        CALayer *wide = shadowed(CGRectMake(-60, 10, 220, 30), 8, CGSizeZero);
        CHECK(drawn(wide, 0, 44) == drawn(wide, 50, 44) && (drawn(wide, 0, 44) & 255) > 60, "a box past the edges has an even shadow (%08x %08x)", drawn(wide, 0, 44), drawn(wide, 50, 44));
        CHECK(drawn(shadowed(CGRectMake(-60, 20, 40, 30), 2, CGSizeMake(80, 0)), 40, 35) == 0xff, "a box outside casts its shadow inside");
        UIView *view = [[UIView alloc] initWithFrame:CGRectMake(30, 40, 100, 80)], *sub = [[UIView alloc] initWithFrame:CGRectMake(10, 10, 20, 20)];
        view.backgroundColor = UIColor.whiteColor; sub.backgroundColor = UIColor.redColor; [view addSubview:sub];
        CHECK(drawn(view.layer, 50, 50) == 0xffffffff && drawn(view.layer, 15, 15) == 0xff0000ff, "a view's layer draws the view and its subviews");
        CALayer *inner = [CALayer layer], *outer = [CALayer layer]; Bar *a = [Bar layer], *b = [Bar layer];
        inner.frame = outer.frame = a.frame = b.frame = CGRectMake(0, 0, 100, 80);
        [inner addSublayer:a]; [outer addSublayer:b]; b.other = inner; outer.geometryFlipped = YES;
        drawn(outer, 0, 0);
        CHECK(b.seen == 0xff0000ff, "an image drawn within a flipped layer is upright (%08x)", b.seen);
        printf("uikit paths: %d/%d passed\n", checks - failures, checks);
    }
    return failures ? 1 : 0;
}
