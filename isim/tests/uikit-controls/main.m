// UIKit controls and a navigation bar drawn into bitmaps and driven without an app's run loop (UIKitControlsTest.app).
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#import <UIKit/UIRefreshControl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int checks, failures;
#define CHECK(cond, ...) do { checks++; char what_[200]; snprintf(what_, sizeof what_, __VA_ARGS__); \
    if (cond) printf("PASS  %s\n", what_); else { failures++; printf("FAIL  %s  (%s:%d)\n", what_, __FILE__, __LINE__); } } while (0)

static CGContextRef phased_bitmap(UIView *v, int scale, CGFloat phase) {
    int w = (int)v.bounds.size.width * scale, h = (int)v.bounds.size.height * scale;
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, w, h, 8, w * 4, rgb, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(rgb);
    CGContextTranslateCTM(c, 0, h); CGContextScaleCTM(c, scale, -scale);
    CGContextTranslateCTM(c, 0, phase);
    [v.layer renderInContext:c];
    return c;
}
static CGContextRef bitmap(UIView *v, int scale) { return phased_bitmap(v, scale, 0); }

/* the columns a view draws a colour in: red (0) or blue (2); from > to: none */
typedef struct { int from, to, middle; } span;
static span columns(UIView *v, int channel) {
    int w = (int)v.bounds.size.width, h = (int)v.bounds.size.height;
    CGContextRef c = bitmap(v, 1);
    const unsigned char *px = CGBitmapContextGetData(c);
    span s = { w, -1, -1 };
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const unsigned char *p = px + (y * w + x) * 4;
        if (p[channel] > 100 && p[2 - channel] < 60 && p[1] < 60) {
            s.from = MIN(s.from, x); s.to = MAX(s.to, x);
            if (y == h / 2) s.middle = x;
        }
    }
    CGContextRelease(c);
    return s;
}
static UIImage *solid_square(CGFloat side, CGFloat scale, UIColor *color) {
    UIGraphicsBeginImageContextWithOptions(CGSizeMake(side, side), NO, scale);
    [color setFill]; UIRectFill(CGRectMake(0, 0, side, side));
    UIImage *image = UIGraphicsGetImageFromCurrentImageContext();
    UIGraphicsEndImageContext();
    return image;
}
static UIImage *red_square(CGFloat side) {
    return [solid_square(side, 1, UIColor.redColor) imageWithRenderingMode:UIImageRenderingModeAlwaysOriginal];
}

@interface Tap : UITouch @property (nonatomic) CGPoint at; @end
@implementation Tap
- (CGPoint)locationInView:(UIView *)v { return _at; }
@end
static void tap(UIControl *c, CGFloat x) {
    Tap *t = [Tap new]; t.at = CGPointMake(x, CGRectGetMidY(c.bounds));
    if ([c beginTrackingWithTouch:t withEvent:nil]) [c endTrackingWithTouch:t withEvent:nil];
}

static BOOL has_rgba(UIColor *c, double r, double g, double b, double a) {
    CGFloat x, y, z, alpha;
    return [c getRed:&x green:&y blue:&z alpha:&alpha] &&
        fabs(r - x) < 1e-6 && fabs(g - y) < 1e-6 && fabs(b - z) < 1e-6 && fabs(a - alpha) < 1e-6;
}

static BOOL trait_pixel(CGContextRef c, int x, int r, int g, int b) {
    const unsigned char *p = CGBitmapContextGetData(c);
    p += 4 * CGBitmapContextGetBytesPerRow(c) + 4 * x;
    return p[0] == r && p[1] == g && p[2] == b && p[3] == 255;
}

/* Render a subtree alone, so its ancestor supplies traits but never draws. */
static void snapshot_traits(void) {
    UIView *host = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 32, 8)];
    UIView *row = [[UIView alloc] initWithFrame:host.bounds];
    [host addSubview:row];
    row.backgroundColor = UIColor.systemBackgroundColor;
    host.tintColor = [UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *t) {
        return t.userInterfaceStyle == UIUserInterfaceStyleDark ? UIColor.blueColor : UIColor.redColor;
    }];
    UIImageView *icon = [[UIImageView alloc] initWithFrame:CGRectMake(8, 0, 8, 8)];
    icon.image = [solid_square(8, 1, UIColor.whiteColor) imageWithRenderingMode:UIImageRenderingModeAlwaysTemplate];
    [row addSubview:icon];

    UITraitCollection *light = [UITraitCollection traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleLight];
    UITraitCollection *dark = [UITraitCollection traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleDark];
    UIImageAsset *asset = [UIImageAsset new];
    [asset registerImage:solid_square(8, 1, UIColor.blueColor) withTraitCollection:light];
    [asset registerImage:solid_square(8, 1, UIColor.redColor) withTraitCollection:dark];
    UIImageView *variant = [[UIImageView alloc] initWithFrame:CGRectMake(16, 0, 8, 8)];
    variant.image = [asset imageWithTraitCollection:light];
    [row addSubview:variant];
    UIView *fixed = [[UIView alloc] initWithFrame:CGRectMake(24, 0, 8, 8)];
    fixed.overrideUserInterfaceStyle = UIUserInterfaceStyleLight;
    fixed.backgroundColor = UIColor.systemBackgroundColor;
    [row addSubview:fixed];

    for (int i = 0; i < 3; i++) {
        BOOL night = i == 1;
        host.overrideUserInterfaceStyle = night ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
        UIUserInterfaceStyle before = UITraitCollection.currentTraitCollection.userInterfaceStyle;
        CGContextRef c = bitmap(row, 1);
        int bg = night ? 0 : 255;
        CHECK(trait_pixel(c, 4, bg, bg, bg), "snapshot %d background", i);
        CHECK(trait_pixel(c, 12, night ? 0 : 255, 0, night ? 255 : 0), "snapshot %d inherited tint", i);
        CHECK(trait_pixel(c, 20, night ? 255 : 0, 0, night ? 0 : 255), "snapshot %d asset variant", i);
        CHECK(trait_pixel(c, 28, 255, 255, 255), "snapshot %d nested light override", i);
        CHECK(UITraitCollection.currentTraitCollection.userInterfaceStyle == before, "snapshot %d restores caller traits", i);
        CGContextRelease(c);
    }
}

static void color_spaces(void) {
    /* Reference components from Display P3 -> XYZ D65 -> extended sRGB. */
    UIColor *primary = [UIColor colorWithDisplayP3Red:1 green:0 blue:0 alpha:.375];
    UIColor *mixed = [[UIColor alloc] initWithDisplayP3Red:.8 green:.3 blue:.6 alpha:.75];
    for (int dark = 0; dark <= 1; dark++) {
        UITraitCollection *traits = [UITraitCollection traitCollectionWithUserInterfaceStyle:
            dark ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight];
        CHECK(has_rgba([primary resolvedColorWithTraitCollection:traits], 1.09306636, -.22674197, -.15013458, .375),
              "P3 red retains extended components, dark %d", dark);
        CHECK(has_rgba([mixed resolvedColorWithTraitCollection:traits], .86673191, .25011971, .61158339, .75),
              "P3 mixed channels, dark %d", dark);
    }
    CHECK(has_rgba([UIColor colorWithDisplayP3Red:-.25 green:.15 blue:.9 alpha:0], -.28649754, .16238594, .93777882, 0),
          "P3 negative input, unpremultiplied at zero alpha");
    CHECK(has_rgba([UIColor colorWithDisplayP3Red:.025 green:.01 blue:.04 alpha:1], .02837410, .00936915, .04258314, 1),
          "P3 transfer curve near black");
    CHECK([[UIColor colorWithDisplayP3Red:.4 green:.4 blue:.4 alpha:.5] isEqual:[UIColor colorWithWhite:.4 alpha:.5]],
          "P3 neutral stays neutral");
    UIColor *srgb = [UIColor colorWithRed:.8 green:.3 blue:.6 alpha:.75];
    CHECK(has_rgba(srgb, .8, .3, .6, .75), "sRGB unchanged");
    CHECK(CGColorGetNumberOfComponents(srgb.CGColor) == 4 && !CGColorSpaceUsesExtendedRange(CGColorGetColorSpace(srgb.CGColor)) &&
          [[UIColor colorWithCGColor:srgb.CGColor] isEqual:srgb], "ordinary sRGB CGColor round trip");
    CHECK(has_rgba([primary colorWithAlphaComponent:.6], 1.09306636, -.22674197, -.15013458, .6),
          "replacing alpha preserves extended components");
    /* An extended component must not produce invalid markup and discard the whole string. */
    CGFloat width = [@"Red" sizeWithAttributes:@{NSForegroundColorAttributeName: primary}].width;
    CHECK(width > 0 && width == [@"Red" sizeWithAttributes:@{NSForegroundColorAttributeName: UIColor.redColor}].width,
          "Display P3 attributed text retains its width");
    CGColorRef cg = primary.CGColor;
    UIColor *back = [UIColor colorWithCGColor:cg];
    CHECK(CGColorGetNumberOfComponents(cg) == 4 && CGColorSpaceUsesExtendedRange(CGColorGetColorSpace(cg)) &&
          [back isEqual:primary] && back.hash == primary.hash, "extended CGColor round trip");
    CGColorSpaceRef p3 = CGColorSpaceCreateWithName(kCGColorSpaceDisplayP3);
    CGColorRef red = CGColorCreate(p3, (CGFloat[]){1, 0, 0, .375});
    CHECK([[UIColor colorWithCGColor:red] isEqual:primary], "Display P3 CGColor uses original components");
    CGColorRelease(red); CGColorSpaceRelease(p3);
    CGColorRef gray = CGColorCreateGenericGray(.35, .6);
    CHECK(CGColorGetNumberOfComponents(gray) == 2 && has_rgba([UIColor colorWithCGColor:gray], .35, .35, .35, .6),
          "two-component gray CGColor is converted to RGB");
    CGColorRelease(gray);
}

/* Drive the window's normal display pass into a known sampling surface.
   A layer export to the same bitmap must use the original colour. */
@interface UIWindow (WindowPaintTest)
- (void)_isim_renderFrame;
@end

/* A flat system ink beside a material. Change only the opaque input to
   the blur. A dirty region that excludes the blur must give the same
   exposed colour. App exports and explicit RGB keep their source bytes. */
static void material_backing(void) {
    enum { inside, edge, wide, dirty, hidden, reordered, nestedMask, hold, translucent, foreground };
    const int red[] = { 0, 1, 2, 2, 0, 0, 0, 2, 0, 255 };
    for (int i = inside; i <= foreground; ++i) {
        UIWindow *window = [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 120, 32)];
        window.overrideUserInterfaceStyle = UIUserInterfaceStyleLight;
        window.hidden = NO;
        UIView *host = [[UIView alloc] initWithFrame:window.bounds];
        [window addSubview:host];
        UIView *plate = [[UIView alloc] initWithFrame:host.bounds];
        [host addSubview:plate];
        UIView *stock = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 30, 32)];
        stock.backgroundColor = UIColor.systemTealColor;
        [plate addSubview:stock];
        UIView *literal = [[UIView alloc] initWithFrame:CGRectMake(30, 0, 30, 32)];
        literal.backgroundColor = [UIColor colorWithRed:0 green:195 / 255. blue:208 / 255. alpha:1];
        [plate addSubview:literal];
        UIView *source = [[UIView alloc] initWithFrame:CGRectMake(60, 0, 60, 32)];
        source.backgroundColor = [UIColor colorWithRed:i == inside ? .68 : i == edge ? .698 : .72 green:0 blue:0 alpha:1];
        [plate addSubview:source];
        UIVisualEffectView *pane = [[UIVisualEffectView alloc] initWithEffect:
            [UIBlurEffect effectWithStyle:UIBlurEffectStyleSystemMaterialLight]];
        pane.frame = source.frame;
        pane.hidden = i == hidden;
        [plate addSubview:pane];
        if (i == reordered) stock.layer.zPosition = 1;
        if (i == hold || i == translucent) {
            CABasicAnimation *anim = [CABasicAnimation animationWithKeyPath:@"opacity"];
            anim.fromValue = anim.toValue = i == hold ? @1 : @0.5; anim.duration = 30;
            [host.layer addAnimation:anim forKey:@"display"];
        }
        if (i == nestedMask || i == foreground) {
            CALayer *cover = [CALayer layer];
            cover.frame = i == foreground ? stock.bounds : host.bounds;
            cover.backgroundColor = UIColor.redColor.CGColor;
            if (i == foreground) [stock.layer addSublayer:cover];
            else host.layer.mask = cover;
        }
        CGContextRef c = bitmap(window, 2);
        size_t row = 32 * CGBitmapContextGetBytesPerRow(c);
        if (i == wide) CHECK(((unsigned char *)CGBitmapContextGetData(c))[row + 120] == 0, "material export preserves RGB");
        if (i == dirty) CGContextClipToRect(c, CGRectMake(0, 0, 60, 32));
        UIGraphicsPushContext(c);
        [window _isim_renderFrame];
        UIGraphicsPopContext();
        const unsigned char *p = (const unsigned char *)CGBitmapContextGetData(c) + row;
        CHECK(p[120] == red[i] && p[360] == 0, "exposed backing %d, red %d and authored red %d", i, p[120], p[360]);
        if (i == wide) {
            /* Insignificant foreground changes and translations leave the
               exposed ink alone. Redraw the same window after cancellation
               to catch a backing decision based on animation history. */
            int expected = red[wide];
            void (^redraw)(const char *) = ^(const char *step) {
                UIGraphicsPushContext(c);
                [window _isim_renderFrame];
                UIGraphicsPopContext();
                const unsigned char *q = (const unsigned char *)CGBitmapContextGetData(c) + row;
                CHECK(q[120] == expected && q[360] == 0, "stable backing %s, red %d and literal %d",
                      step, q[120], q[360]);
            };
            UIView *badge = [[UIView alloc] initWithFrame:CGRectMake(2, 2, 8, 8)];
            badge.backgroundColor = UIColor.redColor;
            [plate addSubview:badge]; redraw("with foreground badge");
            [pane.contentView addSubview:badge]; redraw("with pane content");
            [badge removeFromSuperview];
            CGRect start = stock.frame;
            [UIView animateWithDuration:1 delay:30 options:0 animations:^{
                stock.frame = CGRectOffset(start, 32, 0);
            } completion:nil];
            redraw("before movement");
            [stock.layer removeAllAnimations]; stock.frame = start;
            redraw("after cancellation");
            pane.frame = CGRectMake(60, 0, 48.1, 32);
            pane.transform = CGAffineTransformMakeTranslation(8, 0);
            redraw("with translated fractional pane");
        }
        CGContextRelease(c);
        window.hidden = YES;
    }
}

static void window_colors(void) {
    material_backing();
    UIWindow *window = [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 120, 20)];
    window.hidden = NO;
    UIControl *control = [[UIControl alloc] initWithFrame:CGRectMake(0, 0, 100, 20)];
    [window addSubview:control];
    UIScrollView *scroll = [[UIScrollView alloc] initWithFrame:CGRectMake(0, 0, 40, 20)];
    [control addSubview:scroll];
    UIView *chip[6];
    for (int i = 0; i < 6; ++i) {
        chip[i] = [[UIView alloc] initWithFrame:CGRectMake(i * 20, 0, 20, 20)];
        UIView *parent = i < 2 ? scroll : i < 5 ? control : window;
        [parent addSubview:chip[i]];
    }
    chip[2].traitOverrides.displayGamut = UIDisplayGamutSRGB;
    chip[3].traitOverrides.accessibilityContrast = UIAccessibilityContrastHigh;
    for (int dark = 0; dark <= 1; dark++) {
        window.overrideUserInterfaceStyle = dark ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
        UIColor *name = dark ? UIColor.systemBlueColor : UIColor.systemTealColor;
        int g = dark ? 145 : 195, b = dark ? 255 : 208;
        for (int i = 0; i < 6; ++i) chip[i].backgroundColor = name;
        chip[1].backgroundColor = [UIColor colorWithRed:0 green:g / 255. blue:b / 255. alpha:1];
        chip[4].backgroundColor = [name colorWithAlphaComponent:1];
        CGContextRef c = bitmap(window, 2);
        UIGraphicsPushContext(c);
        [window _isim_renderFrame];
        UIGraphicsPopContext();
        const unsigned char *p = CGBitmapContextGetData(c);
        size_t row = CGBitmapContextGetBytesPerRow(c);
        for (int i = 0; i < 6; ++i) {
            const unsigned char *q = p + 20 * row + 4 * (i * 40 + 20);
            int r = i == 0 || i == 4 ? (dark ? 1 : 2) : 0;
            int green = i == 3 ? (dark ? 184 : 129) : g;
            int blue = i == 3 && !dark ? 152 : b;
            if (i == 3 && dark) r = 92;
            CHECK(q[0] == r && q[1] == green && q[2] == blue && q[3] == 255,
                  "window colour in chip %d (dark %d) is %d,%d,%d,%d", i, dark, q[0], q[1], q[2], q[3]);
        }
        [window.layer renderInContext:c];
        p = CGBitmapContextGetData(c);
        CHECK(p[20 * row + 80] == 0, "window paint does not leak into later exports (dark %d)", dark);
        CGContextRelease(c);
    }
    window.hidden = YES;
}

/* The top shade belongs to the tint's display colour. Exercise the
   same swatch as a literal, as an export, and under trait overrides. */
static void progress_ink(void) {
    UIWindow *window = [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 160, 4)];
    window.backgroundColor = UIColor.blackColor;
    window.hidden = NO;
    UIControl *control = [[UIControl alloc] initWithFrame:CGRectMake(0, 0, 140, 4)];
    [window addSubview:control];
    UIScrollView *scroll = [[UIScrollView alloc] initWithFrame:CGRectMake(0, 0, 20, 4)];
    [control addSubview:scroll];
    UIProgressView *bar[8];
    for (int i = 0; i < 8; ++i) {
        bar[i] = [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
        bar[i].frame = CGRectMake(i * 20, 0, 20, 4);
        bar[i].trackTintColor = UIColor.clearColor;
        bar[i].progress = 1;
        UIView *v = i == 0 ? scroll : i == 7 ? window : control;
        [v addSubview:bar[i]];
    }
    bar[2].traitOverrides.displayGamut = UIDisplayGamutSRGB;
    bar[3].traitOverrides.accessibilityContrast = UIAccessibilityContrastHigh;
    for (int dark = 0; dark <= 1; ++dark) {
        UIUserInterfaceStyle style = dark ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
        window.overrideUserInterfaceStyle = style;
        UIColor *name = dark ? UIColor.systemTealColor : UIColor.systemCyanColor;
        UIColor *resolved = [name resolvedColorWithTraitCollection:[UITraitCollection traitCollectionWithUserInterfaceStyle:style]];
        int g = dark ? 210 : 192, b = dark ? 224 : 232;
        UIColor *literal = [UIColor colorWithRed:0 green:g / 255. blue:b / 255. alpha:1];
        for (int i = 0; i < 8; ++i) bar[i].progressTintColor = name;
        bar[1].progressTintColor = literal;
        bar[3].progressTintColor = resolved;   /* isolate the contrast guard from the high-contrast palette */
        bar[4].progressTintColor = [name colorWithAlphaComponent:1];
        bar[5].progressTintColor = [name colorWithAlphaComponent:.5];
        bar[6].progressTintColor = [literal colorWithAlphaComponent:.5];
        CHECK(has_rgba(resolved, 0, g / 255., b / 255., 1), "shading preserves the original colour (dark %d)", dark);
        for (int scale = 2; scale <= 3; ++scale) {
            CGContextRef c = bitmap(window, scale);
            size_t row = CGBitmapContextGetBytesPerRow(c), stride = 4 * 20 * scale;
            const unsigned char *p = CGBitmapContextGetData(c);
            BOOL exported = YES;
            for (int y = 0; y < 4 * scale; ++y) {
                const unsigned char *q = p + row * y + stride / 2;
                exported &= !memcmp(q, q + stride, 4) && q[0] == 0;
            }
            CHECK(exported, "progress exports match literal paint (dark %d, scale %d)", dark, scale);
            UIGraphicsPushContext(c);
            [window _isim_renderFrame];
            UIGraphicsPopContext();
            p = CGBitmapContextGetData(c);
            BOOL guarded = YES, same = YES, steady = YES;
            int lifted = 0;
            for (int y = 0; y < 4 * scale; ++y) {
                const unsigned char *q = p + row * y + stride / 2;
                guarded &= !memcmp(q + stride, q + 2 * stride, 4) && !memcmp(q + stride, q + 3 * stride, 4)
                        && !memcmp(q + stride, q + 7 * stride, 4) && !memcmp(q + 5 * stride, q + 6 * stride, 4);
                same &= !memcmp(q, q + 4 * stride, 4);
                steady &= q[0] <= 3 && abs(q[1] - q[stride + 1]) <= 1 && abs(q[2] - q[stride + 2]) <= 1 && q[3] == 255;
                lifted += q[0] > 0;
            }
            CHECK(guarded, "sRGB, high contrast, opacity and ordinary views keep their ink (dark %d, scale %d)", dark, scale);
            CHECK(same && steady && lifted > 0 && lifted < 4 * scale,
                  "control and scroll tints resolve shaded cells (dark %d, scale %d, lifted %d)", dark, scale, lifted);
            CGContextRelease(c);
        }
    }
    window.hidden = YES;
}

static void semantic_colors(void) {
    for (int dark = 0; dark <= 1; dark++) {
        UIUserInterfaceStyle style = dark ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
        UITraitCollection *traits = [UITraitCollection traitCollectionWithUserInterfaceStyle:style];
        UIView *v = [[UIScrollView alloc] initWithFrame:CGRectMake(0, 0, 30, 30)];
        v.overrideUserInterfaceStyle = style;
        for (UIColor *name in @[UIColor.systemBlueColor, UIColor.systemTealColor]) {
            BOOL blue = name == UIColor.systemBlueColor;
            int g = blue ? (dark ? 145 : 136) : (dark ? 210 : 195);
            int b = blue ? 255 : (dark ? 224 : 208);
            UIColor *c = [name resolvedColorWithTraitCollection:traits];
            CHECK(has_rgba(c, 0, g / 255., b / 255., 1) && [[UIColor colorWithCGColor:c.CGColor] isEqual:c],
                  "a system accent keeps its source RGB and CGColor (blue %d, dark %d)", blue, dark);
            v.backgroundColor = name;
            CGContextRef ctx = bitmap(v, 2);
            const unsigned char *px = CGBitmapContextGetData(ctx);
            size_t at = 30 * CGBitmapContextGetBytesPerRow(ctx) + 4 * 30;
            CHECK(px[at] == 0 && px[at + 1] == g && px[at + 2] == b && px[at + 3] == 255,
                  "bitmap exports preserve the system accent (blue %d, dark %d)", blue, dark);
            CGContextRelease(ctx);
        }
    }
}

