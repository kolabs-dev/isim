/* UISlider, UIStepper, UISegmentedControl, UIProgressView, UIActivityIndicatorView, UIPageControl,
 * UIMenu (pop-up menus as UIKit shows for UIButton.menu) and CADisplayLink — drawn with iOS 17 metrics. */
#import "UIKitPrivate.h"
#include <math.h>

static UIColor *tint_of(UIView *v) { return v.tintColor ?: UIColor.systemBlueColor; }
static void fill(UIColor *c, double x, double y, double w, double h, double r, double alpha) {
    double rgba[4]; isim_ui_paint_rgba(c, rgba); rgba[3] *= alpha;
    isim_gfx_fill_rounded(x, y, w, h, r, rgba);
}

/* r with its edges on whole device pixels, where Core Animation puts a plain layer's edges */
static CGRect on_pixels(UIView *v, CGRect r) {
    /* Converting an axis-aligned bounding box back through a rotation or shear expands it. */
    for (UIView *p = v; p; p = p.superview) {
        CGAffineTransform t = p.transform;
        if (t.b || t.c || !t.a || !t.d) return r;
    }
    CGFloat px = v.window.screen.scale ?: UIScreen.mainScreen.scale;
    CGRect w = [v convertRect:r toView:nil];
    CGFloat x = round(w.origin.x * px) / px, y = round(w.origin.y * px) / px;
    return [v convertRect:CGRectMake(x, y, round(CGRectGetMaxX(w) * px) / px - x, round(CGRectGetMaxY(w) * px) / px - y) fromView:nil];
}

/* ================= UISlider ================= */
/* Round caps are paths. Integrate the straight part of the rail in
   device space so a fractional edge covers the same fraction on either
   side, including inside a curved parent clip. Use the active CTM, not
   the window scale: a bitmap, preview or animated layer can differ. */
static void slider_fill(BOOL smooth, UIColor *color, double x, double y, double w, double h, double r, double alpha) {
    if (!smooth) { fill(color, x, y, w, h, r, alpha); return; }
    if (!(w > 0 && h > 0)) return;
    double rgba[4]; isim_ui_paint_rgba(color, rgba); rgba[3] *= alpha;
    CGAffineTransform m = CGContextGetCTM(isim_cg_current_context());
    if (!m.b && !m.c && m.a > 0 && m.d && w > 2 * h) {
        double left = (ceil((x + h) * m.a + m.tx) - m.tx) / m.a;
        double right = (floor((x + w - h) * m.a + m.tx) - m.tx) / m.a;
        double y0 = y * m.d + m.ty, y1 = (y + h) * m.d + m.ty;
        double top = fmin(y0, y1), bottom = fmax(y0, y1);
        if (left < right && floor(bottom) >= ceil(top)) {
            /* The joins with the caps fall on whole pixels. */
            isim_gfx_save();
            isim_path_begin();
            isim_path_rect(x - h, y - h, left - x + h, 3 * h, 0);
            isim_path_rect(right, y - h, x + w + h - right, 3 * h, 0);
            isim_gfx_clip_path();
            isim_path_begin(); isim_path_rect(x, y, w, h, r); isim_path_fill(rgba);
            isim_gfx_restore();
            double edges[] = { floor(top), ceil(top), floor(bottom), ceil(bottom) };
            double opacity = rgba[3];
            for (int i = 0; i < 3; i++) {
                double a = edges[i], b = edges[i + 1];
                if (a >= b) continue;
                double local = ((m.d > 0 ? a : b) - m.ty) / m.d;
                rgba[3] = opacity * (fmin(b, bottom) - fmax(a, top)) / (b - a);
                isim_gfx_fill_rounded(left, local, right - left, (b - a) / fabs(m.d), 0, rgba);
            }
            isim_path_begin();
            return;
        }
    }
    isim_path_begin(); isim_path_rect(x, y, w, h, r); isim_path_fill(rgba); isim_path_begin();
}

/* iOS 17/18: 4 pt track, 28 pt round white thumb. iOS 26/27 (Liquid Glass): 6 pt track, a 37 x 24 white capsule thumb
   that turns into clear glass and grows while dragged; stepped sliders (trackConfiguration) show tick dots; the
   thumbless style is a thicker track the finger drags anywhere. */
@implementation UISliderTick
+ (BOOL)supportsSecureCoding { return YES; }
+ (instancetype)tickWithPosition:(float)position title:(NSString *)title image:(UIImage *)image {
    UISliderTick *t = [self new]; t->_position = position; t.title = title; t.image = image; return t;
}
- (id)copyWithZone:(NSZone *)z { return [UISliderTick tickWithPosition:_position title:_title image:_image]; }
- (BOOL)isEqual:(id)o { return [o isKindOfClass:[UISliderTick class]] && ((UISliderTick *)o)->_position == _position && [((UISliderTick *)o).title ?: @"" isEqual:_title ?: @""] && ((UISliderTick *)o).image == _image; }
- (NSUInteger)hash { return (NSUInteger)(_position * 1000) ^ _title.hash; }
- (void)encodeWithCoder:(NSCoder *)c { [c encodeFloat:_position forKey:@"position"]; [c encodeObject:_title forKey:@"title"]; [c encodeObject:_image forKey:@"image"]; }
- (instancetype)initWithCoder:(NSCoder *)c {
    if ((self = [super init])) { _position = [c decodeFloatForKey:@"position"]; _title = [c decodeObjectOfClass:[NSString class] forKey:@"title"]; _image = [c decodeObjectOfClass:[UIImage class] forKey:@"image"]; }
    return self;
}
@end
@implementation UISliderTrackConfiguration
+ (BOOL)supportsSecureCoding { return YES; }
- (instancetype)init { if ((self = [super init])) { _allowsTickValuesOnly = YES; _maximumEnabledValue = 1; _ticks = @[]; } return self; }
+ (instancetype)configurationWithNumberOfTicks:(NSInteger)n {
    NSMutableArray *t = [NSMutableArray array];
    for (NSInteger i = 0; i < n; i++) [t addObject:[UISliderTick tickWithPosition:n > 1 ? (float)i / (float)(n - 1) : 0 title:nil image:nil]];
    return [self configurationWithTicks:t];
}
+ (instancetype)configurationWithTicks:(NSArray<UISliderTick *> *)ticks {
    UISliderTrackConfiguration *c = [self new];
    c->_ticks = [[ticks ?: @[] copy] sortedArrayUsingComparator:^NSComparisonResult(UISliderTick *a, UISliderTick *b) { return a.position < b.position ? NSOrderedAscending : a.position > b.position ? NSOrderedDescending : NSOrderedSame; }];
    return c;
}
- (id)copyWithZone:(NSZone *)z {
    UISliderTrackConfiguration *c = [UISliderTrackConfiguration configurationWithTicks:_ticks];
    c.allowsTickValuesOnly = _allowsTickValuesOnly; c.neutralValue = _neutralValue; c.minimumEnabledValue = _minimumEnabledValue; c.maximumEnabledValue = _maximumEnabledValue;
    return c;
}
- (BOOL)isEqual:(id)o {
    if (![o isKindOfClass:[UISliderTrackConfiguration class]]) return NO;
    UISliderTrackConfiguration *c = o;
    return c.allowsTickValuesOnly == _allowsTickValuesOnly && c.neutralValue == _neutralValue && c.minimumEnabledValue == _minimumEnabledValue
        && c.maximumEnabledValue == _maximumEnabledValue && [c.ticks isEqualToArray:_ticks];
}
- (NSUInteger)hash { return _ticks.count ^ (NSUInteger)(_neutralValue * 1000); }
- (void)encodeWithCoder:(NSCoder *)c {
    [c encodeBool:_allowsTickValuesOnly forKey:@"allowsTickValuesOnly"]; [c encodeFloat:_neutralValue forKey:@"neutralValue"];
    [c encodeFloat:_minimumEnabledValue forKey:@"minimumEnabledValue"]; [c encodeFloat:_maximumEnabledValue forKey:@"maximumEnabledValue"];
    [c encodeObject:_ticks forKey:@"ticks"];
}
- (instancetype)initWithCoder:(NSCoder *)c {
    if ((self = [super init])) {
        _allowsTickValuesOnly = [c decodeBoolForKey:@"allowsTickValuesOnly"]; _neutralValue = [c decodeFloatForKey:@"neutralValue"];
        _minimumEnabledValue = [c decodeFloatForKey:@"minimumEnabledValue"]; _maximumEnabledValue = [c decodeFloatForKey:@"maximumEnabledValue"];
        _ticks = [c decodeObjectOfClasses:[NSSet setWithObjects:[NSArray class], [UISliderTick class], nil] forKey:@"ticks"] ?: @[];
    }
    return self;
}
@end

static void set_clamped_value(float *current, float value, float low, float high) {
    value = fmaxf(low, fminf(high, value));
    if (value != *current) isim_ui_set_needs_display();
    *current = value;
}

@implementation UISlider { BOOL _dragging; double _startX; float _startValue; NSMutableDictionary<NSNumber *, UIImage *> *_thumbImages, *_minTrackImages, *_maxTrackImages;
    UISliderStyle _sliderStyle; UISliderTrackConfiguration *_trackConfiguration; }
- (instancetype)initWithFrame:(CGRect)f {
    if ((self = [super initWithFrame:CGRectMake(f.origin.x, f.origin.y, f.size.width, f.size.height ?: (isim_ui_glass() ? 34 : 31))])) {
        _maximumValue = 1; _continuous = YES;
        _thumbImages = [NSMutableDictionary dictionary]; _minTrackImages = [NSMutableDictionary dictionary]; _maxTrackImages = [NSMutableDictionary dictionary];
    }
    return self;
}
- (CGFloat)_height {
    CGFloat h = isim_ui_glass() ? 34 : 31;
    for (UIImage *i in @[_minimumValueImage ?: (id)NSNull.null, _maximumValueImage ?: (id)NSNull.null, self.currentThumbImage ?: (id)NSNull.null])
        if ([i isKindOfClass:[UIImage class]]) h = fmax(h, i.size.height);
    return h;
}
- (CGSize)intrinsicContentSize { return CGSizeMake(UIViewNoIntrinsicMetric, [self _height]); }
- (CGSize)sizeThatFits:(CGSize)s { return CGSizeMake(s.width > 0 ? s.width : 118, [self _height]); }
- (void)setValue:(float)v { set_clamped_value(&_value, v, _minimumValue, _maximumValue); }
- (void)setValue:(float)v animated:(BOOL)a { self.value = v; }
/* Changing the range can move the thumb without changing the value. */
- (void)setMinimumValue:(float)v {
    if (v != _minimumValue) isim_ui_set_needs_display();
    _minimumValue = v; if (_maximumValue < v) _maximumValue = v; self.value = _value;
}
- (void)setMaximumValue:(float)v {
    if (v != _maximumValue) isim_ui_set_needs_display();
    _maximumValue = v; if (_minimumValue > v) _minimumValue = v; self.value = _value;
}
- (void)setMinimumValueImage:(UIImage *)i { _minimumValueImage = i; [self invalidateIntrinsicContentSize]; isim_ui_set_needs_display(); }
- (void)setMaximumValueImage:(UIImage *)i { _maximumValueImage = i; [self invalidateIntrinsicContentSize]; isim_ui_set_needs_display(); }
/* images: setting a thumb tint drops custom thumb images and vice versa, like UIKit */
- (void)setThumbTintColor:(UIColor *)c { _thumbTintColor = c; if (c) [_thumbImages removeAllObjects]; isim_ui_set_needs_display(); }
- (void)setMinimumTrackTintColor:(UIColor *)c { _minimumTrackTintColor = c; if (c) [_minTrackImages removeAllObjects]; isim_ui_set_needs_display(); }
- (void)setMaximumTrackTintColor:(UIColor *)c { _maximumTrackTintColor = c; if (c) [_maxTrackImages removeAllObjects]; isim_ui_set_needs_display(); }
static void set_state_image(NSMutableDictionary *d, UIImage *i, UIControlState s) { if (i) d[@(s)] = i; else [d removeObjectForKey:@(s)]; isim_ui_set_needs_display(); }
- (void)setThumbImage:(UIImage *)i forState:(UIControlState)s { set_state_image(_thumbImages, i, s); if (i) _thumbTintColor = nil; [self invalidateIntrinsicContentSize]; }
- (void)setMinimumTrackImage:(UIImage *)i forState:(UIControlState)s { set_state_image(_minTrackImages, i, s); if (i) _minimumTrackTintColor = nil; }
- (void)setMaximumTrackImage:(UIImage *)i forState:(UIControlState)s { set_state_image(_maxTrackImages, i, s); if (i) _maximumTrackTintColor = nil; }
- (UIImage *)thumbImageForState:(UIControlState)s { return _thumbImages[@(s)]; }
- (UIImage *)minimumTrackImageForState:(UIControlState)s { return _minTrackImages[@(s)]; }
- (UIImage *)maximumTrackImageForState:(UIControlState)s { return _maxTrackImages[@(s)]; }
- (UIImage *)_current:(NSDictionary *)d { return d[@(self.state)] ?: d[@(UIControlStateNormal)]; }
- (UIImage *)currentThumbImage { return [self _current:_thumbImages]; }
- (UIImage *)currentMinimumTrackImage { return [self _current:_minTrackImages]; }
- (UIImage *)currentMaximumTrackImage { return [self _current:_maxTrackImages]; }
- (UIControlState)state { return [super state] | (_dragging ? UIControlStateHighlighted : 0); }
- (UISliderStyle)sliderStyle { return _sliderStyle; }
- (void)setSliderStyle:(UISliderStyle)st { _sliderStyle = st; isim_ui_set_needs_display(); }
- (UISliderTrackConfiguration *)trackConfiguration { return [_trackConfiguration copy]; }
- (void)setTrackConfiguration:(UISliderTrackConfiguration *)c { _trackConfiguration = [c copy]; self.value = _value; isim_ui_set_needs_display(); }
- (BOOL)_glassLook { return isim_ui_glass(); }
- (BOOL)_thumbless { return _sliderStyle == UISliderStyleThumbless; }
/* the default thumb: 28 pt circle (iOS 17/18), 37 x 24 capsule (iOS 26+), or the custom image's size */
- (CGSize)_thumbSize {
    UIImage *i = self.currentThumbImage;
    if (i) return i.size;
    if ([self _thumbless]) return CGSizeZero;
    return [self _glassLook] ? CGSizeMake(37, 24) : CGSizeMake(28, 28);
}
/* Value symbols share a 20 pt slot so unequal glyph widths don't shift the thumb.
   Keep the aspect ratio of the artwork and the original size of custom bitmaps. */
