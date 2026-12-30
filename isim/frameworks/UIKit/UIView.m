/* isim UIKit: UIResponder, UIView, layout guides, NSLayoutConstraint/anchors and a small
 * constraint resolver (ARC).
 *
 * Auto Layout: a Cassowary solver (Cassowary.c) per window; see "Auto Layout engine" below. */
#import "UIKitPrivate.h"
#import <objc/runtime.h>
/* UIViewExtras.m */
void isim_ui_mark_needs_update_constraints(UIView *v);
void isim_ui_update_constraints_in(UIView *v);
void isim_ui_update_constraints_pass(void);
void isim_ui_view_entered_window(UIView *v);
UITraitCollection *isim_ui_clamp_content_size(UIView *v, UITraitCollection *t);
UIEdgeInsets isim_ui_effective_margins(UIView *v);
CGRect isim_ui_margins_rect(UIView *v);   /* the margins guide's frame */
UIEdgeInsets isim_ui_alignment_insets(id item);
#import "CAPrivate.h"
#include "Cassowary.h"
#include <math.h>

const CGFloat UIViewNoIntrinsicMetric = -1;
const CGSize UILayoutFittingCompressedSize = { 0, 0 };
const CGSize UILayoutFittingExpandedSize = { 10000, 10000 };

/* ================= UIResponder ================= */
@implementation UIResponder
- (UIResponder *)nextResponder { return nil; }
- (BOOL)canBecomeFirstResponder { return NO; }
- (BOOL)canResignFirstResponder { return YES; }
static __weak UIResponder *first_responder;
static BOOL handing_over;      /* the old responder resigns for a new one: the keyboard hears only about the new one */
UIResponder *isim_ui_first_responder(void) { return first_responder; }
- (BOOL)isFirstResponder { return first_responder == self; }
- (BOOL)becomeFirstResponder {
    if (first_responder == self) return YES;
    if (!self.canBecomeFirstResponder) return NO;
    UIResponder *old = first_responder;
    if (old) {                 /* moving between text inputs keeps the keyboard up (no hide / show), as on iOS */
        BOOL was = handing_over; handing_over = YES;
        BOOL ok = [old resignFirstResponder];
        handing_over = was;
        if (!ok) return NO;
    }
    first_responder = self;
    [NSNotificationCenter.defaultCenter postNotificationName:@"_IsimFirstResponderDidChange" object:self];
    return YES;
}
- (BOOL)resignFirstResponder {
    if (first_responder == self) {
        first_responder = nil;
        if (!handing_over) [NSNotificationCenter.defaultCenter postNotificationName:@"_IsimFirstResponderDidChange" object:nil];
    }
    return YES;
}
- (void)touchesBegan:(NSSet *)t withEvent:(UIEvent *)e { [self.nextResponder touchesBegan:t withEvent:e]; }
- (void)touchesMoved:(NSSet *)t withEvent:(UIEvent *)e { [self.nextResponder touchesMoved:t withEvent:e]; }
- (void)touchesEnded:(NSSet *)t withEvent:(UIEvent *)e { [self.nextResponder touchesEnded:t withEvent:e]; }
- (void)touchesCancelled:(NSSet *)t withEvent:(UIEvent *)e { [self.nextResponder touchesCancelled:t withEvent:e]; }
- (BOOL)canPerformAction:(SEL)action withSender:(id)sender { return [self respondsToSelector:action]; }
@end

/* ================= anchors & constraints ================= */
@interface NSLayoutAnchor ()
@property (nonatomic, weak) id item;
@property (nonatomic) NSLayoutAttribute attr;
+ (instancetype)_item:(id)item attr:(NSLayoutAttribute)a;
@end

@interface NSLayoutConstraint ()
@property (nullable, readwrite, weak) id firstItem, secondItem;
@property (readwrite) NSLayoutAttribute firstAttribute, secondAttribute;
@property (readwrite) NSLayoutRelation relation;
@property (readwrite) CGFloat multiplier;
@end

static NSMutableArray<NSLayoutConstraint *> *active_constraints;
static BOOL al_applying, al_tamic_moved;
void isim_ui_constraints_changed(void);
static void relayout_item(id item) {
    isim_ui_constraints_changed();
    if ([item isKindOfClass:[UIView class]]) { UIView *v = item; [v.superview setNeedsLayout]; [v setNeedsLayout]; if ([v.superview isKindOfClass:[UIStackView class]]) [v.superview.superview setNeedsLayout]; }
    else if ([item isKindOfClass:[UILayoutGuide class]]) [[item owningView] setNeedsLayout];
}

@implementation NSLayoutConstraint
@synthesize active = _active, priority = _priority, constant = _constant;
- (BOOL)isActive { return _active; }
- (UILayoutPriority)priority { return _priority; }
- (CGFloat)constant { return _constant; }
+ (instancetype)constraintWithItem:(id)v1 attribute:(NSLayoutAttribute)a1 relatedBy:(NSLayoutRelation)rel toItem:(id)v2 attribute:(NSLayoutAttribute)a2 multiplier:(CGFloat)m constant:(CGFloat)c {
    NSLayoutConstraint *k = [self new];
    k.firstItem = v1; k.firstAttribute = a1; k.relation = rel; k.secondItem = v2; k.secondAttribute = v2 ? a2 : NSLayoutAttributeNotAnAttribute;
    k.multiplier = m; k.constant = c; k.priority = UILayoutPriorityRequired;
    return k;
}
+ (NSArray *)_isim_active { return active_constraints ?: @[]; }
+ (void)activateConstraints:(NSArray *)cs { for (NSLayoutConstraint *c in cs) c.active = YES; }
+ (void)deactivateConstraints:(NSArray *)cs { for (NSLayoutConstraint *c in cs) c.active = NO; }
- (void)setActive:(BOOL)active {
    if (active == _active) return;
    _active = active;
    if (!active_constraints) active_constraints = [NSMutableArray array];
    if (active) [active_constraints addObject:self]; else [active_constraints removeObjectIdenticalTo:self];
    relayout_item(self.firstItem); relayout_item(self.secondItem);
}
- (void)setPriority:(UILayoutPriority)p { if (p == _priority) return; _priority = p; if (_active) isim_ui_constraints_changed(); }
- (void)setConstant:(CGFloat)c { if (c == _constant) return; _constant = c; if (_active) { relayout_item(self.firstItem); relayout_item(self.secondItem); } }
- (NSLayoutAnchor *)firstAnchor { return [NSLayoutAnchor _item:self.firstItem attr:self.firstAttribute]; }
- (NSLayoutAnchor *)secondAnchor { return self.secondItem ? [NSLayoutAnchor _item:self.secondItem attr:self.secondAttribute] : nil; }
- (NSString *)description {
    return [NSString stringWithFormat:@"<NSLayoutConstraint:%p %@.%ld %s %@.%ld x%g %+g>", self, [self.firstItem class], (long)self.firstAttribute,
            self.relation == 0 ? "==" : self.relation > 0 ? ">=" : "<=", self.secondItem ? [self.secondItem class] : nil, (long)self.secondAttribute, self.multiplier, self.constant];
}
@end

@implementation NSLayoutAnchor
+ (instancetype)_item:(id)item attr:(NSLayoutAttribute)a { NSLayoutAnchor *x = [self new]; x.item = item; x.attr = a; return x; }
- (id)copyWithZone:(NSZone *)z { return self; }
- (NSString *)name { return [NSString stringWithFormat:@"%@.%ld", [self.item class], (long)self.attr]; }
- (NSLayoutConstraint *)_rel:(NSLayoutRelation)r to:(NSLayoutAnchor *)o m:(CGFloat)m c:(CGFloat)c {
    return [NSLayoutConstraint constraintWithItem:self.item attribute:self.attr relatedBy:r toItem:o.item attribute:o ? o.attr : NSLayoutAttributeNotAnAttribute multiplier:m constant:c];
}
- (NSLayoutConstraint *)constraintEqualToAnchor:(NSLayoutAnchor *)a { return [self _rel:0 to:a m:1 c:0]; }
- (NSLayoutConstraint *)constraintGreaterThanOrEqualToAnchor:(NSLayoutAnchor *)a { return [self _rel:1 to:a m:1 c:0]; }
- (NSLayoutConstraint *)constraintLessThanOrEqualToAnchor:(NSLayoutAnchor *)a { return [self _rel:-1 to:a m:1 c:0]; }
- (NSLayoutConstraint *)constraintEqualToAnchor:(NSLayoutAnchor *)a constant:(CGFloat)c { return [self _rel:0 to:a m:1 c:c]; }
- (NSLayoutConstraint *)constraintGreaterThanOrEqualToAnchor:(NSLayoutAnchor *)a constant:(CGFloat)c { return [self _rel:1 to:a m:1 c:c]; }
- (NSLayoutConstraint *)constraintLessThanOrEqualToAnchor:(NSLayoutAnchor *)a constant:(CGFloat)c { return [self _rel:-1 to:a m:1 c:c]; }
@end
@implementation NSLayoutXAxisAnchor
- (NSLayoutConstraint *)constraintEqualToSystemSpacingAfterAnchor:(NSLayoutXAxisAnchor *)a multiplier:(CGFloat)m { return [self _rel:0 to:a m:1 c:8 * m]; }
@end
@implementation NSLayoutYAxisAnchor
- (NSLayoutConstraint *)constraintEqualToSystemSpacingBelowAnchor:(NSLayoutYAxisAnchor *)a multiplier:(CGFloat)m { return [self _rel:0 to:a m:1 c:8 * m]; }
@end
@implementation NSLayoutDimension
- (NSLayoutConstraint *)constraintEqualToConstant:(CGFloat)c { return [self _rel:0 to:nil m:1 c:c]; }
- (NSLayoutConstraint *)constraintGreaterThanOrEqualToConstant:(CGFloat)c { return [self _rel:1 to:nil m:1 c:c]; }
- (NSLayoutConstraint *)constraintLessThanOrEqualToConstant:(CGFloat)c { return [self _rel:-1 to:nil m:1 c:c]; }
- (NSLayoutConstraint *)constraintEqualToAnchor:(NSLayoutDimension *)a multiplier:(CGFloat)m { return [self _rel:0 to:a m:m c:0]; }
- (NSLayoutConstraint *)constraintEqualToAnchor:(NSLayoutDimension *)a multiplier:(CGFloat)m constant:(CGFloat)c { return [self _rel:0 to:a m:m c:c]; }
@end

#define ANCHORS(cls) \
- (NSLayoutXAxisAnchor *)leadingAnchor { return [NSLayoutXAxisAnchor _item:self attr:NSLayoutAttributeLeading]; } \
- (NSLayoutXAxisAnchor *)trailingAnchor { return [NSLayoutXAxisAnchor _item:self attr:NSLayoutAttributeTrailing]; } \
- (NSLayoutXAxisAnchor *)leftAnchor { return [NSLayoutXAxisAnchor _item:self attr:NSLayoutAttributeLeft]; } \
- (NSLayoutXAxisAnchor *)rightAnchor { return [NSLayoutXAxisAnchor _item:self attr:NSLayoutAttributeRight]; } \
- (NSLayoutXAxisAnchor *)centerXAnchor { return [NSLayoutXAxisAnchor _item:self attr:NSLayoutAttributeCenterX]; } \
- (NSLayoutYAxisAnchor *)topAnchor { return [NSLayoutYAxisAnchor _item:self attr:NSLayoutAttributeTop]; } \
- (NSLayoutYAxisAnchor *)bottomAnchor { return [NSLayoutYAxisAnchor _item:self attr:NSLayoutAttributeBottom]; } \
- (NSLayoutYAxisAnchor *)centerYAnchor { return [NSLayoutYAxisAnchor _item:self attr:NSLayoutAttributeCenterY]; } \
- (NSLayoutDimension *)widthAnchor { return [NSLayoutDimension _item:self attr:NSLayoutAttributeWidth]; } \
- (NSLayoutDimension *)heightAnchor { return [NSLayoutDimension _item:self attr:NSLayoutAttributeHeight]; }

@implementation UILayoutGuide { CGRect (^_provider)(void); unsigned _alGen; int _alVars[4]; UIEdgeInsets _alInsets; CGRect _solved; }
ANCHORS(UILayoutGuide)
- (void)_isim_saveSolverState:(NSMutableArray *)restore {
    unsigned gen = _alGen;
    UIEdgeInsets insets = _alInsets;
    struct { int vars[4]; } saved;
    memcpy(saved.vars, _alVars, sizeof saved.vars);
    [restore addObject:^{
        self->_alGen = gen;
        self->_alInsets = insets;
        memcpy(self->_alVars, saved.vars, sizeof saved.vars);
    }];
}
- (void)_isim_setFrameProvider:(CGRect (^)(void))p { _provider = [p copy]; }
- (CGRect)layoutFrame { return _provider ? _provider() : _solved; }
- (int *)_isim_alVars:(unsigned)gen { return _alGen == gen ? _alVars : NULL; }
- (void)_isim_allocVars:(cw_solver *)s gen:(unsigned)gen { _alGen = gen; for (int i = 0; i < 4; i++) _alVars[i] = cw_var(s); }
/* system guides: fixed insets from the owning view (re-solved if the insets move); custom guides: free */
- (UIEdgeInsets)_isim_insetsIn:(UIView *)owner {
    CGRect b = owner.bounds, f = _provider();
    return UIEdgeInsetsMake(f.origin.y - b.origin.y, f.origin.x - b.origin.x, CGRectGetMaxY(b) - CGRectGetMaxY(f), CGRectGetMaxX(b) - CGRectGetMaxX(f));
}
- (void)_isim_addEngineConstraints:(isim_al *)al owner:(UIView *)owner {
    if (!_provider) return;
    _alInsets = [self _isim_insetsIn:owner];
    UIEdgeInsets i = _alInsets;
    isim_al_add(al, self, NSLayoutAttributeLeft, NSLayoutRelationEqual, owner, NSLayoutAttributeLeft, 1, i.left, 1001);
    isim_al_add(al, self, NSLayoutAttributeTop, NSLayoutRelationEqual, owner, NSLayoutAttributeTop, 1, i.top, 1001);
    isim_al_add(al, self, NSLayoutAttributeRight, NSLayoutRelationEqual, owner, NSLayoutAttributeRight, 1, -i.right, 1001);
    isim_al_add(al, self, NSLayoutAttributeBottom, NSLayoutRelationEqual, owner, NSLayoutAttributeBottom, 1, -i.bottom, 1001);
}
- (BOOL)_isim_applySolution:(cw_solver *)s owner:(UIView *)owner {
    if (_provider) return !UIEdgeInsetsEqualToEdgeInsets([self _isim_insetsIn:owner], _alInsets);
    int *ov = [owner _isim_alVars:_alGen];
    if (!ov) return NO;
    _solved = CGRectMake(cw_value(s, _alVars[0]) - cw_value(s, ov[0]) + owner.bounds.origin.x, cw_value(s, _alVars[1]) - cw_value(s, ov[1]) + owner.bounds.origin.y,
                         cw_value(s, _alVars[2]), cw_value(s, _alVars[3]));
    return NO;
}
@end

/* ================= UIView ================= */
@interface UIView () {
    CGRect _frame;
    CGPoint _boundsOrigin;
    NSMutableArray<UIView *> *_subs;
    __weak UIView *_superview;
    __weak UIWindow *_window;
    BOOL _needsLayout, _tracksSafeArea, _safeAreaDirty;
    int _safeAreaDescendants;
    NSMutableArray *_installed, *_guides, *_gestures;
    UILayoutGuide *_safeGuide, *_marginsGuide, *_readableGuide;
    UIColor *_tint;
    UILayoutPriority _hug[2], _resist[2];
    __weak UIViewController *_vc;
    unsigned _alGen; int _alVars[4]; CGFloat _alUsedWidth;       /* Auto Layout engine */
    @public struct anim_state *_anim;                            /* running property animations (presentation values) */
    UITraitCollection *_traitCache, *_traitReported; unsigned _traitGen;   /* traits (UITraits.m) */
    UIViewTintAdjustmentMode _tintMode;
    NSInteger _dimmingSheets;      /* a replacement may arrive while its predecessor is leaving */
    id<UITraitOverrides> _traitOverrides;
    double *_vfx;                                                /* SwiftUI visual effects (_isim_setVisualEffect:), 32 values */
    void (*_shade)(void *, uint32_t *, int, int, int, double, double, double);   /* SwiftUI shader effects (_isim_setPixelShader:...) */
    id _shadeContext;
    CGFloat _shadeMargin;
    UICornerConfiguration *_cornerConfig;                        /* iOS 26 corner configuration (nil: the layer's corner radius) */
}
@end
/* view animation engine (bottom of this file) */
enum { AK_FRAME, AK_ALPHA, AK_TRANSFORM, AK_BG, AK_RADIUS, AK_BORDERW, AK_BORDERCOLOR, AK_SHADOWOP, AK_SHADOWRAD, AK_SHADOWOFF, AK_COUNT };
static void anim_set(UIView *v, int key, const double *model_old, const double *model_new, int n);
static BOOL anim_presentation(UIView *v, int key, double *out);
static BOOL anim_capturing(void);
static void anim_rebase(UIView *v, int key, const double *model_old, const double *model_new, int n);
static void anim_remove_all(UIView *v);

/* a view's own layer: corner radius, border and shadow changes animate inside animation blocks (views in a window) */
@interface __IsimViewLayer : CALayer { @public __weak UIView *_isim_view; }
@end
/* the view's anchor point, (0.5, 0.5) by default: its center (the layer's position) sits at that point of its frame,
   and transforms apply about it */
static inline CGPoint view_anchor(UIView *v) { CALayer *l = v.layer; return l ? l.anchorPoint : CGPointMake(0.5, 0.5); }
static void anim_layer_changed(UIView *v, int key, const double *old, const double *nw, int n) {
    if (!v) return;
    if (anim_capturing() && v.window) anim_set(v, key, old, nw, n); else if (v->_anim) anim_rebase(v, key, old, nw, n);
}
static void cg_rgba(CGColorRef c, double out[4]) {
    if (!c) { out[0] = out[1] = out[2] = out[3] = 0; return; }
    isim_cg_color_rgba(c, out);          /* sRGB, whatever the color's space */
}
@implementation __IsimViewLayer
- (void)setCornerRadius:(CGFloat)r { double a = self.cornerRadius, b = r; anim_layer_changed(_isim_view, AK_RADIUS, &a, &b, 1); [super setCornerRadius:r]; }
- (void)setBorderWidth:(CGFloat)w { double a = self.borderWidth, b = w; anim_layer_changed(_isim_view, AK_BORDERW, &a, &b, 1); [super setBorderWidth:w]; }
- (void)setShadowOpacity:(float)o { double a = self.shadowOpacity, b = o; anim_layer_changed(_isim_view, AK_SHADOWOP, &a, &b, 1); [super setShadowOpacity:o]; isim_ui_set_needs_display(); }
- (void)setShadowRadius:(CGFloat)r { double a = self.shadowRadius, b = r; anim_layer_changed(_isim_view, AK_SHADOWRAD, &a, &b, 1); [super setShadowRadius:r]; isim_ui_set_needs_display(); }
- (void)setShadowOffset:(CGSize)o { CGSize c = self.shadowOffset; double a[2] = { c.width, c.height }, b[2] = { o.width, o.height }; anim_layer_changed(_isim_view, AK_SHADOWOFF, a, b, 2); [super setShadowOffset:o]; isim_ui_set_needs_display(); }
- (void)setBorderColor:(CGColorRef)c {
    double a[4], b[4]; cg_rgba(self.borderColor, a); cg_rgba(c, b);
    if (!self.borderColor) { memcpy(a, b, sizeof a); a[3] = 0; }
    anim_layer_changed(_isim_view, AK_BORDERCOLOR, a, b, 4);
    [super setBorderColor:c];
}
- (void)removeAllAnimations { UIView *v = _isim_view; if (v) anim_remove_all(v); [super removeAllAnimations]; }
/* a snapshot with the in-flight values (frame is the transformed bounding box, like Core Animation) */
- (instancetype)presentationLayer {
    UIView *v = _isim_view;
    if (!v) return self;
    isim_ui_animations_tick();                       /* values for now, not for the last rendered frame */
    double x[6];
    CGRect f = [v _isim_layoutFrame]; CGAffineTransform t = v.transform; double alpha = v.alpha;
    CALayer *p = [self _isim_viewSample];
    p.cornerRadius = self.cornerRadius; p.borderWidth = self.borderWidth; p.shadowOpacity = self.shadowOpacity; p.shadowRadius = self.shadowRadius;
    p.shadowOffset = self.shadowOffset; p.borderColor = self.borderColor; p.shadowColor = self.shadowColor; p.backgroundColor = v.backgroundColor.CGColor ?: self.backgroundColor;
    if (anim_presentation(v, AK_FRAME, x)) f = CGRectMake(x[0], x[1], x[2], x[3]);
    if (anim_presentation(v, AK_TRANSFORM, x)) t = (CGAffineTransform){ x[0], x[1], x[2], x[3], x[4], x[5] };
    if (anim_presentation(v, AK_ALPHA, x)) alpha = x[0];
    if (anim_presentation(v, AK_RADIUS, x)) p.cornerRadius = x[0];
    if (anim_presentation(v, AK_BORDERW, x)) p.borderWidth = x[0];
    if (anim_presentation(v, AK_SHADOWOP, x)) p.shadowOpacity = (float)x[0];
    if (anim_presentation(v, AK_SHADOWRAD, x)) p.shadowRadius = x[0];
    if (anim_presentation(v, AK_SHADOWOFF, x)) p.shadowOffset = CGSizeMake(x[0], x[1]);
    if (anim_presentation(v, AK_BG, x)) p.backgroundColor = [UIColor colorWithRed:x[0] green:x[1] blue:x[2] alpha:x[3]].CGColor;
    /* Keep the layer's bounds and transform separate, just as when drawing the in-flight view.
       Starting from v.frame would apply its model transform a second time. */
    p.bounds = (CGRect){v.bounds.origin, f.size};
    CGPoint an = view_anchor(v);
    p.anchorPoint = an;
    p.position = CGPointMake(f.origin.x + an.x * f.size.width, f.origin.y + an.y * f.size.height);
    p.transform = [self _isim_has3D] ? self.transform : CATransform3DMakeAffineTransform(t);
    p.opacity = (float)(alpha * self.opacity);
    if ([self _isim_hasAnimations]) [self _isim_applyAnimationsTo:p at:CACurrentMediaTime()];   /* Core Animation (CoreAnimation.m) */
    return (id)p;
}
@end