static void label_colors(void) {
    for (int dark = 0; dark <= 1; dark++) {
        UITraitCollection *style = [UITraitCollection traitCollectionWithUserInterfaceStyle:
            dark ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight];
        for (int high = 0; high <= 1; high++) {
            UITraitCollection *contrast = [UITraitCollection traitCollectionWithAccessibilityContrast:
                high ? UIAccessibilityContrastHigh : UIAccessibilityContrastNormal];
            UITraitCollection *traits = [UITraitCollection traitCollectionWithTraitsFromCollections:@[style, contrast]];
            UIColor *ink = [UIColor.tertiaryLabelColor resolvedColorWithTraitCollection:traits];
            CGFloat alpha = 0;
            BOOL ok = [ink getRed:NULL green:NULL blue:NULL alpha:&alpha];
            CGFloat expected = high ? (dark ? .55 : .7) : .3;
            if (@available(iOS 26.0, *)) { if (!high) expected = 76 / 255.; }
            CHECK(ok && fabs(alpha - expected) < 1e-6, "tertiary label opacity (%g), dark %d, contrast %d", alpha, dark, high);
        }
    }
}

/* Width follows the system font through descriptor edits and sizing, including attributed strings. */
static void font_widths(void) {
    NSString *text = @"Morning 467";
    UIFont *plain = [UIFont systemFontOfSize:19 weight:UIFontWeightHeavy];
    UIFont *standard = [UIFont systemFontOfSize:19 weight:UIFontWeightHeavy width:UIFontWidthStandard];
    UIFont *compressed = [UIFont systemFontOfSize:19 weight:UIFontWeightHeavy width:UIFontWidthCompressed];
    UIFont *condensed = [UIFont systemFontOfSize:19 weight:UIFontWeightHeavy width:UIFontWidthCondensed];
    UIFont *expanded = [UIFont systemFontOfSize:19 weight:UIFontWeightHeavy width:UIFontWidthExpanded];
    CHECK([plain isEqual:standard] && ![compressed isEqual:condensed], "font equality distinguishes widths");
    UIFontDescriptor *d = compressed.fontDescriptor;
    CHECK(d.symbolicTraits & UIFontDescriptorTraitCondensed, "compressed carries the condensed symbolic trait");
    UIFontDescriptor *italic = [d fontDescriptorWithSymbolicTraits:d.symbolicTraits | UIFontDescriptorTraitItalic];
    UIFont *resized = [[UIFont fontWithDescriptor:italic size:23] fontWithSize:31];
    NSDictionary *traits = resized.fontDescriptor.fontAttributes[UIFontDescriptorTraitsAttribute];
    CHECK([traits[UIFontWidthTrait] doubleValue] == UIFontWidthCompressed && [traits[UIFontWeightTrait] doubleValue] == UIFontWeightHeavy,
          "italic and resizing preserve numeric width and weight");
    UIFontDescriptor *wide = [d fontDescriptorWithSymbolicTraits:(d.symbolicTraits & ~UIFontDescriptorTraitCondensed) | UIFontDescriptorTraitExpanded];
    CHECK([[UIFont fontWithDescriptor:wide size:19] isEqual:expanded], "replacing the symbolic width also replaces the numeric width");
    UIFont *named = [UIFont fontWithName:@"Arial" size:19];
    UIFontDescriptor *request = [[UIFontDescriptor fontDescriptorWithName:@"Arial" size:19]
        fontDescriptorByAddingAttributes:@{UIFontDescriptorTraitsAttribute: @{UIFontWidthTrait: @(UIFontWidthCompressed)}}];
    CHECK([named.fontName isEqual:[UIFont fontWithDescriptor:request size:19].fontName], "a system width does not replace a named face");
    UILabel *label = [UILabel new]; label.text = text;
    CGFloat previous = 0;
    for (UIFont *font in @[compressed, condensed, standard, expanded]) {
        label.font = font;
        CGFloat measured = label.intrinsicContentSize.width;
        CGFloat attributed = [text sizeWithAttributes:@{NSFontAttributeName: font}].width;
        CHECK(measured > previous && fabs(measured - attributed) <= 1 && font.lineHeight == plain.lineHeight,
              "label width %g, previous %g, attributed %g, line height %g", measured, previous, attributed, font.lineHeight);
        previous = measured;
    }
}

/* Consume the same pending frame as UIApplication, without timers or status bar updates. */
extern BOOL isim_ui_take_display(void);
#define CHECK_REDRAW(change) do { isim_ui_take_display(); change; CHECK(isim_ui_take_display(), "%s requests a frame", #change); } while (0)
static void control_redraws(void) {
    UILabel *l = [UILabel new];
    NSMutableString *s = [@"One" mutableCopy]; l.text = s;
    UIFont *font = l.font; UIColor *ink = l.textColor;
    UISlider *slider = [UISlider new]; slider.value = 1;
    UIProgressView *bar = [UIProgressView new]; bar.progress = 1;
    UISwitch *toggle = [UISwitch new]; toggle.on = YES;
    isim_ui_take_display();

    l.font = font; l.textColor = ink; l.textAlignment = NSTextAlignmentNatural;
    l.numberOfLines = 1; l.preferredMaxLayoutWidth = 0; l.enabled = YES; l.highlighted = NO;
    l.shadowColor = nil; l.shadowOffset = CGSizeMake(0, -1); l.baselineAdjustment = UIBaselineAdjustmentAlignBaselines;
    if (@available(iOS 17, *)) l.sizingRule = UILetterformAwareSizingRuleTypographic;
    CHECK(!isim_ui_take_display(), "repeated plain label properties stay idle");
    [s appendString:@"!"];
    CHECK([l.text isEqual:@"One"], "label copied its mutable input");
    l.text = s;
    CHECK(isim_ui_take_display() && [l.text isEqual:@"One!"], "assigning the edited string redraws");
    CHECK_REDRAW(l.highlighted = YES);
    CHECK_REDRAW(l.highlightedTextColor = UIColor.redColor);

    slider.minimumValue = 0; slider.maximumValue = 1; [slider setValue:2 animated:YES];
    CHECK(!isim_ui_take_display() && slider.value == 1, "repeated range and clamped value stay idle");
    slider.maximumValue = 2;
    CHECK(isim_ui_take_display() && slider.value == 1, "range moves the thumb at the same value");
    slider.minimumValue = 3;
    CHECK(isim_ui_take_display() && slider.value == 3 && slider.maximumValue == 3, "new minimum clamps both values");

    [bar setProgress:2 animated:YES]; [toggle setOn:YES animated:YES];
    CHECK(!isim_ui_take_display() && bar.progress == 1, "clamped progress and repeated switch state stay idle");
    CHECK_REDRAW(bar.progress = .5);
    CHECK_REDRAW(bar.progressTintColor = ink);
    CHECK_REDRAW(bar.trackTintColor = ink);
    CHECK_REDRAW(bar.progressViewStyle = UIProgressViewStyleBar);
    CHECK_REDRAW(toggle.onTintColor = ink);
    CHECK_REDRAW(toggle.thumbTintColor = ink);
    bar.progressTintColor = ink; bar.trackTintColor = ink; bar.progressViewStyle = UIProgressViewStyleBar;
    toggle.onTintColor = ink; toggle.thumbTintColor = ink;
    CHECK(!isim_ui_take_display(), "repeated tints and style stay idle");
    CHECK_REDRAW(toggle.on = NO);

    /* Reusing a dynamic provider after its input changes requests a new frame. */
    __block BOOL alternate = NO;
    UIColor *changing = [UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *traits) {
        return alternate ? UIColor.redColor : UIColor.blueColor;
    }];
    l.textColor = l.shadowColor = l.highlightedTextColor = changing;
    bar.progressTintColor = toggle.onTintColor = toggle.thumbTintColor = changing;
    l.highlighted = toggle.on = YES;
    alternate = YES;
    CHECK_REDRAW(l.textColor = changing);
    CHECK_REDRAW(l.shadowColor = changing);
    CHECK_REDRAW(l.highlightedTextColor = changing);
    CHECK_REDRAW(bar.progressTintColor = changing);
    CHECK_REDRAW(toggle.onTintColor = changing);
    CHECK_REDRAW(toggle.thumbTintColor = changing);
}
#undef CHECK_REDRAW

static void labels(void) {
    control_redraws();
    label_colors();
    NSString *phrase = @"Morning on the mountain";
    UIColor *p3 = [UIColor colorWithDisplayP3Red:1 green:0 blue:0 alpha:1];
    if (@available(iOS 26.0, *)) {
        UIFontDescriptor *d = [[UIFont systemFontOfSize:19].fontDescriptor fontDescriptorWithDesign:UIFontDescriptorSystemDesignSerif];
        UIFont *serif = [UIFont fontWithDescriptor:d size:19];
        UILabel *label = [UILabel new];
        label.font = serif; label.text = phrase;
        CGSize plain = label.intrinsicContentSize;
        label.attributedText = [[NSAttributedString alloc] initWithString:phrase attributes:@{NSFontAttributeName: serif}];
        CHECK(plain.width > 0 && CGSizeEqualToSize(plain, label.intrinsicContentSize), "serif label keeps its size with an explicit font");
        label.attributedText = [[NSAttributedString alloc] initWithString:phrase attributes:@{NSForegroundColorAttributeName: p3}];
        CHECK(CGSizeEqualToSize(plain, label.intrinsicContentSize), "coloured text inherits the label's serif font");
    }
    NSMutableParagraphStyle *spaced = [NSMutableParagraphStyle new]; spaced.lineSpacing = 4;
    UIFont *small = [UIFont systemFontOfSize:12], *large = [UIFont systemFontOfSize:20];
    NSMutableAttributedString *text = [[NSMutableAttributedString alloc] initWithString:@"one two" attributes:@{
        NSParagraphStyleAttributeName: spaced, NSFontAttributeName: small, NSForegroundColorAttributeName: UIColor.redColor }];
    [text addAttribute:NSFontAttributeName value:large range:NSMakeRange(4, 3)];
    [text addAttribute:NSUnderlineStyleAttributeName value:@1 range:NSMakeRange(4, 3)];
    UILabel *l = [[UILabel alloc] initWithFrame:CGRectMake(0, 0, 200, 40)];
    l.textAlignment = NSTextAlignmentRight;
    l.attributedText = text;
    CHECK(l.textAlignment == NSTextAlignmentNatural && columns(l, 0).to < 100, "the text's own paragraph style wins over an earlier alignment");
    l.textAlignment = NSTextAlignmentRight;
    CHECK(l.textAlignment == NSTextAlignmentRight && columns(l, 0).from > 100, "an alignment set afterwards applies to it");
    CHECK([[l.attributedText attribute:NSParagraphStyleAttributeName atIndex:0 effectiveRange:NULL] lineSpacing] == 4, "and keeps its line spacing");
    CGFloat before = l.intrinsicContentSize.width;
    l.font = large; l.textColor = UIColor.blueColor;
    CHECK([[l.attributedText attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL] pointSize] == 20 && l.intrinsicContentSize.width > before, "so does a font");
    CHECK(columns(l, 0).to < 0 && columns(l, 2).to > 100, "and a colour");
    CHECK([l.attributedText attribute:NSUnderlineStyleAttributeName atIndex:5 effectiveRange:NULL] && ![l.attributedText attribute:NSUnderlineStyleAttributeName atIndex:0 effectiveRange:NULL], "other attributes stay where they were");
    CHECK([text attribute:NSForegroundColorAttributeName atIndex:0 effectiveRange:NULL] == UIColor.redColor, "the app's string is not changed");
    l.attributedText = text;
    CHECK([[l.attributedText attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL] pointSize] == 12, "a text set last has its own font");
    l.font = small; l.textColor = UIColor.blueColor;
    CHECK([l.attributedText attribute:NSFontAttributeName atIndex:5 effectiveRange:NULL] == small &&
          [l.attributedText attribute:NSForegroundColorAttributeName atIndex:0 effectiveRange:NULL] == UIColor.blueColor,
          "reapplying the base font and colour still overrides attributed runs");
}

/* texts in a list: an attributed one keeps its own style */
static UILabel *label_in(UIView *v, NSString *text) {
    if ([v isKindOfClass:[UILabel class]] && [((UILabel *)v).text isEqualToString:text]) return (UILabel *)v;
    for (UIView *s in v.subviews) { UILabel *l = label_in(s, text); if (l) return l; }
    return nil;
}
static void lists(void) {
    NSMutableParagraphStyle *right = [NSMutableParagraphStyle new]; right.alignment = NSTextAlignmentRight;
    NSAttributedString *text = [[NSAttributedString alloc] initWithString:@"one two" attributes:@{
        NSParagraphStyleAttributeName: right, NSFontAttributeName: [UIFont systemFontOfSize:12], NSForegroundColorAttributeName: UIColor.redColor }];
    UIListContentConfiguration *c = [UIListContentConfiguration cellConfiguration];
    c.attributedText = text;
    UITableViewCell *cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:nil];
    cell.frame = CGRectMake(0, 0, 200, 44); cell.contentConfiguration = c; [cell layoutIfNeeded];
    CHECK(label_in(cell, @"one two").textAlignment == NSTextAlignmentRight, "a table cell keeps its attributed text's alignment");
    UIListContentView *v = [[UIListContentView alloc] initWithConfiguration:c];
    v.frame = CGRectMake(0, 0, 200, 44); [v layoutIfNeeded];
    CHECK(label_in(v, @"one two").textAlignment == NSTextAlignmentRight, "and so does a list content view");

    cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:nil];
    cell.frame = CGRectMake(0, 0, 200, 60); cell.textLabel.attributedText = text; cell.detailTextLabel.attributedText = text;
    [cell layoutIfNeeded];
    for (UILabel *l in @[cell.textLabel, cell.detailTextLabel])
        CHECK([l.attributedText attribute:NSForegroundColorAttributeName atIndex:0 effectiveRange:NULL] == UIColor.redColor
              && [[l.attributedText attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL] pointSize] == 12, "a cell's own label keeps its attributed text");

    for (int subtitle = 0; subtitle <= 1; subtitle++) {
        UITableViewCellStyle style = subtitle ? UITableViewCellStyleSubtitle : UITableViewCellStyleDefault;
        const char *name = subtitle ? "subtitle" : "default";
        cell = [[UITableViewCell alloc] initWithStyle:style reuseIdentifier:nil];
        UILabel *legacy = cell.detailTextLabel;
        c = [UIListContentConfiguration subtitleCellConfiguration];
        c.secondaryAttributedText = [[NSAttributedString alloc] initWithString:@"Old" attributes:@{NSFontAttributeName: [UIFont systemFontOfSize:60]}];
        cell.contentConfiguration = c; [cell layoutIfNeeded];
        UILabel *old = label_in(cell, @"Old");
        cell.contentConfiguration = nil; cell.textLabel.text = @"Plain";
        CGFloat height = [cell sizeThatFits:cell.bounds.size].height;
        CHECK(old && height == 44, "%s cell drops the tall detail before layout (height %g)", name, height);
        [cell layoutIfNeeded];
        CHECK(old.hidden || !old.text.length, "cleared %s cell leaves no visible detail", name);
        if (subtitle) {
            legacy.text = @"Manual"; [cell setNeedsLayout]; [cell layoutIfNeeded];
            CHECK(legacy && !legacy.hidden && label_in(cell, @"Manual") == legacy, "a subtitle cell can show a manual detail again");
        }
    }
}

@interface TableRows : NSObject <UITableViewDataSource, UITableViewDelegate>
@property(nonatomic) BOOL subtitle;
@end
@implementation TableRows
- (NSInteger)numberOfSectionsInTableView:(UITableView *)t { return 2; }
- (NSInteger)tableView:(UITableView *)t numberOfRowsInSection:(NSInteger)s { return s ? 1 : 2; }
- (NSString *)tableView:(UITableView *)t titleForHeaderInSection:(NSInteger)s { return @"Title"; }
- (CGFloat)tableView:(UITableView *)t heightForHeaderInSection:(NSInteger)s { return s ? 40 : UITableViewAutomaticDimension; }
- (CGFloat)tableView:(UITableView *)t heightForFooterInSection:(NSInteger)s { return s ? 30 : UITableViewAutomaticDimension; }
- (CGFloat)tableView:(UITableView *)t heightForRowAtIndexPath:(NSIndexPath *)p { return p.row ? 500 : UITableViewAutomaticDimension; }
- (UITableViewCell *)tableView:(UITableView *)t cellForRowAtIndexPath:(NSIndexPath *)p {
    UITableViewCell *cell = [t dequeueReusableCellWithIdentifier:@"row" forIndexPath:p];
    UIListContentConfiguration *c = [UIListContentConfiguration subtitleCellConfiguration];
    c.text = @"This fits on a wide row";
    if (_subtitle) c.secondaryAttributedText = [[NSAttributedString alloc] initWithString:@"Old detail"];
    cell.contentConfiguration = c;
    return cell;
}
@end

@interface RemovingHeader : TableRows
@property(nonatomic) BOOL removed;
@end
@implementation RemovingHeader
- (NSInteger)numberOfSectionsInTableView:(UITableView *)t { return _removed ? 0 : 1; }
- (UIView *)tableView:(UITableView *)t viewForHeaderInSection:(NSInteger)s {
    _removed = YES;
    [t reloadData];
    return nil;
}
- (NSString *)tableView:(UITableView *)t titleForHeaderInSection:(NSInteger)s {
    CHECK(!_removed, "no title fallback for a section removed by its header provider");
    return nil;
}
@end

@interface ConfiguringRows : NSObject <UITableViewDataSource>
@property(nonatomic) NSInteger stage;
@end
@implementation ConfiguringRows
- (NSInteger)numberOfSectionsInTableView:(UITableView *)t {
    if (_stage == 0) t.rowHeight = 50;
    return 1;
}
- (NSInteger)tableView:(UITableView *)t numberOfRowsInSection:(NSInteger)section {
    if (_stage == 1) t.rowHeight = 50;
    if (_stage == 4) t.dataSource = self;
    return 20;
}
- (UITableViewCell *)tableView:(UITableView *)t cellForRowAtIndexPath:(NSIndexPath *)ip {
    if (_stage == 2) t.rowHeight = 50;
    if (_stage == 3) t.rowHeight = UITableViewAutomaticDimension;
    return [t dequeueReusableCellWithIdentifier:@"row" forIndexPath:ip];
}
@end

static void table_rows(void) {
    for (int stage = 0; stage < 5; stage++) {
        __attribute__((objc_precise_lifetime)) ConfiguringRows *provider = [ConfiguringRows new];
        provider.stage = stage;
        UITableView *table = [[UITableView alloc] initWithFrame:CGRectMake(0, 0, 320, 160)];
        [table registerClass:UITableViewCell.class forCellReuseIdentifier:@"row"];
        table.dataSource = provider;
        /* A changed height can restart layout once. Reassigning it must let layout finish. */
        [table layoutIfNeeded];
        [table layoutIfNeeded];
        CHECK(table.visibleCells.count > 0 && (stage >= 3 || table.contentSize.height == 1000),
              "repeated table configuration during a data source callback (stage %d)", stage);
    }

    /* Automatic height asks for the header during measurement, fixed height during layout. */
    for (int fixed = 0; fixed <= 1; fixed++) {
        RemovingHeader *provider = [RemovingHeader new];
        UITableView *table = [[UITableView alloc] initWithFrame:CGRectMake(0, 0, 320, 160)];
        [table registerClass:UITableViewCell.class forCellReuseIdentifier:@"row"];
        if (fixed) table.sectionHeaderHeight = 32;
        table.dataSource = provider; table.delegate = provider;
        [table layoutIfNeeded];
        CHECK(provider.removed && table.numberOfSections == 0, "header reload removes the section (fixed %d)", fixed);
    }

    __attribute__((objc_precise_lifetime)) TableRows *source = [TableRows new]; source.subtitle = YES;
    UITableView *t = [[UITableView alloc] initWithFrame:CGRectMake(0, 0, 320, 160) style:UITableViewStylePlain];
    [t registerClass:UITableViewCell.class forCellReuseIdentifier:@"row"];
    t.dataSource = source; t.delegate = source; t.estimatedRowHeight = 12;
    t.sectionHeaderHeight = 32; t.sectionFooterHeight = 24; [t layoutIfNeeded];
    NSIndexPath *first = [NSIndexPath indexPathForRow:0 inSection:0], *last = [NSIndexPath indexPathForRow:0 inSection:1];
    UITableViewCell *cell = [t cellForRowAtIndexPath:first];
    UILabel *detail = label_in(cell, @"Old detail");
    CHECK(detail && !detail.hidden && !cell.detailTextLabel, "a configured default cell shows a subtitle without a legacy label");
    source.subtitle = NO;
    [t reloadRowsAtIndexPaths:@[first] withRowAnimation:UITableViewRowAnimationNone]; [t layoutIfNeeded];
    UITableViewCell *reloaded = [t cellForRowAtIndexPath:first];
    CHECK(reloaded && reloaded == cell, "reload exercises reuse of the configured cell");
    CHECK(detail.hidden || !detail.text.length, "reusing the cell drops its subtitle");
    cell = reloaded;
    CGFloat measured = cell.frame.size.height;
    t.contentOffset = CGPointMake(0, 500); [t layoutIfNeeded];  /* the tall fixed row puts the first row offscreen */
    cell = [t cellForRowAtIndexPath:last];
    CGFloat y = cell.frame.origin.y, total = t.contentSize.height;
    t.sectionHeaderHeight = 52; [t layoutIfNeeded];
    CGRect header = [t headerViewForSection:0].frame;
    CHECK(header.size.height == 52 && header.origin.y == t.contentOffset.y + t.adjustedContentInset.top, "a resized header stays pinned");
    CHECK(cell && cell.frame.origin.y == y + 20 && t.contentSize.height == total + 20, "only the automatic header moves rows");
    t.sectionFooterHeight = 36; [t layoutIfNeeded];
    CHECK([t rectForRowAtIndexPath:last].origin.y == y + 32 && t.contentSize.height == total + 32, "only the automatic footer moves rows");
    CHECK(measured > 12 && [t rectForRowAtIndexPath:first].size.height == measured, "the offscreen row keeps its fitted height");
    CGFloat h = cell.frame.size.height;
    t.frame = CGRectMake(0, 0, 140, 160); t.sectionHeaderHeight = 0; [t layoutIfNeeded];
    CHECK(![t headerViewForSection:0] && cell.frame.size.height > h, "removing the header preserves a pending width change");
    t.sectionHeaderHeight = UITableViewAutomaticDimension; [t layoutIfNeeded];
    CHECK([t headerViewForSection:0].frame.size.height > 0, "the automatic header returns");
    t.frame = CGRectMake(0, 0, 320, 160);
    t.tableFooterView = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 320, 8)];
    [t layoutIfNeeded];
    CHECK([t rectForRowAtIndexPath:last].size.height == h, "installing a table footer before layout still refits the widened row");
}