static CGFloat slider_slot(UIImage *image) {
    return image.isSymbolImage ? 20 : image.size.width;
}
static CGRect slider_value_rect(UIImage *image, CGRect bounds, BOOL right) {
    if (!image) return CGRectZero;
    CGSize s = image.size;
    CGFloat slot = slider_slot(image);
    CGFloat scale = s.width > slot ? slot / s.width : 1;
    CGFloat center = right ? CGRectGetMaxX(bounds) - slot / 2 : CGRectGetMinX(bounds) + slot / 2;
    return CGRectMake(center - s.width * scale / 2, CGRectGetMidY(bounds) - s.height * scale / 2, s.width * scale, s.height * scale);
}
- (CGRect)minimumValueImageRectForBounds:(CGRect)b {
    return slider_value_rect(_minimumValueImage, b, [self _isim_isRTL]);
}
- (CGRect)maximumValueImageRectForBounds:(CGRect)b {
    return slider_value_rect(_maximumValueImage, b, ![self _isim_isRTL]);
}
- (CGRect)trackRectForBounds:(CGRect)b {
    CGFloat lead = _minimumValueImage ? slider_slot(_minimumValueImage) + 8 : 0;
    CGFloat trail = _maximumValueImage ? slider_slot(_maximumValueImage) + 8 : 0;
    if ([self _isim_isRTL]) { CGFloat t = lead; lead = trail; trail = t; }
    CGFloat th = [self _thumbless] ? 10 : [self _glassLook] ? 6 : 4;
    if ([self _glassLook] && !lead && !trail && !self.currentThumbImage) return CGRectMake(b.origin.x + lead, CGRectGetMidY(b) - th / 2, fmax(0, b.size.width - lead - trail), th);
    return CGRectMake(b.origin.x + lead + 2, CGRectGetMidY(b) - th / 2, fmax(0, b.size.width - lead - trail - 4), th);
}
- (double)_fractionOf:(float)v { return _maximumValue > _minimumValue ? ((double)v - _minimumValue) / ((double)_maximumValue - _minimumValue) : 0; }
- (double)_fraction { return [self _fractionOf:_value]; }
/* the thumb's centre at either end, in from the track's end; the iOS 26 thumb stays on the track */
- (CGFloat)_thumbInset { return fmax(0, [self _thumbSize].width / 2 - ([self _glassLook] ? 0 : 2)); }
/* the thumb's centre for a value, from the start of a track; _valueAtX: is its inverse */
- (double)_thumbCenterFor:(float)v width:(CGFloat)w {
    double f = [self _fractionOf:v]; if ([self _isim_isRTL]) f = 1 - f;
    CGFloat inset = [self _thumbInset];
    return inset + f * fmax(0, w - 2 * inset);
}
- (CGRect)thumbRectForBounds:(CGRect)b trackRect:(CGRect)r value:(float)v {
    CGSize s = [self _thumbSize];
    CGFloat x = [self _thumbCenterFor:v width:r.size.width] - s.width / 2;
    CGFloat y = CGRectGetMidY(r) - s.height / 2;
    if ([self _glassLook]) { x = round(x); y = round(y - b.origin.y) + b.origin.y; }      /* on whole points; dragging does not round */
    return CGRectMake(r.origin.x + x, y, s.width, s.height);
}
- (CGRect)_track { return [self trackRectForBounds:self.bounds]; }
- (double)_thumbX { CGRect t = [self thumbRectForBounds:self.bounds trackRect:[self _track] value:_value]; return CGRectGetMidX(t); }
- (double)_constrainedFraction:(double)f {
    UISliderTrackConfiguration *c = _trackConfiguration;
    if (c) {
        f = fmin(fmax(f, c.minimumEnabledValue), c.maximumEnabledValue);
        if (c.allowsTickValuesOnly && c.ticks.count) {
            double best = c.ticks[0].position;
            for (UISliderTick *t in c.ticks)
                if (t.position >= c.minimumEnabledValue && t.position <= c.maximumEnabledValue && fabs(t.position - f) < fabs(best - f)) best = t.position;
            f = best;
        }
    }
    return f;
}
/* the value under x: the track's thumb travel mapped to the range, clamped to the enabled range, snapped to ticks */
- (float)_valueAtX:(double)x {
    CGRect r = [self _track]; CGFloat inset = [self _thumbInset];
    double f = fmin(1, fmax(0, (x - r.origin.x - inset) / fmax(1, r.size.width - 2 * inset)));
    if ([self _isim_isRTL]) f = 1 - f;
    f = [self _constrainedFraction:f];
    return _minimumValue + f * ((double)_maximumValue - _minimumValue);
}
- (BOOL)beginTrackingWithTouch:(UITouch *)t withEvent:(UIEvent *)e {
    CGPoint p = [t locationInView:self];
    double tx = [self _thumbX];
    if (![self _thumbless] && fabs(p.x - tx) > fmax(22, [self _thumbSize].width / 2 + 6)) return NO;
    _startX = p.x; _startValue = _value;
    _dragging = YES; isim_ui_set_needs_display();
    if ([self _thumbless]) [self continueTrackingWithTouch:t withEvent:e];
    return YES;
}
- (BOOL)continueTrackingWithTouch:(UITouch *)t withEvent:(UIEvent *)e {
    double x = [t locationInView:self].x, dx = x - _startX;
    float v = _startValue;      /* avoid a round trip through the track even for a range that crosses zero */
    if ([self _thumbless]) v = [self _valueAtX:x];
    else if (dx != 0) {
        CGRect r = [self _track];
        v = [self _valueAtX:r.origin.x + [self _thumbCenterFor:_startValue width:r.size.width] + dx];
    } else if (_trackConfiguration && _value != _startValue) {
        /* Returning to the grab point after a drag must still respect ticks and enabled bounds.
           Keep the exact start value if it was already allowed. */
        double f = [self _fractionOf:_startValue], allowed = [self _constrainedFraction:f];
        if (allowed != f) v = _minimumValue + allowed * ((double)_maximumValue - _minimumValue);
    }
    if (v != _value) { self.value = v; if (_continuous) [self _isim_sendEvents:UIControlEventValueChanged withEvent:e]; }
    return YES;
}
- (void)endTrackingWithTouch:(UITouch *)t withEvent:(UIEvent *)e {
    _dragging = NO; isim_ui_set_needs_display();
    if (!_continuous && _value != _startValue) [self _isim_sendEvents:UIControlEventValueChanged withEvent:e];
}
- (void)cancelTrackingWithEvent:(UIEvent *)e { _dragging = NO; isim_ui_set_needs_display(); }
- (void)_isim_drawContent {
    CGRect b = self.bounds, tr = [self _track];
    double alpha = self.enabled ? 1 : 0.45, tx = [self _thumbX], rad = tr.size.height / 2;
    UIColor *minC = _minimumTrackTintColor ?: tint_of(self), *maxC = _maximumTrackTintColor ?: UIColor.tertiarySystemFillColor;
    if (!_maximumTrackTintColor && [self _glassLook]) maxC = [UIColor.labelColor colorWithAlphaComponent:.1];
    BOOL rtl = [self _isim_isRTL];
    if (_minimumValueImage) [_minimumValueImage _isim_drawInRect:[self minimumValueImageRectForBounds:b] tint:UIColor.secondaryLabelColor alpha:alpha];
    if (_maximumValueImage) [_maximumValueImage _isim_drawInRect:[self maximumValueImageRectForBounds:b] tint:UIColor.secondaryLabelColor alpha:alpha];
    UIImage *minI = self.currentMinimumTrackImage, *maxI = self.currentMaximumTrackImage;
    CGRect lead = CGRectMake(tr.origin.x, tr.origin.y, fmax(0, tx - tr.origin.x), tr.size.height);
    CGRect trail = CGRectMake(tx, tr.origin.y, fmax(0, CGRectGetMaxX(tr) - tx), tr.size.height);
    CGRect minR = rtl ? trail : lead, maxR = rtl ? lead : trail;
    /* Resolve the rail and its mask independently. Combining their
       clips makes the edge too opaque, especially on fractional rows. */
    BOOL smooth = [self _glassLook] && !maxI && !minI;
    if (smooth) {
        isim_gfx_save();
        isim_gfx_clip_rounded(tr.origin.x - 1, tr.origin.y - 1, tr.size.width + 2, tr.size.height + 2, 0);
        isim_gfx_push_group();
    }
    if (maxI) [maxI _isim_drawInRect:maxR tint:nil alpha:alpha];
    else slider_fill(smooth, maxC, tr.origin.x, tr.origin.y, tr.size.width, tr.size.height, rad, alpha);
    UISliderTrackConfiguration *c = _trackConfiguration;
    if (c && (c.minimumEnabledValue > 0 || c.maximumEnabledValue < 1)) {   /* outside the enabled range: dimmer */
        double x0 = tr.origin.x + tr.size.width * c.minimumEnabledValue, x1 = tr.origin.x + tr.size.width * c.maximumEnabledValue;
        if (rtl) { double a0 = CGRectGetMaxX(tr) - (x1 - tr.origin.x), a1 = CGRectGetMaxX(tr) - (x0 - tr.origin.x); x0 = a0; x1 = a1; }
        UIColor *bg = UIColor.systemBackgroundColor;
        if (x0 > tr.origin.x) slider_fill(smooth, bg, tr.origin.x, tr.origin.y, x0 - tr.origin.x, tr.size.height, rad, 0.55 * alpha);
        if (x1 < CGRectGetMaxX(tr)) slider_fill(smooth, bg, x1, tr.origin.y, CGRectGetMaxX(tr) - x1, tr.size.height, rad, 0.55 * alpha);
    }
    if (minI) [minI _isim_drawInRect:minR tint:nil alpha:alpha];
    else if (c && c.neutralValue > 0) {                                  /* the fill runs from the neutral value to the value */
        double nf = c.neutralValue; if (rtl) nf = 1 - nf;
        double nx = tr.origin.x + nf * tr.size.width, x0 = fmin(nx, tx), x1 = fmax(nx, tx);
        slider_fill(smooth, minC, x0, tr.origin.y, x1 - x0, tr.size.height, rad, alpha);
    } else slider_fill(smooth, minC, minR.origin.x, tr.origin.y, minR.size.width + (rtl ? 0 : rad), tr.size.height, rad, alpha);
    if (smooth) {
        isim_gfx_push_group();
        slider_fill(YES, UIColor.whiteColor, tr.origin.x, tr.origin.y, tr.size.width, tr.size.height, rad, 1);
        isim_gfx_pop_group_masked(1);
        isim_gfx_restore();
    }
    if (c.ticks.count && !minI && !maxI) {                             /* stepped slider: tick dots on the track */
        double dot = fmin(4, tr.size.height - 2);
        for (UISliderTick *t in c.ticks) {
            double f = rtl ? 1 - t.position : t.position, inset = fmax(rad, [self _thumbInset]);
            double x = tr.origin.x + inset + f * fmax(0, tr.size.width - 2 * inset);
            double rgba[4]; isim_ui_rgba(UIColor.systemBackgroundColor, rgba); rgba[3] *= 0.75 * alpha;
            isim_gfx_fill_ellipse(x - dot / 2, CGRectGetMidY(tr) - dot / 2, dot, dot, rgba);
        }
    }
    if ([self _thumbless]) return;
    UIImage *thumb = self.currentThumbImage;
    CGRect th = [self thumbRectForBounds:b trackRect:tr value:_value];
    if (thumb) { [thumb _isim_drawInRect:th tint:nil alpha:alpha]; return; }
    if ([self _glassLook]) {
        if (_dragging) {                                                 /* clear glass, grown, while dragged */
            CGRect g = CGRectInset(th, -th.size.width * 0.22, -th.size.height * 0.22);
            isim_ui_draw_glass(g, g.size.height / 2, _thumbTintColor, 2);
            return;
        }
        double tc[4], shadow[4] = { 0, 0, 0, .14 * alpha };
        isim_ui_paint_rgba(_thumbTintColor ?: UIColor.whiteColor, tc);
        isim_gfx_save();
        isim_gfx_clip_rounded(th.origin.x - 16, th.origin.y - 16, th.size.width + 32, th.size.height + 34, 0);
        isim_gfx_push_group();
        isim_gfx_fill_rounded(th.origin.x, th.origin.y, th.size.width, th.size.height, th.size.height / 2, (double[4]){ 0, 0, 0, 1 });
        isim_gfx_pop_group_shadow(shadow, 10, 0, 1);
        isim_gfx_restore();
        isim_gfx_fill_rounded(th.origin.x, th.origin.y, th.size.width, th.size.height, th.size.height / 2, tc);
        return;
    }
    double cx = CGRectGetMidX(th), cy = CGRectGetMidY(th);
    double shadow[4] = { 0, 0, 0, 0.12 * alpha };
    isim_gfx_fill_ellipse(cx - 14.5, cy - 13.5, 29, 29, shadow);
    double ring[4] = { 0, 0, 0, 0.06 }; isim_gfx_fill_ellipse(cx - 14.5, cy - 14.5, 29, 29, ring);
    double tc[4]; isim_ui_paint_rgba(_thumbTintColor ?: UIColor.whiteColor, tc);
    isim_gfx_fill_ellipse(cx - 14, cy - 14, 28, 28, tc);
}
@end

