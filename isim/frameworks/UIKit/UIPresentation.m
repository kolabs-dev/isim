/* Modal presentation: presentation controllers, sheets with detents, popovers, modal transition styles,
 * custom and interactive transitions, transition coordinators. (UIAlertController keeps its own path in
 * UIApplication.m; everything else presented with present(_:animated:) comes here.)
 *
 *  - Styles: .fullScreen / .currentContext (the presenter disappears underneath), .overFullScreen /
 *    .overCurrentContext (it stays visible; the "context" styles cover the nearest definesPresentationContext
 *    controller's view, else the root's), .pageSheet / .formSheet / .automatic (iPhone sheets, iPad centered
 *    cards), .popover (iPad, or iPhone when the adaptive delegate returns .none; otherwise a sheet), .custom
 *    (the transitioning delegate's UIPresentationController).
 *  - Transition styles: cover vertical (slide), cross dissolve (fade), flip horizontal (3D, with
 *    perspective), partial curl (adapted: the presenter's page lifts off its top edge and stays up; a tap on it dismisses).
 *  - Custom transitions: UIViewControllerTransitioningDelegate animators get a transition context (container,
 *    from/to controllers and views, final frames, completeTransition); interaction controllers
 *    (UIPercentDrivenInteractiveTransition) scrub the animator's UIView animations through an engine timeline,
 *    or its interruptible animator.
 *  - Sheets (UISheetPresentationController): detents (.medium, .large, custom), grabber, dimming above
 *    largestUndimmedDetentIdentifier (taps pass through below it), the presenter shrinks into a card at the
 *    large detent, dragging moves between detents or dismisses (isModalInPresentation rubber-bands),
 *    prefersScrollingExpandsWhenScrolledToEdge, animateChanges, selectedDetentIdentifier. */
#import "CAPrivate.h"
#import "UIKitPrivate.h"
#include <objc/message.h>
#import <UIKit/UIPresentationController.h>
#import <UIKit/UISplitViewController.h>
#include <isim_host_cg.h>
#include <math.h>

UITransitionContextViewControllerKey const UITransitionContextFromViewControllerKey = @"UITransitionContextFromViewController";
UITransitionContextViewControllerKey const UITransitionContextToViewControllerKey = @"UITransitionContextToViewController";
UITransitionContextViewKey const UITransitionContextFromViewKey = @"UITransitionContextFromView";
UITransitionContextViewKey const UITransitionContextToViewKey = @"UITransitionContextToView";
const UISheetPresentationControllerDetentIdentifier UISheetPresentationControllerDetentIdentifierMedium = @"com.apple.UIKit.medium";
const UISheetPresentationControllerDetentIdentifier UISheetPresentationControllerDetentIdentifierLarge = @"com.apple.UIKit.large";
const CGFloat UISheetPresentationControllerAutomaticDimension = -1;
const CGFloat UISheetPresentationControllerDetentInactive = -2;

@class __IsimPresentation;
static char kPresentation, kPC, kTransitionStyle, kTransitioningDelegate, kDefinesContext, kProvidesContext, kPreferredSize, kCoordinator;
@interface __IsimWeakBox : NSObject
@property (nonatomic, weak) id value;
@end
@implementation __IsimWeakBox @end

static BOOL compact_width(UIView *v) { CGFloat w = v.window ? v.window.bounds.size.width : isim_ui_device()->width; return w < 700; }

/* ================= transition context & coordinator ================= */
@interface __IsimTransitionContext : NSObject <UIViewControllerContextTransitioning, UIViewControllerTransitionCoordinator>
@property (nonatomic, strong) UIView *containerView;
@property (nonatomic, getter=isAnimated) BOOL animated;
@property (nonatomic, getter=isInteractive) BOOL interactive;
@property (nonatomic, getter=isCancelled) BOOL cancelled;
@property (nonatomic) BOOL completed;
@property (nonatomic) UIModalPresentationStyle presentationStyle;
@property (nonatomic, strong) UIViewController *fromVC, *toVC;
@property (nonatomic, strong) UIView *fromView, *toView;
@property (nonatomic) CGRect toFinal, fromFinal, toInitial, fromInitial;
@property (nonatomic, strong) id<UIViewControllerAnimatedTransitioning> animator;
@property (nonatomic) NSTimeInterval duration;
@property (nonatomic, copy) void (^onComplete)(BOOL completed);
@property (nonatomic, strong) NSMutableArray *alongside, *alongsideCompletions;
@property (nonatomic) BOOL started;
- (void)_isim_runAlongside;
@end
@implementation __IsimTransitionContext
- (instancetype)init { if ((self = [super init])) { _alongside = [NSMutableArray array]; _alongsideCompletions = [NSMutableArray array]; } return self; }
- (BOOL)transitionWasCancelled { return _cancelled; }
- (NSTimeInterval)transitionDuration { return _duration; }
- (CGAffineTransform)targetTransform { return CGAffineTransformIdentity; }
- (BOOL)initiallyInteractive { return _interactive; }
- (BOOL)isInterruptible { return NO; }
- (CGFloat)percentComplete { return _completed ? 1 : 0; }
- (CGFloat)completionVelocity { return 1; }
- (void)notifyWhenInteractionChangesUsingBlock:(void (^)(id<UIViewControllerTransitionCoordinatorContext>))handler {}
- (BOOL)animateAlongsideTransitionInView:(UIView *)v animation:(void (^)(id<UIViewControllerTransitionCoordinatorContext>))a completion:(void (^)(id<UIViewControllerTransitionCoordinatorContext>))c {
    return [self animateAlongsideTransition:a completion:c];
}
- (void)updateInteractiveTransition:(CGFloat)p {}
- (void)finishInteractiveTransition { _cancelled = NO; }
- (void)cancelInteractiveTransition { _cancelled = YES; }
- (void)pauseInteractiveTransition {}
- (UIViewController *)viewControllerForKey:(UITransitionContextViewControllerKey)k {
    return [k isEqualToString:UITransitionContextFromViewControllerKey] ? _fromVC : [k isEqualToString:UITransitionContextToViewControllerKey] ? _toVC : nil;
}
- (UIView *)viewForKey:(UITransitionContextViewKey)k {
    return [k isEqualToString:UITransitionContextFromViewKey] ? _fromView : [k isEqualToString:UITransitionContextToViewKey] ? _toView : nil;
}
- (CGRect)initialFrameForViewController:(UIViewController *)vc { return vc == _toVC ? _toInitial : vc == _fromVC ? _fromInitial : CGRectZero; }
- (CGRect)finalFrameForViewController:(UIViewController *)vc { return vc == _toVC ? _toFinal : vc == _fromVC ? _fromFinal : CGRectZero; }
- (void)completeTransition:(BOOL)did {
    if (_completed) return;
    _completed = YES;
    id<UIViewControllerAnimatedTransitioning> a = _animator;
    void (^c)(BOOL) = _onComplete; _onComplete = nil;
    if (c) c(did);
    if ([a respondsToSelector:@selector(animationEnded:)]) [a animationEnded:did];
    NSArray *cs = [_alongsideCompletions copy]; [_alongsideCompletions removeAllObjects];
    for (void (^b)(id) in cs) b(self);
}
/* animations alongside: queued until the transition animation starts, then run in an animation of the same length */
- (BOOL)animateAlongsideTransition:(void (^)(id<UIViewControllerTransitionCoordinatorContext>))a completion:(void (^)(id<UIViewControllerTransitionCoordinatorContext>))c {
    if (c) [_alongsideCompletions addObject:[c copy]];
    if (!a) return YES;
    if (_started) { __weak __IsimTransitionContext *ws = self; isim_ui_animate(_animated ? _duration : 0, 0, 0, 0, 0, 0, ^{ a(ws); }, nil); }
    else [_alongside addObject:[a copy]];
    return YES;
}
/* the transition animation starts now (inside a timeline capture for interactive transitions) */
- (void)_isim_runAlongside {
    _started = YES;
    NSArray *as = [_alongside copy]; [_alongside removeAllObjects];
    if (!as.count) return;
    __weak __IsimTransitionContext *ws = self;
    isim_ui_animate(_animated ? _duration : 0, 0, 0, 0, 0, 0, ^{ for (void (^a)(id) in as) a(ws); }, nil);
}
@end

/* ================= presentation controllers ================= */
@interface UIPresentationController ()
@property (nonatomic, readwrite, strong) UIView *containerView;
@property (nonatomic) UIModalPresentationStyle _isim_style;
- (void)_isim_setPresentingVC:(UIViewController *)p;
@end
@implementation UIPresentationController {
    id<UITraitOverrides> _traitOverrides;
    __weak UIViewController *_anchorOwner;
}
@synthesize presentedViewController = _presentedViewController;
/* An iPhone alert owns its popover configuration even before presentation.
   It's only a source descriptor, so it mustn't keep the alert alive. */
- (void)_isim_anchorOnly {
    _anchorOwner = _presentedViewController;
    _presentedViewController = nil;
}
- (UIViewController *)presentedViewController { return _presentedViewController ?: _anchorOwner; }
- (BOOL)_isim_isAnchorOnly { return _anchorOwner != nil; }
- (instancetype)initWithPresentedViewController:(UIViewController *)presented presentingViewController:(UIViewController *)presenting {
    if ((self = [super init])) { _presentedViewController = presented; _presentingViewController = presenting; self._isim_style = UIModalPresentationCustom; }
    return self;
}
- (UIModalPresentationStyle)presentationStyle { return self._isim_style; }
- (void)_isim_setPresentingVC:(UIViewController *)p { if (p) _presentingViewController = p; }
- (UIModalPresentationStyle)adaptivePresentationStyle { return [self adaptivePresentationStyleForTraitCollection:self.traitCollection]; }
- (UIModalPresentationStyle)adaptivePresentationStyleForTraitCollection:(UITraitCollection *)t { return self.presentationStyle; }
- (UIView *)presentedView { return self.presentedViewController.view; }
- (CGRect)frameOfPresentedViewInContainerView { return _containerView ? _containerView.bounds : UIScreen.mainScreen.bounds; }
- (BOOL)shouldPresentInFullscreen { return YES; }
- (BOOL)shouldRemovePresentersView { return self._isim_style == UIModalPresentationFullScreen || self._isim_style == UIModalPresentationCurrentContext; }
- (void)containerViewWillLayoutSubviews {}
- (void)containerViewDidLayoutSubviews {}
- (void)presentationTransitionWillBegin {}
- (void)presentationTransitionDidEnd:(BOOL)c {}
- (void)dismissalTransitionWillBegin {}
- (void)dismissalTransitionDidEnd:(BOOL)c {}
- (CGSize)sizeForChildContentContainer:(id)c withParentContainerSize:(CGSize)s { return s; }
- (void)preferredContentSizeDidChangeForChildContentContainer:(id)c {}
/* traits: the container's (or the presenter's), then traitOverrides; the presented controller inherits them */
- (UITraitCollection *)traitCollection {
    return isim_ui_apply_overrides(_containerView ? _containerView.traitCollection : _presentingViewController.traitCollection, _traitOverrides, UIUserInterfaceStyleUnspecified);
}
- (void)traitCollectionDidChange:(UITraitCollection *)p {}
- (id<UITraitOverrides>)traitOverrides {
    if (!_traitOverrides) _traitOverrides = isim_ui_new_trait_overrides(^{ isim_ui_traits_invalidate(nil); isim_ui_set_needs_display(); });
    return _traitOverrides;
}
- (UITraitCollection *)_isim_applyTraitOverrides:(UITraitCollection *)base { return isim_ui_apply_overrides(base, _traitOverrides, UIUserInterfaceStyleUnspecified); }
@end

/* ---- sheets ---- */
@interface __IsimDetentContext : NSObject <UISheetPresentationControllerDetentResolutionContext>
@property (nonatomic, strong) UITraitCollection *containerTraitCollection;
@property (nonatomic) CGFloat maximumDetentValue, mediumValue;
@end
@implementation __IsimDetentContext @end

/* Rounded phones float the medium sheet above the bottom safe area. */
static CGFloat medium_lift(void) {
    return isim_ui_glass() && isim_ui_device()->safe_bottom > 0 ? 22 : 0;
}
/* Floating sheets lay out at the container width and scale the finished card about its centre.
   Keep detents in unscaled, bottom-safe-area-excluding points. Only the drag and dimming positions
   are in window coordinates. A large sheet touches the edges and has no transform. */
static BOOL glass_phone_sheet(void) {
    return isim_ui_glass() && UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPhone;
}
static const CGFloat sheet_margin = 8;
static CGFloat sheet_scale(CGFloat width) { return width > 2 * sheet_margin ? 1 - 2 * sheet_margin / width : 1; }
static CGFloat sheet_medium_value(CGFloat height, CGFloat width, CGFloat bottom, CGFloat lift) {
    CGFloat scale = sheet_scale(width), margin = scale < 1 ? sheet_margin : 0;
    return round((floor(height / 2) + lift - margin) / scale) - bottom;
}
static CGFloat sheet_top(CGFloat height, CGFloat width, CGFloat largeTop, CGFloat bottom, CGFloat value, CGFloat pixels) {
    if (value >= height - largeTop - bottom) return largeTop;
    CGFloat model = round((value + bottom) * pixels) / pixels;
    if (model >= height - largeTop) return largeTop;
    CGFloat scale = sheet_scale(width), margin = scale < 1 ? sheet_margin : 0;
    CGFloat top = height - margin - model * scale;
    // In a short landscape container the last few points can fall in presentedFrame's inset ramp.
    // There margin = top - largeTop, so solve for it with the corresponding scale.
    if (top < largeTop + margin && model < width) {
        margin = (height - largeTop - model) / (2 * (1 - model / width));
        return largeTop + margin;
    }
    return top;
}

@implementation UISheetPresentationControllerDetent {
    CGFloat (^_resolver)(id<UISheetPresentationControllerDetentResolutionContext>);
    int _kind;                                      /* 0 medium, 1 large, 2 custom */
}
+ (instancetype)_isim_kind:(int)k ident:(NSString *)i { UISheetPresentationControllerDetent *d = [self new]; d->_kind = k; d->_identifier = [i copy]; return d; }
+ (instancetype)mediumDetent { return [self _isim_kind:0 ident:UISheetPresentationControllerDetentIdentifierMedium]; }
+ (instancetype)largeDetent { return [self _isim_kind:1 ident:UISheetPresentationControllerDetentIdentifierLarge]; }
+ (instancetype)customDetentWithIdentifier:(NSString *)i resolver:(CGFloat (^)(id<UISheetPresentationControllerDetentResolutionContext>))r {
    UISheetPresentationControllerDetent *d = [self _isim_kind:2 ident:i ?: [NSString stringWithFormat:@"isim.custom.%p", r]];
    d->_resolver = [r copy];
    return d;
}
- (CGFloat)resolvedValueInContext:(id<UISheetPresentationControllerDetentResolutionContext>)c {
    CGFloat max = c.maximumDetentValue;
    if (_kind == 1) return max;
    if (_kind == 0) {
        if ([c isKindOfClass:__IsimDetentContext.class]) return ((__IsimDetentContext *)c).mediumValue;
        return floor(isim_ui_device()->height / 2) + medium_lift();
    }
    CGFloat v = _resolver ? _resolver(c) : max;
    return v == UISheetPresentationControllerDetentInactive ? v : fmin(max, fmax(0, v));
}
@end

