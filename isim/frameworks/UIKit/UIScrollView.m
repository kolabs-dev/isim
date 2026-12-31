/* UIScrollView: contentOffset is bounds.origin; one-finger pan with rubber-banding beyond the
 * edges, deceleration (UIKit's per-millisecond rate) and a spring back; scroll indicators while
 * moving. Auto Layout: constraints from descendants to the scroll view's edges describe the content
 * area (contentLayoutGuide), which sets contentSize. */
#import "UIKitPrivate.h"
#include <math.h>
#include <os/signpost.h>

const UIScrollViewDecelerationRate UIScrollViewDecelerationRateNormal = 0.998, UIScrollViewDecelerationRateFast = 0.99;

@interface UIGestureRecognizer ()
@property (nonatomic, readwrite) UIGestureRecognizerState state;
@end

/* the documentation sweep's members (#9), outside the instances: apps' subclasses keep their sizes */
@interface __IsimScrollExtras : NSObject
@property (nonatomic) BOOL lock, noBounceX, noBounceY, scrollAnimating, toTop, noAutoIndicators, cannotCancel, noDelay, noTransferX, noTransferY, noKeyboard;
@property (nonatomic) int lockAxis;                   /* 0 undecided, 1 x, 2 y */
@property (nonatomic) BOOL physicsOffset;
@property (nonatomic) double indicatorWake;
@property (nonatomic) CGPoint snapShift;
@property (nonatomic) NSUInteger stopGeneration;
@property (nonatomic) UIScrollViewIndicatorStyle indicatorStyle;
@property (nonatomic) CGPoint alignment;
@property (nonatomic, strong) UIGestureRecognizer *press;
@property (nonatomic, copy) NSArray<NSNumber *> *barStops;
@end
/* performance intervals as signposts (UIKitPrivate.h) */
void isim_ui_perf_signpost(const char *name, int begin, const void *obj) {
    static os_log_t log;
    if (!log) log = os_log_create("com.apple.isim.UIKit", "Performance");
    os_signpost_id_t spid = os_signpost_id_make_with_pointer(log, obj);
    if (!strcmp(name, "NavigationTransition")) {
        if (begin) os_signpost_interval_begin(log, spid, "NavigationTransition"); else os_signpost_interval_end(log, spid, "NavigationTransition");
    } else if (!strcmp(name, "CustomNavigationTransition")) {
        if (begin) os_signpost_interval_begin(log, spid, "CustomNavigationTransition"); else os_signpost_interval_end(log, spid, "CustomNavigationTransition");
    } else if (!strcmp(name, "ScrollDragging")) {
        if (begin) os_signpost_interval_begin(log, spid, "ScrollDragging"); else os_signpost_interval_end(log, spid, "ScrollDragging");
    } else if (!strcmp(name, "ScrollDeceleration")) {
        if (begin) os_signpost_interval_begin(log, spid, "ScrollDeceleration"); else os_signpost_interval_end(log, spid, "ScrollDeceleration");
    }
}