/* ================= UIStepper ================= */
static double stepper_width(void) { return isim_ui_glass() ? 93 : 94; }
/* Draw each sign as a single path. A layer's pixel clip cuts off fractional edges, and painting the two
   bars separately applies a disabled plus's translucent colour twice where they cross. */
static void stepper_sign(double x, double y, double length, double line, BOOL plus, UIColor *color, double alpha) {
    double rgba[4]; isim_ui_paint_rgba(color, rgba); rgba[3] *= alpha;
    isim_path_begin();
    isim_path_rect(x - length / 2, y - line / 2, length, line, line / 2);
    if (plus) isim_path_rect(x - line / 2, y - length / 2, line, length, line / 2);
    isim_path_fill(rgba); isim_path_begin();
}
@implementation UIStepper { int _pressed; }   /* -1 minus, 1 plus */
- (instancetype)initWithFrame:(CGRect)f {
    if ((self = [super initWithFrame:CGRectMake(f.origin.x, f.origin.y, stepper_width(), 32)])) { _maximumValue = 100; _stepValue = 1; _continuous = YES; _autorepeat = YES; }
    return self;
}
- (CGSize)intrinsicContentSize { return CGSizeMake(stepper_width(), 32); }
- (CGSize)sizeThatFits:(CGSize)s { return CGSizeMake(stepper_width(), 32); }
- (void)setValue:(double)v { _value = fmax(_minimumValue, fmin(_maximumValue, v)); isim_ui_set_needs_display(); }
- (void)setMinimumValue:(double)v { _minimumValue = v; self.value = _value; }
- (void)setMaximumValue:(double)v { _maximumValue = v; self.value = _value; }
- (BOOL)beginTrackingWithTouch:(UITouch *)t withEvent:(UIEvent *)e { _pressed = [t locationInView:self].x < 47 ? -1 : 1; isim_ui_set_needs_display(); return YES; }
- (void)endTrackingWithTouch:(UITouch *)t withEvent:(UIEvent *)e {
    int side = _pressed; _pressed = 0; isim_ui_set_needs_display();
    if (!CGRectContainsPoint(CGRectInset(self.bounds, -20, -20), [t locationInView:self])) return;
    double v = _value + side * _stepValue;
    if (_wraps) { if (v > _maximumValue) v = _minimumValue; else if (v < _minimumValue) v = _maximumValue; }
    v = fmax(_minimumValue, fmin(_maximumValue, v));
    if (v != _value) { self.value = v; [self _isim_sendEvents:UIControlEventValueChanged withEvent:e]; }
}
- (void)cancelTrackingWithEvent:(UIEvent *)e { _pressed = 0; isim_ui_set_needs_display(); }
- (void)_isim_drawContent {
    double r = isim_ui_glass() ? 16 : 8;                                /* iOS 26: a capsule */
    BOOL glass = isim_ui_glass(), dark = isim_ui_style() == UIUserInterfaceStyleDark;
    double top = on_pixels(self, self.bounds).origin.y, mid = top + (glass ? 16.12 : 16);
    BOOL contrast = isim_ui_current_traits().accessibilityContrast == UIAccessibilityContrastHigh;
    fill(!glass ? UIColor.tertiarySystemFillColor : dark ? [UIColor colorWithRed:235 / 255. green:235 / 255. blue:245 / 255. alpha:contrast ? .2 : .08]
         : [UIColor colorWithRed:60 / 255. green:60 / 255. blue:67 / 255. alpha:contrast ? .4 : .089], 0, top, stepper_width(), 32, r, 1);
    if (_pressed) fill(UIColor.tertiarySystemFillColor, _pressed < 0 ? 0 : 47 - glass, top, 47 - (glass && _pressed < 0), 32, r, 1);
    if (glass) fill(UIColor.tertiaryLabelColor, 46, top + 4, 1, 24, .5, 1);
    else fill(UIColor.separatorColor, 46.5, top + 8, 1, 16, 0, 1);
    BOOL canDec = self.enabled && (_wraps || _value > _minimumValue), canInc = self.enabled && (_wraps || _value < _maximumValue);
    UIColor *c = UIColor.labelColor, *off = glass ? UIColor.tertiaryLabelColor : c;       /* off: a glyph that cannot be used */
    double faint = glass ? 1 : .3, left = glass ? 23.2 : 23.5, right = glass ? 69.5 : 70.5, length = glass ? 13 : 14, line = glass ? 1.75 : 1.5;      /* the glyphs */
    if (glass && self.transform.a < 0) { double x = left; left = 93 - right; right = 93 - x; }       /* mirrored, its glyphs stay where they were */
    UIImage *dec = [self decrementImageForState:canDec ? (_pressed < 0 ? UIControlStateHighlighted : UIControlStateNormal) : UIControlStateDisabled];
    UIImage *inc = [self incrementImageForState:canInc ? (_pressed > 0 ? UIControlStateHighlighted : UIControlStateNormal) : UIControlStateDisabled];
    if (dec) [dec _isim_drawInRect:CGRectMake(round(left - dec.size.width / 2), top + round(16 - dec.size.height / 2), dec.size.width, dec.size.height) tint:canDec ? c : off alpha:canDec ? 1 : faint];   /* custom glyphs */
    else stepper_sign(left, mid, length, line, NO, canDec ? c : off, canDec ? 1 : faint);
    if (inc) [inc _isim_drawInRect:CGRectMake(round(right - inc.size.width / 2), top + round(16 - inc.size.height / 2), inc.size.width, inc.size.height) tint:canInc ? c : off alpha:canInc ? 1 : faint];
    else stepper_sign(right, mid, length, line, YES, canInc ? c : off, canInc ? 1 : faint);
}
@end

/* ================= UISegmentedControl ================= */
const NSInteger UISegmentedControlNoSegment = -1;
/* A resizable, pixel-aligned track is clipped to the continuous outline of
   its layer. Only its two end caps receive that extra antialiasing. */
static void fill_pill(UIView *v, UIColor *color) {
    CGRect b = v.bounds, on = on_pixels(v, b);
    if (CGRectIsEmpty(b) || CGRectIsEmpty(on)) return;
    double px = 1 / fmax(1, UIScreen.mainScreen.scale), r = b.size.height / 2;
    double end = fmin(round(1.528665 * r / px) * px, on.size.width / 2);
    double rgba[4]; isim_ui_rgba(color, rgba);
    isim_gfx_save();
    isim_gfx_clip_rounded(b.origin.x, b.origin.y, b.size.width, b.size.height, r);
    int curve = isim_gfx_corner_curve(2);
    for (int side = 0; side < 2; side++) {
        isim_gfx_save();
        isim_gfx_clip_rounded(on.origin.x + (side ? on.size.width - end : -px), on.origin.y - px, end + px, on.size.height + 2 * px, 0);
        isim_path_begin(); isim_path_rect(on.origin.x, on.origin.y, on.size.width, on.size.height, r);
        isim_path_fill(rgba); isim_path_begin();
        isim_gfx_restore();
    }
    isim_gfx_corner_curve(curve);
    isim_gfx_restore();
    if (on.size.width > 2 * end) isim_gfx_fill_rounded(on.origin.x + end, on.origin.y, on.size.width - 2 * end, on.size.height, 0, rgba);
}
@implementation UISegmentedControl { NSMutableArray *_items; NSMutableSet<NSNumber *> *_disabled; UIView *_thumb; NSInteger _pressedIndex; NSMutableDictionary<NSNumber *, NSNumber *> *_widths;
    NSMutableDictionary<NSNumber *, NSDictionary *> *_titleAttrs; }
