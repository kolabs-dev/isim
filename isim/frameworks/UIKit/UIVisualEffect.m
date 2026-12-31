/* UIVisualEffectView: iOS materials as a real backdrop blur (host isim_gfx_backdrop_blur) under the
 * style's tint, resolved for the current light/dark appearance. Vibrancy draws content unchanged. */
#import "UIKitPrivate.h"
#include <objc/message.h>

@implementation UIVisualEffect
- (id)copyWithZone:(NSZone *)z { return self; }
@end

int isim_ui_os_major(void) { static int m; if (!m) m = isim_os_version() / 10000; return m; }
/* UIDesignRequiresCompatibility (Info.plist): under iOS 26 the app's controls and bars keep the iOS 18 design. The key
   is Apple's temporary opt-out, so it is honoured under 26 only. The app's own Liquid Glass (UIGlassEffect, SwiftUI's
   glassEffect) and the system's UI (status bar, keyboard, alerts drawn by the shell) are unchanged; so are the reported
   version and #available */
BOOL isim_ui_design_compat(void) {
    static int c = -1;
    if (c < 0) c = isim_ui_os_major() == 26 && [NSBundle.mainBundle.infoDictionary[@"UIDesignRequiresCompatibility"] boolValue];
    return c == 1;
}
BOOL isim_ui_glass(void) { return isim_ui_os_major() >= 26 && !isim_ui_design_compat(); }
int isim_ui_design_major(void) { return isim_ui_design_compat() ? 18 : isim_ui_os_major(); }
void isim_ui_draw_glass(CGRect r, CGFloat radius, UIColor *tint, int flags) {
    double t[4] = { 0, 0, 0, 0 };
    if (tint) isim_ui_rgba(tint, t);
    if (isim_ui_style() == UIUserInterfaceStyleDark) flags |= 1;
    isim_gfx_glass(r.origin.x, r.origin.y, r.size.width, r.size.height, radius, tint ? t : NULL, flags);
}

@implementation UIBlurEffect { UIBlurEffectStyle _style; }
+ (UIBlurEffect *)effectWithStyle:(UIBlurEffectStyle)style { UIBlurEffect *e = [self new]; e->_style = style; return e; }
- (UIBlurEffectStyle)_isim_style { return _style; }
@end

@implementation UIGlassEffect { UIGlassEffectStyle _style; }
+ (UIGlassEffect *)effectWithStyle:(UIGlassEffectStyle)style { UIGlassEffect *e = [self new]; e->_style = style; return e; }
- (UIGlassEffectStyle)_isim_style { return _style; }
- (id)copyWithZone:(NSZone *)z { UIGlassEffect *e = [UIGlassEffect effectWithStyle:_style]; e.interactive = _interactive; e.tintColor = _tintColor; return e; }
@end
@implementation UIGlassContainerEffect
- (id)copyWithZone:(NSZone *)z { UIGlassContainerEffect *e = [UIGlassContainerEffect new]; e.spacing = _spacing; return e; }
@end
@interface UIViewController (IsimSidebarFrame)
- (CGRect)_isim_sidebarFrameInWindow;        /* UITabBarController (UINavigation.m) */
@end
@implementation UIBackgroundExtensionView
- (instancetype)initWithFrame:(CGRect)f { if ((self = [super initWithFrame:f])) _automaticallyPlacesContentView = YES; return self; }
- (void)setContentView:(UIView *)v { [_contentView removeFromSuperview]; _contentView = v; if (v) [self addSubview:v]; [self setNeedsLayout]; }
/* the content view fills the view, and reaches under a tab bar controller's sidebar beside it (UINavigation.m) */
- (void)layoutSubviews {
    [super layoutSubviews];
    if (!_automaticallyPlacesContentView) return;
    CGRect b = self.bounds, mine = self.window ? [self convertRect:b toView:nil] : CGRectNull;
    CGFloat extend = 0;
    for (UIView *v = self.superview; v && !CGRectIsNull(mine); v = v.superview) {
        UIViewController *vc = [v _isim_viewController];
        if (![vc isKindOfClass:[UITabBarController class]] || ![vc respondsToSelector:@selector(_isim_sidebarFrameInWindow)]) continue;
        CGRect side = [(id)vc _isim_sidebarFrameInWindow];
        /* the sidebar ends at (or just before, floating) the view's leading edge: reach to the screen edge under it */
        if (!CGRectIsNull(side) && CGRectGetMinX(mine) > 0 && CGRectGetMaxX(side) <= CGRectGetMinX(mine) + 1 && CGRectGetMaxX(side) >= CGRectGetMinX(mine) - 24) extend = CGRectGetMinX(mine);
        break;
    }
    _contentView.frame = CGRectMake(b.origin.x - extend, b.origin.y, b.size.width + extend, b.size.height);
    self.clipsToBounds = NO;
}
- (CGFloat)_isim_extension { return -_contentView.frame.origin.x; }
@end