CGRect isim_ui_space_convert_rect(id<UICoordinateSpace> space, CGRect r, id<UICoordinateSpace> other, BOOL to) {
    if (CGRectIsNull(r) || CGRectIsInfinite(r)) return r;
    CGFloat x0 = CGRectGetMinX(r), x1 = CGRectGetMaxX(r), y0 = CGRectGetMinY(r), y1 = CGRectGetMaxY(r);
    CGPoint points[] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}};
    for (int i = 0; i < 4; i++) {
        CGPoint p = to ? [space convertPoint:points[i] toCoordinateSpace:other] : [space convertPoint:points[i] fromCoordinateSpace:other];
        if (!i) { x0 = x1 = p.x; y0 = y1 = p.y; }
        else { x0 = fmin(x0, p.x); x1 = fmax(x1, p.x); y0 = fmin(y0, p.y); y1 = fmax(y1, p.y); }
    }
    return CGRectMake(x0, y0, x1 - x0, y1 - y0);
}
@implementation UIView
@synthesize layer = _layer;
+ (Class)layerClass { return [__IsimViewLayer class]; }
/* the scale content draws at: the screen's until set; adapted: isim draws views at the screen's scale, the value goes
   to the layer's contentsScale (what a CATiledLayer or an offscreen render reads) */