- (void)setTitleTextAttributes:(NSDictionary *)a forState:(UIControlState)s {
    if (!_titleAttrs) _titleAttrs = [NSMutableDictionary dictionary];
    if (a) _titleAttrs[@(s)] = [a copy]; else [_titleAttrs removeObjectForKey:@(s)];
    [self _isim_segmentsChanged];
}
- (NSDictionary *)titleTextAttributesForState:(UIControlState)s { return _titleAttrs[@(s)]; }
- (NSDictionary *)_attrs:(UIControlState)s { return _titleAttrs[@(s)] ?: _titleAttrs[@(UIControlStateNormal)]; }
- (instancetype)initWithItems:(NSArray *)items {
    if ((self = [super initWithFrame:CGRectZero])) {
        _items = [NSMutableArray arrayWithArray:items ?: @[]]; _disabled = [NSMutableSet set]; _widths = [NSMutableDictionary dictionary];
        _selectedSegmentIndex = UISegmentedControlNoSegment; _pressedIndex = -1;
        _thumb = [[UIView alloc] initWithFrame:CGRectZero];
        _thumb.layer.cornerRadius = 7; _thumb.userInteractionEnabled = NO;   /* iOS 26: capsule (_placeThumb) */
        _thumb.layer.shadowColor = UIColor.blackColor.CGColor; _thumb.layer.shadowOpacity = isim_ui_glass() ? 0 : .12; _thumb.layer.shadowRadius = 2; _thumb.layer.shadowOffset = CGSizeMake(0, 2);
        _thumb.hidden = YES;
        [self addSubview:_thumb];
        CGSize s = [self sizeThatFits:CGSizeZero]; self.frame = CGRectMake(0, 0, s.width, s.height);
    }
    return self;
}
- (instancetype)initWithFrame:(CGRect)f { if ((self = [self initWithItems:nil])) self.frame = f; return self; }
- (UIFont *)_font:(BOOL)sel {
    UIFont *f = [self _attrs:sel ? UIControlStateSelected : UIControlStateNormal][NSFontAttributeName];
    if ([f isKindOfClass:[UIFont class]]) return f;
    if (isim_ui_glass()) return [UIFont systemFontOfSize:13 weight:sel ? UIFontWeightMedium : UIFontWeightRegular];
    return [UIFont systemFontOfSize:13 weight:sel ? UIFontWeightSemibold : UIFontWeightMedium];
}
/* the segments' titles, number or widths changed */
- (void)_isim_segmentsChanged { [self invalidateIntrinsicContentSize]; [self setNeedsLayout]; isim_ui_set_needs_display(); }
/* what is kept by segment index moves along when a segment is inserted (by 1) or removed (by -1) */
static NSUInteger moved_index(NSUInteger k, NSUInteger at, int by) {
    if (k < at) return k;
    if (by > 0) return k + 1;
    return k == at ? NSNotFound : k - 1;
}
- (void)_isim_moveSegmentsAt:(NSUInteger)at by:(int)by {
    NSMutableDictionary *widths = [NSMutableDictionary dictionary]; NSMutableSet *disabled = [NSMutableSet set];
    for (NSNumber *k in _widths) { NSUInteger to = moved_index(k.unsignedIntegerValue, at, by); if (to != NSNotFound) widths[@(to)] = _widths[k]; }
    for (NSNumber *k in _disabled) { NSUInteger to = moved_index(k.unsignedIntegerValue, at, by); if (to != NSNotFound) [disabled addObject:@(to)]; }
    _widths = widths; _disabled = disabled;
    if (_selectedSegmentIndex >= 0) {
        NSUInteger to = moved_index((NSUInteger)_selectedSegmentIndex, at, by);
        _selectedSegmentIndex = to == NSNotFound ? UISegmentedControlNoSegment : (NSInteger)to;
    }
}
- (void)setApportionsSegmentWidthsByContent:(BOOL)b { if (b == _apportionsSegmentWidthsByContent) return; _apportionsSegmentWidthsByContent = b; [self _isim_segmentsChanged]; }
- (void)setMomentary:(BOOL)b { if (b == _momentary) return; _momentary = b; [self _placeThumb]; isim_ui_set_needs_display(); }
- (CGSize)_contentSize:(NSUInteger)i {
    id it = _items[i];
    if ([it isKindOfClass:[UIImage class]]) return ((UIImage *)it).size;
    return isim_ui_measure([it description], [self _font:YES], 1000, 1);
}
/* a segment's own width: the one it was given, or its content's */
- (CGFloat)_naturalWidth:(NSUInteger)i {
    CGFloat given = _widths[@(i)].doubleValue;
    return given > 0 ? given : [self _contentSize:i].width + (isim_ui_glass() ? 18 : 24);
}
- (CGSize)intrinsicContentSize {
    if (_apportionsSegmentWidthsByContent || _widths.count) {
        CGFloat total = 0; for (NSUInteger i = 0; i < _items.count; i++) total += [self _naturalWidth:i];
        return CGSizeMake(fmax(1, ceil(total)), 32);
    }
    CGFloat w = 0; for (NSUInteger i = 0; i < _items.count; i++) w = fmax(w, isim_ui_glass() ? ceil([self _contentSize:i].width) + 18 : [self _contentSize:i].width + 24);
    return CGSizeMake(fmax(1, w * _items.count), 32);
}
- (CGSize)sizeThatFits:(CGSize)s { return [self intrinsicContentSize]; }
- (NSUInteger)numberOfSegments { return _items.count; }
/* right to left: segment 0 is on the right, as on iOS */
- (CGRect)_segmentRect:(NSUInteger)i {
    CGRect r = [self _segmentRectLTR:i];
    return [self _isim_isRTL] ? isim_ui_mirror_rect(r, self.bounds.size.width) : r;
}
- (CGRect)_segmentRectLTR:(NSUInteger)i {
    CGFloat W = self.bounds.size.width, n = fmax(1, _items.count), x = 0;
    if (_apportionsSegmentWidthsByContent || _widths.count) {
        CGFloat total = 0, ws[_items.count];
        for (NSUInteger k = 0; k < _items.count; k++) { ws[k] = [self _naturalWidth:k]; total += ws[k]; }
        CGFloat scale = total > 0 ? W / total : 1;
        for (NSUInteger k = 0; k < i; k++) x += ws[k] * scale;
        return CGRectMake(x, 0, ws[i] * scale, self.bounds.size.height);
    }
    x = floor(i * W / n);                          /* whole points; the last segment takes what is left */
    return CGRectMake(x, 0, (i + 1 < n ? floor((i + 1) * W / n) : W) - x, self.bounds.size.height);
}
- (void)_placeThumb {
    BOOL show = _selectedSegmentIndex >= 0 && (NSUInteger)_selectedSegmentIndex < _items.count && !_momentary;
    _thumb.hidden = !show;
    if (!show) return;
    _thumb.backgroundColor = _selectedSegmentTintColor ?: [UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *t) {
        return t.userInterfaceStyle == UIUserInterfaceStyleDark ? (isim_ui_glass() ? UIColor.tertiaryLabelColor : [UIColor colorWithWhite:0.39 alpha:1]) : UIColor.whiteColor; }];
    _thumb.frame = CGRectInset([self _segmentRect:(NSUInteger)_selectedSegmentIndex], 2, 2);
    _thumb.layer.cornerRadius = isim_ui_glass() ? (_thumb.frame.size.height) / 2 : 7;
}
- (void)layoutSubviews { [super layoutSubviews]; [UIView performWithoutAnimation:^{ [self _placeThumb]; }]; }
- (void)setSelectedSegmentIndex:(NSInteger)i {
    BOOL hadThumb = !_thumb.hidden;
    _selectedSegmentIndex = i < (NSInteger)_items.count ? i : UISegmentedControlNoSegment;
    if (hadThumb && self.window) [UIView animateWithDuration:0.3 delay:0 usingSpringWithDamping:0.85 initialSpringVelocity:0 options:0 animations:^{ [self _placeThumb]; } completion:nil];
    else [UIView performWithoutAnimation:^{ [self _placeThumb]; }];
    isim_ui_set_needs_display();
}
- (void)setSelectedSegmentTintColor:(UIColor *)c { _selectedSegmentTintColor = c; [self _placeThumb]; }
- (void)insertSegmentWithTitle:(NSString *)t atIndex:(NSUInteger)i animated:(BOOL)a {
    i = MIN(i, _items.count); [_items insertObject:t ?: @"" atIndex:i]; [self _isim_moveSegmentsAt:i by:1]; [self _isim_segmentInsertedAt:i];
    [self _isim_segmentsChanged];
}
- (void)insertSegmentWithImage:(UIImage *)img atIndex:(NSUInteger)i animated:(BOOL)a {
    if (!img) return;
    i = MIN(i, _items.count); [_items insertObject:img atIndex:i]; [self _isim_moveSegmentsAt:i by:1]; [self _isim_segmentInsertedAt:i];
    [self _isim_segmentsChanged];
}
- (void)removeSegmentAtIndex:(NSUInteger)i animated:(BOOL)a {
    if (i >= _items.count) return;
    [_items removeObjectAtIndex:i]; [self _isim_moveSegmentsAt:i by:-1]; [self _isim_segmentRemovedAt:i];
    [self _isim_segmentsChanged];
}
- (void)removeAllSegments {
    [_items removeAllObjects]; [_widths removeAllObjects]; [_disabled removeAllObjects]; [self _isim_segmentsRemoved];
    _selectedSegmentIndex = UISegmentedControlNoSegment; [self _isim_segmentsChanged];
}
- (void)setTitle:(NSString *)t forSegmentAtIndex:(NSUInteger)i { if (i < _items.count) { _items[i] = t ?: @""; [self _isim_segmentsChanged]; } }
- (NSString *)titleForSegmentAtIndex:(NSUInteger)i { return i < _items.count && [_items[i] isKindOfClass:[NSString class]] ? _items[i] : nil; }
- (void)setImage:(UIImage *)img forSegmentAtIndex:(NSUInteger)i { if (i < _items.count && img) { _items[i] = img; [self _isim_segmentsChanged]; } }
- (UIImage *)imageForSegmentAtIndex:(NSUInteger)i { return i < _items.count && [_items[i] isKindOfClass:[UIImage class]] ? _items[i] : nil; }
- (void)setEnabled:(BOOL)e forSegmentAtIndex:(NSUInteger)i { if (e) [_disabled removeObject:@(i)]; else [_disabled addObject:@(i)]; isim_ui_set_needs_display(); }
- (BOOL)isEnabledForSegmentAtIndex:(NSUInteger)i { return ![_disabled containsObject:@(i)]; }
/* 0: as wide as its content, the default */
- (void)setWidth:(CGFloat)w forSegmentAtIndex:(NSUInteger)i { if (w > 0) _widths[@(i)] = @(w); else [_widths removeObjectForKey:@(i)]; [self _isim_segmentsChanged]; }
- (CGFloat)_isim_explicitWidthForSegment:(NSUInteger)i { return _widths[@(i)].doubleValue; }
/* a value change also runs the selected segment's action */
- (void)_isim_sendEvents:(UIControlEvents)ev withEvent:(UIEvent *)event {
    if (ev & UIControlEventValueChanged) [self _isim_runSegmentAction];
    [super _isim_sendEvents:ev withEvent:event];
}
- (NSInteger)_indexAt:(CGPoint)p {
    BOOL rtl = [self _isim_isRTL];
    CGFloat width = self.bounds.size.width;
    for (NSUInteger i = 0; i < _items.count; i++) {
        CGFloat edge = CGRectGetMaxX([self _segmentRectLTR:i]);
        /* Mirroring turns the exclusive right edge into an inclusive left edge. */
        if (rtl ? p.x >= width - edge : p.x < edge) return (NSInteger)i;
    }
    return (NSInteger)_items.count - 1;
}
- (BOOL)beginTrackingWithTouch:(UITouch *)t withEvent:(UIEvent *)e {
    _pressedIndex = [self _indexAt:[t locationInView:self]];
    if (isim_ui_glass() && _pressedIndex == _selectedSegmentIndex && !_momentary) _thumb.alpha = 0;   /* the selection turns to glass while held */
    isim_ui_set_needs_display(); return YES;
}
- (void)endTrackingWithTouch:(UITouch *)t withEvent:(UIEvent *)e {
    NSInteger i = [self _indexAt:[t locationInView:self]];
    _pressedIndex = -1; _thumb.alpha = 1; isim_ui_set_needs_display();
    if (i < 0 || ![self isEnabledForSegmentAtIndex:(NSUInteger)i] || !CGRectContainsPoint(CGRectInset(self.bounds, -20, -20), [t locationInView:self])) return;
    if (_momentary) {                              /* shows no selection, but tells the action which segment it was */
        _selectedSegmentIndex = i;
        [self _isim_sendEvents:UIControlEventValueChanged withEvent:e];
        if (_momentary) _selectedSegmentIndex = UISegmentedControlNoSegment;
        return;
    }
    if (i != _selectedSegmentIndex) { self.selectedSegmentIndex = i; [self _isim_sendEvents:UIControlEventValueChanged withEvent:e]; }
}
- (void)cancelTrackingWithEvent:(UIEvent *)e { _pressedIndex = -1; _thumb.alpha = 1; isim_ui_set_needs_display(); }
- (BOOL)continueTrackingWithTouch:(UITouch *)t withEvent:(UIEvent *)e {
    if (_thumb.alpha == 0) {                       /* iOS 26: dragging the held glass selection moves it */
        NSInteger i = [self _indexAt:[t locationInView:self]];
        if (i >= 0 && i != _selectedSegmentIndex && [self isEnabledForSegmentAtIndex:(NSUInteger)i]) {
            _pressedIndex = i; self.selectedSegmentIndex = i; [self _isim_sendEvents:UIControlEventValueChanged withEvent:e];
        }
    }
    return YES;
}
/* The phone keeps the iOS 26 track in a premultiplied 8-bit bitmap, so its fill is rounded there before it is blended. */
static UIColor *bitmap_color(UIColor *color) {
    double c[4]; isim_ui_rgba(color, c);
    double a = round(c[3] * 255);
    if (a <= 0) return UIColor.clearColor;
    return [UIColor colorWithRed:round(c[0] * c[3] * 255) / a green:round(c[1] * c[3] * 255) / a blue:round(c[2] * c[3] * 255) / a alpha:a / 255];
}
- (void)_isim_drawContent {
    CGSize s = self.bounds.size;
    BOOL glass = isim_ui_glass();
    if (glass) fill_pill(self, bitmap_color(UIColor.tertiarySystemFillColor));
    else { CGRect t = on_pixels(self, self.bounds); fill(UIColor.tertiarySystemFillColor, t.origin.x, t.origin.y, t.size.width, t.size.height, 9, 1); }
    if (glass) {                                   /* iOS 26: no separators; a held selection is glass, a little larger */
        if (_thumb.alpha == 0 && !_thumb.hidden) {
            CGRect r = [_thumb _isim_presentedFrame:NULL radius:NULL];
            r = CGRectInset(r, -4, -4);
            isim_ui_draw_glass(r, r.size.height / 2, nil, 2);
        }
        return;
    }
    for (NSUInteger i = 0; i + 1 < _items.count; i++) {
        BOOL nearSel = (NSInteger)i == _selectedSegmentIndex || (NSInteger)i + 1 == _selectedSegmentIndex;
        CGRect r = [self _segmentRect:i];
        if (!nearSel || _momentary) fill(UIColor.separatorColor, ([self _isim_isRTL] ? CGRectGetMinX(r) : CGRectGetMaxX(r)) - 0.5, 8, 1, s.height - 16, 0, 1);
    }
}
- (void)_isim_drawOverlay {           /* titles draw above the sliding selection */
    for (NSUInteger i = 0; i < _items.count; i++) {
        CGRect r = [self _segmentRect:i];
        CGSize off = [self contentOffsetForSegmentAtIndex:i]; r = CGRectOffset(r, off.width, off.height);
        BOOL sel = (NSInteger)i == _selectedSegmentIndex && !_momentary;
        double a = (!self.enabled || ![self isEnabledForSegmentAtIndex:i]) ? 0.3 : (_pressedIndex == (NSInteger)i && !sel ? 0.5 : 1);
        id it = _items[i];
        if ([it isKindOfClass:[UIImage class]]) {
            UIImage *img = it; CGSize is = img.size;
            [img _isim_drawInRect:CGRectMake(CGRectGetMidX(r) - is.width / 2, CGRectGetMidY(r) - is.height / 2, is.width, is.height) tint:UIColor.labelColor alpha:a];
        } else {
            UIFont *f = [self _font:sel];
            BOOL own = [[self _attrs:sel ? UIControlStateSelected : UIControlStateNormal][NSFontAttributeName] isKindOfClass:[UIFont class]];      /* the app's font */
            UIColor *c = [self _attrs:sel ? UIControlStateSelected : (![self isEnabledForSegmentAtIndex:i] || !self.enabled) ? UIControlStateDisabled : UIControlStateNormal][NSForegroundColorAttributeName];
            if (![c isKindOfClass:[UIColor class]]) c = UIColor.labelColor;
            CGSize ts = isim_ui_measure([it description], f, r.size.width - 8, 1);
            CGRect at = CGRectMake(r.origin.x + isim_ui_centered(r.size.width, ts.width), r.origin.y + isim_ui_centered(r.size.height, ts.height), ts.width, ts.height);
            /* Modern segments give system titles a heavier stroke at their normal advance. */
            IsimLabelStyle ink = isim_ui_glass() && !own ? IsimLabelGrade : 0;
            isim_ui_draw_label([it description], f, c, at, NSTextAlignmentLeft, 1, a, ink);
        }
    }
}
@end