@interface FloatingSections : TableRows
@property(nonatomic) NSInteger rows;
@property(nonatomic) BOOL emptyFooter;
@property(nonatomic) NSInteger replacementRows;
@end
@implementation FloatingSections
- (CGFloat)tableView:(UITableView *)t heightForHeaderInSection:(NSInteger)s {
    return t.editing && !s ? 52 : [super tableView:t heightForHeaderInSection:s];
}
- (NSInteger)tableView:(UITableView *)t numberOfRowsInSection:(NSInteger)s {
    if (s) return 20;
    NSInteger rows = _rows;
    if (_replacementRows) {
        _rows = _replacementRows;
        _replacementRows = 0;
        [t reloadData];
    }
    return rows;
}
- (CGFloat)tableView:(UITableView *)t heightForRowAtIndexPath:(NSIndexPath *)ip { return 40; }
- (NSString *)tableView:(UITableView *)t titleForFooterInSection:(NSInteger)s { return _emptyFooter && s ? nil : @"Summary"; }
@end

static void floating_sections(void) {
    __attribute__((objc_precise_lifetime)) FloatingSections *source = [FloatingSections new];
    for (NSInteger style = UITableViewStylePlain; style <= UITableViewStyleInsetGrouped; style++) {
        source.rows = 20;
        UITableView *t = [[UITableView alloc] initWithFrame:CGRectMake(0, 0, 320, 240) style:style];
        [t registerClass:UITableViewCell.class forCellReuseIdentifier:@"row"];
        t.dataSource = source; t.delegate = source; t.sectionHeaderHeight = 32; t.sectionFooterHeight = 28;
        [t layoutIfNeeded];
        t.contentOffset = CGPointMake(0, 120); [t layoutIfNeeded];
        UIView *f = [t footerViewForSection:0];
        if (style != UITableViewStylePlain) {
            CHECK(f && f.frame.origin.y == 832, "grouped footer stays after its rows, style %ld", (long)style);
            continue;
        }
        CHECK(f && f.frame.origin.y == 332, "plain footer floats at the viewport bottom");
        t.contentInset = UIEdgeInsetsMake(16, 0, 20, 0); [t layoutIfNeeded];
        CHECK(f.frame.origin.y == 312 && [t headerViewForSection:0].frame.origin.y == 136, "both floating views follow insets");
        t.frame = CGRectMake(0, 0, 280, 200); t.sectionFooterHeight = 36; [t layoutIfNeeded];
        CHECK(CGRectEqualToRect(f.frame, CGRectMake(0, 264, 280, 36)), "footer follows a simultaneous resize and height change");
        NSIndexPath *ip = [NSIndexPath indexPathForRow:10 inSection:0];
        CGRect row = [t rectForRowAtIndexPath:ip];
        [t scrollToRowAtIndexPath:ip atScrollPosition:UITableViewScrollPositionTop animated:NO]; [t layoutIfNeeded];
        CHECK(CGRectGetMaxY([t headerViewForSection:0].frame) == CGRectGetMinY(row), "top scroll clears floating header");
        [t scrollToRowAtIndexPath:ip atScrollPosition:UITableViewScrollPositionBottom animated:NO]; [t layoutIfNeeded];
        CHECK(CGRectGetMinY(f.frame) == CGRectGetMaxY(row), "bottom scroll clears floating footer");
        NSIndexPath *first = [NSIndexPath indexPathForRow:0 inSection:0];
        source.rows++;
        [t insertRowsAtIndexPaths:@[first] withRowAnimation:UITableViewRowAnimationNone];
        [t scrollToRowAtIndexPath:ip atScrollPosition:UITableViewScrollPositionBottom animated:NO]; [t layoutIfNeeded];
        CHECK(CGRectGetMinY([t footerViewForSection:0].frame) == CGRectGetMaxY(row), "immediate scroll after insertion clears footer");
        source.rows--;
        [t deleteRowsAtIndexPaths:@[first] withRowAnimation:UITableViewRowAnimationNone];
        [t scrollToRowAtIndexPath:ip atScrollPosition:UITableViewScrollPositionTop animated:NO]; [t layoutIfNeeded];
        CHECK(CGRectGetMaxY([t headerViewForSection:0].frame) == CGRectGetMinY(row), "immediate scroll after deletion clears header");
        t.frame = CGRectMake(0, 0, 280, 80); [t layoutIfNeeded];
        CHECK([t footerViewForSection:0].frame.origin.y == 832, "a footer that would obscure every row stays at the section end");
        t.frame = CGRectMake(0, 0, 280, 200);
        source.emptyFooter = YES; [t reloadData];
        NSIndexPath *other = [NSIndexPath indexPathForRow:10 inSection:1];
        [t scrollToRowAtIndexPath:other atScrollPosition:UITableViewScrollPositionBottom animated:NO]; [t layoutIfNeeded];
        CHECK(CGRectGetMaxY([t rectForRowAtIndexPath:other]) == CGRectGetMaxY(t.bounds) - t.adjustedContentInset.bottom,
              "offscreen section with nil title reserves no floating footer");
        source.emptyFooter = NO;
        t.contentOffset = CGPointMake(0, 120);
        source.rows = 5; [t reloadData]; [t layoutIfNeeded];
        CHECK(!f.superview && [t footerViewForSection:0].frame.origin.y == 232, "shortened section releases its old floating footer");
        CHECK([t footerViewForSection:1].frame.origin.y == 308, "next footer waits below the incoming section header");

        CGFloat y = [t rectForRowAtIndexPath:other].origin.y;
        source.replacementRows = 65;
        [t reloadData];
        CHECK([t numberOfRowsInSection:0] == 65 && [t rectForRowAtIndexPath:other].origin.y == y + 60 * 40,
              "a nested reload during row counting keeps the new rows and moves the next section");

        CGFloat next = [t rectForSection:1].origin.y;
        [t setEditing:YES animated:NO]; [t layoutIfNeeded];
        NSIndexPath *tail = [NSIndexPath indexPathForRow:64 inSection:0];
        CGFloat top = 52 + 64 * 40;
        CHECK([t rectForSection:1].origin.y == next + 20 && [t rectForRowAtIndexPath:tail].origin.y == top &&
              [[t indexPathForRowAtPoint:CGPointMake(10, top)] isEqual:tail],
              "a taller editing header moves the last fixed row, its hit target and the next section");
    }
}

/* counts how often it is laid out anew */
@interface Laid : UIButton @property (nonatomic) int changes; @end
@implementation Laid
- (void)setNeedsLayout { _changes++; [super setNeedsLayout]; }
@end
/* the image is red, the title blue */
static void sides(UIButton *b, BOOL imageFirst, const char *what) {
    span image = columns(b, 0), title = columns(b, 2);
    CHECK(image.to >= image.from && title.to >= title.from && (imageFirst ? image.to < title.from : title.to < image.from),
          "%s: the image is on the %s (image %d-%d, title %d-%d)", what, imageFirst ? "left" : "right", image.from, image.to, title.from, title.to);
}
static void buttons(void) {
    const UISemanticContentAttribute ltr = UISemanticContentAttributeForceLeftToRight, rtl = UISemanticContentAttributeForceRightToLeft;
    UIButton *b = [UIButton buttonWithType:UIButtonTypeCustom];
    b.frame = CGRectMake(0, 0, 200, 44);
    [b setImage:red_square(16) forState:UIControlStateNormal]; [b setTitle:@"Title" forState:UIControlStateNormal]; [b setTitleColor:UIColor.blueColor forState:UIControlStateNormal];
    b.semanticContentAttribute = ltr; sides(b, YES, "plain, left to right");
    span centre = columns(b, 0);
    b.semanticContentAttribute = rtl; sides(b, NO, "plain, right to left");
    CHECK(centre.from > 40 && columns(b, 2).from > 40, "both are centred");
    b.contentHorizontalAlignment = UIControlContentHorizontalAlignmentLeading;
    CHECK(columns(b, 0).to >= 198, "leading is the right edge from right to left (%d)", columns(b, 0).to);
    b.contentHorizontalAlignment = UIControlContentHorizontalAlignmentLeft; b.semanticContentAttribute = ltr;
    CHECK(columns(b, 0).from <= 1, "content aligned left starts at the edge (%d)", columns(b, 0).from);
    b.contentHorizontalAlignment = UIControlContentHorizontalAlignmentTrailing;
    CHECK(columns(b, 2).to >= 196, "trailing content ends at the other (%d)", columns(b, 2).to);
    [b setImage:nil forState:UIControlStateNormal]; b.semanticContentAttribute = rtl;
    CHECK(columns(b, 2).from <= 3, "a title alone is aligned the same way (%d)", columns(b, 2).from);

    Laid *moved = [Laid buttonWithType:UIButtonTypeCustom];
    int was = moved.changes; moved.contentHorizontalAlignment = UIControlContentHorizontalAlignmentLeft;
    CHECK(moved.changes > was, "a new alignment is laid out");

    UIButtonConfiguration *c = [UIButtonConfiguration plainButtonConfiguration];
    c.image = red_square(16); c.title = @"Title"; c.baseForegroundColor = UIColor.blueColor; c.imagePadding = 8;
    c.contentInsets = NSDirectionalEdgeInsetsMake(4, 40, 4, 10);
    b = [UIButton buttonWithConfiguration:c primaryAction:nil];
    CGSize size = b.intrinsicContentSize; b.frame = CGRectMake(0, 0, ceil(size.width), 44);
    b.semanticContentAttribute = ltr; sides(b, YES, "leading image, left to right");
    CHECK(abs(columns(b, 0).from - 40) <= 1, "the leading inset is on the left (%d)", columns(b, 0).from);
    b.semanticContentAttribute = rtl; sides(b, NO, "leading image, right to left");
    CHECK(abs((int)b.bounds.size.width - 1 - columns(b, 0).to - 40) <= 1, "the leading inset is on the right (%d of %d)", columns(b, 0).to, (int)b.bounds.size.width);
    c.imagePlacement = NSDirectionalRectEdgeTrailing; b.configuration = c; sides(b, YES, "trailing image, right to left");
    b.semanticContentAttribute = ltr; sides(b, NO, "trailing image, left to right");

    /* The symbol's line height must not shrink an explicit vertical reservation and clip the title. */
    c.image = [UIImage systemImageNamed:@"star.fill"];
    c.imageColorTransformer = ^UIColor *(UIColor *color) { return UIColor.redColor; };
    c.imageReservation = 68; c.titleLineBreakMode = NSLineBreakByWordWrapping;
    for (int top = 0; top < 2; top++) {
        b.semanticContentAttribute = top ? rtl : ltr;
        c.imagePlacement = top ? NSDirectionalRectEdgeTop : NSDirectionalRectEdgeBottom;
        c.title = top ? @"Save" : @"Save for the next trip"; b.configuration = c;
        CGSize fit = top ? b.intrinsicContentSize : [b sizeThatFits:CGSizeMake(158, CGFLOAT_MAX)];
        b.frame = CGRectMake(0, 0, top ? ceil(fit.width) : 158, ceil(fit.height)); [b layoutIfNeeded];
        CGRect slot = b.imageView.frame;
        CHECK(slot.size.height == 68 && slot.origin.y >= 3 && CGRectGetMaxY(slot) <= b.bounds.size.height - 3 &&
              columns(b, 2).to >= 0, "the reserved symbol fits %s the visible title", top ? "above" : "below");
    }

    /* Tab buttons take their enabled state and accessibility properties from the item. */
    UITabBar *bar = [[UITabBar alloc] initWithFrame:CGRectMake(0, 0, 390, 62)];
    UITabBarItem *home = [[UITabBarItem alloc] initWithTitle:@"Home" image:nil tag:0];
    UITabBarItem *mail = [[UITabBarItem alloc] initWithTitle:@"Mail" image:nil tag:1];
    mail.enabled = NO;
    bar.items = @[home, mail]; bar.selectedItem = home;
    [bar layoutIfNeeded];
    UIControl *button = (UIControl *)[bar hitTest:CGPointMake(280, 24) withEvent:nil];
    CHECK([button isKindOfClass:UIControl.class] && !button.enabled, "a disabled tab stays dimmed");
    if (![button isKindOfClass:UIControl.class]) return;
    NSSet *touches = [NSSet setWithObject:[Tap new]];
    [button touchesBegan:touches withEvent:nil];
    CHECK(!button.tracking && !button.highlighted, "a disabled tab ignores a press");
    mail.enabled = YES; [bar layoutIfNeeded];
    [button touchesBegan:touches withEvent:nil];
    CHECK(button.tracking && button.highlighted, "the same tab tracks once enabled");
    [button touchesCancelled:touches withEvent:nil];
    CHECK(!button.tracking && !button.highlighted && bar.selectedItem == home, "cancelling the press leaves the selection alone");
    mail.accessibilityLabel = @"Messages"; mail.accessibilityValue = @"None unread";
    CHECK([button.accessibilityLabel isEqual:@"Messages"] && [button.accessibilityValue isEqual:@"None unread"],
          "tab item accessibility overrides reach the existing button");

    __block int releases = 0;
    [button addAction:[UIAction actionWithHandler:^(UIAction *a) { releases++; }] forControlEvents:UIControlEventTouchUpInside];
    [button touchesBegan:touches withEvent:nil];
    bar.items = @[home, mail]; [bar layoutIfNeeded];
    CHECK(button.tracking, "refreshing the same items preserves a press");
    UITabBarItem *other = [[UITabBarItem alloc] initWithTitle:@"Other" image:nil tag:2];
    bar.items = @[home, other]; [bar layoutIfNeeded];
    [button touchesEnded:touches withEvent:nil];
    CHECK(!releases && !button.highlighted, "a replacement tab never receives the previous tab's release");
    [button touchesBegan:touches withEvent:nil];
    other.enabled = NO; [bar layoutIfNeeded];
    other.enabled = YES; [bar layoutIfNeeded];
    [button touchesEnded:touches withEvent:nil];
    CHECK(!releases, "re-enabling a tab does not revive its cancelled press");
    [button touchesBegan:touches withEvent:nil];
    [button touchesEnded:touches withEvent:nil];
    CHECK(releases == 1, "a fresh press on the replacement fires once");
}

static UIView *bar_control(UIView *bar, NSString *identifier) {
    for (UIView *v in bar.subviews)
        if ([v.accessibilityIdentifier isEqual:identifier]) return v;
    return nil;
}

static void date_popover(void) {
    UIWindow *window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    UIDatePicker *picker = [[UIDatePicker alloc] initWithFrame:CGRectMake(0, 80, 300, 44)];
    picker.preferredDatePickerStyle = UIDatePickerStyleCompact;
    [window addSubview:picker]; [window layoutIfNeeded];
    UIControl *pill = (UIControl *)bar_control(picker, @"isim-datepicker-date");
    [pill sendActionsForControlEvents:UIControlEventTouchUpInside];
    UIView *popover = bar_control(window, @"isim-datepicker-popover");
    CHECK(popover.userInteractionEnabled, "the compact date opens an interactive calendar");
    picker.datePickerMode = UIDatePickerModeTime;
    CHECK(!popover.superview || !popover.userInteractionEnabled, "switching to time dismisses the old calendar immediately");
}

static void tab_item_replacement(void) {
    UITabBarController *tabs = [UITabBarController new];
    UIViewController *home = [UIViewController new], *mail = [UIViewController new];
    home.title = @"Home"; mail.title = @"Mail";
    tabs.viewControllers = @[home, mail]; tabs.selectedIndex = 1;
    UITabBar *bar = tabs.tabBar;
    bar.frame = CGRectMake(0, 0, 390, 62);
    [bar layoutIfNeeded];

    UITabBarItem *inbox = [[UITabBarItem alloc] initWithTitle:@"Inbox" image:nil tag:1];
    inbox.badgeValue = @"7";
    mail.tabBarItem = inbox;
    [bar layoutIfNeeded];
    CHECK(bar.items.lastObject == inbox && bar.selectedItem == inbox && tabs.selectedViewController == mail,
          "replacing the selected item preserves selection on the second tab");
    UIView *button = bar_control(bar, @"tab-Inbox");
    CHECK([button.accessibilityValue isEqual:@"7"] && (button.accessibilityTraits & UIAccessibilityTraitSelected),
          "the replacement button exposes its new badge and selected state");

    home.tabBarItem = [[UITabBarItem alloc] initWithTitle:@"Start" image:nil tag:0];
    CHECK(bar.items.firstObject == home.tabBarItem && bar.selectedItem == inbox,
          "replacing an unselected item leaves the current selection alone");
    bar.selectedItem = bar.items.firstObject;
    [bar.delegate tabBar:bar didSelectItem:bar.selectedItem];
    CHECK(tabs.selectedViewController == home, "the new item still selects its owning controller");
    home.tabBarItem = nil;
    CHECK(bar.items.firstObject == home.tabBarItem && bar.selectedItem == home.tabBarItem && [home.tabBarItem.title isEqual:@"Home"],
          "resetting the selected item restores the controller's default title");

    UIViewController *fifth = [UIViewController new], *last = [UIViewController new];
    fifth.title = @"Fifth"; last.title = @"Last";
    tabs.viewControllers = @[home, mail, [UIViewController new], [UIViewController new], fifth, last];
    UINavigationController *more = tabs.moreNavigationController;
    if (UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPhone) {
        tabs.selectedViewController = more;
        UITableView *list = (UITableView *)more.viewControllers.firstObject.view;
        NSIndexPath *first = [NSIndexPath indexPathForRow:0 inSection:0];
        [list layoutIfNeeded];
        CHECK([[list cellForRowAtIndexPath:first].textLabel.text isEqual:@"Fifth"], "the fifth controller is the first row under More");
        fifth.tabBarItem = [[UITabBarItem alloc] initWithTitle:@"Five" image:nil tag:5];
        [list layoutIfNeeded];
        CHECK(bar.items.lastObject == more.tabBarItem && bar.selectedItem == more.tabBarItem,
              "replacing an overflow item preserves More and its selection");
        CHECK([[list cellForRowAtIndexPath:first].textLabel.text isEqual:@"Five"], "the visible More row uses the replacement title");
        more.tabBarItem = [[UITabBarItem alloc] initWithTitle:@"Others" image:nil tag:0];
        CHECK(bar.items.lastObject == more.tabBarItem && bar.selectedItem == more.tabBarItem,
              "replacing the More button preserves its selection");
        tabs.selectedIndex = 4;
        fifth.tabBarItem = [[UITabBarItem alloc] initWithTitle:@"Selected" image:nil tag:5];
        [more popToRootViewControllerAnimated:NO];
        [list layoutIfNeeded];
        CHECK([[list cellForRowAtIndexPath:first].textLabel.text isEqual:@"Selected"], "the More row updates during an overflow selection");
    }
}

static void display_ink(void) {
    UIImageView *v = [[UIImageView alloc] initWithFrame:CGRectMake(0, 0, 48, 48)];
    v.tintColor = [UIColor.redColor colorWithAlphaComponent:.8];
    for (int style = 0; style < 3; style++) {
        UIImageSymbolConfiguration *config = [UIImageSymbolConfiguration configurationWithPointSize:32];
        if (style == 1) config = [config configurationByApplyingConfiguration:[UIImageSymbolConfiguration configurationPreferringMonochrome]];
        if (style == 2) config = [config configurationByApplyingConfiguration:
            [UIImageSymbolConfiguration configurationWithPaletteColors:@[UIColor.blueColor, UIColor.greenColor]]];
        v.image = [UIImage systemImageNamed:@"iphone" withConfiguration:config];
        CGContextRef c = bitmap(v, 2);
        const unsigned char *center = (const unsigned char *)CGBitmapContextGetData(c) + (48 * 96 + 48) * 4;
        if (style == 0) CHECK(abs(center[3] - 51) <= 1, "default display scales the tint alpha once");
        if (style == 1) CHECK(center[3] == 0, "monochrome device retains a transparent window");
        if (style == 2) CHECK(center[1] > 245 && center[3] == 255, "a supplied palette replaces the display tint");
        CGContextRelease(c);
    }
}
@interface UIImage (SymbolAssetTest)
- (BOOL)_isim_hasDesignSymbol;
@end

/* A design glyph has three weather layers where the single-layer
   fallback has only the tint. Exercise both appearances in either case. */
static void weather_inks(UIImageView *v) {
    CGContextRef c = bitmap(v, 3);
    const unsigned char *px = CGBitmapContextGetData(c);
    size_t count = CGBitmapContextGetWidth(c) * CGBitmapContextGetHeight(c);
    int white = 0, yellow = 0, cyan = 0;
    for (size_t i = 0; i < count; i++) {
        const unsigned char *p = px + 4 * i;
        if (p[3] < 220) continue;
        if (p[0] > 200 && p[1] > 200 && p[2] > 200) white++;
        if (p[0] > 200 && p[1] > 120 && p[2] < 60) yellow++;
        if (p[0] < 130 && p[1] > 100 && p[2] > 180) cyan++;
    }
    CHECK(white > 100 && yellow > 100 && cyan > 100, "a multicolour weather glyph draws cloud, sun and bolt (%d, %d, %d)", white, yellow, cyan);
    CGContextRelease(c);
}

@interface UIView (MaterialSymbolTest)
- (void)_isim_setVisualEffect:(const double *)spec;
@end

/* Reuse an image view without resetting its visual effect. Material ink
   maps to red on this page. An explicitly coloured mark stays blue. */
