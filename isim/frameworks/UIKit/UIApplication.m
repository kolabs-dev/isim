/* isim UIKit: touches/events, screen, window, view controllers, scenes, UIApplication and
 * UIApplicationMain with the simulator event/render loop (ARC). */
#import "UIKitPrivate.h"
#include <objc/message.h>
#import "UIKitInputPrivate.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <dlfcn.h>

/* ================= UITouch / UIEvent ================= */
@interface UITouch ()
@property (nonatomic, readwrite) NSTimeInterval timestamp;
@property (nonatomic, readwrite) UITouchPhase phase;
@property (nonatomic, readwrite) NSUInteger tapCount;
@property (nonatomic, readwrite, strong) UIWindow *window;
@property (nonatomic, readwrite, strong) UIView *view;
@property (nonatomic) CGPoint loc, prev;
@property (nonatomic) int isimFinger;
@property (nonatomic) BOOL isimViewTracking;    /* view received Began, awaiting Ended or Cancelled */
@property (nonatomic) BOOL isimPencil, isimPointer;
@property (nonatomic) double isimForce, isimAltitude, isimAzimuth;
@property (nonatomic, strong) NSNumber *isimEstimationIndex;
@property (nonatomic) UITouchProperties isimExpecting;
@end
@implementation UITouch
- (instancetype)initWithIsimView:(UIView *)v window:(UIWindow *)w location:(CGPoint)p time:(NSTimeInterval)t {
    if ((self = [super init])) { _view = v; _window = w; _loc = _prev = p; _timestamp = t; _phase = UITouchPhaseBegan; _tapCount = 1; }
    return self;
}
- (void)_isim_setPhase:(UITouchPhase)ph location:(CGPoint)p time:(NSTimeInterval)t { _phase = ph; _prev = _loc; _loc = p; _timestamp = t; }
- (void)_isim_setView:(UIView *)v { _view = v; }
- (void)_isim_setFinger:(int)f { _isimFinger = f; }
- (int)_isim_finger { return _isimFinger; }
- (void)_isim_setStationary { if (_phase != UITouchPhaseEnded && _phase != UITouchPhaseCancelled) { _phase = UITouchPhaseStationary; _prev = _loc; } }
/* a simulated Apple Pencil touch (script `pencil`): force 0...4.17, altitude above the screen, azimuth (radians) */
- (void)_isim_setPencilForce:(double)f altitude:(double)alt azimuth:(double)az { _isimPencil = YES; _isimForce = f; _isimAltitude = alt; _isimAzimuth = az; }
/* Apple Pencil samples: force and angles are estimates until the Pencil reports them (isim: one update per sample,
   a frame later, with the same values; see deliver_estimate_update) */
static NSUInteger estimation_counter;
- (void)_isim_newPencilSample { _isimEstimationIndex = @(++estimation_counter); _isimExpecting = UITouchPropertyForce | UITouchPropertyAzimuth | UITouchPropertyAltitude; }
/* the sample as it is now, its estimates final (the touch passed to touchesEstimatedPropertiesUpdated:) */
- (UITouch *)_isim_estimateUpdate {
    UITouch *u = [[UITouch alloc] initWithIsimView:_view window:_window location:_loc time:_timestamp];
    u->_prev = _prev; u->_phase = _phase; u->_tapCount = _tapCount; u->_isimFinger = _isimFinger;
    [u _isim_setPencilForce:_isimForce altitude:_isimAltitude azimuth:_isimAzimuth];
    u->_isimEstimationIndex = _isimEstimationIndex; u->_isimExpecting = 0;
    return u;
}
- (void)_isim_setPointer { _isimPointer = YES; }            /* an iPad pointer (trackpad / mouse) touch (script `pointerdrag`) */
- (UITouchType)type { return _isimPencil ? UITouchTypePencil : _isimPointer ? UITouchTypeIndirectPointer : UITouchTypeDirect; }
- (CGFloat)majorRadius { return _isimPencil ? 0.25 : 20; }
- (CGFloat)majorRadiusTolerance { return _isimPencil ? 0 : 5; }
- (CGFloat)force { return _phase == UITouchPhaseEnded || _phase == UITouchPhaseCancelled ? 0 : _isimPencil ? _isimForce : 1; }
- (CGFloat)maximumPossibleForce { return _isimPencil ? 4.1666 : 0; }        /* fingers: no 3D Touch */
- (CGFloat)altitudeAngle { return _isimPencil ? _isimAltitude : M_PI / 2; }
- (CGFloat)azimuthAngleInView:(UIView *)v { return _isimPencil ? _isimAzimuth : 0; }
- (CGVector)azimuthUnitVectorInView:(UIView *)v { double a = [self azimuthAngleInView:v]; return CGVectorMake(cos(a), sin(a)); }
- (CGFloat)rollAngle { return 0; }
- (UITouchProperties)estimatedProperties { return _isimPencil ? UITouchPropertyForce | UITouchPropertyAzimuth | UITouchPropertyAltitude : 0; }
- (UITouchProperties)estimatedPropertiesExpectingUpdates { return _isimPencil ? _isimExpecting : 0; }
- (NSNumber *)estimationUpdateIndex { return _isimPencil ? _isimEstimationIndex : nil; }
- (CGPoint)preciseLocationInView:(UIView *)v { return [self locationInView:v]; }
- (CGPoint)precisePreviousLocationInView:(UIView *)v { return [self previousLocationInView:v]; }
- (NSArray *)gestureRecognizers {
    NSMutableArray *a = [NSMutableArray array];
    for (UIView *v = _view; v; v = v.superview) for (UIGestureRecognizer *g in v.gestureRecognizers) [a addObject:g];
    return a;
}
- (CGPoint)locationInView:(UIView *)v { return v ? [v _isim_fromWindow:_loc] : _loc; }
- (CGPoint)previousLocationInView:(UIView *)v { return v ? [v _isim_fromWindow:_prev] : _prev; }
@end

@interface UIEvent ()
@property (nonatomic, strong) NSSet *touchSet;
@property (nonatomic) UIKeyModifierFlags isimMods;
@property (nonatomic) UIEventType isimType;                    /* UIEventTypeTouches (0) unless a scroll */
@end
extern UIKeyModifierFlags isim_ui_current_modifiers(int hostmods);
@implementation UIEvent
- (instancetype)initWithIsimTouch:(UITouch *)t { if ((self = [super init])) { _touchSet = [NSSet setWithObject:t]; _isimMods = isim_ui_current_modifiers(0); } return self; }
- (instancetype)initWithIsimTouches:(NSSet *)ts { if ((self = [super init])) { _touchSet = [ts copy]; _isimMods = isim_ui_current_modifiers(0); } return self; }
- (UIKeyModifierFlags)modifierFlags { return _isimMods; }
/* an iPad pointer click is the primary button while it is down */
- (UIEventButtonMask)buttonMask {
    for (UITouch *t in _touchSet) if (t.type == UITouchTypeIndirectPointer && t.phase != UITouchPhaseEnded && t.phase != UITouchPhaseCancelled) return UIEventButtonMaskPrimary;
    return 0;
}
- (UIEventType)type { return _isimType; }
- (instancetype)initWithIsimScroll { if ((self = [super init])) { _isimType = UIEventTypeScroll; _isimMods = isim_ui_current_modifiers(0); } return self; }
- (UIEventSubtype)subtype { return UIEventSubtypeNone; }
- (NSTimeInterval)timestamp { return _touchSet ? [_touchSet.anyObject timestamp] : isim_time(); }
- (NSSet *)allTouches { return _touchSet; }
- (NSSet *)touchesForView:(UIView *)v {
    NSMutableSet *r = [NSMutableSet set];
    for (UITouch *t in _touchSet) if ([t.view isDescendantOfView:v]) [r addObject:t];
    return r.count ? r : nil;
}
- (NSSet *)touchesForWindow:(UIWindow *)w {
    NSMutableSet *r = [NSMutableSet set];
    for (UITouch *t in _touchSet) if (t.window == w) [r addObject:t];
    return r.count ? r : nil;
}
- (NSSet *)touchesForGestureRecognizer:(UIGestureRecognizer *)g { return g.view ? [self touchesForView:g.view] : nil; }
- (NSArray *)coalescedTouchesForTouch:(UITouch *)t { return t ? @[t] : nil; }
- (NSArray *)predictedTouchesForTouch:(UITouch *)t { return @[]; }
@end

/* ================= UIScreen ================= */
@implementation UIDevice
+ (UIDevice *)currentDevice { static UIDevice *d; if (!d) d = [UIDevice new]; return d; }
- (BOOL)_pad { const struct isim_device *d = isim_ui_device(); return MIN(d->width, d->height) >= 700; }
- (NSString *)name { return [self _pad] ? @"iPad" : @"iPhone"; }
- (NSString *)model { return [self _pad] ? @"iPad" : @"iPhone"; }
- (NSString *)localizedModel { return self.model; }
- (NSString *)systemName { return @"iOS"; }
- (NSString *)systemVersion { const char *v = getenv("ISIM_OS_VERSION"); return v && *v ? @(v) : @"18.0"; }
@dynamic orientation;                       /* UIOrientation.m */
- (UIUserInterfaceIdiom)userInterfaceIdiom { return [self _pad] ? UIUserInterfaceIdiomPad : UIUserInterfaceIdiomPhone; }
- (BOOL)isMultitaskingSupported { return YES; }
- (NSString *)_isim_deviceName { return @(isim_ui_device()->name); }
/* the simulated battery: ISIM_BATTERY="LEVEL [unplugged|charging|full]" (default "1 full"); -1 / unknown unless monitored */
static BOOL battery_monitoring;
- (BOOL)isBatteryMonitoringEnabled { return battery_monitoring; }
- (void)setBatteryMonitoringEnabled:(BOOL)e { battery_monitoring = e; }
- (float)batteryLevel {
    if (!battery_monitoring) return -1;
    const char *e = getenv("ISIM_BATTERY");
    float l = e && *e ? (float)atof(e) : 1;
    return l < 0 ? 0 : l > 1 ? 1 : l;
}
- (UIDeviceBatteryState)batteryState {
    if (!battery_monitoring) return UIDeviceBatteryStateUnknown;
    const char *e = getenv("ISIM_BATTERY"), *w = e ? strchr(e, ' ') : NULL;
    if (!w) return self.batteryLevel >= 1 ? UIDeviceBatteryStateFull : UIDeviceBatteryStateUnplugged;
    while (*w == ' ') w++;
    return !strcmp(w, "charging") ? UIDeviceBatteryStateCharging : !strcmp(w, "full") ? UIDeviceBatteryStateFull : UIDeviceBatteryStateUnplugged;
}
/* one UUID per vendor (bundle identifier without its last component), in the device data like iOS keeps it per device */
- (NSUUID *)identifierForVendor {
    NSString *bid = NSBundle.mainBundle.bundleIdentifier ?: @"app";
    NSRange dot = [bid rangeOfString:@"." options:NSBackwardsSearch];
    NSString *vendor = dot.location != NSNotFound ? [bid substringToIndex:dot.location] : bid;
    extern NSString *isim_data_dir(void);
    NSString *dir = [isim_data_dir() stringByAppendingPathComponent:@"Library/isim"];
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:NULL];
    NSString *file = [dir stringByAppendingPathComponent:@"vendor-identifiers.plist"];
    NSMutableDictionary *ids = [[NSDictionary dictionaryWithContentsOfFile:file] mutableCopy] ?: [NSMutableDictionary dictionary];
    NSString *u = ids[vendor];
    if (![u isKindOfClass:[NSString class]] || ![[NSUUID alloc] initWithUUIDString:u]) { u = NSUUID.UUID.UUIDString; ids[vendor] = u; [ids writeToFile:file atomically:YES]; }
    return [[NSUUID alloc] initWithUUIDString:u];
}
- (BOOL)isProximityMonitoringEnabled { return NO; }          /* no proximity sensor (like an iPad / the Simulator) */
- (void)setProximityMonitoringEnabled:(BOOL)e {}
- (BOOL)proximityState { return NO; }
- (void)playInputClick { extern BOOL isim_ui_input_clicks_enabled(void); if (isim_ui_input_clicks_enabled()) NSLog(@"isim: input click"); }
@end
NSNotificationName const UIDeviceBatteryStateDidChangeNotification = @"UIDeviceBatteryStateDidChangeNotification",
    UIDeviceBatteryLevelDidChangeNotification = @"UIDeviceBatteryLevelDidChangeNotification",
    UIDeviceProximityStateDidChangeNotification = @"UIDeviceProximityStateDidChangeNotification";

/* the external display (UISceneAccessories.m: script `display connect WxH`) is a UIScreen of that size at scale 1; the
   CarPlay screen (the CarPlay overlay: `carplay connect`) one of its own size and scale. Neither is drawn on the device */
@implementation UIScreen { BOOL _isimExternal; CGSize _isimSize; CGFloat _isimScale; }
/* a snapshot of what the screen shows: its key window's contents */
- (UIView *)snapshotViewAfterScreenUpdates:(BOOL)after {
    UIWindow *key = nil;
    for (UIWindow *w in UIApplication.sharedApplication.windows) if (w.isKeyWindow) key = w;
    return [key snapshotViewAfterScreenUpdates:after] ?: [[UIView alloc] initWithFrame:self.bounds];
}
+ (UIScreen *)mainScreen { static UIScreen *s; if (!s) s = [UIScreen new]; return s; }
+ (NSArray<UIScreen *> *)screens { extern UIScreen *isim_ui_external_screen(void); UIScreen *x = isim_ui_external_screen(); return x ? @[UIScreen.mainScreen, x] : @[UIScreen.mainScreen]; }
+ (UIScreen *)_isim_externalScreenWithSize:(CGSize)size { UIScreen *x = [UIScreen new]; x->_isimExternal = YES; x->_isimSize = size; return x; }
UIScreen *isim_ui_make_screen(double w, double h, double scale) {
    UIScreen *x = [UIScreen _isim_externalScreenWithSize:CGSizeMake(w, h)];
    x->_isimScale = scale;
    return x;
}
- (BOOL)isCaptured { return NO; }
- (CADisplayLink *)displayLinkWithTarget:(id)target selector:(SEL)sel { return [CADisplayLink displayLinkWithTarget:target selector:sel]; }
- (BOOL)_isim_isExternal { return _isimExternal; }
- (CGRect)bounds { if (_isimExternal) return CGRectMake(0, 0, _isimSize.width, _isimSize.height); const struct isim_device *d = isim_ui_device(); return CGRectMake(0, 0, d->width, d->height); }
- (CGRect)nativeBounds { CGRect b = self.bounds; CGFloat s = self.scale; return CGRectMake(0, 0, b.size.width * s, b.size.height * s); }
- (CGFloat)scale { return _isimExternal ? (_isimScale > 0 ? _isimScale : 1) : isim_ui_device()->scale; }
- (CGFloat)nativeScale { return self.scale; }
- (NSInteger)maximumFramesPerSecond { return 60; }
- (id<UICoordinateSpace>)coordinateSpace { return (id<UICoordinateSpace>)UIApplication.sharedApplication.keyWindow; }
- (UITraitCollection *)traitCollection { return isim_ui_screen_traits(); }
- (void)traitCollectionDidChange:(UITraitCollection *)p {}
/* brightness: a device setting in the global domain (ISIMScreenBrightness), applied by dimming the apps' frames */
- (CGFloat)brightness {
    if (_isimExternal) return 1;                         /* the external display's own setting (not simulated) */
    extern NSDictionary *isim_global_preferences(void);
    id v = isim_global_preferences()[@"ISIMScreenBrightness"];
    return [v respondsToSelector:@selector(doubleValue)] ? fmin(1, fmax(0, [v doubleValue])) : 1;
}
- (void)setBrightness:(CGFloat)b {
    if (_isimExternal) return;
    b = fmin(1, fmax(0, b));
    if (fabs(b - self.brightness) < 1e-6) return;
    NSUserDefaults *g = [[NSUserDefaults alloc] initWithSuiteName:@".GlobalPreferences"];
    [g setDouble:b forKey:@"ISIMScreenBrightness"];
    NSLog(@"isim: screen brightness %.2f", b);
    [NSNotificationCenter.defaultCenter postNotificationName:UIScreenBrightnessDidChangeNotification object:self];
    isim_ui_set_needs_display();
}
@end
NSNotificationName const UIScreenBrightnessDidChangeNotification = @"UIScreenBrightnessDidChangeNotification";
NSNotificationName const UIScreenDidConnectNotification = @"UIScreenDidConnectNotification";
NSNotificationName const UIScreenDidDisconnectNotification = @"UIScreenDidDisconnectNotification";
NSNotificationName const UIScreenModeDidChangeNotification = @"UIScreenModeDidChangeNotification";
NSNotificationName const UIScreenCapturedDidChangeNotification = @"UIScreenCapturedDidChangeNotification";
NSNotificationName const UIScreenReferenceDisplayModeStatusDidChangeNotification = @"UIScreenReferenceDisplayModeStatusDidChangeNotification";

/* ================= UIViewController ================= */
@interface UIViewController () {
    UIView *_view;
    NSMutableArray<UIViewController *> *_children;
    __weak UIViewController *_parent;
    UIViewController *_presented;
    __weak UIViewController *_presenting;
    NSMutableArray<UIViewController *> *_hosted; __weak UIViewController *_host;    /* presented by a controller further down */
    BOOL _modal;                                    /* presented, even if the presenter is gone by now */
    UINavigationItem *_navItem;
    int _appearance;   /* 0 none, 1 will appear, 2 appeared */
    UIView *_sheetContainer, *_sheetDim, *_sheetBehind;       /* page-sheet presentation */
    UIColor *_sheetWindowBG; BOOL _sheetBehindClipped; CGFloat _sheetBehindRadius;
    UITraitCollection *_traitReported; id<UITraitOverrides> _traitOverrides;     /* traits (UITraits.m) */
}
@end

/* manual appearance forwarding (UIViewControllerExtras.h) */
@implementation UIViewController (UIViewControllerAppearance)
- (void)viewIsAppearing:(BOOL)animated {}
- (BOOL)shouldAutomaticallyForwardAppearanceMethods { return YES; }
- (void)beginAppearanceTransition:(BOOL)appearing animated:(BOOL)animated {
    if (appearing && _appearance == 0) { _appearance = 1; [self viewWillAppear:animated]; }
    else if (!appearing && _appearance) { _appearance = -1; [self viewWillDisappear:animated]; }
}
- (void)endAppearanceTransition {
    if (_appearance == 1) { _appearance = 2; [self viewIsAppearing:NO]; [self viewDidAppear:NO]; }
    else if (_appearance == -1) { _appearance = 0; [self viewDidDisappear:NO]; }
}
@end

/* iPhone page sheet: a card below the status bar; the presenter shrinks behind it (iOS 13+ card stack).
   Dragging the sheet's top area down dismisses it, unless isModalInPresentation. */
@interface __IsimSheetPan : UIPanGestureRecognizer
@property (nonatomic, weak) UIViewController *sheetController;
@end
@implementation UIViewController
- (void)dealloc {
    /* The window can retain the view after its weak controller goes away. */
    if (!UIEdgeInsetsEqualToEdgeInsets(_additionalSafeAreaInsets, UIEdgeInsetsZero)) [_view _isim_invalidateSafeArea];
}
- (instancetype)init { return [self initWithNibName:nil bundle:nil]; }
- (instancetype)initWithNibName:(NSString *)nib bundle:(NSBundle *)b {
    if ((self = [super init])) {
        _children = [NSMutableArray array];
        _modalPresentationStyle = UIModalPresentationAutomatic;      /* iOS 13+: a page sheet on iPhone */
        if (nib || b) isim_ib_vc_set_nib(self, nib, b);           /* loaded by -loadView (UIStoryboard.m) */
    }
    return self;
}
- (instancetype)initWithCoder:(NSCoder *)c { return isim_ib_init_with_coder(self, c); }   /* UIStoryboard.m */
- (void)encodeWithCoder:(NSCoder *)c {}   /* isim: archiving is not implemented */
- (UIView *)view {
    if (!_view) {
        [self loadView];
        if (!_view) [NSException raise:NSInternalInconsistencyException format:@"-[%@ loadView] did not set a view", [self class]];
        [_view _isim_setViewController:self];
        [self viewDidLoad];
    }
    return _view;
}
- (void)setView:(UIView *)v { [_view _isim_setViewController:nil]; _view = v; [v _isim_setViewController:self]; }
- (void)loadView {
    if (isim_ib_vc_load_view(self)) return;      /* storyboard scene or nib */
    UIView *v = [[UIView alloc] initWithFrame:UIScreen.mainScreen.bounds];
    v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    v.layoutMargins = UIEdgeInsetsMake(0, 16, 0, 16);
    self.view = v;
}
- (void)loadViewIfNeeded { (void)self.view; }
- (UIView *)viewIfLoaded { return _view; }
- (BOOL)isViewLoaded { return _view != nil; }
- (void)viewDidLoad {}
- (NSString *)nibName { return isim_ib_vc_nib_name(self); }
- (NSBundle *)nibBundle { return isim_ib_vc_nib_bundle(self); }
- (void)viewWillAppear:(BOOL)a {}
- (void)viewDidAppear:(BOOL)a {}
- (void)viewWillDisappear:(BOOL)a {}
- (void)viewDidDisappear:(BOOL)a {}
- (void)viewWillLayoutSubviews {}
- (void)viewDidLayoutSubviews {}
- (void)updateViewConstraints { [self.viewIfLoaded updateConstraints]; }     /* (the update constraints pass, UIViewExtras.m) */
- (void)didReceiveMemoryWarning {}
- (void)setTitle:(NSString *)t { _title = [t copy]; self.navigationItem.title = t; }
- (UINavigationItem *)navigationItem { if (!_navItem) _navItem = [UINavigationItem new]; return _navItem; }
- (void)setAdditionalSafeAreaInsets:(UIEdgeInsets)i {
    if (UIEdgeInsetsEqualToEdgeInsets(i, _additionalSafeAreaInsets)) return;
    _additionalSafeAreaInsets = i;
    [_view _isim_invalidateSafeArea];
    isim_ui_constraints_changed(); [_view setNeedsLayout]; isim_ui_set_needs_layout();
    [self viewSafeAreaInsetsDidChange];
}
- (void)viewSafeAreaInsetsDidChange {}
- (UIResponder *)nextResponder { return _view.superview ?: (UIResponder *)_parent; }
/* traits: inherited from the view's parent (or the parent controller / presenter while the view is not loaded), then
   overrideUserInterfaceStyle and traitOverrides; the view (and child controllers) inherit them */