@implementation UIVibrancyEffect { UIBlurEffect *_blur; UIVibrancyEffectStyle _vstyle; }
+ (UIVibrancyEffect *)effectForBlurEffect:(UIBlurEffect *)b { return [self effectForBlurEffect:b style:UIVibrancyEffectStyleLabel]; }
+ (UIVibrancyEffect *)effectForBlurEffect:(UIBlurEffect *)b style:(UIVibrancyEffectStyle)s { UIVibrancyEffect *e = [self new]; e->_blur = b; e->_vstyle = s; return e; }
- (UIVibrancyEffectStyle)_isim_style { return _vstyle; }
- (UIBlurEffect *)_isim_blur { return _blur; }
/* the color vibrant content is drawn in (adapted: content keeps its shape and alpha, takes this color): light or
   dark after the blur style (its Light/Dark variants, else the current appearance) */
- (void)_isim_color:(double[4])out {
    NSInteger bs = _blur._isim_style;
    BOOL dark = (bs >= UIBlurEffectStyleSystemUltraThinMaterialDark && bs <= UIBlurEffectStyleSystemChromeMaterialDark) || bs == UIBlurEffectStyleDark ? YES
              : (bs >= UIBlurEffectStyleSystemUltraThinMaterialLight && bs <= UIBlurEffectStyleSystemChromeMaterialLight) || bs == UIBlurEffectStyleLight || bs == UIBlurEffectStyleExtraLight ? NO
              : isim_ui_style() == UIUserInterfaceStyleDark;
    static const double light[8] = { 0.80, 0.55, 0.30, 0.18, 0.20, 0.16, 0.12, 0.29 }, darkA[8] = { 0.90, 0.60, 0.35, 0.20, 0.36, 0.32, 0.24, 0.28 };
    int i = _vstyle >= 0 && _vstyle < 8 ? (int)_vstyle : 0;
    double g = dark ? 1.0 : 0.0;
    if (!dark && i <= 3) g = 0.12;                     /* light materials: dark gray text */
    out[0] = out[1] = out[2] = g; out[3] = dark ? darkA[i] : light[i];
}
@end