static char kContentScale;
- (CGFloat)contentScaleFactor {
    NSNumber *n = objc_getAssociatedObject(self, &kContentScale);
    if (n) return n.doubleValue;
    UIScreen *s = self.window.screen ?: UIScreen.mainScreen;
    return s.scale;
}
- (void)setContentScaleFactor:(CGFloat)f {
    if (f <= 0) return;
    objc_setAssociatedObject(self, &kContentScale, @(f), OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    _layer.contentsScale = f;
    [self setNeedsDisplay];
}
- (instancetype)init { return [self initWithFrame:CGRectZero]; }
- (instancetype)initWithCoder:(NSCoder *)c { extern id isim_ib_init_with_coder(id, NSCoder *); return isim_ib_init_with_coder(self, c); }   /* UIStoryboard.m */
- (void)encodeWithCoder:(NSCoder *)c {}   /* isim: archiving is not implemented */
- (instancetype)initWithFrame:(CGRect)frame {
    if ((self = [super init])) {
        _frame = frame; _subs = [NSMutableArray array]; _alpha = 1; _userInteractionEnabled = YES; _autoresizesSubviews = YES;
        _translatesAutoresizingMaskIntoConstraints = YES; _layer = [[[self class] layerClass] new]; [_layer _isim_setOwnerView:self]; _needsLayout = YES;
        if ([_layer isKindOfClass:[__IsimViewLayer class]]) ((__IsimViewLayer *)_layer)->_isim_view = self;
        _layoutMargins = UIEdgeInsetsMake(8, 8, 8, 8); _clearsContextBeforeDrawing = YES; _multipleTouchEnabled = NO;
        _transform = CGAffineTransformIdentity;
        SEL changed = @selector(safeAreaInsetsDidChange);
        _tracksSafeArea = class_getMethodImplementation(object_getClass(self), changed) != class_getMethodImplementation([UIView class], changed);
        _hug[0] = _hug[1] = UILayoutPriorityDefaultLow; _resist[0] = _resist[1] = UILayoutPriorityDefaultHigh;
    }
    return self;
}
- (void)dealloc {
    /* The children's weak superview links clear without removeFromSuperview. */
    if (ca_animated_layers()) for (UIView *v in _subs) ca_parent_clock_changed(v->_layer, _layer);
    free(_anim); free(_vfx);
}
- (void)_isim_removeAllAnimations { anim_remove_all(self); }
/* colour matrix, blur, content drop shadow and blend mode applied to this view and its subviews as one group
   (layout: isim_gfx_pop_group_filtered); NULL removes them */
- (void)_isim_setVisualEffect:(const double *)values {
    if (!values) { if (_vfx) { free(_vfx); _vfx = NULL; isim_ui_set_needs_display(); } return; }
    if (_vfx && !memcmp(_vfx, values, 32 * sizeof(double))) return;
    if (!_vfx) _vfx = malloc(32 * sizeof(double));
    memcpy(_vfx, values, 32 * sizeof(double));
    isim_ui_set_needs_display();
}
/* a pixel shader over this view and its subviews (isim_gfx_pop_group_shaded): SwiftUI's colorEffect, layerEffect and
   distortionEffect; the context is retained and passed to fn; NULL removes it */
- (void)_isim_setPixelShader:(void (*)(void *, uint32_t *, int, int, int, double, double, double))fn context:(id)context margin:(CGFloat)margin {
    _shade = fn; _shadeContext = fn ? context : nil; _shadeMargin = margin;
    isim_ui_set_needs_display();
}
- (NSString *)description {
    return [NSString stringWithFormat:@"<%@: %p; frame = (%g %g; %g %g)%s>", [self class], self, _frame.origin.x, _frame.origin.y, _frame.size.width, _frame.size.height, _hidden ? "; hidden" : ""];
}

/* A scrolling safe edge can change a row's clamped inset only if it sweeps
   through that row. Check both edges, even outside the scroll view's clip. */
static BOOL crosses_edge(CGFloat edge, CGFloat delta, CGFloat lo, CGFloat hi) {
    return delta && MIN(edge, edge + delta) < hi && MAX(edge, edge + delta) > lo;
}
static BOOL invalidate_safe_area(UIView *v, CGRect safe, CGPoint delta) {
    if (!v->_tracksSafeArea && !v->_safeAreaDescendants) return NO;
    /* A transform or controller may change the local safe rectangle. */
    if (!CGRectIsNull(safe) && (!CGAffineTransformIsIdentity(v->_transform) || v->_vc)) safe = CGRectNull;
    CGRect f = v->_frame;
    BOOL dirty = v->_tracksSafeArea && (CGRectIsNull(safe) ||
        crosses_edge(CGRectGetMinX(safe), delta.x, CGRectGetMinX(f), CGRectGetMaxX(f)) ||
        crosses_edge(CGRectGetMaxX(safe), delta.x, CGRectGetMinX(f), CGRectGetMaxX(f)) ||
        crosses_edge(CGRectGetMinY(safe), delta.y, CGRectGetMinY(f), CGRectGetMaxY(f)) ||
        crosses_edge(CGRectGetMaxY(safe), delta.y, CGRectGetMinY(f), CGRectGetMaxY(f)));
    if (dirty) {
        v->_safeAreaDirty = YES;
        /* A bounds translation or transform alone does not schedule a solve. */
        if (v->_safeGuide && !al_applying) isim_ui_constraints_changed();
    }
    if (!v->_safeAreaDescendants) return dirty;
    if (!CGRectIsNull(safe)) safe = CGRectOffset(safe, v->_boundsOrigin.x - f.origin.x, v->_boundsOrigin.y - f.origin.y);
    for (UIView *s in v->_subs) dirty |= invalidate_safe_area(s, safe, delta);
    return dirty;
}
- (void)_isim_invalidateSafeArea {
    if (invalidate_safe_area(self, CGRectNull, CGPointZero)) isim_ui_set_needs_layout();
}

/* ---- geometry ---- */
- (CGRect)_isim_layoutFrame { return _frame; }
/* like UIKit: with a non-identity transform the frame is the transformed bounds' bounding box around the anchor point
   (isim keeps the untransformed rectangle in _frame; layout and drawing use it) */
- (CGRect)frame {
    if (CGAffineTransformIsIdentity(_transform)) return _frame;
    CGPoint a = view_anchor(self), c = self.center;
    CGRect b = CGRectMake(-a.x * _frame.size.width, -a.y * _frame.size.height, _frame.size.width, _frame.size.height);
    CGAffineTransform t = _transform; t.tx = t.ty = 0;
    CGRect r = CGRectApplyAffineTransform(b, t);
    return CGRectOffset(r, c.x + _transform.tx, c.y + _transform.ty);
}
- (void)setFrame:(CGRect)f {
    if (isnan(f.origin.x) || isnan(f.origin.y) || isnan(f.size.width) || isnan(f.size.height)) return;
    CGSize old = _frame.size;
    if (_translatesAutoresizingMaskIntoConstraints && !CGRectEqualToRect(f, _frame)) { if (al_applying) al_tamic_moved = YES; else isim_ui_constraints_changed(); }
    if (anim_capturing() && !CGRectEqualToRect(f, _frame)) {
        double a[4] = { _frame.origin.x, _frame.origin.y, _frame.size.width, _frame.size.height }, b[4] = { f.origin.x, f.origin.y, f.size.width, f.size.height };
        anim_set(self, AK_FRAME, a, b, 4);
    } else if (_anim && !CGRectEqualToRect(f, _frame)) {
        double a[4] = { _frame.origin.x, _frame.origin.y, _frame.size.width, _frame.size.height }, b[4] = { f.origin.x, f.origin.y, f.size.width, f.size.height };
        anim_rebase(self, AK_FRAME, a, b, 4);
    }
    if ((_tracksSafeArea || _safeAreaDescendants) && !CGRectEqualToRect(_frame, f)) [self _isim_invalidateSafeArea];
    _frame = f;
    if (!CGSizeEqualToSize(old, f.size) && !_superview && [self isKindOfClass:[UIWindow class]]) isim_ui_traits_invalidate(self);   /* size classes */
    /* a resize lays the view out again; the solver's rounding noise (143.00000000000003 then 142.99999999999997 for
       the same frame) is not one, or a view sized by its intrinsic content size would lay out on every pass */
    if (fabs(old.width - f.size.width) > 1e-6 || fabs(old.height - f.size.height) > 1e-6) {
        if (_autoresizesSubviews) for (UIView *s in _subs) [s _isim_autoresizeFrom:old to:f.size];
        [self setNeedsLayout];
    }
    isim_ui_set_needs_display();
}
- (CGRect)bounds { return (CGRect){ _boundsOrigin, _frame.size }; }
- (void)setBounds:(CGRect)b {
    CGPoint c = self.center, a = view_anchor(self);
    /* Scrolling changes local insets below us, not our own. Schedule a pass only
       if a descendant needs it, without forcing layout of the scroll view. */
    if (_safeAreaDescendants && !CGPointEqualToPoint(_boundsOrigin, b.origin)) {
        CGPoint delta = CGPointMake(b.origin.x - _boundsOrigin.x, b.origin.y - _boundsOrigin.y);
        CGRect safe = CGRectNull;
        /* Share the unclamped safe rect across the translation-only subtree.
           CGRectNull requests a full check where that shortcut is unsafe. */
        UIView *ancestor = self;
        while (ancestor && CGAffineTransformIsIdentity(ancestor->_transform)) ancestor = ancestor->_superview;
        if (!ancestor && _window && _window != self) safe = [self convertRect:isim_ui_safe_rect(self) fromView:nil];
        BOOL dirty = NO;
        for (UIView *s in _subs) dirty |= invalidate_safe_area(s, safe, delta);
        if (dirty) isim_ui_set_needs_layout();
    }
    _boundsOrigin = b.origin;
    self.frame = CGRectMake(c.x - a.x * b.size.width, c.y - a.y * b.size.height, b.size.width, b.size.height);
}
- (CGPoint)center { CGPoint a = view_anchor(self); return CGPointMake(_frame.origin.x + a.x * _frame.size.width, _frame.origin.y + a.y * _frame.size.height); }
- (void)setCenter:(CGPoint)c {
    CGPoint a = view_anchor(self);
    self.frame = CGRectMake(c.x - a.x * _frame.size.width, c.y - a.y * _frame.size.height, _frame.size.width, _frame.size.height);
}
/* iOS 16: the layer's anchor point; changing it keeps the center, so the frame moves (CALayer -setAnchorPoint:) */
- (CGPoint)anchorPoint { return view_anchor(self); }
- (void)setAnchorPoint:(CGPoint)a { _layer.anchorPoint = a; }
- (void)setTransform:(CGAffineTransform)t {
    if (anim_capturing() && !CGAffineTransformEqualToTransform(t, _transform)) {
        double a[6] = { _transform.a, _transform.b, _transform.c, _transform.d, _transform.tx, _transform.ty }, b[6] = { t.a, t.b, t.c, t.d, t.tx, t.ty };
        anim_set(self, AK_TRANSFORM, a, b, 6);
    }
    if (!CGAffineTransformEqualToTransform(t, _transform)) [self _isim_invalidateSafeArea];
    _transform = t; isim_ui_set_needs_display();
}
- (void)_isim_autoresizeFrom:(CGSize)o to:(CGSize)n {
    UIViewAutoresizing m = _autoresizingMask;
    if (m == UIViewAutoresizingNone || !_translatesAutoresizingMaskIntoConstraints) return;
    CGRect f = _frame;
    for (int axis = 0; axis < 2; axis++) {
        double delta = axis ? n.height - o.height : n.width - o.width;
        BOOL fl = m & (axis ? UIViewAutoresizingFlexibleTopMargin : UIViewAutoresizingFlexibleLeftMargin);
        BOOL fs = m & (axis ? UIViewAutoresizingFlexibleHeight : UIViewAutoresizingFlexibleWidth);
        BOOL fr = m & (axis ? UIViewAutoresizingFlexibleBottomMargin : UIViewAutoresizingFlexibleRightMargin);
        int k = fl + fs + fr; if (!k) continue;
        double share = delta / k;
        double *pos = axis ? &f.origin.y : &f.origin.x, *size = axis ? &f.size.height : &f.size.width;
        if (fl) *pos += share;
        if (fs) *size += share;
    }
    self.frame = f;
}

/* ---- hierarchy ---- */
static void track_safe_descendants(UIView *v, int delta) {
    if (delta) for (; v; v = v->_superview) v->_safeAreaDescendants += delta;
}
- (UIView *)superview { return _superview; }
- (NSArray *)subviews { return [_subs copy]; }
- (UIWindow *)window { return _window; }
void (*isim_ui_appearance_hook)(UIView *v);          /* UIAppearance.m: proxies apply when a view first enters a window */
- (void)_isim_movedToWindow:(UIWindow *)w {
    if (_window == w) return;
    if (w && isim_ui_appearance_hook) isim_ui_appearance_hook(self);
    /* a first responder leaving the window resigns (e.g. its page was popped), so the keyboard goes away */
    if (!w && (UIResponder *)self == first_responder) [self resignFirstResponder];
    [self willMoveToWindow:w];
    _window = w;
    _safeAreaDirty = _tracksSafeArea;
    if (w) { isim_ui_traits_invalidate(self); isim_ui_view_entered_window(self); } else _traitReported = nil;
    for (UIView *s in _subs) [s _isim_movedToWindow:w];
    [self didMoveToWindow];
}
- (void)_isim_layoutForSubviewChange:(UIView *)child { [self setNeedsLayout]; }
- (void)insertSubview:(UIView *)v atIndex:(NSInteger)i {
    if (!v || v == self) return;
    if (v->_superview == self) [_subs removeObjectIdenticalTo:v];
    else {
        [v removeFromSuperview];
        if (v->_superview) return;  /* a callback already reparented the subtree */
        [v willMoveToSuperview:self];
        if (v->_superview) return;
        v->_superview = self;
        ca_parent_clock_changed(v->_layer, _layer);
        track_safe_descendants(self, v->_safeAreaDescendants + v->_tracksSafeArea);
    }
    if (i < 0) i = 0;
    if ((NSUInteger)i > _subs.count) i = (NSInteger)_subs.count;
    [_subs insertObject:v atIndex:(NSUInteger)i];
    [v _isim_movedToWindow:[self isKindOfClass:[UIWindow class]] ? (UIWindow *)self : _window];
    [v didMoveToSuperview];
    [self didAddSubview:v];
    isim_ui_constraints_changed();
    [self _isim_layoutForSubviewChange:v];
}
- (void)addSubview:(UIView *)v { [self insertSubview:v atIndex:(NSInteger)_subs.count + (v.superview == self ? -1 : 0)]; }
- (void)insertSubview:(UIView *)v belowSubview:(UIView *)s { NSUInteger i = [_subs indexOfObjectIdenticalTo:s]; [self insertSubview:v atIndex:i == NSNotFound ? 0 : (NSInteger)i]; }
- (void)insertSubview:(UIView *)v aboveSubview:(UIView *)s { NSUInteger i = [_subs indexOfObjectIdenticalTo:s]; [self insertSubview:v atIndex:i == NSNotFound ? (NSInteger)_subs.count : (NSInteger)i + 1]; }
- (void)bringSubviewToFront:(UIView *)v { if ([_subs indexOfObjectIdenticalTo:v] != NSNotFound) { [_subs removeObjectIdenticalTo:v]; [_subs addObject:v]; isim_ui_set_needs_display(); } }
- (void)sendSubviewToBack:(UIView *)v { if ([_subs indexOfObjectIdenticalTo:v] != NSNotFound) { [_subs removeObjectIdenticalTo:v]; [_subs insertObject:v atIndex:0]; isim_ui_set_needs_display(); } }
- (void)exchangeSubviewAtIndex:(NSInteger)a withSubviewAtIndex:(NSInteger)b { [_subs exchangeObjectAtIndex:(NSUInteger)a withObjectAtIndex:(NSUInteger)b]; isim_ui_set_needs_display(); }
- (void)removeFromSuperview {
    UIView *sup = _superview;
    if (!sup) return;
    [sup willRemoveSubview:self];
    if (_superview != sup) return;
    [self willMoveToSuperview:nil];
    if (_superview != sup) return;  /* a callback already removed or moved us */
    UIView *keep = self;                          /* keep alive through the callbacks */
    [sup->_subs removeObjectIdenticalTo:self];
    track_safe_descendants(sup, -_safeAreaDescendants - _tracksSafeArea);
    _superview = nil;
    ca_parent_clock_changed(_layer, sup->_layer);
    [self _isim_movedToWindow:nil];
    [self didMoveToSuperview];
    for (NSLayoutConstraint *c in [active_constraints copy])
        if (c.firstItem == self || c.secondItem == self) {
            id other = c.firstItem == self ? c.secondItem : c.firstItem;
            if (other && other != self && ![other isKindOfClass:[UILayoutGuide class]] && ![(UIView *)other isDescendantOfView:self]) c.active = NO;
        }
    isim_ui_constraints_changed();
    [sup _isim_layoutForSubviewChange:self];
    (void)keep;
}
- (void)didAddSubview:(UIView *)s {}
- (void)willRemoveSubview:(UIView *)s {}
- (void)willMoveToSuperview:(UIView *)s {}
- (void)didMoveToSuperview {}
- (void)willMoveToWindow:(UIWindow *)w {}
- (void)didMoveToWindow {}
- (BOOL)isDescendantOfView:(UIView *)v { for (UIView *x = self; x; x = x->_superview) if (x == v) return YES; return NO; }
- (UIView *)viewWithTag:(NSInteger)tag {
    if (_tag == tag) return self;
    for (UIView *s in _subs) { UIView *r = [s viewWithTag:tag]; if (r) return r; }
    return nil;
}
- (UIViewController *)_isim_viewController { return _vc; }
- (void)_isim_setViewController:(UIViewController *)vc {
    _vc = vc;
    [self _isim_invalidateSafeArea];
}
- (UIResponder *)nextResponder {
    UIViewController *vc = self._isim_viewController;
    if (vc) return vc;
    return _superview;
}

/* ---- appearance ---- */
- (void)setBackgroundColor:(UIColor *)c {
    if (anim_capturing() && c != _backgroundColor) {
        double a[4] = { 0 }, b[4] = { 0 };
        if (_backgroundColor) isim_ui_rgba(_backgroundColor, a); else if (c) { isim_ui_rgba(c, a); a[3] = 0; }
        if (c) isim_ui_rgba(c, b); else { memcpy(b, a, sizeof b); b[3] = 0; }
        anim_set(self, AK_BG, a, b, 4);
    }
    _backgroundColor = c; isim_ui_set_needs_display();
}
- (void)setAlpha:(CGFloat)a {
    if (anim_capturing() && a != _alpha) { double x = _alpha, y = a; anim_set(self, AK_ALPHA, &x, &y, 1); }
    _alpha = a; isim_ui_set_needs_display();
}
- (void)setHidden:(BOOL)h {
    if (_hidden == h) return;
    _hidden = h; isim_ui_set_needs_display();
    if ([_superview isKindOfClass:[UIStackView class]]) { isim_ui_constraints_changed(); [_superview setNeedsLayout]; }
}
- (void)setClipsToBounds:(BOOL)c { _clipsToBounds = c; isim_ui_set_needs_display(); }
- (UIColor *)_isim_undimmedTint { return _tint ?: (_superview ? [_superview _isim_undimmedTint] : (isim_ui_accent_color() ?: UIColor.systemBlueColor)); }
- (UIColor *)tintColor {
    if (self.tintAdjustmentMode == UIViewTintAdjustmentModeDimmed) return [UIColor colorWithWhite:0.56 alpha:1];   /* dimmed: a desaturated gray */
    return [self _isim_undimmedTint];
}
- (void)setTintColor:(UIColor *)c { _tint = c; [self _isim_tintChanged]; }
- (void)_isim_tintChanged { [self tintColorDidChange]; for (UIView *s in _subs) if (!s->_tint || s->_tintMode == UIViewTintAdjustmentModeAutomatic) [s _isim_tintChanged]; isim_ui_set_needs_display(); }
- (UIViewTintAdjustmentMode)tintAdjustmentMode {
    for (UIView *v = self; v; v = v->_superview) {
        if (v->_dimmingSheets) return UIViewTintAdjustmentModeDimmed;
        if (v->_tintMode != UIViewTintAdjustmentModeAutomatic) return v->_tintMode;
    }
    return UIViewTintAdjustmentModeNormal;
}
- (void)setTintAdjustmentMode:(UIViewTintAdjustmentMode)m {
    if (m == _tintMode) return;
    UIViewTintAdjustmentMode before = self.tintAdjustmentMode;
    _tintMode = m;
    if (self.tintAdjustmentMode != before) [self _isim_tintChanged];
}
/* Sheet dimming temporarily overrides the presenter's own tint mode. */
- (void)_isim_dimForSheet:(BOOL)on {
    UIViewTintAdjustmentMode before = self.tintAdjustmentMode;
    _dimmingSheets += on ? 1 : -1;
    if (self.tintAdjustmentMode != before) [self _isim_tintChanged];
    isim_ui_set_needs_display();
}
BOOL isim_ui_behind_sheet(UIView *v) {
    for (; v; v = v->_superview) if (v->_dimmingSheets) return YES;
    return NO;
}
- (void)tintColorDidChange {}
/* traits: the parent's (a presented controller's view: the presenter's; a window: its scene's, sized by the window),
   then the view controller's overrides, then the view's own (UITraits.m) */
- (UITraitCollection *)_isim_inheritedTraits {
    UIViewController *vc = _vc, *presenter = vc.presentingViewController;
    if (presenter && presenter.presentedViewController == vc && presenter != vc) return isim_ui_presented_traits(vc, presenter);
    if (_superview) return _superview.traitCollection;
    if ([self isKindOfClass:[UIWindow class]]) return [((UIWindow *)self).windowScene _isim_traitsForWindowSize:_frame.size];
    return isim_ui_screen_traits();
}
- (UITraitCollection *)traitCollection {
    unsigned g = isim_ui_trait_generation();
    if (_traitCache && _traitGen == g) return _traitCache;
    UITraitCollection *t = [self _isim_inheritedTraits];
    UIViewController *vc = _vc;
    if (vc) t = [vc _isim_traitsFromBase:t];
    t = isim_ui_apply_overrides(t, _traitOverrides, _overrideUserInterfaceStyle);
    t = isim_ui_clamp_content_size(self, t);             /* UIViewExtras.m: minimum / maximumContentSizeCategory */
    _traitCache = t; _traitGen = g;
    return t;
}
- (BOOL)_isim_hasTraitOverrides { return _overrideUserInterfaceStyle != UIUserInterfaceStyleUnspecified || !isim_ui_trait_overrides_empty(_traitOverrides); }
- (void)traitCollectionDidChange:(UITraitCollection *)p {}
- (void)setOverrideUserInterfaceStyle:(UIUserInterfaceStyle)s {
    if (s == _overrideUserInterfaceStyle) return;
    _overrideUserInterfaceStyle = s; isim_ui_traits_invalidate(self); isim_ui_set_needs_display();
}
- (id<UITraitOverrides>)traitOverrides {
    if (!_traitOverrides) { __weak UIView *w = self; _traitOverrides = isim_ui_new_trait_overrides(^{ UIView *v = w; if (v) { isim_ui_traits_invalidate(v); isim_ui_set_needs_display(); } }); }
    return _traitOverrides;
}
- (void)updateTraitsIfNeeded { isim_ui_traits_flush(); }
/* the trait change pass (isim_ui_traits_flush): what changed since the last pass gets traitCollectionDidChange: */
- (void)_isim_traitsWalk {
    if (!_window && ![self isKindOfClass:[UIWindow class]]) return;
    UITraitCollection *t = self.traitCollection, *prev = _traitReported;
    _traitReported = t;
    UIViewController *vc = _vc;
    if (vc) [vc _isim_traitsCheck];
    if (prev && ![prev isEqual:t]) [self traitCollectionDidChange:prev];
    for (UIView *s in [_subs copy]) [s _isim_traitsWalk];
}
- (void)setNeedsDisplay { isim_ui_set_needs_display(); }
- (void)setNeedsDisplayInRect:(CGRect)r { isim_ui_set_needs_display(); }
- (void)drawRect:(CGRect)r {}
/* YES: drawRect: is not part of the view's rendering (MTKView, MetalKit, calls it from its own frame loop) */
- (BOOL)_isim_skipsDrawRect { return NO; }
- (void)_isim_drawContent {}
- (void)_isim_drawOverlay {}
- (void)_isim_didSolve {}

/* ---- coordinates ---- */
/* a point in a view's bounds -> its superview, and back: transforms apply about the view's anchor point, as drawn */
static inline CGPoint to_superview(UIView *v, CGPoint p, CGRect frame, CGPoint origin, CGAffineTransform t) {
    p.x -= origin.x; p.y -= origin.y;
    if (!CGAffineTransformIsIdentity(t)) {
        CGPoint a = view_anchor(v);
        double cx = frame.size.width * a.x, cy = frame.size.height * a.y, x = p.x - cx, y = p.y - cy;
        p.x = t.a * x + t.c * y + t.tx + cx; p.y = t.b * x + t.d * y + t.ty + cy;
    }
    p.x += frame.origin.x; p.y += frame.origin.y;
    return p;
}
static inline CGPoint from_superview(UIView *v, CGPoint p, CGRect frame, CGPoint origin, CGAffineTransform t) {
    p.x -= frame.origin.x; p.y -= frame.origin.y;
    if (!CGAffineTransformIsIdentity(t)) {
        CGAffineTransform inv = CGAffineTransformInvert(t);
        CGPoint a = view_anchor(v);
        double cx = frame.size.width * a.x, cy = frame.size.height * a.y, x = p.x - cx, y = p.y - cy;
        p.x = inv.a * x + inv.c * y + inv.tx + cx; p.y = inv.b * x + inv.d * y + inv.ty + cy;
    }
    p.x += origin.x; p.y += origin.y;
    return p;
}
- (CGPoint)_isim_toWindow:(CGPoint)p {
    for (UIView *v = self; v && ![v isKindOfClass:[UIWindow class]]; v = v->_superview) p = to_superview(v, p, v->_frame, v->_boundsOrigin, v->_transform);
    return p;
}
- (CGPoint)_isim_fromWindow:(CGPoint)p {
    UIView *chain[64]; int n = 0;
    for (UIView *v = self; v && ![v isKindOfClass:[UIWindow class]] && n < 64; v = v->_superview) chain[n++] = v;
    while (n > 0) { UIView *v = chain[--n]; p = from_superview(v, p, v->_frame, v->_boundsOrigin, v->_transform); }
    return p;
}
- (CGPoint)convertPoint:(CGPoint)p toView:(UIView *)v { CGPoint w = [self _isim_toWindow:p]; return v ? [v _isim_fromWindow:w] : w; }
- (CGPoint)convertPoint:(CGPoint)p fromView:(UIView *)v { CGPoint w = v ? [v _isim_toWindow:p] : p; return [self _isim_fromWindow:w]; }
- (CGRect)convertRect:(CGRect)r toView:(UIView *)v { return isim_ui_space_convert_rect(self, r, v, YES); }
- (CGRect)convertRect:(CGRect)r fromView:(UIView *)v { return isim_ui_space_convert_rect(self, r, v, NO); }
- (CGPoint)convertPoint:(CGPoint)p toCoordinateSpace:(id<UICoordinateSpace>)s { return [s isKindOfClass:[UIView class]] ? [self convertPoint:p toView:(UIView *)s] : [self _isim_toWindow:p]; }
- (CGPoint)convertPoint:(CGPoint)p fromCoordinateSpace:(id<UICoordinateSpace>)s { return [s isKindOfClass:[UIView class]] ? [self convertPoint:p fromView:(UIView *)s] : [self _isim_fromWindow:p]; }
- (CGRect)convertRect:(CGRect)r toCoordinateSpace:(id<UICoordinateSpace>)s { return [s isKindOfClass:[UIView class]] ? [self convertRect:r toView:(UIView *)s] : isim_ui_space_convert_rect(self, r, s, YES); }
- (CGRect)convertRect:(CGRect)r fromCoordinateSpace:(id<UICoordinateSpace>)s { return [s isKindOfClass:[UIView class]] ? [self convertRect:r fromView:(UIView *)s] : isim_ui_space_convert_rect(self, r, s, NO); }

/* ---- safe area & margins ---- */
/* The safe area in window coordinates for content inside `v`: the device's safe area, narrowed by the
 * additionalSafeAreaInsets of every view controller whose view encloses `v` (navigation/tab bars). */
CGRect isim_ui_safe_rect(UIView *v) {
    UIWindow *w = v.window;
    if (!w) return CGRectNull;
    const struct isim_device *d = isim_ui_device();
    CGRect r = CGRectMake(d->safe_left, d->safe_top, MAX(0, w.bounds.size.width - d->safe_left - d->safe_right), MAX(0, w.bounds.size.height - d->safe_top - d->safe_bottom));
    NSMutableArray *chain = [NSMutableArray array];
    for (UIView *x = v; x && x != (UIView *)w; x = x.superview) [chain insertObject:x atIndex:0];
    for (UIView *a in chain) {
        UIViewController *vc = [a _isim_viewController];
        if (!vc) continue;
        UIEdgeInsets add = vc.additionalSafeAreaInsets;
        if (UIEdgeInsetsEqualToEdgeInsets(add, UIEdgeInsetsZero)) continue;
        CGRect af = [a convertRect:a.bounds toView:nil];
        CGRect inner = CGRectIntersection(r, af);
        if (CGRectIsNull(inner)) inner = af;
        r = [a convertRect:UIEdgeInsetsInsetRect([a convertRect:inner fromView:nil], add) toView:nil];
    }
    return r;
}
UIEdgeInsets isim_ui_safe_insets_for_rect(UIView *v, CGRect inWin) {
    CGRect r = isim_ui_safe_rect(v);
    if (CGRectIsNull(r)) return UIEdgeInsetsZero;
    // A floating sheet can be scaled. Layout consumes insets in local points.
    r = [v convertRect:r fromView:nil];
    inWin = [v convertRect:inWin fromView:nil];
    CGFloat top = MAX(0, CGRectGetMinY(r) - inWin.origin.y), bottom = MAX(0, CGRectGetMaxY(inWin) - CGRectGetMaxY(r));
    CGFloat left = MAX(0, CGRectGetMinX(r) - inWin.origin.x), right = MAX(0, CGRectGetMaxX(inWin) - CGRectGetMaxX(r));
    return UIEdgeInsetsMake(MIN(top, inWin.size.height), MIN(left, inWin.size.width), MIN(bottom, inWin.size.height), MIN(right, inWin.size.width));
}
/* Keep the common case (no insets) out of every view's instance size. */
static char layout_safe_area;
static void remember_safe_area(UIView *v, UIEdgeInsets insets) {
    NSValue *value = UIEdgeInsetsEqualToEdgeInsets(insets, UIEdgeInsetsZero) ? nil : [NSValue valueWithUIEdgeInsets:insets];
    objc_setAssociatedObject(v, &layout_safe_area, value, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}
- (UIEdgeInsets)_isim_currentSafeAreaInsets {
    if (!_window) return UIEdgeInsetsZero;
    return isim_ui_safe_insets_for_rect(self, [self convertRect:self.bounds toView:nil]);
}
- (UIEdgeInsets)safeAreaInsets {
    UIEdgeInsets insets = [self _isim_currentSafeAreaInsets];
    /* Seed once. An early query must not consume a pending change. */
    if (!_tracksSafeArea) {
        _tracksSafeArea = YES;
        track_safe_descendants(_superview, 1);
        if (!UIEdgeInsetsEqualToEdgeInsets(insets, UIEdgeInsetsZero)) remember_safe_area(self, insets);
    }
    return insets;
}
- (void)safeAreaInsetsDidChange {}
- (void)setLayoutMargins:(UIEdgeInsets)m {
    if (UIEdgeInsetsEqualToEdgeInsets(m, _layoutMargins)) return;
    _layoutMargins = m; isim_ui_constraints_changed(); [self setNeedsLayout];
    [self layoutMarginsDidChange];
}
/* leading / trailing are the right / left margins right to left */
- (NSDirectionalEdgeInsets)directionalLayoutMargins {
    BOOL rtl = [self _isim_isRTL];
    return NSDirectionalEdgeInsetsMake(_layoutMargins.top, rtl ? _layoutMargins.right : _layoutMargins.left, _layoutMargins.bottom, rtl ? _layoutMargins.left : _layoutMargins.right);
}
- (void)setDirectionalLayoutMargins:(NSDirectionalEdgeInsets)m {
    BOOL rtl = [self _isim_isRTL];
    self.layoutMargins = UIEdgeInsetsMake(m.top, rtl ? m.trailing : m.leading, m.bottom, rtl ? m.leading : m.trailing);
}
- (UILayoutGuide *)safeAreaLayoutGuide {
    if (!_safeGuide) {
        _safeGuide = [UILayoutGuide new]; _safeGuide.owningView = self; _safeGuide.identifier = @"UIViewSafeAreaLayoutGuide";
        __weak UIView *w = self;
        [_safeGuide _isim_setFrameProvider:^CGRect { UIView *s = w; return UIEdgeInsetsInsetRect(s.bounds, s.safeAreaInsets); }];
    }
    return _safeGuide;
}
- (UILayoutGuide *)layoutMarginsGuide {
    if (!_marginsGuide) {
        _marginsGuide = [UILayoutGuide new]; _marginsGuide.owningView = self; _marginsGuide.identifier = @"UIViewLayoutMarginsGuide";
        __weak UIView *w = self;
        [_marginsGuide _isim_setFrameProvider:^CGRect { UIView *s = w; return isim_ui_margins_rect(s); }];
    }
    return _marginsGuide;
}
/* the margins, at most the readable width for the content size category, centred (as on iOS: on an iPhone in
   portrait it equals the margins; on wider screens it narrows) */
- (UILayoutGuide *)readableContentGuide {
    if (!_readableGuide) {
        _readableGuide = [UILayoutGuide new]; _readableGuide.owningView = self; _readableGuide.identifier = @"UIViewReadableContentGuide";
        __weak UIView *w = self;
        [_readableGuide _isim_setFrameProvider:^CGRect {
            UIView *s = w;
            extern CGFloat isim_ui_readable_width(NSString *category);
            CGRect m = isim_ui_margins_rect(s);
            CGFloat max = isim_ui_readable_width(s.traitCollection.preferredContentSizeCategory);
            if (m.size.width > max) { m.origin.x += floor((m.size.width - max) / 2); m.size.width = max; }
            return m;
        }];
    }
    return _readableGuide;
}
- (void)addLayoutGuide:(UILayoutGuide *)g { if (!_guides) _guides = [NSMutableArray array]; g.owningView = self; [_guides addObject:g]; isim_ui_constraints_changed(); }
- (void)removeLayoutGuide:(UILayoutGuide *)g { [_guides removeObjectIdenticalTo:g]; }
- (NSArray *)layoutGuides { return [_guides copy] ?: @[]; }

/* ---- Auto Layout API ---- */
ANCHORS(UIView)
- (NSLayoutYAxisAnchor *)firstBaselineAnchor { return [NSLayoutYAxisAnchor _item:self attr:NSLayoutAttributeFirstBaseline]; }
- (NSLayoutYAxisAnchor *)lastBaselineAnchor { return [NSLayoutYAxisAnchor _item:self attr:NSLayoutAttributeLastBaseline]; }
- (NSArray *)constraints { return [_installed copy] ?: @[]; }
- (void)addConstraint:(NSLayoutConstraint *)c { if (!_installed) _installed = [NSMutableArray array]; [_installed addObject:c]; c.active = YES; }
- (void)addConstraints:(NSArray *)cs { for (NSLayoutConstraint *c in cs) [self addConstraint:c]; }
- (void)removeConstraint:(NSLayoutConstraint *)c { [_installed removeObjectIdenticalTo:c]; c.active = NO; }
- (void)removeConstraints:(NSArray *)cs { for (NSLayoutConstraint *c in cs) [self removeConstraint:c]; }
- (void)setTranslatesAutoresizingMaskIntoConstraints:(BOOL)t { if (t == _translatesAutoresizingMaskIntoConstraints) return; _translatesAutoresizingMaskIntoConstraints = t; isim_ui_constraints_changed(); [_superview setNeedsLayout]; }
- (CGSize)intrinsicContentSize { return CGSizeMake(UIViewNoIntrinsicMetric, UIViewNoIntrinsicMetric); }
- (void)invalidateIntrinsicContentSize {
    isim_ui_constraints_changed();
    [_superview _isim_layoutForSubviewChange:self];
    if ([_superview isKindOfClass:[UIStackView class]]) [_superview invalidateIntrinsicContentSize];
}
- (UILayoutPriority)contentHuggingPriorityForAxis:(UILayoutConstraintAxis)a { return _hug[a]; }
- (void)setContentHuggingPriority:(UILayoutPriority)p forAxis:(UILayoutConstraintAxis)a { _hug[a] = p; }
- (UILayoutPriority)contentCompressionResistancePriorityForAxis:(UILayoutConstraintAxis)a { return _resist[a]; }
- (void)setContentCompressionResistancePriority:(UILayoutPriority)p forAxis:(UILayoutConstraintAxis)a { _resist[a] = p; }
- (void)setNeedsUpdateConstraints { isim_ui_mark_needs_update_constraints(self); [self setNeedsLayout]; }
- (void)updateConstraintsIfNeeded { isim_ui_update_constraints_in(self); }
- (void)updateConstraints {}
- (CGSize)sizeThatFits:(CGSize)size { CGSize s = [self intrinsicContentSize]; return CGSizeMake(s.width < 0 ? _frame.size.width : s.width, s.height < 0 ? _frame.size.height : s.height); }
- (void)sizeToFit { CGSize s = [self sizeThatFits:CGSizeMake(CGFLOAT_MAX, CGFLOAT_MAX)]; self.frame = (CGRect){ _frame.origin, s }; }

/* ---- layout ---- */
- (void)setNeedsLayout { _needsLayout = YES; isim_ui_set_needs_layout(); }
- (void)layoutIfNeeded {
    UIView *top = self; while (top->_superview) top = top->_superview;
    isim_ui_layout_window(top);
    UIView *root = self; while (root->_superview && root->_superview->_needsLayout) root = root->_superview;
    [root _isim_layoutPass];
}
- (void)_isim_layoutPass {
    if (isim_ui_os_major() >= 26) {                          /* iOS 26: properties before layout */
        UIViewController *pvc = self._isim_viewController;
        if (pvc) [pvc updatePropertiesIfNeeded];
        [self updatePropertiesIfNeeded];
    }
    /* An ancestor may have moved or changed its additional insets without resizing us.
       Only check views that read their insets or override the change callback. */
    if (_safeAreaDirty) {
        _safeAreaDirty = NO;
        UIEdgeInsets insets = self.safeAreaInsets;
        NSValue *previous = objc_getAssociatedObject(self, &layout_safe_area);
        UIEdgeInsets old = previous ? previous.UIEdgeInsetsValue : UIEdgeInsetsZero;
        /* Ignore solver rounding noise, as in setFrame:. */
        if (fabs(insets.top - old.top) > 1e-6 || fabs(insets.left - old.left) > 1e-6 ||
            fabs(insets.bottom - old.bottom) > 1e-6 || fabs(insets.right - old.right) > 1e-6) {
            remember_safe_area(self, insets);
            _needsLayout = YES;
            [self safeAreaInsetsDidChange];
        }
    }
    if (_needsLayout) {
        _needsLayout = NO;
        UIViewController *vc = self._isim_viewController;
        isim_ui_push_traits(self.traitCollection);           /* UITraitCollection.current while laying out (iOS 17) */
        __weak UIView *weakSelf = self;
        /* automatic observation tracking (iOS 26): @Observable reads here invalidate the layout (UIUpdates.m) */
        if (vc) isim_ui_tracked(vc, @selector(viewWillLayoutSubviews), ^{ [vc viewWillLayoutSubviews]; }, ^{ [weakSelf setNeedsLayout]; isim_ui_set_needs_layout(); });
        isim_ui_tracked(self, @selector(layoutSubviews), ^{ [self layoutSubviews]; }, ^{ [weakSelf setNeedsLayout]; isim_ui_set_needs_layout(); });
        if (vc) isim_ui_tracked(vc, @selector(viewDidLayoutSubviews), ^{ [vc viewDidLayoutSubviews]; }, ^{ [weakSelf setNeedsLayout]; isim_ui_set_needs_layout(); });
        isim_ui_pop_traits();
    }
    /* An earlier sibling's callback may have removed or reparented this one. */
    for (UIView *s in [_subs copy]) if ((!s->_safeAreaDirty && !s->_safeAreaDescendants) || s->_superview == self) [s _isim_layoutPass];
}
- (void)layoutSubviews {}

/* ================= Auto Layout engine =================
 * One Cassowary solve per window over every view and layout guide in it (window
 * coordinates; 4 variables each: left, top, width, height). Inputs:
 *  - the window frame (required); translatesAutoresizingMaskIntoConstraints views: their
 *    current frame relative to the superview (structural strength);
 *  - system layout guides (safe area, margins): insets relative to the owning view;
 *  - active NSLayoutConstraints (priority -> strength; 1000 = "required" strength);
 *  - intrinsic content size: compression resistance (>=) and hugging (<=);
 *  - engine constraints from views (UIStackView arranges its subviews this way);
 *  - a weak pull towards each view's current frame (keeps under-constrained views put).
 * No input is truly "required" except the window, so conflicting constraints are resolved
 * by strength instead of failing (UIKit breaks one and logs; isim logs nothing yet).
 * Multi-line labels and safe-area insets depend on the result, so the solve repeats until
 * those inputs are stable (max 4 passes). */
struct isim_al { cw_solver *s; unsigned gen; };
static unsigned al_gen, al_change_gen;
static BOOL al_dirty = YES;
void isim_ui_constraints_changed(void) { al_dirty = YES; ++al_change_gen; isim_ui_set_needs_layout(); }
#define AL_STRUCTURAL 1e13
#define AL_WEAK 0.01
static double al_strength(UILayoutPriority p) { return p >= 1000 ? 1e12 : p <= 0 ? 0 : pow(10, p / 125.0); }

static int *al_vars(id item, unsigned gen);
/* the terms (and offset) of an attribute, negated: a position measured from the right */
static int al_negate(int n, double coeffs[2], double *offset) {
    for (int i = 0; i < n; i++) coeffs[i] = -coeffs[i];
    *offset = -*offset;
    return n;
}
static int al_attr_terms_frame(id item, NSLayoutAttribute a, int *v, BOOL rtl, UIEdgeInsets m, int vars[2], double coeffs[2], double *offset);
static int al_attr_terms(id item, NSLayoutAttribute a, unsigned gen, BOOL rtl, int vars[2], double coeffs[2], double *offset) {
    int *v = al_vars(item, gen);
    if (!v) return 0;
    *offset = 0;
    UIEdgeInsets m = [item isKindOfClass:[UIView class]] ? isim_ui_effective_margins(item) : UIEdgeInsetsZero;
    /* the alignment rect (frame inset by alignmentRectInsets) is what the edges, centres and sizes describe */
    UIEdgeInsets ai = isim_ui_alignment_insets(item);
    if (!UIEdgeInsetsEqualToEdgeInsets(ai, UIEdgeInsetsZero)) {
        int n = al_attr_terms_frame(item, a, v, rtl, m, vars, coeffs, offset);
        double adj = 0;
        switch (a) {
        case NSLayoutAttributeLeft: adj = ai.left; break;
        case NSLayoutAttributeRight: adj = -ai.right; break;
        case NSLayoutAttributeLeading: adj = rtl ? ai.right : ai.left; break;
        case NSLayoutAttributeTrailing: adj = rtl ? -ai.left : -ai.right; break;
        case NSLayoutAttributeTop: adj = ai.top; break;
        case NSLayoutAttributeBottom: adj = -ai.bottom; break;
        case NSLayoutAttributeWidth: adj = -(ai.left + ai.right); break;
        case NSLayoutAttributeHeight: adj = -(ai.top + ai.bottom); break;
        case NSLayoutAttributeCenterX: adj = rtl ? (ai.right - ai.left) / 2 : (ai.left - ai.right) / 2; break;
        case NSLayoutAttributeCenterY: adj = (ai.top - ai.bottom) / 2; break;
        default: break;
        }
        *offset += adj;                                                    /* (right to left: already in the negated space) */
        return n;
    }
    return al_attr_terms_frame(item, a, v, rtl, m, vars, coeffs, offset);
}
/* the terms of an attribute of the item's frame (v: its variables, m: its effective margins) */
static int al_attr_terms_frame(id item, NSLayoutAttribute a, int *v, BOOL rtl, UIEdgeInsets m, int vars[2], double coeffs[2], double *offset) {
    *offset = 0;
    int L = v[0], T = v[1], W = v[2], H = v[3];
    #define ONE(x) (vars[0] = (x), coeffs[0] = 1, 1)
    #define TWO(x, y, k) (vars[0] = (x), coeffs[0] = 1, vars[1] = (y), coeffs[1] = (k), 2)
    switch (a) {
    /* right to left, the constraint's x positions are measured from the right (negated): leading is the right edge,
       trailing the left one, and constants move towards the trailing side, as on iOS */
    #define NEG(expr) al_negate((expr), coeffs, offset)
    case NSLayoutAttributeLeading: return rtl ? NEG(TWO(L, W, 1)) : ONE(L);
    case NSLayoutAttributeTrailing: return rtl ? NEG(ONE(L)) : TWO(L, W, 1);
    case NSLayoutAttributeLeadingMargin:
        if (rtl) { *offset = -m.right; return NEG(TWO(L, W, 1)); }
        *offset = m.left; return ONE(L);
    case NSLayoutAttributeTrailingMargin:
        if (rtl) { *offset = m.left; return NEG(ONE(L)); }
        *offset = -m.right; return TWO(L, W, 1);
    case NSLayoutAttributeLeft: return ONE(L);
    case NSLayoutAttributeRight: return TWO(L, W, 1);
    case NSLayoutAttributeCenterX: return rtl ? NEG(TWO(L, W, 0.5)) : TWO(L, W, 0.5);
    case NSLayoutAttributeWidth: return ONE(W);
    case NSLayoutAttributeTop: return ONE(T);
    case NSLayoutAttributeBottom: return TWO(T, H, 1);
    case NSLayoutAttributeCenterY: return TWO(T, H, 0.5);
    case NSLayoutAttributeHeight: return ONE(H);
    case NSLayoutAttributeLeftMargin: *offset = m.left; return ONE(L);
    case NSLayoutAttributeRightMargin: *offset = -m.right; return TWO(L, W, 1);
    case NSLayoutAttributeTopMargin: *offset = m.top; return ONE(T);
    case NSLayoutAttributeBottomMargin: *offset = -m.bottom; return TWO(T, H, 1);
    case NSLayoutAttributeCenterXWithinMargins: *offset = (m.left - m.right) / 2; return rtl ? NEG(TWO(L, W, 0.5)) : TWO(L, W, 0.5);
    case NSLayoutAttributeCenterYWithinMargins: *offset = (m.top - m.bottom) / 2; return TWO(T, H, 0.5);
    case NSLayoutAttributeFirstBaseline: case NSLayoutAttributeLastBaseline: {
        /* a view that gives another view's baseline (viewForFirst/LastBaselineLayout): that view's, where it is now */
        UIView *bv = ![item isKindOfClass:[UIView class]] ? nil : a == NSLayoutAttributeFirstBaseline ? [item viewForFirstBaselineLayout] : [item viewForLastBaselineLayout];
        if (bv && bv != item && [bv isDescendantOfView:item]) {
            CGRect r = [bv convertRect:bv.bounds toView:item];
            UIFont *bf = [bv isKindOfClass:[UILabel class]] ? ((UILabel *)bv).font : [bv isKindOfClass:[UIButton class]] ? ((UIButton *)bv).titleLabel.font : nil;
            BOOL bmulti = [bv isKindOfClass:[UILabel class]] && ((UILabel *)bv).numberOfLines != 1;
            *offset = r.origin.y + (!bf ? r.size.height : bmulti ? (a == NSLayoutAttributeFirstBaseline ? ceil(bf.ascender) : r.size.height + floor(bf.descender))
                                                      : r.size.height / 2 + bf.ascender - bf.lineHeight / 2);
            return ONE(T);
        }
        UIFont *f = [item isKindOfClass:[UILabel class]] ? ((UILabel *)item).font : [item isKindOfClass:[UIButton class]] ? ((UIButton *)item).titleLabel.font : nil;
        if (!f) return TWO(T, H, 1);                                             /* views without text: bottom edge */
        BOOL multi = [item isKindOfClass:[UILabel class]] && ((UILabel *)item).numberOfLines != 1;
        if (multi && a == NSLayoutAttributeFirstBaseline) { *offset = ceil(f.ascender); return ONE(T); }
        if (multi) { *offset = floor(f.descender); return TWO(T, H, 1); }
        *offset = f.ascender - f.lineHeight / 2;                                 /* single line: text is centered */
        return TWO(T, H, 0.5);
    }
    default: return 0;
    }
    #undef ONE
    #undef TWO
    #undef NEG
}

/* sum(coeffs[i] * attr(items[i])) + constant  REL  0 */
BOOL isim_al_add_expr(isim_al *al, NSUInteger n, __unsafe_unretained id const *items, const NSLayoutAttribute *attrs, const CGFloat *coeffs,
                      CGFloat constant, NSLayoutRelation rel, UILayoutPriority priority) {
    int vars[16]; double cs[16]; int k = 0; double c = constant;
    BOOL rtl = NO;                                   /* leading / trailing: the direction of the items' container */
    for (NSUInteger i = 0; i < n; i++)
        if (attrs[i] == NSLayoutAttributeLeading || attrs[i] == NSLayoutAttributeTrailing || attrs[i] == NSLayoutAttributeLeadingMargin || attrs[i] == NSLayoutAttributeTrailingMargin) {
            rtl = isim_ui_items_rtl(n, items); break;
        }
    for (NSUInteger i = 0; i < n && k < 14; i++) {
        int tv[2]; double tc[2], off;
        int m = al_attr_terms(items[i], attrs[i], al->gen, rtl, tv, tc, &off);
        if (!m) return NO;
        for (int j = 0; j < m; j++) { vars[k] = tv[j]; cs[k++] = tc[j] * coeffs[i]; }
        c += off * coeffs[i];
    }
    int op = rel == NSLayoutRelationEqual ? CW_EQ : rel == NSLayoutRelationLessThanOrEqual ? CW_LE : CW_GE;
    /* priority > 1000: structural; 0 < priority < 1: raw tie-breaker strength */
    double strength = priority > 1000.5 ? AL_STRUCTURAL : priority > 0 && priority < 1 ? priority : al_strength(priority);
    if (strength <= 0) return YES;
    cw_add(al->s, vars, cs, k, c, op, strength);
    return YES;
}
/* constraints between a scroll view's edges and its descendants refer to the content area */
static id al_scroll_content(id item, id other) {
    if (![item isKindOfClass:[UIScrollView class]] || !other) return item;
    UIView *o = [other isKindOfClass:[UILayoutGuide class]] ? ((UILayoutGuide *)other).owningView : other;
    if (![o isKindOfClass:[UIView class]] || o == item || ![o isDescendantOfView:item]) return item;
    UIScrollView *sv = item;
    [sv _isim_markContentFromLayout];
    return sv.contentLayoutGuide;
}
BOOL isim_al_add(isim_al *al, id a, NSLayoutAttribute aa, NSLayoutRelation rel, id b, NSLayoutAttribute ba, CGFloat mult, CGFloat constant, UILayoutPriority priority) {
    if (priority <= 1000) { id a2 = al_scroll_content(a, b), b2 = al_scroll_content(b, a); a = a2; b = b2; }
    if (!b || ba == NSLayoutAttributeNotAnAttribute) { CGFloat one = 1; return isim_al_add_expr(al, 1, &a, &aa, &one, -constant, rel, priority); }
    __unsafe_unretained id items[2] = { a, b }; NSLayoutAttribute attrs[2] = { aa, ba }; CGFloat k[2] = { 1, -mult };
    return isim_al_add_expr(al, 2, items, attrs, k, -constant, rel, priority);
}
static void al_raw(isim_al *al, int n, const int *vars, const double *cs, double c, int op, double strength) { cw_add(al->s, vars, cs, n, c, op, strength); }

- (CGSize)_isim_intrinsicSizeForWidth:(CGFloat)w { return [self intrinsicContentSize]; }
- (void)_isim_addEngineConstraints:(isim_al *)al {}
- (int *)_isim_alVars:(unsigned)gen { return _alGen == gen ? _alVars : NULL; }
static int *al_vars(id item, unsigned gen) {
    if ([item isKindOfClass:[UIView class]]) return [(UIView *)item _isim_alVars:gen];
    if ([item isKindOfClass:[UILayoutGuide class]]) return [(UILayoutGuide *)item _isim_alVars:gen];
    return NULL;
}
static CGPoint al_bo(UIView *v) { return [v isKindOfClass:[UIScrollView class]] ? CGPointZero : v->_boundsOrigin; }
static void al_collect(UIView *v, NSMutableArray *out) { [out addObject:v]; for (UIView *s in v->_subs) al_collect(s, out); }
static void al_mark_up(UIView *v, UIView *root, unsigned mark) {
    for (UIView *p = v; p && p->_alGen != mark; p = p->_superview) {
        p->_alGen = mark;
        if (p == root) break;
    }
}
static NSArray<UIView *> *al_active_views(UIView *root) {
    NSMutableArray *all = [NSMutableArray array];
    al_collect(root, all);
    unsigned in_tree = ++al_gen;
    for (UIView *v in all) v->_alGen = in_tree;
    unsigned mark = ++al_gen;
    root->_alGen = mark;
    for (UIView *v in all) {
        if (!v->_translatesAutoresizingMaskIntoConstraints || v->_guides.count) {
            al_mark_up(v, root, mark);
        }
        if ([v isKindOfClass:[UIStackView class]]) {
            al_mark_up(v, root, mark);
            for (UIView *s in v->_subs) s->_alGen = mark;
        }
    }
    for (NSLayoutConstraint *c in active_constraints) {
        id items[2] = { c.firstItem, c.secondItem };
        for (int i = 0; i < 2; i++) {
            id it = items[i];
            if (!it) continue;
            UIView *v = [it isKindOfClass:[UIView class]] ? it : [it isKindOfClass:[UILayoutGuide class]] ? ((UILayoutGuide *)it).owningView : nil;
            if (v && (v->_alGen == in_tree || v->_alGen == mark)) al_mark_up(v, root, mark);
        }
    }
    NSMutableArray *active = [NSMutableArray arrayWithCapacity:all.count];
    for (UIView *v in all) if (v->_alGen == mark) [active addObject:v];
    return active;
}
- (NSArray<UILayoutGuide *> *)_isim_allGuides {
    NSMutableArray *g = [NSMutableArray array];
    if (_safeGuide) [g addObject:_safeGuide];
    if (_marginsGuide) [g addObject:_marginsGuide];
    if (_readableGuide) [g addObject:_readableGuide];
    if (_guides) [g addObjectsFromArray:_guides];
    return g;
}

/* A fitting or ambiguity query in a layout callback builds a different tableau (including
   the pruned views). Restore the outer solver's symbols before the next sibling uses them. */
static unsigned al_depth;
static NSArray *al_begin_query(NSArray<UIView *> *views) {
    if (!al_depth++) return nil;
    NSMutableArray *restore = [NSMutableArray array];
    for (UIView *v in views) {
        unsigned gen = v->_alGen;
        CGFloat width = v->_alUsedWidth;
        struct { int vars[4]; } saved;
        memcpy(saved.vars, v->_alVars, sizeof saved.vars);
        [restore addObject:^{
            v->_alGen = gen;
            v->_alUsedWidth = width;
            memcpy(v->_alVars, saved.vars, sizeof saved.vars);
        }];
        for (UILayoutGuide *g in [v _isim_allGuides]) [g _isim_saveSolverState:restore];
    }
    return restore;
}
static void al_end_query(NSArray *restore) {
    for (void (^reset)(void) in restore) reset();
    --al_depth;
}

/* the engine's inputs for a window (or a subtree root). probe: a view whose weak pull goes to another frame (its own
   moved by AL_PROBE points), to find out whether its constraints pin it (hasAmbiguousLayout) */
#define AL_PROBE 40
static void al_build(isim_al *alp, UIView *root, NSArray<UIView *> *views, UIView *probe) {
    isim_al al = *alp;
    cw_solver *s = al.s;
    for (UIView *v in views) {
        v->_alGen = al.gen; for (int i = 0; i < 4; i++) v->_alVars[i] = cw_var(s);
        for (UILayoutGuide *g in [v _isim_allGuides]) [g _isim_allocVars:s gen:al.gen];
    }
    const double one = 1, mone = -1;
    /* root: window coordinates */
    { int *r = root->_alVars; CGSize sz = root->_frame.size;
      al_raw(&al, 1, &r[0], &one, 0, CW_EQ, CW_REQUIRED); al_raw(&al, 1, &r[1], &one, 0, CW_EQ, CW_REQUIRED);
      al_raw(&al, 1, &r[2], &one, -sz.width, CW_EQ, CW_REQUIRED); al_raw(&al, 1, &r[3], &one, -sz.height, CW_EQ, CW_REQUIRED); }
    for (UIView *v in views) {
        int *x = v->_alVars;
        double sw[2] = { 1, 0 };
        if (v != root) {
            UIView *sup = v->_superview; int *p = sup->_alVars;
            double off[2] = { v->_frame.origin.x - al_bo(sup).x, v->_frame.origin.y - al_bo(sup).y };
            double strength = v->_translatesAutoresizingMaskIntoConstraints ? AL_STRUCTURAL : v == probe ? 0.5 : AL_WEAK;
            double moved = v == probe ? AL_PROBE : 0;
            for (int axis = 0; axis < 2; axis++) {
                int pv[2] = { x[axis], p[axis] }; double pc[2] = { 1, -1 };
                al_raw(&al, 2, pv, pc, -(off[axis] + moved), CW_EQ, strength);
                double size = axis ? v->_frame.size.height : v->_frame.size.width;
                al_raw(&al, 1, &x[2 + axis], &one, -(size + moved), CW_EQ, strength);
            }
            if (!v->_translatesAutoresizingMaskIntoConstraints) {
                v->_alUsedWidth = v->_frame.size.width;
                CGSize ics = [v _isim_intrinsicSizeForWidth:v->_frame.size.width];
                UIEdgeInsets ai = isim_ui_alignment_insets(v);         /* the intrinsic size is the alignment rect's */
                for (int axis = 0; axis < 2; axis++) {
                    double want = axis ? ics.height : ics.width;
                    if (want < 0) continue;
                    want += axis ? ai.top + ai.bottom : ai.left + ai.right;
                    al_raw(&al, 1, &x[2 + axis], &one, -want, CW_GE, al_strength(v->_resist[axis]));
                    al_raw(&al, 1, &x[2 + axis], &one, -want, CW_LE, al_strength(v->_hug[axis]));
                }
            }
        }
        (void)sw;
        al_raw(&al, 1, &x[2], &one, 0, CW_GE, AL_STRUCTURAL); al_raw(&al, 1, &x[3], &one, 0, CW_GE, AL_STRUCTURAL);
        for (UILayoutGuide *g in [v _isim_allGuides]) [g _isim_addEngineConstraints:&al owner:v];
        (void)mone;
    }
    for (NSLayoutConstraint *c in active_constraints)
        isim_al_add(&al, c.firstItem, c.firstAttribute, c.relation, c.secondItem, c.secondAttribute, c.multiplier, c.constant, c.priority);
    for (UIView *v in views) [v _isim_addEngineConstraints:&al];
    *alp = al;
}

/* one solve; returns YES if inputs that depend on the result changed (another pass needed) */
static BOOL al_solve_once(UIView *root, NSArray<UIView *> *views) {
    isim_al al = { cw_new(), ++al_gen };
    cw_solver *s = al.s;
    al_build(&al, root, views, nil);
    /* apply (parents first, so autoresizing of frame-based children sees final sizes) */
    BOOL again = NO;
    al_applying = YES; al_tamic_moved = NO;
    CGFloat scale = isim_ui_device()->scale ?: 1;
    for (UIView *v in views) {
        if (v == root || v->_translatesAutoresizingMaskIntoConstraints) continue;
        UIView *sup = v->_superview; int *x = v->_alVars, *p = sup->_alVars;
        #define PX(val) (round((val) * scale) / scale)
        double l = cw_value(s, x[0]) - cw_value(s, p[0]) + al_bo(sup).x, t = cw_value(s, x[1]) - cw_value(s, p[1]) + al_bo(sup).y;
        CGRect f = CGRectMake(PX(l), PX(t), PX(cw_value(s, x[0]) + cw_value(s, x[2])) - PX(cw_value(s, x[0])), PX(cw_value(s, x[1]) + cw_value(s, x[3])) - PX(cw_value(s, x[1])));
        #undef PX
        if (f.size.width < 0) f.size.width = 0;
        if (f.size.height < 0) f.size.height = 0;
        if (!CGRectEqualToRect(f, v->_frame)) v.frame = f;
        if (fabs(f.size.width - v->_alUsedWidth) > 0.5 && (([v isKindOfClass:[UILabel class]] && ((UILabel *)v).numberOfLines != 1)
            || ([v respondsToSelector:@selector(_isim_heightTracksWidth)] && [(id)v _isim_heightTracksWidth]))) again = YES;
    }
    for (UIView *v in views) for (UILayoutGuide *g in [v _isim_allGuides]) if ([g _isim_applySolution:s owner:v]) again = YES;
    for (UIView *v in views) [v _isim_didSolve];
    al_applying = NO;
    cw_free(s);
    return again || al_tamic_moved;
}
static void al_solve_root(UIView *root) {
    unsigned seen = al_change_gen;
    NSArray<UIView *> *views = al_active_views(root);
    BOOL any = active_constraints.count > 0;
    for (UIView *v in views) if (!v->_translatesAutoresizingMaskIntoConstraints && v != root) { any = YES; break; }
    if (!any) return;
    ++al_depth;
    for (int pass = 0; pass < 4; pass++) {
        if (!al_solve_once(root, views)) break;
        if (pass < 3 && al_change_gen != seen) { seen = al_change_gen; views = al_active_views(root); }
    }
    --al_depth;
}
/* hasAmbiguousLayout: the view's frame in window terms (left, top, width, height) solved with its weak pull on its
   own frame and on a moved one; a constraint-pinned view stays put. YES with the other frame (in its superview) when
   it moves */
static BOOL al_ambiguity(UIView *v, CGRect *other) {
    if (v->_translatesAutoresizingMaskIntoConstraints || !v->_superview) return NO;
    UIView *root = v; while (root->_superview) root = root->_superview;
    NSMutableArray *views = [NSMutableArray array];
    al_collect(root, views);
    NSArray *restore = al_begin_query(views);
    double val[2][4];
    for (int k = 0; k < 2; k++) {
        isim_al al = { cw_new(), ++al_gen };
        al_build(&al, root, views, k ? v : nil);
        UIView *sup = v->_superview;
        for (int i = 0; i < 4; i++) val[k][i] = cw_value(al.s, v->_alVars[i]) - (i < 2 ? cw_value(al.s, sup->_alVars[i]) : 0);
        cw_free(al.s);
    }
    al_end_query(restore);
    BOOL moved = NO;
    for (int i = 0; i < 4; i++) if (fabs(val[0][i] - val[1][i]) > 0.5) moved = YES;
    if (moved && other) *other = CGRectMake(val[1][0] + al_bo(v->_superview).x, val[1][1] + al_bo(v->_superview).y, fmax(0, val[1][2]), fmax(0, val[1][3]));
    return moved;
}
BOOL isim_ui_has_ambiguous_layout(UIView *v) { return al_ambiguity(v, NULL); }
/* exerciseAmbiguityInLayout: the view takes another frame its constraints allow (and keeps it: the weak pull holds
   a view where it is) */
void isim_ui_exercise_ambiguity(UIView *v) {
    CGRect f;
    if (!al_ambiguity(v, &f)) return;
    NSLog(@"isim: exercising the ambiguous layout of %@: %@ -> %@", NSStringFromClass(v.class), NSStringFromCGRect(v.frame), NSStringFromCGRect(f));
    v.frame = f;
}
/* engine inputs are tracked globally, so a dirty engine re-solves every root given */
void isim_ui_layout_roots(NSArray<UIView *> *roots) {
    isim_ui_update_constraints_pass();                   /* UIViewExtras.m: updateConstraints before solving */
    for (int round = 0; round < 3 && al_dirty; round++) {
        al_dirty = NO;
        for (UIView *r in roots) al_solve_root(r);
    }
}
void isim_ui_layout_window(UIView *root) {
    isim_ui_update_constraints_pass();
    if (!al_dirty) return;
    al_dirty = NO;
    al_solve_root(root);
    al_dirty = YES;      /* other roots (windows) may depend on the same changes */
}

/* fitting size: solve the view's subtree alone with its size pulled towards the target */
- (CGSize)systemLayoutSizeFittingSize:(CGSize)target withHorizontalFittingPriority:(UILayoutPriority)hp verticalFittingPriority:(UILayoutPriority)vp {
    NSMutableArray *views = [NSMutableArray array];
    al_collect(self, views);
    NSArray *restore = al_begin_query(views);
    isim_al al = { cw_new(), ++al_gen };
    for (UIView *v in views) { v->_alGen = al.gen; for (int i = 0; i < 4; i++) v->_alVars[i] = cw_var(al.s); for (UILayoutGuide *g in [v _isim_allGuides]) [g _isim_allocVars:al.s gen:al.gen]; }
    const double one = 1;
    int *r = _alVars;
    al_raw(&al, 1, &r[0], &one, 0, CW_EQ, CW_REQUIRED); al_raw(&al, 1, &r[1], &one, 0, CW_EQ, CW_REQUIRED);
    al_raw(&al, 1, &r[2], &one, -target.width, CW_EQ, al_strength(hp)); al_raw(&al, 1, &r[3], &one, -target.height, CW_EQ, al_strength(vp));
    for (UIView *v in views) {
        int *x = v->_alVars;
        if (v != self) {
            UIView *sup = v->_superview; int *p = sup->_alVars;
            double strength = v->_translatesAutoresizingMaskIntoConstraints ? AL_STRUCTURAL : AL_WEAK;
            double off[2] = { v->_frame.origin.x - al_bo(sup).x, v->_frame.origin.y - al_bo(sup).y };
            for (int axis = 0; axis < 2; axis++) {
                int pv[2] = { x[axis], p[axis] }; double pc[2] = { 1, -1 };
                al_raw(&al, 2, pv, pc, -off[axis], CW_EQ, strength);
                al_raw(&al, 1, &x[2 + axis], &one, -(axis ? v->_frame.size.height : v->_frame.size.width), CW_EQ, strength);
            }
        }
        if (!v->_translatesAutoresizingMaskIntoConstraints || v == self) {
            CGSize ics = [v _isim_intrinsicSizeForWidth:v == self && target.width > 0 && hp >= 1000 ? target.width : v->_frame.size.width];
            for (int axis = 0; axis < 2; axis++) {
                double want = axis ? ics.height : ics.width;
                if (want < 0) continue;
                al_raw(&al, 1, &x[2 + axis], &one, -want, CW_GE, al_strength(v->_resist[axis]));
                al_raw(&al, 1, &x[2 + axis], &one, -want, CW_LE, al_strength(v->_hug[axis]));
            }
        }
        al_raw(&al, 1, &x[2], &one, 0, CW_GE, AL_STRUCTURAL); al_raw(&al, 1, &x[3], &one, 0, CW_GE, AL_STRUCTURAL);
        for (UILayoutGuide *g in [v _isim_allGuides]) [g _isim_addEngineConstraints:&al owner:v];
    }
    for (NSLayoutConstraint *c in active_constraints) {
        /* only constraints entirely inside the subtree */
        id a = c.firstItem, b = c.secondItem;
        if (!al_vars(a, al.gen) || (b && !al_vars(b, al.gen))) continue;
        isim_al_add(&al, a, c.firstAttribute, c.relation, b, c.secondAttribute, c.multiplier, c.constant, c.priority);
    }
    for (UIView *v in views) [v _isim_addEngineConstraints:&al];
    CGSize out = CGSizeMake(ceil(cw_value(al.s, r[2])), ceil(cw_value(al.s, r[3])));
    cw_free(al.s);
    _alGen = 0;
    al_end_query(restore);
    return out;
}
- (CGSize)systemLayoutSizeFittingSize:(CGSize)t { return [self systemLayoutSizeFittingSize:t withHorizontalFittingPriority:UILayoutPriorityFittingSizeLevel verticalFittingPriority:UILayoutPriorityFittingSizeLevel]; }
- (CGSize)_isim_fittingSize {
    BOOL constrained = NO;
    for (NSLayoutConstraint *c in active_constraints) if (c.firstItem == self || c.secondItem == self) { constrained = YES; break; }
    if (!constrained && !_subs.count) return [self intrinsicContentSize];
    return [self systemLayoutSizeFittingSize:UILayoutFittingCompressedSize];
}

/* ---- hit testing & gestures ---- */
- (BOOL)pointInside:(CGPoint)p withEvent:(UIEvent *)e { return CGRectContainsPoint(self.bounds, p); }
- (UIView *)hitTest:(CGPoint)p withEvent:(UIEvent *)e {
    if (_hidden || !_userInteractionEnabled || _alpha < 0.01 || ![self pointInside:p withEvent:e]) return nil;
    for (NSInteger i = (NSInteger)_subs.count - 1; i >= 0; i--) {
        UIView *s = _subs[(NSUInteger)i];
        CGPoint q = from_superview(s, p, s->_frame, s->_boundsOrigin, s->_transform);
        UIView *h = [s hitTest:q withEvent:e];
        if (h) return h;
    }
    return self;
}
- (NSArray *)gestureRecognizers { return [_gestures copy]; }
- (void)setGestureRecognizers:(NSArray *)g { _gestures = [g mutableCopy]; for (UIGestureRecognizer *r in g) [r _isim_setView:self]; }
- (void)addGestureRecognizer:(UIGestureRecognizer *)g { if (!_gestures) _gestures = [NSMutableArray array]; [_gestures addObject:g]; [g _isim_setView:self]; }
- (void)removeGestureRecognizer:(UIGestureRecognizer *)g { [_gestures removeObjectIdenticalTo:g]; [g _isim_setView:nil]; }

/* ---- corners ---- */
/* The radius of each corner (top-left, top-right, bottom-left, bottom-right) for a view of size sz: its corner
   configuration (iOS 26) if set, else the layer's corner radius on its masked corners. YES when they differ. */
static double concentric_radius(UIView *v, int corner, double minimum) {
    UIView *sup = v.superview;
    CGRect f = v.frame; double R = 0, W, H;
    if (sup && ![sup isKindOfClass:[UIWindow class]]) {
        double sr[4]; CGSize ss = sup.bounds.size;
        [sup _isim_cornerRadii:sr size:ss radius:sup.layer.cornerRadius];
        R = sr[corner]; W = ss.width; H = ss.height;
        f = CGRectOffset(f, -sup.bounds.origin.x, -sup.bounds.origin.y);
    } else {                                                   /* a top-level view: concentric with the screen */
        const struct isim_device *d = isim_ui_device();
        R = d ? d->corner_radius : 0; W = d ? d->width : 0; H = d ? d->height : 0;
        if (sup) f = [v convertRect:v.bounds toView:nil];
    }
    double dx = (corner & 1) ? W - CGRectGetMaxX(f) : CGRectGetMinX(f), dy = (corner & 2) ? H - CGRectGetMaxY(f) : CGRectGetMinY(f);
    double r = R > 0 ? R - fmax(0, fmax(dx, dy)) : 0;
    return fmax(isnan(minimum) ? 0 : minimum, r);
}
- (BOOL)_isim_cornerRadii:(double *)out size:(CGSize)sz radius:(double)radius {
    double lim = fmin(sz.width, sz.height) / 2;
    if (_cornerConfig) {
        [_cornerConfig _isim_radii:out size:sz concentric:^double(int corner, double minimum) { return concentric_radius(self, corner, minimum); }];
        for (int i = 0; i < 4; i++) out[i] = fmax(0, fmin(out[i], lim));
    } else {
        CACornerMask m = _layer.maskedCorners; double r = fmax(0, fmin(radius, lim));
        out[0] = m & kCALayerMinXMinYCorner ? r : 0; out[1] = m & kCALayerMaxXMinYCorner ? r : 0;
        out[2] = m & kCALayerMinXMaxYCorner ? r : 0; out[3] = m & kCALayerMaxXMaxYCorner ? r : 0;
    }
    return !(out[0] == out[1] && out[1] == out[2] && out[2] == out[3]);
}
- (UICornerConfiguration *)cornerConfiguration { return _cornerConfig ?: [UICornerConfiguration configurationWithRadius:[UICornerRadius fixedRadius:_layer.cornerRadius]]; }
- (void)setCornerConfiguration:(UICornerConfiguration *)c { _cornerConfig = [c copy]; isim_ui_set_needs_display(); }
- (CGFloat)effectiveRadiusForCorner:(UIRectCorner)corner {
    double r[4]; [self _isim_cornerRadii:r size:self.bounds.size radius:_layer.cornerRadius];
    return corner & UIRectCornerTopLeft ? r[0] : corner & UIRectCornerTopRight ? r[1] : corner & UIRectCornerBottomLeft ? r[2] : r[3];
}
/* one radius for shapes drawn with a single corner radius (glass): the largest corner */
- (CGFloat)_isim_uniformRadius {
    if (!_cornerConfig) return _layer.cornerRadius;
    double r[4]; [self _isim_cornerRadii:r size:self.bounds.size radius:_layer.cornerRadius];
    return fmax(fmax(r[0], r[1]), fmax(r[2], r[3]));
}

/* ---- rendering ---- */
/* the frame being drawn (in-flight animation values, the transform's bounding box) and alpha: glass containers
   (UIVisualEffect.m) draw their elements' glass where the elements are this frame */
- (CGRect)_isim_presentedFrame:(CGFloat *)alphaOut radius:(CGFloat *)radiusOut {
    CGRect f = _frame; CGAffineTransform t = _transform; double x[6], alpha = _alpha, radius = _layer.cornerRadius;
    if (_anim) {
        if (anim_presentation(self, AK_FRAME, x)) f = CGRectMake(x[0], x[1], fmax(0, x[2]), fmax(0, x[3]));
        if (anim_presentation(self, AK_TRANSFORM, x)) t = (CGAffineTransform){ x[0], x[1], x[2], x[3], x[4], x[5] };
        if (anim_presentation(self, AK_ALPHA, x)) alpha = x[0];
        if (anim_presentation(self, AK_RADIUS, x)) radius = fmax(0, x[0]);
    }
    if (alphaOut) *alphaOut = _hidden ? 0 : alpha * _layer.opacity;
    if (!CGAffineTransformIsIdentity(t)) {
        CGPoint an = view_anchor(self), c = CGPointMake(f.origin.x + an.x * f.size.width, f.origin.y + an.y * f.size.height);
        CGRect r = CGRectApplyAffineTransform(CGRectMake(-an.x * f.size.width, -an.y * f.size.height, f.size.width, f.size.height), t);
        radius *= sqrt(fabs(t.a * t.d - t.b * t.c));
        f = CGRectOffset(r, c.x, c.y);
    }
    if (_cornerConfig) radius = [self _isim_uniformRadius] * (f.size.height > 0 && _frame.size.height > 0 ? f.size.height / _frame.size.height : 1);
    if (radiusOut) *radiusOut = radius;
    return f;
}
/* Scroll content and controls are composited on a separate surface.
   Scope the colour treatment to their subtree and to an actual frame.
   Rendering a sibling or exporting a view into an app bitmap must not
   acquire the surface's colour treatment. */
static __thread struct display_ink {
    CGContextRef context;
    BOOL active, composite, isolated;
} display;
BOOL isim_ui_display_ink(void) {
    return display.composite && !isim_gfx_offscreen_depth() && display.context == isim_cg_current_context();
}
void isim_ui_render_window(UIWindow *w) {
    struct display_ink saved = display;
    display = (struct display_ink){ isim_cg_current_context(), isim_ui_glass(), NO, NO };
    @try { [w _isim_render]; }
    @finally { display = saved; }
}
/* An opaque group can use a wider backing when a blurred, toned colour
   leaves sRGB. Estimate that excursion from the complete layer geometry,
   not the dirty rect or pixels read back during a partial display pass.
   Keep the simple path bounded for large or irregular layer trees. */
enum { backingLimit = 128, edgeLimit = 2 * backingLimit, cellLimit = 4096 };
struct backing_tile {
    double l, t, r, b, c[4], sigma, tone[5];
    int palette;
};
static int backing_edges(const struct backing_tile *a, int n, int y, double *v) {
    int count = 0;
    for (int k = 0; k < n; ++k) for (int j = 0; j < 2; ++j) {
        double x = y ? (j ? a[k].b : a[k].t) : (j ? a[k].r : a[k].l);
        int p = 0;
        while (p < count && v[p] < x) ++p;
        if (p < count && v[p] == x) continue;
        memmove(v + p + 1, v + p, (count - p) * sizeof(double));
        v[p] = x;
        ++count;
    }
    return count - 1;
}
static int backing_owner(const struct backing_tile *a, int n, double x, double y) {
    while (n--) if (x >= a[n].l && x < a[n].r && y >= a[n].t && y < a[n].b) return n;
    return -1;
}
/* The normalized Gaussian weight of a constant rectangle is the product
   of two differences of normal CDFs. Normalize over the blur's extent. */
static void backing_weights(const double *e, int n, double l, double r, double s, double x, double *w) {
    double prev = erf((l - x) / s), total = erf((r - x) / s) - prev;
    for (int i = 0; i < n; ++i) {
        double next = erf((fmin(r, fmax(l, e[i + 1])) - x) / s);
        w[i] = total > 0 ? (next - prev) / total : 0;
        prev = next;
    }
}
static double backing_gain(const struct backing_tile *a, int n, const struct backing_tile *pane,
                           const double *x, int nx, const double *y, int ny, const int *owner) {
    const double *q = pane->tone;
    double rgb[backingLimit][3], row[edgeLimit][3], wx[edgeLimit], wy[edgeLimit], excess = 0;
    for (int i = 0; i < n; ++i) {
        const double *c = a[i].c;
        double l = .2126 * c[0] + .7152 * c[1] + .0722 * c[2];
        double lift = q[0] + l * (q[2] + l * (q[3] + l * q[4]));
        for (int k = 0; k < 3; ++k) rgb[i][k] = lift + q[1] * c[k];
    }
    /* Quarter-sigma spacing, including both ends. The last sample
       coincides with the preceding one as the pane width changes. */
    double step = pane->sigma / 4, unit = M_SQRT2 * pane->sigma;
    for (double u = pane->l; ; u = fmin(pane->r, u + step)) {
        backing_weights(x, nx, pane->l, pane->r, unit, u, wx);
        for (int j = 0; j < ny; ++j) {
            memset(row[j], 0, sizeof row[j]);
            if (y[j] >= pane->b || y[j + 1] <= pane->t) continue;
            for (int i = 0; i < nx; ++i) if (wx[i] > 0) {
                int src = owner[j * nx + i];
                if (src < 0) return 0;
                for (int k = 0; k < 3; ++k) row[j][k] += wx[i] * rgb[src][k];
            }
        }
        for (double v = pane->t; ; v = fmin(pane->b, v + step)) {
            backing_weights(y, ny, pane->t, pane->b, unit, v, wy);
            for (int k = 0; k < 3; ++k) {
                double c = 0;
                for (int j = 0; j < ny; ++j) c += wy[j] * row[j][k];
                excess = fmax(excess, fmax(-c, c - 1));
            }
            if (v >= pane->b) break;
        }
        if (u >= pane->r) break;
    }
    double t = fmin(1, 255 * excess);       /* fade over one sRGB code */
    return t * t * (3 - 2 * t);
}

extern int isim_ui_palette_sample(UIColor *, double *);
extern void isim_ui_resolve_plate(double *, double);
extern int isim_ui_backdrop_transfer(UIVisualEffectView *, double *, double *);

/* Model-only restrictions shared by the tiles and their ancestors.
   Opacity, clips and transforms of ancestors are known at render time. */
static BOOL backing_layer(UIView *v) {
    CALayer *layer = v->_layer;
    return !v->_shade && !v->_vfx && !layer.mask && !layer.zPosition && !layer.shouldRasterize &&
        !layer.geometryFlipped && ![layer _isim_has3D] && CATransform3DIsIdentity(layer.sublayerTransform) &&
        ![layer _isim_subsRaw].count && !v.motionEffects.count;
}
/* A UIView keeps its animation record after all tracks end. Frame, alpha
   and translation have stable presentation values for this display pass.
   Keep declining active paint tracks and independently timed CA layers. */
static BOOL backing_animated(UIView *v) {
    if ([v->_layer _isim_hasAnimations]) return YES;
    if (v->_anim) {
        double x[6];
        for (int k = AK_BG; k < AK_COUNT; ++k) if (anim_presentation(v, k, x)) return YES;
    }
    return NO;
}
static BOOL backing_translation(CGAffineTransform t) {
    return t.a == 1 && t.d == 1 && !t.b && !t.c;
}
/* Empty layout views contribute no ink. Do not call app colour providers. */
static BOOL backing_empty(UIView *v) {
    return v->_hidden || v->_layer.hidden || (object_getClass(v) == UIView.class && !v->_subs.count &&
        (!v->_backgroundColor || v->_backgroundColor == UIColor.clearColor) && !v->_layer.backgroundColor &&
        !v->_layer.contents && !v->_layer.borderWidth && !v->_layer.shadowOpacity && !v->_layer.shadowPath &&
        !v->_shade && !v->_vfx && ![v->_layer _isim_subsRaw].count && !backing_animated(v));
}

/* Resolve a rectangular backing followed by non-overlapping blur views.
   Leave their sampling rectangles in the original colour space until the
   material pass, including the corners of rounded materials. */
/* Keep the workspace out of the recursive per-view stack frame. */
static __attribute__((noinline)) void resolve_backing(UIView *parent) {
    NSArray<UIView *> *children = parent->_subs;
    if (children.count > backingLimit || UIAccessibilityIsReduceTransparencyEnabled() ||
        UIAccessibilityIsDarkerSystemColorsEnabled()) return;
    UITraitCollection *traits = isim_ui_current_traits();
    if (traits.displayGamut != UIDisplayGamutP3 || traits.accessibilityContrast == UIAccessibilityContrastHigh) return;

    int depth = 0;
    for (UIView *v = parent; v; v = v->_superview)
        if (++depth > backingLimit || !backing_layer(v)) return;
    CGAffineTransform ctm = CGContextGetCTM(isim_cg_current_context());
    if (ctm.b || ctm.c || !ctm.a || !ctm.d || fabs(ctm.a) != fabs(ctm.d)) return;
    struct backing_tile a[backingLimit] = {0};
    int m = 0, n = 0, palette = 0;
    BOOL foreground = NO;
    for (UIView *v in children) {
        if (backing_empty(v)) continue;
        BOOL pane = object_getClass(v) == UIVisualEffectView.class;
        /* Later content cannot affect an earlier blur. A further pane
           could sample that content, so keep declining interleaved groups. */
        if (m && !pane) { foreground = YES; continue; }
        if (foreground || (!pane && object_getClass(v) != UIView.class)) return;
        if (!backing_layer(v) || backing_animated(v) || v->_layer.shadowOpacity > 0 || v->_layer.contents ||
            v->_vc || [v _isim_hasTraitOverrides]) return;
        CGRect r = v->_frame;
        CGAffineTransform xf = v->_transform;
        double alpha = v->_alpha, x[6];
        if (v->_anim) {
            if (anim_presentation(v, AK_FRAME, x)) r = CGRectMake(x[0], x[1], x[2], x[3]);
            if (anim_presentation(v, AK_ALPHA, x)) alpha = fmin(1, x[0]);
            if (anim_presentation(v, AK_TRANSFORM, x)) xf = (CGAffineTransform){ x[0], x[1], x[2], x[3], x[4], x[5] };
        }
        if (alpha != 1 || v->_layer.opacity != 1 || !backing_translation(xf)) return;
        /* A translation preserves even fractional sizes exactly. The blur
           draws at its presented origin using its model bounds size. */
        r = CGRectOffset(r, xf.tx, xf.ty);
        struct backing_tile *s = a + n;
        s->l = r.origin.x; s->t = r.origin.y;
        s->r = s->l + r.size.width; s->b = s->t + r.size.height;
        if (!(s->r > s->l && s->b > s->t && fabs(s->l) + fabs(s->t) + fabs(s->r) + fabs(s->b) < 1e6)) return;
        if (pane) {
            UIVisualEffectView *effect = (UIVisualEffectView *)v;
            if (!palette || v->_backgroundColor || v->_layer.backgroundColor ||
                !CGSizeEqualToSize(r.size, v->_frame.size) ||
                !isim_ui_backdrop_transfer(effect, &s->sigma, s->tone)) return;
            if (!v->_clipsToBounds && effect.contentView.subviews.count) foreground = YES;
            if (!m) m = n;
            for (int k = m; k < n; ++k)
                if (s->l < a[k].r && s->r > a[k].l && s->t < a[k].b && s->b > a[k].t) return;
        } else {
            if (v->_subs.count > backingLimit || !v->_backgroundColor || v->_layer.cornerRadius || v->_cornerConfig ||
                v->_layer.borderWidth) return;
            for (UIView *child in v->_subs) if (!backing_empty(child)) return;
            int type = isim_ui_palette_sample(v->_backgroundColor, s->c);
            if (!type) return;
            s->palette = type == 2;
            palette |= s->palette;
        }
        ++n;
    }
    if (!m) return;
    double x[edgeLimit], y[edgeLimit];
    int nx = backing_edges(a, n, 0, x), ny = backing_edges(a, n, 1, y);
    if (nx <= 0 || ny <= 0 || nx * ny > cellLimit) return;
    /* Bound the whole group's separable convolution, even for large
       offscreen frames. Per x probe, visit the grid and each y probe. */
    double work = 0;
    for (int i = m; i < n; ++i) {
        double cols = 2 + 4 * (a[i].r - a[i].l) / a[i].sigma;
        double rows = 2 + 4 * (a[i].b - a[i].t) / a[i].sigma;
        work += cols * ny * (nx + rows);
    }
    if (work > (1 << 20)) return;
    int *owner = malloc((size_t)nx * ny * sizeof(int));
    if (!owner) return;
    for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i)
        owner[j * nx + i] = backing_owner(a, m, (x[i] + x[i + 1]) * .5, (y[j] + y[j + 1]) * .5);
    double gain = 0;
    for (int i = m; i < n && gain < 1; ++i)
        gain = fmax(gain, backing_gain(a, m, a + i, x, nx, y, ny, owner));
    if (gain > 0) {
        for (int i = 0; i < m; ++i) if (a[i].palette) {
            double original[4];
            memcpy(original, a[i].c, sizeof original);
            isim_ui_resolve_plate(a[i].c, gain);
            a[i].palette = memcmp(original, a[i].c, sizeof original) != 0;
        }
        double sx = fabs(ctm.a), tx = ctm.a < 0 ? -ctm.tx : ctm.tx;
        double sy = fabs(ctm.d), ty = ctm.d < 0 ? -ctm.ty : ctm.ty;
        for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) {
            int src = owner[j * nx + i];
            if (src < 0 || !a[src].palette ||
                backing_owner(a + m, n - m, (x[i] + x[i + 1]) * .5, (y[j] + y[j + 1]) * .5) >= 0) continue;
            /* Do not cover a partly antialiased edge a second time. */
            double l = (ceil(x[i] * sx + tx) - tx) / sx, t = (ceil(y[j] * sy + ty) - ty) / sy;
            double r = (floor(x[i + 1] * sx + tx) - tx) / sx, b = (floor(y[j + 1] * sy + ty) - ty) / sy;
            if (l < r && t < b) isim_gfx_fill_rounded(l, t, r - l, b - t, 0, a[src].c);
        }
    }
    free(owner);
}