@implementation __IsimScrollExtras @end
static char k_extras;
static __IsimScrollExtras *ex(UIScrollView *s) {
    __IsimScrollExtras *e = objc_getAssociatedObject(s, &k_extras);
    if (!e) { e = [__IsimScrollExtras new]; objc_setAssociatedObject(s, &k_extras, e, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
    return e;
}
static __IsimScrollExtras *ex_if(UIScrollView *s) { return objc_getAssociatedObject(s, &k_extras); }

@implementation UIScrollView {
    UIPanGestureRecognizer *_pan;
    CGPoint _dragStart;
    CGPoint _velocity;
    NSTimer *_anim;
    double _lastTick, _indicatorUntil;
    BOOL _userScrolled;
    UILayoutGuide *_contentGuide, *_frameGuide;
    BOOL _contentFromLayout;
    UIEdgeInsets _lastAdjusted;
    BOOL _countsTracking;                  /* counted in tracking_views: dragging or decelerating */
}
/* the main run loop runs in UITrackingRunLoopMode while a scroll view is dragged or decelerates, as on iOS: timers in
 * the default mode wait, those in the common modes keep firing */
static int tracking_views;
static void update_tracking(UIScrollView *s, BOOL active) {
    if (active == s->_countsTracking) return;
    s->_countsTracking = active;
    /* Hold the indicators through a stationary drag and any deceleration.
       Release can leave the offset unchanged, so request the expiry draw here. */
    if (active) ex_if(s).indicatorWake = 0;   /* ignore the pending wake from an earlier release */
    else s->_indicatorUntil = fmax(s->_indicatorUntil, isim_time() + 0.5);
    isim_ui_set_needs_display();
    tracking_views += active ? 1 : -1;
    isim_runloop_set_main_mode(tracking_views > 0 ? UITrackingRunLoopMode : NSDefaultRunLoopMode);
}
- (void)_isim_updateTracking { update_tracking(self, self.isDragging || self.isDecelerating); }
- (instancetype)initWithFrame:(CGRect)f {
    if ((self = [super initWithFrame:f])) {
        self.clipsToBounds = YES;
        _bounces = YES; _scrollEnabled = YES; _showsVerticalScrollIndicator = YES; _showsHorizontalScrollIndicator = YES;
        _decelerationRate = UIScrollViewDecelerationRateNormal; _scrollsToTop = YES;
        _pan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(_isim_pan:)];
        _pan.allowedScrollTypesMask = UIScrollTypeMaskAll;              /* a trackpad or mouse wheel scrolls it, as on iPad */
        [self addGestureRecognizer:_pan];
    }
    return self;
}
- (UIPanGestureRecognizer *)panGestureRecognizer { return _pan; }
- (void)setScrollEnabled:(BOOL)enabled {
    if (_scrollEnabled == enabled) return;
    _scrollEnabled = enabled;
    _pan.enabled = enabled;
    if (!enabled) {
        if (_decelerating) [self _stopAnimation];
        [self _isim_stopDragging];
    }
}

/* ---- geometry ---- */
- (CGPoint)contentOffset { return self.bounds.origin; }
/* nonzero while the scrolling physics (a drag, deceleration, a bounce, an animation's frames) sets the offset: those
   steps keep exact values (rounding each one would stall a bounce a pixel short of its rest); still through
   -setContentOffset:, so KVO and subclasses see every step, as on iOS */
- (void)_isim_physicsOffset:(CGPoint)o {
    __IsimScrollExtras *e = ex(self);
    e.physicsOffset = YES;
    self.contentOffset = o;
    e.physicsOffset = NO;
}
- (CGPoint)_isim_pixelAligned:(CGPoint)o {
    CGFloat scale = self.traitCollection.displayScale;
    if (!(scale > 0)) scale = UIScreen.mainScreen.scale;
    if (!(scale > 0) || !isfinite(o.x) || !isfinite(o.y)) return o;
    return CGPointMake(round(o.x * scale) / scale, round(o.y * scale) / scale);
}
- (void)setContentOffset:(CGPoint)o {
    _userScrolled = YES;                       /* an explicit position sticks (only an untouched view rests at the top) */
    /* as on iOS, a set offset lands on the device's pixel grid (1/3 pt at 3x), so reading it back can differ from the
       value set */
    /* Consume the flag before notifying observers: a delegate's own write, even on the same view, is external. */
    __IsimScrollExtras *e = ex_if(self);
    if (e.physicsOffset) e.physicsOffset = NO;
    else {
        if (e.scrollAnimating) [self _stopAnimation];
        o = [self _isim_pixelAligned:o];
        /* A growing list can adjust its origin from scrollViewDidScroll:.
           Free motion already integrates from the current offset. Carry
           the same correction into a captured drag or page destination.
           The explicit animated: API still interrupts every kind of motion. */
        if (_dragging || _decelerating) {
            CGPoint old = self.contentOffset;
            double dx = o.x - old.x, dy = o.y - old.y;
            if (_dragging) _dragStart = CGPointMake(_dragStart.x + dx, _dragStart.y + dy);
            if (_decelerating) e.snapShift = CGPointMake(e.snapShift.x + dx, e.snapShift.y + dy);
        }
    }
    [self _isim_applyOffset:o];
}
- (void)_isim_applyOffset:(CGPoint)o {
    CGRect b = self.bounds;
    if (CGPointEqualToPoint(o, b.origin)) return;
    b.origin = o;
    self.bounds = b;
    isim_ui_set_needs_display();
    [NSNotificationCenter.defaultCenter postNotificationName:@"_IsimScrollViewDidScroll" object:self];    /* navigation bars follow their content */
    id<UIScrollViewDelegate> d = _delegate;
    if ([d respondsToSelector:@selector(scrollViewDidScroll:)]) [d scrollViewDidScroll:self];
}
- (void)setContentOffset:(CGPoint)o animated:(BOOL)animated {
    [self _stopAnimation];
    if (!animated) { self.contentOffset = o; return; }
    o = [self _isim_pixelAligned:o];                    /* the animation ends on the pixel grid */
    CGPoint from = self.contentOffset; double start = isim_time();
    __weak UIScrollView *weakSelf = self;
    ex(self).scrollAnimating = YES;
    _anim = [NSTimer timerWithTimeInterval:1.0 / 60 repeats:YES block:^(NSTimer *t) {
        UIScrollView *s = weakSelf; if (!s || s->_anim != t) return;
        double k = fmin(1, (isim_time() - start) / 0.3); k = .5 - .5 * cos(M_PI * k);     /* as on a phone, to .1 % */
        [s _isim_physicsOffset:CGPointMake(from.x + (o.x - from.x) * k, from.y + (o.y - from.y) * k)];
        if (k >= 1 && s->_anim == t) {                 /* scrollViewDidScroll: can replace this animation */
            BOOL toTop = ex(s).toTop;
            [s _stopAnimation];
            id<UIScrollViewDelegate> d = s.delegate;
            if (toTop) { if ([d respondsToSelector:@selector(scrollViewDidScrollToTop:)]) [d scrollViewDidScrollToTop:s]; }
            else if ([d respondsToSelector:@selector(scrollViewDidEndScrollingAnimation:)]) [d scrollViewDidEndScrollingAnimation:s];
        }
    }];
    [NSRunLoop.mainRunLoop addTimer:_anim forMode:NSRunLoopCommonModes];
}
- (void)setContentSize:(CGSize)s { if (CGSizeEqualToSize(s, _contentSize)) return; _contentSize = s; [self _clampIfIdle]; isim_ui_set_needs_display(); }
- (void)setContentInset:(UIEdgeInsets)i { _contentInset = i; [self setNeedsLayout]; }
- (UIEdgeInsets)adjustedContentInset {
    UIEdgeInsets a = _contentInset;
    BOOL adjust = _contentInsetAdjustmentBehavior == UIScrollViewContentInsetAdjustmentAlways ||
        _contentInsetAdjustmentBehavior == UIScrollViewContentInsetAdjustmentAutomatic ||
        (_contentInsetAdjustmentBehavior == UIScrollViewContentInsetAdjustmentScrollableAxes && _contentSize.height > self.bounds.size.height);
    if (adjust) {
        UIEdgeInsets s = self.safeAreaInsets;
        a.top += s.top; a.bottom += s.bottom; a.left += s.left; a.right += s.right;
    }
    return a;
}
- (UIEdgeInsets)_isim_currentSafeAreaInsets {
    /* the safe area of a scroll view is measured on its frame (independent of scrolling) */
    UIView *sup = self.superview;
    if (!self.window || !sup) return UIEdgeInsetsZero;
    return isim_ui_safe_insets_for_rect(self, [sup convertRect:self.frame toView:nil]);
}
- (CGPoint)_minOffset { UIEdgeInsets a = self.adjustedContentInset; return CGPointMake(-a.left, -a.top); }
- (CGPoint)_maxOffset {
    UIEdgeInsets a = self.adjustedContentInset; CGSize b = self.bounds.size; CGPoint mn = [self _minOffset];
    return CGPointMake(MAX(mn.x, _contentSize.width + a.right - b.width), MAX(mn.y, _contentSize.height + a.bottom - b.height));
}
- (CGPoint)_clamped:(CGPoint)o {
    CGPoint mn = [self _minOffset], mx = [self _maxOffset];
    CGPoint al = ex_if(self).alignment;
    if (al.x != 0 || al.y != 0) {                  /* content smaller than the view rests at contentAlignmentPoint */
        UIEdgeInsets a = self.adjustedContentInset; CGSize b = self.bounds.size;
        double sx = b.width - (_contentSize.width + a.left + a.right), sy = b.height - (_contentSize.height + a.top + a.bottom);
        if (sx > 0) mn.x = mx.x = mn.x - sx * al.x;
        if (sy > 0) mn.y = mx.y = mn.y - sy * al.y;
    }
    return CGPointMake(fmin(fmax(o.x, mn.x), mx.x), fmin(fmax(o.y, mn.y), mx.y));
}
- (BOOL)_canScrollX { return _alwaysBounceHorizontal || [self _maxOffset].x > [self _minOffset].x; }
- (BOOL)_canScrollY { return _alwaysBounceVertical || [self _maxOffset].y > [self _minOffset].y; }
- (BOOL)gestureRecognizerShouldBegin:(UIGestureRecognizer *)g {
    if (g != _pan) return [super gestureRecognizerShouldBegin:g];
    if (!_scrollEnabled) return NO;
    if (g.numberOfTouches > 1 && self.pinchGestureRecognizer) return YES;
    /* Touch pans have already cleared an available axis. A discrete
       wheel event must choose a direction on its first delta. */
    if (g.numberOfTouches) return [self _canScrollX] || [self _canScrollY];
    CGPoint t = [_pan translationInView:self];
    return fabs(t.x) > fabs(t.y) ? [self _canScrollX] : [self _canScrollY];
}
- (void)_clampIfIdle {
    if (_dragging || _decelerating || _anim) return;
    if (!_userScrolled) { [self _isim_applyOffset:[self _clamped:[self _minOffset]]]; return; }     /* rest at the top until scrolled or positioned */
    CGPoint c = [self _clamped:self.contentOffset];
    if (!CGPointEqualToPoint(c, self.contentOffset)) [self _isim_physicsOffset:c];     /* clamped to the content's edge, exactly */
}
- (void)layoutSubviews {
    [super layoutSubviews];
    UIEdgeInsets a = self.adjustedContentInset;
    if (!UIEdgeInsetsEqualToEdgeInsets(a, _lastAdjusted)) {
        _lastAdjusted = a;
        [self adjustedContentInsetDidChange];
        id<UIScrollViewDelegate> d = _delegate;
        if ([d respondsToSelector:@selector(scrollViewDidChangeAdjustedContentInset:)]) [d scrollViewDidChangeAdjustedContentInset:self];
    }
    [self _clampIfIdle];
}
- (void)scrollRectToVisible:(CGRect)r animated:(BOOL)animated {
    CGPoint o = self.contentOffset; CGSize b = self.bounds.size; UIEdgeInsets a = self.adjustedContentInset;
    if (CGRectGetMaxY(r) > o.y + b.height - a.bottom) o.y = CGRectGetMaxY(r) - b.height + a.bottom;
    if (r.origin.y < o.y + a.top) o.y = r.origin.y - a.top;
    if (CGRectGetMaxX(r) > o.x + b.width - a.right) o.x = CGRectGetMaxX(r) - b.width + a.right;
    if (r.origin.x < o.x + a.left) o.x = r.origin.x - a.left;
    _userScrolled = YES;
    [self setContentOffset:[self _clamped:o] animated:animated];
}
- (void)flashScrollIndicators { _indicatorUntil = isim_time() + 0.6; isim_ui_set_needs_display(); }

/* ---- dragging ---- */
static double rubber(double overshoot, double dim) { double c = 0.55; return (1 - 1 / (fabs(overshoot) * c / fmax(dim, 1) + 1)) * dim * (overshoot < 0 ? -1 : 1); }
- (CGPoint)_rubberBanded:(CGPoint)o {
    CGPoint mn = [self _minOffset], mx = [self _maxOffset]; CGSize b = self.bounds.size;
    if (!_bounces) return [self _clamped:o];
    __IsimScrollExtras *x = ex_if(self); CGPoint c = [self _clamped:o];
    if (x.noBounceX) o.x = c.x;                    /* bouncesHorizontally / bouncesVertically NO */
    else if (o.x < mn.x) o.x = mn.x + rubber(o.x - mn.x, b.width); else if (o.x > mx.x) o.x = mx.x + rubber(o.x - mx.x, b.width);
    if (x.noBounceY) o.y = c.y;
    else if (o.y < mn.y) o.y = mn.y + rubber(o.y - mn.y, b.height); else if (o.y > mx.y) o.y = mx.y + rubber(o.y - mx.y, b.height);
    return o;
}
/* The projected target and every frame use the same continuous exponential decay. */
static double scroll_decay_rate(double rate) {
    return -1000 * log(rate > 0 && rate < 1 ? rate : UIScrollViewDecelerationRateNormal);
}
- (void)_isim_pan:(UIPanGestureRecognizer *)g { [self _isim_panStep:g]; [self _isim_updateTracking]; }
- (void)_isim_panStep:(UIPanGestureRecognizer *)g {
    if (!_scrollEnabled || (!_dragging && g.state != UIGestureRecognizerStateBegan)) return;
    if ([self respondsToSelector:@selector(isZooming)] && self.zooming) {      /* the pinch moves the content (UIScrollViewZoom.m) */
        BOOL ending = g.state == UIGestureRecognizerStateEnded || g.state == UIGestureRecognizerStateCancelled;
        [g setTranslation:CGPointZero inView:self]; _dragStart = self.contentOffset; _dragging = _tracking = !ending; _userScrolled = YES;
        return;
    }
    id<UIScrollViewDelegate> d = _delegate;
    switch (g.state) {
    case UIGestureRecognizerStateBegan:
        [self _stopAnimation];
        _dragging = _tracking = YES; _userScrolled = YES;
        _dragStart = self.contentOffset; ex_if(self).lockAxis = 0;
        if (_keyboardDismissMode == UIScrollViewKeyboardDismissModeOnDrag || _keyboardDismissMode == UIScrollViewKeyboardDismissModeOnDragWithAccessory)
            [isim_ui_first_responder() resignFirstResponder];
        isim_ui_perf_signpost("ScrollDragging", 1, (__bridge void *)self);
        if ([d respondsToSelector:@selector(scrollViewWillBeginDragging:)]) [d scrollViewWillBeginDragging:self];
        if (!_dragging) return;
        /* fall through */
    case UIGestureRecognizerStateChanged: {
        /* interactive: the keyboard goes away when the finger drags down into it (adapted: it does not follow the finger) */
        if ((_keyboardDismissMode == UIScrollViewKeyboardDismissModeInteractive || _keyboardDismissMode == UIScrollViewKeyboardDismissModeInteractiveWithAccessory) &&
            [g velocityInView:self].y > 0) {
            CGRect kb = isim_ui_keyboard_frame();
            if (!CGRectIsEmpty(kb) && [g locationInView:nil].y >= CGRectGetMinY(kb)) [isim_ui_first_responder() resignFirstResponder];
        }
        CGPoint t = [g translationInView:self];
        __IsimScrollExtras *x = ex_if(self);
        if (x.lock) {                              /* directional lock: the first clear direction wins */
            if (!x.lockAxis && hypot(t.x, t.y) > 10) x.lockAxis = fabs(t.x) > fabs(t.y) * 1.5 ? 1 : fabs(t.y) > fabs(t.x) * 1.5 ? 2 : 3;
            if (x.lockAxis == 1) t.y = 0; else if (x.lockAxis == 2) t.x = 0; else if (!x.lockAxis) t = CGPointZero;
        }
        CGPoint o = CGPointMake(_dragStart.x - ([self _canScrollX] ? t.x : 0), _dragStart.y - ([self _canScrollY] ? t.y : 0));
        [self _isim_physicsOffset:[self _rubberBanded:o]];
        break; }
    case UIGestureRecognizerStateEnded: case UIGestureRecognizerStateCancelled: {
        _dragging = _tracking = NO;
        CGPoint v = g.state == UIGestureRecognizerStateCancelled || _decelerationRate <= 0 ? CGPointZero : [g velocityInView:self];
        _velocity = CGPointMake([self _canScrollX] ? -v.x : 0, [self _canScrollY] ? -v.y : 0);
        int lockAxis = ex_if(self).lock ? ex_if(self).lockAxis : 0;
        if (lockAxis == 1) _velocity.y = 0; else if (lockAxis == 2) _velocity.x = 0;
        /* where deceleration would stop: v / (-1000 ln rate) past the current offset */
        CGPoint o = self.contentOffset; double kk = scroll_decay_rate(_decelerationRate);
        CGPoint natural = [self _clamped:CGPointMake(o.x + _velocity.x / kk, o.y + _velocity.y / kk)], target = natural;
        if (_pagingEnabled) {
            CGSize page = self.bounds.size;
            for (int axis = 0; axis < 2; axis++) {
                double len = axis ? page.height : page.width; if (len <= 0) continue;
                double start = axis ? _dragStart.y : _dragStart.x, cur = axis ? o.y : o.x, vel = axis ? _velocity.y : _velocity.x;
                double base = round(start / len), idx = round(cur / len);
                if (fabs(vel) > 300) idx = base + (vel > 0 ? 1 : -1);
                idx = fmax(base - 1, fmin(base + 1, idx));
                if (axis) target.y = idx * len; else target.x = idx * len;
            }
            target = [self _clamped:target];
        }
        CGPoint free = target;
        if (!_pagingEnabled) target.y = [self _isim_barStop:target.y];
        BOOL barRests = target.y != free.y;
        CGPoint proposed = target;
        NSUInteger generation = ex(self).stopGeneration;
        if ([d respondsToSelector:@selector(scrollViewWillEndDragging:withVelocity:targetContentOffset:)])
            [d scrollViewWillEndDragging:self withVelocity:CGPointMake(_velocity.x / 1000, _velocity.y / 1000) targetContentOffset:&target];   /* points per millisecond */
        target = [self _clamped:target];
        BOOL snap = _pagingEnabled || !CGPointEqualToPoint(proposed, target) || !CGPointEqualToPoint(target, natural);
        BOOL decel = snap ? !CGPointEqualToPoint(target, o) : (hypot(_velocity.x, _velocity.y) > 30 || !CGPointEqualToPoint([self _clamped:o], o));
        if (generation != ex(self).stopGeneration || !_scrollEnabled) decel = NO;
        isim_ui_perf_signpost("ScrollDragging", 0, (__bridge void *)self);
        if ([d respondsToSelector:@selector(scrollViewDidEndDragging:willDecelerate:)]) [d scrollViewDidEndDragging:self willDecelerate:decel];
        if (!decel || generation != ex(self).stopGeneration || !_scrollEnabled) return;
        if (snap) {
            /* A fling that ends at a stop of the bar keeps its speed. */
            double way = target.y - o.y, speed = barRests && CGPointEqualToPoint(proposed, target) && way * _velocity.y > 0 ? fabs(_velocity.y) : 0;
            [self _snapTo:target in:speed > 0 ? fmax(.35, fmin(1.5, 3 * fabs(way) / speed)) : .35];
        }
        else [self _startDeceleration];
        break; }
    default: break;
    }
}
- (void)_isim_beginDeceleration:(NSTimer *)timer {
    _anim = timer;
    [NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
    _decelerating = YES; update_tracking(self, YES);
    isim_ui_perf_signpost("ScrollDeceleration", 1, (__bridge void *)self);
    /* The delegate can synchronously stop or replace the timer. */
    id<UIScrollViewDelegate> d = _delegate;
    if ([d respondsToSelector:@selector(scrollViewWillBeginDecelerating:)]) [d scrollViewWillBeginDecelerating:self];
}
- (void)_startDeceleration {
    _lastTick = isim_time();
    __weak UIScrollView *weakSelf = self;
    [self _isim_beginDeceleration:[NSTimer timerWithTimeInterval:1.0 / 60 repeats:YES block:^(NSTimer *t) { [weakSelf _decelStep:t]; }]];
}
- (void)_decelStep:(NSTimer *)timer {
    if (_anim != timer) return;
    double now = isim_time(), dt = fmin(now - _lastTick, 0.05); _lastTick = now;
    CGPoint o = self.contentOffset, c = [self _clamped:o];
    double k = scroll_decay_rate(_decelerationRate), decay = exp(-k * dt), travel = -expm1(-k * dt) / k;
    for (int axis = 0; axis < 2; axis++) {
        double *v = axis ? &_velocity.y : &_velocity.x, *p = axis ? &o.y : &o.x, lim = axis ? c.y : c.x;
        if (*p != lim) {                                   /* outside: spring back (critically damped) */
            double k = 1 - exp(-dt * 12);
            *v = 0; *p += (lim - *p) * k;
            if (fabs(*p - lim) < 0.5) *p = lim;
        } else {
            *p += *v * travel; *v *= decay;
            CGPoint cc = [self _clamped:o];
            double clim = axis ? cc.y : cc.x;
            if (*p != clim && (!_bounces || (axis ? ex_if(self).noBounceY : ex_if(self).noBounceX))) { *p = clim; *v = 0; }
        }
    }
    /* Resolve the sub-point tail at the projected rest position instead of losing distance at a speed cutoff. */
    BOOL done = hypot(_velocity.x, _velocity.y) < fmin(8, k * 0.5) && CGPointEqualToPoint([self _clamped:o], o);
    if (done) o = [self _clamped:CGPointMake(o.x + _velocity.x / k, o.y + _velocity.y / k)];
    [self _isim_physicsOffset:o];
    if (_anim != timer) return;
    if (done) {
        [self _stopAnimation];
        id<UIScrollViewDelegate> d = _delegate;
        if ([d respondsToSelector:@selector(scrollViewDidEndDecelerating:)]) [d scrollViewDidEndDecelerating:self];
    }
}
/* A navigation bar above the content has stops: how far the content is scrolled when the bar's search field is gone, and its
   large title. When a drag would leave it between two of them, the nearer one is taken. */
- (void)_isim_setBarStops:(NSArray<NSNumber *> *)stops { if (stops.count || ex_if(self).barStops) ex(self).barStops = stops; }
- (CGFloat)_isim_barStop:(CGFloat)y {
    CGFloat top = -self.adjustedContentInset.top, from = 0, last = [self _clamped:CGPointMake(0, CGFLOAT_MAX)].y - top;
    for (NSNumber *n in ex_if(self).barStops) {
        CGFloat to = n.doubleValue, at = y - top;
        if (at > from && at < to) return top + (at - from < (to - from) / 2 || to > last + .01 ? from : to);
        from = to;
    }
    return y;
}
/* paging / adjusted targets: a short ease-out glide to the target, reported as deceleration */
- (void)_snapTo:(CGPoint)target in:(double)dur {
    ex(self).snapShift = CGPointZero;
    CGPoint from = self.contentOffset; double start = isim_time();
    __weak UIScrollView *weakSelf = self;
    [self _isim_beginDeceleration:[NSTimer timerWithTimeInterval:1.0 / 60 repeats:YES block:^(NSTimer *t) {
        UIScrollView *s = weakSelf; if (!s || s->_anim != t) return;
        double k = fmin(1, (isim_time() - start) / dur); k = 1 - pow(1 - k, 3);
        CGPoint shift = ex_if(s).snapShift;
        CGPoint end = [s _clamped:CGPointMake(target.x + shift.x, target.y + shift.y)];
        CGPoint begin = CGPointMake(from.x + shift.x, from.y + shift.y);
        [s _isim_physicsOffset:CGPointMake(begin.x + (end.x - begin.x) * k, begin.y + (end.y - begin.y) * k)];
        if (s->_anim != t) return;
        if (k >= 1) {
            [s _stopAnimation];
            id<UIScrollViewDelegate> dd = s.delegate;
            if ([dd respondsToSelector:@selector(scrollViewDidEndDecelerating:)]) [dd scrollViewDidEndDecelerating:s];
        }
    }]];
}
- (void)_stopAnimation {
    [_anim invalidate]; _anim = nil;
    __IsimScrollExtras *e = ex_if(self);
    e.scrollAnimating = e.toTop = NO;
    e.snapShift = CGPointZero;
    e.stopGeneration++;
    if (_decelerating) {
        _decelerating = NO;
        _velocity = CGPointZero;
        isim_ui_perf_signpost("ScrollDeceleration", 0, (__bridge void *)self);
    }
    [self _isim_updateTracking];
}
- (void)_isim_stopDragging {
    if (!_dragging) return;
    _dragging = _tracking = NO;
    if (_pan.enabled) { _pan.enabled = NO; _pan.enabled = YES; }
    isim_ui_perf_signpost("ScrollDragging", 0, (__bridge void *)self);
    [self _isim_updateTracking];
}
- (void)dealloc { [_anim invalidate]; if (_countsTracking) { tracking_views--; isim_runloop_set_main_mode(tracking_views > 0 ? UITrackingRunLoopMode : NSDefaultRunLoopMode); } }

/* ---- indicators ---- */
- (void)setShowsVerticalScrollIndicator:(BOOL)show {
    if (_showsVerticalScrollIndicator == show) return;
    _showsVerticalScrollIndicator = show;
    isim_ui_set_needs_display();
}
- (void)setShowsHorizontalScrollIndicator:(BOOL)show {
    if (_showsHorizontalScrollIndicator == show) return;
    _showsHorizontalScrollIndicator = show;
    isim_ui_set_needs_display();
}
- (void)setVerticalScrollIndicatorInsets:(UIEdgeInsets)i {
    if (UIEdgeInsetsEqualToEdgeInsets(_verticalScrollIndicatorInsets, i)) return;
    _verticalScrollIndicatorInsets = i;
    isim_ui_set_needs_display();
}
- (void)setHorizontalScrollIndicatorInsets:(UIEdgeInsets)i {
    if (UIEdgeInsetsEqualToEdgeInsets(_horizontalScrollIndicatorInsets, i)) return;
    _horizontalScrollIndicatorInsets = i;
    isim_ui_set_needs_display();
}
- (void)_isim_drawOverlay {
    double remaining = _indicatorUntil - isim_time();
    if (!_countsTracking && remaining <= 0) return;
    CGSize b = self.bounds.size; CGPoint o = self.contentOffset; UIEdgeInsets a = self.adjustedContentInset;
    double col[4] = { 0, 0, 0, 0.35 };
    UIScrollViewIndicatorStyle is = ex_if(self).indicatorStyle;
    if (is == UIScrollViewIndicatorStyleWhite || (is == UIScrollViewIndicatorStyleDefault && isim_ui_style() == UIUserInterfaceStyleDark)) col[0] = col[1] = col[2] = 1;
    double contentH = _contentSize.height + a.top + a.bottom, viewH = b.height;
    /* verticalScrollIndicatorInsets / horizontalScrollIndicatorInsets move the indicators in from the edges */
    UIEdgeInsets vi = self.verticalScrollIndicatorInsets, hi = self.horizontalScrollIndicatorInsets;
    if (ex_if(self).noAutoIndicators) {            /* the indicators ignore the safe area: only their own insets */
        UIEdgeInsets sa = self.safeAreaInsets;
        vi.top -= sa.top; vi.bottom -= sa.bottom; hi.left -= sa.left; hi.right -= sa.right; hi.bottom -= sa.bottom;
    }
    BOOL drewIndicator = NO;
    if (_showsVerticalScrollIndicator && contentH > viewH + 0.5) {
        double track = viewH - a.top - a.bottom - vi.top - vi.bottom - 6, len = fmax(36, track * viewH / contentH);
        double pos = (o.y + a.top) / (contentH - viewH); pos = fmin(fmax(pos, 0), 1);
        drewIndicator = YES;
        isim_gfx_fill_rounded(o.x + b.width - 6 - vi.right, o.y + a.top + vi.top + 3 + (track - len) * pos, 3, len, 1.5, col);
    }
    double contentW = _contentSize.width + a.left + a.right;
    if (_showsHorizontalScrollIndicator && contentW > b.width + 0.5) {
        double track = b.width - hi.left - hi.right - 6, len = fmax(36, track * b.width / contentW);
        double pos = (o.x + a.left) / (contentW - b.width); pos = fmin(fmax(pos, 0), 1);
        drewIndicator = YES;
        isim_gfx_fill_rounded(o.x + hi.left + 3 + (track - len) * pos, o.y + b.height - a.bottom - hi.bottom - 6, len, 3, 1.5, col);
    }
    if (_countsTracking) return;
    if (!drewIndicator) {
        ex_if(self).indicatorWake = 0;  /* hidden or no longer scrollable, including after a flash */
        return;
    }
    /* Wake once to clear the indicators. A later flash may extend the deadline. */
    __IsimScrollExtras *e = ex(self);
    double deadline = _indicatorUntil;
    if (!e.indicatorWake || deadline < e.indicatorWake) {
        e.indicatorWake = deadline;
        __weak __IsimScrollExtras *pending = e;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(remaining * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            __IsimScrollExtras *state = pending;
            if (state.indicatorWake != deadline) return;
            state.indicatorWake = 0;
            isim_ui_set_needs_display();
        });
    }
}

/* ---- the documentation sweep's members (#9) ---- */
- (void)adjustedContentInsetDidChange {}
- (BOOL)isDirectionalLockEnabled { return ex_if(self).lock; }
- (void)setDirectionalLockEnabled:(BOOL)l { ex(self).lock = l; }
- (BOOL)bouncesHorizontally { return !ex_if(self).noBounceX; }
- (void)setBouncesHorizontally:(BOOL)b { ex(self).noBounceX = !b; }
- (BOOL)bouncesVertically { return !ex_if(self).noBounceY; }
- (void)setBouncesVertically:(BOOL)b { ex(self).noBounceY = !b; }
- (BOOL)isScrollAnimating { return ex_if(self).scrollAnimating; }
- (void)stopScrollingAndZooming {
    [self _stopAnimation];
    [self _isim_stopDragging];
    [self _isim_stopZoomAnimation];
    NSLog(@"isim: scroll view stopped at %@", NSStringFromCGPoint(self.contentOffset));
}
- (UIScrollViewIndicatorStyle)indicatorStyle { return ex_if(self).indicatorStyle; }
- (void)setIndicatorStyle:(UIScrollViewIndicatorStyle)s { ex(self).indicatorStyle = s; isim_ui_set_needs_display(); }
- (BOOL)automaticallyAdjustsScrollIndicatorInsets { return !ex_if(self).noAutoIndicators; }
- (void)setAutomaticallyAdjustsScrollIndicatorInsets:(BOOL)a { ex(self).noAutoIndicators = !a; isim_ui_set_needs_display(); }
- (UIEdgeInsets)scrollIndicatorInsets { return self.verticalScrollIndicatorInsets; }
- (void)setScrollIndicatorInsets:(UIEdgeInsets)i { self.verticalScrollIndicatorInsets = i; self.horizontalScrollIndicatorInsets = i; }
- (void)withScrollIndicatorsShownForContentOffsetChanges:(void (NS_NOESCAPE ^)(void))changes {
    changes();
    [self flashScrollIndicators];
}
- (BOOL)touchesShouldBegin:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event inContentView:(UIView *)view { return YES; }
- (BOOL)touchesShouldCancelInContentView:(UIView *)view { return ![view isKindOfClass:[UIControl class]]; }
- (BOOL)canCancelContentTouches { return !ex_if(self).cannotCancel; }
- (void)setCanCancelContentTouches:(BOOL)c { ex(self).cannotCancel = !c; }
- (BOOL)delaysContentTouches { return !ex_if(self).noDelay; }
- (void)setDelaysContentTouches:(BOOL)d { ex(self).noDelay = !d; }
- (UIGestureRecognizer *)directionalPressGestureRecognizer {
    __IsimScrollExtras *x = ex(self);
    if (!x.press) { x.press = [[UIGestureRecognizer alloc] initWithTarget:nil action:NULL]; x.press.enabled = NO; }
    return x.press;
}
- (CGPoint)contentAlignmentPoint { return ex_if(self).alignment; }
- (void)setContentAlignmentPoint:(CGPoint)p { ex(self).alignment = p; [self setNeedsLayout]; }
- (BOOL)transfersHorizontalScrollingToParent { return !ex_if(self).noTransferX; }
- (void)setTransfersHorizontalScrollingToParent:(BOOL)t { ex(self).noTransferX = !t; }
- (BOOL)transfersVerticalScrollingToParent { return !ex_if(self).noTransferY; }
- (void)setTransfersVerticalScrollingToParent:(BOOL)t { ex(self).noTransferY = !t; }
- (BOOL)allowsKeyboardScrolling { return !ex_if(self).noKeyboard; }
- (void)setAllowsKeyboardScrolling:(BOOL)a { ex(self).noKeyboard = !a; }
/* the status bar tap: to the top (the delegate may refuse), then scrollViewDidScrollToTop: */
- (BOOL)_isim_scrollToTop {
    id<UIScrollViewDelegate> d = _delegate;
    if ([d respondsToSelector:@selector(scrollViewShouldScrollToTop:)] && ![d scrollViewShouldScrollToTop:self]) return NO;
    CGPoint top = CGPointMake(self.contentOffset.x, [self _minOffset].y);
    _userScrolled = YES;
    if (CGPointEqualToPoint(top, self.contentOffset)) { if ([d respondsToSelector:@selector(scrollViewDidScrollToTop:)]) [d scrollViewDidScrollToTop:self]; return YES; }
    [self setContentOffset:top animated:YES];
    ex(self).toTop = YES;
    return YES;
}
/* hardware keyboard scrolling: a line (arrows), a page (Page Up / Down, Space; Shift-Space back), the ends (Home, End) */
- (BOOL)_isim_keyboardScroll:(int)hid shift:(BOOL)shift {
    CGPoint o = self.contentOffset, mn = [self _minOffset], mx = [self _maxOffset];
    CGSize b = self.bounds.size; UIEdgeInsets a = self.adjustedContentInset;
    double page = fmax(40, b.height - a.top - a.bottom - 44);
    switch (hid) {
    case 0x51: o.y += 40; break;                   /* down */
    case 0x52: o.y -= 40; break;                   /* up */
    case 0x4F: o.x += 40; break;                   /* right */
    case 0x50: o.x -= 40; break;                   /* left */
    case 0x4E: o.y += page; break;                 /* Page Down */
    case 0x4B: o.y -= page; break;                 /* Page Up */
    case 0x2C: o.y += shift ? -page : page; break; /* Space */
    case 0x4A: o.y = mn.y; break;                  /* Home */
    case 0x4D: o.y = mx.y; break;                  /* End */
    default: return NO;
    }
    o = [self _clamped:o];
    if (CGPointEqualToPoint(o, self.contentOffset)) return YES;
    _userScrolled = YES;
    [self setContentOffset:o animated:YES];
    [self flashScrollIndicators];
    return YES;
}
/* the drag that starts on content: may the scroll view take it (touchesShouldCancelInContentView:, canCancelContentTouches) */
- (BOOL)_isim_mayCancelContent:(UIView *)hit defaultCancels:(BOOL)dflt {
    if (!hit || hit == self) return YES;
    if (ex_if(self).cannotCancel) {
        for (UIView *v = hit; v && v != self; v = v.superview) if ([v isKindOfClass:[UIControl class]]) return NO;
        return YES;
    }
    if ([self methodForSelector:@selector(touchesShouldCancelInContentView:)] != [UIScrollView instanceMethodForSelector:@selector(touchesShouldCancelInContentView:)])
        return [self touchesShouldCancelInContentView:hit];
    return dflt;
}

/* ---- Auto Layout ---- */
- (UILayoutGuide *)contentLayoutGuide {
    if (!_contentGuide) { _contentGuide = [UILayoutGuide new]; _contentGuide.identifier = @"UIScrollView-contentLayoutGuide"; [self addLayoutGuide:_contentGuide]; }
    _contentFromLayout = YES;          /* whoever asks for the content guide sizes the content with it */
    return _contentGuide;
}
- (UILayoutGuide *)frameLayoutGuide {
    if (!_frameGuide) {
        _frameGuide = [UILayoutGuide new]; _frameGuide.owningView = self; _frameGuide.identifier = @"UIScrollView-frameLayoutGuide";
        __weak UIScrollView *w = self;
        [_frameGuide _isim_setFrameProvider:^CGRect { return w.bounds; }];
        [self addLayoutGuide:_frameGuide];
    }
    return _frameGuide;
}
- (void)_isim_addEngineConstraints:(isim_al *)al {
    if (!_contentGuide) return;
    /* the content area starts at the scroll view's origin; its size comes from the content's constraints */
    isim_al_add(al, _contentGuide, NSLayoutAttributeLeft, NSLayoutRelationEqual, self, NSLayoutAttributeLeft, 1, 0, 1001);
    isim_al_add(al, _contentGuide, NSLayoutAttributeTop, NSLayoutRelationEqual, self, NSLayoutAttributeTop, 1, 0, 1001);
    isim_al_add(al, _contentGuide, NSLayoutAttributeWidth, NSLayoutRelationEqual, nil, NSLayoutAttributeNotAnAttribute, 1, _contentSize.width, 0.01);
    isim_al_add(al, _contentGuide, NSLayoutAttributeHeight, NSLayoutRelationEqual, nil, NSLayoutAttributeNotAnAttribute, 1, _contentSize.height, 0.01);
}
- (void)_isim_didSolve {
    if (!_contentGuide || !_contentFromLayout) return;
    CGRect f = _contentGuide.layoutFrame;
    self.contentSize = CGSizeMake(MAX(0, f.size.width), MAX(0, f.size.height));
}
- (void)_isim_markContentFromLayout { _contentFromLayout = YES; }
@end

/* ================= scroll edge effects (iOS 26) ================= */
@implementation UIScrollEdgeEffectStyle { int _kind; }
static UIScrollEdgeEffectStyle *edge_style(int kind) {
    static UIScrollEdgeEffectStyle *styles[3];
    if (!styles[kind]) { styles[kind] = [UIScrollEdgeEffectStyle new]; styles[kind]->_kind = kind; }
    return styles[kind];
}
+ (UIScrollEdgeEffectStyle *)automaticStyle { return edge_style(0); }
+ (UIScrollEdgeEffectStyle *)softStyle { return edge_style(1); }
+ (UIScrollEdgeEffectStyle *)hardStyle { return edge_style(2); }
- (int)_isim_kind { return _kind; }
- (NSString *)description { return _kind == 2 ? @"hard" : _kind == 1 ? @"soft" : @"automatic"; }
@end
@implementation UIScrollEdgeEffect
- (instancetype)init { if ((self = [super init])) _style = UIScrollEdgeEffectStyle.automaticStyle; return self; }
- (void)setStyle:(UIScrollEdgeEffectStyle *)s { _style = s ?: UIScrollEdgeEffectStyle.automaticStyle; isim_ui_set_needs_display(); }
- (void)setHidden:(BOOL)h { _hidden = h; isim_ui_set_needs_display(); }
@end
static char k_edges;
@implementation UIScrollView (UIScrollEdgeEffect)
- (UIScrollEdgeEffect *)_isim_edge:(NSUInteger)i {
    NSMutableArray *a = objc_getAssociatedObject(self, &k_edges);
    if (!a) { a = [NSMutableArray array]; for (int k = 0; k < 4; k++) [a addObject:[UIScrollEdgeEffect new]]; objc_setAssociatedObject(self, &k_edges, a, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
    return a[i];
}
- (UIScrollEdgeEffect *)topEdgeEffect { return [self _isim_edge:0]; }
- (UIScrollEdgeEffect *)leftEdgeEffect { return [self _isim_edge:1]; }
- (UIScrollEdgeEffect *)bottomEdgeEffect { return [self _isim_edge:2]; }
- (UIScrollEdgeEffect *)rightEdgeEffect { return [self _isim_edge:3]; }
@end
/* how a bar draws the edge it shares with the scroll view: 0 fade, 1 hard, 2 none */
int isim_ui_edge_effect_mode(UIScrollView *sv, BOOL bottom) {
    if (!sv || !objc_getAssociatedObject(sv, &k_edges)) return 0;
    UIScrollEdgeEffect *e = bottom ? sv.bottomEdgeEffect : sv.topEdgeEffect;
    if (e.hidden) return 2;
    int kind = [(id)e.style _isim_kind];
    return kind == 2 ? 1 : kind == 1 ? 3 : 0;
}

/* ================= scroll edge element containers (iOS 26) ================= */
@implementation UIScrollEdgeElementContainerInteraction { __weak UIView *_view; }
- (UIView *)view { return _view; }
- (void)willMoveToView:(UIView *)view {}
- (void)didMoveToView:(UIView *)view { _view = view; }
@end

/* the visible scroll views of a window (status bar taps, keyboard scrolling) */
static void collect_scrolls(UIView *v, UIWindow *w, NSMutableArray *out) {
    if (v.hidden || v.alpha <= 0.01) return;
    if ([v isKindOfClass:[UIScrollView class]]) {
        CGRect r = [v convertRect:v.bounds toView:nil];
        if (CGRectIntersectsRect(r, w.bounds) && r.size.width > 1 && r.size.height > 1) [out addObject:v];
    }
    for (UIView *s in v.subviews) collect_scrolls(s, w, out);
}
static BOOL scrolls_vertically(UIScrollView *s) { UIEdgeInsets a = s.adjustedContentInset; return s.contentSize.height + a.top + a.bottom > s.bounds.size.height + 0.5; }
/* a tap on the status bar: the one visible scroll view with scrollsToTop that can scroll goes to its top (as on iOS,
   none when several qualify) */
BOOL isim_ui_status_bar_tap(UIWindow *w) {
    NSMutableArray<UIScrollView *> *all = [NSMutableArray array], *cands = [NSMutableArray array];
    collect_scrolls(w, w, all);
    for (UIScrollView *s in all) if (s.scrollsToTop && s.scrollEnabled && scrolls_vertically(s)) [cands addObject:s];
    if (cands.count != 1) { NSLog(@"isim: status bar tap: %lu scroll view(s) with scrollsToTop", (unsigned long)cands.count); return NO; }
    BOOL ok = [cands[0] _isim_scrollToTop];
    NSLog(@"isim: status bar tap: %@ %@", NSStringFromClass(cands[0].class), ok ? @"scrolls to top" : @"declined");
    return ok;
}
/* an unhandled arrow / page / Home / End key: the largest visible scroll view that allows keyboard scrolling */
BOOL isim_ui_keyboard_scroll(UIWindow *w, int hid, BOOL shift) {
    NSMutableArray<UIScrollView *> *all = [NSMutableArray array];
    collect_scrolls(w, w, all);
    UIScrollView *best = nil; double area = 0;
    for (UIScrollView *s in all) {
        if (!s.allowsKeyboardScrolling || !s.scrollEnabled) continue;
        double a = s.bounds.size.width * s.bounds.size.height;
        if (a > area) { area = a; best = s; }
    }
    return best && [best _isim_keyboardScroll:hid shift:shift];
}
/* a drag starting on a content view (UIApplication.m): may this scroll view's pan take it */
BOOL isim_ui_scroll_may_take(UIScrollView *s, UIView *hit, BOOL dflt) { return [s _isim_mayCancelContent:hit defaultCancels:dflt]; }
/* a touch landing in content: touchesShouldBegin:withEvent:inContentView: of the scroll views around it (overridden);
   NO keeps the touch in the scroll view */
UIView *isim_ui_scroll_touch_target(UIView *hit, UITouch *t) {
    for (UIView *v = hit.superview; v; v = v.superview) {
        if (![v isKindOfClass:[UIScrollView class]]) continue;
        UIScrollView *s = (UIScrollView *)v;
        if ([s methodForSelector:@selector(touchesShouldBegin:withEvent:inContentView:)] == [UIScrollView instanceMethodForSelector:@selector(touchesShouldBegin:withEvent:inContentView:)]) continue;
        if (![s touchesShouldBegin:[NSSet setWithObject:t] withEvent:nil inContentView:hit]) return s;
    }
    return hit;
}