@interface UISheetPresentationController ()
@property (nonatomic, weak) __IsimPresentation *_isim_p;
- (void)_isim_select:(NSString *)i;
@end
@interface __IsimPresentation : NSObject
- (void)sheetDetentsChanged:(BOOL)animated;
- (CGRect)presentedFrame;
@end

@implementation UISheetPresentationController
@dynamic delegate;
- (CGRect)frameOfPresentedViewInContainerView {
    return self._isim_p && glass_phone_sheet() ? [self._isim_p presentedFrame] : [super frameOfPresentedViewInContainerView];
}
- (instancetype)initWithPresentedViewController:(UIViewController *)presented presentingViewController:(UIViewController *)presenting {
    if ((self = [super initWithPresentedViewController:presented presentingViewController:presenting])) {
        self._isim_style = UIModalPresentationPageSheet;
        _detents = @[[UISheetPresentationControllerDetent largeDetent]];
        _prefersScrollingExpandsWhenScrolledToEdge = YES;
        _preferredCornerRadius = UISheetPresentationControllerAutomaticDimension;
    }
    return self;
}
- (void)setDetents:(NSArray *)d { _detents = d.count ? [d copy] : @[[UISheetPresentationControllerDetent largeDetent]]; [self._isim_p sheetDetentsChanged:NO]; }
- (void)setSelectedDetentIdentifier:(NSString *)i { _selectedDetentIdentifier = [i copy]; [self._isim_p sheetDetentsChanged:_isim_animating]; }
- (void)setLargestUndimmedDetentIdentifier:(NSString *)i { _largestUndimmedDetentIdentifier = [i copy]; [self._isim_p sheetDetentsChanged:_isim_animating]; }
- (void)setPrefersGrabberVisible:(BOOL)g { _prefersGrabberVisible = g; [self._isim_p sheetDetentsChanged:NO]; }
static BOOL _isim_animating;
- (void)animateChanges:(void (^)(void))changes {
    _isim_animating = YES;
    if (changes) changes();
    _isim_animating = NO;
}
- (void)invalidateDetents { [self._isim_p sheetDetentsChanged:NO]; }
- (void)_isim_select:(NSString *)i { _selectedDetentIdentifier = [i copy]; }      /* the user dragged to a detent: no relayout */
@end