static IMP base_drawRect;
- (BOOL)_isim_contentCastsShadow { return NO; }
- (BOOL)_isim_preservesMaterialColors { return NO; }
- (void)_isim_render {
    /* presentation values: model values, or the in-flight value of a running animation */
    CGRect frame = _frame; CGFloat alpha = _alpha; CGAffineTransform xf = _transform;
    double pv[6]; BOOL bgAnim = NO; double bgv[4] = { 0 };
    double radius = _layer.cornerRadius, borderW = _layer.borderWidth, shadowOp = _layer.shadowOpacity, shadowRad = _layer.shadowRadius;
    CGSize shadowOff = _layer.shadowOffset; double borderC[4]; BOOL borderAnim = NO;
    if (_anim) {
        if (anim_presentation(self, AK_RADIUS, pv)) radius = fmax(0, pv[0]);
        if (anim_presentation(self, AK_BORDERW, pv)) borderW = fmax(0, pv[0]);
        if (anim_presentation(self, AK_SHADOWOP, pv)) shadowOp = fmin(1, fmax(0, pv[0]));
        if (anim_presentation(self, AK_SHADOWRAD, pv)) shadowRad = fmax(0, pv[0]);
        if (anim_presentation(self, AK_SHADOWOFF, pv)) shadowOff = CGSizeMake(pv[0], pv[1]);
        if (anim_presentation(self, AK_BORDERCOLOR, borderC)) borderAnim = YES;
        if (anim_presentation(self, AK_FRAME, pv)) frame = CGRectMake(pv[0], pv[1], fmax(0, pv[2]), fmax(0, pv[3]));
        if (anim_presentation(self, AK_ALPHA, pv)) alpha = fmin(1, fmax(0, pv[0]));
        if (anim_presentation(self, AK_TRANSFORM, pv)) xf = (CGAffineTransform){ pv[0], pv[1], pv[2], pv[3], pv[4], pv[5] };
        if (anim_presentation(self, AK_BG, bgv)) bgAnim = YES;
    }
    /* Core Animation on the view's layer: CA animations, 3D transforms (CoreAnimation.m) */
    double caOpacity = _layer.opacity; CATransform3D t3d; BOOL has3d = NO;
    isim_ca_view_values(_layer, &frame, &xf, &caOpacity, &radius, &borderW, borderC, &borderAnim, bgv, &bgAnim, &shadowOp, &shadowRad, &shadowOff, &t3d, &has3d);
    BOOL flatRoot = isim_ca_flat_view == self;
    if (flatRoot) { frame.origin = CGPointZero; xf = CGAffineTransformIdentity; has3d = NO; isim_ca_flat_view = nil; }
    {   /* motion effects (parallax): added to the presentation (UIMotionEffect.m) */
        extern BOOL isim_ui_motion_effect_values(UIView *, CGPoint *, CGSize *, CGFloat *);
        CGPoint dc = CGPointZero; CGSize ds = CGSizeZero; CGFloat da = 0;
        if (isim_ui_motion_effect_values(self, &dc, &ds, &da)) {
            frame.origin.x += dc.x; frame.origin.y += dc.y; shadowOff.width += ds.width; shadowOff.height += ds.height;
            alpha = fmin(1, fmax(0, alpha + da));
        }
    }
    if (_hidden || alpha <= 0.01 || _layer.hidden) return;
    if (has3d) { isim_ca_render_view_3d(self, frame, t3d); return; }
    CGSize sz = frame.size;
    isim_gfx_save();
    isim_gfx_translate(frame.origin.x, frame.origin.y);
    if (!CGAffineTransformIsIdentity(xf)) {      /* about the anchor point (the center by default), like UIKit */
        CGPoint an = view_anchor(self);
        isim_gfx_translate(an.x * sz.width, an.y * sz.height);
        isim_gfx_concat(xf.a, xf.b, xf.c, xf.d, xf.tx, xf.ty);
        isim_gfx_translate(-an.x * sz.width, -an.y * sz.height);
    }
    /* A layer snapshot starts here, skipping the ancestors that normally push inherited traits. */
    BOOL pushedStyle = flatRoot || _vc || [self _isim_hasTraitOverrides] || !_superview;
    BOOL wasRTL = isim_ui_drawing_rtl;
    isim_ui_drawing_rtl = [self _isim_isRTL];
    BOOL wasComposite = display.composite;
    if (display.active && !wasComposite)
        display.composite = [self isKindOfClass:UIScrollView.class] || [self isKindOfClass:UIControl.class];
    if (pushedStyle) isim_ui_push_traits(self.traitCollection);
    double a = alpha * caOpacity;
    CALayer *maskLayer = _layer.mask;
    /* Keep the configured effect even when this frame has intrinsic
       colours. Draw callbacks can change it for the next frame. */
    double values[32];
    const double *effect = NULL;
    if (_vfx && !(_vfx[29] == 2 && [self _isim_preservesMaterialColors])) {
        memcpy(values, _vfx, sizeof values);
        effect = values;
    }
    BOOL group = a < 0.999 || maskLayer || effect;
    if (_shade) isim_gfx_push_group();               /* a SwiftUI shader runs on everything below, last */
    BOOL vibrantLabel = NO;
    if (effect && effect[29] == 2) {
        /* A label can draw a whole line even in a shorter frame. Leave
           room for its ink, subject to the view's and its parent's clips. */
        double pad = fmax(1, fmin(sz.width, sz.height));
        vibrantLabel = [self isKindOfClass:[UILabel class]];
        if (vibrantLabel) pad = fmax(pad, ((UILabel *)self).font.lineHeight);
        isim_gfx_clip_rounded(-pad, -pad, sz.width + 2 * pad, sz.height + 2 * pad, 0);
    }
    if (effect) isim_gfx_push_group();                 /* the effects apply to the masked content */
    if (group && (!effect || maskLayer)) isim_gfx_push_group();
    BOOL caTransition = isim_ca_view_transition_begin(_layer, sz);
    double bg[4];
    if (bgAnim) memcpy(bg, bgv, sizeof bg);
    else if (_backgroundColor) isim_ui_paint_rgba(_backgroundColor, bg);
    else if (_layer.backgroundColor) cg_rgba(_layer.backgroundColor, bg);
    else bg[3] = 0;
    /* drop shadow of the shadow path or the background shape, Gaussian-blurred (CoreAnimation.m) */
    double cr[4]; BOOL corners = [self _isim_cornerRadii:cr size:sz radius:radius];   /* per-corner radii */
    if (!corners && _cornerConfig) radius = cr[0];                /* a uniform corner configuration */
    int curve = ca_begin_corner_curve(_layer);            /* the background, clip and border follow layer.cornerCurve */
    if ((bg[3] > 0 || _layer.shadowPath) && shadowOp > 0 && _layer.shadowColor) {
        if (corners) isim_ca_view_shadow_corners(_layer, sz, cr, shadowOp, shadowRad, shadowOff);
        else isim_ca_view_shadow(_layer, sz, radius, shadowOp, shadowRad, shadowOff);
    }
    if (bg[3] > 0) {
        if (corners) { ca_corners_path(CGRectMake(0, 0, sz.width, sz.height), cr); isim_path_fill(bg); }
        else isim_gfx_fill_rounded(0, 0, sz.width, sz.height, radius, bg);
    }
    extern UIImage *isim_ui_pattern_image(UIColor *c);         /* a pattern colour's image, tiled (UIColorExtras.m) */
    UIImage *pattern = !bgAnim && _backgroundColor ? isim_ui_pattern_image(_backgroundColor) : nil;
    if (pattern) {
        isim_gfx_save();
        if (corners) { ca_corners_path(CGRectMake(0, 0, sz.width, sz.height), cr); isim_gfx_clip_path(); }
        else isim_gfx_clip_rounded(0, 0, sz.width, sz.height, radius);
        [pattern drawAsPatternInRect:CGRectMake(0, 0, sz.width, sz.height)];
        isim_gfx_restore();
    }
    BOOL clip = _clipsToBounds || _layer.masksToBounds, floats = clip && [self _isim_contentCastsShadow];
    extern int isim_gfx_vibrant_text(int);
    int priorInk = vibrantLabel ? isim_gfx_vibrant_text(1) : 0;
    if (floats) [self _isim_drawContent];     /* glass has the view's shape already; its shadow falls outside it */
    if (clip) {
        isim_gfx_save();
        if (corners) { ca_corners_path(CGRectMake(0, 0, sz.width, sz.height), cr); isim_gfx_clip_path(); }
        else isim_gfx_clip_rounded(0, 0, sz.width, sz.height, radius);
    }
    ca_end_corner_curve(curve);
    if (!floats) [self _isim_drawContent];
    if (vibrantLabel) isim_gfx_vibrant_text(priorInk);
    [_layer _isim_renderLayerContents];      /* drawInContext: overrides (AVPlayerLayer) and sublayers */
    if (!base_drawRect) base_drawRect = class_getMethodImplementation([UIView class], @selector(drawRect:));
    if (class_getMethodImplementation(object_getClass(self), @selector(drawRect:)) != base_drawRect && ![self _isim_skipsDrawRect]) {
        isim_gfx_save(); CGContextSaveGState(isim_cg_current_context());
        [self drawRect:self.bounds];
        CGContextRestoreGState(isim_cg_current_context()); isim_gfx_restore();
    }
    isim_gfx_translate(-_boundsOrigin.x, -_boundsOrigin.y);
    /* Inherit the actual drawing conditions. An ancestor's animation can
       leave this subtree on exactly the same opaque, rectangular surface. */
    BOOL wasIsolated = display.isolated;
    display.isolated = wasIsolated || group || a != 1 || _shade || caTransition ||
        (clip && (radius || corners)) || !backing_translation(xf);
    Class backdrop = display.active && !display.composite && !display.isolated &&
        _subs.count > 1 && _subs.count <= backingLimit ? UIVisualEffectView.class : Nil;
    for (UIView *s in _subs) {
        if (backdrop && object_getClass(s) == backdrop && !s->_hidden && !s->_layer.hidden) {
            if (display.context == isim_cg_current_context() && !isim_gfx_offscreen_depth()) resolve_backing(self);
            backdrop = Nil;
        }
        [s _isim_render];
    }
    display.isolated = wasIsolated;
    [self _isim_drawOverlay];
    if (clip) isim_gfx_restore();
    if (borderW > 0 && (_layer.borderColor || borderAnim)) {
        curve = ca_begin_corner_curve(_layer);
        double bc[4]; if (borderAnim) memcpy(bc, borderC, sizeof bc); else cg_rgba(_layer.borderColor, bc);
        if (corners) {
            double in[4]; for (int i = 0; i < 4; i++) in[i] = fmax(0, cr[i] - borderW / 2);
            ca_corners_path(CGRectMake(borderW / 2, borderW / 2, sz.width - borderW, sz.height - borderW), in); isim_path_stroke(borderW, bc);
        } else isim_gfx_stroke_rounded(0, 0, sz.width, sz.height, radius, borderW, bc);        /* inside the edge */
        ca_end_corner_curve(curve);
    }
    if (caTransition) isim_ca_view_transition_end(_layer, sz);
    if (group && maskLayer) { isim_gfx_push_group(); isim_gfx_save(); isim_ca_render_mask(maskLayer); isim_gfx_restore(); isim_gfx_pop_group_masked(effect ? 1 : a); }
    else if (group && !effect) isim_gfx_pop_group(a);
    if (effect) isim_gfx_pop_group_filtered(effect, a, 0, 0, sz.width, sz.height);
    if (_shade) isim_gfx_pop_group_shaded(_shade, (__bridge void *)_shadeContext, _shadeMargin, 1, 0, 0, sz.width, sz.height);
    if (pushedStyle) isim_ui_pop_traits();
    display.composite = wasComposite;
    isim_ui_drawing_rtl = wasRTL;
    isim_gfx_restore();
}