- (UITraitCollection *)_isim_traitsFromBase:(UITraitCollection *)base { return isim_ui_apply_overrides(base, _traitOverrides, _overrideUserInterfaceStyle); }
- (UITraitCollection *)traitCollection {
    UITraitCollection *base;
    if (_view) base = [(id)_view _isim_inheritedTraits];
    else if (_presenting && _presenting.presentedViewController == self) base = isim_ui_presented_traits(self, _presenting);
    else if (_parent) base = _parent.traitCollection;
    else base = UIApplication.sharedApplication.keyWindow.traitCollection ?: isim_ui_screen_traits();
    return [self _isim_traitsFromBase:base];
}
- (void)_isim_traitsCheck {
    UITraitCollection *t = self.traitCollection, *prev = _traitReported;
    _traitReported = t;
    if (prev && ![prev isEqual:t]) [self traitCollectionDidChange:prev];
}
- (void)traitCollectionDidChange:(UITraitCollection *)p {}
- (void)setOverrideUserInterfaceStyle:(UIUserInterfaceStyle)s {
    if (s == _overrideUserInterfaceStyle) return;
    _overrideUserInterfaceStyle = s;
    if (_view) isim_ui_traits_invalidate(_view); else isim_ui_traits_invalidate(nil);
    isim_ui_set_needs_display();
}
- (id<UITraitOverrides>)traitOverrides {
    if (!_traitOverrides) {
        __weak UIViewController *w = self;
        _traitOverrides = isim_ui_new_trait_overrides(^{ UIViewController *vc = w; if (vc->_view) isim_ui_traits_invalidate(vc->_view); else isim_ui_traits_invalidate(nil); isim_ui_set_needs_display(); });
    }
    return _traitOverrides;
}
- (void)updateTraitsIfNeeded { isim_ui_traits_flush(); }
- (UIStatusBarStyle)preferredStatusBarStyle { return UIStatusBarStyleDefault; }
- (BOOL)prefersStatusBarHidden { return NO; }
- (void)setNeedsStatusBarAppearanceUpdate { isim_ui_set_needs_display(); }
- (BOOL)prefersHomeIndicatorAutoHidden { return NO; }
- (UIViewController *)childViewControllerForHomeIndicatorAutoHidden { return nil; }
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures { return UIRectEdgeNone; }
- (UIViewController *)childViewControllerForScreenEdgesDeferringSystemGestures { return nil; }
/* the view controller that decides: the key window's root, its presented controllers, then the child it names */
static UIViewController *system_gesture_owner(BOOL home) {
    UIViewController *r = UIApplication.sharedApplication.keyWindow.rootViewController;
    while (r.presentedViewController) r = r.presentedViewController;
    for (UIViewController *c; r && (c = home ? r.childViewControllerForHomeIndicatorAutoHidden : r.childViewControllerForScreenEdgesDeferringSystemGestures); ) r = c;
    return r;
}
- (void)setNeedsUpdateOfHomeIndicatorAutoHidden { UIViewController *o = system_gesture_owner(YES); if (o) isim_set_home_indicator_autohide(o.prefersHomeIndicatorAutoHidden); isim_ui_set_needs_display(); }
- (void)setNeedsUpdateOfScreenEdgesDeferringSystemGestures { UIViewController *o = system_gesture_owner(NO); if (o) isim_set_deferred_system_edges((int)o.preferredScreenEdgesDeferringSystemGestures); }

/* appearance callbacks, propagated to children */
/* containers (navigation/tab controllers) forward appearance only to the children on screen */
- (NSArray<UIViewController *> *)_isim_visibleChildren { return _children; }
- (BOOL)_isim_isVisible { return _appearance != 0; }
/* a container whose shouldAutomaticallyForwardAppearanceMethods is NO forwards them itself (begin/endAppearanceTransition) */
- (void)_isim_appear:(BOOL)visible {
    BOOL forward = self.shouldAutomaticallyForwardAppearanceMethods;
    if (visible && _appearance == 0) { _appearance = 1; [self viewWillAppear:NO]; if (forward) for (UIViewController *c in [self _isim_visibleChildren]) [c _isim_appear:YES]; }
    else if (!visible && _appearance) { [self viewWillDisappear:NO]; _appearance = 0; if (forward) for (UIViewController *c in _children) [c _isim_appear:NO]; [self viewDidDisappear:NO]; }
}
- (void)_isim_didAppear {
    if (_appearance == 1) {
        _appearance = 2;
        [self viewIsAppearing:NO];                /* in the window, laid out: before the appearance completes */
        [self viewDidAppear:NO];
        if (self.shouldAutomaticallyForwardAppearanceMethods) for (UIViewController *c in [self _isim_visibleChildren]) [c _isim_didAppear];
    }
    [_presented _isim_didAppear];
}

/* containment */
- (UIViewController *)parentViewController { return _parent; }
- (NSArray *)childViewControllers { return [_children copy]; }
- (void)_isim_setParent:(UIViewController *)p { _parent = p; }
- (void)addChildViewController:(UIViewController *)c {
    if (c->_parent == self) return;
    [c removeFromParentViewController];
    [c willMoveToParentViewController:self];
    [_children addObject:c]; [c _isim_setParent:self];
}
- (void)removeFromParentViewController { UIViewController *p = _parent; if (p) [p->_children removeObjectIdenticalTo:self]; _parent = nil; }
- (void)willMoveToParentViewController:(UIViewController *)p {}
- (void)didMoveToParentViewController:(UIViewController *)p {}

/* modal presentation: page sheets (automatic/pageSheet/formSheet) or full-screen covers in the presenter's window */
/* UIKit presents from the top of the presenter's hierarchy (or, for the current-context styles, the controller that
   defines the context), so that container and everything in it report the presented controller too. The walk stops at a
   controller that is itself presented: what lies above it belongs to its presenter. */