static void material_symbol_reuse(void) {
    UIView *page = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 56, 56)];
    page.backgroundColor = UIColor.blackColor;
    UIImageView *image = [[UIImageView alloc] initWithFrame:page.bounds];
    image.contentMode = UIViewContentModeCenter;
    image.tintColor = [UIColor.blueColor colorWithAlphaComponent:.6];
    [page addSubview:image];
    UIImageSymbolConfiguration *base = [UIImageSymbolConfiguration configurationWithPointSize:32];
    UIImageSymbolConfiguration *palette = [UIImageSymbolConfiguration configurationWithPaletteColors:
        @[UIColor.blueColor, UIColor.greenColor]];
    UIImage *plain = [UIImage systemImageNamed:@"plus.circle" withConfiguration:base];
    UIImage *layered = [plain imageByApplyingSymbolConfiguration:palette];
    double effect[32] = { 0 };
    effect[4] = 1; effect[18] = 1 / .6; effect[29] = 2;
    image.image = layered;
    [image _isim_setVisualEffect:effect];
    CHECK(columns(page, 2).to >= 0 && columns(page, 0).to < 0, "explicit palette survives material tint");
    image.image = plain;
    CHECK(columns(page, 0).to >= 0 && columns(page, 2).to < 0, "reused template restores its configured material");
    [image _isim_setVisualEffect:effect];
    image.highlightedImage = layered;
    image.highlighted = YES;
    CHECK(columns(page, 2).to >= 0 && columns(page, 0).to < 0, "highlighted palette suppresses material");
    image.highlighted = NO;
    CHECK(columns(page, 0).to >= 0, "unhighlighting restores template tint");
    image.preferredSymbolConfiguration = palette;
    CHECK(columns(page, 2).to >= 0 && columns(page, 0).to < 0, "preferred palette is resolved when drawing");
    image.preferredSymbolConfiguration = nil;
    CHECK(columns(page, 0).to >= 0, "clearing the palette restores material");
    [image _isim_setVisualEffect:NULL];
    CHECK(columns(page, 2).to >= 0 && columns(page, 0).to < 0, "removing the material restores the original tint");
}

/* The badge draws outside the text advance. Reconfiguring a copy
   recomputes the alignment inset without changing the source. */
static void symbol_alignment_insets(void) {
    UIImageSymbolConfiguration *style = [UIImageSymbolConfiguration configurationWithPointSize:23.75
        weight:UIImageSymbolWeightMedium];
    UIImage *badge = [UIImage systemImageNamed:@"folder.badge.plus" withConfiguration:style];
    CHECK(badge != nil, "folder badge exists");
    UIEdgeInsets edges = badge.alignmentRectInsets;
    CHECK(edges.left == 0 && edges.right > 0 && edges.right < badge.size.width / 2,
          "the folder badge overhangs only on the right (%g, %g)", edges.left, edges.right);
    CGFloat px = badge.scale;
    CHECK(fabs(round(edges.right * px) - edges.right * px) < .0001,
          "a badge overhang covers whole columns at its native scale");
    UIImage *copy = [badge imageWithRenderingMode:UIImageRenderingModeAlwaysOriginal];
    CHECK(copy.alignmentRectInsets.right == edges.right && copy.size.width == badge.size.width,
          "a rendering-mode copy preserves the overhang");
    UIImageSymbolConfiguration *larger = [UIImageSymbolConfiguration configurationWithPointSize:41.5];
    UIImage *big = [copy imageByApplyingSymbolConfiguration:larger];
    CHECK(big.alignmentRectInsets.right > edges.right && badge.alignmentRectInsets.right == edges.right,
          "changing point size recomputes the copy's alignment independently");
    UIImage *plain = [UIImage systemImageNamed:@"folder" withConfiguration:style];
    CHECK(plain && plain.alignmentRectInsets.left == 0 && plain.alignmentRectInsets.right == 0,
          "the unbadged icon fits its advance");
}

static void symbol_colors(void) {
    UIImageView *v = [[UIImageView alloc] initWithFrame:CGRectMake(0, 0, 48, 48)];
    UIColor *dynamic = [UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *traits) {
        return traits.userInterfaceStyle == UIUserInterfaceStyleDark ? UIColor.blueColor : UIColor.redColor;
    }];
    v.tintColor = dynamic;
    v.image = [UIImage systemImageNamed:@"cloud.sun.bolt" withConfiguration:[UIImageSymbolConfiguration configurationPreferringMulticolor]];
    BOOL artwork = NO;
    if (@available(iOS 26.0, *)) artwork = [v.image respondsToSelector:@selector(_isim_hasDesignSymbol)] && [v.image _isim_hasDesignSymbol];
    v.overrideUserInterfaceStyle = UIUserInterfaceStyleLight;
    if (artwork) weather_inks(v);
    else CHECK(columns(v, 0).to >= 0, "a single-layer weather fallback keeps the foreground");
    v.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    if (artwork) weather_inks(v);
    else CHECK(columns(v, 2).to >= 0, "the fallback follows the current tint");
    if (@available(iOS 26.0, *)) {
        display_ink();
        material_symbol_reuse();
        if (artwork) symbol_alignment_insets();
        UIImageSymbolConfiguration *palette = [UIImageSymbolConfiguration configurationWithPaletteColors:
            @[UIColor.blackColor, UIColor.blackColor, dynamic]];
        v.tintColor = UIColor.blackColor;
        v.image = [UIImage systemImageNamed:@"cloud.sun.rain.fill" withConfiguration:palette];
        CHECK(columns(v, 2).to >= 0 && columns(v, 0).to < 0, "the third ink resolves in dark appearance");
        v.overrideUserInterfaceStyle = UIUserInterfaceStyleLight;
        CHECK(columns(v, 0).to >= 0 && columns(v, 2).to < 0, "the same third ink resolves again in light appearance");

        UIImageSymbolConfiguration *hierarchy = [UIImageSymbolConfiguration configurationWithHierarchicalColor:
            [UIColor.blueColor colorWithAlphaComponent:.5]];
        for (int filled = 0; filled <= 1; filled++) {
            NSString *name = filled ? @"exclamationmark.triangle.fill" : @"exclamationmark.triangle";
            v.image = [UIImage systemImageNamed:name withConfiguration:hierarchy];
            CGContextRef c = bitmap(v, 2);
            const unsigned char *px = CGBitmapContextGetData(c);
            int expected = filled ? 32 : 64;  /* 25% or 50% of the caller's half-alpha tint */
            size_t count = CGBitmapContextGetWidth(c) * CGBitmapContextGetHeight(c);
            int matches = 0;
            for (size_t i = 0; i < count; i++)
                if (abs(px[i * 4 + 3] - expected) <= 1) matches++;
            CHECK(matches > 100, "%s enclosure retains the tint alpha at its style level (%d pixels)", name.UTF8String, matches);
            CGContextRelease(c);
        }
    }
}

/* A clipped repaint through a stationary magnified image must reproduce
   the same samples as the original full pass. */
static void image_repaint(void) {
    UIGraphicsBeginImageContextWithOptions(CGSizeMake(80, 8), NO, 1);
    for (int i = 0; i < 20; i++) {
        [(i & 1 ? UIColor.redColor : UIColor.blueColor) setFill];
        UIRectFill(CGRectMake(i * 4, 0, 4, 8));
    }
    UIImageView *image = [[UIImageView alloc] initWithImage:UIGraphicsGetImageFromCurrentImageContext()];
    UIGraphicsEndImageContext();
    UIView *v = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 320, 32)];
    image.frame = CGRectMake(11, 0, 296, 32);
    [v addSubview:image];
    for (int k = 1; k <= 3; k++) {
        CGContextRef full = bitmap(v, k), clipped = bitmap(v, k);
        CGContextClipToRect(clipped, CGRectMake(68, 5, 117, 20));
        [v.layer renderInContext:clipped];
        size_t bytes = CGBitmapContextGetHeight(full) * CGBitmapContextGetBytesPerRow(full);
        CHECK(!memcmp(CGBitmapContextGetData(full), CGBitmapContextGetData(clipped), bytes),
              "scaled image survives a partial repaint at %dx", k);
        CGContextRelease(clipped);
        CGContextRelease(full);
    }
    /* A fractional origin and translucent layer shift the group clip.
       Replace an animation and repaint its first frame over opaque white. */
    v.backgroundColor = UIColor.whiteColor;
    image.frame = CGRectMake(11.125, 0, 203, 32);
    image.layer.opacity = .57;
    UIImage *stripes = image.image, *other = solid_square(8, 1, UIColor.greenColor);
    CGContextRef reference = bitmap(v, 2);
    image.image = [UIImage animatedImageWithImages:@[other, stripes] duration:600];
    image.image = [UIImage animatedImageWithImages:@[stripes, other] duration:600];
    CGContextRef partial = bitmap(v, 2);
    size_t size = CGBitmapContextGetHeight(reference) * CGBitmapContextGetBytesPerRow(reference);
    CHECK(image.isAnimating && !memcmp(CGBitmapContextGetData(reference), CGBitmapContextGetData(partial), size),
          "replacement animation starts with the new first frame");
    CGContextClipToRect(partial, CGRectMake(68, 5, 117, 20));
    [v.layer renderInContext:partial];
    CHECK(!memcmp(CGBitmapContextGetData(reference), CGBitmapContextGetData(partial), size),
          "fractional image under layer opacity survives partial repaint");
    image.image = stripes;
    CHECK(!image.isAnimating, "replacing an animated image with a still stops playback");
    CGContextRelease(partial);
    CGContextRelease(reference);
}

static void image_slices(void) {
    /* A constant translucent source exposes both seams and overdraw. Keep a clear
       margin around the requested rect so escaping caps are visible too. */
    UIImage *base = solid_square(9, 2, [UIColor.redColor colorWithAlphaComponent:.5]);
    const struct { CGFloat cap; int side; } cases[] = {
        { 3.5, 14 }, { 3.5, 2 }, { .25, 14 }, { 4.5, 14 }, { 3.5, 0 }
    };
    for (int tile = 0; tile <= 1; tile++) {
        for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
            CGFloat cap = cases[i].cap;
            int side = cases[i].side;
            UIImage *image = [base resizableImageWithCapInsets:UIEdgeInsetsMake(cap, cap, cap, cap)
                resizingMode:tile ? UIImageResizingModeTile : UIImageResizingModeStretch];
            CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
            CGContextRef c = CGBitmapContextCreate(NULL, 72, 72, 8, 288, rgb, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
            CGColorSpaceRelease(rgb);
            CGContextTranslateCTM(c, 0, 72);
            CGContextScaleCTM(c, 3, -3);
            UIGraphicsPushContext(c);
            [image drawInRect:CGRectMake(5, 5, side, side)];
            UIGraphicsPopContext();
            const unsigned char *px = CGBitmapContextGetData(c);
            int errors = 0;
            for (int y = 0; y < 72; y++) for (int x = 0; x < 72; x++) {
                BOOL inside = x >= 15 && x < 15 + side * 3 && y >= 15 && y < 15 + side * 3;
                int alpha = px[4 * (72 * y + x) + 3];
                errors += inside ? abs(alpha - 128) > 1 : alpha != 0;
            }
            CHECK(!errors, "%s 2x image at 3x with %.2fpt caps in %dpt square (%d alpha errors)",
                  tile ? "tiled" : "stretched", cap, side, errors);
            CGContextRelease(c);
        }
    }

    /* Crop a stripe with distinct ends and a two-pixel repeating middle.
       A quarter turn plus reflection maps the stored x axis to increasing y. */
    UIGraphicsBeginImageContextWithOptions(CGSizeMake(7, 4), NO, 1);
    [UIColor.redColor setFill];
    UIRectFill(CGRectMake(1, 1, 1, 2));
    UIRectFill(CGRectMake(3, 1, 1, 2));
    [[UIColor.redColor colorWithAlphaComponent:.5] setFill];
    UIRectFill(CGRectMake(2, 1, 1, 2));
    UIRectFill(CGRectMake(4, 1, 2, 2));
    UIImage *stripe = UIGraphicsGetImageFromCurrentImageContext();
    UIGraphicsEndImageContext();
    CGImageRef crop = CGImageCreateWithImageInRect(stripe.CGImage, CGRectMake(1, 1, 5, 2));
    UIImage *turned = [UIImage imageWithCGImage:crop scale:1 orientation:UIImageOrientationRightMirrored];
    UIImage *reversed = [UIImage imageWithCGImage:crop scale:1 orientation:UIImageOrientationLeft];
    CGImageRelease(crop);
    for (int tiled = 0; tiled <= 1; tiled++) {
        UIEdgeInsets caps = UIEdgeInsetsMake(0, tiled ? 1 : .5, 0, tiled ? 2 : 1.5);
        UIImage *image = [(tiled ? turned : reversed) resizableImageWithCapInsets:caps resizingMode:UIImageResizingModeTile];
        if (tiled) image = [image imageWithTintColor:UIColor.blueColor];
        CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
        CGContextRef c = CGBitmapContextCreate(NULL, 4, 10, 8, 16, rgb, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
        CGColorSpaceRelease(rgb);
        CGContextTranslateCTM(c, 0, 10); CGContextScaleCTM(c, 1, -1);
        UIGraphicsPushContext(c);
        [UIColor.whiteColor setFill]; UIRectFill(CGRectMake(0, 0, 4, 10));
        int height = tiled ? 8 : 5;
        [image drawInRect:CGRectMake(1, 1, 2, height) blendMode:kCGBlendModeCopy alpha:1];
        UIGraphicsPopContext();
        const unsigned char *px = CGBitmapContextGetData(c);
        int errors = 0;
        for (int y = 0; y < 10; y++) for (int x = 0; x < 4; x++) {
            const unsigned char *p = px + 4 * (y * 4 + x);
            if (!y || y > height || !x || x == 3) errors += p[3] != 255 || p[1] != 255;
            else {
                int row = tiled ? y : height + 1 - y;
                int a = row >= height - 1 || !(row % 2) ? 128 : 255;
                errors += abs(p[3] - a) > 1 || abs(p[tiled ? 2 : 0] - a) > 1 || p[tiled ? 0 : 2] != 0;
            }
        }
        CHECK(!errors, "rotated crop %s (%d errors)", tiled ? "tinted partial tiles" : "natural size", errors);
        CGContextRelease(c);
    }
}

static void directions(void) {
    UIImageView *v = [[UIImageView alloc] initWithFrame:CGRectMake(0, 0, 40, 40)];
    v.tintColor = UIColor.redColor;
    v.image = [UIImage systemImageNamed:@"chevron.forward"];
    v.semanticContentAttribute = UISemanticContentAttributeForceLeftToRight;
    CHECK(columns(v, 0).middle > 20, "forward points right in a left-to-right view");
    v.semanticContentAttribute = UISemanticContentAttributeForceRightToLeft;
    int tip = columns(v, 0).middle;
    CHECK(tip >= 0 && tip < 20, "the same image points left in a right-to-left view");
    v.image = [UIImage systemImageNamed:@"chevron.right"];
    CHECK(columns(v, 0).middle > 20, "right still points right");

    /* A red leading cap and a stretchable transparent centre. */
    UIGraphicsBeginImageContextWithOptions(CGSizeMake(12, 8), NO, 1);
    [UIColor.redColor setFill]; UIRectFill(CGRectMake(0, 0, 4, 8));
    UIImage *strip = UIGraphicsGetImageFromCurrentImageContext();
    UIGraphicsEndImageContext();
    UIImage *stretch = [strip resizableImageWithCapInsets:UIEdgeInsetsMake(0, 4, 0, 4) resizingMode:UIImageResizingModeStretch];
    v.image = [stretch imageFlippedForRightToLeftLayoutDirection];
    span right = columns(v, 0);
    CHECK(right.from == 36 && right.to == 39, "the mirrored cap stays four points wide on the right");
    v.semanticContentAttribute = UISemanticContentAttributeForceLeftToRight;
    span left = columns(v, 0);
    CHECK(left.from == 0 && left.to == 3, "the unmirrored cap stays four points wide on the left");

    UIImageAsset *asset = [UIImageAsset new];
    UITraitCollection *light = [UITraitCollection traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleLight];
    [asset registerImage:red_square(12) withTraitCollection:light];
    [asset registerImage:strip withTraitCollection:[UITraitCollection traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleDark]];
    v.image = [[asset imageWithTraitCollection:light] imageFlippedForRightToLeftLayoutDirection];
    v.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    v.semanticContentAttribute = UISemanticContentAttributeForceRightToLeft;
    right = columns(v, 0);
    CHECK(right.from > 20 && right.to == 39, "the dark variant keeps the image's RTL setting");

    UINavigationBar *bar = [[UINavigationBar alloc] initWithFrame:CGRectMake(0, 0, 320, 44)];
    [bar.standardAppearance setBackIndicatorImage:[strip imageFlippedForRightToLeftLayoutDirection] transitionMaskImage:nil];
    UINavigationItem *root = [UINavigationItem new], *detail = [UINavigationItem new];
    root.title = @"Root";
    root.backButtonTitle = @"Home";
    detail.backButtonTitle = @"Next";
    UIBarButtonItem *custom = [[UIBarButtonItem alloc] initWithTitle:@"List" style:UIBarButtonItemStylePlain target:nil action:NULL];
    bar.items = @[root, detail];
    bar.semanticContentAttribute = UISemanticContentAttributeForceLeftToRight;
    [bar layoutIfNeeded];
    UIView *back = bar_control(bar, @"nav-back");
    CHECK(back != nil, "the bar has a back button");
    if (!back) return;
    CHECK([back.accessibilityLabel isEqual:@"Home"], "the back title comes from the previous item");
    CGFloat inset = CGRectGetMinX(back.frame);
    left = columns(back, 0);
    bar.semanticContentAttribute = UISemanticContentAttributeForceRightToLeft;
    [bar layoutIfNeeded];
    CHECK(fabs(CGRectGetMaxX(back.frame) + inset - bar.bounds.size.width) < .01,
          "the bar moves its back button to the right");
    if (@available(iOS 26.0, *)) {  /* the glass bar draws its own chevron */
        CHECK(back.effectiveUserInterfaceLayoutDirection == UIUserInterfaceLayoutDirectionRightToLeft,
              "the glass chevron follows the direction of the bar");
    } else {
        right = columns(back, 0);
        CHECK(left.to >= 0 && right.to >= 0 && fabs(left.from + right.to + 1 - back.bounds.size.width) <= 1,
              "the directional back indicator flips only once");
    }
    detail.backAction = [UIAction actionWithTitle:@"Close" image:nil identifier:nil handler:^(UIAction *action) {}];
    [bar layoutIfNeeded];
    CHECK([back.accessibilityLabel isEqual:@"Home"], "replacing the tap action leaves the back title alone");
    detail.backAction = nil;
    detail.backButtonTitle = nil;
    detail.backButtonDisplayMode = UINavigationItemBackButtonDisplayModeMinimal;
    root.backButtonTitle = nil;
    [bar layoutIfNeeded];
    CHECK([back.accessibilityLabel isEqual:@"Root"], "the previous title is the fallback even if the top item requests minimal");
    detail.backButtonDisplayMode = UINavigationItemBackButtonDisplayModeDefault;
    root.backButtonTitle = @"Home";
    [bar layoutIfNeeded];
    root.backBarButtonItem = custom;
    [bar layoutIfNeeded];
    CHECK([back.accessibilityLabel isEqual:@"List"], "replacing the back item overrides its fallback title");
    root.backButtonDisplayMode = UINavigationItemBackButtonDisplayModeGeneric;
    [bar layoutIfNeeded];
    CHECK([back.accessibilityLabel isEqual:@"List"], "generic mode keeps an explicit back item title");
    root.backBarButtonItem = nil;
    [bar layoutIfNeeded];
    CHECK([back.accessibilityLabel isEqual:@"Back"], "removing the custom item restores the generic title");
    detail.leftBarButtonItem = custom;
    [bar layoutIfNeeded];
    CHECK(back.hidden, "a leading item replaces the back button");
    detail.leftItemsSupplementBackButton = YES;
    [bar layoutIfNeeded];
    CHECK(!back.hidden, "a change to supplement mode restores the back button");
}

static void text_field_updates(void) {
    UITextField *field = [[UITextField alloc] initWithFrame:CGRectMake(0, 0, 186, 40)];
    field.attributedPlaceholder = [[NSAttributedString alloc] initWithString:@"First" attributes:@{ NSForegroundColorAttributeName: UIColor.redColor }];
    field.placeholder = @"Second";
    CHECK([field.attributedPlaceholder.string isEqual:@"Second"] && columns(field, 0).to < 0,
          "a plain placeholder replaces both the old text and its colour");
    field.placeholder = nil;
    CHECK(field.attributedPlaceholder == nil, "clearing the placeholder removes both representations");
    field.rightView = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 32, 20)];
    field.rightViewMode = UITextFieldViewModeAlways;
    field.text = @"A";
    [field layoutIfNeeded];
    CHECK(field.rightView.superview == field, "the trailing accessory is visible initially");
    field.clearButtonMode = UITextFieldViewModeAlways;
    [field layoutIfNeeded];
    CHECK(!field.rightView.superview, "changing only the clear mode hides the trailing accessory");
    field.clearButtonMode = UITextFieldViewModeNever;
    [field layoutIfNeeded];
    CHECK(field.rightView.superview == field, "and changing it back restores the accessory");
}

/* Centre and align a placeholder exactly like a standalone label with the same
   text box. A rounded line width is insufficient to place individual glyphs. */
API_AVAILABLE(ios(26.0))
static void placeholder_alignment(void) {
    int scale = (int)UIScreen.mainScreen.scale;
    for (int right = 0; right <= 1; right++) for (int width = 179; width <= 180; width++) {
        CGRect frame = CGRectMake(0, 0, width, 40);
        UITextField *field = [[UITextField alloc] initWithFrame:frame];
        UILabel *label = [[UILabel alloc] initWithFrame:frame];
        label.text = @"Copper tiles";
        label.font = field.font;
        label.textAlignment = field.textAlignment = right ? NSTextAlignmentRight : NSTextAlignmentCenter;
        label.textColor = UIColor.redColor;
        field.attributedPlaceholder = [[NSAttributedString alloc] initWithString:label.text attributes:@{NSForegroundColorAttributeName:label.textColor}];
        /* The field hosts a one-line label. Give the comparison label its natural
           height so its baseline is not affected by extra vertical space. */
        UIView *container = [[UIView alloc] initWithFrame:frame];
        CGFloat height = [label sizeThatFits:frame.size].height;
        label.frame = CGRectMake(0, round((frame.size.height - height) * scale / 2) / scale, width, height);
        [container addSubview:label];
        CGContextRef a = bitmap(field, scale), b = bitmap(container, scale);
        size_t size = CGBitmapContextGetHeight(a) * CGBitmapContextGetBytesPerRow(a);
        const unsigned char *pa = CGBitmapContextGetData(a), *pb = CGBitmapContextGetData(b);
        int ink = 0, different = 0;
        for (size_t k = 3; k < size; k += 4) {
            ink += pb[k] > 50;
            different += abs(pa[k] - pb[k]) > 1;
        }
        CHECK(ink > 0 && !different, "the %s placeholder matches a label at width %d (%d differing pixels)",
              right ? "trailing" : "centred", width, different);
        CGContextRelease(a); CGContextRelease(b);
    }
}