/* ---- animation ---- */
+ (void)animateWithDuration:(NSTimeInterval)d animations:(void (^)(void))a { [self animateWithDuration:d delay:0 options:0 animations:a completion:nil]; }
+ (void)animateWithDuration:(NSTimeInterval)d animations:(void (^)(void))a completion:(void (^)(BOOL))c { [self animateWithDuration:d delay:0 options:0 animations:a completion:c]; }
/* iOS 26 flushUpdates: pending trait, property and layout updates are applied before the animations (without
   animation) and after them (animated) */
void isim_ui_flush_updates(void) {
    NSArray *ws = UIApplication.sharedApplication.windows;
    isim_ui_layout_roots(ws);
    for (UIWindow *w in ws) [w _isim_layoutPass];
}
void (^isim_ui_flushing_block(void (^a)(void)))(void) {
    isim_ui_without_animation(^{ isim_ui_flush_updates(); });
    return ^{ if (a) a(); isim_ui_flush_updates(); };
}
+ (void)animateWithDuration:(NSTimeInterval)d delay:(NSTimeInterval)delay usingSpringWithDamping:(CGFloat)damp initialSpringVelocity:(CGFloat)v options:(UIViewAnimationOptions)o animations:(void (^)(void))a completion:(void (^)(BOOL))c {
    isim_ui_animate(d, delay, o, 1, damp, v, (o & UIViewAnimationOptionFlushUpdates) ? isim_ui_flushing_block(a) : a, c);
}
+ (void)animateWithDuration:(NSTimeInterval)d delay:(NSTimeInterval)delay options:(UIViewAnimationOptions)o animations:(void (^)(void))a completion:(void (^)(BOOL))c {
    isim_ui_animate(d, delay, o, 0, 0, 0, (o & UIViewAnimationOptionFlushUpdates) ? isim_ui_flushing_block(a) : a, c);
}
/* iOS 17: spring by perceptual duration and bounce (0 = critically damped) */
+ (void)animateWithSpringDuration:(NSTimeInterval)d bounce:(CGFloat)bounce initialSpringVelocity:(CGFloat)v delay:(NSTimeInterval)delay options:(UIViewAnimationOptions)o animations:(void (^)(void))a completion:(void (^)(BOOL))c {
    isim_ui_animate(d * 1.6, delay, o, 1, bounce >= 0 ? 1 - bounce : 1 / (1 + bounce), v, (o & UIViewAnimationOptionFlushUpdates) ? isim_ui_flushing_block(a) : a, c);
}
+ (void)transitionWithView:(UIView *)view duration:(NSTimeInterval)d options:(UIViewAnimationOptions)o animations:(void (^)(void))a completion:(void (^)(BOOL))c {
    extern void isim_ui_transition_with_view(UIView *, double, UIViewAnimationOptions, void (^)(void), void (^)(BOOL));
    isim_ui_transition_with_view(view, d, o, a, c);       /* UIAnimation.m */
}
+ (void)_isim_animateWithDuration:(NSTimeInterval)d delay:(NSTimeInterval)delay curve:(NSInteger)curve controlPoints:(CGRect)cp damping:(CGFloat)damping
                     velocity:(CGFloat)velocity plays:(NSInteger)plays autoreverse:(BOOL)ar animations:(void (^)(void))a completion:(void (^)(BOOL))c {
    extern void isim_ui_animate_with_curve(double, double, int, const double *, double, double, int, BOOL, void (^)(void), void (^)(BOOL));
    double bz[4] = { cp.origin.x, cp.origin.y, cp.size.width, cp.size.height };
    isim_ui_animate_with_curve(d, delay, (int)curve, bz, damping, velocity, (int)plays, ar, a, c);
}
+ (NSInteger)_isim_registerTimingSamples:(const double *)samples count:(NSInteger)count {
    extern int isim_ui_register_timing_samples(const double *, int);
    return isim_ui_register_timing_samples(samples, (int)count);
}
+ (void)performWithoutAnimation:(void (^)(void))a { isim_ui_without_animation(a); }
+ (void)setAnimationsEnabled:(BOOL)e { isim_ui_set_animations_enabled(e); }
+ (BOOL)areAnimationsEnabled { return isim_ui_animations_enabled(); }
+ (NSTimeInterval)inheritedAnimationDuration { return isim_ui_inherited_duration(); }
@end