/* blur radius (points) and tint for a style in the given appearance */
void isim_ui_material(NSInteger style, BOOL dark, double *radius, double tint[4]) {
    *radius = 30;
    switch (style) {
    case UIBlurEffectStyleSystemUltraThinMaterialLight: dark = NO; style = UIBlurEffectStyleSystemUltraThinMaterial; break;
    case UIBlurEffectStyleSystemThinMaterialLight: dark = NO; style = UIBlurEffectStyleSystemThinMaterial; break;
    case UIBlurEffectStyleSystemMaterialLight: dark = NO; style = UIBlurEffectStyleSystemMaterial; break;
    case UIBlurEffectStyleSystemThickMaterialLight: dark = NO; style = UIBlurEffectStyleSystemThickMaterial; break;
    case UIBlurEffectStyleSystemChromeMaterialLight: dark = NO; style = UIBlurEffectStyleSystemChromeMaterial; break;
    case UIBlurEffectStyleSystemUltraThinMaterialDark: dark = YES; style = UIBlurEffectStyleSystemUltraThinMaterial; break;
    case UIBlurEffectStyleSystemThinMaterialDark: dark = YES; style = UIBlurEffectStyleSystemThinMaterial; break;
    case UIBlurEffectStyleSystemMaterialDark: dark = YES; style = UIBlurEffectStyleSystemMaterial; break;
    case UIBlurEffectStyleSystemThickMaterialDark: dark = YES; style = UIBlurEffectStyleSystemThickMaterial; break;
    case UIBlurEffectStyleSystemChromeMaterialDark: dark = YES; style = UIBlurEffectStyleSystemChromeMaterial; break;
    case UIBlurEffectStyleExtraLight: tint[0] = tint[1] = tint[2] = 0.97; tint[3] = 0.82; return;
    case UIBlurEffectStyleLight: tint[0] = tint[1] = tint[2] = 0.97; tint[3] = 0.6; return;
    case UIBlurEffectStyleDark: tint[0] = tint[1] = tint[2] = 0.11; tint[3] = 0.62; return;
    case UIBlurEffectStyleRegular: style = UIBlurEffectStyleSystemMaterial; break;
    case UIBlurEffectStyleProminent: style = UIBlurEffectStyleSystemThickMaterial; break;
    default: break;
    }
    double g, a;
    switch (style) {
    case UIBlurEffectStyleSystemUltraThinMaterial: g = dark ? 0.10 : 0.96; a = dark ? 0.40 : 0.36; *radius = 24; break;
    case UIBlurEffectStyleSystemThinMaterial: g = dark ? 0.12 : 0.97; a = dark ? 0.58 : 0.56; break;
    case UIBlurEffectStyleSystemThickMaterial: g = dark ? 0.10 : 0.96; a = dark ? 0.86 : 0.88; break;
    case UIBlurEffectStyleSystemChromeMaterial: g = dark ? 0.15 : 0.96; a = dark ? 0.78 : 0.78; break;
    default: g = dark ? 0.155 : 1; a = dark ? 0.72 : 0.755; break;      /* systemMaterial */
    }
    tint[0] = tint[1] = tint[2] = g; tint[3] = a;
}

/* The system materials from iOS 26: a Gaussian blur (points) of the toned backdrop. All of them keep a constant share
   of the backdrop's colour differences and bend its luma along a cubic. Fitted to phone screenshots of flat colours,
   grey ramps and stripes with the tone applied after the initial downsample. Light then dark. */