/* The same text field can belong to a search bar or be used independently.
   Icon adjustments move its artwork without consuming more room for text. */
static void search_icons(void) {
    UISearchBar *bar = [[UISearchBar alloc] initWithFrame:CGRectMake(0, 0, 292, 64)];
    UISearchTextField *field = bar.searchTextField;
    field.clearButtonMode = UITextFieldViewModeAlways;
    bar.showsBookmarkButton = YES;
    [bar layoutIfNeeded];
    CGFloat reserved = [field textRectForBounds:field.bounds].size.width;
    UIView *bookmark = bar_control(bar, @"search-bookmark");
    CHECK(bookmark != nil, "an empty bar has its bookmark");
    BOOL appRTL = bar.effectiveUserInterfaceLayoutDirection == UIUserInterfaceLayoutDirectionRightToLeft;
    bar.semanticContentAttribute = appRTL ? UISemanticContentAttributeForceLeftToRight : UISemanticContentAttributeForceRightToLeft;
    bar.showsCancelButton = YES;
    [bar layoutIfNeeded];
    UIView *cancel = bar_control(bar, @"search-cancel");
    CHECK(cancel && !cancel.hidden && cancel.effectiveUserInterfaceLayoutDirection == bar.effectiveUserInterfaceLayoutDirection,
          "the cancel button resolves its directional insets with the bar");
    bar.semanticContentAttribute = UISemanticContentAttributeUnspecified;
    bar.showsCancelButton = NO;
    [bar setImage:red_square(10) forSearchBarIcon:UISearchBarIconSearch state:UIControlStateNormal];
    [bar layoutIfNeeded];
    span lens = columns(field, 0);
    CGFloat mid = CGRectGetMidX(field.bounds);
    CGFloat bookmarkX = CGRectGetMidX(bookmark.frame) - CGRectGetMinX(field.frame);
    CHECK(lens.to >= lens.from && (appRTL ? lens.from > mid && bookmarkX < mid : lens.to < mid && bookmarkX > mid),
          "resetting the bar direction returns the magnifier to the leading side, away from the bookmark");
    [bar setImage:nil forSearchBarIcon:UISearchBarIconSearch state:UIControlStateNormal];
    field.text = @"Ink";
    [bar layoutIfNeeded];
    CHECK(!bookmark.superview, "setting the field text programmatically withdraws the bookmark");
    for (int rtl = 0; rtl <= 1; rtl++) {
        bar.semanticContentAttribute = rtl ? UISemanticContentAttributeForceRightToLeft : UISemanticContentAttributeForceLeftToRight;
        [bar layoutIfNeeded];
        for (int clear = 0; clear <= 1; clear++) {
            UISearchBarIcon icon = clear ? UISearchBarIconClear : UISearchBarIconSearch;
            [bar setImage:red_square(10) forSearchBarIcon:icon state:UIControlStateNormal];
            [bar setPositionAdjustment:UIOffsetZero forSearchBarIcon:icon];
            [bar layoutIfNeeded];
            CGRect before = [field textRectForBounds:field.bounds];
            span first = columns(field, 0);
            BOOL left = (rtl == clear);
            CHECK(first.to >= first.from && (left ? first.to < 60 : first.from > field.bounds.size.width - 60),
                  "the custom %s icon is at the %s", clear ? "clear" : "search", left ? "left" : "right");
            [bar setPositionAdjustment:UIOffsetMake(4, 0) forSearchBarIcon:icon];
            [bar layoutIfNeeded];
            span moved = columns(field, 0);
            CHECK(moved.from == first.from + 4 && moved.to == first.to + 4 &&
                  CGRectEqualToRect(before, [field textRectForBounds:field.bounds]),
                  "adjusting the %s moves only its image (rtl %d)", clear ? "clear button" : "magnifier", rtl);
            [bar setImage:nil forSearchBarIcon:icon state:UIControlStateNormal];
            [bar setPositionAdjustment:UIOffsetZero forSearchBarIcon:icon];
        }
    }
    bar.text = @"";
    [bar layoutIfNeeded];
    CHECK(bookmark.superview == bar, "clearing the search shows the bookmark again");
    bar.showsBookmarkButton = NO;
    [bar layoutIfNeeded];
    CHECK(!bookmark.superview && [field textRectForBounds:field.bounds].size.width > reserved,
          "hiding the bookmark also gives its width back to the text");
    bar.semanticContentAttribute = UISemanticContentAttributeForceRightToLeft;
    field.semanticContentAttribute = UISemanticContentAttributeForceLeftToRight;
    [bar setNeedsLayout];
    [bar layoutIfNeeded];
    CHECK(field.effectiveUserInterfaceLayoutDirection == UIUserInterfaceLayoutDirectionLeftToRight,
          "layout preserves the field's own direction inside a right-to-left bar");
}

/* A token is foreground content before any text is typed. Its translucent
   background and white lettering should composite identically with text. */
static void search_tokens(void) {
    UISearchBar *bar = [[UISearchBar alloc] initWithFrame:CGRectMake(0, 0, 292, 64)];
    bar.searchBarStyle = UISearchBarStyleMinimal;
    UISearchTextField *field = bar.searchTextField;
    field.tokenBackgroundColor = [UIColor colorWithRed:1 green:0 blue:0 alpha:.65];
    UISearchToken *token = [UISearchToken tokenWithIcon:nil text:@"Lake"];
    int scale = (int)UIScreen.mainScreen.scale;
    for (int rtl = 0; rtl <= 1; rtl++) {
        bar.semanticContentAttribute = rtl ? UISemanticContentAttributeForceRightToLeft : UISemanticContentAttributeForceLeftToRight;
        [bar layoutIfNeeded];
        CGRect original = [field textRectForBounds:field.bounds];
        CGContextRef empty = bitmap(field, scale);
        [field insertToken:token atIndex:0];
        [bar layoutIfNeeded];
        CHECK(!field.text.length && [field.accessibilityValue isEqual:@"Lake"] &&
              [field textRectForBounds:field.bounds].size.width < original.size.width,
              "token without text reserves space and announces its title (rtl %d)", rtl);
        CGContextRef only = bitmap(field, scale);
        bar.text = @"Z";
        [bar layoutIfNeeded];
        CGContextRef typed = bitmap(field, scale);
        size_t size = CGBitmapContextGetHeight(only) * CGBitmapContextGetBytesPerRow(only);
        const unsigned char *a = CGBitmapContextGetData(only), *b = CGBitmapContextGetData(typed);
        int ink = 0, different = 0;
        for (size_t k = 0; k < size; k += 4) {
            if (a[k] <= a[k + 1] + 60 || a[k] <= a[k + 2] + 60) continue;
            ink++;
            different += memcmp(a + k, b + k, 4) != 0;
        }
        CHECK(ink > 100 * scale * scale && !different, "token ink unchanged by typing (rtl %d, %d of %d px differ)", rtl, different, ink);
        bar.text = @"";
        [bar layoutIfNeeded];
        CGContextRef cleared = bitmap(field, scale);
        CHECK(!memcmp(a, CGBitmapContextGetData(cleared), size), "clearing text leaves the token intact (rtl %d)", rtl);
        [field removeTokenAtIndex:0];
        [bar layoutIfNeeded];
        CGContextRef reuse = bitmap(field, scale);
        CHECK(!field.accessibilityValue.length && CGRectEqualToRect(original, [field textRectForBounds:field.bounds]) &&
              !memcmp(CGBitmapContextGetData(empty), CGBitmapContextGetData(reuse), size),
              "removing the last token restores the empty field (rtl %d)", rtl);
        CGContextRelease(empty); CGContextRelease(only); CGContextRelease(typed);
        CGContextRelease(cleared); CGContextRelease(reuse);
    }
}

/* The modern control grades its own system title without changing its advance.
   An explicitly supplied font must look identical before and after drawing it.
   Translucent red distinguishes the stroke from both neutral backgrounds. */
API_AVAILABLE(ios(26.0))
static void segment_title_ink(void) {
    int scale = (int)UIScreen.mainScreen.scale;
    UIColor *ink = [UIColor colorWithRed:1 green:0 blue:0 alpha:.65];
    UISegmentedControl *s = [[UISegmentedControl alloc] initWithItems:@[@"Chicory vines"]];
    s.frame = CGRectMake(0, 0, 192, 32);
    /* Width is based on the selected font. Hold it constant while testing normal. */
    [s setTitleTextAttributes:@{NSFontAttributeName:[UIFont systemFontOfSize:13 weight:UIFontWeightMedium]} forState:UIControlStateSelected];
    for (int selected = 0; selected <= 1; selected++) {
        s.selectedSegmentIndex = selected ? 0 : UISegmentedControlNoSegment;
        UIControlState state = selected ? UIControlStateSelected : UIControlStateNormal;
        UIFont *font = [UIFont systemFontOfSize:13 weight:selected ? UIFontWeightMedium : UIFontWeightRegular];
        NSDictionary *own = @{NSFontAttributeName:font, NSForegroundColorAttributeName:ink};
        [s setTitleTextAttributes:own forState:state];
        [s layoutIfNeeded];
        CGSize natural = s.intrinsicContentSize;
        CGContextRef a = bitmap(s, scale);
        [s setTitleTextAttributes:@{NSForegroundColorAttributeName:ink} forState:state];
        [s layoutIfNeeded];
        CHECK(CGSizeEqualToSize(natural, s.intrinsicContentSize), "segment grade preserves the nominal advance (%d)", selected);
        CGContextRef b = bitmap(s, scale);
        [s setTitleTextAttributes:own forState:state];
        [s layoutIfNeeded];
        CGContextRef c = bitmap(s, scale);
        size_t size = CGBitmapContextGetHeight(a) * CGBitmapContextGetBytesPerRow(a);
        const unsigned char *pa = CGBitmapContextGetData(a), *pb = CGBitmapContextGetData(b), *pc = CGBitmapContextGetData(c);
        int plain = 0, graded = 0, peak = 0;
        for (size_t k = 0; k < size; k += 4) {
            plain += MAX(0, pa[k] - pa[k + 1]);
            graded += MAX(0, pb[k] - pb[k + 1]);
            peak = MAX(peak, pb[k] - pb[k + 1]);
        }
        CHECK(plain > 0 && graded > plain && peak <= 168,
              "a stronger stroke at the same opacity (%d selected, coverage %d -> %d, peak %d)", selected, plain, graded, peak);
        CHECK(!memcmp(pa, pc, size), "the grade does not leak into a custom title (%d)", selected);
        CGContextRelease(a); CGContextRelease(b); CGContextRelease(c);
    }
}

static void progress(void) {
    for (int images = 0; images < 2; images++) {
        UIProgressView *p = [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
        p.frame = CGRectMake(0, 0, 200, 8); p.progress = .25; p.progressTintColor = UIColor.redColor; p.trackTintColor = UIColor.whiteColor;
        if (images) p.progressImage = red_square(8);
        p.semanticContentAttribute = UISemanticContentAttributeForceLeftToRight;
        span s = columns(p, 0);
        CHECK(s.from <= 2 && abs(s.to - 49) <= 2, "a quarter of the progress is on the left (%d-%d)", s.from, s.to);
        p.semanticContentAttribute = UISemanticContentAttributeForceRightToLeft;
        s = columns(p, 0);
        CHECK(abs(s.from - 150) <= 2 && s.to >= 197, "and from right to left on the right (%d-%d)", s.from, s.to);
    }
}

/* A switch draws its on tint over the neutral track, including at a partially
   covered edge. Ignore the thumb so the off mask gives the track coverage. */
API_AVAILABLE(ios(26.0))
static void switch_layers(void) {
    int scale = (int)UIScreen.mainScreen.scale;
    UISwitch *s = [UISwitch new];
    s.thumbTintColor = UIColor.clearColor;
    s.onTintColor = UIColor.redColor;
    CGContextRef off = bitmap(s, scale);
    s.on = YES;
    CGContextRef on = bitmap(s, scale);
    s.enabled = NO;
    CGContextRef dim = bitmap(s, scale);
    s.enabled = YES; s.on = NO;
    CGContextRef back = bitmap(s, scale);
    const unsigned char *a = CGBitmapContextGetData(off), *b = CGBitmapContextGetData(on);
    const unsigned char *c = CGBitmapContextGetData(dim), *d = CGBitmapContextGetData(back);
    size_t size = CGBitmapContextGetHeight(off) * CGBitmapContextGetBytesPerRow(off);
    int base = 0, peak = 0, changed = 0, edges = 0;
    double error = 0;
    for (size_t i = 3; i < size; i += 4) {
        base = MAX(base, a[i]); peak = MAX(peak, c[i]);
        changed += a[i] != d[i];
    }
    for (size_t i = 3; i < size; i += 4) {
        if (a[i] * 4 < base || a[i] * 4 > 3 * base || base == 0) continue;
        double coverage = a[i] / (double)base;
        double expected = a[i] + (255 - a[i]) * coverage;
        error = fmax(error, fabs(b[i] - expected));
        edges++;
    }
    CHECK(base > 0 && base < 255 && edges > 8 && error <= 5,
          "the on tint covers the neutral switch track (%d partial pixels, maximum alpha error %.2f)", edges, error);
    CHECK(peak >= 126 && peak <= 129, "the disabled switch dims both tracks together (alpha %d)", peak);
    CHECK(!changed, "turning off restores the original switch track mask");
    s.onTintColor = [UIColor.redColor colorWithAlphaComponent:.5];
    s.on = YES;
    CGContextRef translucent = bitmap(s, scale);
    int x = 12 * scale, y = 14 * scale;
    size_t pos = y * CGBitmapContextGetBytesPerRow(off) + 4 * x;
    const unsigned char *t = (const unsigned char *)CGBitmapContextGetData(translucent) + pos;
    CHECK(abs(t[3] - (255 + a[pos + 3]) / 2) <= 1 &&
          abs(t[0] - (255 + a[pos]) / 2) <= 1 && abs(t[1] - a[pos + 1] / 2) <= 1,
          "a translucent on tint keeps the neutral track underneath");
    CGContextRelease(translucent);
    CGContextRelease(off); CGContextRelease(on); CGContextRelease(dim); CGContextRelease(back);
}

/* Edge coverage is applied once in the track and again in the mask.
   Check a half-pixel and a quarter-pixel translation, away from the thumb. */
static void slider_edges(void) {
    int native = (int)UIScreen.mainScreen.scale;
    UIView *host = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 216, 54)];
    UISlider *slider = [[UISlider alloc] initWithFrame:CGRectMake(8, 4, 200, 44)];
    slider.minimumTrackTintColor = UIColor.redColor;
    slider.maximumTrackTintColor = UIColor.clearColor;
    slider.value = .5;
    [host addSubview:slider];
    for (int scale = 1; scale <= native + 1; scale++) for (int rtl = 0; rtl <= 1; rtl++) {
        /* A translation can come from an enclosing bitmap transform.
           It is invisible to convertRect:toView: and UIScreen.scale. */
        BOOL quarter = scale != native;
        host.clipsToBounds = quarter;
        host.layer.cornerRadius = quarter ? 9 : 0;
        slider.frame = CGRectMake(8, 4 + (quarter ? 0 : .5 / scale), 200, 44);
        slider.semanticContentAttribute = rtl ? UISemanticContentAttributeForceRightToLeft : UISemanticContentAttributeForceLeftToRight;
        [host layoutIfNeeded];
        CGContextRef image = phased_bitmap(host, scale, quarter ? .25 / scale : 0);
        int width = (int)CGBitmapContextGetWidth(image), height = (int)CGBitmapContextGetHeight(image);
        const unsigned char *p = CGBitmapContextGetData(image);
        int x = (rtl ? 185 : 31) * scale;
        int first = -1, last = -1, solid = 0;
        for (int y = 0; y < height; y++) {
            int a = p[4 * (y * width + x) + 3];
            if (a == 0) continue;
            if (a == 255) solid++;
            if (first < 0) first = a;
            last = a;
        }
        int weak = quarter ? 16 : 64, strong = quarter ? 144 : 64;
        CHECK(solid == 6 * scale - 1 && abs(MIN(first, last) - weak) <= 2 && abs(MAX(first, last) - strong) <= 2,
              "slider edges apply coverage twice (scale %d, RTL %d, edges %d/%d, solid %d)", scale, rtl, first, last, solid);
        CGContextRelease(image);
    }
}

static void steppers(void) {
    UIStepper *s = [UIStepper new];
    s.value = s.maximumValue;
    const int scale = 3;
    CGContextRef c = bitmap(s, scale);
    int w = (int)CGBitmapContextGetWidth(c), h = (int)CGBitmapContextGetHeight(c);
    const unsigned char *row = (const unsigned char *)CGBitmapContextGetData(c) + h / 2 * w * 4;
    int x = 3 * w / 4, armX = x + 4 * scale;
    int centre = row[4 * x + 3], arm = row[4 * armX + 3], track = row[4 * (x + 8 * scale) + 3];
    CHECK(arm > track && arm < 255 && centre == arm, "the disabled plus has uniform opacity (centre %d, arm %d, track %d)", centre, arm, track);
    BOOL smooth = NO;
    for (int dy = -2 * scale; dy <= 2 * scale; dy++) {
        int edge = row[4 * (dy * w + armX) + 3];
        if (edge > track && edge < arm) smooth = YES;
    }
    CHECK(smooth, "a fractional stroke extends into the neighbouring pixel");
    CGContextRelease(c);
}

/* counts how often its size is asked for anew */
@interface Sized : UISegmentedControl @property (nonatomic) int changes; @end
@implementation Sized
- (void)invalidateIntrinsicContentSize { _changes++; [super invalidateIntrinsicContentSize]; }
@end
static void segments(void) {
    UISegmentedControl *s = [[UISegmentedControl alloc] initWithItems:@[@"A", @"B", @"C"]];
    CGFloat narrow = s.intrinsicContentSize.width;
    [s setTitle:@"A much longer title" forSegmentAtIndex:0];
    CHECK(s.intrinsicContentSize.width > narrow + 100, "a longer title makes the control wider");
    [s setTitle:@"A" forSegmentAtIndex:0];
    CHECK(s.intrinsicContentSize.width == narrow, "and the old one as wide as before");
    [s setWidth:120 forSegmentAtIndex:1];
    CGFloat wide = s.intrinsicContentSize.width;
    CHECK(wide > 120 && wide < 120 + narrow, "a segment's width counts (%g)", wide);
    [s setEnabled:NO forSegmentAtIndex:1];
    s.selectedSegmentIndex = 2;
    [s insertSegmentWithTitle:@"0" atIndex:0 animated:NO];
    CHECK(s.selectedSegmentIndex == 3, "the selection follows its segment");
    CHECK([s widthForSegmentAtIndex:2] == 120 && [s widthForSegmentAtIndex:1] == 0, "an inserted segment moves the widths along");
    CHECK(![s isEnabledForSegmentAtIndex:2] && [s isEnabledForSegmentAtIndex:1], "and the disabled segments");
    [s removeSegmentAtIndex:0 animated:NO];
    CHECK(s.selectedSegmentIndex == 2, "the selection moves back");
    CHECK([s widthForSegmentAtIndex:1] == 120 && ![s isEnabledForSegmentAtIndex:1] && [s isEnabledForSegmentAtIndex:2], "a removed one moves them back");
    [s setWidth:0 forSegmentAtIndex:1];
    CHECK(s.intrinsicContentSize.width == narrow, "width 0 is automatic again");
    [s removeSegmentAtIndex:1 animated:NO];
    CHECK([s isEnabledForSegmentAtIndex:0] && [s isEnabledForSegmentAtIndex:1], "a removed segment takes its state with it");

    Sized *z = [[Sized alloc] initWithItems:@[@"A", @"B"]];
    int was = z.changes; [z setTitle:@"Longer" forSegmentAtIndex:0]; CHECK(z.changes > was, "a new title is laid out");
    was = z.changes; [z setImage:red_square(16) forSegmentAtIndex:0]; CHECK(z.changes > was, "a new image too");
    was = z.changes; [z setWidth:90 forSegmentAtIndex:0]; CHECK(z.changes > was, "and a new width");

    s = [[UISegmentedControl alloc] initWithItems:@[@"A", @"Wide title"]];
    s.frame = CGRectMake(0, 0, 300, 32); s.apportionsSegmentWidthsByContent = YES; s.selectedSegmentIndex = 1; [s layoutIfNeeded];
    CGFloat thumb = s.subviews.firstObject.frame.size.width;
    [s setTitleTextAttributes:@{ NSFontAttributeName: [UIFont systemFontOfSize:30] } forState:UIControlStateNormal]; [s layoutIfNeeded];
    CHECK(s.subviews.firstObject.frame.size.width > thumb + 5, "a larger font moves the selection with its segment (%g, was %g)", s.subviews.firstObject.frame.size.width, thumb);

    __block NSInteger seen = -2, count = 0, ran = 0;
    UISegmentedControl *m = [[UISegmentedControl alloc] initWithFrame:CGRectMake(0, 0, 300, 32) actions:@[
        [UIAction actionWithTitle:@"A" image:nil identifier:nil handler:^(UIAction *a) { ran = 1; }],
        [UIAction actionWithTitle:@"B" image:nil identifier:nil handler:^(UIAction *a) { ran = 2; }] ]];
    m.frame = CGRectMake(0, 0, 300, 32); m.momentary = YES;
    [m addAction:[UIAction actionWithHandler:^(UIAction *a) { seen = ((UISegmentedControl *)a.sender).selectedSegmentIndex; count++; }] forControlEvents:UIControlEventValueChanged];
    tap(m, 225);
    CHECK(seen == 1 && ran == 2, "a momentary control reports the tapped segment (%ld) and runs its action (%ld)", (long)seen, (long)ran);
    tap(m, 225);
    CHECK(count == 2, "each time it is tapped");
    CHECK(m.selectedSegmentIndex == UISegmentedControlNoSegment, "a momentary tap leaves no selection");
    [m setEnabled:NO forSegmentAtIndex:0]; tap(m, 75);
    CHECK(count == 2 && ran == 2, "but not for a disabled segment");
    m.semanticContentAttribute = UISemanticContentAttributeForceRightToLeft;
    tap(m, 150);
    CHECK(count == 2 && ran == 2, "the RTL divider belongs to the disabled segment starting there");
    [m setEnabled:YES forSegmentAtIndex:0]; tap(m, 150);
    CHECK(count == 3 && seen == 0 && ran == 1, "the same point runs the right segment's action after enabling it");
    tap(m, 149.5);
    CHECK(count == 4 && seen == 1 && ran == 2, "just left of the divider still runs the left segment's action");
}