- (UIViewController *)presentedViewController {
    for (UIViewController *x = self; x; x = x->_modal ? nil : x->_parent) {
        UIViewController *p = x->_presented ?: x->_hosted.lastObject;
        if (p) return p;
    }
    return nil;
}
- (void)_isim_setPresented:(UIViewController *)p { _presented = p; }
- (void)_isim_setPresenting:(UIViewController *)p {
    UIViewController *host = _host;
    if (host) [host->_hosted removeObjectIdenticalTo:self];
    _presenting = p; _modal = p != nil;
    host = p ? isim_ui_presentation_host(p, self.modalPresentationStyle) : nil;
    _host = host != p ? host : nil;                 /* (the presenter has it in _presented) */
    if (!_host) return;
    if (!host->_hosted) host->_hosted = [NSMutableArray array];
    [host->_hosted addObject:self];
}
- (UIViewController *)presentingViewController { return _presenting; }
- (BOOL)_isim_presentsAsSheet {
    if ([self isKindOfClass:NSClassFromString(@"UIAlertController")]) return NO;
    UIModalPresentationStyle st = _modalPresentationStyle;
    return st == UIModalPresentationAutomatic || st == UIModalPresentationPageSheet || st == UIModalPresentationFormSheet;
}
static CGRect sheet_frame(UIViewController *vc, CGRect b) {
    const struct isim_device *d = isim_ui_device();
    if (MIN(b.size.width, b.size.height) >= 700) {                /* iPad: centered card */
        BOOL form = vc.modalPresentationStyle == UIModalPresentationFormSheet;
        CGFloat w = form ? 540 : MIN(b.size.width - 80, 704), h = form ? MIN(620, b.size.height - 80) : b.size.height - 2 * (d->safe_top + 24);
        return CGRectMake((b.size.width - w) / 2, (b.size.height - h) / 2, w, h);
    }
    CGFloat top = d->safe_top + 10;
    return CGRectMake(0, top, b.size.width, b.size.height - top);
}
- (void)presentViewController:(UIViewController *)vc animated:(BOOL)a completion:(void (^)(void))done {
    UIViewController *current = self.presentedViewController;      /* includes a child presenting over this container */
    if (current) { [current presentViewController:vc animated:a completion:done]; return; }
    UIWindow *w = _view.window;
    if (!w) { NSLog(@"isim: presentViewController: presenter is not in a window"); return; }
    for (UIViewController *x = self; x; x = x->_parent ?: x->_presenting) if (x == vc)      /* itself, or what it is in */
        [NSException raise:NSInvalidArgumentException format:@"Application tried to present modally an active controller %@.", vc];
    if (isim_ui_present(self, vc, a, done)) return;            /* UIPresentation.m: everything but alerts */
    _presented = vc; [vc _isim_setPresenting:self];
    UIView *v = vc.view;
    if (!v.backgroundColor) v.backgroundColor = UIColor.systemBackgroundColor;
    if ([vc isKindOfClass:NSClassFromString(@"UIAlertController")]) {       /* like UIKit: the tint behind an alert dims */
        UIView *root = w.rootViewController.view;
        if (root && root.tintAdjustmentMode != UIViewTintAdjustmentModeDimmed) { objc_setAssociatedObject(vc, "isim_dimmed", root, OBJC_ASSOCIATION_RETAIN_NONATOMIC); root.tintAdjustmentMode = UIViewTintAdjustmentModeDimmed; }
    }
    [vc _isim_appear:YES];
    void (^finish)(BOOL) = ^(BOOL f) { [vc _isim_didAppear]; if (done) done(); };
    if (![vc _isim_presentsAsSheet]) {
        v.frame = w.bounds; v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        [w addSubview:v];
        if (a && vc.modalPresentationStyle != UIModalPresentationOverFullScreen && ![vc isKindOfClass:NSClassFromString(@"UIAlertController")]) {
            CGRect end = v.frame;                                 /* full screen: slides up from the bottom */
            [UIView performWithoutAnimation:^{ v.frame = CGRectOffset(end, 0, end.size.height); }];
            isim_ui_animate(0.5, 0, 0, 1, 1.0, 0, ^{ v.frame = end; }, finish);
        } else dispatch_async(dispatch_get_main_queue(), ^{ finish(YES); });
        return;
    }
    CGRect b = w.bounds;
    BOOL phone = b.size.width < 700;
    UIView *container = [[UIView alloc] initWithFrame:b];
    container.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    UIView *dim = [[UIView alloc] initWithFrame:b];
    dim.backgroundColor = UIColor.blackColor; dim.alpha = 0;
    dim.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    [container addSubview:dim];
    CGRect end = sheet_frame(vc, b);
    v.autoresizingMask = UIViewAutoresizingNone;
    v.layer.cornerRadius = 10; v.layer.cornerCurve = kCACornerCurveContinuous; v.clipsToBounds = YES;
    [container addSubview:v];
    __IsimSheetPan *pan = [[__IsimSheetPan alloc] initWithTarget:vc action:@selector(_isim_sheetPan:)];
    pan.sheetController = vc;
    [v addGestureRecognizer:pan];
    /* the presenter's top-level view shrinks into a card behind the sheet (iPhone, first sheet level) */
    UIView *behind = _view; while (behind.superview && behind.superview != w) behind = behind.superview;
    BOOL stack = phone && behind.superview == w && !_sheetContainer;
    vc->_sheetContainer = container; vc->_sheetDim = dim; vc->_sheetBehind = stack ? behind : nil;
    if (stack) {
        vc->_sheetWindowBG = w.backgroundColor; vc->_sheetBehindClipped = behind.clipsToBounds; vc->_sheetBehindRadius = behind.layer.cornerRadius;
        w.backgroundColor = UIColor.blackColor;
        behind.clipsToBounds = YES; behind.layer.cornerRadius = 10; behind.layer.cornerCurve = kCACornerCurveContinuous;
    }
    [w addSubview:container];
    [UIView performWithoutAnimation:^{ v.frame = phone ? CGRectOffset(end, 0, b.size.height - end.origin.y) : CGRectOffset(end, 0, b.size.height); }];
    const struct isim_device *d = isim_ui_device();
    CGFloat sc = (b.size.width - 32) / b.size.width;
    CGFloat ty = (d->safe_top - 6) - b.size.height * (1 - sc) / 2;
    void (^anim)(void) = ^{
        v.frame = end;
        dim.alpha = stack ? 0.12 : 0.3;
        if (stack) behind.transform = CGAffineTransformTranslate(CGAffineTransformMakeScale(sc, sc), 0, ty / sc);
    };
    if (a) isim_ui_animate(0.5, 0, 0, 1, 1.0, 0, anim, finish);
    else { [UIView performWithoutAnimation:anim]; dispatch_async(dispatch_get_main_queue(), ^{ finish(YES); }); }
}
- (void)dismissViewControllerAnimated:(BOOL)a completion:(void (^)(void))done {
    if (isim_ui_dismiss(self, a, done)) return;                /* presented by UIPresentation.m */
    /* like UIKit: a child controller (e.g. the root of a presented navigation controller) forwards to its parent */
    UIViewController *presented = self.presentedViewController;
    if (!presented && !_modal) {
        if (_parent) [_parent dismissViewControllerAnimated:a completion:done];
        else if (done) dispatch_async(dispatch_get_main_queue(), done);      /* a window's root stays */
        return;
    }
    UIViewController *target = presented ?: self;
    UIViewController *presenter = target->_presenting;
    UIView *dimmed = objc_getAssociatedObject(target, "isim_dimmed");
    if (dimmed) { dimmed.tintAdjustmentMode = UIViewTintAdjustmentModeAutomatic; objc_setAssociatedObject(target, "isim_dimmed", nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
    if (target.presentedViewController) { [target dismissViewControllerAnimated:NO completion:nil]; }      /* nested presentations go too */
    UIView *container = target->_sheetContainer, *dim = target->_sheetDim, *behind = target->_sheetBehind, *v = target.view;
    if (presenter) presenter->_presented = nil;
    [target _isim_setPresenting:nil];
    container.userInteractionEnabled = NO;              /* touches reach the presenter while the sheet leaves */
    void (^finish)(BOOL) = ^(BOOL f) {
        [target _isim_appear:NO];
        if (container) {
            [container removeFromSuperview]; [v removeFromSuperview];
            if (behind) {
                behind.transform = CGAffineTransformIdentity;
                behind.clipsToBounds = target->_sheetBehindClipped; behind.layer.cornerRadius = target->_sheetBehindRadius;
                behind.window.backgroundColor = target->_sheetWindowBG;
            }
            target->_sheetContainer = target->_sheetDim = target->_sheetBehind = nil;
            v.layer.cornerRadius = 0; v.clipsToBounds = NO;
            for (UIGestureRecognizer *g in v.gestureRecognizers) if ([g isKindOfClass:[__IsimSheetPan class]]) [v removeGestureRecognizer:g];
        } else [v removeFromSuperview];
        if (done) done();
    };
    BOOL alert = [target isKindOfClass:NSClassFromString(@"UIAlertController")];
    if (!a || alert || (!container && target.modalPresentationStyle == UIModalPresentationOverFullScreen)) {
        if (behind) [UIView performWithoutAnimation:^{ behind.transform = CGAffineTransformIdentity; }];
        dispatch_async(dispatch_get_main_queue(), ^{ finish(YES); });
        return;
    }
    CGFloat h = (v.window ?: (UIView *)v.superview).bounds.size.height;
    isim_ui_animate(0.38, 0, UIViewAnimationOptionCurveEaseIn, 0, 0, 0, ^{
        v.frame = CGRectMake(v.frame.origin.x, h, v.frame.size.width, v.frame.size.height);
        dim.alpha = 0;
        if (behind) behind.transform = CGAffineTransformIdentity;
    }, finish);
}
/* interactive dismissal: follow the finger, then dismiss or spring back */
- (void)_isim_sheetPan:(__IsimSheetPan *)g {
    UIView *v = self.view, *container = _sheetContainer;
    if (!container) return;
    CGRect end = sheet_frame(self, container.bounds);
    CGFloat dy = MAX(0, [g translationInView:container].y);
    if (self.isModalInPresentation) dy = dy > 0 ? 18 * log1p(dy / 18) : 0;   /* rubber-band */
    if (g.state == UIGestureRecognizerStateChanged || g.state == UIGestureRecognizerStateBegan) {
        [UIView performWithoutAnimation:^{ v.frame = CGRectOffset(end, 0, dy); }];
    } else if (g.state == UIGestureRecognizerStateEnded || g.state == UIGestureRecognizerStateCancelled) {
        CGFloat vy = [g velocityInView:container].y;
        if (!self.isModalInPresentation && g.state == UIGestureRecognizerStateEnded && (dy > end.size.height * 0.25 || vy > 900)) {
            [self dismissViewControllerAnimated:YES completion:nil];
        } else isim_ui_animate(0.45, 0, 0, 1, 0.85, 0, ^{ v.frame = end; }, nil);
    }
}
@end
@interface UIGestureRecognizer (IsimTouch)
- (void)_isim_touch:(UITouch *)touch phase:(UITouchPhase)phase event:(UIEvent *)event;
@end
@implementation __IsimSheetPan { BOOL _ignoring; }
/* only drags that start in the sheet's top area (grabber / navigation bar) move the sheet */
- (void)_isim_touch:(UITouch *)touch phase:(UITouchPhase)phase event:(UIEvent *)event {
    if (phase == UITouchPhaseBegan) _ignoring = [touch locationInView:self.view].y > 64;
    if (!_ignoring) [super _isim_touch:touch phase:phase event:event];
}
@end

@interface UIWindowScene (IsimWindows)
- (NSMutableArray *)valueForKey_isimWindows;
@end
@interface UIWindow (IsimScene)
- (UIWindowScene *)valueForKey_isimScene;
@end
@interface UITouch (IsimTap)
- (void)setValue_isimTapCount:(NSUInteger)n;
@end

/* ================= UIWindow ================= */
const UIWindowLevel UIWindowLevelNormal = 0, UIWindowLevelAlert = 2000, UIWindowLevelStatusBar = 1000;
@interface UIWindowScene (IsimExternal)
- (UIWindow *)_isim_externalKey;
- (void)_isim_setExternalKey:(UIWindow *)w;
@end
/* a window of a scene on the external display (not drawn on the device, not touched) */
BOOL isim_ui_window_external(UIWindow *w) {
    if (w.screen != UIScreen.mainScreen && [w.screen _isim_isExternal]) return YES;    /* a window put on the CarPlay screen */
    UIWindowScene *s = [w valueForKey_isimScene];
    return s && ![s.session.role isEqualToString:UIWindowSceneSessionRoleApplication];
}
NSNotificationName const UIWindowDidBecomeVisibleNotification = @"UIWindowDidBecomeVisibleNotification";
NSNotificationName const UIWindowDidBecomeHiddenNotification = @"UIWindowDidBecomeHiddenNotification";
NSNotificationName const UIWindowDidBecomeKeyNotification = @"UIWindowDidBecomeKeyNotification";
NSNotificationName const UIWindowDidResignKeyNotification = @"UIWindowDidResignKeyNotification";
@implementation UIWindow
/* the app's windows say when they show and hide (isim's own overlay windows don't) */
- (void)setHidden:(BOOL)h {
    BOOL was = self.hidden;
    [super setHidden:h];
    if (was != h && ![self _isim_isSystemWindow])
        [NSNotificationCenter.defaultCenter postNotificationName:h ? UIWindowDidBecomeHiddenNotification : UIWindowDidBecomeVisibleNotification object:self];
}
- (UIWindowScene *)valueForKey_isimScene { return _windowScene; }
- (instancetype)initWithFrame:(CGRect)f {
    if ((self = [super initWithFrame:f])) { self.screen = UIScreen.mainScreen; self.hidden = YES; [UIApplication.sharedApplication _isim_addWindow:self]; [self _isim_movedToWindow:self]; }
    return self;
}
- (instancetype)initWithWindowScene:(UIWindowScene *)scene {
    if ((self = [self initWithFrame:scene.screen.bounds])) { self.screen = scene.screen; self.windowScene = scene; }
    return self;
}
static UIWindowScene *implicit_scene(void);
@synthesize windowScene = _windowScene;
- (UIWindowScene *)windowScene { return _windowScene ?: implicit_scene(); }
- (void)setWindowScene:(UIWindowScene *)s {
    _windowScene = s;
    NSMutableArray *list = [s valueForKey_isimWindows];
    if (list && [list indexOfObjectIdenticalTo:self] == NSNotFound) [list addObject:self];
}
- (UIWindow *)window { return self; }
- (UIEdgeInsets)safeAreaInsets {
    if (isim_ui_window_external(self)) return UIEdgeInsetsZero;                      /* an external display has no insets */
    const struct isim_device *d = isim_ui_device(); return UIEdgeInsetsMake(d->safe_top, d->safe_left, d->safe_bottom, d->safe_right);
}
/* a window on the external display is its scene's key window, never the app's (the device keeps its own) */
- (BOOL)isKeyWindow { return isim_ui_window_external(self) ? [_windowScene _isim_externalKey] == self : UIApplication.sharedApplication.keyWindow == self; }
- (BOOL)canBecomeKeyWindow { return YES; }
- (void)becomeKeyWindow {}
- (void)resignKeyWindow {}
- (void)makeKeyWindow { if (isim_ui_window_external(self)) [_windowScene _isim_setExternalKey:self]; else [UIApplication.sharedApplication _isim_windowBecameKey:self]; }
- (void)makeKeyAndVisible {
    self.hidden = NO;
    [self makeKeyWindow];
    [_rootViewController _isim_appear:YES];
    [self setNeedsLayout];
    UIViewController *root = _rootViewController;
    dispatch_async(dispatch_get_main_queue(), ^{ [root _isim_didAppear]; });
}
- (void)setRootViewController:(UIViewController *)vc {
    if (vc == _rootViewController) return;
    UIViewController *old = _rootViewController;
    if (old.isViewLoaded) { if (!self.hidden) [old _isim_appear:NO]; [old.view removeFromSuperview]; }
    _rootViewController = vc;
    if (!vc) return;
    UIView *v = vc.view;
    v.frame = self.bounds;
    v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    [self insertSubview:v atIndex:0];
    if (!self.hidden) { [vc _isim_appear:YES]; dispatch_async(dispatch_get_main_queue(), ^{ [vc _isim_didAppear]; }); }
}
- (UIResponder *)nextResponder { return (UIResponder *)_windowScene ?: (UIResponder *)UIApplication.sharedApplication; }
- (void)sendEvent:(UIEvent *)e {}
- (void)_isim_renderFrame { isim_ui_render_window(self); }
- (BOOL)_isim_isSystemWindow { return NO; }
@end

/* ================= scenes ================= */
UISceneSessionRole const UIWindowSceneSessionRoleApplication = @"UIWindowSceneSessionRoleApplication";
NSNotificationName const UISceneWillConnectNotification = @"UISceneWillConnectNotification";
NSNotificationName const UISceneDidActivateNotification = @"UISceneDidActivateNotification";
NSNotificationName const UISceneDidDisconnectNotification = @"UISceneDidDisconnectNotification";
NSNotificationName const UISceneSystemProtectionDidChangeNotification = @"UISceneSystemProtectionDidChangeNotification";
NSNotificationName const UISceneWillDeactivateNotification = @"UISceneWillDeactivateNotification";
NSNotificationName const UISceneWillEnterForegroundNotification = @"UISceneWillEnterForegroundNotification";
NSNotificationName const UISceneDidEnterBackgroundNotification = @"UISceneDidEnterBackgroundNotification";
UISceneSessionRole const UIWindowSceneSessionRoleExternalDisplayNonInteractive = @"UIWindowSceneSessionRoleExternalDisplayNonInteractive";
NSErrorDomain const UISceneErrorDomain = @"UISceneErrorDomain";

@interface UISceneSession ()
@property (nonatomic, readwrite, weak) UIScene *scene;
@property (nonatomic, readwrite) UISceneSessionRole role;
@property (nonatomic, readwrite, copy) UISceneConfiguration *configuration;
@property (nonatomic, readwrite) NSString *persistentIdentifier;
@end
@implementation UISceneSession @end
/* UISceneConnectionOptions: UISystemIntegration.m */
@implementation UISceneConfiguration
+ (instancetype)configurationWithName:(NSString *)n sessionRole:(UISceneSessionRole)r { return [[self alloc] initWithName:n sessionRole:r]; }
- (instancetype)initWithName:(NSString *)n sessionRole:(UISceneSessionRole)r { if ((self = [super init])) { _name = [n copy]; _role = [r copy]; } return self; }
- (id)copyWithZone:(NSZone *)z { UISceneConfiguration *c = [[UISceneConfiguration alloc] initWithName:_name sessionRole:_role]; c.sceneClass = _sceneClass; c.delegateClass = _delegateClass; c.storyboard = _storyboard; return c; }
@end

@interface UIScene ()
@property (nonatomic, readwrite) UISceneSession *session;
@property (nonatomic, readwrite) UISceneActivationState activationState;
@end
/* apps without a scene manifest still have a scene on iOS 13+: windows get an implicit one */
static UIWindowScene *implicit_scene(void) {
    static UIWindowScene *scene;
    if (!scene) {
        UISceneSession *session = [UISceneSession new];
        session.role = UIWindowSceneSessionRoleApplication;
        scene = [[UIWindowScene alloc] initWithSession:session connectionOptions:[UISceneConnectionOptions new]];
        session.scene = scene;
        scene.activationState = UISceneActivationStateForegroundActive;
    }
    return scene;
}
@implementation UIScene { NSString *_subtitle; }
- (instancetype)initWithSession:(UISceneSession *)s connectionOptions:(UISceneConnectionOptions *)o {
    if ((self = [super init])) { _session = s; _activationState = UISceneActivationStateUnattached; _title = @""; }
    return self;
}
- (UIResponder *)nextResponder { return UIApplication.sharedApplication; }
- (void)setTitle:(NSString *)t { _title = [t copy] ?: @""; }
- (NSString *)subtitle { return _subtitle ?: @""; }
- (void)setSubtitle:(NSString *)t { _subtitle = [t copy]; }
- (void)openURL:(NSURL *)url options:(UISceneOpenExternalURLOptions *)options completionHandler:(void (^)(BOOL))completion {
    NSMutableDictionary *o = [NSMutableDictionary dictionary];
    if (options.universalLinksOnly) o[UIApplicationOpenURLOptionUniversalLinksOnly] = @YES;
    if (options.eventAttribution) o[UIApplicationOpenExternalURLOptionsEventAttributionKey] = options.eventAttribution;
    [UIApplication.sharedApplication openURL:url options:o completionHandler:completion];
}
/* the launch screen (UILaunchScreen.m) waits for every extension to complete */
- (void)extendStateRestoration { extern void isim_ib_launch_screen_hold(BOOL hold); NSLog(@"isim: scene state restoration extended"); isim_ib_launch_screen_hold(YES); }
- (void)completeStateRestoration { extern void isim_ib_launch_screen_hold(BOOL hold); NSLog(@"isim: scene state restoration completed"); isim_ib_launch_screen_hold(NO); }
@end
@implementation UISceneOpenExternalURLOptions @end
@implementation UISceneActivationRequestOptions @end
@implementation UIWindowSceneActivationRequestOptions @end
@implementation UISceneDestructionRequestOptions @end
@implementation UIWindowSceneDestructionRequestOptions
- (instancetype)init { if ((self = [super init])) _windowDismissalAnimation = UIWindowSceneDismissalAnimationStandard; return self; }
@end
@interface UISceneSessionActivationRequest ()
@property (nonatomic, readwrite) UISceneSessionRole role;
@property (nonatomic, readwrite, nullable) UISceneSession *session;
@end
@implementation UISceneSessionActivationRequest
+ (instancetype)request { return [self requestWithRole:UIWindowSceneSessionRoleApplication]; }
+ (instancetype)requestWithRole:(UISceneSessionRole)role { UISceneSessionActivationRequest *r = [self new]; r.role = role; return r; }
- (instancetype)initForIsimRole:(UISceneSessionRole)role { if ((self = [super init])) _role = role; return self; }
+ (instancetype)requestWithSession:(UISceneSession *)session {
    if (!session) return nil;
    UISceneSessionActivationRequest *r = [self new]; r.role = session.role ?: UIWindowSceneSessionRoleApplication; r.session = session; return r;
}
- (id)copyWithZone:(NSZone *)z { UISceneSessionActivationRequest *r = [UISceneSessionActivationRequest new]; r.role = _role; r.session = _session; r.userActivity = _userActivity; r.options = _options; return r; }
@end
@implementation UISceneSizeRestrictions
- (instancetype)init { if ((self = [super init])) _allowsFullScreen = YES; return self; }
@end
@interface UIWindowSceneGeometry ()
@property (nonatomic, readwrite) CGRect systemFrame;
@property (nonatomic, readwrite) UIInterfaceOrientation interfaceOrientation;
@end
@implementation UIWindowSceneGeometry
- (BOOL)isInteractivelyResizing { return NO; }
- (id)copyWithZone:(NSZone *)z { return self; }
@end
/* a scene's coordinate space: its frame on the screen (split view) */
@interface __IsimSceneSpace : NSObject <UICoordinateSpace>
@property (nonatomic) CGRect frame;
@end
@implementation __IsimSceneSpace
- (CGRect)bounds { return (CGRect){ CGPointZero, _frame.size }; }
static CGPoint space_to_screen(id<UICoordinateSpace> s, CGPoint p) {
    if ([(id)s isKindOfClass:[__IsimSceneSpace class]]) return CGPointMake(p.x + ((__IsimSceneSpace *)s).frame.origin.x, p.y + ((__IsimSceneSpace *)s).frame.origin.y);
    if ([(id)s isKindOfClass:[UIView class]]) { UIView *v = (UIView *)s; CGPoint w = [v convertPoint:p toView:nil]; CGRect wf = v.window.frame; return CGPointMake(w.x + wf.origin.x, w.y + wf.origin.y); }
    return p;
}
static CGPoint space_from_screen(id<UICoordinateSpace> s, CGPoint p) {
    if ([(id)s isKindOfClass:[__IsimSceneSpace class]]) return CGPointMake(p.x - ((__IsimSceneSpace *)s).frame.origin.x, p.y - ((__IsimSceneSpace *)s).frame.origin.y);
    if ([(id)s isKindOfClass:[UIView class]]) { UIView *v = (UIView *)s; CGRect wf = v.window.frame; return [v convertPoint:CGPointMake(p.x - wf.origin.x, p.y - wf.origin.y) fromView:nil]; }
    return p;
}
- (CGPoint)convertPoint:(CGPoint)p toCoordinateSpace:(id<UICoordinateSpace>)s { return space_from_screen(s, space_to_screen(self, p)); }
- (CGPoint)convertPoint:(CGPoint)p fromCoordinateSpace:(id<UICoordinateSpace>)s { return space_from_screen(self, space_to_screen(s, p)); }
- (CGRect)convertRect:(CGRect)r toCoordinateSpace:(id<UICoordinateSpace>)s { return isim_ui_space_convert_rect(self, r, s, YES); }
- (CGRect)convertRect:(CGRect)r fromCoordinateSpace:(id<UICoordinateSpace>)s { return isim_ui_space_convert_rect(self, r, s, NO); }
@end
@implementation UIWindowScene { NSMutableArray<UIWindow *> *_windows; id<UITraitOverrides> _traitOverrides; CGRect _isimFrame; BOOL _isimHasFrame;
    UISceneSizeRestrictions *_sizeRestrictions; __IsimSceneSpace *_space; UIScreen *_isimScreen; __weak UIWindow *_isimExternalKey;
    UISceneClosureConfirmation *_closureConfirmation; }
- (UISceneClosureConfirmation *)closureConfirmation { return _closureConfirmation; }
- (void)setClosureConfirmation:(UISceneClosureConfirmation *)c { _closureConfirmation = [c copy]; }
/* a scene on the external display (UISceneAccessories.m) */
- (void)_isim_setScreen:(UIScreen *)screen { _isimScreen = screen; }
- (UIWindow *)_isim_externalKey { return _isimExternalKey; }
- (void)_isim_setExternalKey:(UIWindow *)w { _isimExternalKey = w; }
/* iOS 27: isim has one display per device, so the link is an ordinary display link */
- (CADisplayLink *)displayLinkWithTarget:(id)target selector:(SEL)sel { return [CADisplayLink displayLinkWithTarget:target selector:sel]; }
- (NSMutableArray *)valueForKey_isimWindows { if (!_windows) _windows = [NSMutableArray array]; return _windows; }
- (UIScreen *)screen { return _isimScreen ?: UIScreen.mainScreen; }
- (NSArray *)windows { return [_windows copy] ?: @[]; }
- (UIWindow *)keyWindow { for (UIWindow *w in _windows) if (w.isKeyWindow) return w; return nil; }
/* the scene's frame on the screen: the whole screen, or its side of a split view */
- (CGRect)_isim_frame { return _isimHasFrame ? _isimFrame : self.screen.bounds; }
- (void)_isim_setFrame:(CGRect)f { _isimFrame = f; _isimHasFrame = YES; }
- (BOOL)_isim_hasFrame { return _isimHasFrame; }
- (UITraitCollection *)_isim_traitsForWindowSize:(CGSize)size { return isim_ui_apply_overrides(isim_ui_traits_for_size(size), _traitOverrides, UIUserInterfaceStyleUnspecified); }
- (UITraitCollection *)traitCollection { return [self _isim_traitsForWindowSize:[self _isim_frame].size]; }
- (id<UITraitOverrides>)traitOverrides {
    if (!_traitOverrides) _traitOverrides = isim_ui_new_trait_overrides(^{ isim_ui_traits_invalidate(nil); isim_ui_set_needs_display(); });
    return _traitOverrides;
}
- (void)updateTraitsIfNeeded { isim_ui_traits_flush(); }
- (id<UICoordinateSpace>)coordinateSpace { if (!_space) _space = [__IsimSceneSpace new]; _space.frame = [self _isim_frame]; return _space; }
- (UISceneSizeRestrictions *)sizeRestrictions {
    if (UIDevice.currentDevice.userInterfaceIdiom != UIUserInterfaceIdiomPad) return nil;      /* iPhone scenes are not resizable */
    if (!_sizeRestrictions) { _sizeRestrictions = [UISceneSizeRestrictions new]; _sizeRestrictions.maximumSize = UIScreen.mainScreen.bounds.size; }
    return _sizeRestrictions;
}
- (UIWindowSceneGeometry *)effectiveGeometry {
    UIWindowSceneGeometry *g = [UIWindowSceneGeometry new];
    g.systemFrame = [self _isim_frame]; g.interfaceOrientation = self.interfaceOrientation;
    return g;
}
@end

/* ================= UIApplication ================= */
NSNotificationName const UIApplicationDidFinishLaunchingNotification = @"UIApplicationDidFinishLaunchingNotification",
    UIApplicationDidBecomeActiveNotification = @"UIApplicationDidBecomeActiveNotification",
    UIApplicationWillResignActiveNotification = @"UIApplicationWillResignActiveNotification",
    UIApplicationDidEnterBackgroundNotification = @"UIApplicationDidEnterBackgroundNotification",
    UIApplicationWillEnterForegroundNotification = @"UIApplicationWillEnterForegroundNotification",
    UIApplicationWillTerminateNotification = @"UIApplicationWillTerminateNotification";

static UIApplication *shared_app;
@interface UIApplication ()
@property (nonatomic, strong) id strongDelegate;
@property (nonatomic, readwrite) UIApplicationState applicationState;
@end
@implementation UIApplication {
    NSMutableArray<UIWindow *> *_allWindows;    /* isim: strong (Apple keeps windows weakly) */
    __weak UIWindow *_key;
    NSMutableSet<UIScene *> *_scenes;
    NSMutableSet<UISceneSession *> *_sessions;
}
+ (UIApplication *)sharedApplication { return shared_app; }
static BOOL status_bar_hidden;
- (BOOL)isStatusBarHidden { return status_bar_hidden; }
- (void)_isim_setStatusBarHidden:(BOOL)h {
    if (h == status_bar_hidden) return;
    status_bar_hidden = h; isim_set_status_bar_hidden(h); isim_ui_set_needs_display();
}
- (instancetype)init {
    if ((self = [super init])) { _allWindows = [NSMutableArray array]; _scenes = [NSMutableSet set]; _sessions = [NSMutableSet set]; _applicationState = UIApplicationStateInactive; if (!shared_app) shared_app = self; }
    return self;
}
- (void)_isim_addWindow:(UIWindow *)w { if ([_allWindows indexOfObjectIdenticalTo:w] == NSNotFound) [_allWindows addObject:w]; }
- (void)_isim_removeWindow:(UIWindow *)w { [_allWindows removeObjectIdenticalTo:w]; }
/* the idle timer: the shell's auto-lock (ISIM_AUTOLOCK) leaves the device on while the foreground app disables it */
static BOOL idle_timer_disabled;
- (BOOL)isIdleTimerDisabled { return idle_timer_disabled; }
- (void)setIdleTimerDisabled:(BOOL)d {
    idle_timer_disabled = d;
    NSLog(@"isim: idle timer %@", d ? @"disabled" : @"enabled");
    if (isim_shell_present()) isim_shell_request(ISIM_SHELL_SYSTEM, "idle-timer", d ? "1" : "0", NULL);
}
- (void)_isim_windowBecameKey:(UIWindow *)w {
    UIWindow *old = _key; if (old == w) return;
    [old resignKeyWindow];
    if (old) [NSNotificationCenter.defaultCenter postNotificationName:UIWindowDidResignKeyNotification object:old];
    _key = w; [w becomeKeyWindow];
    if (w) [NSNotificationCenter.defaultCenter postNotificationName:UIWindowDidBecomeKeyNotification object:w];
    isim_ui_set_needs_display();
}
- (UIWindow *)keyWindow { return _key; }
- (NSArray *)windows { return [_allWindows copy]; }
- (NSSet *)connectedScenes { return [_scenes copy]; }
- (NSSet *)openSessions { return [_sessions copy]; }
/* Info.plist UIRequiresFullScreen: before iPadOS 26 an iPad app with it opts out of multitasking (no split view, one
   scene); iPadOS 26's windowing ignores it (deprecated) */
static BOOL requires_full_screen(void) {
    return isim_ui_os_major() < 26 && [NSBundle.mainBundle.infoDictionary[@"UIRequiresFullScreen"] boolValue];
}
/* Info.plist UIApplicationSceneManifest > UIApplicationSupportsMultipleScenes, on iPad (iPhones show one scene) */
- (BOOL)supportsMultipleScenes {
    NSDictionary *m = NSBundle.mainBundle.infoDictionary[@"UIApplicationSceneManifest"];
    BOOL multi = [m isKindOfClass:[NSDictionary class]] && [m[@"UIApplicationSupportsMultipleScenes"] boolValue] && UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad;
    if (multi && requires_full_screen()) {
        static dispatch_once_t once;
        dispatch_once(&once, ^{ NSLog(@"isim: UIRequiresFullScreen: the app opts out of multitasking (one full-screen scene, no split view)"); });
        return NO;
    }
    return multi;
}
- (void)_isim_removeScene:(UIScene *)s session:(UISceneSession *)ss { if (s) [_scenes removeObject:s]; if (ss) [_sessions removeObject:ss]; }
- (UIResponder *)nextResponder { return [self.delegate isKindOfClass:[UIResponder class]] ? (UIResponder *)self.delegate : nil; }
- (void)sendEvent:(UIEvent *)e {}
- (void)beginIgnoringInteractionEvents {}
- (void)endIgnoringInteractionEvents {}
- (BOOL)sendAction:(SEL)action to:(id)target from:(id)sender forEvent:(UIEvent *)event {
    if (!target) {
        for (UIResponder *r = [sender isKindOfClass:[UIResponder class]] ? sender : nil; r; r = r.nextResponder)
            if ([r respondsToSelector:action]) { target = r; break; }
    }
    if (!target) return NO;
    ((void (*)(id, SEL, id, id))[target methodForSelector:action])(target, action, sender, event);
    return YES;
}
+ (NSString *)openSettingsURLString { return @"app-settings:"; }
+ (NSString *)openNotificationSettingsURLString { return @"app-settings:notifications"; }   /* the app's notification settings */
BOOL isim_sys_can_open_url(NSURL *url);
BOOL isim_sys_route_url(NSURL *url, NSDictionary *options, void (^completion)(BOOL));
static BOOL can_open(NSURL *url) {
    NSString *s = url.scheme.lowercaseString;
    return [@[@"http", @"https", @"mailto", @"tel", @"sms", @"app-settings"] containsObject:s ?: @""] || isim_sys_can_open_url(url);
}
/* one of the app's own URL schemes (Info.plist CFBundleURLTypes) */
static BOOL own_scheme(NSString *scheme) {
    NSDictionary *info = NSBundle.mainBundle.infoDictionary;
    for (NSDictionary *t in [info[@"CFBundleURLTypes"] isKindOfClass:[NSArray class]] ? info[@"CFBundleURLTypes"] : @[])
        for (id s in [t isKindOfClass:[NSDictionary class]] && [t[@"CFBundleURLSchemes"] isKindOfClass:[NSArray class]] ? t[@"CFBundleURLSchemes"] : @[])
            if ([s isKindOfClass:[NSString class]] && [[s lowercaseString] isEqualToString:scheme]) return YES;
    return NO;
}
/* iOS 9+: an app may only ask about the URL schemes in its Info.plist LSApplicationQueriesSchemes (the first 50, iOS 15+),
   its own (CFBundleURLTypes) and the system's (web, mail, phone, messages, Settings); openURL is not limited */
static BOOL may_query_scheme(NSString *scheme) {
    if ([@[@"http", @"https", @"mailto", @"tel", @"sms", @"facetime", @"facetime-audio", @"app-settings"] containsObject:scheme]) return YES;
    NSDictionary *info = NSBundle.mainBundle.infoDictionary;
    NSArray *declared = info[@"LSApplicationQueriesSchemes"];
    if ([declared isKindOfClass:[NSArray class]]) {
        NSUInteger n = 0;
        for (id d in declared) {
            if (++n > 50) { NSLog(@"isim: LSApplicationQueriesSchemes lists more than 50 schemes: the rest are ignored (iOS 15+)"); break; }
            if ([d isKindOfClass:[NSString class]] && [[d lowercaseString] isEqualToString:scheme]) return YES;
        }
    }
    return own_scheme(scheme);
}
- (BOOL)canOpenURL:(NSURL *)url {
    NSString *s = url.scheme.lowercaseString ?: @"";
    if (!may_query_scheme(s)) {
        NSLog(@"-canOpenURL: failed for URL: \"%@\" - error: \"This app is not allowed to query for scheme %@\"", url.absoluteString, s);
        return NO;
    }
    return own_scheme(s) || can_open(url);
}
- (void)openURL:(NSURL *)url options:(NSDictionary *)options completionHandler:(void (^)(BOOL))completion {
    { extern void isim_ui_record_attribution(id, NSURL *); id a = options[UIApplicationOpenExternalURLOptionsEventAttributionKey]; if (a) isim_ui_record_attribution(a, url); }
    if (isim_sys_route_url(url, options, completion)) return;     /* another app's URL scheme or universal link */
    NSString *scheme = url.scheme.lowercaseString ?: @"";
    if ([scheme isEqualToString:@"app-settings"] && isim_shell_present()) {
        NSString *settings = [isim_ui_system_apps_dir() stringByAppendingPathComponent:@"Settings.app"];
        NSString *target = [url.absoluteString isEqualToString:@"app-settings:accessibility"] ? @"app-settings:@accessibility"   /* AccessibilitySettings.openSettings */
            : [url.absoluteString isEqualToString:@"app-settings:passwordoptions"] ? @"app-settings:@passwordoptions"   /* ASSettingsHelper */
            : [url.absoluteString hasPrefix:@"app-settings:@"] ? url.absoluteString                  /* a system page (SFSafariSettings: @safari-…) */
            : [NSString stringWithFormat:@"app-settings:%@%@", NSBundle.mainBundle.bundleIdentifier ?: @"",
                            [url.absoluteString isEqualToString:@"app-settings:notifications"] ? @"/notifications" : @""];
        isim_shell_request(ISIM_SHELL_LAUNCH, settings.UTF8String, [settings stringByAppendingPathComponent:@"Settings"].UTF8String, target.UTF8String);
        NSLog(@"isim: open URL %@ -> Settings", url.absoluteString);
        if (completion) dispatch_async(dispatch_get_main_queue(), ^{ completion(YES); });
        return;
    }
    BOOL hostOpen = [@[@"http", @"https", @"mailto"] containsObject:scheme] && isim_open_url(url.absoluteString.UTF8String);
    if ([scheme isEqualToString:@"app-settings"]) NSLog(@"isim: open URL %@ (the app's page in Settings; isim has no Settings app)", url.absoluteString);
    else NSLog(@"isim: open URL %@%@", url.absoluteString, hostOpen ? @" (opened on the host)" : @" (not opened; ISIM_OPEN_URLS=1 opens http/mailto on the host)");
    if (completion) dispatch_async(dispatch_get_main_queue(), ^{ completion(can_open(url)); });
}
- (void)_isim_addScene:(UIScene *)s session:(UISceneSession *)ss { if (s) [_scenes addObject:s]; if (ss) [_sessions addObject:ss]; }
/* push notifications (UISystemIntegration.m): a device token, like the Simulator (Xcode 14+); payloads from `isim push` */
void isim_sys_register_remote(void);
void isim_sys_unregister_remote(void);
BOOL isim_sys_remote_registered(void);
NSInteger isim_sys_badge(void);
void isim_sys_set_badge(NSInteger n);
- (void)registerForRemoteNotifications { isim_sys_register_remote(); }
- (void)unregisterForRemoteNotifications { isim_sys_unregister_remote(); }
- (BOOL)isRegisteredForRemoteNotifications { return isim_sys_remote_registered(); }
/* the home screen shows the badge when the app may badge (UNAuthorizationOptionBadge) */
- (NSInteger)applicationIconBadgeNumber { return isim_sys_badge(); }
- (void)setApplicationIconBadgeNumber:(NSInteger)n { isim_sys_set_badge(n); }
@end

/* ================= UIApplicationMain + run loop ================= */
static UITouch *cur_touch;
static NSMutableArray<UIGestureRecognizer *> *cur_gestures;
static NSTimeInterval last_tap_time; static CGPoint last_tap_point; static NSUInteger last_tap_count;

BOOL isim_ui_window_on_screen(UIWindow *w);
BOOL isim_ui_scenes_split(void);
static UIWindow *top_window(void) {
    UIWindow *best = UIApplication.sharedApplication.keyWindow;
    for (UIWindow *w in UIApplication.sharedApplication.windows)
        if (!w.hidden && ![w _isim_isSystemWindow] && !isim_ui_window_external(w) && (!best || best.hidden || w.windowLevel > best.windowLevel)) best = w;
    return best && !best.hidden ? best : nil;
}

static UIEvent *cur_event;
static NSMutableDictionary<NSNumber *, UITouch *> *active_touches;     /* finger -> touch */

static BOOL scroll_view_pan(UIGestureRecognizer *g) {
    UIView *v = g.view;
    return [v isKindOfClass:[UIScrollView class]] && g == ((UIScrollView *)v).panGestureRecognizer;
}

/* A sideways start is not a veto of the whole touch sequence. Wait
   for travel on a scrollable axis. For a large first sample crossing
   both thresholds, let a competing pan take the dominant direction. */
BOOL isim_ui_scroll_pan_waits(UIPanGestureRecognizer *pan) {
    if (!scroll_view_pan(pan) || pan.numberOfTouches != 1) return NO;
    UIScrollView *s = (UIScrollView *)pan.view;
    BOOL x = [s _canScrollX], y = [s _canScrollY];
    if (x == y) return NO;
    CGPoint t = [pan translationInView:s];
    double along = fabs(x ? t.x : t.y), across = fabs(x ? t.y : t.x);
    if (along <= 10) return YES;
    if (along >= across || ![cur_gestures containsObject:pan]) return NO;
    for (UIGestureRecognizer *g in cur_gestures) {
        if (g == pan || !g.enabled || g.state != UIGestureRecognizerStatePossible || !scroll_view_pan(g)) continue;
        UIScrollView *other = (UIScrollView *)g.view;
        if (!other.scrollEnabled) continue;
        CGPoint p = [pan translationInView:other];
        if (fabs(p.x) > fabs(p.y) ? [other _canScrollX] : [other _canScrollY]) return YES;
    }
    return NO;
}

/* Use the same scope for delivery and cancellation. A finger on the presenter
   behind an undimmed sheet does not belong to the sheet's pan. */
static BOOL gesture_gets_touch(UIGestureRecognizer *g, UITouch *t) {
    return t == cur_touch || ([g _isim_acceptsExtraTouches] && [t.view isDescendantOfView:g.view]);
}

/* A recognizer that cancels touches in its view just recognized: the hit view gets
 * touchesCancelled once and no further touch callbacks for this sequence. */
void isim_ui_gesture_recognized(UIGestureRecognizer *g) {
    if (g.state == UIGestureRecognizerStateBegan && [cur_gestures containsObject:g]) {
        /* other recognizers still waiting give way to an exclusive one (or to anyone, if their delegate says not simultaneous) */
        for (UIGestureRecognizer *o in [cur_gestures copy]) {
            if (o == g || o.state != UIGestureRecognizerStatePossible || ![cur_gestures containsObject:o]) continue;
            id<UIGestureRecognizerDelegate> d = g.delegate, od = o.delegate;
            BOOL simul = ([d respondsToSelector:@selector(gestureRecognizer:shouldRecognizeSimultaneouslyWithGestureRecognizer:)] && [d gestureRecognizer:g shouldRecognizeSimultaneouslyWithGestureRecognizer:o])
                      || ([od respondsToSelector:@selector(gestureRecognizer:shouldRecognizeSimultaneouslyWithGestureRecognizer:)] && [od gestureRecognizer:o shouldRecognizeSimultaneouslyWithGestureRecognizer:g]);
            /* The innermost scroll view able to pan in this direction wins, unless both can participate. */
            if (!simul && (g._isim_exclusive || (scroll_view_pan(g) && scroll_view_pan(o)))) {
                [cur_gestures removeObjectIdenticalTo:o];
                [o _isim_yieldTouchSequence:cur_touch event:cur_event];
            }
        }
    }
    if (!g.cancelsTouchesInView || !cur_touch || ![cur_gestures containsObject:g]) return;
    for (UITouch *t in active_touches.allValues) {
        if (!t.isimViewTracking || !gesture_gets_touch(g, t)) continue;
        UIView *v = t.view;
        NSMutableSet *ts = [NSMutableSet set];
        for (UITouch *other in active_touches.allValues) {
            if (other.view != v || !other.isimViewTracking || !gesture_gets_touch(g, other)) continue;
            other.isimViewTracking = NO;
            [ts addObject:other];
        }
        [v touchesCancelled:ts withEvent:cur_event];
    }
}

/* Touches. A touch sequence starts with the first finger down and ends when the last finger lifts; the second finger
 * (host Option-drag, script pinch/rotate2/twofinger; ev->pad = 1) joins it. Recognizers collected for the first touch
 * also get later touches inside their view if they handle several touches (pinch, rotation, pan, custom subclasses);
 * a view gets the extra touches if it isMultipleTouchEnabled (or the touch began on another view). */
static NSMutableSet<UITouch *> *all_touches(void) { return [NSMutableSet setWithArray:active_touches.allValues ?: @[]]; }
/* cur_touch anchors the recognizer list until all fingers lift. It may
   already be up, and a different single-touch view may still be busy. */
static BOOL view_accepts_touch(UITouch *t) {
    if (t == cur_touch || t.view.multipleTouchEnabled) return YES;
    for (UITouch *other in active_touches.allValues)
        if (other.isimViewTracking && other.view == t.view) return NO;
    return YES;
}
static BOOL gesture_claims_touch(UITouch *t) {
    if (t == cur_touch) return NO;
    for (UIGestureRecognizer *g in cur_gestures)
        if (g.enabled && g.cancelsTouchesInView && (g.state == UIGestureRecognizerStateBegan || g.state == UIGestureRecognizerStateChanged)
            && gesture_gets_touch(g, t)) return YES;
    return NO;
}
static BOOL synthesizing;
/* Both fingers' moves of one frame (a scripted two-finger gesture, an Option-drag) arrive as two events, finger 0's
 * first, and under the shell not always in the same batch of events. On iOS they come in one UIEvent: the run loop holds
 * finger 0's move until the next event and, when that is finger 1's move, moves finger 1 first (premove_second_finger),
 * so recognizers never see one finger moved and the other not (with the distance and angle between them off by a whole
 * step: a stray pinch or rotation when a late frame makes the step big, issue #35). */
static UITouch *premoved;                        /* finger 1, already at its new location for finger 0's move */
static struct isim_event held_move;              /* finger 0's move, until the next event (run_loop_once) */
static BOOL holding;
static double held_at;
static BOOL holds_first_finger_move(const struct isim_event *ev) {
    return ev->type == ISIM_EV_TOUCH_MOVE && ev->pad != 1 && active_touches[@0] && active_touches[@1];
}
static void premove_second_finger(const struct isim_event *ev) {
    UITouch *t = active_touches[@1];
    if (ev->type != ISIM_EV_TOUCH_MOVE || ev->pad != 1 || !t) return;
    CGRect wf = t.window.frame;
    [t _isim_setPhase:UITouchPhaseMoved location:CGPointMake(ev->x - wf.origin.x, ev->y - wf.origin.y) time:ev->timestamp];
    premoved = t;
}
/* a tap on the status bar scrolls the scroll view with scrollsToTop to its top (UIScrollView.m); held until the finger
   lifts or moves: a drag, or a tap with nothing to scroll, reaches the app as before */
static BOOL sb_pending, sb_replaying;
static struct isim_event sb_down;
static BOOL in_status_bar(CGPoint p) {
    UIWindow *kw = UIApplication.sharedApplication.keyWindow;
    CGRect f = kw.windowScene.statusBarManager.statusBarFrame;
    return f.size.height > 0 && p.y >= 0 && p.y < f.size.height && p.x >= 0 && p.x < kw.frame.size.width;
}
static void handle_touch(const struct isim_event *ev);
static BOOL status_bar_touch(const struct isim_event *ev) {
    int finger = ev->pad == 1 ? 1 : 0;
    if (!sb_pending) {
        if (synthesizing || sb_replaying || finger || ev->type != ISIM_EV_TOUCH_DOWN || active_touches.count || !in_status_bar(CGPointMake(ev->x, ev->y))) return NO;
        sb_pending = YES; sb_down = *ev;
        return YES;
    }
    if (!finger && ev->type == ISIM_EV_TOUCH_MOVE && hypot(ev->x - sb_down.x, ev->y - sb_down.y) <= 10) return YES;
    sb_pending = NO;
    if (!finger && ev->type == ISIM_EV_TOUCH_UP && isim_ui_status_bar_tap(UIApplication.sharedApplication.keyWindow)) return YES;
    sb_replaying = YES; handle_touch(&sb_down); sb_replaying = NO;   /* not a status bar tap: the touch goes to the app after all */
    return NO;
}
/* a Pencil sample's estimated properties are final a frame later: touchesEstimatedPropertiesUpdated: on its view and
   the recognizers that saw it */
static void deliver_estimate_update(UITouch *t, UIView *v, NSArray *recognizers) {
    UITouch *u = [t _isim_estimateUpdate];
    NSArray *gs = [recognizers copy];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.008 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        NSSet *set = [NSSet setWithObject:u];
        [v touchesEstimatedPropertiesUpdated:set];
        for (UIGestureRecognizer *g in gs) [g touchesEstimatedPropertiesUpdated:set];
    });
}
/* ================= scroll events (trackpad / mouse wheel; script `scroll`) =================
   The innermost pan recognizer under the pointer whose allowedScrollTypesMask takes the scroll type turns the scroll
   into a pan (a scroll view's pan takes all types). A wheel step is a whole pan; a trackpad scroll ends when told or
   after a pause. */