/* ================= view animations =================
 * Core Animation-style: inside an animation block, setting frame/center/bounds, alpha, transform,
 * backgroundColor or the layer's cornerRadius/border/shadow changes the model value at once and records a
 * track from the current presentation value to the new one. Each frame the tracks are evaluated (timing
 * curve, custom cubic Bézier or spring; delay, repeat, autoreverse) and rendering uses the in-flight values.
 * A block's completion runs when its tracks end.
 *
 * Keyframe animations (UIView.animateKeyframes) give a track further segments on the same clock; the
 * overall timing curve warps the whole keyframe timeline.
 *
 * Timelines (UIViewPropertyAnimator, interactive view-controller transitions): tracks captured for a
 * timeline read its virtual clock, which can be paused, scrubbed, reversed or run at another speed; they
 * stay until the timeline finishes at its end, its start (model values go back) or the current position. */
#define KF_MAX 16
typedef struct {
    BOOL active; int n;
    double from[6], to[6], cur[6];
    double start, dur;                      /* first segment (real or timeline time) */
    int curve;                              /* 0 ease in-out, 1 ease in, 2 ease out, 3 linear, 4 spring, 5 cubic Bézier */
    double bz[4];
    double damping, velocity;
    BOOL repeat, autoreverse;
    int plays;                              /* > 0: a finite number of plays (SwiftUI repeatCount) */
    BOOL keyframed, discrete;               /* keyframes: extra segments, and the whole timeline's span */
    int nkf; double kfStart[KF_MAX], kfDur[KF_MAX], kfTo[KF_MAX][6];
    double kfBase, kfTotal;
    __unsafe_unretained id group;
} anim_track;
struct anim_state { anim_track t[AK_COUNT]; };