API_AVAILABLE(ios(26.0))
static void slider_return(void) {
    UISlider *s = [[UISlider alloc] initWithFrame:CGRectMake(0, 0, 237, 34)];
    s.semanticContentAttribute = UISemanticContentAttributeForceLeftToRight;
    s.continuous = NO;
    __block int changes = 0;
    [s addAction:[UIAction actionWithHandler:^(UIAction *a) { changes++; }] forControlEvents:UIControlEventValueChanged];
    for (int mode = 0; mode < 3; mode++) {
        UISliderTrackConfiguration *c = [UISliderTrackConfiguration configurationWithNumberOfTicks:mode == 0 ? 3 : 0];
        if (mode == 1) c.minimumEnabledValue = .25;
        s.trackConfiguration = c;
        s.value = .1f;
        changes = 0;
        CGRect thumb = [s thumbRectForBounds:s.bounds trackRect:[s trackRectForBounds:s.bounds] value:s.value];
        CGPoint start = CGPointMake(CGRectGetMidX(thumb), CGRectGetMidY(thumb));
        Tap *t = [Tap new]; t.at = start;
        CHECK([s beginTrackingWithTouch:t withEvent:nil], "grab the slider thumb");
        [s continueTrackingWithTouch:t withEvent:nil];
        CHECK(s.value == .1f, "a stationary touch preserves the programmatic value");
        t.at = CGPointMake(start.x + 100, start.y);
        [s continueTrackingWithTouch:t withEvent:nil];
        CHECK(s.value > .4f, "drag the thumb away from its start");
        t.at = start;
        [s continueTrackingWithTouch:t withEvent:nil];
        [s endTrackingWithTouch:t withEvent:nil];
        float expected = mode == 0 ? 0 : mode == 1 ? .25f : .1f;
        CHECK(s.value == expected && changes == (mode != 2), "return to the grab point with ticks, bounds or neither (mode %d, value %g, events %d)", mode, s.value, changes);
    }
}

/* A fixed-size descendant lays out its content from the inherited safe area.
   A sibling observes changes without ever reading the insets itself. */
@interface InsetLayoutView : UIView
@property(nonatomic) int layouts;
@end
@implementation InsetLayoutView
- (void)layoutSubviews {
    [super layoutSubviews];
    _layouts++;
    self.subviews.firstObject.frame = UIEdgeInsetsInsetRect(self.bounds, self.safeAreaInsets);
}
@end

@interface InsetObserverView : UIView
@property(nonatomic) int changes, reads;
@end
@implementation InsetObserverView
- (UIEdgeInsets)safeAreaInsets { _reads++; return [super safeAreaInsets]; }
- (void)safeAreaInsetsDidChange { [super safeAreaInsetsDidChange]; _changes++; }
@end

static void nested_safe_area(void) {
    UIWindow *window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    UIViewController *page = [UIViewController new];
    window.rootViewController = page;
    UIEdgeInsets safe = window.safeAreaInsets;
    UIView *parent = [[UIView alloc] initWithFrame:CGRectMake(safe.left, safe.top, 120, 120)];
    InsetLayoutView *child = [[InsetLayoutView alloc] initWithFrame:parent.bounds];
    InsetObserverView *observer = [[InsetObserverView alloc] initWithFrame:parent.bounds];
    UIView *content = [UIView new];
    [child addSubview:content];
    [parent addSubview:child];
    [parent addSubview:observer];
    [page.view addSubview:parent];
    [window layoutIfNeeded];
    CHECK(CGRectEqualToRect(content.frame, child.bounds), "content starts inside the window safe area");
    int changes = observer.changes;
    page.additionalSafeAreaInsets = UIEdgeInsetsMake(24, 12, 0, 0);
    CHECK(child.safeAreaInsets.top == 24, "an early read sees the new inset without consuming the layout change");
    [window layoutIfNeeded];
    CHECK(CGRectEqualToRect(content.frame, CGRectMake(12, 24, 108, 96)) && observer.changes == changes + 1,
          "controller insets update both nested views");
    parent.frame = CGRectOffset(parent.frame, 4, 7);
    [window layoutIfNeeded];
    CHECK(CGRectEqualToRect(content.frame, CGRectMake(8, 17, 112, 103)) && observer.changes == changes + 2,
          "moving only the parent updates local safe area geometry");
    int layouts = child.layouts;
    parent.frame = CGRectOffset(parent.frame, 0, 1e-11);
    [window layoutIfNeeded];
    CHECK(child.layouts == layouts && observer.changes == changes + 2, "ignore solver rounding noise");

    observer.autoresizingMask = UIViewAutoresizingFlexibleTopMargin | UIViewAutoresizingFlexibleLeftMargin;
    parent.frame = CGRectMake(safe.left + 4, safe.top + 7, 123, 126);
    [window layoutIfNeeded];
    CHECK(observer.changes == changes + 3 && observer.safeAreaInsets.top == 11 && observer.safeAreaInsets.left == 5 &&
          child.layouts == layouts, "autoresizing moves only the flexible sibling");
    page.additionalSafeAreaInsets = UIEdgeInsetsZero;
    [window layoutIfNeeded];
    CHECK(CGRectEqualToRect(content.frame, child.bounds) && observer.changes == changes + 4,
          "removing the extra insets restores the whole content area");
    layouts = child.layouts;
    parent.frame = CGRectOffset(parent.frame, 1, 1);
    [window layoutIfNeeded];
    CHECK(child.layouts == layouts && observer.changes == changes + 4,
          "moving inside the safe area triggers no extra layout or callback");
}

@interface PullingScrollView : UIScrollView @end
@implementation PullingScrollView
- (BOOL)isDragging { return YES; }
@end

static void refresh_transfer(void) {
    UIScrollView *old = [UIScrollView new], *pull = [PullingScrollView new];
    old.contentInset = UIEdgeInsetsMake(12, 0, 0, 0);
    UIRefreshControl *refresh = [UIRefreshControl new];
    old.refreshControl = refresh;
    [refresh beginRefreshing];
    CHECK(old.contentInset.top > 12, "refreshing reserves space on the original scroll view");
    pull.refreshControl = refresh;
    CHECK(!old.refreshControl && old.contentInset.top == 12 && refresh.superview == pull && refresh.refreshing,
          "transferring a refresh restores the old inset and preserves the active refresh");
    [refresh endRefreshing];

    __block int calls = 0;
    [refresh addAction:[UIAction actionWithHandler:^(UIAction *action) {
        if (++calls == 1) [action.sender endRefreshing];
    }] forControlEvents:UIControlEventValueChanged];
    pull.contentOffset = CGPointMake(0, -100);
    pull.contentOffset = CGPointMake(0, -120);
    CHECK(calls == 1 && !refresh.refreshing, "synchronous completion fires only once during the same pull");
}

@interface InsetScrollView : UIScrollView
@property(nonatomic) int notifications, layouts;
@end
@implementation InsetScrollView
- (void)adjustedContentInsetDidChange { [super adjustedContentInsetDidChange]; _notifications++; }
- (void)layoutSubviews { _layouts++; [super layoutSubviews]; }
@end

static void nested_scroll(void) {
    UIWindow *window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    UIViewController *page = [UIViewController new];
    window.rootViewController = page;
    UIEdgeInsets safe = window.safeAreaInsets;
    UIView *parent = [[UIView alloc] initWithFrame:CGRectMake(safe.left, safe.top, 180, 150)];
    InsetScrollView *scroll = [[InsetScrollView alloc] initWithFrame:parent.bounds];
    scroll.contentSize = CGSizeMake(180, 1000);
    InsetObserverView *child = [[InsetObserverView alloc] initWithFrame:parent.bounds];
    UIView *wrapper = [[UIView alloc] initWithFrame:parent.bounds];
    InsetObserverView *row = [[InsetObserverView alloc] initWithFrame:CGRectMake(0, 200, 100, 30)];
    InsetObserverView *sibling = [[InsetObserverView alloc] initWithFrame:parent.bounds];
    [wrapper addSubview:child];
    [wrapper addSubview:row];
    [scroll addSubview:wrapper];
    [parent addSubview:scroll];
    [parent addSubview:sibling];
    [page.view addSubview:parent];
    [window layoutIfNeeded];
    int count = scroll.notifications;
    page.additionalSafeAreaInsets = UIEdgeInsetsMake(24, 0, 0, 0);
    [window layoutIfNeeded];
    CHECK(scroll.contentOffset.y == -24 && scroll.notifications == count + 1,
          "resting scroll view adjusts once to new controller insets");
    int layouts = scroll.layouts, changes = child.changes;
    row.reads = sibling.reads = 0;
    for (int i = 0; i < 50; i++) {
        scroll.contentOffset = CGPointMake(0, i);
        [window layoutIfNeeded];
    }
    CHECK(scroll.contentOffset.y == 49 && scroll.layouts == layouts && child.changes == changes + 50,
          "scrolling changes only descendant insets");
    CHECK(!row.reads && !sibling.reads, "scroll skips unchanged rows and stationary siblings");
    page.additionalSafeAreaInsets = UIEdgeInsetsMake(48, 0, 0, 0);
    [window layoutIfNeeded];
    CHECK(scroll.contentOffset.y == 49 && scroll.notifications == count + 2,
          "changing insets after scrolling preserves the user position");
    layouts = scroll.layouts; changes = child.changes;
    child.reads = 0;
    for (int i = 0; i < 50; i++) [window layoutIfNeeded];
    CHECK(scroll.layouts == layouts && child.changes == changes && !child.reads, "idle scroll stays settled");
    changes = row.changes;
    scroll.contentOffset = CGPointMake(0, 155);
    CHECK(row.safeAreaInsets.top == 3, "a jump reaches a clipped nested row before layout");
    [row layoutIfNeeded];
    CHECK(row.changes == changes + 1, "direct descendant layout sees the pending change");
    [window layoutIfNeeded];
    CHECK(row.changes == changes + 1, "window layout does not redeliver the change");
    [parent addSubview:wrapper];
    [window layoutIfNeeded];
    CHECK(row.changes == changes + 2 && !row.safeAreaInsets.top, "reparenting updates the row's safe area");
    refresh_transfer();
}

/* The custom resolver sees local usable points. Public frames include the presentation transform,
   whereas the view's bounds keep the full layout width and include the home-indicator region. */
static void sheet_detents(void) {
    UIWindow *window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    UIViewController *page = [UIViewController new], *sheet = [UIViewController new];
    window.rootViewController = page;
    CGFloat width = window.bounds.size.width, height = window.bounds.size.height, pixels = UIScreen.mainScreen.scale;
    UIEdgeInsets safe = window.safeAreaInsets;
    CGFloat available = height - safe.top - safe.bottom;
    __block CGFloat maximum = 0;
    UISheetPresentationController *pc = sheet.sheetPresentationController;
    pc.detents = @[
        [UISheetPresentationControllerDetent customDetentWithIdentifier:@"inactive" resolver:^CGFloat(id ctx) {
            return UISheetPresentationControllerDetentInactive;
        }],
        [UISheetPresentationControllerDetent customDetentWithIdentifier:@"fraction" resolver:^CGFloat(id<UISheetPresentationControllerDetentResolutionContext> ctx) {
            maximum = ctx.maximumDetentValue;
            return .57 * maximum;
        }],
        [UISheetPresentationControllerDetent largeDetent]
    ];
    __block BOOL done = NO;
    [page presentViewController:sheet animated:NO completion:^{
        CGFloat model = round((.57 * available + safe.bottom) * pixels) / pixels;
        CGFloat scale = (width - 16) / width;
        CGRect bounds = sheet.view.bounds, frame = [sheet.view convertRect:bounds toView:window];
        CHECK(fabs(maximum - available) < .01, "detent context excludes both safe insets");
        CHECK(fabs(bounds.size.width - width) < .01 && fabs(bounds.size.height - model) < .01,
              "fractional detent includes bottom safe area once");
        CHECK(fabs(frame.origin.x - 8) < .01 && fabs(frame.size.height - model * scale) < .01 &&
              fabs(CGRectGetMaxY(frame) - (height - 8)) < .01, "the transformed card floats above the bottom edge");
        CHECK(fabs(pc.frameOfPresentedViewInContainerView.origin.y - frame.origin.y) < .01,
              "presentation controller reports window geometry");
        pc.selectedDetentIdentifier = UISheetPresentationControllerDetentIdentifierLarge;
        CHECK(CGAffineTransformIsIdentity(sheet.view.transform) && fabs(sheet.view.frame.origin.y - safe.top) < .01,
              "switching to large removes the transform");
        [sheet dismissViewControllerAnimated:NO completion:^{ done = YES; }];
    }];
    NSDate *end = [NSDate dateWithTimeIntervalSinceNow:2];
    while (!done && end.timeIntervalSinceNow > 0)
        [NSRunLoop.mainRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    CHECK(done, "detent presentation and dismissal completed");
}

@interface SheetRefractProvider : NSObject <UISheetPresentationControllerDelegate>
- (UIColor *)_isim_sheetBackground;
@end
@implementation SheetRefractProvider
- (UIColor *)_isim_sheetBackground { return nil; }
@end

static UIView *find_sheet_edge(UIView *v) {
    if ([NSStringFromClass(v.class) isEqualToString:@"__IsimSheetEdge"]) return v;
    for (UIView *s in v.subviews) {
        UIView *r = find_sheet_edge(s);
        if (r) return r;
    }
    return nil;
}

static CGContextRef render_sheet_bitmap(UIWindow *w, UIView *edge, int scale, CGRect clip, CGPoint shift, BOOL partial) {
    int pw = (int)lround(w.bounds.size.width * scale), ph = (int)lround(w.bounds.size.height * scale);
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, pw, ph, 8, pw * 4, rgb, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(rgb);
    CGContextTranslateCTM(c, 0, ph);
    CGContextScaleCTM(c, scale, -scale);
    if (shift.x != 0 || shift.y != 0) CGContextTranslateCTM(c, shift.x, shift.y);
    if (partial) {
        BOOL was = edge.hidden;
        edge.hidden = YES;
        [w.layer renderInContext:c];
        edge.hidden = was;
        CGContextClipToRect(c, clip);
        [w.layer renderInContext:c];
    } else {
        [w.layer renderInContext:c];
    }
    return c;
}

static int max_bitmap_diff(CGContextRef a, CGContextRef b, int scale, CGRect clip, CGPoint shift) {
    int pw = (int)CGBitmapContextGetWidth(a), ph = (int)CGBitmapContextGetHeight(a);
    const unsigned char *pa = CGBitmapContextGetData(a), *pb = CGBitmapContextGetData(b);
    int x0 = MAX(0, (int)ceil((clip.origin.x + shift.x) * scale));
    int y0 = MAX(0, (int)ceil((clip.origin.y + shift.y) * scale));
    int x1 = MIN(pw, (int)floor((CGRectGetMaxX(clip) + shift.x) * scale));
    int y1 = MIN(ph, (int)floor((CGRectGetMaxY(clip) + shift.y) * scale));
    int worst = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            const unsigned char *qa = pa + ((size_t)y * pw + x) * 4;
            const unsigned char *qb = pb + ((size_t)y * pw + x) * 4;
            for (int k = 0; k < 4; k++) {
                int d = abs((int)qa[k] - (int)qb[k]);
                if (d > worst) worst = d;
            }
        }
    }
    return worst;
}