@interface UIPanGestureRecognizer (IsimScroll)
- (BOOL)_isim_scrollPhase:(int)phase delta:(CGPoint)d at:(CGPoint)wp time:(double)t;
@end
static __weak UIPanGestureRecognizer *scroll_pan;
static NSUInteger scroll_gen;
static void end_scroll(void) {
    UIPanGestureRecognizer *g = scroll_pan;
    scroll_pan = nil;
    [g _isim_scrollPhase:2 delta:CGPointZero at:CGPointZero time:isim_time()];
}
static void handle_scroll(const struct isim_event *ev) {
    double dx = 0, dy = 0; sscanf(ev->text, "%lf %lf", &dx, &dy);
    UIScrollType type = ev->pad ? UIScrollTypeContinuous : UIScrollTypeDiscrete;
    CGPoint p = CGPointMake(ev->x, ev->y);
    UIPanGestureRecognizer *g = scroll_pan;
    if (g && !g.view.window) { scroll_pan = nil; g = nil; }
    if (!g) {
        UIEvent *e = [[UIEvent alloc] initWithIsimScroll];
        NSArray *ws = [UIApplication.sharedApplication.windows sortedArrayUsingComparator:^NSComparisonResult(UIWindow *a, UIWindow *b) {
            return a.windowLevel > b.windowLevel ? NSOrderedAscending : a.windowLevel < b.windowLevel ? NSOrderedDescending : NSOrderedSame; }];
        UIView *hit = nil;
        for (UIWindow *c in ws) {
            if (c.hidden || !CGRectContainsPoint(c.frame, p) || !isim_ui_window_on_screen(c)) continue;
            if ((hit = [c hitTest:CGPointMake(p.x - c.frame.origin.x, p.y - c.frame.origin.y) withEvent:e])) break;
        }
        for (UIView *v = hit; v && !g; v = v.superview)
            for (UIGestureRecognizer *r in v.gestureRecognizers) {
                if (![r isKindOfClass:[UIPanGestureRecognizer class]] || !r.enabled) continue;
                if (!(((UIPanGestureRecognizer *)r).allowedScrollTypesMask & (1 << type)) || ![r shouldReceiveEvent:e]) continue;
                /* A vertical wheel/trackpad gesture over a horizontal child can belong to its parent. */
                UIPanGestureRecognizer *candidate = (UIPanGestureRecognizer *)r;
                CGPoint wp = CGPointMake(p.x - v.window.frame.origin.x, p.y - v.window.frame.origin.y);
                [candidate _isim_setLastEvent:e];
                if (![candidate _isim_scrollPhase:0 delta:CGPointZero at:wp time:ev->timestamp] ||
                    ![candidate _isim_scrollPhase:1 delta:CGPointMake(dx, dy) at:CGPointZero time:ev->timestamp]) continue;
                g = candidate; break;
            }
        if (!g) return;
        NSLog(@"isim: %@ scroll to %@", type == UIScrollTypeContinuous ? @"trackpad" : @"wheel", NSStringFromClass(g.view.class));
        scroll_pan = g;
    } else if (![g _isim_scrollPhase:1 delta:CGPointMake(dx, dy) at:CGPointZero time:ev->timestamp]) { scroll_pan = nil; return; }
    NSUInteger gen = ++scroll_gen;
    if (ev->mods == 3 || type == UIScrollTypeDiscrete) { end_scroll(); return; }
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.15 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        if (gen == scroll_gen && scroll_pan) end_scroll();       /* the fingers left the trackpad */
    });
}
static void handle_touch(const struct isim_event *ev) {
    if (!synthesizing && isim_ui_touch_filtered(ev)) return;              /* VoiceOver, drag sessions (UIKitInputPrivate.h) */
    if (!active_touches) active_touches = [NSMutableDictionary dictionary];
    if (status_bar_touch(ev)) return;
    CGPoint p = CGPointMake(ev->x, ev->y);
    int finger = ev->pad == 1 ? 1 : 0;
    if (ev->type == ISIM_EV_TOUCH_DOWN && active_touches[@(finger)]) {    /* a lost up: end the old touch first */
        struct isim_event up = *ev; up.type = ISIM_EV_TOUCH_UP; handle_touch(&up);
    }
    if (ev->type == ISIM_EV_TOUCH_DOWN && cur_touch && active_touches.count) {
        /* another finger joins the sequence */
        UIWindow *w = cur_touch.window;
        CGPoint wp = CGPointMake(p.x - w.frame.origin.x, p.y - w.frame.origin.y);
        UIView *hit = [w hitTest:wp withEvent:nil] ?: cur_touch.view;
        UITouch *t = [[UITouch alloc] initWithIsimView:hit window:w location:wp time:ev->timestamp];
        [t _isim_setFinger:finger];
        active_touches[@(finger)] = t;
    } else if (ev->type == ISIM_EV_TOUCH_DOWN) {
        /* front-most window (by level) whose frame contains the point and has a view there */
        NSArray *ws = [UIApplication.sharedApplication.windows sortedArrayUsingComparator:^NSComparisonResult(UIWindow *a, UIWindow *b) {
            return a.windowLevel > b.windowLevel ? NSOrderedAscending : a.windowLevel < b.windowLevel ? NSOrderedDescending : NSOrderedSame; }];
        UIWindow *w = nil; UIView *hit = nil;
        for (UIWindow *c in ws) {
            if (c.hidden || !CGRectContainsPoint(c.frame, p) || !isim_ui_window_on_screen(c)) continue;
            hit = [c hitTest:CGPointMake(p.x - c.frame.origin.x, p.y - c.frame.origin.y) withEvent:nil];
            if (hit) { w = c; break; }
        }
        if (!hit) { cur_touch = nil; return; }
        { extern void isim_ui_attribution_touch(UIWindow *, CGPoint); isim_ui_attribution_touch(w, CGPointMake(p.x - w.frame.origin.x, p.y - w.frame.origin.y)); }
        if (!w.isKeyWindow && isim_ui_scenes_split() && w.windowScene && w.windowLevel == UIWindowLevelNormal) [w makeKeyWindow];   /* the touched side of a split view */
        cur_touch = [[UITouch alloc] initWithIsimView:hit window:w location:CGPointMake(p.x - w.frame.origin.x, p.y - w.frame.origin.y) time:ev->timestamp];
        UIView *kept = isim_ui_scroll_touch_target(hit, cur_touch);     /* touchesShouldBegin:withEvent:inContentView: NO */
        if (kept != hit) { hit = kept; [cur_touch _isim_setView:hit]; }
        [cur_touch _isim_setFinger:finger];
        if (!strcmp(ev->text, "pointer")) [cur_touch _isim_setPointer];   /* before recognizers are asked (shouldReceiveTouch) */
        [active_touches removeAllObjects];
        active_touches[@(finger)] = cur_touch;
        if (ev->timestamp - last_tap_time < 0.35 && hypot(p.x - last_tap_point.x, p.y - last_tap_point.y) < 20) [cur_touch setValue_isimTapCount:last_tap_count + 1];
        cur_gestures = [NSMutableArray array];
        /* UIKit rule: a tap on a UIControl is not taken over by tap recognizers on its superviews */
        UIControl *control = nil;
        for (UIView *v = hit; v; v = v.superview) if ([v isKindOfClass:[UIControl class]] && ((UIControl *)v).enabled) { control = (UIControl *)v; break; }
        BOOL aboveControl = NO;
        NSUInteger firstScrollPan = NSNotFound;
        /* like UIScrollView.touchesShouldCancel(in:): dragging a control that tracks drags (a slider, a color spectrum, a
           custom control overriding continueTracking) does not scroll its scroll view; buttons still scroll lists */
        BOOL dragControl = [control isKindOfClass:[UISlider class]] || (control && [control methodForSelector:@selector(continueTrackingWithTouch:withEvent:)] !=
                           [UIControl instanceMethodForSelector:@selector(continueTrackingWithTouch:withEvent:)]);
        for (UIView *v = hit; v; v = v.superview) {
            for (UIGestureRecognizer *g in v.gestureRecognizers) {
                if (!g.enabled || (aboveControl && [g isKindOfClass:[UITapGestureRecognizer class]] && !g._isim_takesControlTaps)) continue;
                BOOL isScrollPan = scroll_view_pan(g);
                if (isScrollPan) {
                    if (!isim_ui_scroll_may_take((UIScrollView *)v, hit, !(aboveControl && dragControl))) continue;   /* touchesShouldCancelInContentView: */
                } else if (aboveControl && dragControl && [g isKindOfClass:[UIPanGestureRecognizer class]]) continue;
                id<UIGestureRecognizerDelegate> gd = g.delegate;
                if (![g _isim_allowsTouch:cur_touch]) continue;              /* allowedTouchTypes */
                if ([gd respondsToSelector:@selector(gestureRecognizer:shouldReceiveTouch:)] && ![gd gestureRecognizer:g shouldReceiveTouch:cur_touch]) continue;
                [g _isim_beginTouchSequence];         /* forget touches of an earlier sequence it was dropped from */
                /* An exclusive pan (notably a leading-edge pop) must decide before the scroll pan
                   crosses the same movement threshold. A declined edge drag still scrolls normally. */
                if (firstScrollPan != NSNotFound && g._isim_exclusive && [g isKindOfClass:[UIPanGestureRecognizer class]]) {
                    [cur_gestures insertObject:g atIndex:firstScrollPan++];
                } else {
                    if (firstScrollPan == NSNotFound && isScrollPan) firstScrollPan = cur_gestures.count;
                    [cur_gestures addObject:g];
                }
            }
            if (v == control) aboveControl = YES;
        }
    }
    UITouch *t = active_touches[@(finger)];
    if (!t) return;
    double pf, pa, pz;                                       /* a Pencil touch (script `pencil`) */
    BOOL pencilSample = !strncmp(ev->text, "pencil ", 7) && sscanf(ev->text + 7, "%lf %lf %lf", &pf, &pa, &pz) == 3;
    if (pencilSample) { [t _isim_setPencilForce:pf altitude:pa azimuth:pz]; if (ev->type != ISIM_EV_TOUCH_UP) [t _isim_newPencilSample]; }
    if (!strcmp(ev->text, "pointer")) [t _isim_setPointer];
    UITouchPhase phase = ev->type == ISIM_EV_TOUCH_DOWN ? UITouchPhaseBegan : ev->type == ISIM_EV_TOUCH_MOVE ? UITouchPhaseMoved : UITouchPhaseEnded;
    CGRect wf = t.window.frame;
    if (t == premoved && phase == UITouchPhaseMoved) premoved = nil;     /* moved already (with finger 0's move) */
    else [t _isim_setPhase:phase location:CGPointMake(p.x - wf.origin.x, p.y - wf.origin.y) time:ev->timestamp];
    for (UITouch *o in active_touches.allValues) if (o != t && o != premoved) [o _isim_setStationary];
    UIEvent *e = [[UIEvent alloc] initWithIsimTouches:all_touches()];
    cur_event = e;
    NSSet *set = [NSSet setWithObject:t];
    UIView *v = t.view;
    /* Began reaches the view before recognizers act on it, as on iOS (no delaysTouchesBegan). */
    BOOL begin = phase == UITouchPhaseBegan && view_accepts_touch(t);
    BOOL deferred = begin && gesture_claims_touch(t);
    if (begin && !deferred) {
        t.isimViewTracking = YES;
        [v touchesBegan:set withEvent:e];
    }
    for (UIGestureRecognizer *g in [cur_gestures copy]) {
        if (![cur_gestures containsObject:g]) continue;
        if (!gesture_gets_touch(g, t)) continue;
        if (phase == UITouchPhaseBegan && t == cur_touch && ![g shouldReceiveEvent:e]) { [cur_gestures removeObject:g]; continue; }
        [g _isim_setLastEvent:e];
        BOOL mayRecognize = deferred && g.cancelsTouchesInView && g.state != UIGestureRecognizerStateEnded;
        [g _isim_touch:t phase:phase event:e];
        /* A custom recognizer can also complete successfully on this down. */
        if (mayRecognize && g.state == UIGestureRecognizerStateEnded) deferred = NO;
    }
    /* An extra finger may cancel an active recognizer (e.g. a one-finger
       pan). Only suppress its Began if the gesture still owns it. */
    if (deferred && !gesture_claims_touch(t)) {
        t.isimViewTracking = YES;
        [v touchesBegan:set withEvent:e];
    }
    if (t.isimViewTracking) {
        if (phase == UITouchPhaseMoved) [v touchesMoved:set withEvent:e];
        else if (phase == UITouchPhaseEnded) {
            t.isimViewTracking = NO;
            [v touchesEnded:set withEvent:e];
        }
    }
    if (pencilSample && phase != UITouchPhaseEnded) deliver_estimate_update(t, t.isimViewTracking ? v : nil, cur_gestures);
    if (phase == UITouchPhaseEnded) {
        [active_touches removeObjectForKey:@(finger)];
        if (t == cur_touch) { last_tap_time = ev->timestamp; last_tap_point = p; last_tap_count = t.tapCount; }
        if (!active_touches.count) { cur_touch = nil; cur_gestures = nil; cur_event = nil; }
    }
}
/* VoiceOver activation: a tap at a screen point that skips the touch filters */
void isim_ui_synthesize_tap(CGPoint p) {
    synthesizing = YES;
    struct isim_event ev = { .type = ISIM_EV_TOUCH_DOWN, .x = p.x, .y = p.y, .timestamp = isim_time() };
    handle_touch(&ev);
    ev.type = ISIM_EV_TOUCH_UP; ev.timestamp = isim_time() + 0.01;
    handle_touch(&ev);
    synthesizing = NO;
}
/* the touches currently down (drag sessions, VoiceOver) */
NSSet<UITouch *> *isim_ui_active_touches(void) { return all_touches(); }