struct material { double sigma, tone[5], share, more[6]; };         /* share: of a second, wider blur with its own tone */
static const struct material *system_material(NSInteger style, BOOL dark) {
    static const struct material m[5][2] = {
        { { 22.3, {  .3441,  .5502,  .1203, -.0546,  .0018 } }, { 22.3, {  .1215,  .5526, -.0845,  .1770, -.0723 } } },   /* ultra thin */
        { {   30, {  .5541,  .5418,  .0543, -.3373,  .1477 } }, {   30, {  .1196,  .5441, -.1302, -.1992,  .1571 } } },   /* thin */
        { {   30, {  .7742,  .3752, -.2752,  .3516, -.2647 } }, {   30, {  .1196,  .3783,  .0931, -.5695,  .3035 } } },   /* regular */
        { {   45, {  .9140,  .1806, -.1584,  .1760, -.1519 } }, {   45, {  .1224,  .1812, -.0062, -.2141,  .0632 } } },   /* thick */
        { { 22.3, {  .7005,  .2750,  .1930,  .2395, -.4390 } }, { 22.3, {  .0736,  .4997,  .3813, -1.1560,  .5414 } } },   /* chrome */
    };
    /* A navigation bar over scrolled content: the content stays readable as shapes, in a wide glow of its colours. Light is fitted to
       a phone; dark has no measurement and keeps the earlier chrome estimate. */
    static const struct material bar[2] = {
        { 4, { .615, .476, -.104, 0, 0 }, .5, { 30, .761, .774, -.534, 0, 0 } },
        { 4, { .075, .493, .379, -1.145, .541 }, .5, { 30, .075, .493, .379, -1.145, .541 } },
    };
    if (style == IsimBarMaterial) return &bar[dark];
    switch (style) {
    case UIBlurEffectStyleSystemUltraThinMaterial: case UIBlurEffectStyleSystemUltraThinMaterialLight: case UIBlurEffectStyleSystemUltraThinMaterialDark: return &m[0][dark];
    case UIBlurEffectStyleSystemThinMaterial: case UIBlurEffectStyleSystemThinMaterialLight: case UIBlurEffectStyleSystemThinMaterialDark: return &m[1][dark];
    case UIBlurEffectStyleRegular: case UIBlurEffectStyleSystemMaterial: case UIBlurEffectStyleSystemMaterialLight: case UIBlurEffectStyleSystemMaterialDark: return &m[2][dark];
    case UIBlurEffectStyleProminent: case UIBlurEffectStyleSystemThickMaterial: case UIBlurEffectStyleSystemThickMaterialLight: case UIBlurEffectStyleSystemThickMaterialDark: return &m[3][dark];
    case UIBlurEffectStyleSystemChromeMaterial: case UIBlurEffectStyleSystemChromeMaterialLight: case UIBlurEffectStyleSystemChromeMaterialDark: return &m[4][dark];
    default: return NULL;
    }
}

@interface __IsimEffectContentView : UIView
@end
@interface UIVibrancyEffect (IsimVibrancy)
- (void)_isim_color:(double[4])out;
@end
@implementation __IsimEffectContentView
/* inside a vibrancy effect view the content is drawn as a mask for the vibrant color */
- (void)_isim_render {
    UIVisualEffectView *ev = (UIVisualEffectView *)self.superview;
    if (![ev isKindOfClass:[UIVisualEffectView class]] || ![ev.effect isKindOfClass:[UIVibrancyEffect class]] || self.hidden) { [super _isim_render]; return; }
    CGRect f = self.frame; double c[4];
    [(UIVibrancyEffect *)ev.effect _isim_color:c];
    isim_gfx_push_group();
    isim_gfx_fill_rounded(f.origin.x, f.origin.y, f.size.width, f.size.height, 0, c);
    isim_gfx_push_group();
    [super _isim_render];
    isim_gfx_pop_group_masked(1);
}
@end