/* ---- popovers ---- */
static char kPopoverMargins, kSourceItem, kBackgroundClass, kAdaptiveSheet;
@interface UIPopoverPresentationController ()
@property (nonatomic, readwrite) UIPopoverArrowDirection arrowDirection;
@end
@implementation UIPopoverPresentationController
@dynamic delegate;
- (instancetype)initWithPresentedViewController:(UIViewController *)presented presentingViewController:(UIViewController *)presenting {
    if ((self = [super initWithPresentedViewController:presented presentingViewController:presenting])) {
        self._isim_style = UIModalPresentationPopover; _permittedArrowDirections = UIPopoverArrowDirectionAny; _arrowDirection = UIPopoverArrowDirectionUnknown;
    }
    return self;
}
- (UIModalPresentationStyle)adaptivePresentationStyleForTraitCollection:(UITraitCollection *)t { return compact_width(self.presentingViewController.viewIfLoaded) ? UIModalPresentationPageSheet : UIModalPresentationPopover; }
- (UIEdgeInsets)popoverLayoutMargins { NSValue *v = objc_getAssociatedObject(self, &kPopoverMargins); return v ? v.UIEdgeInsetsValue : UIEdgeInsetsMake(10, 10, 10, 10); }
- (void)setPopoverLayoutMargins:(UIEdgeInsets)m { objc_setAssociatedObject(self, &kPopoverMargins, [NSValue valueWithUIEdgeInsets:m], OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
- (id<UIPopoverPresentationControllerSourceItem>)sourceItem { return objc_getAssociatedObject(self, &kSourceItem); }
- (void)setSourceItem:(id<UIPopoverPresentationControllerSourceItem>)i { objc_setAssociatedObject(self, &kSourceItem, i, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
- (Class)popoverBackgroundViewClass { return objc_getAssociatedObject(self, &kBackgroundClass); }
- (void)setPopoverBackgroundViewClass:(Class)c { objc_setAssociatedObject(self, &kBackgroundClass, c, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
- (CGRect)_isim_anchorInView:(UIView *)container fallback:(UIView *)fallback {
    UIPopoverPresentationController *pop = self;
    id item = pop.sourceItem;
    UIBarButtonItem *barItem = pop.barButtonItem ?: [item isKindOfClass:[UIBarButtonItem class]] ? item : nil;
    if (item && !barItem && ![item isKindOfClass:[UIView class]] && [item respondsToSelector:@selector(frameInView:)]) {
        CGRect r = [item frameInView:container];
        if (!CGRectIsNull(r)) return r;
    }
    if ([item isKindOfClass:[UIView class]] && !pop.barButtonItem) {
        UIView *view = item;
        if (view.window) return [view convertRect:view.bounds toView:container];
    }
    if (barItem) {
        Class bb = NSClassFromString(@"__IsimBarButton");
        UIView *root = container.window ?: fallback.window;
        NSMutableArray *stack = root ? [NSMutableArray arrayWithObject:root] : nil;
        while (stack.count) {
            UIView *v = stack.lastObject; [stack removeLastObject];
            if ([v isKindOfClass:bb] && [v respondsToSelector:@selector(item)] && [v performSelector:@selector(item)] == barItem) return [v convertRect:v.bounds toView:container];
            if (barItem.customView == v) return [v convertRect:v.bounds toView:container];
            [stack addObjectsFromArray:v.subviews];
        }
    }
    /* A missing item has no location. Using the whole presenter as its
       anchor would leave no space on any side for a real popover. */
    UIView *src = pop.sourceView ?: (item || barItem ? nil : fallback);
    if (!src.window) return CGRectNull;
    CGRect r = CGRectIsEmpty(pop.sourceRect) && CGRectEqualToRect(pop.sourceRect, CGRectZero) ? src.bounds : pop.sourceRect;
    return [src convertRect:r toView:container];
}
/* the sheet an adapted popover uses (made once, for the same presented controller) */
- (UISheetPresentationController *)adaptiveSheetPresentationController {
    UISheetPresentationController *s = objc_getAssociatedObject(self, &kAdaptiveSheet);
    if (!s) {
        s = [[UISheetPresentationController alloc] initWithPresentedViewController:self.presentedViewController presentingViewController:self.presentingViewController];
        if ([self _isim_isAnchorOnly]) [s _isim_anchorOnly];
        objc_setAssociatedObject(self, &kAdaptiveSheet, s, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    }
    return s;
}
@end
static char kSheetPlacement;
@implementation UISheetPresentationController (UISheetPresentationControllerPlacement)
- (UISheetPresentationControllerPlacement)preferredPlacement { return [objc_getAssociatedObject(self, &kSheetPlacement) integerValue]; }
- (void)setPreferredPlacement:(UISheetPresentationControllerPlacement)p { objc_setAssociatedObject(self, &kSheetPlacement, @(p), OBJC_ASSOCIATION_RETAIN_NONATOMIC); [self.containerView setNeedsLayout]; }
@end
@implementation UIPopoverBackgroundView
+ (CGFloat)arrowBase { return 26; }
+ (CGFloat)arrowHeight { return 13; }
+ (UIEdgeInsets)contentViewInsets { return UIEdgeInsetsZero; }
+ (BOOL)wantsDefaultContentAppearance { return YES; }
@end
@implementation UIView (UIPopoverPresentationControllerSourceItem)
- (CGRect)frameInView:(UIView *)v { return [self convertRect:self.bounds toView:v]; }
@end

/* the popover card: background with an arrow towards the source */
@interface __IsimPopoverView : UIView
@property (nonatomic, strong) UIPopoverBackgroundView *background;   /* the app's popoverBackgroundViewClass: drawn instead */
@property (nonatomic) UIPopoverArrowDirection arrow;
@property (nonatomic) CGFloat arrowOffset;                /* along the edge, from the card's origin */
@property (nonatomic, strong) UIColor *fill;
@end
@implementation __IsimPopoverView
#define ARROW 13.0
- (void)_isim_layoutBackground {
    if (!_background) return;
    _background.frame = self.bounds;
    _background.arrowDirection = _arrow;
    BOOL vertical = _arrow == UIPopoverArrowDirectionUp || _arrow == UIPopoverArrowDirectionDown;
    _background.arrowOffset = _arrow == UIPopoverArrowDirectionUnknown ? 0
        : _arrowOffset - (vertical ? self.bounds.size.width : self.bounds.size.height) / 2;   /* from the edge's centre */
    [_background setNeedsLayout];
}
- (void)_isim_drawContent {
    if (_background) return;
    CGSize s = self.bounds.size;
    CGRect body = CGRectMake(0, 0, s.width, s.height);
    if (_arrow == UIPopoverArrowDirectionUp) { body.origin.y += ARROW; body.size.height -= ARROW; }
    else if (_arrow == UIPopoverArrowDirectionDown) body.size.height -= ARROW;
    else if (_arrow == UIPopoverArrowDirectionLeft) { body.origin.x += ARROW; body.size.width -= ARROW; }
    else if (_arrow == UIPopoverArrowDirectionRight) body.size.width -= ARROW;
    double sh[4] = { 0, 0, 0, 0.06 };
    for (int i = 3; i >= 1; i--) isim_gfx_fill_rounded(body.origin.x - i * 2, body.origin.y - i * 2 + 2, body.size.width + i * 4, body.size.height + i * 4, 13 + i * 2, sh);
    double c[4]; isim_ui_rgba(_fill ?: UIColor.systemBackgroundColor, c);
    isim_gfx_fill_rounded(body.origin.x, body.origin.y, body.size.width, body.size.height, 13, c);
    double a = _arrowOffset;
    isim_path_begin();
    switch (_arrow) {
    case UIPopoverArrowDirectionUp: isim_path_move(a - ARROW, ARROW + 0.5); isim_path_line(a, 0); isim_path_line(a + ARROW, ARROW + 0.5); break;
    case UIPopoverArrowDirectionDown: isim_path_move(a - ARROW, s.height - ARROW - 0.5); isim_path_line(a, s.height); isim_path_line(a + ARROW, s.height - ARROW - 0.5); break;
    case UIPopoverArrowDirectionLeft: isim_path_move(ARROW + 0.5, a - ARROW); isim_path_line(0, a); isim_path_line(ARROW + 0.5, a + ARROW); break;
    case UIPopoverArrowDirectionRight: isim_path_move(s.width - ARROW - 0.5, a - ARROW); isim_path_line(s.width, a); isim_path_line(s.width - ARROW - 0.5, a + ARROW); break;
    default: break;
    }
    isim_path_close(); isim_path_fill(c);
}
@end

/* ================= the transition view: one per presentation, above the presenter ================= */
@interface __IsimTransitionView : UIView
@property (nonatomic, weak) __IsimPresentation *presentation;
@end

@interface __IsimSheetDrag : UIPanGestureRecognizer
@property (nonatomic, weak) __IsimPresentation *presentation;
@property (nonatomic, weak) UIScrollView *heldScroll;
@end

@interface __IsimGrabber : UIView
@property (nonatomic) BOOL indicatorHidden, systemBackground;
@end
@implementation __IsimGrabber
- (void)_isim_drawContent {
    if (_indicatorHidden) return;
    double c[4]; isim_ui_rgba(UIColor.tertiaryLabelColor, c); CGSize s = self.bounds.size;
    BOOL dark = isim_ui_style() == UIUserInterfaceStyleDark;
    // Over a system sheet the handle adds light in dark mode and subtracts
    // it in light mode. A custom background still uses the label colour.
    isim_gfx_save();
    if (_systemBackground && !UIAccessibilityIsReduceTransparencyEnabled() && !UIAccessibilityIsDarkerSystemColorsEnabled()) {
        if (!dark) for (int i = 0; i < 3; ++i) c[i] = 1 - c[i];
        isim_gfx_set_blend(dark ? 1 : 6);
    } else if (isim_ui_glass() && dark) c[3] *= 1.22;
    isim_gfx_fill_rounded(0, 0, s.width, s.height, s.height / 2, c);
    isim_gfx_restore();
}
@end

/* SwiftUI supplies its preferences through the sheet's delegate. A nil colour asks for the
   system material. UIKit controllers keep their own backgrounds, including transparent ones. */
@protocol __IsimSheetPreferences <NSObject>
@property (nonatomic, readonly) UIColor *_isim_sheetBackground;
@end

static UIColor *sheet_page_background(void) {
    static UIColor *color;
    if (!color) color = [UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *traits) {
        if (traits.userInterfaceStyle != UIUserInterfaceStyleDark) return UIColor.systemBackgroundColor;
        if (traits.accessibilityContrast == UIAccessibilityContrastHigh) return UIColor.secondarySystemBackgroundColor;
        // The elevated sheet's dark surface is slightly less blue than systemGray6.
        return [UIColor colorWithRed:28 / 255. green:28 / 255. blue:29 / 255. alpha:1];
    }];
    return color;
}

/* Keep the shadow and side lines outside the card. A dark fill underneath
   the entire sheet would bleed through its antialiased boundary. */
static void sheet_exterior(CGRect b, const double *radii, double reach) {
    CGRect outer = CGRectInset(b, -reach, -reach);
    isim_path_begin(); isim_path_rect(outer.origin.x, outer.origin.y, outer.size.width, outer.size.height, 0);
    isim_path_corners(b.origin.x, b.origin.y, b.size.width, b.size.height, radii);
    isim_path_set_fill_rule(1); isim_gfx_clip_path();
}

/* The outline of a floating iOS 26 sheet, behind it: in light mode a thin dark line down its sides that fades around the
   corners, and hardly any above and below. The view is as large as the sheet and a point larger on each side. */
static void sheet_outline(CGRect b, const double *radii, double px) {
    const struct { double x, y, alpha; } lines[] = { { 2 * px, 0, .21 }, { px, 0, .29 }, { px, .5, .06 } };
    for (int i = 0; i < 3; i++) {
        CGRect r = CGRectInset(b, -lines[i].x, -lines[i].y);
        isim_path_begin();
        isim_path_corners(r.origin.x, r.origin.y, r.size.width, r.size.height, radii);
        isim_path_fill((double[]){ 0, 0, 0, lines[i].alpha });
    }
}

/* Like the inner lens on a glass card, the lip picks up a second sample
   further into the sheet. Its band is measured in points, including when
   a sheet is resized. Only the toned backdrop should bend, never its content. */
struct sheet_lens { CGSize size; double top, bottom; BOOL dark; };
static inline int sheet_clamp_i(double v, int lo, int hi) {
    if (!(v > lo)) return lo;
    if (!(v < hi)) return hi;
    return (int)v;
}
static void sheet_refract(void *context, uint32_t *pixels, int w, int h, int stride, double x0, double y0, double scale) {
    const struct sheet_lens *c = context;
    double hx = c->size.width * .5, hy = c->size.height * .5;
    double band = MIN(20, MIN(hx, hy));
    if (band < 1 || !(scale > 0)) return;
    double inv = 1 / scale;
    // Read untouched samples by walking inwards on both axes. Split at the
    // actual centre of the card, even as it slides partly off screen.
    int midX = sheet_clamp_i(ceil((hx - x0) * scale - .5), 0, w);
    int midY = sheet_clamp_i(ceil((hy - y0) * scale - .5), 0, h);
    int leftMin = sheet_clamp_i(floor(-x0 * scale), 0, midX);
    int leftBand = sheet_clamp_i(ceil((band - x0) * scale), leftMin, midX);
    int rightMax = sheet_clamp_i(ceil((c->size.width - x0) * scale), midX, w);
    int rightBand = sheet_clamp_i(floor((c->size.width - band - x0) * scale), midX, rightMax);
    for (int row = 0; row < h; ++row) {
        int j = row < midY ? row : h - 1 - (row - midY);
        double y = y0 + (j + .5) * inv - hy, dy = hy - fabs(y);
        double r = MIN(MIN(hx, hy), y < 0 ? c->top : c->bottom);
        if (dy < 0) continue;
        BOOL fullRow = dy < MAX(band, r);
        int l0 = leftMin, l1 = fullRow ? midX : leftBand;
        int r0 = fullRow ? midX : rightBand, r1 = rightMax;
        int left = l1 - l0, right = r1 - r0;
        for (int col = 0; col < left + right; ++col) {
            int i = col < left ? l0 + col : r1 - 1 - (col - left);
            double x = x0 + (i + .5) * inv - hx, dx = hx - fabs(x);
            if (dx < 0) continue;
            double depth = MIN(dx, dy), nx = dx < dy, ny = 1 - nx;
            if (dx < r && dy < r) {
                double u = r - dx, v = r - dy, d = sqrt(u*u + v*v);
                depth = MAX(0, r - d);
                nx = u / d; ny = v / d;
            }
            if (depth >= band || depth < 0) continue;
            double t = 1 - depth / band, shift = 3 * band * (1 - sqrt(1 - t*t));
            int mx = (int)MIN((double)w, MIN(fabs(x) * scale, shift * nx * scale + .5));
            int my = (int)MIN((double)h, MIN(fabs(y) * scale, shift * ny * scale + .5));
            int sx = i + (x < 0 ? mx : -mx), sy = j + (y < 0 ? my : -my);
            if ((unsigned)sx >= (unsigned)w || (unsigned)sy >= (unsigned)h) continue;
            uint32_t *to = pixels + (size_t)j * stride + i;
            uint32_t a = *to, b = pixels[(size_t)sy * stride + sx];
            if (a == b || ((a & b) >> 24) != 255) continue;
            uint32_t result = 0xff000000;
            for (int k = 0; k < 24; k += 8) {
                int start = (a >> k) & 255, next = (b >> k) & 255;
                double share = c->dark ? (next > start ? .057 : .478) : (next > start ? .414 : .017);
                result |= (uint32_t)(start + (next - start) * share + .5) << k;
            }
            *to = result;
        }
    }
}

/* When a partial redraw or ancestor clip trims the sheet, cairo_push_group()
   clips the intermediate backdrop surface to the clip bounds, starving both
   the backdrop filter and sheet_refract()'s inward sample reach (up to 3*band).
   Snapshot the full on-surface sheet region offscreen, run the exact same
   material + refraction + rim pass there without the caller's clip, and copy
   the result back under the caller's clip. */
static void sheet_material_rim(CGRect b, const double *radii, BOOL dark);
static BOOL sheet_clipped_material(UIView *view, CGRect b, CGRect clip, const double *radii,
                                   struct sheet_lens *lens, double sigma, const double *tone,
                                   BOOL dark, BOOL *ok) {
    for (UIView *v = view; v; v = v.superview)
        if (v.alpha < .999 || v.layer.mask) return NO;
    CGContextRef cg = isim_cg_current_context();
    if (!cg) return NO;
    double m[7];
    isim_cg_get_ctm(m);
    if (!(m[0] > 0 && m[3] > 0 && fabs(m[0] - m[3]) < 1e-6 &&
          fabs(m[1]) < 1e-6 && fabs(m[2]) < 1e-6 && m[6] > 0)) return NO;
    double scale = m[0];
    int sh = (int)lround(m[6]), sw = 0;
    size_t bw = CGBitmapContextGetWidth(cg);
    if (bw > 0) sw = (int)bw;
    else if (!isim_gfx_offscreen_depth()) sw = (int)lround(isim_ui_device()->width * isim_ui_device()->scale);
    else {
        int full = isim_gfx_offscreen_snapshot();
        if (full) {
            double fw = 0, fh = 0;
            isim_image_pixel_size(full, &fw, &fh);
            isim_image_free(full);
            sw = (int)lround(fw);
        }
    }
    if (sw <= 0 || sh <= 0) return NO;

    double bx0 = scale * b.origin.x + m[4], by0 = scale * b.origin.y + m[5];
    double bx1 = scale * CGRectGetMaxX(b) + m[4], by1 = scale * CGRectGetMaxY(b) + m[5];
    if (!isfinite(bx0 + by0 + bx1 + by1)) return NO;
    int px0 = (int)floor(fmax(0, fmin(sw, bx0))), py0 = (int)floor(fmax(0, fmin(sh, by0)));
    int px1 = (int)ceil(fmax(0, fmin(sw, bx1))), py1 = (int)ceil(fmax(0, fmin(sh, by1)));
    if (px1 <= px0 || py1 <= py0) { *ok = YES; return YES; }

    double cx0 = scale * CGRectGetMinX(clip) + m[4], cy0 = scale * CGRectGetMinY(clip) + m[5];
    double cx1 = scale * CGRectGetMaxX(clip) + m[4], cy1 = scale * CGRectGetMaxY(clip) + m[5];
    if (cx0 <= px0 + .01 && cy0 <= py0 + .01 && cx1 >= px1 - .01 && cy1 >= py1 - .01) return NO;

    int pw = px1 - px0, ph = py1 - py0;
    if ((long)pw * ph > 40000000L) return NO;
    double rx = (px0 - m[4]) / scale, ry = (py0 - m[5]) / scale;
    int snap = isim_gfx_screen_snapshot(rx, ry, (pw - 1e-6) / scale, (ph - 1e-6) / scale);
    if (!snap) return NO;
    if (!isim_gfx_offscreen_begin(pw, ph, 1, 0)) { isim_image_free(snap); return NO; }
    isim_gfx_set_blend(5);
    isim_image_draw(snap, 0, 0, pw, ph, NULL, 1);
    isim_gfx_set_blend(0);
    isim_image_free(snap);

    isim_gfx_scale(scale, scale);
    isim_gfx_translate(-rx, -ry);
    isim_path_begin(); isim_path_corners(1, 1, b.size.width, b.size.height, radii); isim_gfx_clip_path();
    isim_gfx_push_group();
    BOOL material = isim_gfx_sheet_material(1, 1, b.size.width, b.size.height, sigma, tone, px0, py0);
    isim_gfx_pop_group_shaded(material ? sheet_refract : NULL, lens, 0, 1, 1, 1, b.size.width, b.size.height);
    if (material) sheet_material_rim(b, radii, dark);
    int shaded = material ? isim_gfx_offscreen_snapshot() : 0;
    isim_gfx_offscreen_end();
    if (!shaded) { *ok = NO; return YES; }
    isim_gfx_save();
    isim_gfx_translate(rx, ry);
    isim_gfx_scale(1 / scale, 1 / scale);
    isim_gfx_set_blend(5);
    isim_image_draw(shaded, 0, 0, pw, ph, NULL, 1);
    isim_gfx_restore();
    isim_image_free(shaded);
    *ok = YES;
    return YES;
}

/* The material has a soft inner shadow offset down the panel, with a bright
   reflection at both horizontal edges. Follow the card's actual contour, even
   when the bottom corners track the screen and the top corners do not. */
static void sheet_material_rim(CGRect b, const double *radii, BOOL dark) {
    double x = b.origin.x, y = b.origin.y, w = b.size.width, h = b.size.height;
    if (MIN(w, h) > 4) {
        double inner[4];
        for (int i = 0; i < 4; ++i) inner[i] = MAX(0, radii[i] - 2);
        isim_path_begin(); isim_path_corners(x + 2, y + 10, w - 4, h - 4, inner);
        // Approximate the falloff with nested strokes of equal optical density.
        if (dark) isim_path_stroke(20, (double[]){ 0, 0, 0, .02 });
        else {
            const double widths[] = { 6, 10, 15, 21 };
            for (int i = 0; i < 4; ++i) isim_path_stroke(widths[i], (double[]){ 0, 0, 0, .004 });
        }
    }
    // The bright reflection is just under a point wide. Fade it round the corners.
    isim_path_begin(); isim_path_corners(x, y, w, h, radii);
    const double edge[] = { 1, 1, 1, dark ? .108 : 1, 1, 1, 1, 0 };
    const double crest[] = { 1, 1, 1, dark ? .087 : .066, 1, 1, 1, 0 };
    const double glow[] = { 1, 1, 1, dark ? .10 : .82, 1, 1, 1, dark ? .035 : .30,
                            1, 1, 1, dark ? .01 : .09, 1, 1, 1, 0 };
    for (int i = 0; i < 2; ++i) {
        double start = i ? y + h : y, sign = i ? -1 : 1;
        double reach = MIN(h / 2, MAX(1, radii[2 * i]));
        isim_path_gradient(1, 0, (double[]){ x, start, x, start + sign * reach }, 2, (double[]){ 0, 1 }, edge, 1, dark ? 1.76 : 1.92, NULL);
        isim_gfx_save();
        if (!dark) isim_gfx_set_blend(1);
        isim_path_gradient(1, 0, (double[]){ x, start, x, start + sign * reach }, 2, (double[]){ 0, 1 }, crest, 1, 1.08, NULL);
        isim_gfx_restore();
        isim_path_gradient(1, 0, (double[]){ x, start, x, start + sign * MIN(8, h / 2) },
                           4, (double[]){ 0, .25, .5, 1 }, glow, 1, 16, NULL);
    }
}

@interface __IsimSheetEdge : UIView
@property (nonatomic) CGFloat topRadius, bottomRadius;
@property (nonatomic) BOOL material;
@end
@implementation __IsimSheetEdge
- (void)_isim_drawContent {
    BOOL dark = isim_ui_style() == UIUserInterfaceStyleDark;
    CGRect b = CGRectInset(self.bounds, 1, 1);
    double px = 1 / isim_ui_device()->scale, radii[] = { _topRadius, _topRadius, _bottomRadius, _bottomRadius };
    if (_material) {
        // Read the dimmed page before casting the shadow. The small blur leaves underlying shapes visible.
        if (CGRectIsEmpty(b)) return;
        int curve = isim_gfx_corner_curve(1);
        CGContextRef cg = isim_cg_current_context();
        CGRect clip = cg ? CGContextGetClipBoundingBox(cg) : b;
        CGRect vis = CGRectIntersection(clip, b);
        if (!CGRectIsNull(vis) && !CGRectIsEmpty(vis)) {
            // Attenuate luminance more than chroma, and ease off the lift in bright areas of a dark sheet.
            const double lightTone[] = { .53, .96, -.49, .03, 0 }, darkTone[] = { .1255, 1.18, -.255, -.33, .11 };
            double sigma = dark ? 3.2 : 3.1;
            const double *tone = dark ? darkTone : lightTone;
            BOOL material = !UIAccessibilityIsReduceTransparencyEnabled();
            BOOL handled = NO;
            if (material && !CGRectContainsRect(clip, CGRectInset(b, .01, .01))) {
                struct sheet_lens lens = { b.size, _topRadius, _bottomRadius, dark };
                handled = sheet_clipped_material(self, b, clip, radii, &lens, sigma, tone, dark, &material);
            }
            if (!handled || !material) {
                isim_gfx_save();
                isim_path_begin(); isim_path_corners(1, 1, b.size.width, b.size.height, radii); isim_gfx_clip_path();
                if (!handled && material) {
                    struct sheet_lens lens = { b.size, _topRadius, _bottomRadius, dark };
                    isim_gfx_push_group();
                    material = isim_gfx_sheet_material(1, 1, b.size.width, b.size.height, sigma, tone, 0, 0);
                    isim_gfx_pop_group_shaded(material ? sheet_refract : NULL, &lens, 0, 1, 1, 1, b.size.width, b.size.height);
                }
                if (!material) {
                    double fill[4]; isim_ui_rgba(sheet_page_background(), fill);
                    isim_gfx_fill_rounded(1, 1, b.size.width, b.size.height, 0, fill);
                } else {
                    sheet_material_rim(b, radii, dark);
                }
                isim_gfx_restore();
            }
        }
        // A translucent sheet must not see its own shadow or the filled edge underneath it.
        isim_gfx_save();
        const double blur = 34, offset = 9;
        sheet_exterior(b, radii, 2 * blur);
        isim_gfx_push_shadow_group(blur, 0, offset);
        isim_path_begin(); isim_path_corners(1, 1, b.size.width, b.size.height, radii);
        isim_path_fill((double[]){0, 0, 0, 1});
        isim_gfx_pop_shadow_group((double[]){0, 0, 0, .12}, blur, 0, offset);
        // The same side outline as an opaque card, clipped outside the translucent material.
        if (!dark) sheet_outline(b, radii, px);
        isim_gfx_restore();
        isim_gfx_corner_curve(curve);
        return;
    }
    if (dark) return;
    int curve = isim_gfx_corner_curve(1);
    isim_gfx_save();
    sheet_exterior(b, radii, MAX(2 * px, .5));
    sheet_outline(b, radii, px);
    isim_gfx_restore();
    isim_gfx_corner_curve(curve);
}
@end

/* .partialCurl: a snapshot of the presenter lifted off its top edge; only the lifted page takes touches (a tap
   dismisses), the presented content below it stays usable */
extern CATransform3D isim_ui_rotation3d(double angle, int axis, CGSize s);
extern void isim_ui_animate_rotation(UIView *v, int axis, double from, double to, double duration, int easing, void (^done)(void));
static const double kCurlAngle = -1.15;
@interface __IsimCurlView : UIView
@property (nonatomic) CGFloat visibleHeight;
@end
@implementation __IsimCurlView
- (BOOL)pointInside:(CGPoint)p withEvent:(UIEvent *)e { return p.y >= 0 && p.y < _visibleHeight && p.x >= 0 && p.x < self.bounds.size.width; }
/* where the page's bottom edge appears with the transform (perspective included) */
- (void)_isim_updateVisible {
    CGSize s = self.bounds.size; CATransform3D t = self.layer.transform;
    double y = s.height / 2, w = y * t.m24 + t.m44, yy = (y * t.m22 + t.m42) / (w != 0 ? w : 1);
    _visibleHeight = s.height / 2 + yy;
}
@end

/* ================= a presentation ================= */
enum { P_FULL, P_SHEET, P_POPOVER, P_FORMCARD };          /* layout kinds */
@interface __IsimPresentation () <UIGestureRecognizerDelegate>
@property (nonatomic, weak) UIViewController *presenter;
@property (nonatomic, strong) UIViewController *presented;
@property (nonatomic, strong) UIPresentationController *pc;
@property (nonatomic, strong) UIView *curl;                     /* .partialCurl: the presenter's lifted page */
@property (nonatomic) UIModalPresentationStyle style;            /* after adaptation */
@property (nonatomic) int kind;
@property (nonatomic, strong) __IsimTransitionView *container;
@property (nonatomic, strong) UIView *dim;
@property (nonatomic, strong) __IsimPopoverView *popoverCard;
@property (nonatomic, strong) __IsimGrabber *grabber;
@property (nonatomic, strong) __IsimSheetEdge *edge;
@property (nonatomic, strong) __IsimSheetDrag *drag;
@property (nonatomic, weak) UIView *behind;                     /* sheet card stack: the presenter's top view */
@property (nonatomic, strong) UIColor *windowBG; @property (nonatomic) BOOL behindClipped; @property (nonatomic) CGFloat behindRadius;
@property (nonatomic, weak) UIViewController *coveredRoot;     /* .fullScreen/.currentContext: disappears underneath */
@property (nonatomic, strong) __IsimTransitionContext *context;
@property (nonatomic, strong) id<UIViewControllerInteractiveTransitioning> interaction;
@property (nonatomic) CGFloat sheetTop, dragStartTop;
@property (nonatomic) BOOL dismissing, presentingNow;
@property (nonatomic, weak) id<__IsimSheetPreferences> swiftUISheet;
@property (nonatomic, strong) UIView *covered;                  /* the covered presenter's view, and its place during a transition */
@property (nonatomic, weak) UIView *coveredSuper; @property (nonatomic) NSUInteger coveredIndex;
@property (nonatomic) CGRect coveredBounds; @property (nonatomic) CGPoint coveredCenter;
- (void)layoutContainer;
- (BOOL)passesTouchesAt:(CGPoint)pt;
- (void)tappedOutside;
- (BOOL)dragAcceptsTouch:(UITouch *)t heldScroll:(UIScrollView * __strong *)held;
- (void)sheetDragged:(__IsimSheetDrag *)g;
@end
/* the traits a presented controller inherits: its presenter's, with its presentation controller's overrides */
UITraitCollection *isim_ui_presented_traits(UIViewController *vc, UIViewController *presenter) {
    __IsimPresentation *p = objc_getAssociatedObject(vc, &kPresentation);
    UIPresentationController *pc = p.pc ?: objc_getAssociatedObject(vc, &kPC);
    UITraitCollection *traits = presenter.traitCollection;
    if (p && (p.kind == P_SHEET || p.kind == P_FORMCARD || p.kind == P_POPOVER))
        traits = [UITraitCollection traitCollectionWithTraitsFromCollections:@[traits,
            [UITraitCollection traitCollectionWithUserInterfaceLevel:UIUserInterfaceLevelElevated]]];
    return pc ? [pc _isim_applyTraitOverrides:traits] : traits;
}

@implementation __IsimTransitionView
- (void)layoutSubviews {
    __IsimPresentation *p = self.presentation;
    [p.pc containerViewWillLayoutSubviews];
    [super layoutSubviews];
    [p layoutContainer];
    [p.pc containerViewDidLayoutSubviews];
}
/* below an undimmed sheet detent, and outside a popover's card, touches go through to the presenter */
- (UIView *)hitTest:(CGPoint)pt withEvent:(UIEvent *)e {
    UIView *h = [super hitTest:pt withEvent:e];
    __IsimPresentation *p = self.presentation;
    if ((h == self || h == p.dim) && [p passesTouchesAt:pt]) return nil;
    return h;
}
- (void)touchesEnded:(NSSet *)t withEvent:(UIEvent *)e { [self.presentation tappedOutside]; }
@end

static UIView *top_view(UIViewController *vc);
@implementation __IsimPresentation {
    UIView *_dimmed;                                           /* the page this sheet dims */
}
/* ---- geometry ---- */
- (CGFloat)H { return _container.bounds.size.height; }
- (CGFloat)largeTop { return isim_ui_device()->safe_top + (isim_ui_glass() ? 0 : 10); }
- (UISheetPresentationController *)sheet { return [_pc isKindOfClass:[UISheetPresentationController class]] ? (UISheetPresentationController *)_pc : nil; }
/* detent tops (y of the sheet's top edge), sorted from the top (largest) down, with their identifiers */
- (NSArray<NSArray *> *)detentTops {
    UISheetPresentationController *s = [self sheet];
    __IsimDetentContext *ctx = [__IsimDetentContext new];
    ctx.containerTraitCollection = _container.traitCollection;
    CGFloat H = [self H], large = H - [self largeTop];
    BOOL glass = glass_phone_sheet();
    CGFloat width = _container.bounds.size.width, bottom = glass ? _container.window.safeAreaInsets.bottom : 0;
    ctx.maximumDetentValue = MAX(0, large - bottom);
    ctx.mediumValue = glass ? sheet_medium_value(H, width, bottom, medium_lift()) : floor(isim_ui_device()->height / 2) + medium_lift();
    NSMutableArray *out = [NSMutableArray array];
    for (UISheetPresentationControllerDetent *d in s.detents ?: @[[UISheetPresentationControllerDetent largeDetent]]) {
        CGFloat v = [d resolvedValueInContext:ctx];
        if (v == UISheetPresentationControllerDetentInactive || v <= 0) continue;
        CGFloat top = glass ? sheet_top(H, width, [self largeTop], bottom, v, isim_ui_device()->scale) : H - v;
        [out addObject:@[@(top), d.identifier ?: @""]];
    }
    if (!out.count) [out addObject:@[@(H - large), UISheetPresentationControllerDetentIdentifierLarge]];
    [out sortUsingComparator:^NSComparisonResult(NSArray *a, NSArray *b) { return [a[0] compare:b[0]]; }];
    return out;
}
- (CGFloat)topForIdentifier:(NSString *)ident {
    NSArray *tops = [self detentTops];
    for (NSArray *t in tops) if ([t[1] isEqualToString:ident ?: @""]) return [t[0] doubleValue];
    return [tops.lastObject[0] doubleValue];                       /* default: the smallest detent */
}
- (NSString *)identifierForTop:(CGFloat)top { for (NSArray *t in [self detentTops]) if (fabs([t[0] doubleValue] - top) < 0.5) return t[1]; return nil; }
- (CGRect)presentedFrame {
    CGRect b = _container.bounds;
    switch (_kind) {
    case P_SHEET: {
        CGFloat inset = isim_ui_glass() && _sheetTop > [self largeTop] ? MIN(sheet_margin, _sheetTop - [self largeTop]) : 0;
        return CGRectMake(inset, _sheetTop, b.size.width - 2*inset, MAX(0, b.size.height - _sheetTop - inset));
    }
    case P_FORMCARD: {
        BOOL form = _style == UIModalPresentationFormSheet;
        CGSize pref = _presented.preferredContentSize;
        const struct isim_device *d = isim_ui_device();
        CGFloat w = form ? (pref.width > 0 ? pref.width : 540) : MIN(b.size.width - 80, 704);
        CGFloat h = form ? (pref.height > 0 ? pref.height : MIN(620, b.size.height - 80)) : b.size.height - 2 * (d->safe_top + 24);
        UISheetPresentationControllerPlacement place = [_pc isKindOfClass:[UISheetPresentationController class]] ? ((UISheetPresentationController *)_pc).preferredPlacement : 0;
        BOOL rtl = _container.effectiveUserInterfaceLayoutDirection == UIUserInterfaceLayoutDirectionRightToLeft;
        if (place == UISheetPresentationControllerPlacementLeading || place == UISheetPresentationControllerPlacementTrailing) {   /* iOS 27 */
            w = MIN(w, 440);
            BOOL left = (place == UISheetPresentationControllerPlacementLeading) != rtl;
            return CGRectMake(left ? 20 : b.size.width - w - 20, floor((b.size.height - h) / 2), w, h);
        }
        return CGRectMake(floor((b.size.width - w) / 2), floor((b.size.height - h) / 2), w, h);
    }
    case P_POPOVER: return [self popoverContentFrame];
    default: return _pc ? _pc.frameOfPresentedViewInContainerView : b;
    }
}

/* ---- sheet state ---- */
- (CGFloat)dimMax { return !isim_ui_glass() ? 0.3 : (isim_ui_style() == UIUserInterfaceStyleDark ? 0.48 : 0.2); }
/* like UIKit: the tint of a page that a sheet dims is gray, and its bar buttons lose their glass (isim_ui_behind_sheet) */
- (void)dimPresenter:(BOOL)on {
    if (on == (_dimmed != nil)) return;
    UIView *v = on ? top_view(_presenter) : _dimmed;
    _dimmed = on ? v : nil;
    [v _isim_dimForSheet:on];
}
- (void)applySheetTop:(CGFloat)top {
    _sheetTop = top;
    UIView *v = _presented.view;
    CGRect f = [self presentedFrame];
    CGFloat grown = 1;
    // The floating sheet keeps its full layout width. Scale its entire contents about the centre.
    if (isim_ui_glass() && f.size.width > 0) {
        CGFloat width = MAX(f.size.width, _container.bounds.size.width), scale = f.size.width / width;
        CGFloat pixels = glass_phone_sheet() ? isim_ui_device()->scale : 1;
        CGFloat height = round(f.size.height * pixels / scale) / pixels, bottom = CGRectGetMaxY(f);
        CGFloat radius = isim_ui_device()->corner_radius, preferred = [self sheet].preferredCornerRadius;
        _edge.hidden = scale == 1;
        if (_swiftUISheet) {
            UIColor *background = _swiftUISheet._isim_sheetBackground;
            _grabber.systemBackground = !background;
            _edge.material = !background && !_edge.hidden;
            v.backgroundColor = background ?: (_edge.material ? UIColor.clearColor : sheet_page_background());
            if (background) _edge.hidden = YES;    /* explicit transparent backgrounds must see through the card */
            // The hosting controller's root should still reserve the full local home-indicator inset.
            // UIView already reserves the part of that inset intersecting the transformed card.
            CGFloat safe = _container.window.safeAreaInsets.bottom;
            CGFloat extra = MAX(0, safe - MAX(0, safe - f.origin.x) / scale);
            _presented.additionalSafeAreaInsets = UIEdgeInsetsMake(0, 0, extra, 0);
            v.layer.cornerRadius = preferred >= 0 ? preferred : 38;
        }
        v.layer.shadowOpacity = _edge.hidden || _edge.material ? 0 : .12;     /* only a floating sheet casts a shadow */
        _edge.frame = CGRectInset(CGRectMake(f.origin.x, bottom - height * scale, f.size.width, height * scale), -1, -1);
        BOOL attached = glass_phone_sheet() && scale == 1 && preferred < 0;
        if (preferred > 0 || (_swiftUISheet && preferred == 0) || (radius <= 0 && !attached)) {
            if (_swiftUISheet) { UICornerConfiguration *none = nil; v.cornerConfiguration = none; }
            _edge.topRadius = _edge.bottomRadius = v.layer.cornerRadius * scale;
        } else {
            // A floating card follows the screen's corners. At full width the
            // sheet fills its window all the way to the bottom edge.
            CGFloat lower = attached ? 0 : MAX(v.layer.cornerRadius, radius - f.origin.x);
            v.cornerConfiguration = [UICornerConfiguration configurationWithUniformTopRadius:[UICornerRadius fixedRadius:v.layer.cornerRadius]
                                                                         uniformBottomRadius:[UICornerRadius fixedRadius:lower]];
            _edge.topRadius = v.layer.cornerRadius * scale; _edge.bottomRadius = lower * scale;
        }
        grown = scale;
        f = CGRectMake(0, bottom - height * scale / 2 - height / 2, width, height);
        CGAffineTransform t = CGAffineTransformMakeScale(scale, scale);
        if (!CGAffineTransformEqualToTransform(v.transform, t)) v.transform = t;
    }
    v.frame = f;
    if (isim_ui_glass()) {
        CGFloat px = isim_ui_device()->scale, grip = 60 * grown, start = CGRectGetMidY(f) - f.size.height * grown / 2;
        // Snap the two edges separately after scaling the four-point grabber with the card.
        CGFloat y = round((start + 6 * grown) * px) / px, end = round((start + 10 * grown) * px) / px;
        _grabber.frame = CGRectMake(CGRectGetMidX(f) - grip / 2, y, grip, end - y);
    } else _grabber.frame = CGRectMake(floor(CGRectGetMidX(f) - 18), top + 5, 36, 5);
    NSArray *tops = [self detentTops];
    CGFloat H = [self H], smallest = [tops.lastObject[0] doubleValue], large = [tops.firstObject[0] doubleValue];
    /* dimming: off at or below the largest undimmed detent, ramping up towards the next larger detent */
    NSString *und = [self sheet].largestUndimmedDetentIdentifier;
    CGFloat dim;
    if (_swiftUISheet && [und isEqualToString:UISheetPresentationControllerDetentIdentifierLarge]) dim = 0;
    else if (und) {
        CGFloat ut = [self topForIdentifier:und], next = ut;
        for (NSArray *t in tops) if ([t[0] doubleValue] < ut - 0.5) next = [t[0] doubleValue];
        dim = ut - next < 1 ? 0 : [self dimMax] * fmin(1, fmax(0, (ut - top) / (ut - next)));
    } else dim = [self dimMax] * fmin(1, fmax(0, (H - top) / fmax(1, H - smallest)));
    /* card stack: the presenter shrinks as the sheet reaches the large detent */
    UIView *behind = _behind;
    if (behind) {
        CGFloat ref = (tops.count > 1 ? [tops[1][0] doubleValue] : H);
        CGFloat q = ref - large < 1 ? 1 : fmin(1, fmax(0, (ref - top) / (ref - large)));
        const struct isim_device *d = isim_ui_device();
        CGFloat W = _container.bounds.size.width, sc = (W - 32) / W, ty = (d->safe_top - 6) - H * (1 - sc) / 2;
        CGFloat s = 1 - (1 - sc) * q;
        behind.transform = CGAffineTransformTranslate(CGAffineTransformMakeScale(s, s), 0, ty * q / s);
        behind.layer.cornerRadius = 10 * q; behind.layer.cornerCurve = kCACornerCurveContinuous;
        dim = fmin(dim, 0.12 + ([self dimMax] - 0.12) * (1 - q));
    }
    _dim.alpha = dim;
    if (isim_ui_glass()) [self dimPresenter:dim >= .01 && !_dismissing];
}
- (void)sheetDetentsChanged:(BOOL)animated {
    if (_kind != P_SHEET || !_container || _dismissing || _presentingNow) return;
    CGFloat top = [self topForIdentifier:[self sheet].selectedDetentIdentifier];
    if (animated) isim_ui_animate(0.45, 0, 0, 1, 0.9, 0, ^{ [self applySheetTop:top]; }, nil);
    else [UIView performWithoutAnimation:^{ [self applySheetTop:top]; }];
    _grabber.indicatorHidden = ![self sheet].prefersGrabberVisible;
    _grabber.hidden = !_swiftUISheet && _grabber.indicatorHidden;
}
- (BOOL)passesTouchesAt:(CGPoint)pt {
    if (_kind == P_SHEET) return _dim.alpha < 0.01;
    if (_kind == P_FULL) {         /* an over-full-screen view that declines a point (isim SwiftUI sheets with background interaction) */
        UIView *v = _presented.viewIfLoaded;
        if ([v respondsToSelector:@selector(_isim_passesTouchesOutsideContent)] && ((BOOL (*)(id, SEL))objc_msgSend)(v, @selector(_isim_passesTouchesOutsideContent))
            && ![v hitTest:[_container convertPoint:pt toView:v] withEvent:nil]) return YES;
    }
    if (_kind == P_POPOVER)
        for (UIView *v in ((UIPopoverPresentationController *)_pc).passthroughViews) if (CGRectContainsPoint([v convertRect:v.bounds toView:_container], pt)) return YES;
    return NO;
}
- (void)tappedOutside {
    if (_dismissing || _presentingNow) return;
    if ((_kind == P_SHEET && _dim.alpha >= 0.01) || _kind == P_FORMCARD) { [self userDismissAttempt]; return; }
    if (_kind == P_POPOVER) {
        UIPopoverPresentationController *pop = (UIPopoverPresentationController *)_pc;
        id<UIPopoverPresentationControllerDelegate> d = pop.delegate;
        if ([d respondsToSelector:@selector(popoverPresentationControllerShouldDismissPopover:)] && ![d popoverPresentationControllerShouldDismissPopover:pop]) return;
        [self userDismissAttempt];
    }
}
static __IsimPresentation *leaving(UIViewController *caller);
static void close_presentation(__IsimPresentation *p, BOOL animated, void (^done)(void));
/* swipe down / tap outside: ask the delegate, then dismiss (or report the attempt for modal-in-presentation) */
- (void)userDismissAttempt {
    id<UIAdaptivePresentationControllerDelegate> d = _pc.delegate;
    if (_presented.isModalInPresentation || ([d respondsToSelector:@selector(presentationControllerShouldDismiss:)] && ![d presentationControllerShouldDismiss:_pc])) {
        if ([d respondsToSelector:@selector(presentationControllerDidAttemptToDismiss:)]) [d presentationControllerDidAttemptToDismiss:_pc];
        if (_kind == P_SHEET) isim_ui_animate(0.45, 0, 0, 1, 0.85, 0, ^{ [self applySheetTop:[self topForIdentifier:[self sheet].selectedDetentIdentifier]]; }, nil);
        return;
    }
    if ([d respondsToSelector:@selector(presentationControllerWillDismiss:)]) [d presentationControllerWillDismiss:_pc];
    UIPresentationController *pc = _pc;
    void (^done)(void) = ^{
        if ([d respondsToSelector:@selector(presentationControllerDidDismiss:)]) [d presentationControllerDidDismiss:pc];
        if ([pc isKindOfClass:[UIPopoverPresentationController class]]) {
            id<UIPopoverPresentationControllerDelegate> pd = (id)d;
            if ([pd respondsToSelector:@selector(popoverPresentationControllerDidDismissPopover:)]) [pd popoverPresentationControllerDidDismissPopover:(UIPopoverPresentationController *)pc];
        }
    };
    if (leaving(_presented)) close_presentation(self, YES, done);      /* this level, not the one still leaving above it */
    else [_presented dismissViewControllerAnimated:YES completion:done];
}

/* ---- sheet dragging ---- */
- (BOOL)atLargestDetent { return fabs(_sheetTop - [[self detentTops].firstObject[0] doubleValue]) < 1; }
/* iPad sheets (centered cards): follow the finger down, then dismiss or spring back */
- (void)cardDragged:(__IsimSheetDrag *)g {
    UIView *v = _presented.view;
    CGRect home = [self presentedFrame];
    CGFloat dy = [g translationInView:_container].y;
    dy = dy > 0 ? (_presented.isModalInPresentation ? 18 * log1p(dy / 18) : dy) : -12 * log1p(-dy / 12);
    if (g.state == UIGestureRecognizerStateBegan || g.state == UIGestureRecognizerStateChanged) {
        [UIView performWithoutAnimation:^{ v.frame = CGRectOffset(home, 0, dy); }];
        return;
    }
    CGFloat vy = g.state == UIGestureRecognizerStateEnded ? [g velocityInView:_container].y : 0;
    if (g.state == UIGestureRecognizerStateEnded && (dy > home.size.height * 0.25 || vy > 900)) { [self userDismissAttempt]; if (!_dismissing) isim_ui_animate(0.45, 0, 0, 1, 0.85, 0, ^{ v.frame = home; }, nil); return; }
    isim_ui_animate(0.45, 0, 0, 1, 0.85, 0, ^{ v.frame = home; }, nil);
}
- (void)sheetDragged:(__IsimSheetDrag *)g {
    if (_dismissing || _presentingNow) return;
    if (_kind == P_FORMCARD) { [self cardDragged:g]; return; }
    CGFloat dy = [g translationInView:_container].y;
    NSArray *tops = [self detentTops];
    CGFloat large = [tops.firstObject[0] doubleValue], smallest = [tops.lastObject[0] doubleValue];
    if (g.state == UIGestureRecognizerStateBegan) _dragStartTop = _sheetTop;
    CGFloat top = _dragStartTop + dy;
    if (top < large) top = large - 18 * log1p((large - top) / 18);                       /* rubber band above the largest detent */
    BOOL modal = _presented.isModalInPresentation;
    if (top > smallest && modal) top = smallest + 18 * log1p((top - smallest) / 18);
    if (g.state == UIGestureRecognizerStateBegan || g.state == UIGestureRecognizerStateChanged) {
        [UIView performWithoutAnimation:^{ [self applySheetTop:top]; }];
        return;
    }
    UIScrollView *held = g.heldScroll; if (held) { held.scrollEnabled = YES; g.heldScroll = nil; }
    CGFloat vy = g.state == UIGestureRecognizerStateEnded ? [g velocityInView:_container].y : 0;
    CGFloat projected = top + vy * 0.2;
    CGFloat H = [self H];
    if (g.state == UIGestureRecognizerStateEnded && projected > smallest + (H - smallest) * 0.5 && (top > smallest + 20 || vy > 900)) {
        [self userDismissAttempt];
        return;
    }
    NSString *ident = nil; CGFloat best = CGFLOAT_MAX;
    for (NSArray *t in tops) { CGFloat d = fabs([t[0] doubleValue] - projected); if (d < best) { best = d; ident = t[1]; } }
    UISheetPresentationController *s = [self sheet];
    BOOL changed = ![ident isEqualToString:s.selectedDetentIdentifier ?: tops.lastObject[1]];
    CGFloat target = [self topForIdentifier:ident];
    if (changed) {
        [s _isim_select:ident];
        id<UISheetPresentationControllerDelegate> d = s.delegate;
        if ([d respondsToSelector:@selector(sheetPresentationControllerDidChangeSelectedDetentIdentifier:)]) [d sheetPresentationControllerDidChangeSelectedDetentIdentifier:s];
        NSLog(@"isim: sheet detent %@", ident);
    }
    isim_ui_animate(0.45, 0, 0, 1, 0.9, 0, ^{ [self applySheetTop:target]; }, nil);
}
/* which touches move the sheet: the top area, content that does not scroll, and scroll views while the sheet can still
   expand (prefersScrollingExpandsWhenScrolledToEdge) */
- (BOOL)dragAcceptsTouch:(UITouch *)t heldScroll:(UIScrollView * __strong *)held {
    UIView *v = _presented.view;
    CGPoint p = [t locationInView:v];
    if (p.y <= 64) return YES;
    UIScrollView *sv = nil;
    for (UIView *x = t.view; x && x != v; x = x.superview) if ([x isKindOfClass:[UIScrollView class]]) { sv = (UIScrollView *)x; break; }
    if (!sv) return YES;
    UISheetPresentationController *s = [self sheet];
    if (s.prefersScrollingExpandsWhenScrolledToEdge && ![self atLargestDetent] && sv.contentOffset.y <= -sv.adjustedContentInset.top + 0.5) { *held = sv; return YES; }
    return NO;
}

/* ---- popover geometry ---- */
- (CGRect)anchorRect {
    return [(UIPopoverPresentationController *)_pc _isim_anchorInView:_container fallback:_presenter.view];
}
- (CGRect)popoverCardFrame {
    UIPopoverPresentationController *pop = (UIPopoverPresentationController *)_pc;
    CGRect b = _container.bounds, a = [self anchorRect];
    const struct isim_device *d = isim_ui_device();
    UIEdgeInsets m = pop.popoverLayoutMargins;
    CGRect safe = CGRectMake(m.left, d->safe_top + m.top - 4, b.size.width - m.left - m.right, b.size.height - d->safe_top - d->safe_bottom - m.top - m.bottom + 8);
    CGSize want = _presented.preferredContentSize;
    if (want.width <= 0) want.width = 320;
    if (want.height <= 0) want.height = 400;
    if (safe.size.width <= 0 || safe.size.height <= 0) safe = UIEdgeInsetsInsetRect(b, _container.safeAreaInsets);
    UIPopoverArrowDirection perm = CGRectIsNull(a) ? 0 : (pop.permittedArrowDirections ?: UIPopoverArrowDirectionAny);
    CGFloat below = CGRectGetMaxY(safe) - CGRectGetMaxY(a) - ARROW, above = a.origin.y - safe.origin.y - ARROW;
    CGFloat right = CGRectGetMaxX(safe) - CGRectGetMaxX(a) - ARROW, left = a.origin.x - safe.origin.x - ARROW;
    UIPopoverArrowDirection dir = UIPopoverArrowDirectionUnknown;
    if ((perm & UIPopoverArrowDirectionUp) && below >= MIN(want.height, 200)) dir = UIPopoverArrowDirectionUp;
    else if ((perm & UIPopoverArrowDirectionDown) && above >= MIN(want.height, 200)) dir = UIPopoverArrowDirectionDown;
    else if ((perm & UIPopoverArrowDirectionLeft) && right >= MIN(want.width, 200)) dir = UIPopoverArrowDirectionLeft;
    else if ((perm & UIPopoverArrowDirectionRight) && left >= MIN(want.width, 200)) dir = UIPopoverArrowDirectionRight;
    /* Keep isim's vertical fallback for a small source near an edge.
       For a constrained card, accept half the usual 200 pt minimum. */
    else if (!CGRectIsNull(a) && MAX(below, above) >= MIN(want.height, 100))
        dir = below >= above ? UIPopoverArrowDirectionUp : UIPopoverArrowDirectionDown;
    else {
        /* A missing source or a list covering almost the entire screen
           leaves no useful space for the card on either side. */
        CGFloat w = MIN(want.width, safe.size.width), h = MIN(want.height, safe.size.height);
        pop.arrowDirection = _popoverCard.arrow = UIPopoverArrowDirectionUnknown;
        _popoverCard.arrowOffset = 0;
        return CGRectMake(CGRectGetMidX(safe) - w / 2, CGRectGetMidY(safe) - h / 2, w, h);
    }
    pop.arrowDirection = dir;
    CGFloat w = MIN(want.width, safe.size.width), h;
    CGRect f;
    if (dir == UIPopoverArrowDirectionUp || dir == UIPopoverArrowDirectionDown) {
        h = MIN(want.height, dir == UIPopoverArrowDirectionUp ? below : above);
        CGFloat x = fmin(fmax(safe.origin.x, CGRectGetMidX(a) - w / 2), CGRectGetMaxX(safe) - w);
        f = dir == UIPopoverArrowDirectionUp ? CGRectMake(x, CGRectGetMaxY(a), w, h + ARROW) : CGRectMake(x, a.origin.y - h - ARROW, w, h + ARROW);
        _popoverCard.arrowOffset = fmin(fmax(20, CGRectGetMidX(a) - x), w - 20);
    } else {
        w = MIN(want.width, dir == UIPopoverArrowDirectionLeft ? right : left); h = MIN(want.height, safe.size.height);
        CGFloat y = fmin(fmax(safe.origin.y, CGRectGetMidY(a) - h / 2), CGRectGetMaxY(safe) - h);
        f = dir == UIPopoverArrowDirectionLeft ? CGRectMake(CGRectGetMaxX(a), y, w + ARROW, h) : CGRectMake(a.origin.x - w - ARROW, y, w + ARROW, h);
        _popoverCard.arrowOffset = fmin(fmax(20, CGRectGetMidY(a) - y), h - 20);
    }
    _popoverCard.arrow = dir;
    return f;
}
- (CGRect)popoverContentFrame {
    CGRect f = _popoverCard.frame;
    Class bg = ((UIPopoverPresentationController *)_pc).popoverBackgroundViewClass;
    if (bg) f = UIEdgeInsetsInsetRect(f, [bg contentViewInsets]);       /* a custom background: its content insets */
    switch (_popoverCard.arrow) {
    case UIPopoverArrowDirectionUp: return CGRectMake(f.origin.x, f.origin.y + ARROW, f.size.width, f.size.height - ARROW);
    case UIPopoverArrowDirectionDown: return CGRectMake(f.origin.x, f.origin.y, f.size.width, f.size.height - ARROW);
    case UIPopoverArrowDirectionLeft: return CGRectMake(f.origin.x + ARROW, f.origin.y, f.size.width - ARROW, f.size.height);
    case UIPopoverArrowDirectionRight: return CGRectMake(f.origin.x, f.origin.y, f.size.width - ARROW, f.size.height);
    default: return f;
    }
}
- (void)layoutContainer {
    if (_presentingNow || _dismissing) return;
    if (_kind == P_POPOVER) { _popoverCard.frame = [self popoverCardFrame]; _presented.view.frame = [self popoverContentFrame]; [_popoverCard setNeedsDisplay]; [_popoverCard _isim_layoutBackground]; }
    else if (_kind == P_SHEET) {
        /* Resolve the selected detent again after a resize. During a drag the sheet can be between detents. */
        if (_drag.state == UIGestureRecognizerStateBegan || _drag.state == UIGestureRecognizerStateChanged)
            [UIView performWithoutAnimation:^{ [self applySheetTop:self.sheetTop]; }];
        else [self sheetDetentsChanged:NO];
    } else if (!_context.animator) _presented.view.frame = [self presentedFrame];
}

/* ---- presenting ---- */
static UIView *top_view(UIViewController *vc) { UIView *v = vc.view, *w = v.window; while (v.superview && v.superview != w) v = v.superview; return v; }
/* the controller whose view a presentation covers: the top of the presenter's hierarchy, or for the current-context
   styles the nearest one that defines a presentation context */
UIViewController *isim_ui_presentation_host(UIViewController *vc, UIModalPresentationStyle style) {
    BOOL contextStyle = style == UIModalPresentationCurrentContext || style == UIModalPresentationOverCurrentContext;
    if (contextStyle) for (UIViewController *x = vc; x; x = x.parentViewController) if (x.definesPresentationContext) return x;
    UIViewController *c = vc;
    while (c.parentViewController) c = c.parentViewController;
    return c;
}
/* a custom animator may move a covered presenter's view (its from or to view) into the container: put it back afterwards */
- (void)rememberCovered {
    UIView *v = _coveredRoot ? _presenter.view : nil;
    _covered = v; _coveredSuper = v.superview;
    if (!v.superview) return;
    _coveredIndex = [v.superview.subviews indexOfObjectIdenticalTo:v]; _coveredBounds = v.bounds; _coveredCenter = v.center;
}
- (void)returnCovered {
    UIView *v = _covered, *to = _coveredSuper;
    _covered = nil;
    if (!to || v.superview == to || ![v isDescendantOfView:_container]) return;
    [UIView performWithoutAnimation:^{
        [to insertSubview:v atIndex:MIN(self.coveredIndex, to.subviews.count)];
        v.bounds = self.coveredBounds; v.center = self.coveredCenter;
    }];
}
- (void)present:(BOOL)animated done:(void (^)(void))done {
    UIViewController *presenter = _presenter, *vc = _presented;
    UIWindow *w = presenter.view.window;
    BOOL contextStyle = _style == UIModalPresentationCurrentContext || _style == UIModalPresentationOverCurrentContext;
    UIViewController *ctxRoot = isim_ui_presentation_host(presenter, _style);
    CGRect cf = contextStyle ? [ctxRoot.view convertRect:ctxRoot.view.bounds toView:w] : w.bounds;
    __IsimTransitionView *c = [[__IsimTransitionView alloc] initWithFrame:cf];
    c.presentation = self;
    if (!contextStyle) c.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    c.accessibilityIdentifier = @"isim-presentation";
    _container = c; _pc.containerView = c;
    if (_kind == P_FULL && _pc.shouldRemovePresentersView) _coveredRoot = ctxRoot;
    [self rememberCovered];
    [w addSubview:c];
    UIView *v = vc.view;
    if (!v.backgroundColor && _kind != P_POPOVER) v.backgroundColor = UIColor.systemBackgroundColor;
    _presentingNow = YES;
    __IsimTransitionContext *ctx = [__IsimTransitionContext new];          /* the transition coordinator during WillBegin */
    ctx.containerView = c; ctx.animated = animated; ctx.presentationStyle = _style;
    ctx.fromVC = presenter; ctx.toVC = vc;
    ctx.toView = _pc.presentedView ?: v; ctx.fromView = _pc.shouldRemovePresentersView ? presenter.view : nil;
    ctx.fromInitial = ctx.fromFinal = [presenter.view convertRect:presenter.view.bounds toView:c];
    _context = ctx;
    __weak __IsimPresentation *wp = self;
    ctx.onComplete = ^(BOOL completed) { [wp finishPresenting:completed done:done]; };
    [_pc presentationTransitionWillBegin];
    [vc _isim_appear:YES];

    id<UIViewControllerTransitioningDelegate> td = vc.transitioningDelegate;
    id<UIViewControllerAnimatedTransitioning> anim = [td respondsToSelector:@selector(animationControllerForPresentedController:presentingController:sourceController:)]
        ? [td animationControllerForPresentedController:vc presentingController:presenter sourceController:presenter] : nil;
    if (anim && _kind == P_FULL) {                        /* custom animator: it adds the view and calls completeTransition */
        ctx.animator = anim;
        ctx.toFinal = [self presentedFrame];
        ctx.duration = [anim transitionDuration:ctx];
        id<UIViewControllerInteractiveTransitioning> inter = [td respondsToSelector:@selector(interactionControllerForPresentation:)] ? [td interactionControllerForPresentation:anim] : nil;
        NSLog(@"isim: custom presentation transition%@", inter ? @" (interactive)" : @"");
        if (inter) { ctx.interactive = YES; _interaction = inter; [inter startInteractiveTransition:ctx]; }
        else { [anim animateTransition:ctx]; [ctx _isim_runAlongside]; }
        return;
    }
    switch (_kind) {
    case P_SHEET: [self presentSheet:animated]; break;
    case P_POPOVER: [self presentPopover:animated]; break;
    case P_FORMCARD: [self presentCard:animated]; break;
    default: [self presentFull:animated]; break;
    }
}
/* full screen / over context: slide up, fade, flip (3D) or partial curl */
- (void)presentFull:(BOOL)animated {
    UIView *c = _container, *v = _pc.presentedView ?: _presented.view;
    CGRect end = [self presentedFrame];
    __IsimTransitionContext *ctx = _context;
    ctx.toFinal = end;
    [UIView performWithoutAnimation:^{ v.frame = end; v.alpha = 1; v.transform = CGAffineTransformIdentity; }];
    if (CGRectEqualToRect(end, c.bounds)) v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    [c addSubview:v];
    void (^complete)(BOOL) = ^(BOOL f) { [ctx completeTransition:YES]; };
    UIModalTransitionStyle ts = _presented.modalTransitionStyle;
    if (!animated) { ctx.duration = 0; [ctx _isim_runAlongside]; dispatch_async(dispatch_get_main_queue(), ^{ complete(YES); }); return; }
    if (ts == UIModalTransitionStyleCrossDissolve) {
        ctx.duration = 0.35;
        [UIView performWithoutAnimation:^{ v.alpha = 0; }];
        isim_ui_animate(0.35, 0, 0, 0, 0, 0, ^{ v.alpha = 1; }, complete);
    } else if (ts == UIModalTransitionStyleFlipHorizontal) {
        /* the presenter turns away about its vertical axis (perspective), then the presented view turns in */
        ctx.duration = 0.6;
        UIView *behind = top_view(_presenter);
        if (behind == c) behind = nil;
        v.hidden = YES;
        void (^turnIn)(void) = ^{
            behind.hidden = YES;
            v.hidden = NO;
            isim_ui_animate_rotation(v, 0, M_PI_2, 0, 0.3, 1, ^{ [v.layer removeAnimationForKey:@"isim.rotation"]; behind.hidden = NO; complete(YES); });
        };
        if (behind) isim_ui_animate_rotation(behind, 0, 0, -M_PI_2, 0.3, 0, ^{ [behind.layer removeAnimationForKey:@"isim.rotation"]; turnIn(); });
        else turnIn();
    } else if (ts == UIModalTransitionStylePartialCurl && top_view(_presenter) != c && top_view(_presenter)) {
        /* adapted: the presenter's page lifts off its top edge (rigid, not curved) and stays up over the presented view */
        ctx.duration = 0.5;
        UIView *behind = top_view(_presenter);
        __IsimCurlView *curl = [[__IsimCurlView alloc] initWithFrame:c.bounds];
        curl.accessibilityIdentifier = @"isim-partial-curl";
        UIView *snap = [behind snapshotViewAfterScreenUpdates:NO];
        snap.frame = curl.bounds; snap.userInteractionEnabled = NO;
        [curl addSubview:snap];
        curl.visibleHeight = c.bounds.size.height;
        __weak UIViewController *presented = _presented;
        [curl addGestureRecognizer:[[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(_isim_curlTapped)]];
        [c addSubview:curl];
        self.curl = curl;
        (void)presented;
        isim_ui_animate_rotation(curl, 1, 0, kCurlAngle, 0.5, 2, ^{
            curl.layer.transform = isim_ui_rotation3d(kCurlAngle, 1, curl.bounds.size);
            [curl.layer removeAnimationForKey:@"isim.rotation"];
            [curl _isim_updateVisible];
            NSLog(@"isim: partial curl up (%.0f pt of the page left)", curl.visibleHeight);
            complete(YES);
        });
    } else {
        ctx.duration = 0.5;
        [UIView performWithoutAnimation:^{ v.frame = CGRectOffset(end, 0, c.bounds.size.height); }];
        isim_ui_animate(0.5, 0, 0, 1, 1.0, 0, ^{ v.frame = end; }, complete);
    }
    [ctx _isim_runAlongside];
}
/* iPad form/page sheet: a centered card over a dimming view */
- (void)_isim_curlTapped { NSLog(@"isim: partial curl tapped: dismissing"); [_presented dismissViewControllerAnimated:YES completion:nil]; }
- (void)presentCard:(BOOL)animated {
    UIView *c = _container, *v = _presented.view;
    _dim = [[UIView alloc] initWithFrame:c.bounds];
    _dim.backgroundColor = UIColor.blackColor; _dim.alpha = 0;
    _dim.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    [c addSubview:_dim];
    CGRect end = [self presentedFrame];
    v.autoresizingMask = UIViewAutoresizingNone; v.layer.cornerRadius = isim_ui_glass() ? 26 : 10; v.layer.cornerCurve = kCACornerCurveContinuous; v.clipsToBounds = YES;
    [c addSubview:v];
    _drag = [[__IsimSheetDrag alloc] initWithTarget:self action:@selector(sheetDragged:)];
    _drag.presentation = self;
    [v addGestureRecognizer:_drag];
    [UIView performWithoutAnimation:^{ v.frame = CGRectOffset(end, 0, c.bounds.size.height); }];
    __IsimTransitionContext *ctx = _context; ctx.duration = animated ? 0.5 : 0; ctx.toFinal = end;
    void (^anim)(void) = ^{ v.frame = end; self.dim.alpha = 0.3; };
    if (animated) isim_ui_animate(0.5, 0, 0, 1, 1.0, 0, anim, ^(BOOL f) { [ctx completeTransition:YES]; });
    else { [UIView performWithoutAnimation:anim]; dispatch_async(dispatch_get_main_queue(), ^{ [ctx completeTransition:YES]; }); }
    [ctx _isim_runAlongside];
}
/* iPhone sheet: detents, grabber, dimming, card stack */
- (void)presentSheet:(BOOL)animated {
    UIView *c = _container, *v = _presented.view;
    UISheetPresentationController *s = [self sheet];
    s._isim_p = self;
    // The app can replace the public delegate after presentation. Read SwiftUI's
    // private preferences only from the provider that supplied them.
    id provider = s.delegate;
    if (isim_ui_glass() && [provider respondsToSelector:@selector(_isim_sheetBackground)]) _swiftUISheet = provider;
    _dim = [[UIView alloc] initWithFrame:c.bounds];
    _dim.backgroundColor = UIColor.blackColor; _dim.alpha = 0;
    _dim.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    [c addSubview:_dim];
    if (_swiftUISheet) {
        _dim.accessibilityIdentifier = @"sheet-dim";
        v.accessibilityIdentifier = @"sheet-card";
    }
    v.autoresizingMask = UIViewAutoresizingNone;
    [v.layer _isim_setPanelCurve:NO];
    v.layer.cornerRadius = s.preferredCornerRadius > 0 ? s.preferredCornerRadius : isim_ui_glass() ? 38 : 10; v.layer.cornerCurve = kCACornerCurveContinuous; v.clipsToBounds = YES;   /* iOS 26: rounder sheets */
    v.layer.shadowColor = UIColor.blackColor.CGColor; v.layer.shadowOpacity = 0.12; v.layer.shadowRadius = 3; v.layer.shadowOffset = CGSizeMake(0, -1);
    if (isim_ui_glass()) {
        v.layer.shadowRadius = 18; v.layer.shadowOffset = CGSizeMake(0, 8);
        _edge = [__IsimSheetEdge new]; _edge.userInteractionEnabled = NO; _edge.accessibilityElementsHidden = YES;
        [c addSubview:_edge];
    }
    [c addSubview:v];
    _grabber = [__IsimGrabber new];
    _grabber.userInteractionEnabled = NO;
    // Preserve SwiftUI's scriptable drag target even when only the visual indicator is hidden.
    _grabber.indicatorHidden = !s.prefersGrabberVisible;
    _grabber.hidden = !_swiftUISheet && _grabber.indicatorHidden;
    _grabber.accessibilityIdentifier = _swiftUISheet ? @"sheet-grabber" : @"isim-sheet-grabber";
    [c addSubview:_grabber];
    _drag = [[__IsimSheetDrag alloc] initWithTarget:self action:@selector(sheetDragged:)];
    _drag.presentation = self;
    [v addGestureRecognizer:_drag];
    /* the presenter's top-level view becomes a card behind the first-level sheet */
    UIView *behind = top_view(_presenter);
    UIWindow *w = c.window;
    /* (with the glass look the page only dims: measured on iOS 27.3.1 with the large detent) */
    if (behind && !isim_ui_glass() && behind.superview == w && ![behind isKindOfClass:[__IsimTransitionView class]] && ![behind isKindOfClass:NSClassFromString(@"UIAlertController")]) {
        _behind = behind;
        /* A replacement sheet can arrive while its predecessor is animating out. The last
           sheet to leave must restore the original backdrop, even if the animations overlap. */
        _windowBG = w.backgroundColor; _behindClipped = behind.clipsToBounds; _behindRadius = behind.layer.cornerRadius;
        for (UIView *view in w.subviews) {
            if (![view isKindOfClass:[__IsimTransitionView class]]) continue;
            __IsimPresentation *old = ((__IsimTransitionView *)view).presentation;
            if (old != self && old.dismissing && old.behind == behind) {
                _windowBG = old.windowBG; _behindClipped = old.behindClipped; _behindRadius = old.behindRadius;
                old.behind = nil;
                break;
            }
        }
        w.backgroundColor = UIColor.blackColor;
        behind.clipsToBounds = YES;
    }
    CGFloat top = [self topForIdentifier:s.selectedDetentIdentifier];
    [UIView performWithoutAnimation:^{ [self applySheetTop:c.bounds.size.height]; }];
    __IsimTransitionContext *ctx = _context; ctx.duration = animated ? 0.5 : 0;
    void (^anim)(void) = ^{ [self applySheetTop:top]; };
    if (animated) isim_ui_animate(0.5, 0, 0, 1, 1.0, 0, anim, ^(BOOL f) { [ctx completeTransition:YES]; });
    else { [UIView performWithoutAnimation:anim]; dispatch_async(dispatch_get_main_queue(), ^{ [ctx completeTransition:YES]; }); }
    ctx.toFinal = [self presentedFrame];
    [ctx _isim_runAlongside];
}
/* popover: a card with an arrow pointing at the source */
- (void)presentPopover:(BOOL)animated {
    UIView *c = _container, *v = _presented.view;
    UIPopoverPresentationController *pop = (UIPopoverPresentationController *)_pc;
    id<UIPopoverPresentationControllerDelegate> d = pop.delegate;
    if ([d respondsToSelector:@selector(prepareForPopoverPresentation:)]) [d prepareForPopoverPresentation:pop];
    if ([_presented isKindOfClass:[UIAlertController class]] && !pop.sourceView && !pop.barButtonItem && !pop.sourceItem)       /* like iOS */
        [NSException raise:NSGenericException format:@"Your application has presented a UIAlertController (%@) of style UIAlertControllerStyleActionSheet from %@ (%@). The modalPresentationStyle of a UIAlertController with this style is UIModalPresentationPopover. You must provide location information for this popover through the alert controller's popoverPresentationController. You must provide either a sourceView and sourceRect or a barButtonItem. If this information is not known when you present the alert controller, you may provide it in the UIPopoverPresentationControllerDelegate method -prepareForPopoverPresentation.", _presented, _presenter.class, _presenter];
    _popoverCard = [__IsimPopoverView new];
    _popoverCard.fill = pop.backgroundColor ?: v.backgroundColor ?: UIColor.systemBackgroundColor;
    if (pop.popoverBackgroundViewClass) { _popoverCard.background = [(Class)pop.popoverBackgroundViewClass new]; [_popoverCard addSubview:_popoverCard.background]; }
    _popoverCard.userInteractionEnabled = NO;
    _popoverCard.accessibilityIdentifier = @"isim-popover";
    [c addSubview:_popoverCard];
    _popoverCard.frame = [self popoverCardFrame];
    [_popoverCard _isim_layoutBackground];
    v.frame = [self popoverContentFrame];
    v.autoresizingMask = UIViewAutoresizingNone;
    if (!v.backgroundColor) v.backgroundColor = _popoverCard.fill;
    [v.layer _isim_setPanelCurve:isim_ui_glass()];
    v.layer.cornerRadius = isim_ui_glass() ? 26 : 13; v.layer.cornerCurve = kCACornerCurveContinuous; v.clipsToBounds = YES;
    [c addSubview:v];
    NSLog(@"isim: popover shown, arrow %@", @{ @1: @"up", @2: @"down", @4: @"left", @8: @"right" }[@(pop.arrowDirection)] ?: @"?");
    __IsimTransitionContext *ctx = _context; ctx.duration = animated ? 0.25 : 0; ctx.toFinal = v.frame;
    UIView *card = _popoverCard;
    [UIView performWithoutAnimation:^{ card.alpha = 0; v.alpha = 0; }];
    isim_ui_animate(animated ? 0.25 : 0, 0, UIViewAnimationOptionCurveEaseOut, 0, 0, 0, ^{ card.alpha = 1; v.alpha = 1; }, ^(BOOL f) { [ctx completeTransition:YES]; });
    [ctx _isim_runAlongside];
}
- (void)finishPresenting:(BOOL)completed done:(void (^)(void))done {
    _presentingNow = NO;
    [self returnCovered];
    [_pc presentationTransitionDidEnd:completed];
    if (!completed) {                                         /* an interactive presentation was cancelled */
        [self dimPresenter:NO];
        [_presented _isim_appear:NO];
        [_presenter _isim_setPresented:nil]; [_presented _isim_setPresenting:nil];
        [(_pc.presentedView ?: _presented.view) removeFromSuperview];
        if (_kind == P_SHEET && isim_ui_glass()) _presented.view.transform = CGAffineTransformIdentity;
        [_container removeFromSuperview];
        objc_setAssociatedObject(_presented, &kPresentation, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        return;
    }
    if (_coveredRoot) [_coveredRoot _isim_appear:NO];         /* the presenter is covered (full screen / current context) */
    [_presented _isim_didAppear];
    [_container setNeedsLayout];
    if (done) done();
}

/* ---- dismissing ---- */
- (void)dismiss:(BOOL)animated done:(void (^)(void))done {
    _dismissing = YES;
    UIViewController *presenter = _presenter, *vc = _presented;
    [presenter _isim_setPresented:nil]; [vc _isim_setPresenting:nil];
    _container.userInteractionEnabled = NO;
    [self rememberCovered];
    UIView *v = _pc.presentedView ?: vc.view;
    __IsimTransitionContext *ctx = [__IsimTransitionContext new];
    ctx.containerView = _container; ctx.animated = animated; ctx.presentationStyle = _style;
    ctx.fromVC = vc; ctx.toVC = presenter; ctx.fromView = v; ctx.toView = _pc.shouldRemovePresentersView ? presenter.view : nil;
    ctx.fromInitial = v.frame; ctx.fromFinal = v.frame; ctx.toFinal = [presenter.view convertRect:presenter.view.bounds toView:_container];
    _context = ctx;
    __strong __IsimPresentation *keep = self;
    ctx.onComplete = ^(BOOL completed) { [keep finishDismissing:completed done:done]; };
    [_pc dismissalTransitionWillBegin];
    if (_coveredRoot) [_coveredRoot _isim_appear:YES];
    id<UIViewControllerTransitioningDelegate> td = vc.transitioningDelegate;
    id<UIViewControllerAnimatedTransitioning> anim = [td respondsToSelector:@selector(animationControllerForDismissedController:)] ? [td animationControllerForDismissedController:vc] : nil;
    if (anim && _kind == P_FULL) {
        ctx.animator = anim;
        ctx.duration = [anim transitionDuration:ctx];
        id<UIViewControllerInteractiveTransitioning> inter = [td respondsToSelector:@selector(interactionControllerForDismissal:)] ? [td interactionControllerForDismissal:anim] : nil;
        NSLog(@"isim: custom dismissal transition%@", inter ? @" (interactive)" : @"");
        if (inter) { ctx.interactive = YES; _interaction = inter; [inter startInteractiveTransition:ctx]; }
        else { [anim animateTransition:ctx]; [ctx _isim_runAlongside]; }
        return;
    }
    void (^complete)(BOOL) = ^(BOOL f) { [ctx completeTransition:YES]; };
    if (!animated) { ctx.duration = 0; [ctx _isim_runAlongside]; dispatch_async(dispatch_get_main_queue(), ^{ complete(YES); }); return; }
    CGFloat H = _container.bounds.size.height;
    UIView *dim = _dim, *card = _popoverCard;
    switch (_kind) {
    case P_SHEET: {
        ctx.duration = 0.38;
        isim_ui_animate(0.38, 0, UIViewAnimationOptionCurveEaseIn, 0, 0, 0, ^{ [self applySheetTop:H]; dim.alpha = 0; if (self.behind) { self.behind.transform = CGAffineTransformIdentity; self.behind.layer.cornerRadius = 0; } }, complete);
        break;
    }
    case P_POPOVER: {
        ctx.duration = 0.2;
        isim_ui_animate(0.2, 0, UIViewAnimationOptionCurveEaseIn, 0, 0, 0, ^{ card.alpha = 0; v.alpha = 0; }, complete);
        break;
    }
    case P_FORMCARD: {
        ctx.duration = 0.38;
        isim_ui_animate(0.38, 0, UIViewAnimationOptionCurveEaseIn, 0, 0, 0, ^{ v.frame = CGRectOffset(v.frame, 0, H); dim.alpha = 0; }, complete);
        break;
    }
    default: {
        UIModalTransitionStyle ts = vc.modalTransitionStyle;
        if (ts == UIModalTransitionStyleCrossDissolve) {
            ctx.duration = 0.35;
            isim_ui_animate(0.35, 0, 0, 0, 0, 0, ^{ v.alpha = 0; }, complete);
        } else if (ts == UIModalTransitionStyleFlipHorizontal) {
            ctx.duration = 0.6;
            UIView *behind = top_view(presenter);
            if (behind == self.container) behind = nil;
            behind.hidden = YES;
            isim_ui_animate_rotation(v, 0, 0, M_PI_2, 0.3, 0, ^{
                [v.layer removeAnimationForKey:@"isim.rotation"];
                v.hidden = YES; behind.hidden = NO;
                if (!behind) { complete(YES); return; }
                isim_ui_animate_rotation(behind, 0, -M_PI_2, 0, 0.3, 1, ^{ [behind.layer removeAnimationForKey:@"isim.rotation"]; complete(YES); });
            });
        } else if (self.curl) {                                    /* the lifted page comes back down */
            ctx.duration = 0.45;
            __IsimCurlView *curl = (__IsimCurlView *)self.curl;
            curl.layer.transform = CATransform3DIdentity;
            isim_ui_animate_rotation(curl, 1, kCurlAngle, 0, 0.45, 2, ^{ [curl.layer removeAnimationForKey:@"isim.rotation"]; [curl removeFromSuperview]; self.curl = nil; complete(YES); });
        } else {
            ctx.duration = 0.38;
            isim_ui_animate(0.38, 0, UIViewAnimationOptionCurveEaseIn, 0, 0, 0, ^{ v.frame = CGRectOffset(v.frame, 0, H); }, complete);
        }
    }
    }
    [ctx _isim_runAlongside];
}
- (void)finishDismissing:(BOOL)completed done:(void (^)(void))done {
    [self returnCovered];
    UIView *v = _pc.presentedView ?: _presented.view;
    if (!completed) {                                         /* an interactive dismissal was cancelled */
        _dismissing = NO;
        [_presenter _isim_setPresented:_presented]; [_presented _isim_setPresenting:_presenter];
        _container.userInteractionEnabled = YES;
        [_pc dismissalTransitionDidEnd:NO];
        if (_coveredRoot) [_coveredRoot _isim_appear:NO];
        return;
    }
    [_presented _isim_appear:NO];
    UIView *behind = _behind;
    if (behind) {
        behind.transform = CGAffineTransformIdentity;
        behind.clipsToBounds = _behindClipped; behind.layer.cornerRadius = _behindRadius;
        behind.window.backgroundColor = _windowBG;
    }
    if (_kind == P_SHEET && isim_ui_glass()) v.transform = CGAffineTransformIdentity;
    [self dimPresenter:NO];
    if (_drag) [v removeGestureRecognizer:_drag];
    [v removeFromSuperview];
    [_container removeFromSuperview];
    [UIView performWithoutAnimation:^{ v.alpha = 1; v.transform = CGAffineTransformIdentity; v.hidden = NO; }];
    if (_kind == P_SHEET && isim_ui_glass()) { UICornerConfiguration *none = nil; v.cornerConfiguration = none; }      /* back to the layer's radius */
    if (_kind != P_FULL) { v.layer.cornerRadius = 0; v.clipsToBounds = NO; v.layer.shadowOpacity = 0; }
    [_pc dismissalTransitionDidEnd:YES];
    _pc.containerView = nil;
    if (_coveredRoot) [_coveredRoot _isim_didAppear];
    objc_setAssociatedObject(_presented, &kPresentation, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    if (done) done();
}
@end

/* ================= sheet drag recognizer ================= */
@implementation __IsimSheetDrag { BOOL _ignoring; }
- (void)_isim_touch:(UITouch *)touch phase:(UITouchPhase)phase event:(UIEvent *)event {
    if (phase == UITouchPhaseBegan) {
        UIScrollView *held = nil;
        _ignoring = ![self.presentation dragAcceptsTouch:touch heldScroll:&held];
        // Only restore scrolling if this gesture actually disabled it.
        if (!_ignoring && held.scrollEnabled) { held.scrollEnabled = NO; self.heldScroll = held; }
    }
    if (!_ignoring) [super _isim_touch:touch phase:phase event:event];
    if ((phase == UITouchPhaseEnded || phase == UITouchPhaseCancelled) && self.heldScroll &&
        (self.state == UIGestureRecognizerStatePossible || self.state == UIGestureRecognizerStateFailed)) {
        self.heldScroll.scrollEnabled = YES; self.heldScroll = nil;
    }
}
@end

/* ================= entry points (UIApplication.m) ================= */
@interface UIViewControllerTransition (IsimZoom)
- (BOOL)_isim_isZoom;
@end
BOOL isim_ui_present(UIViewController *presenter, UIViewController *vc, BOOL animated, void (^done)(void)) {
    if ([vc isKindOfClass:[UIAlertController class]] && vc.modalPresentationStyle != UIModalPresentationPopover) return NO;   /* iPad action sheets: popovers */
    UIWindow *w = presenter.viewIfLoaded.window;
    if (!w) return NO;
    /* iOS 18 zoom (preferredTransition): a full-screen presentation that grows from the source view */
    extern BOOL isim_ui_zoom_transition(UIViewController *zoomed, UIViewController *source, UIView *zv, UIView *host, BOOL appearing, void (^done)(void));
    if (animated && isim_ui_os_major() >= 18 && [vc.preferredTransition respondsToSelector:@selector(_isim_isZoom)] && [(id)vc.preferredTransition _isim_isZoom]) {
        vc.modalPresentationStyle = UIModalPresentationFullScreen;
        BOOL ok = isim_ui_present(presenter, vc, NO, nil);
        if (ok) { UIView *v = vc.view; if (!isim_ui_zoom_transition(vc, presenter, v, w, YES, done) && done) dispatch_async(dispatch_get_main_queue(), done); }
        return ok;
    }
    BOOL compact = w.bounds.size.width < 700;
    UIModalPresentationStyle req = vc.modalPresentationStyle;
    if (req == UIModalPresentationAutomatic) req = UIModalPresentationPageSheet;
    id<UIViewControllerTransitioningDelegate> td = vc.transitioningDelegate;
    UIPresentationController *pc = nil;
    if (req == UIModalPresentationCustom && [td respondsToSelector:@selector(presentationControllerForPresentedViewController:presentingViewController:sourceViewController:)])
        pc = [td presentationControllerForPresentedViewController:vc presentingViewController:presenter sourceViewController:presenter];
    if (!pc) pc = vc.presentationController;
    [pc _isim_setPresentingVC:presenter];
    UIModalPresentationStyle style = req;
    if (compact && (req == UIModalPresentationPopover || req == UIModalPresentationFormSheet || req == UIModalPresentationPageSheet)) {
        UIModalPresentationStyle adapted = UIModalPresentationPageSheet;
        id<UIAdaptivePresentationControllerDelegate> d = pc.delegate;
        if ([d respondsToSelector:@selector(adaptivePresentationStyleForPresentationController:traitCollection:)]) adapted = [d adaptivePresentationStyleForPresentationController:pc traitCollection:w.traitCollection];
        else if ([d respondsToSelector:@selector(adaptivePresentationStyleForPresentationController:)]) adapted = [d adaptivePresentationStyleForPresentationController:pc];
        style = adapted == UIModalPresentationNone ? req : adapted;
        if (style == UIModalPresentationAutomatic) style = UIModalPresentationPageSheet;
        if (req == UIModalPresentationPopover && style != UIModalPresentationPopover) NSLog(@"isim: popover adapted to a %@ on iPhone", style == UIModalPresentationPageSheet || style == UIModalPresentationFormSheet ? @"sheet" : @"full-screen presentation");
    }
    __IsimPresentation *p = [__IsimPresentation new];
    p.presenter = presenter; p.presented = vc; p.style = style;
    if (style == UIModalPresentationPopover) p.kind = P_POPOVER;
    else if (style == UIModalPresentationPageSheet || style == UIModalPresentationFormSheet) p.kind = compact ? P_SHEET : P_FORMCARD;
    else p.kind = P_FULL;
    if (p.kind == P_SHEET && ![pc isKindOfClass:[UISheetPresentationController class]]) {    /* an adapted popover: its sheet */
        UISheetPresentationController *s = [pc isKindOfClass:[UIPopoverPresentationController class]] ? [(UIPopoverPresentationController *)pc adaptiveSheetPresentationController]
                                         : [[UISheetPresentationController alloc] initWithPresentedViewController:vc presentingViewController:presenter];
        [s _isim_setPresentingVC:presenter];
        if (!s.delegate) s.delegate = (id)pc.delegate;
        pc = s;
    }
    if (p.kind == P_FULL && ([pc isKindOfClass:[UISheetPresentationController class]] || [pc isKindOfClass:[UIPopoverPresentationController class]])) {
        pc = [[UIPresentationController alloc] initWithPresentedViewController:vc presentingViewController:presenter];
    }
    if ([pc isMemberOfClass:[UIPresentationController class]]) pc._isim_style = style;
    p.pc = pc;
    objc_setAssociatedObject(vc, &kPresentation, p, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    [presenter _isim_setPresented:vc]; [vc _isim_setPresenting:presenter];
    [p present:animated done:done];
    return YES;
}
/* the presentation above a controller's hierarchy that is still animating out */
static __IsimPresentation *leaving(UIViewController *caller) {
    UIWindow *w = isim_ui_presentation_host(caller, UIModalPresentationFullScreen).viewIfLoaded.window;
    for (UIView *c in w.subviews) {
        __IsimPresentation *p = [c isKindOfClass:[__IsimTransitionView class]] ? ((__IsimTransitionView *)c).presentation : nil;
        if (!p.dismissing || !p.context.animated) continue;
        UIViewController *host = isim_ui_presentation_host(p.presenter, p.style);
        for (UIViewController *x = caller; x; x = x.parentViewController) if (x == p.presenter || x == host) return p;
    }
    return nil;
}
BOOL isim_ui_dismiss(UIViewController *caller, BOOL animated, void (^done)(void)) {
    UIViewController *target = caller.presentedViewController ?: caller;
    /* a controller that closed itself, then its presenter closing it as well: one dismissal, not the next level too,
       also when that presenter is itself presented */
    __IsimPresentation *p = target == caller ? leaving(caller) : nil;
    if (p) {
        if (done) [p.context animateAlongsideTransition:nil completion:^(id c) { if (p.dismissing) done(); }];
        return YES;
    }
    if (!(p = objc_getAssociatedObject(target, &kPresentation))) return NO;
    close_presentation(p, animated, done);
    return YES;
}
static void close_presentation(__IsimPresentation *p, BOOL animated, void (^done)(void)) {
    if (p.dismissing) return;
    UIViewController *target = p.presented;
    if (target.presentedViewController) [target dismissViewControllerAnimated:NO completion:nil];     /* nested presentations go first */
    extern BOOL isim_ui_zoom_transition(UIViewController *zoomed, UIViewController *source, UIView *zv, UIView *host, BOOL appearing, void (^done)(void));
    if (animated && target.viewIfLoaded.window && p.presenter &&
        isim_ui_zoom_transition(target, p.presenter, target.view, target.view.window, NO, ^{ [p dismiss:NO done:done]; })) return;   /* iOS 18 zoom back */
    [p dismiss:animated done:done];
}

/* ================= interactive transitions ================= */
@implementation UIPercentDrivenInteractiveTransition {
    __IsimTransitionContext *_ctx; id _tl; id<UIViewImplicitlyAnimating> _pa;
}
- (instancetype)init { if ((self = [super init])) { _completionSpeed = 1; _wantsInteractiveStart = YES; } return self; }
- (CGFloat)duration { return _ctx.duration; }
- (void)startInteractiveTransition:(id<UIViewControllerContextTransitioning>)c {
    _ctx = (__IsimTransitionContext *)c;
    id<UIViewControllerAnimatedTransitioning> a = _ctx.animator;
    if ([a respondsToSelector:@selector(interruptibleAnimatorForTransition:)]) {
        _pa = [a interruptibleAnimatorForTransition:c];
        [_pa pauseAnimation];
        _pa.fractionComplete = _percentComplete;
        [_ctx _isim_runAlongside];
        return;
    }
    _tl = isim_ui_timeline_create(fmax(_ctx.duration, 0.01), nil);
    isim_ui_timeline_capture_begin(_tl);
    [a animateTransition:c];
    [_ctx _isim_runAlongside];
    isim_ui_timeline_capture_end();
    isim_ui_timeline_set(_tl, _percentComplete * _ctx.duration, YES, 1);
}
- (void)updateInteractiveTransition:(CGFloat)p {
    _percentComplete = fmin(1, fmax(0, p));
    if (_pa) _pa.fractionComplete = _percentComplete;
    else if (_tl) isim_ui_timeline_set(_tl, _percentComplete * _ctx.duration, YES, 1);
    [_ctx updateInteractiveTransition:_percentComplete];
}
- (void)pauseInteractiveTransition {
    if (_pa) [_pa pauseAnimation];
    else if (_tl) isim_ui_timeline_set(_tl, isim_ui_timeline_time(_tl), YES, 1);
}
- (void)finishInteractiveTransition {
    [_ctx finishInteractiveTransition];
    CGFloat sp = _completionSpeed > 0 ? _completionSpeed : 1;
    if (_pa) { _pa.reversed = NO; [_pa continueAnimationWithTimingParameters:nil durationFactor:1 / sp]; }
    else if (_tl) isim_ui_timeline_set(_tl, isim_ui_timeline_time(_tl), NO, sp);
}
- (void)cancelInteractiveTransition {
    [_ctx cancelInteractiveTransition];
    CGFloat sp = _completionSpeed > 0 ? _completionSpeed : 1;
    if (_pa) { _pa.reversed = YES; [_pa continueAnimationWithTimingParameters:nil durationFactor:1 / sp]; }
    else if (_tl) isim_ui_timeline_set(_tl, isim_ui_timeline_time(_tl), NO, -sp);
}
@end

/* ================= UIViewController (UIPresentation) ================= */
@implementation UIViewController (UIPresentation)
- (UIModalTransitionStyle)modalTransitionStyle { return (UIModalTransitionStyle)[objc_getAssociatedObject(self, &kTransitionStyle) integerValue]; }
- (void)setModalTransitionStyle:(UIModalTransitionStyle)s { objc_setAssociatedObject(self, &kTransitionStyle, @(s), OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
- (id<UIViewControllerTransitioningDelegate>)transitioningDelegate { return ((__IsimWeakBox *)objc_getAssociatedObject(self, &kTransitioningDelegate)).value; }
- (void)setTransitioningDelegate:(id<UIViewControllerTransitioningDelegate>)d {
    __IsimWeakBox *b = [__IsimWeakBox new]; b.value = d;
    objc_setAssociatedObject(self, &kTransitioningDelegate, b, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}
- (BOOL)definesPresentationContext { return [objc_getAssociatedObject(self, &kDefinesContext) boolValue]; }
- (void)setDefinesPresentationContext:(BOOL)d { objc_setAssociatedObject(self, &kDefinesContext, @(d), OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
- (BOOL)providesPresentationContextTransitionStyle { return [objc_getAssociatedObject(self, &kProvidesContext) boolValue]; }
- (void)setProvidesPresentationContextTransitionStyle:(BOOL)d { objc_setAssociatedObject(self, &kProvidesContext, @(d), OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
- (CGSize)preferredContentSize { NSValue *v = objc_getAssociatedObject(self, &kPreferredSize); return v ? v.CGSizeValue : CGSizeZero; }
- (void)setPreferredContentSize:(CGSize)s {
    if (CGSizeEqualToSize(s, self.preferredContentSize)) return;
    objc_setAssociatedObject(self, &kPreferredSize, [NSValue valueWithCGSize:s], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    [self.parentViewController preferredContentSizeDidChangeForChildContentContainer:self];
    __IsimPresentation *p = objc_getAssociatedObject(self, &kPresentation);
    if (p) { [p.pc preferredContentSizeDidChangeForChildContentContainer:self]; [p.container setNeedsLayout]; }
}
- (void)preferredContentSizeDidChangeForChildContentContainer:(id)c {}
- (UIPresentationController *)presentationController {
    __IsimPresentation *p = objc_getAssociatedObject(self, &kPresentation);
    if (p.pc) return p.pc;
    UIModalPresentationStyle st = self.modalPresentationStyle;
    Class want = st == UIModalPresentationPopover ? [UIPopoverPresentationController class]
        : (st == UIModalPresentationAutomatic || st == UIModalPresentationPageSheet || st == UIModalPresentationFormSheet) ? [UISheetPresentationController class]
        : [UIPresentationController class];
    UIPresentationController *pc = objc_getAssociatedObject(self, &kPC);
    if (![pc isMemberOfClass:want]) {
        pc = [[want alloc] initWithPresentedViewController:self presentingViewController:nil];
        objc_setAssociatedObject(self, &kPC, pc, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    }
    return pc;
}
- (UISheetPresentationController *)sheetPresentationController {
    UIModalPresentationStyle st = self.modalPresentationStyle;
    if (st != UIModalPresentationAutomatic && st != UIModalPresentationPageSheet && st != UIModalPresentationFormSheet) {
        __IsimPresentation *p = objc_getAssociatedObject(self, &kPresentation);
        return [p.pc isKindOfClass:[UISheetPresentationController class]] ? (UISheetPresentationController *)p.pc : nil;
    }
    UIPresentationController *pc = self.presentationController;
    return [pc isKindOfClass:[UISheetPresentationController class]] ? (UISheetPresentationController *)pc : nil;
}
- (UIPopoverPresentationController *)popoverPresentationController {
    if (self.modalPresentationStyle != UIModalPresentationPopover) return nil;
    UIPresentationController *pc = objc_getAssociatedObject(self, &kPC) ?: self.presentationController;
    return [pc isKindOfClass:[UIPopoverPresentationController class]] ? (UIPopoverPresentationController *)pc : nil;
}
- (BOOL)isBeingPresented { __IsimPresentation *p = objc_getAssociatedObject(self, &kPresentation); return p.presentingNow; }
- (BOOL)isBeingDismissed { __IsimPresentation *p = objc_getAssociatedObject(self, &kPresentation); return p.dismissing && p.container.superview != nil; }
- (id<UIViewControllerTransitionCoordinator>)transitionCoordinator {
    for (UIViewController *vc in @[self, self.presentedViewController ?: self]) {
        __IsimPresentation *p = objc_getAssociatedObject(vc, &kPresentation);
        if (p && (p.presentingNow || (p.dismissing && !p.context.completed))) return p.context;
    }
    return objc_getAssociatedObject(self, &kCoordinator);
}
- (void)showViewController:(UIViewController *)vc sender:(id)sender {
    UINavigationController *nav = [self isKindOfClass:[UINavigationController class]] ? (UINavigationController *)self : self.navigationController;
    if (nav) [nav pushViewController:vc animated:YES];
    else [self presentViewController:vc animated:YES completion:nil];
}
- (void)showDetailViewController:(UIViewController *)vc sender:(id)sender {
    UISplitViewController *split = self.splitViewController;
    if (split && split != self) [split showDetailViewController:vc sender:sender];
    else [self showViewController:vc sender:sender];
}
@end