/* hardware key presses and releases (USB HID usage in ev->pad) for GameController's GCKeyboard */
static void post_hardware_key(const struct isim_event *ev, BOOL down) {
    if (ev->pad <= 0) return;
    [NSNotificationCenter.defaultCenter postNotificationName:@"_IsimHardwareKey" object:nil
                                                    userInfo:@{ @"usage": @(ev->pad), @"down": @(down), @"key": @(ev->key), @"mods": @(ev->mods) }];
}

/* hardware keyboard / scripted typing goes to the first responder if it accepts key input */
static void handle_key(const struct isim_event *ev) {
    if (ev->type == ISIM_EV_KEY) post_hardware_key(ev, YES);
    if (ev->type == ISIM_EV_KEY) {
        /* Device > Shake: Ctrl+Shift+Z, or the script command `shake` */
        BOOL ctrlShift = (ev->mods & 0x00c0) && (ev->mods & 0x0003);
        if (ev->key == 0x7fff0001 || (ctrlShift && (ev->key == 'z' || ev->key == 'Z'))) { isim_ui_shake(); return; }
        if (isim_ui_hardware_key(ev->pad, ev->key, ev->mods, YES)) return;     /* a UIKeyCommand took it */
    }
    id fr = isim_ui_first_responder();
    /* text navigation and editing shortcuts (arrows, Shift-select, Cmd/Ctrl+A/C/X/V, forward delete) */
    if (ev->type == ISIM_EV_KEY && [fr conformsToProtocol:@protocol(IsimEditableText)] && isim_ui_text_handle_key(fr, ev->pad, ev->mods)) { isim_ui_set_needs_display(); return; }
    if (![fr respondsToSelector:@selector(insertText:)]) return;
    if (ev->type == ISIM_EV_TEXT) [fr insertText:@(ev->text)];
    else if (ev->key == 8) [fr deleteBackward];
    else if (ev->key == 13) [fr insertText:@"\n"];
    else if (ev->key == 9) [fr insertText:@"\t"];
    isim_ui_set_needs_display();
}

/* iSim only caches successful method lookups. Avoid walking every method
 * list twice per node for repeated classes with neither optional hook.
 * Keep misses local to one dump and always ask views with dynamic hooks. */
struct view_dump { SEL entity; Class plain[32]; };
static BOOL dump_has_standard_lookup(Class cls) {
    SEL responds = @selector(respondsToSelector:), resolve = @selector(resolveInstanceMethod:);
    return class_getMethodImplementation(cls, responds) == class_getMethodImplementation(NSObject.class, responds) &&
           class_getMethodImplementation(object_getClass(cls), resolve) == class_getMethodImplementation(object_getClass(UIResponder.class), resolve);
}
static void dump_node(FILE *out, UIView *v, int depth, struct view_dump *dump) {
    CGRect f = [v _isim_layoutFrame];                         /* (untransformed: tests compare layouts) */
    NSString *ident = isim_ui_accessibility_identifier(v);
    Class cls = object_getClass(v);
    unsigned slot = ((uintptr_t)cls >> 4) & 31;
    BOOL plain = dump->plain[slot] == cls;
    BOOL hasText = !plain && [v respondsToSelector:@selector(_isim_dumpText)];
    NSString *label = hasText ? [(id)v _isim_dumpText]
        : cls == UIView.class ? nil
        : [v isKindOfClass:[UILabel class]] ? ((UILabel *)v).text : [v isKindOfClass:[UIButton class]] ? ((UIButton *)v).currentTitle
        : [v isKindOfClass:[UITextField class]] ? [NSString stringWithFormat:@"\"%@\"%@", ((UITextField *)v).text, v.isFirstResponder ? @" (editing)" : @""]
        : [v isKindOfClass:[UIScrollView class]] ? [NSString stringWithFormat:@"offset %g, content %g x %g, inset bottom %g%@", ((UIScrollView *)v).contentOffset.y,
              ((UIScrollView *)v).contentSize.width, ((UIScrollView *)v).contentSize.height, ((UIScrollView *)v).adjustedContentInset.bottom,
              !((UIScrollView *)v).showsVerticalScrollIndicator && !((UIScrollView *)v).showsHorizontalScrollIndicator ? @", indicators hidden" : @""]
        : [v isKindOfClass:[UISwitch class]] ? (((UISwitch *)v).on ? @"on" : @"off")
        : [v isKindOfClass:[UISlider class]] ? [NSString stringWithFormat:@"%g", ((UISlider *)v).value]
        : [v isKindOfClass:[UISegmentedControl class]] ? [NSString stringWithFormat:@"segment %ld", (long)((UISegmentedControl *)v).selectedSegmentIndex] : nil;
    static int ax = -1;
    if (ax < 0) { const char *e = getenv("ISIM_DUMP_ACCESSIBILITY"); ax = e && *e && strcmp(e, "0"); }   /* ax="label, value, traits" */
    NSString *axs = ax ? isim_ui_accessibility_dump(v) : nil;
    /* app entities annotated on the view (AppIntents' appEntityIdentifier / appEntityUIElementProvider) */
    SEL entitySel = dump->entity;
    BOOL hasEntity = !plain && [v respondsToSelector:entitySel];
    if (!plain && !hasText && !hasEntity && dump_has_standard_lookup(cls)) dump->plain[slot] = cls;
    NSString *entity = hasEntity ? ((NSString *(*)(id, SEL))objc_msgSend)(v, entitySel) : nil;
    fprintf(out, "%*s%s (%g %g; %g x %g)%s%s%s%s%s%s%s%s%s%s%s\n", depth * 2, "", class_getName(cls), f.origin.x, f.origin.y, f.size.width, f.size.height,
            v.hidden ? " hidden" : "", v.alpha < 1 ? " alpha<1" : "", ident ? " id=" : "", ident ? ident.UTF8String : "", label ? " text=" : "", label ? label.UTF8String : "",
            axs ? " ax=\"" : "", axs ? axs.UTF8String : "", axs ? "\"" : "", entity ? " entity=" : "", entity ? entity.UTF8String : "");
    for (UIView *s in v.subviews) dump_node(out, s, depth + 1, dump);
}
static void dump_view_to(FILE *out, UIView *v, int depth) {
    struct view_dump dump = { .entity = NSSelectorFromString(@"_isim_appEntityDescription") };
    dump_node(out, v, depth, &dump);
}
static void dump_view(UIView *v, int depth) { dump_view_to(stderr, v, depth); }
/* "dump views FILE": the view tree into FILE, written whole (temporary file + rename) for tests that poll it */
static void dump_views_file(const char *path) {
    char tmp[1100]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) { fprintf(stderr, "isim: cannot write %s\n", tmp); return; }
    for (UIWindow *w in UIApplication.sharedApplication.windows) dump_view_to(f, w, 0);
    fclose(f);
    rename(tmp, path);
}

/* scripted touches addressed by accessibilityIdentifier (ISIM_SCRIPT tapid/holdid) */
static UIView *find_identified(UIView *v, NSString *ident) {
    if (v.hidden || v.alpha <= 0.01) return nil;
    for (UIView *s in v.subviews.reverseObjectEnumerator) { UIView *f = find_identified(s, ident); if (f) return f; }
    return [isim_ui_accessibility_identifier(v) isEqualToString:ident] ? v : nil;
}
static UIView *find_text(UIView *v, NSString *text, CGRect visible) {
    if (v.hidden || v.alpha <= 0.01) return nil;
    for (UIView *s in v.subviews.reverseObjectEnumerator) { UIView *f = find_text(s, text, visible); if (f) return f; }
    NSString *t = [v isKindOfClass:[UILabel class]] ? ((UILabel *)v).text : [v isKindOfClass:[UIButton class]] ? ((UIButton *)v).currentTitle : nil;
    if (![t isEqualToString:text]) return nil;
    CGRect r = [v convertRect:v.bounds toView:nil];
    return CGRectIntersectsRect(r, visible) ? v : nil;              /* on screen (not scrolled away) */
}
static void handle_id_touch(const struct isim_event *ev) {
    NSString *ident = @(ev->text);
    BOOL byText = ev->type == ISIM_EV_TEXT_DOWN || ev->type == ISIM_EV_TEXT_UP;
    UIView *found = nil;
    NSArray *windows = UIApplication.sharedApplication.windows;
    for (UIWindow *w in windows.reverseObjectEnumerator)
        if (!w.hidden && !isim_ui_window_external(w) && (found = byText ? find_text(w, ident, w.bounds) : find_identified(w, ident))) break;
    if (!found) { NSLog(byText ? @"isim: no visible view showing text '%@'" : @"isim: no visible view with accessibilityIdentifier '%@'", ident); return; }
    if ((ev->type == ISIM_EV_ID_DOWN || ev->type == ISIM_EV_TEXT_DOWN) && ev->mods != 1) {
        /* like XCUITest before a tap: scroll the enclosing scroll views (innermost first) until the view is visible, so
           `tapid` reaches a row below the fold (a no-op for a view already on screen) */
        BOOL scrolled = NO;
        for (UIView *v = found.superview; v; v = v.superview) {
            if (![v isKindOfClass:[UIScrollView class]] || !((UIScrollView *)v).scrollEnabled) continue;
            UIScrollView *sv = (UIScrollView *)v;
            CGRect r = [found convertRect:found.bounds toView:sv];
            UIEdgeInsets in = sv.adjustedContentInset;
            CGRect visible = UIEdgeInsetsInsetRect(sv.bounds, in);
            if (CGRectContainsRect(visible, r)) continue;
            [sv scrollRectToVisible:r animated:NO];
            scrolled = YES;
        }
        if (scrolled) { [found.window layoutIfNeeded]; NSLog(@"isim: scrolled '%@' into view", ident); }
    }
    CGRect b = found.bounds;
    CGPoint p = [found convertPoint:CGPointMake(CGRectGetMidX(b), CGRectGetMidY(b)) toView:nil];
    p = [found.window convertPoint:p toView:nil];
    struct isim_event t = *ev;
    t.type = ev->type == ISIM_EV_ID_DOWN || ev->type == ISIM_EV_TEXT_DOWN ? ISIM_EV_TOUCH_DOWN : ISIM_EV_TOUCH_UP;
    t.x = p.x + found.window.frame.origin.x; t.y = p.y + found.window.frame.origin.y;
    if (ev->type == ISIM_EV_ID_DOWN && ev->mods == 1) {          /* script "swipeid ID dx dy seconds" */
        double x0 = t.x, y0 = t.y, dx = ev->x, dy = ev->y, dur = fmax(0.05, ev->key / 1000.0), start = isim_time();
        handle_touch(&t);
        __block double kPrev = 0, tPrev = start;
        isim_scheduled_common_timer(1.0 / 60, YES, ^(NSTimer *timer) {
            double now = isim_time(), k = fmin(1, (now - start) / dur);
            /* at most a tenth of the swipe per move: on a starved CPU the timer fires late, and one big jump would only
               get a pan recognised (its translation starts there), so the content would not move at all */
            int steps = (int)fmax(1, ceil((k - kPrev) * 10 - 1e-9));
            for (int j = 1; j <= steps; j++) {
                double kj = kPrev + (k - kPrev) * j / steps;
                struct isim_event m = { .type = ISIM_EV_TOUCH_MOVE, .x = x0 + dx * kj, .y = y0 + dy * kj, .timestamp = tPrev + (now - tPrev) * j / steps };
                handle_touch(&m);
            }
            kPrev = k; tPrev = now;
            if (k >= 1) {
                struct isim_event up = { .type = ISIM_EV_TOUCH_UP, .x = x0 + dx, .y = y0 + dy, .timestamp = now };
                [timer invalidate];
                handle_touch(&up);
            }
        });
        return;
    }
    handle_touch(&t);
}

@implementation UITouch (IsimTap)
- (void)setValue_isimTapCount:(NSUInteger)n { self.tapCount = n; }
@end

static void render_frame(void) {
    { extern void isim_ui_trait_registrations_tick(void); isim_ui_trait_registrations_tick(); }
    isim_ui_keyboard_check();
    { extern void isim_ui_accessibility_frame_tick(void); isim_ui_accessibility_frame_tick(); }
    isim_ui_update_links_fire();                      /* UIUpdateLink (UIUpdates.m): the phases before the display links */
    isim_ui_display_links_fire();
    { extern void isim_ui_update_links_stage(int); isim_ui_update_links_stage(1); }   /* after them, before the commit */
    isim_ui_animations_tick();
    UIWindow *key = top_window();
    extern UIViewController *isim_ui_status_bar_owner(UIViewController *, BOOL);   /* UIViewControllerExtras.m */
    UIViewController *vc = isim_ui_status_bar_owner(key.rootViewController, NO), *hider = isim_ui_status_bar_owner(key.rootViewController, YES);
    UIStatusBarStyle st = vc ? vc.preferredStatusBarStyle : UIStatusBarStyleDefault;
    /* view-controller-based status bar hiding (UIViewControllerBasedStatusBarAppearance, default YES) */
    static int vc_based = -1;
    if (vc_based < 0) { id k = NSBundle.mainBundle.infoDictionary[@"UIViewControllerBasedStatusBarAppearance"]; vc_based = k ? [k boolValue] : 1; }
    if (vc_based && vc) {
        BOOL hide = hider.prefersStatusBarHidden || status_bar_hidden;
        static int shown_hidden = -1;
        if (hide != shown_hidden) { shown_hidden = hide; isim_set_status_bar_hidden(hide); }
    }
    UIView *styleSource = vc.viewIfLoaded ?: key;
    BOOL dark = (styleSource ? styleSource.traitCollection.userInterfaceStyle : isim_ui_style()) == UIUserInterfaceStyleDark;
    isim_set_status_bar_style(st == UIStatusBarStyleLightContent ? 0 : st == UIStatusBarStyleDarkContent ? 1 : !dark);
    isim_frame_begin();
    NSArray *ws = [UIApplication.sharedApplication.windows sortedArrayUsingComparator:^NSComparisonResult(UIWindow *a, UIWindow *b) {
        return a.windowLevel < b.windowLevel ? NSOrderedAscending : a.windowLevel > b.windowLevel ? NSOrderedDescending : NSOrderedSame; }];
    if (isim_ui_scenes_split()) { double black[4] = { 0, 0, 0, 1 }; CGRect sb = UIScreen.mainScreen.bounds; isim_gfx_fill_rounded(0, 0, sb.size.width, sb.size.height, 0, black); }   /* split view divider */
    for (UIWindow *w in ws) if (!w.hidden && isim_ui_window_on_screen(w)) [w _isim_renderFrame];
    CGFloat brightness = UIScreen.mainScreen.brightness;     /* adapted: a lower screen brightness dims the frame */
    if (brightness < 0.999) { double dim[4] = { 0, 0, 0, (1 - brightness) * 0.8 }; CGRect sb = UIScreen.mainScreen.bounds; isim_gfx_fill_rounded(0, 0, sb.size.width, sb.size.height, 0, dim); }
    isim_frame_end();
    { extern void isim_ui_update_links_stage(int); isim_ui_update_links_stage(2); }   /* after the commit */
}