@interface __IsimTimeline : NSObject {
@public
    double v0, t0, speed, duration;         /* virtual time = v0 + (now - t0) * speed (frozen at v0 while paused) */
    BOOL paused, autoFinish, done;
    void (^onFinish)(int position);         /* 0 end, 1 start */
    NSMutableArray *groups;                 /* groups without tracks: complete with the timeline */
    NSMutableArray *stopped;                /* tracks removed by a "current" finish: [view, key, from, to] */
}
@end
@implementation __IsimTimeline @end
static double tl_now(__IsimTimeline *tl) { return tl->paused ? tl->v0 : tl->v0 + (isim_time() - tl->t0) * tl->speed; }
static NSMutableArray<__IsimTimeline *> *timelines;    /* running timelines watched for their end */
static __IsimTimeline *capture_tl;                     /* isim_ui_timeline_capture_begin: plain animations join it */

@interface __IsimAnimationGroup : NSObject { @public void (^completion)(BOOL); int pending; BOOL closed, interrupted; __IsimTimeline *timeline; }
@end
@implementation __IsimAnimationGroup
@end

typedef struct anim_ctx {
    double duration, delay; int curve; double bz[4]; double damping, velocity; BOOL repeat, autoreverse;
    BOOL keyframe, discrete; double kfBase, kfTotal;      /* inside animateKeyframes: delay/duration are relative to kfBase */
    __unsafe_unretained __IsimAnimationGroup *group; struct anim_ctx *prev;
    int plays;
} anim_ctx;
static anim_ctx *cur_ctx;
static int suppress_depth;
static BOOL animations_enabled = YES;
/* ISIM_ANIMATIONS=0 (tests): UIView animations apply at once, like +setAnimationsEnabled:NO; Core Animation and
   SwiftUI animations finish immediately too (CoreAnimation.m, SwiftUI Animatable.swift) */
__attribute__((constructor)) static void isim_animations_env(void) { const char *e = getenv("ISIM_ANIMATIONS"); if (e && !strcmp(e, "0")) animations_enabled = NO; }
static NSMutableArray<UIView *> *animating;          /* views with active tracks (kept alive while animating, like CA) */
static NSMutableSet *live_groups;

static BOOL anim_capturing(void) { return cur_ctx && !suppress_depth && animations_enabled; }

static void group_done(__IsimAnimationGroup *g, BOOL finished) {
    if (!g) return;
    if (!finished) g->interrupted = YES;
    if (!g->closed || g->pending > 0) return;
    finished = !g->interrupted;
    void (^c)(BOOL) = g->completion; g->completion = nil;
    [live_groups removeObject:g];
    if (c) dispatch_async(dispatch_get_main_queue(), ^{ c(finished); });
}
static double ctx_clock(anim_ctx *c) { return c->group && c->group->timeline ? tl_now(c->group->timeline) : isim_time(); }

static void anim_set(UIView *v, int key, const double *model_old, const double *model_new, int n) {
    anim_ctx *c = cur_ctx;
    if (!v->_anim) v->_anim = calloc(1, sizeof *v->_anim);
    anim_track *t = &v->_anim->t[key];
    if (c->keyframe && t->active && t->keyframed && t->group == c->group && t->nkf < KF_MAX) {   /* a later keyframe of the same property */
        int i = t->nkf++;
        t->kfStart[i] = c->kfBase + c->delay; t->kfDur[i] = fmax(c->duration, 1e-4);
        memcpy(t->kfTo[i], model_new, sizeof(double) * (size_t)n);
        isim_ui_set_needs_display();
        return;
    }
    double from[6];
    if (t->active) {                                           /* retarget from where it is now (additive-like) */
        memcpy(from, t->cur, sizeof from);
        __IsimAnimationGroup *old = t->group;
        t->active = NO;
        /* Repeated writes inside one animation change its destination.
           A nested animation that takes a track interrupts the outer one,
           even while the outer block is still collecting changes. */
        if (old) { old->pending--; if (old != c->group) group_done(old, NO); }
    } else memcpy(from, model_old, sizeof(double) * (size_t)n);
    t->n = n;
    memcpy(t->from, from, sizeof(double) * (size_t)n);
    memcpy(t->to, model_new, sizeof(double) * (size_t)n);
    memcpy(t->cur, from, sizeof(double) * (size_t)n);
    t->keyframed = c->keyframe; t->discrete = c->discrete; t->nkf = 0;
    t->kfBase = c->kfBase; t->kfTotal = fmax(c->kfTotal, 1e-4);
    t->start = (c->keyframe ? c->kfBase : ctx_clock(c)) + c->delay;
    t->dur = c->duration > 0 ? c->duration : 0.0001;
    t->curve = c->curve; memcpy(t->bz, c->bz, sizeof t->bz); t->damping = c->damping; t->velocity = c->velocity;
    t->repeat = c->repeat; t->autoreverse = c->autoreverse; t->plays = c->plays;
    t->group = c->group;
    t->active = YES;
    if (c->group) c->group->pending++;
    if (!animating) animating = [NSMutableArray array];
    if ([animating indexOfObjectIdenticalTo:v] == NSNotFound) [animating addObject:v];
    isim_ui_set_needs_display();
}

static BOOL anim_presentation(UIView *v, int key, double *out) {
    if (!v->_anim || !v->_anim->t[key].active) return NO;
    memcpy(out, v->_anim->t[key].cur, sizeof(double) * (size_t)v->_anim->t[key].n);
    return YES;
}

/* cubic bezier timing (x(t) -> y) for the standard UIKit curves */
static double bezier(double x1, double y1, double x2, double y2, double x) {
    double t = x;
    for (int i = 0; i < 8; i++) {
        double cx = 3 * x1, bx = 3 * (x2 - x1) - cx, ax = 1 - cx - bx;
        double fx = ((ax * t + bx) * t + cx) * t - x, d = (3 * ax * t + 2 * bx) * t + cx;
        if (fabs(fx) < 1e-6 || fabs(d) < 1e-6) break;
        t -= fx / d;
    }
    t = fmin(1, fmax(0, t));
    double cy = 3 * y1, by = 3 * (y2 - y1) - cy, ay = 1 - cy - by;
    return ((ay * t + by) * t + cy) * t;
}
/* damped spring settling within `dur`; returns progress (may overshoot 1) */
static double spring(double zeta, double v0, double dur, double t) {
    if (zeta <= 0.01) zeta = 0.01;
    if (t >= dur) return 1;
    if (zeta < 1) {
        double w0 = 6.9 / (zeta * dur), wd = w0 * sqrt(1 - zeta * zeta);
        double e = exp(-zeta * w0 * t);
        return 1 - e * (cos(wd * t) + (zeta * w0 - v0) / wd * sin(wd * t));
    }
    double w0 = 9.2 / dur, e = exp(-w0 * t);
    return 1 - e * (1 + (w0 - v0) * t);
}
/* sampled timing curves (SwiftUI's CustomAnimation): progress at 64 evenly spaced times, kept in a ring of tables
   (a track names its table in bz[0]) */
#define SAMPLED_N 64
#define SAMPLED_TABLES 256
static double sampled_tables[SAMPLED_TABLES][SAMPLED_N + 1];
static int sampled_next;
int isim_ui_register_timing_samples(const double *samples, int n) {
    int id = sampled_next++ % SAMPLED_TABLES;
    for (int i = 0; i <= SAMPLED_N; i++) {
        double x = (double)i / SAMPLED_N * (n - 1);
        int a = (int)floor(x), b = a + 1 < n ? a + 1 : n - 1;
        sampled_tables[id][i] = n > 0 ? samples[a] + (samples[b] - samples[a]) * (x - a) : 1;
    }
    return id;
}
static double sampled(int id, double x) {
    if (id < 0 || id >= SAMPLED_TABLES) return x;
    if (x <= 0) return sampled_tables[id][0];
    if (x >= 1) return sampled_tables[id][SAMPLED_N];
    double f = x * SAMPLED_N; int a = (int)f;
    return sampled_tables[id][a] + (sampled_tables[id][a + 1] - sampled_tables[id][a]) * (f - a);
}
static double curve_at(int curve, const double *bz, double damping, double velocity, double dur, double x) {
    switch (curve) {
    case 6: return sampled((int)bz[0], x);
    case 1: return bezier(0.42, 0, 1, 1, x);
    case 2: return bezier(0, 0, 0.58, 1, x);
    case 3: return x;
    case 4: return spring(damping, velocity, dur, x * dur);
    case 5: return bezier(bz[0], bz[1], bz[2], bz[3], x);
    default: return bezier(0.42, 0, 0.58, 1, x);
    }
}
static double timing(const anim_track *t, double x, double elapsed) {
    return t->curve == 4 ? spring(t->damping, t->velocity, t->dur, elapsed) : curve_at(t->curve, t->bz, 0, 0, t->dur, x);
}
static void lerp(anim_track *t, const double *a, const double *b, double p) {
    /* The six-component track is an affine transform. Interpolating a rotation entry by entry
       shrinks a half-turn to zero at halfway. Share the layer animation's decomposition, keeping
       the cheap linear path for translations, axis-aligned scaling and singular endpoints. */
    if (t->n == 6 && p != 0 && p != 1 && (a[1] || b[1] || a[0] < 0 || b[0] < 0) &&
        a[0] * a[3] > a[1] * a[2] && b[0] * b[3] > b[1] * b[2]) {
        ca_val av = { CAV_T3D, 16 }, bv = { CAV_T3D, 16 }, value;
        CATransform3D from = CATransform3DMakeAffineTransform((CGAffineTransform){a[0], a[1], a[2], a[3], a[4], a[5]});
        CATransform3D to = CATransform3DMakeAffineTransform((CGAffineTransform){b[0], b[1], b[2], b[3], b[4], b[5]});
        memcpy(av.v, &from, sizeof from); memcpy(bv.v, &to, sizeof to);
        ca_val_lerp(&av, &bv, p, &value);
        memcpy(&from, value.v, sizeof from);
        CGAffineTransform result = CATransform3DGetAffineTransform(from);
        memcpy(t->cur, &result, sizeof result);
        return;
    }
    for (int i = 0; i < t->n; i++) t->cur[i] = a[i] + (b[i] - a[i]) * p;
}

/* keyframed track at clock time `now` (segments linear, or discrete jumps); YES once past its end */
static BOOL kf_eval(anim_track *t, double now) {
    double x = (now - t->kfBase) / t->kfTotal;
    BOOL done = x >= 1;
    double w = x <= 0 ? x : x >= 1 ? 1 : curve_at(t->curve, t->bz, t->damping, t->velocity, t->kfTotal, x);
    double tt = t->kfBase + w * t->kfTotal;
    const double *prev = t->from;
    double s = t->start, d = t->dur; const double *to = t->to;
    for (int i = -1; i < t->nkf; i++) {
        if (i >= 0) { prev = i == 0 ? t->to : t->kfTo[i - 1]; s = t->kfStart[i]; d = t->kfDur[i]; to = t->kfTo[i]; }
        if (tt < s) { lerp(t, prev, prev, 0); return done; }
        if (tt < s + d) { lerp(t, prev, to, t->discrete ? 0 : (tt - s) / d); if (t->discrete) lerp(t, to, to, 0); return done; }
    }
    lerp(t, to, to, 0);
    return done;
}

/* A scrubbable track follows its timeline's clock, including when it stops between display ticks. */
static void timeline_eval(anim_track *t, double now) {
    if (t->keyframed) { kf_eval(t, now); return; }
    double el = fmin(t->dur, fmax(0, now - t->start));
    lerp(t, t->from, t->to, el <= 0 ? 0 : el >= t->dur ? 1 : timing(t, el / t->dur, el));
}
static BOOL timeline_running(__IsimTimeline *tl) { return tl && !tl->paused && !tl->done; }
static void timeline_finish(__IsimTimeline *tl, int position);