/* Partial redraws and offscreen/subpixel sheet origins must preserve lip refraction without seams. */
API_AVAILABLE(ios(26.0))
static void sheet_refraction(void) {
    int scale = (int)lround(UIScreen.mainScreen.scale);
    for (int dark = 0; dark <= 1; dark++) {
        UIWindow *window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
        window.overrideUserInterfaceStyle = dark ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
        UIViewController *root = [UIViewController new];
        root.view.backgroundColor = dark
            ? [UIColor colorWithRed:0.08 green:0.08 blue:0.10 alpha:1]
            : [UIColor colorWithRed:0.94 green:0.94 blue:0.96 alpha:1];
        CGSize sz = window.bounds.size;
        UIView *stripeL = [[UIView alloc] initWithFrame:CGRectMake(40, 200, 35, sz.height - 250)];
        stripeL.backgroundColor = [UIColor colorWithRed:1.0 green:0.2 blue:0.1 alpha:1];
        [root.view addSubview:stripeL];
        UIView *stripeR = [[UIView alloc] initWithFrame:CGRectMake(sz.width - 75, 200, 35, sz.height - 250)];
        stripeR.backgroundColor = [UIColor colorWithRed:0.1 green:0.4 blue:1.0 alpha:1];
        [root.view addSubview:stripeR];
        UIView *bandT = [[UIView alloc] initWithFrame:CGRectMake(20, round(sz.height * 0.54), sz.width - 40, 36)];
        bandT.backgroundColor = [UIColor colorWithRed:0.1 green:0.85 blue:0.2 alpha:1];
        [root.view addSubview:bandT];
        UIView *bandB = [[UIView alloc] initWithFrame:CGRectMake(20, sz.height - 85, sz.width - 40, 35)];
        bandB.backgroundColor = [UIColor colorWithRed:0.95 green:0.75 blue:0.1 alpha:1];
        [root.view addSubview:bandB];
        window.rootViewController = root;
        window.hidden = NO;
        [window layoutIfNeeded];

        UIViewController *sheet = [UIViewController new];
        sheet.modalPresentationStyle = UIModalPresentationPageSheet;
        SheetRefractProvider *provider = [SheetRefractProvider new];
        UISheetPresentationController *pc = sheet.sheetPresentationController;
        pc.detents = @[ [UISheetPresentationControllerDetent mediumDetent],
                        [UISheetPresentationControllerDetent largeDetent] ];
        pc.selectedDetentIdentifier = UISheetPresentationControllerDetentIdentifierMedium;
        pc.delegate = provider;
        [root presentViewController:sheet animated:NO completion:nil];
        [window layoutIfNeeded];

        UIView *edge = find_sheet_edge(window);
        CGRect ef = edge ? [edge convertRect:CGRectInset(edge.bounds, 1, 1) toView:window] : CGRectZero;
        CHECK(edge != nil && ef.size.width > 100 && ef.size.height > 100,
              "floating glass sheet edge exists (dark %d)", dark);

        CGContextRef full = render_sheet_bitmap(window, edge, scale, CGRectZero, CGPointZero, NO);
        // Non-vacuity: verify refraction visibly tints the left lip from the red stripe 32pt inward.
        int pw = (int)CGBitmapContextGetWidth(full);
        const unsigned char *fpx = CGBitmapContextGetData(full);
        int sampleY = (int)lround((ef.origin.y + 130) * scale);
        int lipX = (int)lround((ef.origin.x + 2) * scale);
        const unsigned char *lp = fpx + ((size_t)sampleY * pw + lipX) * 4;
        int chroma = abs((int)lp[0] - (int)lp[2]);
        CHECK(chroma >= 8, "full-frame sheet lip refracts interior stripe (dark %d chroma %d)", dark, chroma);

        CGRect clips[] = {
            CGRectMake(0, ef.origin.y + 80, 32, 160),
            CGRectMake(CGRectGetMaxX(ef) - 24, ef.origin.y + 80, 32, 160),
            CGRectMake(80, ef.origin.y - 4, 220, 30),
            CGRectMake(80, CGRectGetMaxY(ef) - 26, 220, 34),
            CGRectMake(0, ef.origin.y - 4, 50, 50),
            CGRectMake(CGRectGetMaxX(ef) - 42, ef.origin.y - 4, 50, 50),
            CGRectMake(0, ef.origin.y + 80, 14, 100),
            CGRectMake(0, ef.origin.y - 24, 120, 20), // shadow-only clip outside sheet
        };
        const char *names[] = { "left", "right", "top", "bottom", "tl-corner", "tr-corner", "narrow-left", "shadow-only" };
        for (int i = 0; i < 8; i++) {
            CGContextRef part = render_sheet_bitmap(window, edge, scale, clips[i], CGPointZero, YES);
            int worst = max_bitmap_diff(full, part, scale, clips[i], CGPointZero);
            CHECK(worst <= 1, "sheet partial redraw %s matches full frame (dark %d max %d)", names[i], dark, worst);
            CGContextRelease(part);
        }

        // Subpixel origin (x0 < 0, y0 < 0) + partial clip
        CGPoint fracShift = CGPointMake(0.25, 0.17);
        CGRect fracClip = CGRectMake(0, ef.origin.y + 80, 32, 160);
        CGContextRef fullFrac = render_sheet_bitmap(window, edge, scale, CGRectZero, fracShift, NO);
        CGContextRef partFrac = render_sheet_bitmap(window, edge, scale, fracClip, fracShift, YES);
        int worstFrac = max_bitmap_diff(fullFrac, partFrac, scale, fracClip, fracShift);
        CHECK(worstFrac <= 2, "sheet subpixel origin partial redraw matches full frame (dark %d max %d)", dark, worstFrac);
        CGContextRelease(fullFrac);
        CGContextRelease(partFrac);

        // Offscreen-slid sheet origins (left offscreen x0 > 0, bottom offscreen)
        CGPoint offL = CGPointMake(-15, 0);
        CGRect clipOL = CGRectMake(15, ef.origin.y + 80, 20, 160);
        CGContextRef fullOL = render_sheet_bitmap(window, edge, scale, CGRectZero, offL, NO);
        CGContextRef partOL = render_sheet_bitmap(window, edge, scale, clipOL, offL, YES);
        int worstOL = max_bitmap_diff(fullOL, partOL, scale, clipOL, offL);
        CHECK(worstOL <= 1, "sheet left-offscreen partial redraw matches full frame (dark %d max %d)", dark, worstOL);
        CGContextRelease(fullOL);
        CGContextRelease(partOL);

        CGPoint offB = CGPointMake(0, 160);
        CGRect clipOB = CGRectMake(80, ef.origin.y - 4, 220, 30);
        CGContextRef fullOB = render_sheet_bitmap(window, edge, scale, CGRectZero, offB, NO);
        CGContextRef partOB = render_sheet_bitmap(window, edge, scale, clipOB, offB, YES);
        int worstOB = max_bitmap_diff(fullOB, partOB, scale, clipOB, offB);
        CHECK(worstOB <= 1, "sheet bottom-offscreen partial redraw matches full frame (dark %d max %d)", dark, worstOB);
        CGContextRelease(fullOB);
        CGContextRelease(partOB);

        // Non-opaque UIGraphicsBeginImageContextWithOptions (offscreen stack depth > 0, translucent backdrop)
        if (!dark) {
            root.view.backgroundColor = [UIColor colorWithRed:0.9 green:0.9 blue:0.95 alpha:0.5];
            // Clear and repaint complete points, covering the full corner even
            // when the floating transform puts the edge between pixels.
            CGRect tl = CGRectIntegral(CGRectMake(0, ef.origin.y - 4, 50, 50));
            UIGraphicsBeginImageContextWithOptions(sz, NO, scale);
            [window.layer renderInContext:UIGraphicsGetCurrentContext()];
            UIImage *imgFull = UIGraphicsGetImageFromCurrentImageContext();
            UIGraphicsEndImageContext();

            UIGraphicsBeginImageContextWithOptions(sz, NO, scale);
            CGContextRef oc = UIGraphicsGetCurrentContext();
            edge.hidden = YES;
            [window.layer renderInContext:oc];
            edge.hidden = NO;
            CGContextClipToRect(oc, tl);
            CGContextClearRect(oc, tl);
            [window.layer renderInContext:oc];
            UIImage *imgPart = UIGraphicsGetImageFromCurrentImageContext();
            UIGraphicsEndImageContext();

            int iw = (int)lround(sz.width * scale), ih = (int)lround(sz.height * scale);
            CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
            CGContextRef ca = CGBitmapContextCreate(NULL, iw, ih, 8, iw * 4, rgb, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
            CGContextRef cb = CGBitmapContextCreate(NULL, iw, ih, 8, iw * 4, rgb, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
            CGColorSpaceRelease(rgb);
            CGContextDrawImage(ca, CGRectMake(0, 0, iw, ih), imgFull.CGImage);
            CGContextDrawImage(cb, CGRectMake(0, 0, iw, ih), imgPart.CGImage);
            int worstOff = max_bitmap_diff(ca, cb, scale, tl, CGPointZero);
            CHECK(imgFull != nil && imgPart != nil && worstOff <= 1,
                  "translucent offscreen image context clipped sheet matches full frame (max %d)", worstOff);
            CGContextRelease(ca);
            CGContextRelease(cb);
        }

        CGContextRelease(full);
        [sheet dismissViewControllerAnimated:NO completion:nil];
        window.hidden = YES;
    }
}

/* The sheet may dim the page, but must leave its own tint setting alone. */
static void sheet_tint(void) {
    UIWindow *window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    UIViewController *page = [UIViewController new], *sheet = [UIViewController new];
    window.rootViewController = page;
    page.view.tintAdjustmentMode = UIViewTintAdjustmentModeDimmed;
    sheet.modalPresentationStyle = UIModalPresentationPageSheet;
    __block BOOL done = NO;
    [page presentViewController:sheet animated:NO completion:^{
        [sheet dismissViewControllerAnimated:NO completion:^{ done = YES; }];
    }];
    NSDate *end = [NSDate dateWithTimeIntervalSinceNow:2];
    while (!done && end.timeIntervalSinceNow > 0)
        [NSRunLoop.mainRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    CHECK(done && page.view.tintAdjustmentMode == UIViewTintAdjustmentModeDimmed, "sheet dismissal preserves a dimmed presenter");
}

/* The first and last row of a view's bitmap with ink in it, from column `x` for `w` points: red, or any at all. */
static NSRange phased_rows(UIView *v, int x, int w, BOOL red, int scale, CGFloat phase) {
    CGContextRef c = phased_bitmap(v, scale, phase);
    const unsigned char *px = CGBitmapContextGetData(c);
    size_t stride = CGBitmapContextGetBytesPerRow(c), from = NSNotFound, to = 0;
    for (size_t j = 0; j < CGBitmapContextGetHeight(c); j++) for (int i = x * scale; i < (x + w) * scale; i++) {
        const unsigned char *p = px + j * stride + i * 4;
        if (p[3] > 60 && (!red || (p[0] > 200 && p[1] < 60 && p[2] < 80))) { from = MIN(from, j); to = j + 1; break; }
    }
    CGContextRelease(c);
    return from == NSNotFound ? NSMakeRange(NSNotFound, 0) : NSMakeRange(from, to - from);
}

static NSRange ink_rows(UIView *v, int x, int w, BOOL red, int scale) {
    return phased_rows(v, x, w, red, scale, 0);
}
static NSRange rows(UIView *v, int x, int w, BOOL red) {
    return ink_rows(v, x, w, red, 3);
}

/* A narrow anchored menu keeps the line box, fitting the long title inside it.
   Uppercase stems give a flat top edge to compare with a natural-sized reference. */
API_AVAILABLE(ios(26.0))
static void menu_title(NSUInteger letters) {
    UIWindow *window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    UIAlertController *sheet = [UIAlertController alertControllerWithTitle:nil message:nil preferredStyle:UIAlertControllerStyleActionSheet];
    NSString *shortName = @"HH", *longName = [@"HH" stringByPaddingToLength:letters withString:@"H" startingAtIndex:0];
    for (NSString *name in @[shortName, longName, @"Two\nlines"])
        [sheet addAction:[UIAlertAction actionWithTitle:name style:UIAlertActionStyleDefault handler:nil]];
    UIPopoverPresentationController *pop = sheet.popoverPresentationController;
    pop.sourceView = window;
    pop.permittedArrowDirections = UIPopoverArrowDirectionUp;
    CGFloat margin = (window.bounds.size.width - 240) / 2;
    pop.popoverLayoutMargins = UIEdgeInsetsMake(0, margin, 0, margin);
    UILabel *full = label_in(sheet.view, shortName), *fitted = label_in(sheet.view, longName), *wrapped = label_in(sheet.view, @"Two\nlines");
    CHECK(full && fitted && wrapped, "an anchored sheet has all three titles");
    if (!full || !fitted || !wrapped) return;
    CHECK(fitted.adjustsFontSizeToFitWidth && fitted.intrinsicContentSize.width > fitted.bounds.size.width &&
          fabs(fitted.frame.size.height - full.frame.size.height) < .01, "a fitted title keeps the full line box");
    CHECK(wrapped.numberOfLines == 0 && !wrapped.adjustsFontSizeToFitWidth && wrapped.bounds.size.height > full.bounds.size.height,
          "an explicit line break keeps both lines at full size");
    int scale = (int)UIScreen.mainScreen.scale;
    /* Find the largest quarter-point size that fits, independently of UILabel's
       fitted drawing. Then check where the top of the smaller line landed. */
    UILabel *ref = [UILabel new];
    ref.text = longName;
    CGFloat size = fitted.font.pointSize;
    do { size -= .25; ref.font = [fitted.font fontWithSize:size]; }
    while (ref.intrinsicContentSize.width > fitted.bounds.size.width && size > 1);
    ref.frame = (CGRect){ CGPointZero, ref.intrinsicContentSize };
    NSRange a = ink_rows(ref, 0, (int)ref.bounds.size.width, NO, scale);
    NSRange b = ink_rows(fitted, 0, (int)fitted.bounds.size.width, NO, scale);
    NSInteger inset = (NSInteger)ceil((fitted.bounds.size.height - ref.bounds.size.height) / 2 - 1e-6);
    CHECK(a.length && b.length == a.length && b.location == a.location + inset * scale,
          "a fitted %lu-letter title uses a whole-point top inset (%lu and %lu at %ld pt)", (unsigned long)letters, (unsigned long)a.location,
          (unsigned long)b.location, (long)inset);
}

API_AVAILABLE(ios(26.0))
static void menu_titles(void) {
    /* Vary the fitted line height, including cases with a fractional point to spare. */
    for (NSUInteger letters = 17; letters <= 23; letters++) @autoreleasepool { menu_title(letters); }
}

/* Average one colour at a few neighbouring samples of a uniform strip. */
static double menu_green(CGContextRef image, int column, int row, int dx, int dy) {
    const unsigned char *pixels = CGBitmapContextGetData(image);
    size_t width = CGBitmapContextGetWidth(image), height = CGBitmapContextGetHeight(image);
    int sum = 0;
    for (int i = -2; i <= 2; ++i) {
        int x = column + i * dx, y = row + i * dy;
        if (x < 0 || y < 0 || (size_t)x >= width || (size_t)y >= height) return -1;
        sum += pixels[(size_t)y * CGBitmapContextGetBytesPerRow(image) + 4 * x + 1];
    }
    return sum / 5.;
}

/* A uniform grey card makes the soft inner shadow visible. It should
   follow the pointer, not cross its base on the way to the other side. */
API_AVAILABLE(ios(26.0))
static void menu_light(void) {
    UIWindow *window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    UIView *canvas = [[UIView alloc] initWithFrame:window.bounds];
    canvas.backgroundColor = [UIColor colorWithWhite:.55 alpha:1];
    [window addSubview:canvas];
    CGFloat middle = CGRectGetMidX(canvas.bounds);
    UIAlertController *menu = [UIAlertController alertControllerWithTitle:nil message:nil preferredStyle:UIAlertControllerStyleActionSheet];
    for (NSString *name in @[@"Pin", @"Share"])
        [menu addAction:[UIAlertAction actionWithTitle:name style:UIAlertActionStyleDefault handler:nil]];
    UIPopoverPresentationController *pop = menu.popoverPresentationController;
    pop.sourceView = canvas; pop.sourceRect = CGRectMake(middle - 10, 85, 20, 22);
    pop.permittedArrowDirections = UIPopoverArrowDirectionUp;
    [canvas addSubview:menu.view];
    menu.view.overrideUserInterfaceStyle = UIUserInterfaceStyleLight;
    [menu.view setNeedsLayout]; [menu.view layoutIfNeeded];
    UIView *button = label_in(menu.view, @"Pin").superview;
    CHECK(button && pop.arrowDirection == UIPopoverArrowDirectionUp, "menu points up to its source");
    if (!button) return;
    CGRect first = [button convertRect:button.bounds toView:canvas];
    int scale = (int)UIScreen.mainScreen.scale;
    int cx = (int)lround(middle * scale), y = (int)lround((CGRectGetMinY(first) - 6) * scale);
    CGContextRef light = bitmap(canvas, scale);
    double pointer = menu_green(light, cx, y, 1, 0), flat = menu_green(light, cx - 40 * scale, y, 1, 0);
    CHECK(flat > 100 && pointer > flat + 1, "inner shadow follows the pointer (%g, flat %g)", pointer, flat);
    CGContextRelease(light);

    /* On black glass a white stripe outside the body is visible on
       the neighbouring side. There is no stripe by the opposite side. */
    menu.view.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    canvas.backgroundColor = UIColor.blackColor;
    CGFloat x = CGRectGetMinX(first) - 16;
    UIView *stripe = [[UIView alloc] initWithFrame:CGRectMake(x - 38, 0, 10, canvas.bounds.size.height)];
    stripe.backgroundColor = UIColor.whiteColor;
    [canvas insertSubview:stripe belowSubview:menu.view];
    CGContextRef dark = bitmap(canvas, scale);
    y = (int)lround(CGRectGetMaxY(first) * scale);
    int left = (int)lround(x * scale), right = (int)lround((CGRectGetMaxX(first) + 16) * scale) - 1;
    double lit = menu_green(dark, left, y, 0, 1), other = menu_green(dark, right, y, 0, 1);
    double body = menu_green(dark, left + 12 * scale, y, 0, 1);
    CHECK(other > 15 && other < 50 && lit > other + 8 && fabs(body - other) < 8,
          "only the near rim catches the stripe (%g, body %g, opposite %g)", lit, body, other);
    CGContextRelease(dark);
}

/* An app can preload the controller's view before it knows which
   actions to offer. The cards should reflect the final data. */
API_AVAILABLE(ios(26.0))
static void menu_changes(void) {
    UIWindow *window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    UIAlertController *menu = [UIAlertController alertControllerWithTitle:@"Initial" message:nil preferredStyle:UIAlertControllerStyleActionSheet];
    UIAlertAction *archive = [UIAlertAction actionWithTitle:@"Archive" style:UIAlertActionStyleDefault handler:nil];
    [menu addAction:archive];
    [menu addAction:[UIAlertAction actionWithTitle:@"Not now" style:UIAlertActionStyleCancel handler:nil]];
    UIPopoverPresentationController *source = menu.popoverPresentationController;
    source.sourceView = window;
    source.sourceRect = CGRectMake(140, 110, 24, 32);
    source.permittedArrowDirections = UIPopoverArrowDirectionUp;
    [window addSubview:menu.view];
    [menu.view layoutIfNeeded];
    UILabel *first = label_in(menu.view, @"Archive");
    CGFloat original = first.superview.bounds.size.width;
    menu.title = @"Revision";
    menu.message = @"Will keep a copy.";
    UIAlertAction *later = [UIAlertAction actionWithTitle:@"Review all changes from the weekend" style:UIAlertActionStyleDefault handler:nil];
    [menu addAction:later];
    menu.preferredAction = archive;
    later.enabled = NO;
    [menu.view layoutIfNeeded];
    UILabel *current = label_in(menu.view, @"Archive"), *newTitle = label_in(menu.view, later.title);
    CHECK(!label_in(menu.view, @"Initial") && label_in(menu.view, menu.title) && label_in(menu.view, menu.message),
          "a changed menu title and message replace the old heading");
    CHECK(original >= 180 && newTitle && newTitle.superview.bounds.size.width > original &&
          CGRectGetMaxX(newTitle.frame) <= newTitle.superview.bounds.size.width,
          "a late action participates in measuring the anchored menu");
    CHECK(current && [current.textColor isEqual:UIColor.whiteColor] && !label_in(menu.view, @"Not now"),
          "a changed preference highlights the chosen action and leaves cancellation outside");
    if (current) {
        /* The accent can be inherited after this button has been built. */
        menu.view.tintColor = UIColor.redColor;
        span red = columns(current.superview, 0);
        menu.view.tintColor = UIColor.blueColor;
        span blue = columns(current.superview, 2);
        CHECK(red.from < red.to && blue.from < blue.to,
              "the preferred action follows the controller's current tint");
    }
    UIControl *button = (UIControl *)newTitle.superview;
    CHECK(button && !button.enabled && [newTitle.textColor isEqual:UIColor.tertiaryLabelColor],
          "a late disabled option is visible and unavailable");
    later.enabled = YES;
    CHECK(button.enabled && [newTitle.textColor isEqual:UIColor.labelColor], "the rebuilt control follows its action");
    menu.preferredAction = nil;
    menu.message = nil;
    [menu.view layoutIfNeeded];
    CHECK(!label_in(menu.view, @"Will keep a copy.") && [label_in(menu.view, @"Archive").textColor isEqual:UIColor.labelColor],
          "clearing the message and preferred action refreshes the menu");
    [menu.view removeFromSuperview];
}

/* Keeping a live field in its window avoids a second begin-editing,
   which would reset its selection or even clear the user's text. */
static void alert_changes(void) {
    UIWindow *window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    UIAlertController *alert = [UIAlertController alertControllerWithTitle:@"Before" message:nil preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"Dismiss" style:UIAlertActionStyleCancel handler:nil]];
    [window addSubview:alert.view];
    [alert.view layoutIfNeeded];
    [alert addTextFieldWithConfigurationHandler:^(UITextField *field) { field.text = @"Draft"; }];
    UITextField *field = alert.textFields.firstObject;
    alert.title = @"After";
    [alert.view layoutIfNeeded];
    CHECK([field isDescendantOfView:alert.view] && label_in(alert.view, @"After"), "a preloaded alert gains the configured field");
    field.clearsOnBeginEditing = YES;
    CHECK([field becomeFirstResponder], "an attached alert field can begin editing");
    field.text = @"Edited";
    UITextPosition *cursor = [field positionFromPosition:field.beginningOfDocument offset:2];
    field.selectedTextRange = [field textRangeFromPosition:cursor toPosition:cursor];
    [alert addTextFieldWithConfigurationHandler:^(UITextField *second) { second.placeholder = @"Optional"; }];
    alert.message = @"Keep these edits?";
    [alert.view layoutIfNeeded];
    CHECK(alert.textFields.firstObject == field && [field.text isEqualToString:@"Edited"] && [field isDescendantOfView:alert.view],
          "rebuilding the alert preserves an edit in the original field");
    CHECK(field.isFirstResponder && [field offsetFromPosition:field.beginningOfDocument toPosition:field.selectedTextRange.start] == 2,
          "layout keeps focus and the user's caret position");
    CHECK(alert.textFields.count == 2 && [alert.textFields.lastObject isDescendantOfView:alert.view],
          "a second field joins an alert being edited");
    [field resignFirstResponder];
}

/* A custom title can be the current editor. Moving the side buttons or collapsing
   the large title must neither cover those buttons nor detach the editor. */
static void custom_title_view(void) {
    UIWindow *window = [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 852, 393)];
    UIViewController *home = [UIViewController new];
    UIScrollView *scroll = [UIScrollView new];
    scroll.contentSize = CGSizeMake(852, 3000);
    home.view = scroll; home.title = @"Library";
    UINavigationItem *item = home.navigationItem;
    UITextField *field = [[UITextField alloc] initWithFrame:CGRectMake(0, 0, 440, 30)];
    item.titleView = field;
    UIBarButtonItem *left = [[UIBarButtonItem alloc] initWithTitle:@"Folders" style:UIBarButtonItemStylePlain target:nil action:nil];
    UIBarButtonItem *right = [[UIBarButtonItem alloc] initWithTitle:@"Done" style:UIBarButtonItemStylePlain target:nil action:nil];
    left.width = right.width = 52;
    item.leftBarButtonItem = left; item.rightBarButtonItem = right;
    UINavigationController *nav = [[UINavigationController alloc] initWithRootViewController:home];
    UINavigationBar *bar = nav.navigationBar;
    bar.prefersLargeTitles = YES;
    window.rootViewController = nav; window.hidden = NO;
    [window layoutIfNeeded];
    CGFloat top = scroll.adjustedContentInset.top;
    scroll.contentOffset = CGPointMake(0, -top);
    [nav.view setNeedsLayout]; [window layoutIfNeeded]; [bar layoutIfNeeded];
    CGFloat full = bar.bounds.size.height;
    CHECK(CGRectGetMidX(field.frame) == 426 && [field becomeFirstResponder], "editable custom title centred in landscape");
    [bar layoutIfNeeded]; [bar layoutIfNeeded];
    CHECK(field.isFirstResponder, "idle layout leaves the custom title editing");
    left.width = 300; [bar layoutIfNeeded];
    CHECK(CGRectGetMinX(field.frame) >= 320 && field.bounds.size.width == 440, "wide leading item shifts the title without shrinking it");
    right.width = 240; [bar layoutIfNeeded];
    CHECK(CGRectGetMinX(field.frame) >= 320 && CGRectGetMaxX(field.frame) <= 592 && field.bounds.size.width >= 250,
          "title fits between both buttons (%g to %g)", CGRectGetMinX(field.frame), CGRectGetMaxX(field.frame));
    UIView *hit = [bar hitTest:CGPointMake(240, 22) withEvent:nil];
    CHECK([hit isKindOfClass:[UIControl class]] && ![hit isDescendantOfView:field], "the leading button receives taps up to its inner edge");
    scroll.contentOffset = CGPointMake(0, 100 - top);
    [bar layoutIfNeeded];
    CHECK(bar.bounds.size.height < full && field.isFirstResponder, "collapsing the large title preserves focus");
    left.width = 52; [bar layoutIfNeeded];
    CHECK(CGRectGetMaxX(field.frame) <= 592 && field.bounds.size.width == 440, "title regains its width beside the trailing item");
    right.width = 52; [bar layoutIfNeeded];
    CHECK(CGRectGetMidX(field.frame) == 426 && field.isFirstResponder, "title recentres without ending editing");
    left.width = right.width = 405; [bar layoutIfNeeded];
    CHECK(field.bounds.size.width == 0, "no space remains between the buttons");
    item.titleView = nil; [bar layoutIfNeeded];
    CHECK(!field.superview && !field.isFirstResponder, "clearing the title removes the editor");

    UIViewController *detail = [UIViewController new];
    detail.navigationItem.titleView = field;
    [nav pushViewController:detail animated:NO]; [window layoutIfNeeded]; [bar layoutIfNeeded];
    CHECK(field.superview == bar && field.bounds.size.width == 440, "reusing a squeezed title restores its requested width");
    [nav popViewControllerAnimated:NO]; [window layoutIfNeeded];
    left.width = right.width = 52; item.titleView = field; [bar layoutIfNeeded];
    CHECK(field.bounds.size.width == 440, "reattaching a title restores its requested width");
    if (@available(iOS 26.0, *)) {
        if (bar.traitCollection.horizontalSizeClass == UIUserInterfaceSizeClassRegular) {
            item.leftBarButtonItem = item.rightBarButtonItem = nil;
            field = [[UITextField alloc] initWithFrame:CGRectMake(0, 0, 440, 30)]; item.titleView = field;
            UISearchController *search = [[UISearchController alloc] initWithSearchResultsController:nil];
            item.searchController = search;
            item.preferredSearchBarPlacement = UINavigationItemSearchBarPlacementIntegrated;
            [nav.view setNeedsLayout]; [window layoutIfNeeded]; [bar layoutIfNeeded];
            search.active = YES; [bar setNeedsLayout]; [bar layoutIfNeeded];
            CHECK(field.bounds.size.width == 440 && search.searchBar.superview == bar && CGRectGetMaxX(field.frame) < CGRectGetMinX(search.searchBar.frame),
                  "active integrated search keeps its space beside the title");
            search.active = NO;
            bar.semanticContentAttribute = UISemanticContentAttributeForceRightToLeft;
            [bar setNeedsLayout]; [bar layoutIfNeeded];
            CHECK(CGRectGetMaxX(search.searchBar.frame) < CGRectGetMinX(field.frame), "trailing search mirrors with the title");
            item.preferredSearchBarPlacement = UINavigationItemSearchBarPlacementIntegratedButton;
            [bar layoutIfNeeded];
            CHECK(search.searchBar.superview != bar, "switching to the search button removes the old field");
        }
    }
    window.hidden = YES;
}

/* A large title and the view under it are whole at rest and go under the bar's row as the content scrolls. */
API_AVAILABLE(ios(26.0))
static void large_titles(void) {
    UIWindow *window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    UIViewController *home = [UIViewController new];
    UIScrollView *scroll = [UIScrollView new];
    scroll.contentSize = CGSizeMake(100, 3000);
    home.view = scroll; home.title = @"Happy pygmy"; home.navigationItem.largeTitleDisplayMode = UINavigationItemLargeTitleDisplayModeAlways;
    UINavigationController *nav = [[UINavigationController alloc] initWithRootViewController:home];
    UINavigationBar *bar = nav.navigationBar;
    bar.prefersLargeTitles = YES;
    window.rootViewController = nav; window.hidden = NO;
    for (int sub = 0; sub < 2; sub++) {
        if (sub) {
            UIView *red = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 140, 20)];
            red.backgroundColor = UIColor.redColor;
            home.navigationItem.largeSubtitleView = red;
        }
        [nav.view setNeedsLayout]; [window layoutIfNeeded];
        CGFloat top = scroll.adjustedContentInset.top;
        scroll.contentOffset = CGPointMake(0, -top);
        [nav.view setNeedsLayout]; [window layoutIfNeeded]; [bar layoutIfNeeded];
        CGFloat full = bar.bounds.size.height, row = full - 52 - 20 * sub;
        CHECK(row >= 44 && row <= 54, "the bar is a row and the large title (%g)", full);
        UILabel *title = nil;
        for (UIView *clip in bar.subviews) for (UIView *v in clip.subviews) if ([v.accessibilityIdentifier isEqual:@"nav-large-title"]) title = (UILabel *)v;
        NSRange shown;
        if (!sub) {
            /* On a 2x screen a centred label can start halfway through a
               pixel in a 3x bitmap. Compare the isolated label and the bar
               at the same sample positions, and also at the native scale. */
            CGPoint start = [title convertPoint:CGPointZero toView:bar];
            for (int scale = 3; scale >= (int)UIScreen.mainScreen.scale; --scale) {
                CGFloat top = start.y * scale;
                NSRange own = phased_rows(title, 0, 200, NO, scale, (top - floor(top)) / scale);
                shown = ink_rows(bar, start.x, 200, NO, scale);
                CHECK(own.length > (NSUInteger)(20 * scale) && shown.length == own.length &&
                      shown.location == (NSUInteger)floor(top) + own.location,
                      "the title's letters are whole at %dx (%lu of %lu px, from %lu)", scale,
                      (unsigned long)shown.length, (unsigned long)own.length, (unsigned long)shown.location);
            }
        } else {
            shown = rows(bar, title.frame.origin.x + 2, 130, YES);
            CHECK(shown.length == 60, "and so is the view under them (%lu of 60 px)", (unsigned long)shown.length);

            UIView *shared = home.navigationItem.largeSubtitleView;
            home.navigationItem.largeSubtitleView = nil;
            home.navigationItem.subtitleView = shared;
            CGFloat inset = 0;
            for (int pass = 0; pass < 3; pass++) {
                BOOL rtl = pass == 1;
                bar.semanticContentAttribute = rtl ? UISemanticContentAttributeForceRightToLeft : UISemanticContentAttributeForceLeftToRight;
                [bar layoutIfNeeded];
                CGRect heading = [title convertRect:title.bounds toView:bar];
                CGRect subtitle = [shared convertRect:shared.bounds toView:bar];
                if (!pass) inset = CGRectGetMinX(heading);
                CGFloat edge = rtl ? CGRectGetMaxX(bar.bounds) - CGRectGetMaxX(subtitle) : CGRectGetMinX(subtitle);
                CHECK([shared isDescendantOfView:bar] && [title isDescendantOfView:bar] &&
                      CGRectGetMinY(subtitle) > CGRectGetMinY(heading) && fabs(edge - inset) < .01,
                      "shared subtitle below large title, %s pass %d (inset %g, expected %g)",
                      rtl ? "RTL" : "LTR", pass + 1, edge, inset);
            }
            home.navigationItem.subtitleView = nil;
            home.navigationItem.largeSubtitleView = shared;
        }
        for (int left = 12; left >= 0; left -= 2) {
            scroll.contentOffset = CGPointMake(0, full - row - left - top);
            [bar layoutIfNeeded];
            CHECK(fabs(bar.bounds.size.height - row - left) < .01, "%d points of the large title are left (%g)", left, bar.bounds.size.height - row);
            if (sub) {
                shown = rows(bar, title.frame.origin.x + 2, 130, YES);
                CHECK(!shown.length || shown.location >= row * 3, "none of it is over the row (%lu px at %lu)", (unsigned long)shown.length, (unsigned long)shown.location);
            }
        }
        CHECK(title.superview.hidden, "and in the end nothing");
    }
    window.hidden = YES;
}