/* ================= UIProgressView ================= */
@implementation UIProgressView
- (instancetype)initWithFrame:(CGRect)f { return [super initWithFrame:CGRectMake(f.origin.x, f.origin.y, f.size.width, 4)]; }
- (instancetype)initWithProgressViewStyle:(UIProgressViewStyle)st { if ((self = [self initWithFrame:CGRectZero])) _progressViewStyle = st; return self; }
- (CGSize)intrinsicContentSize { return CGSizeMake(UIViewNoIntrinsicMetric, 4); }
- (CGSize)sizeThatFits:(CGSize)s { return CGSizeMake(s.width > 0 ? s.width : 150, 4); }
- (void)setProgress:(float)p { set_clamped_value(&_progress, p, 0, 1); }
- (void)setProgressViewStyle:(UIProgressViewStyle)s { if (s == _progressViewStyle) return; _progressViewStyle = s; isim_ui_set_needs_display(); }
- (void)setProgressTintColor:(UIColor *)c { if (isim_ui_same_color(_progressTintColor, c)) return; _progressTintColor = c; isim_ui_set_needs_display(); }
- (void)setTrackTintColor:(UIColor *)c { if (isim_ui_same_color(_trackTintColor, c)) return; _trackTintColor = c; isim_ui_set_needs_display(); }
- (void)setProgress:(float)p animated:(BOOL)a { self.progress = p; }
/* the bar grows from the leading edge */
- (CGRect)_barOfWidth:(CGFloat)w {
    CGSize s = self.bounds.size; CGRect r = CGRectMake(0, 0, w, s.height);
    return [self _isim_isRTL] ? isim_ui_mirror_rect(r, s.width) : r;
}
- (void)_isim_drawContent {
    CGSize s = self.bounds.size; double r = _progressViewStyle == UIProgressViewStyleBar ? 0 : s.height / 2;
    UIImage *track = self.trackImage, *bar = self.progressImage;          /* custom images, stretched */
    if (track || bar) {
        CGRect done = [self _barOfWidth:s.width * _progress];
        if (track) [track _isim_drawInRect:self.bounds tint:nil alpha:1];
        else fill(_trackTintColor ?: UIColor.tertiarySystemFillColor, 0, 0, s.width, s.height, r, 1);
        if (_progress <= 0) return;
        if (bar) [bar _isim_drawInRect:done tint:nil alpha:1];
        else fill(_progressTintColor ?: tint_of(self), done.origin.x, 0, done.size.width, s.height, r, 1);
        return;
    }
    CGRect t = on_pixels(self, self.bounds), f = on_pixels(self, [self _barOfWidth:round(s.width * _progress)]);   /* the bar ends on a whole point */
    fill(_trackTintColor ?: (_progressViewStyle == UIProgressViewStyleBar ? UIColor.clearColor : (isim_ui_glass() ? UIColor.systemFillColor : UIColor.tertiarySystemFillColor)), t.origin.x, t.origin.y, t.size.width, t.size.height, r, 1);
    if (!(f.size.width > 0)) return;
    UIColor *tint = _progressTintColor ?: tint_of(self);
    if (!isim_ui_glass() || !(f.size.height > 0)) {
        fill(tint, f.origin.x, f.origin.y, f.size.width, f.size.height, r, 1);
        return;
    }
    /* The bar is a trace darker at the top. Sample at device pixel
       centres, limiting the table when the view is enlarged. */
    const double depth = .02;
    CGAffineTransform m = CGContextGetCTM(isim_cg_current_context());
    enum { maxSamples = 32 };
    int n = (int)fmin(maxSamples, fmax(2, round(f.size.height * hypot(m.c, m.d))));
    double base[4], shade[4 * maxSamples], at[maxSamples];
    if (isim_ui_shaded_ink(tint, base, depth, n, shade)) {
        for (int i = 0; i < n; ++i) at[i] = (i + .5) / n;
    } else {
        isim_gfx_fill_rounded(f.origin.x, f.origin.y, f.size.width, f.size.height, r, base);
        n = 2; at[0] = 0; at[1] = 1;
        for (int i = 0; i < 8; ++i) shade[i] = 0;
        shade[3] = depth;
    }
    isim_path_begin(); isim_path_rect(f.origin.x, f.origin.y, f.size.width, f.size.height, r);
    isim_path_gradient(0, 0, (const double[]){ 0, f.origin.y, 0, CGRectGetMaxY(f) }, n, at, shade, 1, 0, NULL);
    isim_path_begin();
}
@end

/* ================= CADisplayLink ================= */
static NSMutableArray<CADisplayLink *> *display_links;
/* the rate a link fires at: its preferred frame rate range (the preferred rate, else the maximum), else
   preferredFramesPerSecond, else the screen's; never above the screen's maximum (60 Hz) */
static double link_rate(CADisplayLink *l) {
    double screen = UIScreen.mainScreen.maximumFramesPerSecond, r = 0;
    CAFrameRateRange range = l.preferredFrameRateRange;
    if (range.preferred > 0) r = range.preferred;
    else if (range.maximum > 0) r = range.maximum;
    else if (l.preferredFramesPerSecond > 0) r = l.preferredFramesPerSecond;
    if (r <= 0 || r > screen) r = screen;
    if (range.minimum > 0 && r < range.minimum) r = fmin(range.minimum, screen);
    return r;
}
/* the link retains its target until -invalidate, as on iOS ("The newly constructed display link retains the target", #648).
   isim's own frameworks use _isim_displayLinkWithWeakTarget:selector:, whose link holds its target weakly and invalidates
   itself once the target is gone, so their ticks stop with their owner */
@implementation CADisplayLink { id _target; __weak id _weakTarget; BOOL _weak; SEL _sel; BOOL _added; double _last; }
+ (CADisplayLink *)displayLinkWithTarget:(id)target selector:(SEL)sel { CADisplayLink *l = [self new]; l->_target = target; l->_sel = sel; return l; }
+ (CADisplayLink *)_isim_displayLinkWithWeakTarget:(id)target selector:(SEL)sel {
    CADisplayLink *l = [self new]; l->_weakTarget = target; l->_weak = YES; l->_sel = sel; return l;
}
- (instancetype)init { if ((self = [super init])) _preferredFrameRateRange = CAFrameRateRangeDefault; return self; }
- (void)addToRunLoop:(NSRunLoop *)rl forMode:(NSString *)mode {
    if (_added) return;
    _added = YES;
    if (!display_links) display_links = [NSMutableArray array];
    [display_links addObject:self];
    isim_ui_set_needs_display();
}
- (void)removeFromRunLoop:(NSRunLoop *)rl forMode:(NSString *)mode { [self invalidate]; }
- (void)invalidate { _added = NO; [display_links removeObjectIdenticalTo:self]; _target = nil; _weakTarget = nil; }
- (double)duration { return 1.0 / UIScreen.mainScreen.maximumFramesPerSecond; }       /* the display's refresh interval */
- (double)targetTimestamp { return _timestamp + 1.0 / link_rate(self); }               /* the next frame this link fires on */
- (void)_isim_fire:(double)now {
    id t = _weak ? _weakTarget : _target;
    if (!t) { [self invalidate]; return; }
    /* below the screen's rate a link skips frames; a quarter frame of slack keeps 30 Hz on every other 60 Hz frame */
    double interval = 1.0 / link_rate(self), frame = 1.0 / UIScreen.mainScreen.maximumFramesPerSecond;
    if (_last > 0 && now - _last < interval - frame / 4) return;
    _last = _last > 0 && now - _last < interval + frame ? _last + interval : now;
    _timestamp = now;
    ((void (*)(id, SEL, id))[t methodForSelector:_sel])(t, _sel, self);
}
@end
const CAFrameRateRange CAFrameRateRangeDefault = { 0, 0, 0 };
CAFrameRateRange CAFrameRateRangeMake(float minimum, float maximum, float preferred) { return (CAFrameRateRange){ minimum, maximum, preferred }; }
bool CAFrameRateRangeIsEqualToRange(CAFrameRateRange a, CAFrameRateRange b) {
    return a.minimum == b.minimum && a.maximum == b.maximum && a.preferred == b.preferred;
}
/* called by the run loop once per frame; YES while any display link is active */
BOOL isim_ui_display_links_fire(void) {
    if (!display_links.count) return NO;
    double now = isim_time();
    BOOL any = NO;
    for (CADisplayLink *l in [display_links copy]) if (!l.paused) { [l _isim_fire:now]; any = YES; }
    return any;
}
BOOL isim_ui_display_links_active(void) { for (CADisplayLink *l in display_links) if (!l.paused) return YES; return NO; }