/* ---- Debug > Simulate Memory Warning (script memorywarning): the app delegate, the notification, every view
   controller in the windows (children and presented ones included) ---- */
NSNotificationName const UIApplicationDidReceiveMemoryWarningNotification = @"UIApplicationDidReceiveMemoryWarningNotification";
NSNotificationName const UIApplicationSignificantTimeChangeNotification = @"UIApplicationSignificantTimeChangeNotification";
NSNotificationName const UIApplicationUserDidTakeScreenshotNotification = @"UIApplicationUserDidTakeScreenshotNotification";
NSNotificationName const UIApplicationProtectedDataWillBecomeUnavailable = @"UIApplicationProtectedDataWillBecomeUnavailable";
NSNotificationName const UIApplicationProtectedDataDidBecomeAvailable = @"UIApplicationProtectedDataDidBecomeAvailable";
/* a significant time change: local midnight, a time zone change (the delegate, then the notification) */
static void significant_time_change(void) {
    UIApplication *app = UIApplication.sharedApplication;
    id<UIApplicationDelegate> d = app.delegate;
    NSLog(@"isim: significant time change");
    if ([d respondsToSelector:@selector(applicationSignificantTimeChange:)]) [d applicationSignificantTimeChange:app];
    [NSNotificationCenter.defaultCenter postNotificationName:UIApplicationSignificantTimeChangeNotification object:app];
}
static NSTimer *midnight_timer;
static void schedule_midnight(void) {
    [midnight_timer invalidate];
    NSTimeInterval now = NSDate.date.timeIntervalSince1970, off = [NSTimeZone.systemTimeZone secondsFromGMTForDate:NSDate.date];
    NSDate *next = [NSDate dateWithTimeIntervalSince1970:(floor((now + off) / 86400) + 1) * 86400 - off];   /* the next local midnight */
    midnight_timer = [[NSTimer alloc] initWithFireDate:next interval:0 repeats:NO block:^(NSTimer *t) { significant_time_change(); schedule_midnight(); }];
    [NSRunLoop.mainRunLoop addTimer:midnight_timer forMode:NSRunLoopCommonModes];
}
static void vc_memory_warning(UIViewController *vc, NSMutableSet *seen) {
    if (!vc || [seen containsObject:vc]) return;
    [seen addObject:vc];
    [vc didReceiveMemoryWarning];
    for (UIViewController *c in vc.childViewControllers) vc_memory_warning(c, seen);
    if (vc.presentedViewController.presentingViewController == vc) vc_memory_warning(vc.presentedViewController, seen);
}
void isim_ui_memory_warning(void) {
    UIApplication *app = UIApplication.sharedApplication; id<UIApplicationDelegate> d = app.delegate;
    NSLog(@"isim: received memory warning");
    if ([d respondsToSelector:@selector(applicationDidReceiveMemoryWarning:)]) [d applicationDidReceiveMemoryWarning:app];
    [NSNotificationCenter.defaultCenter postNotificationName:UIApplicationDidReceiveMemoryWarningNotification object:app];
    NSMutableSet *seen = [NSMutableSet set];
    for (UIWindow *w in app.windows) vc_memory_warning(w.rootViewController, seen);
}

/* ---- shell lifecycle (isim boot): background/foreground, settings, URLs ---- */
NSString *isim_ui_system_apps_dir(void) {
    const char *e = getenv("ISIM_SYSTEM_APPS");
    return e && *e ? @(e) : [[@(isim_bundle_path()) stringByDeletingLastPathComponent] stringByAppendingPathComponent:@"."];
}
/* installed apps: ISIM_APPS or <isim data>/Applications */
NSString *isim_ui_installed_apps_dir(void) {
    const char *e = getenv("ISIM_APPS");
    extern NSString *isim_data_dir(void);
    return e && *e ? @(e) : [isim_data_dir() stringByAppendingPathComponent:@"Applications"];
}
static BOOL backgrounded;
/* UISystemIntegration.m: launch payloads (quick actions, user activities), state restoration, background work */
NSDictionary *isim_sys_launch_options(void);
void isim_sys_did_finish_launching(BOOL result);
void isim_sys_configure_connection(UISceneConnectionOptions *options, UISceneSession *session);
void isim_sys_scene_connected(UIScene *scene);
BOOL isim_sys_deliver_launch(void);
BOOL isim_sys_open_url(NSString *url);
BOOL isim_sys_background_launch(void);
void isim_sys_after_background_launch(void);
void isim_sys_entered_background(void);
void isim_sys_mark_background(void);
void isim_sys_entered_foreground(void);
void isim_sys_event(const char *text);
static NSDictionary *pending_scene_manifest;     /* launched in the background: the UI scene connects on first foreground */
void isim_ui_scenes_launch(NSDictionary *manifest);
/* the scenes on screen (UIScenes section below): the app's foreground/background moves only them */
static NSArray<UIScene *> *on_screen_scenes(void);
static void each_scene_delegate(void (^f)(UIScene *, id<UISceneDelegate>)) {
    for (UIScene *s in on_screen_scenes()) f(s, s.delegate);
}
BOOL isim_sys_background_audio(void);
static void enter_background(void) {
    if (!isim_sys_background_audio()) isim_audio_suspend(1);       /* like an interrupted audio session (UIBackgroundModes audio + a playback category keep playing) */
    if (backgrounded) return;
    UIApplication *app = UIApplication.sharedApplication; id<UIApplicationDelegate> d = app.delegate;
    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
    each_scene_delegate(^(UIScene *s, id<UISceneDelegate> sd) { if ([sd respondsToSelector:@selector(sceneWillResignActive:)]) [sd sceneWillResignActive:s];
        [nc postNotificationName:UISceneWillDeactivateNotification object:s]; });
    if ([d respondsToSelector:@selector(applicationWillResignActive:)]) [d applicationWillResignActive:app];
    [nc postNotificationName:UIApplicationWillResignActiveNotification object:app];
    backgrounded = YES; app.applicationState = UIApplicationStateBackground;
    isim_sys_mark_background();
    each_scene_delegate(^(UIScene *s, id<UISceneDelegate> sd) { s.activationState = UISceneActivationStateBackground; if ([sd respondsToSelector:@selector(sceneDidEnterBackground:)]) [sd sceneDidEnterBackground:s];
        [nc postNotificationName:UISceneDidEnterBackgroundNotification object:s]; });
    if ([d respondsToSelector:@selector(applicationDidEnterBackground:)]) [d applicationDidEnterBackground:app];
    [nc postNotificationName:UIApplicationDidEnterBackgroundNotification object:app];
    [isim_ui_first_responder() resignFirstResponder];
    extern void isim_ui_scenes_user_dismissed(void);
    isim_ui_scenes_user_dismissed();                             /* destructionConditions: userInitiatedDismissal */
    isim_sys_entered_background();
}
static void enter_foreground(void) {
    isim_audio_suspend(0);
    if (!backgrounded) { isim_ui_set_needs_display(); return; }
    UIApplication *app = UIApplication.sharedApplication; id<UIApplicationDelegate> d = app.delegate;
    unsetenv("ISIM_LAUNCH_BACKGROUND");                     /* no longer a background launch (Foundation reads it) */
    isim_sys_entered_foreground();
    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
    each_scene_delegate(^(UIScene *s, id<UISceneDelegate> sd) { s.activationState = UISceneActivationStateForegroundInactive; if ([sd respondsToSelector:@selector(sceneWillEnterForeground:)]) [sd sceneWillEnterForeground:s];
        [nc postNotificationName:UISceneWillEnterForegroundNotification object:s]; });
    if ([d respondsToSelector:@selector(applicationWillEnterForeground:)]) [d applicationWillEnterForeground:app];
    [nc postNotificationName:UIApplicationWillEnterForegroundNotification object:app];
    /* values changed in Settings (Settings.bundle) while the app was in the background */
    if ([NSUserDefaults.standardUserDefaults respondsToSelector:NSSelectorFromString(@"_isim_reloadFromDisk")] &&
        ((BOOL (*)(id, SEL))objc_msgSend)(NSUserDefaults.standardUserDefaults, NSSelectorFromString(@"_isim_reloadFromDisk")))
        [nc postNotificationName:@"NSUserDefaultsDidChangeNotification" object:NSUserDefaults.standardUserDefaults];
    backgrounded = NO; app.applicationState = UIApplicationStateActive;
    if (idle_timer_disabled && isim_shell_present()) isim_shell_request(ISIM_SHELL_SYSTEM, "idle-timer", "1", NULL);
    each_scene_delegate(^(UIScene *s, id<UISceneDelegate> sd) { s.activationState = UISceneActivationStateForegroundActive; if ([sd respondsToSelector:@selector(sceneDidBecomeActive:)]) [sd sceneDidBecomeActive:s];
        [nc postNotificationName:UISceneDidActivateNotification object:s]; });
    if ([d respondsToSelector:@selector(applicationDidBecomeActive:)]) [d applicationDidBecomeActive:app];
    [nc postNotificationName:UIApplicationDidBecomeActiveNotification object:app];
    if (pending_scene_manifest) { NSDictionary *m = pending_scene_manifest; pending_scene_manifest = nil; isim_ui_scenes_launch(m); }
    isim_ui_set_needs_layout();
}
static void settings_changed(void) {
    extern void isim_ui_reload_settings(void);
    extern void isim_reapply_time_zone_setting(void);
    isim_ui_reload_settings();
    NSString *zone = NSTimeZone.systemTimeZone.name;
    isim_reapply_time_zone_setting();                 /* Date & Time > Time Zone applies live */
    if (![zone isEqualToString:NSTimeZone.systemTimeZone.name]) { significant_time_change(); schedule_midnight(); }
    isim_ui_accessibility_reload_settings();          /* Settings > Accessibility (Dynamic Type, VoiceOver, ...) */
    isim_ui_traits_flush();                           /* appearance, Dynamic Type, contrast, bold text: traitCollectionDidChange: */
    [NSNotificationCenter.defaultCenter postNotificationName:@"_IsimSettingsChanged" object:nil];
    isim_ui_set_needs_display();
}
static void deliver_url(NSString *s) {
    if (isim_sys_open_url(s)) return;          /* quick actions, user activities, scene URL contexts */
    NSURL *url = [NSURL URLWithString:s];
    if (!url) return;
    extern BOOL isim_ui_open_web_url(NSURL *url);
    if (isim_ui_open_web_url(url)) return;            /* http(s): a universal link of this app, or Safari (UIUniversalLinks.m) */
    UIApplication *app = UIApplication.sharedApplication; id<UIApplicationDelegate> d = app.delegate;
    NSLog(@"isim: opening URL %@ in the app", s);
    if ([d respondsToSelector:@selector(application:openURL:options:)]) [(id)d application:app openURL:url options:@{}];
    [NSNotificationCenter.defaultCenter postNotificationName:@"_IsimOpenURL" object:url];     /* SwiftUI .onOpenURL */
}

static void layout_all(void) {
    isim_ui_traits_flush();
    for (int i = 0; i < 4 && isim_ui_take_layout(); i++)
    {
        NSArray *ws = UIApplication.sharedApplication.windows;
        isim_ui_layout_roots(ws);
        for (UIWindow *w in ws) [w _isim_layoutPass];
    }
}

static Class class_named(NSString *name) {
    if (!name.length) return Nil;
    Class c = NSClassFromString(name);
    if (!c) NSLog(@"isim: class '%@' not found", name);
    return c;
}

/* ================= scenes: connection, multiple windows, sessions =================
 * Scene-based apps connect a scene at launch (the scene manifest, or the app delegate's configuration). On iPad with
 * UIApplicationSupportsMultipleScenes, requestSceneSessionActivation / activateSceneSession(for:) connect more
 * scenes (or bring an existing session back): up to two are on screen side by side (split view: 1/2, 2/3 or 1/3 of
 * the width after their sizeRestrictions.minimumSize, a 10 pt divider), a prominent request takes the whole screen,
 * the others wait in the background (activationState background, their windows neither drawn nor touched).
 * requestSceneSessionDestruction disconnects a scene and discards its session (application:didDiscardSceneSessions:).
 * Open sessions are kept in the app container (Library/isim/SceneSessions.plist: identifier, configuration name,
 * userInfo, state restoration activity) and reconnected on the next launch, like iPadOS restores an app's windows;
 * closing the app in the app switcher discards them (reported by application:didDiscardSceneSessions: next launch). */
static NSDictionary *scene_manifest;
static NSMutableArray<UIWindowScene *> *shown_scenes;            /* on screen, left to right */
static BOOL scenes_multi(void) { return UIApplication.sharedApplication.supportsMultipleScenes; }
static NSArray<UIScene *> *on_screen_scenes(void) {
    NSMutableArray *a = [NSMutableArray arrayWithArray:shown_scenes ?: @[]];
    for (UIScene *s in UIApplication.sharedApplication.connectedScenes)       /* other kinds and the external display's scenes */
        if ((![s isKindOfClass:[UIWindowScene class]] || ![s.session.role isEqualToString:UIWindowSceneSessionRoleApplication]) && ![a containsObject:s]) [a addObject:s];
    return a;
}
BOOL isim_ui_scenes_split(void) { return shown_scenes.count > 1; }
/* windows of a connected scene that is not on screen are not drawn (their scene waits in the background) */
BOOL isim_ui_window_on_screen(UIWindow *w) {
    if (isim_ui_window_external(w)) return NO;                    /* on the external display (UISceneAccessories.m) */
    UIWindowScene *s = w.windowScene;
    if (!s || !shown_scenes || ![UIApplication.sharedApplication.connectedScenes containsObject:s]) return YES;
    return [shown_scenes containsObject:s];
}
static NSString *sessions_file(void) {
    NSString *d = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/isim"];
    [NSFileManager.defaultManager createDirectoryAtPath:d withIntermediateDirectories:YES attributes:nil error:NULL];
    return [d stringByAppendingPathComponent:@"SceneSessions.plist"];
}
@interface UISceneConnectionOptions (IsimAccessory)
- (void)_isim_setSceneAccessoryUserInfo:(id)userInfo;
@end
@interface UIWindowScene (IsimScreen)
- (void)_isim_setScreen:(UIScreen *)screen;
@end
@interface NSUserActivity (IsimPlist)
- (NSDictionary *)_isim_plist;
+ (NSUserActivity *)_isim_activityWithPlist:(NSDictionary *)plist;
@end
/* the open sessions, in the order they were connected, the ones on screen marked */
static NSMutableArray<UISceneSession *> *session_order;
void isim_ui_scene_destruction_changed(void);
static void save_sessions(void) {
    isim_ui_scene_destruction_changed();
    if (!scenes_multi()) return;
    NSMutableArray *out = [NSMutableArray array];
    for (UISceneSession *ss in session_order) {
        NSMutableDictionary *e = [NSMutableDictionary dictionary];
        e[@"id"] = ss.persistentIdentifier ?: @"";
        if (ss.configuration.name) e[@"config"] = ss.configuration.name;
        if (ss.userInfo && [NSPropertyListSerialization propertyList:ss.userInfo isValidForFormat:NSPropertyListBinaryFormat_v1_0]) e[@"userInfo"] = ss.userInfo;
        if (ss.stateRestorationActivity) e[@"activity"] = [ss.stateRestorationActivity _isim_plist];
        NSUInteger at = [shown_scenes indexOfObjectIdenticalTo:(UIWindowScene *)ss.scene];
        if (at != NSNotFound) e[@"shown"] = @(at + 1);             /* position on screen, 1 = leading */
        [out addObject:e];
    }
    [@{ @"sessions": out } writeToFile:sessions_file() atomically:YES];
}
static void scene_log(void) {
    NSMutableArray *parts = [NSMutableArray array];
    for (UISceneSession *ss in session_order) {
        UIWindowScene *s = (UIWindowScene *)ss.scene;
        if (!s) continue;
        CGRect f = [s respondsToSelector:@selector(_isim_frame)] ? [s _isim_frame] : CGRectZero;
        [parts addObject:[shown_scenes containsObject:s] ? [NSString stringWithFormat:@"%@ (%g..%g)", ss.persistentIdentifier, f.origin.x, CGRectGetMaxX(f)]
                                                       : [NSString stringWithFormat:@"%@ (background)", ss.persistentIdentifier]];
    }
    NSLog(@"isim: scenes: %@", [parts componentsJoinedByString:@", "]);
}

/* ---- layout: the scenes on screen take the whole screen, or split it ---- */
/* transition: the root controllers get viewWillTransitionToSize (a split-view resize; rotation does its own) */
extern id isim_ui_immediate_coordinator(void);
extern void isim_ui_coordinator_finish(id coordinator);
static void apply_scene_frame(UIWindowScene *s, CGRect f, BOOL transition, UIInterfaceOrientation oldOrientation, CGRect old) {
    __IsimSceneSpace *oldSpace = [__IsimSceneSpace new]; oldSpace.frame = old;
    UITraitCollection *oldTraits = [s _isim_traitsForWindowSize:old.size];
    BOOL placed = [s _isim_hasFrame];                   /* a scene's first placement is not an update */
    [s _isim_setFrame:f];
    id coord = transition && !CGSizeEqualToSize(old.size, f.size) ? isim_ui_immediate_coordinator() : nil;
    if (coord) for (UIWindow *w in s.windows) [w.rootViewController viewWillTransitionToSize:f.size withTransitionCoordinator:coord];
    for (UIWindow *w in s.windows) if (!CGRectEqualToRect(w.frame, f)) { w.frame = f; [w setNeedsLayout]; }
    if (coord) isim_ui_coordinator_finish(coord);
    if (placed && (!CGSizeEqualToSize(old.size, f.size) || oldOrientation != s.interfaceOrientation)) {
        id<UIWindowSceneDelegate> d = (id<UIWindowSceneDelegate>)s.delegate;
        if ([d respondsToSelector:@selector(windowScene:didUpdateCoordinateSpace:interfaceOrientation:traitCollection:)])
            [d windowScene:s didUpdateCoordinateSpace:oldSpace interfaceOrientation:oldOrientation traitCollection:oldTraits];
    }
}
static void layout_scenes(BOOL transition, UIInterfaceOrientation oldOrientation, CGSize oldScreen) {
    CGRect screen = UIScreen.mainScreen.bounds;
    CGRect (^was)(UIWindowScene *) = ^CGRect(UIWindowScene *s) { CGRect r = [s _isim_frame]; return oldScreen.width > 0 && CGRectEqualToRect(r, screen) ? CGRectMake(0, 0, oldScreen.width, oldScreen.height) : r; };
    if (shown_scenes.count == 2) {
        CGFloat gap = 10, avail = screen.size.width - gap;
        CGFloat minA = shown_scenes[0].sizeRestrictions.minimumSize.width, minB = shown_scenes[1].sizeRestrictions.minimumSize.width;
        const CGFloat ratios[] = { 0.5, 2.0 / 3, 1.0 / 3 };
        CGFloat left = -1;
        for (int i = 0; i < 3 && left < 0; i++) { CGFloat l = round(avail * ratios[i]); if (l >= minA && avail - l >= minB) left = l; }
        if (left < 0) left = round(avail / 2);
        apply_scene_frame(shown_scenes[0], CGRectMake(0, 0, left, screen.size.height), transition, oldOrientation, was(shown_scenes[0]));
        apply_scene_frame(shown_scenes[1], CGRectMake(left + gap, 0, avail - left, screen.size.height), transition, oldOrientation, was(shown_scenes[1]));
    } else if (shown_scenes.count == 1) apply_scene_frame(shown_scenes[0], screen, transition, oldOrientation, was(shown_scenes[0]));
    isim_ui_traits_invalidate(nil);
    isim_ui_set_needs_layout();
}
void isim_ui_layout_scenes(void) { layout_scenes(YES, shown_scenes.lastObject.interfaceOrientation, CGSizeZero); }
/* after a rotation (UIOrientation.m): the scenes take the new screen; their delegates hear of the old orientation */
void isim_ui_scenes_rotated(UIInterfaceOrientation oldOrientation, CGSize oldScreen) { if (shown_scenes.count) layout_scenes(NO, oldOrientation, oldScreen); }
/* the scene leaves the screen (another took its place) / comes on screen */
static void scene_to_background(UIWindowScene *s) {
    if (![shown_scenes containsObject:s]) return;
    [shown_scenes removeObject:s];
    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter; id<UISceneDelegate> d = s.delegate;
    /* like iOS, the scene's state is asked for as it goes to the background (kept with its session) */
    if ([d respondsToSelector:@selector(stateRestorationActivityForScene:)]) s.session.stateRestorationActivity = [d stateRestorationActivityForScene:s];
    if (s.activationState == UISceneActivationStateForegroundActive) {
        s.activationState = UISceneActivationStateForegroundInactive;
        if ([d respondsToSelector:@selector(sceneWillResignActive:)]) [d sceneWillResignActive:s];
        [nc postNotificationName:UISceneWillDeactivateNotification object:s];
    }
    if (s.activationState == UISceneActivationStateBackground) return;      /* (the app went to the background with it) */
    s.activationState = UISceneActivationStateBackground;
    if ([d respondsToSelector:@selector(sceneDidEnterBackground:)]) [d sceneDidEnterBackground:s];
    [nc postNotificationName:UISceneDidEnterBackgroundNotification object:s];
}
static void scene_to_foreground(UIWindowScene *s) {
    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter; id<UISceneDelegate> d = s.delegate;
    if (UIApplication.sharedApplication.applicationState == UIApplicationStateBackground && s.activationState != UISceneActivationStateUnattached) return;
    if (s.activationState == UISceneActivationStateBackground || s.activationState == UISceneActivationStateUnattached) {
        s.activationState = UISceneActivationStateForegroundInactive;
        if ([d respondsToSelector:@selector(sceneWillEnterForeground:)]) [d sceneWillEnterForeground:s];
        [nc postNotificationName:UISceneWillEnterForegroundNotification object:s];
    }
    if (s.activationState != UISceneActivationStateForegroundActive) {
        s.activationState = UISceneActivationStateForegroundActive;
        if ([d respondsToSelector:@selector(sceneDidBecomeActive:)]) [d sceneDidBecomeActive:s];
        [nc postNotificationName:UISceneDidActivateNotification object:s];
    }
}
/* put a scene on screen: next to the requesting / most recent one (split view), or alone (prominent, iPhone) */
static void show_scene(UIWindowScene *s, UISceneActivationRequestOptions *options) {
    if (!shown_scenes) shown_scenes = [NSMutableArray array];
    BOOL prominent = [options isKindOfClass:[UIWindowSceneActivationRequestOptions class]] && ((UIWindowSceneActivationRequestOptions *)options).preferredPresentationStyle == UIWindowScenePresentationStyleProminent;
    if (![shown_scenes containsObject:s]) {
        if (!scenes_multi() || prominent || !s.sizeRestrictions.allowsFullScreen) {
            for (UIWindowScene *o in [shown_scenes copy]) scene_to_background(o);
        } else {
            UIScene *keep = options.requestingScene;
            while (shown_scenes.count >= 2) {               /* the oldest that is not the requesting scene makes room */
                UIWindowScene *drop = shown_scenes.firstObject == keep ? shown_scenes[1] : shown_scenes.firstObject;
                scene_to_background(drop);
            }
            /* scenes too wide to share the screen go alone */
            CGFloat avail = UIScreen.mainScreen.bounds.size.width - 10;
            for (UIWindowScene *o in [shown_scenes copy])
                if (o.sizeRestrictions.minimumSize.width > avail * 2 / 3 || s.sizeRestrictions.minimumSize.width > avail * 2 / 3) scene_to_background(o);
        }
        [shown_scenes addObject:s];
    }
    isim_ui_layout_scenes();
    scene_to_foreground(s);
    UIWindow *w = s.keyWindow ?: s.windows.firstObject;
    if (w && !w.hidden) [w makeKeyWindow];
    save_sessions();
    scene_log();
}