/* evaluates every running track; returns YES while any animation is running */
BOOL isim_ui_animations_tick(void) {
    /* timelines that reached their end (or their start, reversed) finish themselves */
    for (__IsimTimeline *tl in [timelines copy]) {
        if (tl->done || tl->paused || !tl->autoFinish) continue;
        double v = tl_now(tl);
        if (tl->speed > 0 && v >= tl->duration) { tl->paused = YES; tl->v0 = tl->duration; timeline_finish(tl, 0); }
        else if (tl->speed < 0 && v <= 0) { tl->paused = YES; tl->v0 = 0; timeline_finish(tl, 1); }
    }
    if (!animating.count) { for (__IsimTimeline *tl in timelines) if (timeline_running(tl)) return YES; return NO; }
    double real = isim_time();
    BOOL any = NO;
    for (UIView *v in [animating copy]) {
        BOOL viewActive = NO;
        for (int k = 0; k < AK_COUNT; k++) {
            anim_track *t = &v->_anim->t[k];
            if (!t->active) continue;
            __IsimTimeline *tl = t->group ? ((__IsimAnimationGroup *)t->group)->timeline : nil;
            double now = tl ? tl_now(tl) : real;
            BOOL done = NO;
            if (tl) timeline_eval(t, now);
            else if (t->keyframed) done = kf_eval(t, now);
            else {
                double el = now - t->start;
                if (el < 0) { viewActive = YES; continue; }          /* delayed: still at its start value */
                double cycle = t->dur, p, x;
                if (t->plays > 0) {                                  /* n plays; with autoreverse every other one backwards */
                    if (el >= t->plays * cycle) { done = YES; p = 1; }
                    else {
                        int k = (int)(el / cycle); double le = el - k * cycle;
                        p = timing(t, le / cycle, le);
                        if (t->autoreverse && (k & 1)) p = 1 - p;
                    }
                } else if (t->repeat) {
                    double period = t->autoreverse ? 2 * cycle : cycle, ph = fmod(el, period);
                    BOOL back = t->autoreverse && ph >= cycle;
                    double le = back ? ph - cycle : ph;
                    x = le / cycle; p = timing(t, x, le); if (back) p = 1 - p;
                } else if (t->autoreverse) {
                    if (el >= 2 * cycle) { done = YES; p = 1; }
                    else { BOOL back = el >= cycle; double le = back ? el - cycle : el; p = timing(t, le / cycle, le); if (back) p = 1 - p; }
                } else if (el >= cycle) { done = YES; p = 1; }
                else { x = el / cycle; p = timing(t, x, el); }
                lerp(t, t->from, t->to, p);
            }
            if (done) {
                t->active = NO;
                __IsimAnimationGroup *g = t->group; t->group = nil;
                if (g) { g->pending--; group_done(g, YES); }
            } else {
                viewActive = YES;
                if (!tl || timeline_running(tl)) any = YES;
            }
        }
        if (!viewActive) [animating removeObjectIdenticalTo:v];
    }
    /* Paused tracks stay attached for scrubbing. Changing their clock requests a frame itself. */
    if (any) isim_ui_set_needs_display();
    for (__IsimTimeline *tl in timelines) if (timeline_running(tl)) any = YES;
    return any;
}
BOOL isim_ui_animations_running(void) {
    for (UIView *v in animating)
        for (int k = 0; k < AK_COUNT; k++) {
            anim_track *t = &v->_anim->t[k];
            if (t->active && (!t->group || !((__IsimAnimationGroup *)t->group)->timeline || timeline_running(((__IsimAnimationGroup *)t->group)->timeline))) return YES;
        }
    for (__IsimTimeline *tl in timelines) if (timeline_running(tl)) return YES;
    return NO;
}

static void animate_ctx(anim_ctx ctx, void (^animations)(void), void (^completion)(BOOL), __IsimTimeline *tl) {
    __IsimAnimationGroup *g = [__IsimAnimationGroup new];
    g->completion = completion; g->timeline = tl;
    if (!live_groups) live_groups = [NSMutableSet set];
    [live_groups addObject:g];
    ctx.group = g; ctx.prev = cur_ctx;
    cur_ctx = &ctx;
    if (animations) animations();
    cur_ctx = ctx.prev;
    g->closed = YES;
    if (g->pending == 0) {                                   /* nothing animatable changed */
        if (tl) { if (!tl->groups) tl->groups = [NSMutableArray array]; [tl->groups addObject:g]; return; }   /* completes with the timeline */
        void (^c)(BOOL) = g->completion; g->completion = nil; [live_groups removeObject:g];
        double wait = ctx.keyframe ? ctx.kfBase + ctx.kfTotal - isim_time() : ctx.delay;
        BOOL completed = !g->interrupted;
        if (c) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(fmax(0, wait) * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ c(completed); });
    }
}
void isim_ui_animate(double duration, double delay, UIViewAnimationOptions o, int springy, double damping, double velocity,
                     void (^animations)(void), void (^completion)(BOOL)) {
    anim_ctx ctx = { duration, delay, springy ? 4 : (int)((o >> 16) & 3), { 0 }, damping, velocity, (o & (1 << 3)) != 0, (o & (1 << 4)) != 0 };
    animate_ctx(ctx, animations, completion, capture_tl);
}
void isim_ui_animate_with_curve(double duration, double delay, int curve, const double *bz, double damping, double velocity, int plays, BOOL autoreverse,
                                void (^animations)(void), void (^completion)(BOOL)) {
    anim_ctx ctx = { duration, delay, curve, { bz[0], bz[1], bz[2], bz[3] }, damping, velocity, plays < 0, autoreverse };
    ctx.plays = plays > 1 ? plays : 0;
    if (plays == 1) ctx.autoreverse = NO;
    animate_ctx(ctx, animations, completion, capture_tl);
}
void isim_ui_without_animation(void (^block)(void)) { suppress_depth++; if (block) block(); suppress_depth--; }
void isim_ui_set_animations_enabled(BOOL e) { animations_enabled = e; }
BOOL isim_ui_animations_enabled(void) { return animations_enabled; }
double isim_ui_inherited_duration(void) { return anim_capturing() ? (cur_ctx->keyframe ? cur_ctx->kfTotal : cur_ctx->duration) : 0; }

/* ---- keyframes ---- */
void isim_ui_animate_keyframes(double duration, double delay, NSUInteger options, void (^animations)(void), void (^completion)(BOOL)) {
    int mode = (int)((options >> 10) & 7);                   /* calculation mode: 1 discrete; linear/paced/cubic are linear here */
    anim_ctx ctx = { duration, 0, (int)((options >> 16) & 3), { 0 }, 0, 0, NO, NO, YES, mode == 1, (capture_tl ? tl_now(capture_tl) : isim_time()) + delay, fmax(duration, 1e-4) };
    animate_ctx(ctx, animations, completion, capture_tl);
}
void isim_ui_add_keyframe(double relStart, double relDuration, void (^animations)(void)) {
    anim_ctx *c = cur_ctx;
    if (!c || !c->keyframe) { if (animations) animations(); return; }     /* outside animateKeyframes: applies at once */
    anim_ctx k = *c;
    k.delay = fmax(0, relStart) * c->kfTotal; k.duration = fmax(0, relDuration) * c->kfTotal;
    k.prev = c;
    cur_ctx = &k;
    if (animations) animations();
    cur_ctx = c;
}

/* ---- timelines (UIViewPropertyAnimator, interactive transitions) ---- */
id isim_ui_timeline_create(double duration, void (^onFinish)(int position)) {
    __IsimTimeline *tl = [__IsimTimeline new];
    tl->duration = fmax(duration, 1e-4); tl->speed = 1; tl->paused = YES; tl->autoFinish = YES; tl->onFinish = [onFinish copy];
    if (!timelines) timelines = [NSMutableArray array];
    [timelines addObject:tl];
    return tl;
}
double isim_ui_timeline_time(id o) { return tl_now(o); }
void isim_ui_timeline_capture_begin(id o) { capture_tl = o; }
void isim_ui_timeline_capture_end(void) { capture_tl = nil; }
double isim_ui_timeline_duration(id o) { return ((__IsimTimeline *)o)->duration; }
void isim_ui_timeline_set(id o, double time, BOOL paused, double speed) {
    __IsimTimeline *tl = o;
    tl->v0 = time; tl->t0 = isim_time(); tl->paused = paused; tl->speed = speed;
    if (!tl->done && [timelines indexOfObjectIdenticalTo:tl] == NSNotFound) [timelines addObject:tl];
    isim_ui_set_needs_display();
}
void isim_ui_timeline_set_duration(id o, double duration) { ((__IsimTimeline *)o)->duration = fmax(duration, 1e-4); }
void isim_ui_timeline_set_autofinish(id o, BOOL a) { ((__IsimTimeline *)o)->autoFinish = a; }
/* curve: 0 ease in-out, 1 ease in, 2 ease out, 3 linear, 4 spring (damping ratio, velocity), 5 cubic Bézier (bz) */
void isim_ui_timeline_capture(id o, double duration, double delay, int curve, const double *bz, double damping, double velocity, void (^animations)(void), void (^completion)(BOOL)) {
    anim_ctx ctx = { duration, delay, curve, { 0 }, damping, velocity };
    if (bz) memcpy(ctx.bz, bz, sizeof ctx.bz);
    animate_ctx(ctx, animations, completion, o);
}
static void anim_apply_model(UIView *v, int key, const double *x) {
    suppress_depth++;
    switch (key) {
    case AK_FRAME: v.frame = CGRectMake(x[0], x[1], x[2], x[3]); break;
    case AK_ALPHA: v.alpha = x[0]; break;
    case AK_TRANSFORM: v.transform = (CGAffineTransform){ x[0], x[1], x[2], x[3], x[4], x[5] }; break;
    case AK_BG: v.backgroundColor = x[3] > 0 ? [UIColor colorWithRed:x[0] green:x[1] blue:x[2] alpha:x[3]] : v.backgroundColor ? [UIColor colorWithRed:x[0] green:x[1] blue:x[2] alpha:0] : nil; break;
    case AK_RADIUS: v.layer.cornerRadius = x[0]; break;
    case AK_BORDERW: v.layer.borderWidth = x[0]; break;
    case AK_SHADOWOP: v.layer.shadowOpacity = (float)x[0]; break;
    case AK_SHADOWRAD: v.layer.shadowRadius = x[0]; break;
    case AK_SHADOWOFF: v.layer.shadowOffset = CGSizeMake(x[0], x[1]); break;
    case AK_BORDERCOLOR: v.layer.borderColor = [UIColor colorWithRed:x[0] green:x[1] blue:x[2] alpha:x[3]].CGColor; break;
    }
    suppress_depth--;
}
/* position 0: end (model values stay), 1: start (model values go back), 2: current (model = presentation; the
   removed tracks are remembered for isim_ui_timeline_settle) */
static void timeline_finish(__IsimTimeline *tl, int position) {
    if (tl->done) return;
    double now = tl_now(tl);
    tl->done = YES;
    [timelines removeObjectIdenticalTo:tl];
    NSMutableArray *groups = [NSMutableArray array];
    for (UIView *v in [animating copy]) {
        BOOL still = NO;
        for (int k = 0; k < AK_COUNT; k++) {
            anim_track *t = &v->_anim->t[k];
            if (!t->active) continue;
            __IsimAnimationGroup *g = t->group;
            if (g->timeline != tl) { still = YES; continue; }
            if (position == 2) timeline_eval(t, now);
            double from[6], to[6], cur[6]; int n = t->n;
            memcpy(from, t->from, sizeof from); memcpy(cur, t->cur, sizeof cur);
            memcpy(to, t->keyframed && t->nkf ? t->kfTo[t->nkf - 1] : t->to, sizeof to);
            t->active = NO; t->group = nil;
            if (position == 1) anim_apply_model(v, k, from);
            else if (position == 2) {
                anim_apply_model(v, k, cur);
                if (!tl->stopped) tl->stopped = [NSMutableArray array];
                NSMutableArray *a = [NSMutableArray array], *b = [NSMutableArray array];
                for (int i = 0; i < n; i++) { [a addObject:@(from[i])]; [b addObject:@(to[i])]; }
                [tl->stopped addObject:@[v, @(k), a, b]];
            }
            g->pending--;
            if ([groups indexOfObjectIdenticalTo:g] == NSNotFound) [groups addObject:g];
        }
        if (!still) [animating removeObjectIdenticalTo:v];
    }
    for (__IsimAnimationGroup *g in groups) group_done(g, position != 2);
    for (__IsimAnimationGroup *g in tl->groups) { void (^c)(BOOL) = g->completion; g->completion = nil; [live_groups removeObject:g]; if (c) dispatch_async(dispatch_get_main_queue(), ^{ c(position != 2); }); }
    tl->groups = nil;
    void (^f)(int) = tl->onFinish; tl->onFinish = nil;
    if (f && position != 2) f(position);
    isim_ui_set_needs_display();
}
void isim_ui_timeline_finish(id o, int position) { timeline_finish(o, position); }
/* after a "current" finish: put the stopped properties at their start (1) or end (0) values */
void isim_ui_timeline_settle(id o, int position) {
    __IsimTimeline *tl = o;
    for (NSArray *r in tl->stopped) {
        NSArray *vals = position == 1 ? r[2] : r[3];
        double x[6] = { 0 };
        for (NSUInteger i = 0; i < vals.count && i < 6; i++) x[i] = [vals[i] doubleValue];
        anim_apply_model(r[0], [r[1] intValue], x);
    }
    tl->stopped = nil;
}

/* the model value changed without animation while a track runs: keep the motion, relative to the new value */
static void anim_rebase(UIView *v, int key, const double *model_old, const double *model_new, int n) {
    anim_track *t = &v->_anim->t[key];
    if (!t->active) return;
    for (int i = 0; i < n; i++) {
        double d = model_new[i] - model_old[i];
        t->from[i] += d; t->to[i] += d; t->cur[i] += d;
        for (int k = 0; k < t->nkf; k++) t->kfTo[k][i] += d;
    }
}
/* CALayer.removeAllAnimations(): presentation snaps to the model values; completions run with finished = NO */
static void anim_remove_all(UIView *v) {
    if (!v->_anim) return;
    for (int k = 0; k < AK_COUNT; k++) {
        anim_track *t = &v->_anim->t[k];
        if (!t->active) continue;
        t->active = NO;
        __IsimAnimationGroup *g = t->group; t->group = nil;
        if (g) { g->pending--; group_done(g, NO); }
    }
    [animating removeObjectIdenticalTo:v];
    isim_ui_set_needs_display();
}

/* ================= UICornerRadius / UICornerConfiguration (iOS 26) ================= */
@implementation UICornerRadius { int _kind; CGFloat _value; }
+ (instancetype)fixedRadius:(CGFloat)r { UICornerRadius *c = [self new]; c->_kind = 0; c->_value = r; return c; }
+ (instancetype)containerConcentricRadius { UICornerRadius *c = [self new]; c->_kind = 1; c->_value = NAN; return c; }
+ (instancetype)containerConcentricRadiusWithMinimum:(CGFloat)m { UICornerRadius *c = [self new]; c->_kind = 1; c->_value = m; return c; }
- (int)_isim_kind { return _kind; }
- (CGFloat)_isim_value { return _value; }
- (id)copyWithZone:(NSZone *)z { return self; }
- (BOOL)isEqual:(id)o {
    if (![o isKindOfClass:[UICornerRadius class]]) return NO;
    UICornerRadius *c = o;
    return c->_kind == _kind && (c->_value == _value || (isnan(c->_value) && isnan(_value)));
}
- (NSUInteger)hash { return (NSUInteger)_kind * 31 + (isnan(_value) ? 0 : (NSUInteger)(_value * 100)); }
- (NSString *)description {
    if (_kind == 0) return [NSString stringWithFormat:@"%g", _value];
    return isnan(_value) ? @"containerConcentric" : [NSString stringWithFormat:@"containerConcentric(minimum: %g)", _value];
}
@end

@implementation UICornerConfiguration { UICornerRadius *_r[4]; int _group[4]; BOOL _capsule; CGFloat _max; }
static UICornerConfiguration *corner_config(UICornerRadius *tl, UICornerRadius *tr, UICornerRadius *bl, UICornerRadius *br, int g0, int g1, int g2, int g3) {
    UICornerConfiguration *c = [UICornerConfiguration new];
    c->_r[0] = tl; c->_r[1] = tr; c->_r[2] = bl; c->_r[3] = br;
    c->_group[0] = g0; c->_group[1] = g1; c->_group[2] = g2; c->_group[3] = g3; c->_max = NAN;
    return c;
}
+ (instancetype)configurationWithRadius:(UICornerRadius *)r { return corner_config(r, r, r, r, 0, 1, 2, 3); }
+ (instancetype)configurationWithTopLeftRadius:(UICornerRadius *)tl topRightRadius:(UICornerRadius *)tr bottomLeftRadius:(UICornerRadius *)bl bottomRightRadius:(UICornerRadius *)br {
    return corner_config(tl, tr, bl, br, 0, 1, 2, 3);
}
+ (instancetype)capsuleConfiguration { UICornerConfiguration *c = corner_config(nil, nil, nil, nil, 0, 0, 0, 0); c->_capsule = YES; return c; }
+ (instancetype)capsuleConfigurationWithMaximumRadius:(CGFloat)m { UICornerConfiguration *c = [self capsuleConfiguration]; c->_max = m; return c; }
+ (instancetype)configurationWithUniformRadius:(UICornerRadius *)r { return corner_config(r, r, r, r, 0, 0, 0, 0); }
+ (instancetype)configurationWithUniformLeftRadius:(UICornerRadius *)l uniformRightRadius:(UICornerRadius *)r { return corner_config(l, r, l, r, 0, 1, 0, 1); }
+ (instancetype)configurationWithUniformTopRadius:(UICornerRadius *)t uniformBottomRadius:(UICornerRadius *)b { return corner_config(t, t, b, b, 0, 0, 1, 1); }
+ (instancetype)configurationWithUniformBottomRadius:(UICornerRadius *)b topLeftRadius:(UICornerRadius *)tl topRightRadius:(UICornerRadius *)tr { return corner_config(tl, tr, b, b, 0, 1, 2, 2); }
+ (instancetype)configurationWithUniformLeftRadius:(UICornerRadius *)l topRightRadius:(UICornerRadius *)tr bottomRightRadius:(UICornerRadius *)br { return corner_config(l, tr, l, br, 0, 1, 0, 3); }
+ (instancetype)configurationWithUniformRightRadius:(UICornerRadius *)r topLeftRadius:(UICornerRadius *)tl bottomLeftRadius:(UICornerRadius *)bl { return corner_config(tl, r, bl, r, 0, 1, 2, 1); }
+ (instancetype)configurationWithUniformTopRadius:(UICornerRadius *)t bottomLeftRadius:(UICornerRadius *)bl bottomRightRadius:(UICornerRadius *)br { return corner_config(t, t, bl, br, 0, 0, 2, 3); }
- (BOOL)_isim_capsule { return _capsule; }
- (CGFloat)_isim_maximumRadius { return _max; }
- (UICornerRadius *)_isim_radiusAt:(int)i { return i >= 0 && i < 4 ? _r[i] : nil; }
- (int)_isim_groupAt:(int)i { return i >= 0 && i < 4 ? _group[i] : i; }
- (void)_isim_radii:(double *)out size:(CGSize)sz concentric:(double (^)(int, double))concentric {
    double lim = fmin(sz.width, sz.height) / 2;
    for (int i = 0; i < 4; i++) {
        if (_capsule) { out[i] = isnan(_max) ? lim : fmin(lim, _max); continue; }
        UICornerRadius *r = _r[i];
        out[i] = !r ? 0 : r._isim_kind == 0 ? r._isim_value : (concentric ? concentric(i, r._isim_value) : (isnan(r._isim_value) ? 0 : r._isim_value));
    }
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) if (_group[i] == _group[j]) out[i] = fmin(out[i], out[j]);   /* uniform corners */
}
- (id)copyWithZone:(NSZone *)z { return self; }
- (BOOL)isEqual:(id)o {
    if (![o isKindOfClass:[UICornerConfiguration class]]) return NO;
    UICornerConfiguration *c = o;
    if (c->_capsule != _capsule || !(c->_max == _max || (isnan(c->_max) && isnan(_max)))) return NO;
    for (int i = 0; i < 4; i++) if (c->_group[i] != _group[i] || !((!c->_r[i] && !_r[i]) || [c->_r[i] isEqual:_r[i]])) return NO;
    return YES;
}
- (NSUInteger)hash { return (_capsule ? 7 : 0) ^ _r[0].hash ^ (_r[3].hash << 1); }
- (NSString *)description {
    if (_capsule) return isnan(_max) ? @"capsule" : [NSString stringWithFormat:@"capsule(maximumRadius: %g)", _max];
    return [NSString stringWithFormat:@"corners(topLeft: %@, topRight: %@, bottomLeft: %@, bottomRight: %@)", _r[0] ?: @"0", _r[1] ?: @"0", _r[2] ?: @"0", _r[3] ?: @"0"];
}
@end