@interface UIVisualEffectView (IsimGlass)
- (BOOL)_isim_pressed;
@end
@implementation UIVisualEffectView { UIView *_content; BOOL _isim_pressed; }
- (instancetype)initWithEffect:(UIVisualEffect *)effect {
    if ((self = [super initWithFrame:CGRectZero])) {
        _effect = effect;
        _content = [[__IsimEffectContentView alloc] initWithFrame:CGRectZero];
        _content.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        [super addSubview:_content];
    }
    return self;
}
- (instancetype)initWithFrame:(CGRect)frame { if ((self = [self initWithEffect:nil])) self.frame = frame; return self; }
- (instancetype)initWithCoder:(NSCoder *)c { extern id isim_ib_init_with_coder(id, NSCoder *); return isim_ib_init_with_coder(self, c); }   /* UIStoryboard.m */
- (UIView *)contentView { return _content; }
- (void)setEffect:(UIVisualEffect *)e { _effect = e; isim_ui_set_needs_display(); }
- (void)layoutSubviews { [super layoutSubviews]; _content.frame = self.bounds; }
- (void)touchesBegan:(NSSet *)t withEvent:(UIEvent *)e { if ([_effect isKindOfClass:[UIGlassEffect class]] && ((UIGlassEffect *)_effect).interactive) { _isim_pressed = YES; isim_ui_set_needs_display(); } [super touchesBegan:t withEvent:e]; }
- (void)touchesEnded:(NSSet *)t withEvent:(UIEvent *)e { if (_isim_pressed) { _isim_pressed = NO; isim_ui_set_needs_display(); } [super touchesEnded:t withEvent:e]; }
- (void)touchesCancelled:(NSSet *)t withEvent:(UIEvent *)e { if (_isim_pressed) { _isim_pressed = NO; isim_ui_set_needs_display(); } [super touchesCancelled:t withEvent:e]; }
- (BOOL)_isim_pressed { return _isim_pressed; }
/* the glass container effect view this glass view is drawn by (its glass is merged with its neighbours') */
- (UIVisualEffectView *)_isim_glassContainer {
    for (UIView *v = self.superview; v; v = v.superview)
        if ([v isKindOfClass:[UIVisualEffectView class]]) {
            UIVisualEffect *e = ((UIVisualEffectView *)v).effect;
            if ([e isKindOfClass:[UIGlassContainerEffect class]]) return (UIVisualEffectView *)v;
            if ([e isKindOfClass:[UIGlassEffect class]]) return nil;      /* glass inside glass draws itself */
        }
    return nil;
}
/* interactive glass grows a little while touched, like iOS */
static CGRect pressed_rect(CGRect r, BOOL pressed) {
    if (!pressed) return r;
    CGFloat g = fmin(6, fmax(2, fmin(r.size.width, r.size.height) * 0.06));
    return CGRectInset(r, -g, -g);
}
/* a container's glass elements: the UIGlassEffect views in its content (not inside another container or glass) */
static void collect_glass(UIView *v, UIVisualEffectView *container, NSMutableArray *out) {
    for (UIView *s in v.subviews) {
        if (s.hidden) continue;
        if ([s isKindOfClass:[UIVisualEffectView class]]) {
            UIVisualEffect *e = ((UIVisualEffectView *)s).effect;
            if ([e isKindOfClass:[UIGlassEffect class]]) { [out addObject:s]; continue; }
            if ([e isKindOfClass:[UIGlassContainerEffect class]]) continue;
        }
        collect_glass(s, container, out);
    }
}
- (void)_isim_drawGlassContainer {
    NSMutableArray<UIVisualEffectView *> *els = [NSMutableArray array];
    collect_glass(_content, self, els);
    if (!els.count) return;
    NSUInteger n = els.count, k = 0;
    double *shapes = calloc(n * 5, sizeof *shapes), *tints = calloc(n * 4, sizeof *tints);
    int *pressed = calloc(n, sizeof *pressed), flags = isim_ui_style() == UIUserInterfaceStyleDark ? 1 : 0;
    for (UIVisualEffectView *ev in els) {
        CGFloat alpha = 1, radius = 0, a;
        CGRect r = [ev _isim_presentedFrame:&alpha radius:&radius];
        for (UIView *p = ev.superview; p && p != self && alpha > 0.01; p = p.superview) {
            CGRect pf = [p _isim_presentedFrame:&a radius:NULL];
            alpha *= a;
            r = CGRectOffset(r, pf.origin.x - p.bounds.origin.x, pf.origin.y - p.bounds.origin.y);
        }
        if (alpha <= 0.01 || r.size.width <= 0 || r.size.height <= 0) continue;
        UIGlassEffect *g = (UIGlassEffect *)ev.effect;
        r = pressed_rect(CGRectOffset(r, -self.bounds.origin.x, -self.bounds.origin.y), [ev _isim_pressed]);
        shapes[5 * k] = r.origin.x; shapes[5 * k + 1] = r.origin.y; shapes[5 * k + 2] = r.size.width; shapes[5 * k + 3] = r.size.height;
        shapes[5 * k + 4] = radius;
        if (g.tintColor) isim_ui_rgba(g.tintColor, tints + 4 * k);
        pressed[k] = [ev _isim_pressed];
        if (g._isim_style == UIGlassEffectStyleClear) flags |= 2;
        k++;
    }
    if (k) isim_gfx_glass_shapes((int)k, shapes, tints, pressed, ((UIGlassContainerEffect *)_effect).spacing, flags);
    free(shapes); free(tints); free(pressed);
}
int isim_ui_backdrop_transfer(UIVisualEffectView *view, double *sigma, double *tone) {
    if (![view.effect isKindOfClass:UIBlurEffect.class]) return 0;
    NSInteger style = ((UIBlurEffect *)view.effect)._isim_style;
    double radius, tint[4];
    isim_ui_material(style, isim_ui_style() == UIUserInterfaceStyleDark, &radius, tint);
    const struct material *m = system_material(style, tint[0] < .5);
    if (!m || m->share || m->sigma <= 0) return 0;
    *sigma = m->sigma;
    memcpy(tone, m->tone, sizeof m->tone);
    return 1;
}
- (BOOL)_isim_contentCastsShadow { return [_effect isKindOfClass:[UIGlassEffect class]]; }
- (void)_isim_drawContent {
    if ([_effect isKindOfClass:[UIGlassContainerEffect class]]) { [self _isim_drawGlassContainer]; return; }
    if ([_effect isKindOfClass:[UIGlassEffect class]]) {
        if ([self _isim_glassContainer]) return;                  /* drawn, merged, by its container */
        UIGlassEffect *g = (UIGlassEffect *)_effect; CGSize s = self.bounds.size;
        CGRect r = self.clipsToBounds ? CGRectMake(0, 0, s.width, s.height) : pressed_rect(CGRectMake(0, 0, s.width, s.height), _isim_pressed);
        BOOL clear = g._isim_style == UIGlassEffectStyleClear;
        isim_ui_draw_glass(r, [self _isim_uniformRadius], g.tintColor,
                           (clear ? 2 : 0) | (_isim_pressed ? 8 : 0));
        return;
    }
    if ([_effect isKindOfClass:[UIColorEffect class]]) {          /* a solid colour */
        UIColor *c = ((UIColorEffect *)_effect)._isimColor; if (!c) return;
        double rgba[4]; isim_ui_rgba(c, rgba); CGSize s = self.bounds.size;
        isim_gfx_fill_rounded(0, 0, s.width, s.height, self.layer.cornerRadius, rgba);
        return;
    }
    if (![_effect isKindOfClass:[UIBlurEffect class]]) return;
    double radius, tint[4];
    NSInteger style = ((UIBlurEffect *)_effect)._isim_style;
    isim_ui_material(style, isim_ui_style() == UIUserInterfaceStyleDark, &radius, tint);
    CGSize s = self.bounds.size; double corner = self.layer.cornerRadius;
    BOOL dark = tint[0] < .5;   /* includes explicit light and dark variants */
    const struct material *m = system_material(style, dark);
    // Classic and glass system materials share the same opaque fallback.
    if (m && UIAccessibilityIsReduceTransparencyEnabled()) {
        double base = dark ? .20 : 1, fill[] = {base, base, base, 1};
        isim_gfx_fill_rounded(0, 0, s.width, s.height, corner, fill);
        return;
    }
    if (m && isim_ui_glass()) {
        double tone[5], more[6];
        memcpy(tone, m->tone, sizeof tone); memcpy(more, m->more, sizeof more);
        if (UIAccessibilityIsDarkerSystemColorsEnabled()) {
            for (int k = 0; k < 2; k++) {
                double pass = 0, *of = k ? more + 1 : tone;
                for (int i = 1; i < 5; i++) { pass += .4 * of[i]; of[i] *= .6; }
                if (!dark) of[0] += pass;      /* white stays white; in dark black stays black */
            }
        }
        if (isim_gfx_backdrop_tones(0, 0, s.width, s.height, corner, m->sigma, tone, m->share, more)) return;
        /* without a backdrop to read, such as on a PDF page: the plain tint */
    }
    isim_gfx_backdrop_blur(0, 0, s.width, s.height, corner, radius);
    isim_gfx_fill_rounded(0, 0, s.width, s.height, corner, tint);
}
@end