static Class class_named(NSString *name);
/* connects a scene for a new session (session nil) or a stored one; activity: the user activity that asked for it */
/* a session kept from the last run: identifier, configuration (by name), userInfo, state restoration activity */
static UISceneSession *session_from_saved(NSDictionary *e) {
    UISceneSession *ss = [UISceneSession new];
    ss.role = UIWindowSceneSessionRoleApplication;
    ss.persistentIdentifier = [e[@"id"] isKindOfClass:[NSString class]] ? e[@"id"] : [NSString stringWithFormat:@"isim-%08X", arc4random()];
    if ([e[@"config"] isKindOfClass:[NSString class]]) ss.configuration = [UISceneConfiguration configurationWithName:e[@"config"] sessionRole:UIWindowSceneSessionRoleApplication];
    if ([e[@"userInfo"] isKindOfClass:[NSDictionary class]]) ss.userInfo = e[@"userInfo"];
    if ([e[@"activity"] isKindOfClass:[NSDictionary class]]) ss.stateRestorationActivity = [NSUserActivity _isim_activityWithPlist:e[@"activity"]];
    return ss;
}
static UIScene *connect_session_shown(UISceneSession *reuse, NSUserActivity *activity, UISceneActivationRequestOptions *requestOptions, BOOL launch, NSDictionary *saved, BOOL show);
static UIScene *connect_session(UISceneSession *reuse, NSUserActivity *activity, UISceneActivationRequestOptions *requestOptions, BOOL launch, NSDictionary *saved) {
    return connect_session_shown(reuse, activity, requestOptions, launch, saved, YES);
}
static UIScene *connect_session_shown(UISceneSession *reuse, NSUserActivity *activity, UISceneActivationRequestOptions *requestOptions, BOOL launch, NSDictionary *saved, BOOL show) {
    UIApplication *app = UIApplication.sharedApplication;
    NSDictionary *configs = scene_manifest[@"UISceneConfigurations"];
    NSArray *roleConfigs = configs[UIWindowSceneSessionRoleApplication];
    UISceneSession *session = reuse;
    if (!session) {
        session = [UISceneSession new];
        session.role = UIWindowSceneSessionRoleApplication;
        session.persistentIdentifier = saved[@"id"] ?: [NSString stringWithFormat:@"isim-%08X", arc4random()];
        if ([saved[@"userInfo"] isKindOfClass:[NSDictionary class]]) session.userInfo = saved[@"userInfo"];
    }
    UISceneConnectionOptions *options = [UISceneConnectionOptions new];
    extern void isim_sys_configure_connection(UISceneConnectionOptions *options, UISceneSession *session);
    extern void isim_sys_connection_activity(UISceneConnectionOptions *options, NSUserActivity *activity);
    NSUserActivity *kept = session.stateRestorationActivity;        /* a restored session's own state wins */
    if (launch) isim_sys_configure_connection(options, session);   /* launch payloads, saved state restoration */
    if (kept) session.stateRestorationActivity = kept;
    if ([saved[@"activity"] isKindOfClass:[NSDictionary class]]) session.stateRestorationActivity = [NSUserActivity _isim_activityWithPlist:saved[@"activity"]];
    if (activity) isim_sys_connection_activity(options, activity);
    UISceneConfiguration *config = nil;
    id<UIApplicationDelegate> d = app.delegate;
    if ([d respondsToSelector:@selector(application:configurationForConnectingSceneSession:options:)])
        config = [d application:app configurationForConnectingSceneSession:session options:options];
    NSString *wantName = config.name ?: saved[@"config"] ?: reuse.configuration.name;
    NSDictionary *plistConfig = roleConfigs.firstObject;
    for (NSDictionary *pc in roleConfigs) if (wantName && [pc[@"UISceneConfigurationName"] isEqualToString:wantName]) plistConfig = pc;
    if (!config) config = [UISceneConfiguration configurationWithName:plistConfig[@"UISceneConfigurationName"] sessionRole:UIWindowSceneSessionRoleApplication];
    if (!config.delegateClass) config.delegateClass = class_named(plistConfig[@"UISceneDelegateClassName"]);
    /* a SwiftUI hosting scene delegate's request (UISceneSessionActivationRequest(hostingDelegateClass:)) names its class */
    for (NSUserActivity *a in options.userActivities) {
        id h = a.userInfo[@"isim.hostingDelegate"];
        if ([h isKindOfClass:[NSString class]] && class_named(h)) config.delegateClass = class_named(h);
    }
    if (!config.sceneClass) config.sceneClass = class_named(plistConfig[@"UISceneClassName"]) ?: [UIWindowScene class];
    if (!config.storyboard && plistConfig[@"UISceneStoryboardFile"])
        config.storyboard = [UIStoryboard storyboardWithName:plistConfig[@"UISceneStoryboardFile"] bundle:nil];
    session.configuration = config;
    UIScene *scene = [[config.sceneClass alloc] initWithSession:session connectionOptions:options];
    session.scene = scene;
    [app _isim_addScene:scene session:session];
    if (!session_order) session_order = [NSMutableArray array];
    if (![session_order containsObject:session]) [session_order addObject:session];
    if (config.delegateClass) scene.delegate = [config.delegateClass new];
    id<UISceneDelegate> sd = scene.delegate;
    /* a storyboard scene: the window and its initial view controller exist before scene:willConnectToSession: */
    UIWindow *storyboardWindow = config.storyboard && [scene isKindOfClass:[UIWindowScene class]]
        ? isim_ib_storyboard_window(config.storyboard, (UIWindowScene *)scene, sd) : nil;
    [NSNotificationCenter.defaultCenter postNotificationName:UISceneWillConnectNotification object:scene];
    /* SwiftUI's UIHostingSceneDelegate (when SwiftUI is loaded): the window of its root scene, before the delegate's willConnect */
    static void (*hosting)(void *, void *);
    static BOOL looked;
    if (!looked) { looked = YES; hosting = (void (*)(void *, void *))dlsym(RTLD_DEFAULT, "isim_swiftui_connect_hosting_scene"); }
    if (hosting && sd) hosting((__bridge void *)scene, (__bridge void *)options);
    if ([sd respondsToSelector:@selector(scene:willConnectToSession:options:)]) [sd scene:scene willConnectToSession:session options:options];
    if (storyboardWindow.hidden) [storyboardWindow makeKeyAndVisible];
    extern void isim_sys_scene_connected(UIScene *scene);
    if (launch) isim_sys_scene_connected(scene);
    else if (session.stateRestorationActivity && [sd respondsToSelector:@selector(scene:restoreInteractionStateWithUserActivity:)])
        [sd scene:scene restoreInteractionStateWithUserActivity:session.stateRestorationActivity];
    if (!show) return scene;
    if ([scene isKindOfClass:[UIWindowScene class]]) show_scene((UIWindowScene *)scene, requestOptions);
    else scene_to_foreground((UIWindowScene *)scene);
    return scene;
}

/* ---- scenes of other roles (UISceneAccessories.m): the external display's, from a scene accessory (its configuration
   and userInfo) or from the manifest's UIWindowSceneSessionRoleExternalDisplayNonInteractive configuration; they are
   not kept across launches and follow the app's foreground and background ---- */
NSDictionary *isim_ui_role_configuration(UISceneSessionRole role) {
    if (!scene_manifest) scene_manifest = NSBundle.mainBundle.infoDictionary[@"UIApplicationSceneManifest"] ?: @{};
    NSArray *a = scene_manifest[@"UISceneConfigurations"][role];
    return [a isKindOfClass:[NSArray class]] && [a.firstObject isKindOfClass:[NSDictionary class]] ? a.firstObject : nil;
}
UIScene *isim_ui_connect_role_scene(UISceneConfiguration *config, UISceneSessionRole role, UIScreen *screen, id accessoryUserInfo) {
    UIApplication *app = UIApplication.sharedApplication;
    UISceneSession *session = [UISceneSession new];
    session.role = role;
    session.persistentIdentifier = [NSString stringWithFormat:@"isim-%08X", arc4random()];
    UISceneConnectionOptions *options = [UISceneConnectionOptions new];
    if (accessoryUserInfo) [options _isim_setSceneAccessoryUserInfo:accessoryUserInfo];
    if (!config) {                                         /* from the manifest; the app delegate may choose another */
        NSDictionary *pc = isim_ui_role_configuration(role);
        config = [UISceneConfiguration configurationWithName:pc[@"UISceneConfigurationName"] sessionRole:role];
        session.configuration = config;
        id<UIApplicationDelegate> d = app.delegate;
        if ([d respondsToSelector:@selector(application:configurationForConnectingSceneSession:options:)])
            config = [d application:app configurationForConnectingSceneSession:session options:options] ?: config;
        if (!config.delegateClass) config.delegateClass = class_named(pc[@"UISceneDelegateClassName"]);
        if (!config.sceneClass) config.sceneClass = class_named(pc[@"UISceneClassName"]);
        if (!config.storyboard && pc[@"UISceneStoryboardFile"]) config.storyboard = [UIStoryboard storyboardWithName:pc[@"UISceneStoryboardFile"] bundle:nil];
    } else {
        config = [config copy];
        if (!config.delegateClass || !config.sceneClass) {   /* a named configuration of the manifest fills what is missing */
            for (NSDictionary *pc in scene_manifest[@"UISceneConfigurations"][config.role ?: role])
                if ([pc isKindOfClass:[NSDictionary class]] && config.name && [pc[@"UISceneConfigurationName"] isEqualToString:config.name]) {
                    if (!config.delegateClass) config.delegateClass = class_named(pc[@"UISceneDelegateClassName"]);
                    if (!config.sceneClass) config.sceneClass = class_named(pc[@"UISceneClassName"]);
                }
        }
    }
    if (!config.sceneClass) config.sceneClass = [UIWindowScene class];
    session.configuration = config;
    UIScene *scene = [[config.sceneClass alloc] initWithSession:session connectionOptions:options];
    if ([scene isKindOfClass:[UIWindowScene class]]) [(UIWindowScene *)scene _isim_setScreen:screen];
    session.scene = scene;
    [app _isim_addScene:scene session:session];
    if (config.delegateClass) scene.delegate = [config.delegateClass new];
    id<UISceneDelegate> sd = scene.delegate;
    UIWindow *storyboardWindow = config.storyboard && [scene isKindOfClass:[UIWindowScene class]]
        ? isim_ib_storyboard_window(config.storyboard, (UIWindowScene *)scene, sd) : nil;
    [NSNotificationCenter.defaultCenter postNotificationName:UISceneWillConnectNotification object:scene];
    if ([sd respondsToSelector:@selector(scene:willConnectToSession:options:)]) [sd scene:scene willConnectToSession:session options:options];
    if (storyboardWindow.hidden) [storyboardWindow makeKeyAndVisible];
    if (app.applicationState != UIApplicationStateBackground) scene_to_foreground((UIWindowScene *)scene);
    else scene.activationState = UISceneActivationStateBackground;
    isim_ui_set_needs_layout();
    NSLog(@"isim: scene %@ connected (%@, %@)", session.persistentIdentifier, role, config.name ?: @"no configuration name");
    return scene;
}
void isim_ui_disconnect_role_scene(UIScene *s) {
    if (!s) return;
    UISceneSession *session = s.session;
    NSArray<UIWindow *> *gone = [s isKindOfClass:[UIWindowScene class]] ? ((UIWindowScene *)s).windows : @[];
    for (UIWindow *w in gone) { [w.rootViewController _isim_appear:NO]; w.hidden = YES; }
    s.activationState = UISceneActivationStateUnattached;
    if ([s.delegate respondsToSelector:@selector(sceneDidDisconnect:)]) [s.delegate sceneDidDisconnect:s];
    [NSNotificationCenter.defaultCenter postNotificationName:UISceneDidDisconnectNotification object:s];
    session.scene = nil;
    [UIApplication.sharedApplication _isim_removeScene:s session:session];
    for (UIWindow *w in gone) [UIApplication.sharedApplication _isim_removeWindow:w];    /* nothing shows them any more */
    NSLog(@"isim: scene %@ disconnected (%@)", session.persistentIdentifier, session.role);
}

static NSSet<UISceneSession *> *sessions_destroyed_by_exit(void);
/* launch: the app's first scene, or the sessions it had open (iPad, multiple scenes) */
void isim_ui_scenes_launch(NSDictionary *manifest) {
    scene_manifest = manifest ?: @{};
    UIApplication *app = UIApplication.sharedApplication;
    NSSet<UISceneSession *> *destroyed = sessions_destroyed_by_exit();       /* destructionConditions: systemDisconnection */
    if (destroyed.count && [app.delegate respondsToSelector:@selector(application:didDiscardSceneSessions:)])
        [app.delegate application:app didDiscardSceneSessions:destroyed];
    /* sessions discarded in the app switcher since the last launch */
    NSString *discarded = [sessions_file() stringByAppendingString:@".discarded"];
    NSArray *gone = [NSDictionary dictionaryWithContentsOfFile:discarded][@"sessions"];
    if (gone.count) {
        NSMutableSet *set = [NSMutableSet set];
        for (NSDictionary *e in gone) {
            UISceneSession *ss = [UISceneSession new]; ss.role = UIWindowSceneSessionRoleApplication; ss.persistentIdentifier = e[@"id"];
            ss.configuration = [UISceneConfiguration configurationWithName:e[@"config"] sessionRole:UIWindowSceneSessionRoleApplication];
            [set addObject:ss];
        }
        id<UIApplicationDelegate> d = app.delegate;
        if ([d respondsToSelector:@selector(application:didDiscardSceneSessions:)]) [d application:app didDiscardSceneSessions:set];
        NSLog(@"isim: %lu discarded scene session(s)", (unsigned long)set.count);
    }
    [NSFileManager.defaultManager removeItemAtPath:discarded error:NULL];
    NSArray *saved = scenes_multi() ? [NSDictionary dictionaryWithContentsOfFile:sessions_file()][@"sessions"] : nil;
    if (saved.count > 1) {
        /* every session stays open; the ones that were on screen connect again, side by side as before (the others
           connect when they are activated) */
        NSLog(@"isim: restoring %lu scene sessions", (unsigned long)saved.count);
        if (!session_order) session_order = [NSMutableArray array];
        NSMutableArray *entries = [NSMutableArray array];
        for (NSDictionary *e in saved) {
            if (![e isKindOfClass:[NSDictionary class]]) continue;
            UISceneSession *ss = session_from_saved(e);
            [session_order addObject:ss]; [app _isim_addScene:nil session:ss];
            if ([e[@"shown"] boolValue]) [entries addObject:@[ss, e]];
        }
        if (!entries.count) entries = [NSMutableArray arrayWithObject:@[session_order.lastObject, saved.lastObject]];
        [entries sortUsingComparator:^NSComparisonResult(NSArray *a, NSArray *b) { return [a[1][@"shown"] compare:b[1][@"shown"] ?: @0]; }];
        while (entries.count > 2) [entries removeObjectAtIndex:0];
        if (!shown_scenes) shown_scenes = [NSMutableArray array];
        BOOL first = YES;
        for (NSArray *pair in entries) {
            UIScene *s = connect_session_shown(pair[0], nil, nil, first, pair[1], NO);
            first = NO;
            if ([s isKindOfClass:[UIWindowScene class]]) [shown_scenes addObject:(UIWindowScene *)s];
        }
        layout_scenes(NO, UIInterfaceOrientationPortrait, CGSizeZero);
        for (UIWindowScene *s in [shown_scenes copy]) scene_to_foreground(s);
        UIWindow *key = shown_scenes.lastObject.keyWindow ?: shown_scenes.lastObject.windows.firstObject;
        if (key) [key makeKeyWindow];
        save_sessions(); scene_log();
        return;
    }
    connect_session(nil, nil, nil, YES, saved.firstObject);
}
/* the app was closed in the app switcher: its sessions are discarded (told on the next launch) */
void isim_ui_scenes_discarded(void) {
    NSString *f = sessions_file();
    [NSFileManager.defaultManager removeItemAtPath:[f stringByAppendingString:@".discarded"] error:NULL];
    NSData *d = [NSData dataWithContentsOfFile:f];
    if (d) { [d writeToFile:[f stringByAppendingString:@".discarded"] atomically:YES]; [NSFileManager.defaultManager removeItemAtPath:f error:NULL]; }
}
/* the app went to the background: keep each session's state (stateRestorationActivity is set by UISystemIntegration.m) */
void isim_ui_scenes_save(void) { save_sessions(); }

/* ---- destructionConditions (iOS 26) ----
   systemDisconnection: the sessions of such scenes are listed in SceneSessions.plist.destroy (kept current while the
   app runs); the next launch discards them (application:didDiscardSceneSessions:) instead of restoring them.
   userInitiatedDismissal: going to the home screen destroys such scenes; the next foreground connects a new one. */
@interface UISceneDestructionCondition (Isim)
- (int)_isim_kind;
@end
static BOOL has_condition(UIScene *s, int kind) {
    for (UISceneDestructionCondition *c in s.destructionConditions) if ([c _isim_kind] == kind) return YES;
    return NO;
}
static NSString *destroy_file(void) { return [sessions_file() stringByAppendingString:@".destroy"]; }
void isim_ui_scene_destruction_changed(void) {
    NSMutableArray *out = [NSMutableArray array];
    for (UIScene *s in UIApplication.sharedApplication.connectedScenes)
        if (has_condition(s, 1)) [out addObject:@{ @"id": s.session.persistentIdentifier ?: @"", @"config": s.session.configuration.name ?: @"" }];
    if (out.count) [@{ @"sessions": out } writeToFile:destroy_file() atomically:YES];
    else [NSFileManager.defaultManager removeItemAtPath:destroy_file() error:NULL];
}
/* at launch: the sessions the last process's end destroyed */
static NSSet<UISceneSession *> *sessions_destroyed_by_exit(void) {
    NSArray *gone = [NSDictionary dictionaryWithContentsOfFile:destroy_file()][@"sessions"];
    [NSFileManager.defaultManager removeItemAtPath:destroy_file() error:NULL];
    if (!gone.count) return nil;
    NSMutableSet *set = [NSMutableSet set];
    NSMutableSet *ids = [NSMutableSet set];
    for (NSDictionary *e in gone) {
        UISceneSession *ss = [UISceneSession new]; ss.role = UIWindowSceneSessionRoleApplication; ss.persistentIdentifier = e[@"id"];
        if ([e[@"config"] length]) ss.configuration = [UISceneConfiguration configurationWithName:e[@"config"] sessionRole:UIWindowSceneSessionRoleApplication];
        [set addObject:ss]; [ids addObject:e[@"id"] ?: @""];
    }
    /* not restored: off the saved sessions, no saved scene state */
    NSArray *saved = [NSDictionary dictionaryWithContentsOfFile:sessions_file()][@"sessions"];
    if (saved) {
        NSMutableArray *keep = [NSMutableArray array];
        for (NSDictionary *e in saved) if (![ids containsObject:e[@"id"] ?: @""]) [keep addObject:e];
        [@{ @"sessions": keep } writeToFile:sessions_file() atomically:YES];
    }
    extern void isim_sys_forget_scene_state(void);
    isim_sys_forget_scene_state();
    NSLog(@"isim: %lu scene session(s) destroyed by the system disconnection", (unsigned long)set.count);
    return set;
}
void isim_ui_scenes_user_dismissed(void) {
    UIApplication *app = UIApplication.sharedApplication;
    NSMutableArray *gone = [NSMutableArray array];
    for (UIScene *s in app.connectedScenes)
        if ([s.session.role isEqualToString:UIWindowSceneSessionRoleApplication] && has_condition(s, 0)) [gone addObject:s];
    if (!gone.count) return;
    for (UIScene *s in gone) {
        NSLog(@"isim: scene %@ dismissed by the user: destroyed (userInitiatedDismissal)", s.session.persistentIdentifier);
        [app requestSceneSessionDestruction:s.session options:nil errorHandler:nil];
    }
    extern void isim_sys_forget_scene_state(void);
    isim_sys_forget_scene_state();
    BOOL left = NO;
    for (UIScene *s in app.connectedScenes) if ([s.session.role isEqualToString:UIWindowSceneSessionRoleApplication]) left = YES;
    if (!left) pending_scene_manifest = scene_manifest ?: @{};        /* the next foreground connects a new scene */
    isim_ui_scene_destruction_changed();
}