/* A fitted line can be shorter than ceil(font.lineHeight). Taps use the measured rows even far down the field. */
static void fitted_line_taps(void) {
    UITextField *v = [[UITextField alloc] initWithFrame:CGRectMake(0, 0, 240, 460)];
    [v _isim_setLineLimitMin:1 max:0];
    v.font = [UIFont systemFontOfSize:17];
    NSMutableString *s = [NSMutableString string];
    for (int i = 0; i < 18; i++) [s appendString:@"A פה\n"];
    v.text = s;
    for (NSInteger i = 1; i < s.length; i += 5) {
        UITextPosition *p = [v positionFromPosition:v.beginningOfDocument offset:i];
        CGRect c = [v caretRectForPosition:p];
        UITextPosition *hit = [v closestPositionToPoint:CGPointMake(CGRectGetMidX(c), CGRectGetMidY(c))];
        NSInteger offset = [v offsetFromPosition:v.beginningOfDocument toPosition:hit];
        CHECK(offset == i, "tap on multiline caret %ld returns %ld", (long)i, (long)offset);
    }
}

static void check_gap(UIView *above, UIView *below, CGFloat expected, const char *what) {
    CGFloat gap = CGRectGetMinY(below.frame) - CGRectGetMaxY(above.frame);
    CHECK(fabs(gap - expected) < .01, "%s (gap %g, expected %g)", what, gap, expected);
}

static void stack_spacing(void) {
    UIView *first = [UIView new], *middle = [UIView new], *last = [UIView new];
    UIStackView *stack = [[UIStackView alloc] initWithArrangedSubviews:@[first, middle, last]];
    stack.frame = CGRectMake(0, 0, 80, 150);
    stack.axis = UILayoutConstraintAxisVertical;
    stack.distribution = UIStackViewDistributionFillEqually;
    stack.spacing = 6;
    [stack setCustomSpacing:12 afterView:first];
    [stack setCustomSpacing:18 afterView:middle];
    [stack layoutIfNeeded];
    check_gap(middle, last, 18, "the middle view has its custom gap");

    middle.hidden = YES;
    [stack layoutIfNeeded];
    check_gap(first, last, 12, "hiding the middle view leaves the first view's gap");
    middle.hidden = NO;
    [stack layoutIfNeeded];
    check_gap(middle, last, 18, "showing the middle view restores its custom gap");

    [stack removeArrangedSubview:middle];
    CHECK(middle.superview == stack && stack.arrangedSubviews.count == 2,
          "removing an arrangement leaves its view in the hierarchy");
    [stack insertArrangedSubview:middle atIndex:0];
    [stack layoutIfNeeded];
    CHECK([stack customSpacingAfterView:middle] == UIStackViewSpacingUseDefault,
          "removing an arrangement clears its custom spacing");
    check_gap(middle, first, 6, "reinserting a removed arrangement uses the default gap at the new position");
    check_gap(first, last, 12, "the other custom gap survives removal and insertion");

    [first removeFromSuperview];
    CHECK(stack.arrangedSubviews.count == 2, "removing a subview also removes its arrangement");
    [stack insertArrangedSubview:first atIndex:1];
    [stack layoutIfNeeded];
    CHECK([stack customSpacingAfterView:first] == UIStackViewSpacingUseDefault,
          "detaching a subview clears its custom spacing");
    check_gap(first, last, 6, "reinserting a detached subview uses the stack's default gap");
}

/* The final character's logical trailing edge can be on the left. */
static CGRect text_view_last_letter(UITextView *v, int tk, BOOL rtl) {
    NSRange last = [v.text rangeOfComposedCharacterSequenceAtIndex:v.text.length - 1];
    UITextPosition *end = v.endOfDocument, *start = [v positionFromPosition:end offset:-(NSInteger)last.length];
    UITextRange *range = [v textRangeFromPosition:start toPosition:end];
    CGRect a = [v caretRectForPosition:start], b = [v caretRectForPosition:end];
    CGFloat x = CGRectGetMidX(a), dx = CGRectGetMidX(b) - x;
    CGRect box = [v firstRectForRange:range];
    NSArray<UITextSelectionRect *> *pieces = [v selectionRectsForRange:range];
    NSString *sample = [v.text stringByReplacingOccurrencesOfString:@"\n" withString:@"\\n"];
    CHECK((rtl ? dx < -1 : dx > 1) && fabs(box.size.width - fabs(dx)) < .01 &&
          fabs(CGRectGetMidX(box) - (x + dx / 2)) < .01 && fabs(CGRectGetMidY(box) - CGRectGetMidY(b)) < .01,
          "TextKit %d '%s' last letter spans the carets (%g to %g, width %g)", tk, sample.UTF8String, x, x + dx, box.size.width);
    CHECK(pieces.count == 1 && CGRectEqualToRect(pieces.firstObject.rect, box),
          "TextKit %d '%s' selection matches the last letter (%lu pieces)", tk, sample.UTF8String, (unsigned long)pieces.count);
    for (int side = 0; side < 2; side++) {
        CGPoint q = CGPointMake(x + dx * (side ? .75 : .25), CGRectGetMidY(a));
        UITextPosition *hit = [v closestPositionToPoint:q];
        NSInteger offset = hit ? [v offsetFromPosition:start toPosition:hit] : -1;
        CHECK(offset == (side ? (NSInteger)last.length : 0),
              "TextKit %d '%s' tap near %s returns offset %ld", tk, sample.UTF8String, side ? "end" : "start", (long)offset);
    }
    return box;
}
static UITextRange *text_view_range(UITextView *v, NSInteger i, NSInteger j) {
    UITextPosition *start = v.beginningOfDocument;
    return [v textRangeFromPosition:[v positionFromPosition:start offset:i]
                        toPosition:[v positionFromPosition:start offset:j]];
}

static void text_view_runs(UITextView *v, int tk) {
    for (NSString *s in @[@"fi", @"e\u0301", @"A😀", @"A👩‍💻", @"אב A"]) {
        v.text = s;
        text_view_last_letter(v, tk, NO);
    }
    for (NSString *s in @[@"لا", @"سلام", @"A אב"]) {
        v.text = s;
        text_view_last_letter(v, tk, YES);
    }
    /* Adjacent selections must meet even when a ZWJ sequence has no single glyph. */
    for (NSString *s in @[@"a👩‍🐢b", @"א👩‍🐢ב"]) {
        v.text = s;
        NSInteger split = (NSInteger)s.length - 1;
        CGRect prefix = [v firstRectForRange:text_view_range(v, 0, split)];
        CGRect suffix = [v firstRectForRange:text_view_range(v, split, split + 1)];
        CGFloat gap = fmax(CGRectGetMinX(prefix), CGRectGetMinX(suffix)) - fmin(CGRectGetMaxX(prefix), CGRectGetMaxX(suffix));
        CHECK(fabs(gap) < .01, "TextKit %d adjacent selections meet after unligated emoji (gap %g)", tk, gap);
    }
    v.text = @"A אב";
    CGRect a = [v firstRectForRange:text_view_range(v, 0, 2)];
    CGRect b = [v firstRectForRange:text_view_range(v, 2, 4)];
    CGRect both = [v firstRectForRange:text_view_range(v, 0, 4)];
    CHECK(a.size.width > 1 && b.size.width > 1 && fabs(CGRectGetMaxX(a) - CGRectGetMinX(b)) < .01 &&
          CGRectEqualToRect(CGRectUnion(a, b), both), "TextKit %d mixed text selection spans both runs", tk);
    NSArray<UITextSelectionRect *> *parts = [v selectionRectsForRange:text_view_range(v, 0, 3)];
    CHECK(parts.count == 2 && CGRectEqualToRect(parts.firstObject.rect, a) &&
          CGRectGetMinX(parts.lastObject.rect) > CGRectGetMaxX(a), "TextKit %d partial mixed selection leaves a gap", tk);
    v.text = @"A אב 12";
    parts = [v selectionRectsForRange:text_view_range(v, 0, 6)];
    CGRect digit = [v firstRectForRange:text_view_range(v, 5, 6)];
    CHECK(parts.count == 2 && CGRectGetMaxX(parts.firstObject.rect) == CGRectGetMaxX(digit) &&
          CGRectGetMinX(parts.lastObject.rect) > CGRectGetMaxX(digit), "adjacent visual spans merge across logical runs");
    CHECK(parts.firstObject.containsStart && parts.firstObject.containsEnd &&
          !parts.lastObject.containsStart && !parts.lastObject.containsEnd, "one visual span contains both logical endpoints");
    v.text = @"אב AB";
    UITextRange *prefix = text_view_range(v, 0, 4);
    parts = [v selectionRectsForRange:prefix];
    CHECK(parts.count == 2 && parts.lastObject.containsStart && parts.firstObject.containsEnd &&
          CGRectEqualToRect([v firstRectForRange:prefix], parts.lastObject.rect), "RTL prefix starts in the right span");
    v.textAlignment = NSTextAlignmentRight;
    v.text = @"1 אב\nX";
    CGRect row = [v firstRectForRange:text_view_range(v, 0, 4)];
    parts = [v selectionRectsForRange:text_view_range(v, 0, 6)];
    CHECK(parts.count == 2 && CGRectGetMinX(parts.firstObject.rect) < CGRectGetMinX(row) - 10 &&
          CGRectGetMaxX(parts.firstObject.rect) == CGRectGetMaxX(row), "RTL continuation extends left after a leading digit");
    v.textAlignment = NSTextAlignmentLeft;
    v.text = @"אב\nגד";
    parts = [v selectionRectsForRange:text_view_range(v, 0, 5)];
    CGRect first = [v firstRectForRange:text_view_range(v, 0, 2)];
    CHECK(parts.count == 2 && CGRectContainsRect(parts.firstObject.rect, first) &&
          CGRectGetMinY(parts.lastObject.rect) > CGRectGetMinY(first), "TextKit %d RTL selection covers the first paragraph", tk);
    v.text = @"😀😀😀😀😀😀😀😀😀😀😀😀😀😀😀😀";
    CGFloat firstY = CGRectGetMidY([v caretRectForPosition:v.beginningOfDocument]);
    CGFloat y = firstY;
    for (NSInteger i = 0; i < (NSInteger)v.text.length; i += 2) {
        UITextRange *range = text_view_range(v, i, i + 2);
        CGRect box = [v firstRectForRange:range];
        y = CGRectGetMidY(box);
        UITextPosition *hit = [v closestPositionToPoint:CGPointMake(box.origin.x + .25 * box.size.width, y)];
        CHECK(box.size.width > 1 && hit && [v offsetFromPosition:range.start toPosition:hit] == 0,
              "TextKit %d wrapped emoji at UTF-16 offset %ld stays on its line", tk, (long)i);
    }
    CHECK(y > firstY, "TextKit %d emoji selection wraps", tk);
}
static void text_view_carets(void) {
    for (int tk = 1; tk <= 2; tk++) {
        CGRect frame = CGRectMake(0, 0, 210, 64);
        UITextView *v = tk == 1 ? [[UITextView alloc] initWithFrame:frame textContainer:nil] : [[UITextView alloc] initWithFrame:frame];
        v.font = [UIFont systemFontOfSize:18];
        v.textAlignment = NSTextAlignmentLeft;
        text_view_runs(v, tk);
        v.text = @"AB";
        text_view_last_letter(v, tk, NO);
        v.text = @"אב";
        CGRect before = text_view_last_letter(v, tk, YES);
        v.textContainerInset = UIEdgeInsetsMake(15, 11, 8, 9);
        CGRect after = text_view_last_letter(v, tk, YES);
        CHECK(fabs(after.origin.x - before.origin.x - 11) < .01 && fabs(after.origin.y - before.origin.y - 7) < .01,
              "TextKit %d selection follows text container insets", tk);
        v.contentInset = UIEdgeInsetsMake(4, 0, 5, 0);
        v.text = @"A\nB\nC\nD\nא";
        [v insertText:@"ב"];
        CHECK(v.contentOffset.y > 0 && [v.text hasSuffix:@"אב"], "TextKit %d scrolls to the inserted letter", tk);
        CGRect scrolled = text_view_last_letter(v, tk, YES);
        v.contentOffset = CGPointZero;
        CGRect unscrolled = text_view_last_letter(v, tk, YES);
        CHECK(CGRectEqualToRect(scrolled, unscrolled), "TextKit %d scrolling preserves content coordinates", tk);
        [v deleteBackward];
        text_view_last_letter(v, tk, YES);
        /* A negative advance on the i must not cut off the preceding W. */
        v.attributedText = [[NSAttributedString alloc] initWithString:@"WiWW"
            attributes:@{NSFontAttributeName: [UIFont systemFontOfSize:18], NSKernAttributeName: @-10}];
        CGRect wide = [v firstRectForRange:text_view_range(v, 0, 1)];
        CGRect tight = [v firstRectForRange:text_view_range(v, 0, 2)];
        CHECK(wide.size.width > 0 && CGRectContainsRect(tight, wide), "TextKit %d selection keeps wide glyph before negative advance", tk);
    }
}


/* iSim's settings reload walks the application's windows, even in this offscreen test. */
static void dynamic_design(void) {
    extern void isim_ui_accessibility_reload_settings(void);
    if (!UIApplication.sharedApplication) (void)[UIApplication new];
    UIWindow *window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    UILabel *label = [UILabel new];
    label.adjustsFontForContentSizeCategory = YES;
    [window addSubview:label];
    NSString *original = UIApplication.sharedApplication.preferredContentSizeCategory;
    isim_ui_accessibility_reload_settings();
    UIFontDescriptor *body = [UIFontDescriptor preferredFontDescriptorWithTextStyle:UIFontTextStyleBody];
    UIFontDescriptor *serif = [body fontDescriptorWithDesign:UIFontDescriptorSystemDesignSerif];
    UIFontDescriptor *styled = [serif fontDescriptorWithSymbolicTraits:serif.symbolicTraits | UIFontDescriptorTraitItalic |
                                                                      UIFontDescriptorTraitBold | UIFontDescriptorTraitLooseLeading];
    label.font = [UIFont fontWithDescriptor:styled size:0];
    /* Both runs start at 17 pt but follow different caps as the category changes. */
    setenv("ISIM_CONTENT_SIZE", UIContentSizeCategoryLarge.UTF8String, 1);
    isim_ui_accessibility_reload_settings();
    UIFont *base = [UIFont systemFontOfSize:17];
    UIFont *low = [UIFontMetrics.defaultMetrics scaledFontForFont:base maximumPointSize:20];
    UIFont *high = [UIFontMetrics.defaultMetrics scaledFontForFont:base maximumPointSize:28];
    NSMutableAttributedString *pair = [[NSMutableAttributedString alloc] initWithString:@"AB" attributes:@{NSFontAttributeName: low}];
    [pair addAttribute:NSFontAttributeName value:high range:NSMakeRange(1, 1)];
    UILabel *runs = [UILabel new]; runs.adjustsFontForContentSizeCategory = YES;
    runs.attributedText = pair; [window addSubview:runs];
    for (NSString *category in @[UIContentSizeCategoryAccessibilityLarge, UIContentSizeCategoryExtraSmall, original]) {
        setenv("ISIM_CONTENT_SIZE", category.UTF8String, 1);
        isim_ui_accessibility_reload_settings();
        CGFloat size = [UIFont preferredFontForTextStyle:UIFontTextStyleBody].pointSize;
        CHECK([label.font.fontDescriptor isEqual:[UIFont fontWithDescriptor:styled size:size].fontDescriptor],
              "Dynamic Type retains the serif design, weight, italic and leading at %g pt", size);
        UIFont *a = [runs.attributedText attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL];
        UIFont *b = [runs.attributedText attribute:NSFontAttributeName atIndex:1 effectiveRange:NULL];
        CHECK(a.pointSize == fmin(size, 20) && b.pointSize == fmin(size, 28),
              "adjacent fonts retain distinct Dynamic Type caps at %g pt", size);
    }
}

@interface CALayer (ReplicaClockTest)
- (BOOL)_isim_tickAnimations:(double)now;
@end
@interface ReplicaObserver : NSObject <CAAnimationDelegate>
@property(nonatomic) int stops, lateStarts;
@end
@implementation ReplicaObserver
- (void)animationDidStart:(CAAnimation *)animation { if (_stops) ++_lateStarts; }
- (void)animationDidStop:(CAAnimation *)animation finished:(BOOL)finished { if (finished) ++_stops; }
@end

static void replica_completion(void) {
    CAReplicatorLayer *group = [CAReplicatorLayer layer];
    group.instanceCount = 2;
    group.instanceDelay = 2;
    CALayer *child = [CALayer layer];
    [group addSublayer:child];
    ReplicaObserver *observer = [ReplicaObserver new];
    CABasicAnimation *fade = [CABasicAnimation animationWithKeyPath:@"opacity"];
    fade.beginTime = 10;
    fade.duration = 1;
    fade.repeatCount = 1;  /* keep the same duration under ISIM_ANIMATIONS=0 */
    fade.timeOffset = 1.5;
    fade.removedOnCompletion = NO;
    fade.delegate = observer;
    [child addAnimation:fade forKey:@"fade"];
    /* Original plays at 8.5–9.5, before beginTime. The copy plays at 10.5–11.5. */
    [child _isim_tickAnimations:9.75];
    BOOL replay = [child _isim_tickAnimations:10.75];
    CHECK(replay && observer.stops == 1 && !observer.lateStarts,
          "delayed copy plays without reopening callbacks (%d stops, %d late starts)", observer.stops, observer.lateStarts);
    [child removeAllAnimations];
}

int main(void) {
    @autoreleasepool {
        replica_completion();
        snapshot_traits(); stack_spacing();
        nested_safe_area(); nested_scroll(); custom_title_view();
        text_view_carets(); fitted_line_taps(); alert_changes();
        text_field_updates(); search_icons(); search_tokens();
        if (@available(iOS 26.0, *)) { placeholder_alignment(); segment_title_ink(); }
        color_spaces(); font_widths(); labels(); lists(); table_rows(); floating_sections(); buttons(); tab_item_replacement(); symbol_colors(); image_repaint(); image_slices(); directions(); progress(); steppers(); segments(); sheet_tint();
        if (@available(iOS 26.0, *)) { semantic_colors(); window_colors(); progress_ink(); switch_layers(); slider_edges(); slider_return(); menu_titles(); menu_light(); menu_changes(); large_titles(); sheet_detents(); sheet_refraction(); }
        dynamic_design(); date_popover();
        printf("uikit controls: %d/%d passed\n", checks - failures, checks);
    }
    return failures ? 1 : 0;
}