/* ================= UIActivityIndicatorView ================= */
@implementation UIActivityIndicatorView { CADisplayLink *_link; }
- (instancetype)initWithActivityIndicatorStyle:(UIActivityIndicatorViewStyle)st {
    BOOL large = st == UIActivityIndicatorViewStyleLarge || st == UIActivityIndicatorViewStyleWhiteLarge;
    if ((self = [super initWithFrame:CGRectMake(0, 0, large ? 37 : 20, large ? 37 : 20)])) { _activityIndicatorViewStyle = st; _hidesWhenStopped = YES; self.hidden = YES; self.userInteractionEnabled = NO; }
    return self;
}
- (instancetype)initWithFrame:(CGRect)f { if ((self = [self initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleMedium])) self.frame = f; return self; }
- (BOOL)_large { return _activityIndicatorViewStyle == UIActivityIndicatorViewStyleLarge || _activityIndicatorViewStyle == UIActivityIndicatorViewStyleWhiteLarge; }
- (CGSize)intrinsicContentSize { return [self _large] ? CGSizeMake(37, 37) : CGSizeMake(20, 20); }
- (CGSize)sizeThatFits:(CGSize)s { return [self intrinsicContentSize]; }
- (UIColor *)color {
    if (_color) return _color;
    if (_activityIndicatorViewStyle == UIActivityIndicatorViewStyleWhite || _activityIndicatorViewStyle == UIActivityIndicatorViewStyleWhiteLarge) return UIColor.whiteColor;
    return UIColor.secondaryLabelColor;
}
- (void)setHidesWhenStopped:(BOOL)h { _hidesWhenStopped = h; if (!_animating) self.hidden = h; }
- (void)startAnimating {
    if (_animating) return;
    _animating = YES; self.hidden = NO;
    _link = [CADisplayLink _isim_displayLinkWithWeakTarget:self selector:@selector(_isim_tick:)];
    [_link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
}
- (void)stopAnimating { _animating = NO; [_link invalidate]; _link = nil; if (_hidesWhenStopped) self.hidden = YES; isim_ui_set_needs_display(); }
- (void)_isim_tick:(CADisplayLink *)l { if (self.window) isim_ui_set_needs_display(); }
- (void)_isim_drawContent {
    CGSize s = self.bounds.size; double cx = s.width / 2, cy = s.height / 2, R = fmin(s.width, s.height) / 2;
    int n = 8; double t = _animating ? isim_time() : 0;
    int lead = (int)floor(t * 8) % n;
    double rgba[4]; isim_ui_rgba(self.color, rgba);
    double len = R * 0.42, wid = fmax(2, R * 0.2);
    for (int i = 0; i < n; i++) {
        double ang = (double)i / n * 2 * M_PI - M_PI / 2;
        int age = (lead - i + n) % n;
        double c[4] = { rgba[0], rgba[1], rgba[2], rgba[3] * (1 - age * 0.1) };
        isim_gfx_save();
        isim_gfx_translate(cx, cy); isim_gfx_rotate(ang + M_PI / 2);
        isim_gfx_fill_rounded(-wid / 2, -R, wid, len, wid / 2, c);
        isim_gfx_restore();
    }
}
@end

/* ================= UIPageControl ================= */
@implementation UIPageControl { CGPoint _down; }
- (instancetype)initWithFrame:(CGRect)f { if ((self = [super initWithFrame:f])) {} return self; }
/* top-to-bottom / bottom-to-top lay the indicators out vertically; right-to-left (or natural in a right-to-left
   layout) and bottom-to-top reverse them */
- (BOOL)_vertical { UIPageControlDirection d = self.direction; return d == UIPageControlDirectionTopToBottom || d == UIPageControlDirectionBottomToTop; }
- (BOOL)_reversed {
    UIPageControlDirection d = self.direction;
    return d == UIPageControlDirectionRightToLeft || d == UIPageControlDirectionBottomToTop
        || (d == UIPageControlDirectionNatural && self.effectiveUserInterfaceLayoutDirection == UIUserInterfaceLayoutDirectionRightToLeft);
}
- (BOOL)_progressShown { UIPageControlProgress *p = self.progress; return p && p.progressVisible; }
- (CGSize)sizeForNumberOfPages:(NSInteger)n {
    CGFloat along = n > 0 ? n * (isim_ui_glass() ? 17.67 : 16) + 16 + ([self _progressShown] ? 16 : 0) : 0;
    return [self _vertical] ? CGSizeMake(n > 0 ? 26 : 0, along) : CGSizeMake(along, 26);
}
- (CGSize)intrinsicContentSize { return [self sizeForNumberOfPages:_numberOfPages]; }
- (CGSize)sizeThatFits:(CGSize)s { return [self intrinsicContentSize]; }
- (void)setNumberOfPages:(NSInteger)n { _numberOfPages = MAX(0, n); if (_currentPage >= _numberOfPages) _currentPage = MAX(0, _numberOfPages - 1); [self invalidateIntrinsicContentSize]; isim_ui_set_needs_display(); }
- (void)setCurrentPage:(NSInteger)p {
    NSInteger was = _currentPage;
    _currentPage = MAX(0, MIN(p, _numberOfPages - 1));
    if (was != _currentPage) [self.progress _isim_pageChanged];
    isim_ui_set_needs_display();
}
/* the indicators' rects along the axis (the current one stretched while a progress shows) */
- (CGRect)_indicatorRect:(NSInteger)i {
    CGSize s = self.bounds.size; BOOL v = [self _vertical], prog = [self _progressShown];
    double pitch = isim_ui_glass() ? 17.67 : 16;
    double extra = prog ? 16 : 0, total = (_numberOfPages - 1) * pitch + 7 + extra, len = v ? s.height : s.width, start = (len - total) / 2;
    NSInteger k = [self _reversed] ? _numberOfPages - 1 - i : i, cur = [self _reversed] ? _numberOfPages - 1 - _currentPage : _currentPage;
    double pos = start + k * pitch + (prog && k > cur ? extra : 0), size = 7 + (prog && i == _currentPage ? extra : 0), cross = (v ? s.width : s.height) / 2 - 3.5;
    return v ? CGRectMake(cross, pos, 7, size) : CGRectMake(pos, cross, size, 7);
}
- (NSInteger)_pageAt:(CGPoint)p {
    NSInteger best = _currentPage; double bd = INFINITY;
    for (NSInteger i = 0; i < _numberOfPages; i++) {
        CGRect r = [self _indicatorRect:i]; double d = [self _vertical] ? fabs(p.y - CGRectGetMidY(r)) : fabs(p.x - CGRectGetMidX(r));
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}
- (BOOL)beginTrackingWithTouch:(UITouch *)t withEvent:(UIEvent *)e { _down = [t locationInView:self]; [self _isim_setInteractionState:UIPageControlInteractionStateDiscrete]; return YES; }
/* dragging (continuous interaction) scrubs to the page under the finger */
- (BOOL)continueTrackingWithTouch:(UITouch *)t withEvent:(UIEvent *)e {
    CGPoint p = [t locationInView:self];
    double moved = [self _vertical] ? fabs(p.y - _down.y) : fabs(p.x - _down.x);
    if (self.interactionState != UIPageControlInteractionStateContinuous && (!self.allowsContinuousInteraction || moved < 10)) return YES;
    if (self.interactionState != UIPageControlInteractionStateContinuous) { [self _isim_setInteractionState:UIPageControlInteractionStateContinuous]; NSLog(@"isim: page control scrubbing"); }
    NSInteger i = [self _pageAt:p];
    if (i != _currentPage) { self.currentPage = i; [self _isim_sendEvents:UIControlEventValueChanged withEvent:e]; }
    return YES;
}
- (void)endTrackingWithTouch:(UITouch *)t withEvent:(UIEvent *)e {
    BOOL discrete = self.interactionState == UIPageControlInteractionStateDiscrete;
    [self _isim_setInteractionState:UIPageControlInteractionStateNone];
    if (!discrete) return;
    CGPoint p = [t locationInView:self];
    BOOL after = [self _vertical] ? p.y > self.bounds.size.height / 2 : p.x > self.bounds.size.width / 2;
    if ([self _reversed]) after = !after;
    NSInteger n = _currentPage + (after ? 1 : -1);
    if (n >= 0 && n < _numberOfPages) { self.currentPage = n; [self _isim_sendEvents:UIControlEventValueChanged withEvent:e]; }
}
- (void)cancelTrackingWithEvent:(UIEvent *)e { [self _isim_setInteractionState:UIPageControlInteractionStateNone]; }
- (void)_isim_drawContent {
    if (_numberOfPages <= 0 || (_hidesForSinglePage && _numberOfPages == 1)) return;
    UIPageControlBackgroundStyle bs = self.backgroundStyle;
    if (bs == UIPageControlBackgroundStyleProminent || (bs == UIPageControlBackgroundStyleAutomatic && self.interactionState != UIPageControlInteractionStateNone)) {
        CGRect a = [self _indicatorRect:0], z = [self _indicatorRect:_numberOfPages - 1], u = CGRectInset(CGRectUnion(a, z), -9.5, -9.5);   /* the platter */
        fill([UIColor colorWithWhite:0.5 alpha:0.25], u.origin.x, u.origin.y, u.size.width, u.size.height, fmin(u.size.width, u.size.height) / 2, 1);
    }
    UIPageControlProgress *prog = [self _progressShown] ? self.progress : nil;
    for (NSInteger i = 0; i < _numberOfPages; i++) {
        BOOL cur = i == _currentPage;
        UIColor *track = _pageIndicatorTintColor ?: UIColor.tertiaryLabelColor, *c = cur ? (_currentPageIndicatorTintColor ?: UIColor.labelColor) : track;
        CGRect r = [self _indicatorRect:i];
        UIImage *img = cur ? ([self currentPageIndicatorImageForPage:i] ?: self.preferredCurrentPageIndicatorImage) : nil;
        if (!img) img = [self indicatorImageForPage:i] ?: self.preferredIndicatorImage;
        if (img && !(cur && prog)) {              /* custom indicator images, tinted */
            CGSize is = img.size;
            [img _isim_drawInRect:CGRectMake(round(CGRectGetMidX(r) - is.width / 2), round(CGRectGetMidY(r) - is.height / 2), is.width, is.height) tint:c alpha:1];
            continue;
        }
        if (cur && prog) {                        /* the progress: a bar that fills along the stretched indicator */
            fill(track, r.origin.x, r.origin.y, r.size.width, r.size.height, 3.5, 1);
            double f = prog.currentProgress; BOOL v = [self _vertical], rev = [self _reversed];
            CGRect fr = v ? CGRectMake(r.origin.x, rev ? CGRectGetMaxY(r) - r.size.height * f : r.origin.y, 7, r.size.height * f)
                          : CGRectMake(rev ? CGRectGetMaxX(r) - r.size.width * f : r.origin.x, r.origin.y, r.size.width * f, 7);
            if (f > 0) fill(c, fr.origin.x, fr.origin.y, fr.size.width, fr.size.height, 3.5, 1);
            continue;
        }
        double rgba[4]; isim_ui_rgba(c, rgba);
        double pad = isim_ui_glass() && cur ? .5 : 0;
        isim_gfx_fill_ellipse(r.origin.x - pad, r.origin.y - pad, 7 + 2 * pad, 7 + 2 * pad, rgba);
    }
}
@end

/* ================= UIMenu & pop-up menus ================= */
@implementation UIMenu { NSArray *_children; UIMenuOptions _options; }
+ (UIMenu *)menuWithChildren:(NSArray *)c { return [self menuWithTitle:@"" image:nil identifier:nil options:0 children:c]; }
+ (UIMenu *)menuWithTitle:(NSString *)t children:(NSArray *)c { return [self menuWithTitle:t image:nil identifier:nil options:0 children:c]; }
+ (UIMenu *)menuWithTitle:(NSString *)t image:(UIImage *)img identifier:(NSString *)ident options:(UIMenuOptions)o children:(NSArray *)c {
    UIMenu *m = [self new]; m.title = t ?: @""; m.image = img; m->_children = [c copy] ?: @[]; m->_options = o;
    if (ident.length) [m _isim_setIdentifier:ident];
    return m;
}
- (NSArray *)children { return _children; }
- (UIMenuOptions)options { return _options; }
@end

@interface __IsimMenuRow : UIControl
@property (nonatomic, strong) UIMenuElement *element;
@property (nonatomic) BOOL showsCheckColumn, last;
@property (nonatomic) BOOL unavailable, loading;          /* a command nothing performs; a deferred element's "Loading…" */
@property (nonatomic) NSInteger paletteSize;              /* 0 a list row; a palette cell: 1 small (image), 2 medium (image over title) */
@property (nonatomic) NSInteger titleLines;               /* 0: as many as the title needs */
@end
/* an inline menu shown side by side (preferredElementSize small / medium, displayAsPalette) */
@interface __IsimMenuPalette : NSObject
@property (nonatomic, strong) UIMenu *menu;
@property (nonatomic) NSInteger size;
@end
@implementation __IsimMenuPalette @end
@implementation __IsimMenuRow
/* iOS 27 highlightStateUpdateHandler: told when the row is highlighted (touch, keyboard) and unhighlighted */
- (void)setHighlighted:(BOOL)h {
    BOOL was = self.highlighted;
    [super setHighlighted:h];
    if (was != h) { void (^u)(UIMenuElement *, BOOL) = self.element.highlightStateUpdateHandler; if (u) u(self.element, h); isim_ui_set_needs_display(); }
}
- (BOOL)_isim_showsImage {
    UIMenuElement *e = self.element;
    if ([e isKindOfClass:[UIMenu class]]) return YES;              /* the submenu chevron */
    return e.image && e.preferredImageVisibility != UIMenuElementImageVisibilityHidden;
}
- (void)_isim_drawPaletteCell {
    CGSize s = self.bounds.size;
    UIMenuElementAttributes at = isim_ui_element_attributes(self.element);
    BOOL disabled = (at & UIMenuElementAttributesDisabled) || self.unavailable;
    UIColor *c = (at & UIMenuElementAttributesDestructive) ? UIColor.systemRedColor : UIColor.labelColor;
    double alpha = disabled ? 0.35 : 1;
    if (self.highlighted) fill(UIColor.tertiarySystemFillColor, 0, 0, s.width, s.height, 0, 1);
    UIImage *img = self.element.image;
    CGFloat iy = self.paletteSize == 2 ? 10 : s.height / 2 - 11;
    if (isim_ui_element_state(self.element) == UIMenuElementStateOn) {        /* the chosen one: a ring */
        double rgba[4]; isim_ui_rgba(UIColor.labelColor, rgba); rgba[3] *= 0.5;
        isim_gfx_stroke_rounded(s.width / 2 - 17, iy - 6, 34, 34, 17, 2, rgba);
    }
    if (img) {
        CGSize is = img.size; double k = fmin(1, 22 / fmax(is.width, is.height)); is.width *= k; is.height *= k;
        [img _isim_drawInRect:CGRectMake(s.width / 2 - is.width / 2, iy + 11 - is.height / 2, is.width, is.height) tint:c alpha:alpha];
    }
    if (self.paletteSize == 2 || !img) {
        UIFont *f = [UIFont systemFontOfSize:img ? 12 : 15];
        CGSize ts = isim_ui_measure(self.element.title, f, s.width - 8, 1);
        isim_ui_draw_text(self.element.title, f, c, CGRectMake(4, img ? s.height - 8 - ts.height : s.height / 2 - ts.height / 2, s.width - 8, ts.height), NSTextAlignmentCenter, 1, alpha);
    }
}
- (void)_isim_drawContent {
    if (self.paletteSize) { [self _isim_drawPaletteCell]; return; }
    CGSize s = self.bounds.size;
    if (self.highlighted) fill(UIColor.tertiarySystemFillColor, 0, 0, s.width, s.height, 0, 1);
    UIMenuElementAttributes at = isim_ui_element_attributes(self.element);
    BOOL destructive = (at & UIMenuElementAttributesDestructive) != 0, disabled = (at & UIMenuElementAttributesDisabled) || self.unavailable;
    UIColor *c = destructive ? UIColor.systemRedColor : self.loading ? UIColor.secondaryLabelColor : UIColor.labelColor;
    double alpha = disabled ? 0.35 : 1, x = self.showsCheckColumn ? 40 : 16;
    if (isim_ui_element_state(self.element) == UIMenuElementStateOn) {
        UIImage *check = [UIImage systemImageNamed:@"checkmark"];
        [check _isim_drawInRect:CGRectMake(14, s.height / 2 - 7, 15, 14) tint:c alpha:alpha];
    }
    UIFont *f = [UIFont systemFontOfSize:17];
    BOOL showsImage = [self _isim_showsImage];
    NSString *shortcut = [self.element isKindOfClass:[UIKeyCommand class]] ? isim_ui_shortcut_text((UIKeyCommand *)self.element) : nil;
    CGFloat sw = shortcut.length ? isim_ui_measure(shortcut, f, 200, 1).width + 12 : 0;
    CGFloat tw = s.width - x - (showsImage ? 48 : 16) - sw;
    NSInteger lines = self.titleLines;
    CGSize ts = isim_ui_measure(self.element.title, f, tw, lines);
    NSString *sub = self.element.subtitle;
    if (sub.length) {                       /* a title over a 15 pt secondary subtitle */
        UIFont *sf = [UIFont systemFontOfSize:15];
        CGSize ss = isim_ui_measure(sub, sf, tw, 1);
        CGFloat top = (s.height - ts.height - 2 - ss.height) / 2;
        isim_ui_draw_text(self.element.title, f, c, CGRectMake(x, top, tw, ts.height), NSTextAlignmentLeft, lines, alpha);
        isim_ui_draw_text(sub, sf, UIColor.secondaryLabelColor, CGRectMake(x, top + ts.height + 2, tw, ss.height), NSTextAlignmentLeft, 1, alpha);
    } else isim_ui_draw_text(self.element.title, f, c, CGRectMake(x, s.height / 2 - ts.height / 2, tw, ts.height), NSTextAlignmentLeft, lines, alpha);
    if (shortcut.length)                    /* a key command's shortcut, trailing */
        isim_ui_draw_text(shortcut, f, UIColor.secondaryLabelColor, CGRectMake(s.width - (showsImage ? 48 : 16) - sw + 12, s.height / 2 - ts.height / 2, sw - 12, isim_ui_measure(shortcut, f, 200, 1).height),
                          NSTextAlignmentRight, 1, alpha);
    UIImage *img = !showsImage ? nil : [self.element isKindOfClass:[UIMenu class]] ? [UIImage systemImageNamed:@"chevron.right"] : self.element.image;
    if (img) {
        CGSize is = img.size; double k = fmin(1, 20 / fmax(is.width, is.height)); is.width *= k; is.height *= k;
        [img _isim_drawInRect:CGRectMake(s.width - 16 - is.width, s.height / 2 - is.height / 2, is.width, is.height) tint:c alpha:alpha];
    }
    if (!self.last && !isim_ui_glass()) fill(UIColor.separatorColor, 0, s.height - 0.5, s.width, 0.5, 0, 1);   /* iOS 26 menus: no row separators */
}
@end

@interface __IsimMenuOverlay : UIView
@property (nonatomic, strong) UIVisualEffectView *card;
@property (nonatomic, weak) UIView *source;
@property (nonatomic) CGRect previewRect;                 /* context menus: the lifted preview (a tap commits it) */
@property (nonatomic, copy) void (^onPreviewTap)(void), (^onDismiss)(void);
@property (nonatomic) BOOL typeSelect;                   /* hardware keyboard type select (UIContextMenuConfiguration.allowsTypeSelect) */
@property (nonatomic, copy) NSString *typed; @property (nonatomic) double typedAt;
@property (nonatomic, strong) UIMenu *shownMenu; @property (nonatomic) CGRect shownAnchor;
@end
@implementation __IsimMenuOverlay
static __weak __IsimMenuOverlay *current_menu;
- (void)touchesEnded:(NSSet *)touches withEvent:(UIEvent *)e {   /* tap outside (or on a context menu's preview) */
    CGPoint p = [touches.anyObject locationInView:self];
    if (self.onPreviewTap && CGRectContainsPoint(self.previewRect, p)) { void (^t)(void) = self.onPreviewTap; self.onPreviewTap = nil; self.onDismiss = nil; [self dismiss]; t(); return; }
    [self dismiss];
}
- (void)dismiss {
    void (^d)(void) = self.onDismiss; self.onDismiss = nil; self.onPreviewTap = nil;
    if (d) d();
    UIView *card = self.card;
    [UIView animateWithDuration:0.18 delay:0 options:UIViewAnimationOptionCurveEaseIn animations:^{ card.alpha = 0; card.transform = CGAffineTransformMakeScale(0.9, 0.9); }
                     completion:^(BOOL f) { [self removeFromSuperview]; }];
    self.userInteractionEnabled = NO;
}
/* flattens inline submenus into sections: [[elements], ...]; deferred elements show their elements in place (or
   "Loading…" until the provider answers: then `reload`); side-by-side menus are one __IsimMenuPalette */
static UIMenuElement *loading_element(void) { UIMenuElement *e = [UIMenuElement new]; e.title = @"Loading…"; return e; }
static void collect(NSArray *children, NSMutableArray<NSMutableArray *> *sections, void (^reload)(void)) {
    for (UIMenuElement *e in children) {
        NSMutableArray *cur = sections.lastObject;
        if (isim_ui_element_attributes(e) & UIMenuElementAttributesHidden) continue;
        if ([e isKindOfClass:[UIDeferredMenuElement class]]) {
            NSArray *els = [(UIDeferredMenuElement *)e _isim_elementsReloading:reload];
            if (els) collect(els, sections, reload); else [cur addObject:loading_element()];
            continue;
        }
        if ([e isKindOfClass:[UIMenu class]] && (((UIMenu *)e).options & UIMenuOptionsDisplayInline)) {
            UIMenu *m = (UIMenu *)e;
            UIMenuElementSize size = m.preferredElementSize;
            BOOL palette = (m.options & UIMenuOptionsDisplayAsPalette) || size == UIMenuElementSizeSmall || size == UIMenuElementSizeMedium;
            if (cur.count) [sections addObject:[NSMutableArray array]];
            if (palette) {
                __IsimMenuPalette *p = [__IsimMenuPalette new]; p.menu = m; p.size = size == UIMenuElementSizeMedium ? 2 : 1;
                [sections.lastObject addObject:p];
            } else collect(m.children, sections, reload);
            [sections addObject:[NSMutableArray array]];
        } else { [cur addObject:e]; }
    }
}
- (__IsimMenuRow *)_rowFor:(UIMenuElement *)e frame:(CGRect)f {
    __IsimMenuRow *row = [[__IsimMenuRow alloc] initWithFrame:f];
    row.element = e;
    row.loading = [e.title isEqualToString:@"Loading…"] && [e class] == [UIMenuElement class];
    if ([e isKindOfClass:[UICommand class]]) row.unavailable = !isim_ui_command_available((UICommand *)e, self.source);
    row.accessibilityIdentifier = [@"menu-" stringByAppendingString:e.title ?: @""];
    if (!row.loading) [row addTarget:self action:@selector(_rowTapped:) forControlEvents:UIControlEventTouchUpInside];
    [self.card.contentView addSubview:row];
    return row;
}
- (void)showMenu:(UIMenu *)menu anchor:(CGRect)anchor {
    self.shownMenu = menu; self.shownAnchor = anchor;
    for (UIView *v in [self.card.contentView.subviews copy]) [v removeFromSuperview];
    NSMutableArray<NSMutableArray *> *sections = [NSMutableArray arrayWithObject:[NSMutableArray array]];
    __weak __IsimMenuOverlay *ws = self;
    __weak UIMenu *wm = menu;
    collect(menu.children, sections, ^{ __IsimMenuOverlay *o = ws; UIMenu *m = wm; if (o && m && o.shownMenu == m && o.superview) [o showMenu:m anchor:o.shownAnchor]; });
    for (NSInteger k = (NSInteger)sections.count - 1; k >= 0; k--) if (!sections[(NSUInteger)k].count) [sections removeObjectAtIndex:(NSUInteger)k];
    BOOL checks = NO;
    for (NSArray *s in sections) for (id e in s) if ([e isKindOfClass:[UIMenuElement class]] && ![e isKindOfClass:[UIMenu class]] && isim_ui_element_state(e) != UIMenuElementStateOff) checks = YES;
    UIMenuDisplayPreferences *prefs = menu.displayPreferences;
    NSInteger lines = prefs ? prefs.maximumNumberOfTitleLines : 1;
    CGFloat W = 250, y = 0;
    if (menu.title.length) {
        UILabel *t = [UILabel new]; t.text = menu.title; t.font = [UIFont systemFontOfSize:13]; t.textColor = UIColor.secondaryLabelColor;
        t.textAlignment = NSTextAlignmentCenter; t.frame = CGRectMake(16, 8, W - 32, 22);
        [self.card.contentView addSubview:t]; y = 36;
        UIView *sep = [UIView new]; sep.backgroundColor = UIColor.separatorColor; sep.frame = CGRectMake(0, y - 0.5, W, 0.5); [self.card.contentView addSubview:sep];
    }
    for (NSUInteger si = 0; si < sections.count; si++) {
        if (si > 0) { UIView *gap = [UIView new]; gap.backgroundColor = [UIColor colorWithWhite:0 alpha:0.08]; gap.frame = CGRectMake(0, y, W, 8); [self.card.contentView addSubview:gap]; y += 8; }
        NSArray *s = sections[si];
        for (NSUInteger i = 0; i < s.count; i++) {
            if ([s[i] isKindOfClass:[__IsimMenuPalette class]]) {         /* side by side */
                __IsimMenuPalette *p = s[i];
                NSMutableArray *items = [NSMutableArray array];
                for (UIMenuElement *e in p.menu.children) if (!(isim_ui_element_attributes(e) & UIMenuElementAttributesHidden) && ![e isKindOfClass:[UIMenu class]]) [items addObject:e];
                CGFloat rh = p.size == 2 ? 64 : 48, cw = items.count ? W / items.count : W;
                for (NSUInteger k = 0; k < items.count; k++) {
                    __IsimMenuRow *row = [self _rowFor:items[k] frame:CGRectMake(floor(k * cw), y, ceil(cw), rh)];
                    row.paletteSize = p.size; row.last = YES;
                }
                if (i + 1 < s.count && !isim_ui_glass()) { UIView *sep = [UIView new]; sep.backgroundColor = UIColor.separatorColor; sep.frame = CGRectMake(0, y + rh - 0.5, W, 0.5); [self.card.contentView addSubview:sep]; }
                y += rh;
                continue;
            }
            UIMenuElement *e = s[i];
            CGFloat rh = e.subtitle.length ? 58 : 44;
            if (lines != 1) {
                CGFloat th = isim_ui_measure(e.title, [UIFont systemFontOfSize:17], W - (checks ? 40 : 16) - 48, lines).height;
                rh = fmax(rh, ceil(th) + (e.subtitle.length ? 38 : 22));
            }
            __IsimMenuRow *row = [self _rowFor:e frame:CGRectMake(0, y, W, rh)];
            row.showsCheckColumn = checks; row.last = i + 1 == s.count; row.titleLines = lines;
            y += rh;
        }
    }
    CGRect b = self.bounds; const struct isim_device *d = isim_ui_device();
    CGFloat x = fmin(fmax(16, anchor.origin.x), b.size.width - W - 16);
    CGFloat top = CGRectGetMaxY(anchor) + 8;
    if (top + y > b.size.height - d->safe_bottom - 8) top = fmax(d->safe_top + 8, anchor.origin.y - 8 - y);
    self.card.frame = CGRectMake(x, top, W, y);
}
/* ---- hardware keyboard: arrows move the highlight, Return chooses, Escape closes, letters type-select ---- */
- (NSArray<__IsimMenuRow *> *)_rows {
    NSMutableArray *a = [NSMutableArray array];
    for (UIView *v in self.card.contentView.subviews) if ([v isKindOfClass:[__IsimMenuRow class]]) [a addObject:v];
    return a;
}
- (void)_highlight:(__IsimMenuRow *)row { for (__IsimMenuRow *r in [self _rows]) r.highlighted = r == row; }
- (BOOL)_key:(int)hid characters:(NSString *)chars {
    NSArray<__IsimMenuRow *> *rows = [self _rows];
    NSUInteger cur = NSNotFound;
    for (NSUInteger i = 0; i < rows.count; i++) if (rows[i].highlighted) cur = i;
    if (hid == 0x51 || hid == 0x52) {                                     /* down / up */
        if (!rows.count) return YES;
        NSUInteger n = cur == NSNotFound ? (hid == 0x51 ? 0 : rows.count - 1) : (hid == 0x51 ? (cur + 1) % rows.count : (cur + rows.count - 1) % rows.count);
        [self _highlight:rows[n]]; return YES;
    }
    if (hid == 0x28 || hid == 0x58) { if (cur != NSNotFound) [self _rowTapped:rows[cur]]; return YES; }   /* return */
    if (hid == 0x29) { [self dismiss]; return YES; }                      /* escape */
    if (!self.typeSelect || chars.length != 1) return NO;                  /* the keys reach the text field */
    double now = isim_time();
    self.typed = now - self.typedAt < 1.0 ? [(self.typed ?: @"") stringByAppendingString:chars] : chars;
    self.typedAt = now;
    for (__IsimMenuRow *r in rows)
        if ([r.element.title.lowercaseString hasPrefix:self.typed.lowercaseString]) { [self _highlight:r]; NSLog(@"isim: menu type select \"%@\" -> %@", self.typed, r.element.title); break; }
    return YES;
}
- (void)_rowTapped:(__IsimMenuRow *)row {
    UIMenuElement *e = row.element;
    if ([e isKindOfClass:[UIMenu class]]) { isim_ui_menu_will_show((UIMenu *)e); [self showMenu:(UIMenu *)e anchor:self.card.frame]; return; }
    UIMenuElementAttributes at = isim_ui_element_attributes(e);
    if ((at & UIMenuElementAttributesDisabled) || row.unavailable || row.loading) return;
    UIView *source = self.source;
    BOOL keep = (at & UIMenuElementAttributesKeepsMenuPresented) != 0;
    if (!keep) [self dismiss];
    if ([e isKindOfClass:[UIAction class]]) isim_ui_menu_chose(source, (UIAction *)e);   /* single selection: the chosen item's checkmark (UIControls.m) */
    if (keep) {                              /* the menu stays: run it now and show its new state */
        isim_ui_perform_leaf(e, source);
        NSLog(@"isim: menu kept presented after %@", e.title);
        if (self.shownMenu && self.superview) [self showMenu:self.shownMenu anchor:self.shownAnchor];
        return;
    }
    dispatch_async(dispatch_get_main_queue(), ^{ isim_ui_perform_leaf(e, source); });
}
@end

BOOL isim_ui_menu_key(int hid, NSString *characters) {
    __IsimMenuOverlay *o = current_menu;
    if (!o || !o.superview || !o.userInteractionEnabled) return NO;
    return [o _key:hid characters:characters ?: @""];
}
void isim_ui_menu_set_type_select(BOOL allowed) { current_menu.typeSelect = allowed; }
@implementation UIView (IsimMenu)
- (void)_isim_presentMenu:(UIMenu *)menu fromRect:(CGRect)rect previewRect:(CGRect)previewRect onPreviewTap:(void (^)(void))tap onDismiss:(void (^)(void))dismissed {
    [self _isim_presentMenu:menu fromRect:rect];
    __IsimMenuOverlay *o = current_menu;
    if (!o) { if (dismissed) dismissed(); return; }
    o.previewRect = previewRect; o.onPreviewTap = tap; o.onDismiss = dismissed;
}
- (void)_isim_presentMenu:(UIMenu *)menu fromRect:(CGRect)rect {
    UIWindow *w = self.window;
    if (!w || !menu) return;
    [current_menu removeFromSuperview];
    __IsimMenuOverlay *o = [[__IsimMenuOverlay alloc] initWithFrame:w.bounds];
    o.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    o.source = self;
    o.typeSelect = YES;
    o.accessibilityIdentifier = @"isim-menu";
    if (isim_ui_glass()) {                    /* iOS 26: glass menu with large corners */
        UIGlassEffect *g = [UIGlassEffect effectWithStyle:UIGlassEffectStyleRegular];
        g.tintColor = [UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *t) { return [UIColor colorWithWhite:t.userInterfaceStyle == UIUserInterfaceStyleDark ? 0.12 : 0.98 alpha:0.55]; }];
        o.card = [[UIVisualEffectView alloc] initWithEffect:g];
        o.card.layer.cornerRadius = 26; o.card.layer.cornerCurve = kCACornerCurveContinuous;
    } else {
        o.card = [[UIVisualEffectView alloc] initWithEffect:[UIBlurEffect effectWithStyle:UIBlurEffectStyleSystemThickMaterial]];
        o.card.layer.cornerRadius = 13; o.card.layer.cornerCurve = kCACornerCurveContinuous;
    }
    o.card.clipsToBounds = YES;
    [o addSubview:o.card];
    [w addSubview:o];
    current_menu = o;
    isim_ui_menu_will_show(menu);
    [o showMenu:menu anchor:[self convertRect:rect toView:w]];
    UIView *card = o.card;
    [UIView performWithoutAnimation:^{ card.alpha = 0; card.transform = CGAffineTransformMakeScale(0.85, 0.85); }];
    [UIView animateWithDuration:0.35 delay:0 usingSpringWithDamping:0.8 initialSpringVelocity:0 options:0 animations:^{ card.alpha = 1; card.transform = CGAffineTransformIdentity; } completion:nil];
}
/* a context menu with a preview (SwiftUI contextMenu(menuItems:preview:)): the preview (sized by the caller) is
   lifted over a dimmed screen near the source and the menu sits under it */
- (void)_isim_presentMenu:(UIMenu *)menu fromRect:(CGRect)rect preview:(UIView *)preview {
    [self _isim_presentMenu:menu fromRect:rect];
    __IsimMenuOverlay *o = current_menu;
    if (!o || !preview) return;
    o.backgroundColor = [UIColor colorWithWhite:0 alpha:0.2];
    const struct isim_device *d = isim_ui_device();
    CGRect b = o.bounds, anchor = [self convertRect:rect toView:o], card = o.card.frame;
    CGSize ps = preview.bounds.size;
    CGFloat px = fmin(fmax(16, CGRectGetMidX(anchor) - ps.width / 2), b.size.width - 16 - ps.width);
    CGFloat py = fmin(fmax(d->safe_top + 8, anchor.origin.y), b.size.height - d->safe_bottom - 8 - card.size.height - 8 - ps.height);
    preview.frame = CGRectMake(px, fmax(d->safe_top + 8, py), ps.width, ps.height);
    preview.layer.cornerRadius = 13; preview.layer.cornerCurve = kCACornerCurveContinuous; preview.clipsToBounds = YES;
    preview.accessibilityIdentifier = preview.accessibilityIdentifier ?: @"isim-menu-preview";
    [o insertSubview:preview belowSubview:o.card];
    card.origin.y = CGRectGetMaxY(preview.frame) + 8;
    card.origin.x = fmin(fmax(16, CGRectGetMinX(preview.frame)), b.size.width - 16 - card.size.width);
    o.card.frame = card;
}
@end