static void scene_error(void (^handler)(NSError *), UISceneErrorCode code, NSString *msg) {
    NSLog(@"isim: scene request failed: %@", msg);
    if (!handler) return;
    NSError *e = [NSError errorWithDomain:UISceneErrorDomain code:code userInfo:@{ NSLocalizedDescriptionKey: msg }];
    dispatch_async(dispatch_get_main_queue(), ^{ handler(e); });
}
@implementation UIApplication (UIMultipleScenes)
- (void)requestSceneSessionActivation:(UISceneSession *)session userActivity:(NSUserActivity *)activity options:(UISceneActivationRequestOptions *)options errorHandler:(void (^)(NSError *))errorHandler {
    if (session && ![self.openSessions containsObject:session]) { scene_error(errorHandler, UISceneErrorCodeRequestDenied, @"The scene session is not open."); return; }
    if (!session && activity.targetContentIdentifier) {          /* the scene whose activation conditions take the content */
        extern UIScene *isim_ui_scene_for_target(NSString *);
        session = isim_ui_scene_for_target(activity.targetContentIdentifier).session;
    }
    UIScene *existing = session.scene;
    if (existing && [existing isKindOfClass:[UIWindowScene class]]) {             /* an existing session: back on screen */
        NSLog(@"isim: activating scene session %@", session.persistentIdentifier);
        if (activity) {
            id<UISceneDelegate> d = existing.delegate;
            if ([d respondsToSelector:@selector(scene:continueUserActivity:)]) [d scene:existing continueUserActivity:activity];
        }
        show_scene((UIWindowScene *)existing, options);
        return;
    }
    if (!self.supportsMultipleScenes && self.connectedScenes.count) {
        scene_error(errorHandler, UISceneErrorCodeMultipleScenesNotSupported, @"The application does not support multiple scenes.");
        return;
    }
    if (!scene_manifest) scene_manifest = NSBundle.mainBundle.infoDictionary[@"UIApplicationSceneManifest"] ?: @{};
    NSLog(@"isim: activating a new scene%@%@", activity ? @" for " : @"", activity.activityType ?: @"");
    connect_session(session, activity, options, NO, nil);
}
- (void)activateSceneSessionForRequest:(UISceneSessionActivationRequest *)request errorHandler:(void (^)(NSError *))errorHandler {
    if (request.role && ![request.role isEqualToString:UIWindowSceneSessionRoleApplication]) {
        scene_error(errorHandler, UISceneErrorCodeRequestDenied, [NSString stringWithFormat:@"isim has no scenes for the role %@.", request.role]);
        return;
    }
    [self requestSceneSessionActivation:request.session userActivity:request.userActivity options:request.options errorHandler:errorHandler];
}
- (void)requestSceneSessionDestruction:(UISceneSession *)session options:(UISceneDestructionRequestOptions *)options errorHandler:(void (^)(NSError *))errorHandler {
    if (!session || ![self.openSessions containsObject:session]) { scene_error(errorHandler, UISceneErrorCodeRequestDenied, @"The scene session is not open."); return; }
    UIScene *s = session.scene;
    NSLog(@"isim: destroying scene session %@", session.persistentIdentifier);
    if ([s isKindOfClass:[UIWindowScene class]]) {
        BOOL wasShown = [shown_scenes containsObject:(UIWindowScene *)s];
        scene_to_background((UIWindowScene *)s);
        for (UIWindow *w in ((UIWindowScene *)s).windows) { [w.rootViewController _isim_appear:NO]; w.hidden = YES; }
        /* the remaining scene takes the screen; with none left on screen, the most recent other one comes back */
        if (wasShown && !shown_scenes.count) for (UISceneSession *o in session_order.reverseObjectEnumerator)
            if (o != session && [o.scene isKindOfClass:[UIWindowScene class]]) { [shown_scenes addObject:(UIWindowScene *)o.scene]; scene_to_foreground((UIWindowScene *)o.scene); break; }
        isim_ui_layout_scenes();
    }
    if (s) {
        s.activationState = UISceneActivationStateUnattached;
        if ([s.delegate respondsToSelector:@selector(sceneDidDisconnect:)]) [s.delegate sceneDidDisconnect:s];
        [NSNotificationCenter.defaultCenter postNotificationName:UISceneDidDisconnectNotification object:s];
    }
    session.scene = nil;
    [session_order removeObject:session];
    [self _isim_removeScene:s session:session];
    id<UIApplicationDelegate> d = self.delegate;
    if ([d respondsToSelector:@selector(application:didDiscardSceneSessions:)]) [d application:self didDiscardSceneSessions:[NSSet setWithObject:session]];
    UIWindow *key = ((UIWindowScene *)shown_scenes.lastObject).keyWindow ?: ((UIWindowScene *)shown_scenes.lastObject).windows.firstObject;
    if (key) [key makeKeyWindow];
    save_sessions();
    scene_log();
}
/* the session's snapshot in the app switcher would be refreshed (isim keeps no snapshots) */
- (void)requestSceneSessionRefresh:(UISceneSession *)session { NSLog(@"isim: scene session %@ refresh requested", session.persistentIdentifier); }
@end

/* one pass of the main loop: due timers and blocks, layout, a frame when needed, then the events that arrived */
static BOOL quit_requested;
static int last_minute = -1;
static void run_loop_once(void) {
    @autoreleasepool {
        double frame_start = isim_time();
        NSTimeInterval next = [NSRunLoop.mainRunLoop _isim_fireDue];
        layout_all();
        time_t now = time(NULL); struct tm tm; localtime_r(&now, &tm);
        if (tm.tm_min != last_minute) { last_minute = tm.tm_min; isim_ui_set_needs_display(); }
        if (isim_ui_take_display() && !backgrounded) { layout_all(); render_frame(); }
        double timeout = next < 0.5 ? next : 0.5;
        if ((isim_ui_animations_running() || isim_ui_display_links_active() || isim_ui_update_links_active()) && !backgrounded) {
            /* Timer callbacks, layout and drawing all consume part of this frame. */
            isim_ui_set_needs_display();
            double remaining = 1.0 / 60 - (isim_time() - frame_start);
            if (timeout > remaining) timeout = fmax(0, remaining);
        }
        { extern double isim_main_next_due(void); double due = isim_main_next_due(); if (due < timeout) timeout = due; }   /* blocks queued while rendering run right away */
        if (holding && timeout > 0.05) timeout = 0.05;
        struct isim_event ev;
        /* the main run loop's observers (CFRunLoopObserver): before and after it waits for events */
        extern void isim_main_runloop_activity(unsigned long);
        BOOL waits = timeout > 0;
        if (waits) isim_main_runloop_activity(kCFRunLoopBeforeWaiting);
        int first = isim_next_event(&ev, timeout);
        if (waits) isim_main_runloop_activity(kCFRunLoopAfterWaiting);
        for (int got = first; got; got = isim_next_event(&ev, 0)) {
            if (holding) { holding = NO; premove_second_finger(&ev); handle_touch(&held_move); }
            if (holds_first_finger_move(&ev)) { held_move = ev; holding = YES; held_at = isim_time(); continue; }
            switch (ev.type) {
            case ISIM_EV_QUIT: quit_requested = YES; break;
            case ISIM_EV_TOUCH_DOWN: case ISIM_EV_TOUCH_MOVE: case ISIM_EV_TOUCH_UP: handle_touch(&ev); break;
            case ISIM_EV_REDRAW: isim_ui_set_needs_display(); break;
            case ISIM_EV_TEXT: case ISIM_EV_KEY: handle_key(&ev); break;
            case ISIM_EV_KEY_UP: post_hardware_key(&ev, NO); isim_ui_hardware_key(ev.pad, ev.key, ev.mods, NO); break;
            case ISIM_EV_ID_DOWN: case ISIM_EV_ID_UP: case ISIM_EV_TEXT_DOWN: case ISIM_EV_TEXT_UP: handle_id_touch(&ev); break;
            case ISIM_EV_BACKGROUND: enter_background(); break;
            case ISIM_EV_FOREGROUND: enter_foreground(); break;
            case ISIM_EV_SETTINGS: settings_changed(); break;
            case ISIM_EV_LAUNCH_ID: [NSNotificationCenter.defaultCenter postNotificationName:@"_IsimShellLaunch" object:@(ev.text)]; break;
            case ISIM_EV_OPEN_URL: deliver_url(@(ev.text)); break;
            case ISIM_EV_DEVICE_ORIENTATION: isim_ui_device_orientation_changed(ev.key); break;
            case ISIM_EV_SYSTEM: isim_sys_event(ev.text); break;
            case ISIM_EV_NOTIFICATION_RESPONSE: [NSNotificationCenter.defaultCenter postNotificationName:@"_IsimNotificationResponse" object:@(ev.text)]; break;
            case ISIM_EV_HOVER: {
                extern double isim_ui_pencil_hover_z;            /* a hovering Pencil (script `pencil hover`), else -1 */
                isim_ui_pencil_hover_z = !strncmp(ev.text, "pencil ", 7) ? atof(ev.text + 7) : -1;
                isim_ui_hover(ev.x, ev.y, ev.pad == 1); break;
            }
            case ISIM_EV_SCROLL: handle_scroll(&ev); break;
            case ISIM_EV_TEXT_EDITING: isim_ui_text_editing(@(ev.text), ev.key, ev.mods); break;
            case ISIM_EV_VOICEOVER: isim_ui_voiceover_command(@(ev.text)); break;
            case ISIM_EV_TEXT_SERVICE: isim_ui_text_service(@(ev.text)); break;
            case ISIM_EV_DUMP: layout_all();
                if (!strncmp(ev.text, "views ", 6)) { dump_views_file(ev.text + 6); break; }                                /* tests */
                if (ev.text[0]) { extern void isim_ui_write_ax_snapshot(const char *); isim_ui_write_ax_snapshot(ev.text); break; }   /* XCUITest */
                for (UIWindow *w in UIApplication.sharedApplication.windows) dump_view(w, 0); break;
            default: break;
            }
            premoved = nil;                      /* (finger 1's move did not reach its touch: a touch filter took it) */
            if (quit_requested) break;
        }
        if (holding && isim_time() - held_at > 0.25) { holding = NO; handle_touch(&held_move); }   /* no event followed */
    }
}
/* a nested main loop until done() (or quit): the paste permission prompt waits for its answer like iOS's blocking one */
void isim_ui_run_until(BOOL (^done)(void)) {
    while (!quit_requested && !done()) run_loop_once();
}

/* `isim preview`: a window with the view controller that a #Preview's entry point (isim_preview_..., made by the
   PreviewsMacros plugin) returns */
@interface __IsimPreviewDelegate : UIResponder <UIApplicationDelegate>
@property (nonatomic, strong) UIWindow *window;
@end
@implementation __IsimPreviewDelegate
- (BOOL)application:(UIApplication *)app didFinishLaunchingWithOptions:(NSDictionary *)options {
    const char *name = getenv("ISIM_PREVIEW");
    void *(*entry)(void) = (void *(*)(void))dlsym(RTLD_DEFAULT, name);
    UIViewController *vc = entry ? (__bridge_transfer UIViewController *)entry() : nil;
    if (!vc) {
        NSLog(@"isim: no preview %s", name);
        vc = [UIViewController new];
        UILabel *l = [[UILabel alloc] initWithFrame:CGRectMake(20, 200, 300, 40)];
        l.text = @"No preview"; [vc.view addSubview:l]; vc.view.backgroundColor = UIColor.systemBackgroundColor;
    }
    self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.window.rootViewController = vc;
    [self.window makeKeyAndVisible];
    return YES;
}
@end

int UIApplicationMain(int argc, char *argv[], NSString *principalClassName, NSString *delegateClassName) {
    { extern void isim_sys_privacy_reset_at_launch(void); isim_sys_privacy_reset_at_launch(); }   /* XCUITest resetAuthorizationStatus(for:) */
    /* the AppIntents overlay (Focus filters): 0 before launching (non-zero: a headless request was answered), 1 after */
    int (*appintents)(int) = (int (*)(int))dlsym(RTLD_DEFAULT, "isim_appintents_launch");
    if (appintents && appintents(0)) { fflush(NULL); exit(0); }
    @autoreleasepool {
        { extern int isim_sys_intents_metadata_main(void); int r = isim_sys_intents_metadata_main(); if (r >= 0) return r; }   /* App Intents metadata (the home screen asks) */
        NSBundle *bundle = NSBundle.mainBundle;
        NSDictionary *info = bundle.infoDictionary;
        NSArray *families = [info[@"UIDeviceFamily"] isKindOfClass:[NSArray class]] ? info[@"UIDeviceFamily"] : nil;
        BOOL phone = !families || [families containsObject:@1], pad = !families || [families containsObject:@2];
        BOOL physicalPad = MIN(isim_ui_device()->width, isim_ui_device()->height) >= 700;
        if ((!physicalPad && !phone) || (physicalPad && !phone && !pad)) {
            fprintf(stderr, "isim: cannot launch %s: UIDeviceFamily does not support this device\n", bundle.bundlePath.UTF8String);
            return 78;
        }
        if (physicalPad && phone && !pad) {
            isim_set_phone_compatibility_mode();
            isim_ui_device_refresh();
            NSLog(@"isim: using iPhone compatibility mode on iPad (375 x 667 points)");
        }
        isim_ui_register_app_fonts();
        if ([info[@"UIStatusBarHidden"] boolValue]) { status_bar_hidden = YES; isim_set_status_bar_hidden(1); }
        Class appClass = class_named(principalClassName ?: info[@"NSPrincipalClass"]) ?: [UIApplication class];
        UIApplication *app = [appClass new];
        shared_app = app;
        Class delegateClass = class_named(delegateClassName);
        /* isim preview: the app shows one #Preview (its entry point names it) instead of launching as itself */
        const char *preview = getenv("ISIM_PREVIEW");
        if (preview && *preview) delegateClass = [__IsimPreviewDelegate class];
        if (delegateClass) { app.strongDelegate = [delegateClass new]; app.delegate = app.strongDelegate; }
        NSString *title = info[@"CFBundleDisplayName"] ?: info[@"CFBundleName"] ?: info[@"CFBundleExecutable"] ?: @"App";
        isim_display_open(title.UTF8String);
        isim_ui_keyboard_install();
        { extern void isim_ui_accessibility_install(void); isim_ui_accessibility_install(); }
        extern void (*isim_main_wakeup_hook)(void);
        isim_main_wakeup_hook = isim_post_wakeup;
        isim_runloop_add_common_mode(NSRunLoop.mainRunLoop, UITrackingRunLoopMode);
        NSLog(@"isim: launching %@ (%@) on %s", title, bundle.bundleIdentifier ?: @"no bundle id", isim_ui_device()->name);
        {   /* crash reports name the app */
            extern void isim_diag_set_app(const char *, const char *, const char *, const char *, const char *);
            NSString *v = [info[@"CFBundleShortVersionString"] description] ?: @"", *b = [info[@"CFBundleVersion"] description] ?: @"";
            isim_diag_set_app((bundle.bundleIdentifier ?: @"").UTF8String, v.UTF8String, b.UTF8String, title.UTF8String, bundle.bundlePath.UTF8String ?: "");
        }

        id<UIApplicationDelegate> d = app.delegate;
        NSDictionary *launchOptions = isim_sys_launch_options();
        BOOL background = isim_sys_background_launch();
        if (background) { backgrounded = YES; app.applicationState = UIApplicationStateBackground; NSLog(@"isim: launched in the background"); }
        if (!background) isim_ib_show_launch_screen();  /* UILaunchScreen / UILaunchStoryboardName while launching */
        /* UIMainStoryboardFile (apps without a scene manifest): window + initial view controller before launch callbacks */
        UIWindow *storyboardWindow = nil;
        if (info[@"UIMainStoryboardFile"] && !info[@"UIApplicationSceneManifest"])
            storyboardWindow = isim_ib_storyboard_window([UIStoryboard storyboardWithName:info[@"UIMainStoryboardFile"] bundle:bundle], nil, d);
        if ([d respondsToSelector:@selector(application:willFinishLaunchingWithOptions:)]) [d application:app willFinishLaunchingWithOptions:launchOptions];
        { extern void isim_ui_restore_state(void); isim_ui_restore_state(); }   /* view controller state restoration (UIStateRestoration.m) */
        if ([d respondsToSelector:@selector(application:didFinishLaunchingWithOptions:)]) isim_sys_did_finish_launching([d application:app didFinishLaunchingWithOptions:launchOptions]);
        else if ([d respondsToSelector:@selector(applicationDidFinishLaunching:)]) [d applicationDidFinishLaunching:app];
        [NSNotificationCenter.defaultCenter postNotificationName:UIApplicationDidFinishLaunchingNotification object:app];
        schedule_midnight();

        NSDictionary *manifest = info[@"UIApplicationSceneManifest"];
        /* scene-based apps: a scene manifest, or a delegate that configures scenes (SwiftUI apps) */
        BOOL scenes = (manifest || [app.delegate respondsToSelector:@selector(application:configurationForConnectingSceneSession:options:)]) && !(preview && *preview);
        if (scenes && background) pending_scene_manifest = manifest ?: @{};
        else if (scenes) isim_ui_scenes_launch(manifest ?: @{});
        else if ([d respondsToSelector:@selector(window)] && d.window && d.window.hidden) [d.window makeKeyAndVisible];
        else if (storyboardWindow.hidden) [storyboardWindow makeKeyAndVisible];
        if (!background) { isim_ib_hide_launch_screen(); app.applicationState = UIApplicationStateActive; }
        [NSNotificationCenter.defaultCenter addObserverForName:@"_IsimGlobalPreferencesChanged" object:nil queue:nil usingBlock:^(NSNotification *n) {
            settings_changed();
            isim_shell_request(ISIM_SHELL_SETTINGS, NULL, NULL, NULL);      /* other apps re-read the settings too */
        }];
        if (getenv("ISIM_XCTEST_BUNDLE")) {      /* isim test: hosted unit tests run in the app once it has launched */
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.2 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
                NSString *path = @(getenv("ISIM_XCTEST_BUNDLE"));
                NSBundle *tb = [NSBundle bundleWithPath:path];
                NSString *exe = [path stringByAppendingPathComponent:tb.infoDictionary[@"CFBundleExecutable"] ?: path.lastPathComponent.stringByDeletingPathExtension];
                if (!dlopen(exe.UTF8String, RTLD_NOW)) { fprintf(stderr, "isim: cannot load test bundle %s: %s\n", exe.UTF8String, dlerror()); exit(70); }
                int (*runTests)(const char *) = (int (*)(const char *))dlsym(RTLD_DEFAULT, "XCTIsimRunTestBundle");
                int rc = runTests ? runTests(path.UTF8String) : 70;
                fflush(NULL);
                _exit(rc);
            });
        }
        if (background) isim_sys_after_background_launch();
        else if (!isim_sys_deliver_launch() && getenv("ISIM_LAUNCH_URL")) { NSString *u = @(getenv("ISIM_LAUNCH_URL")); dispatch_async(dispatch_get_main_queue(), ^{ deliver_url(u); }); }
        if (appintents) appintents(1);
        if (!background) {
            if ([d respondsToSelector:@selector(applicationDidBecomeActive:)]) [d applicationDidBecomeActive:app];
            [NSNotificationCenter.defaultCenter postNotificationName:UIApplicationDidBecomeActiveNotification object:app];
        }
    }

    { extern void isim_main_runloop_activity(unsigned long); isim_main_runloop_activity(kCFRunLoopEntry); }
    while (!quit_requested) run_loop_once();
    { extern void isim_main_runloop_activity(unsigned long); isim_main_runloop_activity(kCFRunLoopExit); }
    @autoreleasepool {
        UIApplication *app = UIApplication.sharedApplication;
        id<UIApplicationDelegate> d = app.delegate;
        for (UIScene *s in app.connectedScenes) {
            if ([s.delegate respondsToSelector:@selector(sceneDidDisconnect:)]) [s.delegate sceneDidDisconnect:s];
            [NSNotificationCenter.defaultCenter postNotificationName:UISceneDidDisconnectNotification object:s];
        }
        if ([d respondsToSelector:@selector(applicationWillTerminate:)]) [d applicationWillTerminate:app];
        [NSNotificationCenter.defaultCenter postNotificationName:UIApplicationWillTerminateNotification object:app];
        NSLog(@"isim: application terminated");
    }
    exit(0);
}
