/* UIBarButtonItem, UINavigationItem, UINavigationBar, UIToolbar, UITabBar(Item), bar appearances,
 * UINavigationController (push/pop with parallax, back swipe from the left edge, large titles that collapse
 * as content scrolls, scroll-edge transparency) and UITabBarController — iOS 17/18 metrics; with --os 26/27 the
 * Liquid Glass look (floating glass tab bar, glass bar buttons and back button, scroll-edge fade instead of the
 * bar material). iPad, iOS 18+: the tab bar floats at the top (iPadOS 18 style). */
#import "UIKitPrivate.h"
#import <objc/runtime.h>
#include <math.h>

@interface NSObject (IsimZoomCheck)
- (BOOL)_isim_isZoom;
@end
@interface UIBarButtonItem (IsimNav)
- (BOOL)_isim_isFlexible; - (BOOL)_isim_isFixed; - (NSString *)_isim_displayTitle; - (UIImage *)_isim_displayImage; - (void)_isim_performFrom:(UIView *)sender;
@end
@interface UINavigationBar (IsimNav)
- (BOOL)_isim_topIsLarge; - (CGFloat)_isim_largeHeight;
@end
@interface UITabBarController (IsimNav)
- (void)_isim_updateTabBar; - (void)_isim_layoutContainer;
- (void)_isim_refreshTabItems;
@end
@interface UINavigationController (IsimNav)
- (void)_isim_layoutContainer;
@end

/* SwiftUI's bar subclasses supply their own child views (including arbitrary toolbar content),
   but use UIKit's bar item stack, selection and appearance machinery. Never install a second
   set of buttons or a second scrub recognizer in those bars. */
@interface UIView (IsimHostedBar)
- (BOOL)_isim_hostsBarContent;
@end
static BOOL hosts_bar_content(UIView *v) {
    return [v respondsToSelector:@selector(_isim_hostsBarContent)] && [v _isim_hostsBarContent];
}

static NSString *const BarItemChanged = @"_IsimBarItemChanged";
static void bar_item_changed(id item) { [NSNotificationCenter.defaultCenter postNotificationName:BarItemChanged object:item]; isim_ui_set_needs_layout(); }
/* titles and symbols on a bar's glass, also of tabs that are not selected, let a little of it through; a white of 2 and a
   black of -1 say so to the renderer (isim_host_bar_ink), and are just white and black where there is no glass */
UIColor *isim_ui_glass_ink(void) {
    static UIColor *c;
    if (!c) c = [UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *t) {
        BOOL dark = t.userInterfaceStyle == UIUserInterfaceStyleDark;
        return [UIColor colorWithWhite:dark ? 2 : -1 alpha:dark ? .973 : .935];
    }];
    return c;
}
/* The glass of a bar button. Behind a sheet that dims the page it is flat, with a thin line around it (measured on a phone
   in both appearances, 193 over 194 and 11 over 0 when dimmed; a tinted one is not known and stays glass). */
static void bar_glass(UIView *v, CGRect r, UIColor *tint, int flags) {
    CGFloat radius = r.size.height / 2;
    if (tint || !isim_ui_behind_sheet(v)) { isim_ui_draw_glass(r, radius, tint, flags); return; }
    BOOL dark = isim_ui_style() == UIUserInterfaceStyleDark;
    double fill[4] = { dark ? 1 : .937, dark ? 1 : .937, dark ? 1 : .937, dark ? .08 : .25 }, line[4] = { 0, 0, 0, .17 };
    isim_gfx_fill_rounded(r.origin.x, r.origin.y, r.size.width, r.size.height, radius, fill);
    isim_path_begin(); isim_path_rect(r.origin.x - .25, r.origin.y - .25, r.size.width + .5, r.size.height + .5, radius + .25); isim_path_stroke(.5, line);
    isim_gfx_glass_ground(r.origin.x, r.origin.y, r.size.width, r.size.height, dark, NULL, 0, 0);
}
/* that ink's opacity in a bar button: less while the view is dimmed behind an alert or a popover */
static double glass_ink_alpha(UIView *v) { return v.tintAdjustmentMode == UIViewTintAdjustmentModeDimmed ? .64 : 1; }
static UIColor *tint_for(UIView *v, UIColor *own) { return own ?: v.tintColor ?: UIColor.systemBlueColor; }
/* Match SwiftUI's phone navigation row and horizontal size classes. */
static BOOL glass_phone_bar(void) {
    return isim_ui_glass() && UIDevice.currentDevice.userInterfaceIdiom != UIUserInterfaceIdiomPad;
}
static CGFloat nav_row_height(void) { return glass_phone_bar() ? 54 : 44; }
/* tab bar look: 0 bottom bar (iOS 17/18 iPhone, iOS 17 iPad), 1 floating glass capsule (iPhone, iOS 26+),
   2 top floating capsule (iPad, iOS 18), 3 top glass capsule (iPad, iOS 26+) */
static int tabbar_mode(void) {
    BOOL pad = UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad; int os = isim_ui_design_major();
    if (pad && os >= 18) return os >= 26 ? 3 : 2;
    return os >= 26 ? 1 : 0;
}
/* the fade that replaces the bar material under Liquid Glass (scroll edge effect): from the background colour at
   the bar's outer edge to clear */
int isim_ui_edge_effect_mode(UIScrollView *sv, BOOL bottom);   /* UIScrollView.m: 0 automatic, 1 hard, 2 none, 3 soft */
/* the hard style: an opaque band of the background with a divider on the content side */
static void draw_edge_hard(CGSize s, BOOL fromBottom) {
    double c[4], l[4]; isim_ui_rgba(UIColor.systemBackgroundColor, c); isim_ui_rgba(UIColor.separatorColor, l);
    isim_gfx_fill_rounded(0, 0, s.width, s.height, 0, c);
    isim_gfx_fill_rounded(0, fromBottom ? 0 : s.height - 0.5, s.width, 0.5, 0, l);
}
static void draw_edge_fade(CGSize s, BOOL fromBottom) {
    double c[4]; isim_ui_rgba(UIColor.systemBackgroundColor, c);
    int n = 16;
    for (int i = 0; i < n; i++) {
        double t = (i + 0.5) / n, a = 0.92 * (1 - t) * (1 - t);
        double rgba[4] = { c[0], c[1], c[2], a };
        double y = fromBottom ? s.height - (i + 1) * s.height / n : i * s.height / n;
        isim_gfx_fill_rounded(0, y, s.width, s.height / n + 0.5, 0, rgba);
    }
}

/* ================= bar items ================= */
void isim_ui_apply_bar_item_appearance(UIBarItem *item, UIView *bar);   /* UIAppearance.m */
static char kTitleAttrs;
@implementation UIBarItem
- (instancetype)init { if ((self = [super init])) _enabled = YES; return self; }
- (void)setTitleTextAttributes:(NSDictionary *)a forState:(UIControlState)s {
    NSMutableDictionary *d = objc_getAssociatedObject(self, &kTitleAttrs);
    if (!d) { d = [NSMutableDictionary dictionary]; objc_setAssociatedObject(self, &kTitleAttrs, d, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
    if (a) d[@(s)] = [a copy]; else [d removeObjectForKey:@(s)];
    bar_item_changed(self);
}
- (NSDictionary *)titleTextAttributesForState:(UIControlState)s { return ((NSDictionary *)objc_getAssociatedObject(self, &kTitleAttrs))[@(s)]; }
- (NSDictionary *)_isim_attrs:(UIControlState)s { NSDictionary *d = objc_getAssociatedObject(self, &kTitleAttrs); return d[@(s)] ?: d[@(UIControlStateNormal)]; }
- (void)setEnabled:(BOOL)e { _enabled = e; bar_item_changed(self); }
- (void)setTitle:(NSString *)t { _title = [t copy]; bar_item_changed(self); }
- (void)setImage:(UIImage *)i { _image = i; bar_item_changed(self); }
@end

@implementation UIBarButtonItem { BOOL _isSystem; UIBarButtonSystemItem _system; BOOL _isim_notSharing, _isim_hidesShared; }
- (BOOL)sharesBackground { return !_isim_notSharing; }
- (void)setSharesBackground:(BOOL)b { _isim_notSharing = !b; bar_item_changed(self); }
- (BOOL)hidesSharedBackground { return _isim_hidesShared; }
- (void)setHidesSharedBackground:(BOOL)b { _isim_hidesShared = b; bar_item_changed(self); }
- (instancetype)init { return [super init]; }
- (instancetype)initWithImage:(UIImage *)image style:(UIBarButtonItemStyle)style target:(id)target action:(SEL)action {
    if ((self = [self init])) { self.image = image; _style = style; _target = target; _action = action; } return self;
}
- (instancetype)initWithTitle:(NSString *)title style:(UIBarButtonItemStyle)style target:(id)target action:(SEL)action {
    if ((self = [self init])) { self.title = title; _style = style; _target = target; _action = action; } return self;
}
- (instancetype)initWithBarButtonSystemItem:(UIBarButtonSystemItem)item target:(id)target action:(SEL)action {
    if ((self = [self init])) {
        _isSystem = YES; _system = item; _target = target; _action = action;
        if (item == UIBarButtonSystemItemDone || item == UIBarButtonSystemItemSave) _style = UIBarButtonItemStyleDone;
    }
    return self;
}
- (instancetype)initWithCustomView:(UIView *)v { if ((self = [self init])) _customView = v; return self; }
- (instancetype)initWithBarButtonSystemItem:(UIBarButtonSystemItem)item primaryAction:(UIAction *)a {
    if ((self = [self initWithBarButtonSystemItem:item target:nil action:NULL])) _primaryAction = a; return self;
}
- (instancetype)initWithPrimaryAction:(UIAction *)a {
    if ((self = [self init])) { _primaryAction = a; self.title = a.title.length ? a.title : nil; self.image = a.image; } return self;
}
- (instancetype)initWithBarButtonSystemItem:(UIBarButtonSystemItem)item menu:(UIMenu *)m {
    if ((self = [self initWithBarButtonSystemItem:item target:nil action:NULL])) _menu = m; return self;
}
- (instancetype)initWithTitle:(NSString *)t menu:(UIMenu *)m { if ((self = [self init])) { self.title = t; _menu = m; } return self; }
- (instancetype)initWithImage:(UIImage *)i menu:(UIMenu *)m { if ((self = [self init])) { self.image = i; _menu = m; } return self; }
- (instancetype)initWithTitle:(NSString *)t image:(UIImage *)i primaryAction:(UIAction *)a menu:(UIMenu *)m {
    if ((self = [self init])) { self.title = t ?: (a.title.length ? a.title : nil); self.image = i ?: a.image; _primaryAction = a; _menu = m; } return self;
}
+ (instancetype)fixedSpaceItemOfWidth:(CGFloat)w { UIBarButtonItem *b = [[self alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemFixedSpace target:nil action:NULL]; b.width = w; return b; }
+ (instancetype)flexibleSpaceItem { return [[self alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemFlexibleSpace target:nil action:NULL]; }
- (void)setHidden:(BOOL)h { _hidden = h; bar_item_changed(self); }
- (void)setTintColor:(UIColor *)c { _tintColor = c; bar_item_changed(self); }
- (void)setStyle:(UIBarButtonItemStyle)s { _style = s; bar_item_changed(self); }
- (void)setWidth:(CGFloat)w { if (_width != w) { _width = w; bar_item_changed(self); } }
- (void)setCustomView:(UIView *)v { _customView = v; bar_item_changed(self); }
- (BOOL)_isim_isFlexible { return _isSystem && _system == UIBarButtonSystemItemFlexibleSpace; }
- (BOOL)_isim_isFixed { return _isSystem && _system == UIBarButtonSystemItemFixedSpace; }
- (NSString *)_isim_displayTitle {
    if (self.title.length || !_isSystem) return self.title;
    switch (_system) {
    case UIBarButtonSystemItemDone: return @"Done";
    case UIBarButtonSystemItemCancel: return @"Cancel";
    case UIBarButtonSystemItemEdit: return @"Edit";
    case UIBarButtonSystemItemSave: return @"Save";
    case UIBarButtonSystemItemUndo: return @"Undo";
    case UIBarButtonSystemItemRedo: return @"Redo";
    default: return nil;
    }
}
- (UIImage *)_isim_displayImage {
    if (self.image || !_isSystem) return self.image;
    NSString *n = nil;
    switch (_system) {
    case UIBarButtonSystemItemAdd: n = @"plus"; break;
    case UIBarButtonSystemItemCompose: n = @"square.and.pencil"; break;
    case UIBarButtonSystemItemReply: n = @"arrowshape.turn.up.left"; break;
    case UIBarButtonSystemItemAction: n = @"square.and.arrow.up"; break;
    case UIBarButtonSystemItemOrganize: n = @"folder"; break;
    case UIBarButtonSystemItemBookmarks: n = @"book"; break;
    case UIBarButtonSystemItemSearch: n = @"magnifyingglass"; break;
    case UIBarButtonSystemItemRefresh: n = @"arrow.clockwise"; break;
    case UIBarButtonSystemItemStop: n = @"xmark"; break;
    case UIBarButtonSystemItemCamera: n = @"camera"; break;
    case UIBarButtonSystemItemTrash: n = @"trash"; break;
    case UIBarButtonSystemItemPlay: n = @"play.fill"; break;
    case UIBarButtonSystemItemPause: n = @"pause.fill"; break;
    case UIBarButtonSystemItemRewind: n = @"backward.fill"; break;
    case UIBarButtonSystemItemFastForward: n = @"forward.fill"; break;
    case UIBarButtonSystemItemClose: n = @"xmark.circle.fill"; break;
    case UIBarButtonSystemItemWritingTools: n = @"apple.writing.tools"; break;
    default: break;
    }
    return n ? [UIImage systemImageNamed:n] : nil;
}
- (void)_isim_performFrom:(UIView *)sender {
    if (!self.enabled) return;
    if (_primaryAction) { [_primaryAction setSender:sender]; UIActionHandler h = _primaryAction.handler; if (h) h(_primaryAction); return; }
    if (_action) { [UIApplication.sharedApplication sendAction:_action to:_target from:self forEvent:nil]; return; }
    if (_menu) [sender _isim_presentMenu:_menu fromRect:sender.bounds];
}
@end

/* ---- iOS 26 bar button item badges ---- */
@implementation UIBarButtonItemBadge { NSString *_string; BOOL _indicator; }
+ (instancetype)badgeWithCount:(NSUInteger)count { UIBarButtonItemBadge *b = [self new]; b->_string = [NSString stringWithFormat:@"%lu", (unsigned long)count]; return b; }
+ (instancetype)badgeWithString:(NSString *)string { UIBarButtonItemBadge *b = [self new]; b->_string = [string copy] ?: @""; return b; }
+ (instancetype)indicatorBadge { UIBarButtonItemBadge *b = [self new]; b->_indicator = YES; return b; }
- (NSString *)stringValue { return _string; }
- (BOOL)_isim_indicator { return _indicator; }
- (id)copyWithZone:(NSZone *)z {
    UIBarButtonItemBadge *b = [UIBarButtonItemBadge new]; b->_string = _string; b->_indicator = _indicator;
    b.backgroundColor = self.backgroundColor; b.foregroundColor = self.foregroundColor; b.font = self.font; return b;
}
@end
/* ---- iOS 27 visibility priority ---- */
const UIBarButtonItemVisibilityPriority UIBarButtonItemVisibilityPriorityLow = 250, UIBarButtonItemVisibilityPriorityStandard = 500,
    UIBarButtonItemVisibilityPriorityHigh = 750;
static char kPriority;
@implementation UIBarButtonItem (UIBarButtonItemVisibilityPriority)
- (UIBarButtonItemVisibilityPriority)visibilityPriority { NSNumber *n = objc_getAssociatedObject(self, &kPriority); return n ? n.integerValue : UIBarButtonItemVisibilityPriorityStandard; }
- (void)setVisibilityPriority:(UIBarButtonItemVisibilityPriority)p { objc_setAssociatedObject(self, &kPriority, @(p), OBJC_ASSOCIATION_RETAIN_NONATOMIC); bar_item_changed(self); }
@end
/* ---- iOS 27 bar minimization ---- */
@implementation UIBarMinimization
- (id)copyWithZone:(NSZone *)z { UIBarMinimization *c = [UIBarMinimization new]; c.minimizationBehavior = _minimizationBehavior; c.restorationBehavior = _restorationBehavior; c.safeAreaAdjustment = _safeAreaAdjustment; return c; }
- (BOOL)isEqual:(id)o { if (![o isKindOfClass:[UIBarMinimization class]]) return NO; UIBarMinimization *m = o; return m.minimizationBehavior == _minimizationBehavior && m.restorationBehavior == _restorationBehavior && m.safeAreaAdjustment == _safeAreaAdjustment; }
- (NSUInteger)hash { return (NSUInteger)(_minimizationBehavior * 100 + _restorationBehavior * 10 + _safeAreaAdjustment); }
@end
static char kFills;
@implementation UIBarButtonItem (IsimSearch)
- (BOOL)_isim_fillsWidth { return [objc_getAssociatedObject(self, &kFills) boolValue]; }
- (void)set_isim_fillsWidth:(BOOL)f { objc_setAssociatedObject(self, &kFills, @(f), OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
@end
static char kBadge;
@implementation UIBarButtonItem (UIBarButtonItemBadge)
- (UIBarButtonItemBadge *)badge { return objc_getAssociatedObject(self, &kBadge); }
- (void)setBadge:(UIBarButtonItemBadge *)b { objc_setAssociatedObject(self, &kBadge, [b copy], OBJC_ASSOCIATION_RETAIN_NONATOMIC); bar_item_changed(self); }
@end
/* the badge at the button's top trailing corner: a red dot, or a capsule with the count / string */
static void draw_badge(UIBarButtonItemBadge *b, CGSize s) {
    if (!b) return;
    double bg[4]; isim_ui_rgba(b.backgroundColor ?: UIColor.systemRedColor, bg);
    if ([b _isim_indicator] || !b.stringValue.length) { isim_gfx_fill_rounded(s.width - 12, 4, 8, 8, 4, bg); return; }
    UIFont *f = b.font ?: [UIFont systemFontOfSize:11 weight:UIFontWeightSemibold];
    CGSize ts = isim_ui_measure(b.stringValue, f, 100, 1);
    double w = fmax(16, ceil(ts.width) + 8), x = s.width - w + 4;
    isim_gfx_fill_rounded(x, 0, w, 16, 8, bg);
    isim_ui_draw_text(b.stringValue, f, b.foregroundColor ?: UIColor.whiteColor, CGRectMake(x, (16 - ts.height) / 2, w, ts.height), NSTextAlignmentCenter, 1, 1);
}

/* Glass surrounds a compact UIButton. Its real label and image view draw the
   foreground, while the enclosing control owns the background and hit area. */
@interface __IsimBarButtonContent : UIButton
@end
@implementation __IsimBarButtonContent
- (void)_isim_drawContent { /* the titleLabel or imageView is a child, drawn once */ }
- (CGRect)_isim_imageRect {
    UIImage *img = self.currentImage;
    CGSize size = img.size;
    CGFloat px = MAX(1, self.traitCollection.displayScale);
    CGFloat k = img.symbolImage ? 1 : 22 / MAX(1, MAX(size.width, size.height));
    return CGRectMake(floor((self.bounds.size.width - size.width * k) / 2 * px) / px, 0, size.width * k, size.height * k);
}
- (void)setHighlighted:(BOOL)h {
    [super setHighlighted:h];
    if ([self.superview isKindOfClass:UIControl.class]) ((UIControl *)self.superview).highlighted = h;
}
@end

@interface __IsimBarButtonBadge : UIView
@property (nonatomic, strong) UIBarButtonItemBadge *badge;
@end
@implementation __IsimBarButtonBadge
- (void)_isim_drawContent { draw_badge(_badge, self.bounds.size); }
@end

/* a bar button: text (17pt; Done style semibold) or a symbol, tinted */
@interface __IsimBarButton : UIControl
@property (nonatomic, strong) __IsimBarButtonContent *content;
@property (nonatomic, strong) __IsimBarButtonBadge *badgeView;
@property (nonatomic, strong) UIBarButtonItem *item;
@property (nonatomic, strong) NSString *text;
@property (nonatomic, strong) UIImage *icon;
@property (nonatomic) BOOL bold;
@property (nonatomic, strong) UIBarButtonItemAppearance *appearance;   /* the bar's buttonAppearance / doneButtonAppearance */
@property (nonatomic) BOOL noGlass;                 /* iOS 26: on a shared glass capsule, or hidesSharedBackground */
@end
/* iOS 26: the glass capsule neighbouring bar items share */
@interface __IsimBarGlass : UIView
@end
@implementation __IsimBarGlass
- (UIView *)hitTest:(CGPoint)p withEvent:(UIEvent *)e { return nil; }
- (void)_isim_drawContent { CGSize s = self.bounds.size; bar_glass(self, CGRectMake(0, 0, s.width, s.height), nil, 0); }
@end
@implementation __IsimBarButton
+ (instancetype)buttonFor:(UIBarButtonItem *)item host:(UIView *)host {
    isim_ui_apply_bar_item_appearance(item, host);     /* UIBarButtonItem.appearance() */
    return [self buttonFor:item];
}
+ (instancetype)buttonFor:(UIBarButtonItem *)item {
    __IsimBarButton *b = [[self alloc] initWithFrame:CGRectZero];
    b.item = item; b.text = [item _isim_displayTitle]; b.icon = [item _isim_displayImage];
    b.bold = item.style == UIBarButtonItemStyleDone || item.style == UIBarButtonItemStyleProminent;
    b.accessibilityIdentifier = item.accessibilityIdentifier ?: (b.text ? [@"bar-" stringByAppendingString:b.text] : nil);
    [b addTarget:b action:@selector(fire) forControlEvents:UIControlEventTouchUpInside];
    if (isim_ui_glass()) {
        b.enabled = item.enabled;
        b.accessibilityLabel = item.accessibilityLabel ?: b.text;
        b.accessibilityTraits |= UIAccessibilityTraitButton;
        __IsimBarButtonContent *button = [[__IsimBarButtonContent alloc] initWithFrame:CGRectZero];
        b.content = button;
        button.enabled = item.enabled;
        [button addTarget:b action:@selector(fire) forControlEvents:UIControlEventTouchUpInside];
        if (b.icon) {
            UIImage *image = b.icon;
            if (image.symbolImage) {
                UIImageSymbolConfiguration *bar = [UIImageSymbolConfiguration configurationWithPointSize:17 weight:UIImageSymbolWeightMedium scale:UIImageSymbolScaleLarge];
                UIImageSymbolConfiguration *set = image.symbolConfiguration;
                image = [image imageByApplyingSymbolConfiguration:set ? [bar configurationByApplyingConfiguration:set] : bar];
            }
            [button setImage:image forState:UIControlStateNormal];
            [button addSubview:button.imageView];
        } else {
            [button setTitle:b.text forState:UIControlStateNormal];
            button.titleLabel.text = b.text;
            [button addSubview:button.titleLabel];
        }
        [b addSubview:button];
        if (item.badge) {
            b.badgeView = [__IsimBarButtonBadge new];
            b.badgeView.badge = item.badge; b.badgeView.userInteractionEnabled = NO;
            [b addSubview:b.badgeView];
        }
    }
    return b;
}
- (void)fire { [self.item _isim_performFrom:self]; }
/* the item's own title attributes win over the bar appearance's */
- (UIBarButtonItemStateAppearance *)_isim_state {
    UIBarButtonItemAppearance *a = self.appearance;
    return !self.item.enabled ? a.disabled : self.highlighted ? a.highlighted : a.normal;
}
- (id)_isim_attr:(NSString *)key {
    UIControlState st = self.highlighted ? UIControlStateHighlighted : self.item.enabled ? UIControlStateNormal : UIControlStateDisabled;
    id v = [self.item _isim_attrs:st][key];
    if (!v && st == UIControlStateHighlighted) v = [self.item _isim_attrs:UIControlStateNormal][key];
    if (!v) v = [self _isim_state].titleTextAttributes[key];
    if (!v && self.highlighted) v = self.appearance.normal.titleTextAttributes[key];
    return v;
}
- (UIFont *)font {
    UIFont *f = [self _isim_attr:NSFontAttributeName];
    return [f isKindOfClass:[UIFont class]] ? f : [UIFont systemFontOfSize:17 weight:self.bold ? UIFontWeightSemibold : (isim_ui_glass() ? UIFontWeightMedium : UIFontWeightRegular)];
}
- (UIColor *)_isim_attrColor { UIColor *c = [self _isim_attr:NSForegroundColorAttributeName]; return [c isKindOfClass:[UIColor class]] ? c : nil; }
- (CGSize)sizeThatFits:(CGSize)s {
    if (isim_ui_glass()) {                                   /* iOS 26: glass circles (symbols) and capsules (text) */
        if (self.icon) return CGSizeMake(44, 44);
        return CGSizeMake(isim_ui_measure(self.text ?: @"", [self font], 200, 1).width + 32, 44);
    }
    if (self.icon) { CGSize i = self.icon.size; double k = 22 / fmax(1, fmax(i.width, i.height)); return CGSizeMake(fmax(28, i.width * k + 4), 44); }
    return CGSizeMake(isim_ui_measure(self.text ?: @"", [self font], 200, 1).width + 2, 44);
}
- (void)setHighlighted:(BOOL)highlighted {
    [super setHighlighted:highlighted];
    if (_content) [self setNeedsLayout];
}
- (void)tintColorDidChange {
    [super tintColorDidChange];
    if (_content) [self setNeedsLayout];
}
- (void)layoutSubviews {
    [super layoutSubviews];
    if (!_content) return;
    CGSize s = self.bounds.size;
    BOOL prominent = self.bold && self.item.enabled && !self.noGlass;
    UIColor *color = !self.item.enabled ? UIColor.tertiaryLabelColor : prominent ? UIColor.whiteColor : (self.item.tintColor ?: isim_ui_glass_ink());
    _content.alpha = !self.item.enabled || prominent || self.item.tintColor ? 1 : glass_ink_alpha(self);
    _badgeView.frame = self.bounds;
    if (self.icon) {
        UIImage *img = _content.currentImage;
        CGFloat px = MAX(1, self.traitCollection.displayScale);
        CGSize i = img.size;
        CGFloat k = img.symbolImage ? 1 : 22 / MAX(1, MAX(i.width, i.height));
        CGFloat w = MAX(32, i.width * k), h = i.height * k;
        CGFloat y = img.symbolImage ? floor((s.height / 2 - img._isim_middle) * px + .51) / px : (s.height - h) / 2;
        _content.frame = CGRectMake((s.width - w) / 2, y, w, h);
        _content.tintColor = color;
    } else {
        UIFont *font = self.font;
        CGSize ts = isim_ui_measure(self.text ?: @"", font, s.width, 1);
        UIOffset o = [self _isim_state].titlePositionAdjustment;
        _content.frame = CGRectMake((s.width - ts.width) / 2 + o.horizontal, isim_ui_centered(s.height, ts.height) - 6 + o.vertical, ts.width, ts.height + 12);
        UILabel *label = _content.titleLabel;
        label.font = font; label.textColor = [self _isim_attrColor] ?: color;
        label.frame = CGRectMake(0, 6, ts.width, ts.height);
    }
}
- (void)_isim_drawContent {
    CGSize s = self.bounds.size;
    if (_content) {
        BOOL prominent = self.bold && self.item.enabled && !self.noGlass;
        if (!self.noGlass) bar_glass(self, CGRectMake(0, (s.height - 44) / 2, s.width, 44), prominent ? tint_for(self, self.item.tintColor) : nil, self.highlighted ? 8 : 0);
        else if (self.highlighted) { double hl[4] = { 0.5, 0.5, 0.5, 0.18 }; isim_gfx_fill_rounded(0, (s.height - 44) / 2, s.width, 44, 22, hl); }
        return;
    }
    UIColor *c = self.item.enabled ? tint_for(self, self.item.tintColor) : UIColor.tertiaryLabelColor;
    double a = self.highlighted ? 0.3 : 1;
    if (self.icon) {
        CGSize i = self.icon.size; double k = 22 / fmax(1, fmax(i.width, i.height));
        CGRect r = CGRectMake((s.width - i.width * k) / 2, (s.height - i.height * k) / 2, i.width * k, i.height * k);
        [self.icon _isim_drawInRect:r tint:c alpha:a];
    } else if (self.text) {
        CGSize ts = isim_ui_measure(self.text, [self font], s.width, 1);
        UIOffset o = [self _isim_state].titlePositionAdjustment;
        isim_ui_draw_text(self.text, [self font], [self _isim_attrColor] ?: c, CGRectMake(o.horizontal, (s.height - ts.height) / 2 + o.vertical, s.width, ts.height), NSTextAlignmentCenter, 1, [self _isim_attrColor] && self.highlighted ? 1 : a);
    }
    if (isim_ui_os_major() >= 26) draw_badge(self.item.badge, s);
}
@end

@interface UINavigationBar (IsimAppearance)
- (UINavigationBarAppearance *)_isim_appearance;
@end
/* lays out bar items left to right from x; returns the views */
/* iOS 26: consecutive items that share their background sit on one glass capsule (a group); prominent items, items that
   do not share, fixed spaces and the end of the list close a group */
static UIView *rightmost_first(NSArray<UIView *> *group);
static void close_glass_group(UIView *host, NSMutableArray *group, NSMutableArray *views) {
    BOOL custom = group.count == 1 && ![group[0] isKindOfClass:[__IsimBarButton class]];
    if (group.count > 1 || custom) {
        CGRect u = CGRectNull;
        for (UIView *v in group) { u = CGRectUnion(u, v.frame); if ([v isKindOfClass:[__IsimBarButton class]]) ((__IsimBarButton *)v).noGlass = YES; }
        u = CGRectMake(u.origin.x, CGRectGetMidY(u) - 22, u.size.width, 44);
        if (custom) u = CGRectInset(u, -8, 0);
        __IsimBarGlass *g = [[__IsimBarGlass alloc] initWithFrame:u];
        [host insertSubview:g belowSubview:rightmost_first(group)];
        [views addObject:g];
    }
    [group removeAllObjects];
}
static UIView *rightmost_first(NSArray<UIView *> *group) {   /* the member lowest in the host's subviews */
    UIView *low = group.firstObject;
    for (UIView *v in group) if ([v.superview.subviews indexOfObjectIdenticalTo:v] < [low.superview.subviews indexOfObjectIdenticalTo:low]) low = v;
    return low;
}
@interface UIToolbar (IsimAppearance)
- (UIToolbarAppearance *)_isim_effectiveAppearance;
@end
static NSArray<UIView *> *place_items(UIView *host, NSArray<UIBarButtonItem *> *items, CGFloat x0, CGFloat y, CGFloat h, BOOL rightAligned, CGFloat limit) {
    NSMutableArray *views = [NSMutableArray array], *group = [NSMutableArray array];
    BOOL glass = isim_ui_glass();
    CGFloat x = x0;
    for (UIBarButtonItem *it in items) {          /* like UIKit: the first trailing item is the trailingmost */
        if (it.hidden || [it _isim_isFlexible]) continue;
        UIView *v = it.customView;
        if ([it _isim_isFixed]) { if (glass) close_glass_group(host, group, views); x += rightAligned ? -it.width : it.width; continue; }
        BOOL prominent = it.style == UIBarButtonItemStyleDone || it.style == UIBarButtonItemStyleProminent;
        BOOL shares = glass && !prominent && it.sharesBackground && !it.hidesSharedBackground;
        if (glass && (!shares || it.hidesSharedBackground)) close_glass_group(host, group, views);
        if (glass && group.count) x += rightAligned ? 8 : -8;             /* grouped: no gap between the items */
        if (!v) {
            v = [__IsimBarButton buttonFor:it host:host];
            if ([host isKindOfClass:[UINavigationBar class]]) {
                UINavigationBarAppearance *ap = [(UINavigationBar *)host _isim_appearance];
                ((__IsimBarButton *)v).appearance = it.style == UIBarButtonItemStyleDone ? ap.doneButtonAppearance
                    : it.style == UIBarButtonItemStyleProminent ? ap.prominentButtonAppearance : ap.buttonAppearance;
            } else if ([host isKindOfClass:[UIToolbar class]]) {
                UIToolbarAppearance *ap = [(UIToolbar *)host _isim_effectiveAppearance];
                ((__IsimBarButton *)v).appearance = it.style == UIBarButtonItemStyleDone ? ap.doneButtonAppearance
                    : it.style == UIBarButtonItemStyleProminent ? ap.prominentButtonAppearance : ap.buttonAppearance;
            }
        }
        CGSize s = it.customView ? (CGSizeEqualToSize(v.bounds.size, CGSizeZero) ? [v sizeThatFits:CGSizeMake(200, h)] : v.bounds.size) : [v sizeThatFits:CGSizeMake(200, h)];
        if (it.width > 0) s.width = it.width;
        CGFloat vx = rightAligned ? x - s.width : x;
        if (rightAligned ? vx < limit : vx + s.width > limit) break;
        v.frame = CGRectMake(vx, y + (h - s.height) / 2, s.width, s.height);
        [host addSubview:v]; [views addObject:v];
        if ([v isKindOfClass:[__IsimBarButton class]]) ((__IsimBarButton *)v).noGlass = glass && it.hidesSharedBackground;
        if (shares) [group addObject:v];
        else if (glass) close_glass_group(host, group, views);
        CGFloat gap = glass ? 8 : 16;
        x = rightAligned ? vx - gap : vx + s.width + gap;
    }
    if (glass) close_glass_group(host, group, views);
    return views;
}

/* ================= navigation items & appearances ================= */
@interface UISearchController (IsimHost)
@property (nonatomic, weak) UIViewController *_isim_host;          /* UISearch.m */
- (CGFloat)_isim_bottomSearchInset;
@end
/* .automatic on iPhone under iOS 26: the search field goes in the navigation controller's toolbar. Measured on
   iOS 27.3.1 without a tab bar; in a tab bar, at regular width and with toolbar integration off it stays stacked. */
static BOOL automatic_in_toolbar(UINavigationItem *it, UINavigationController *nav, UIView *v) {
    return glass_phone_bar() && nav && !nav.tabBarController && it.searchBarPlacementAllowsToolbarIntegration
        && v.traitCollection.horizontalSizeClass != UIUserInterfaceSizeClassRegular;
}
/* The same title view can move to another item or be put back after a search. */
@interface __IsimTitleSize : NSObject
@property (nonatomic) CGSize requested, placed;
@end
@implementation __IsimTitleSize
@end
static char kTitleSize;
@implementation UINavigationItem { UIBarButtonItem *_searchPlacementItem, *_searchButtonItem; }
@synthesize navigationBarMinimization = _navigationBarMinimization;
- (UIBarMinimization *)navigationBarMinimization { return _navigationBarMinimization ? [_navigationBarMinimization copy] : [UIBarMinimization new]; }
- (void)setNavigationBarMinimization:(UIBarMinimization *)m { _navigationBarMinimization = [m copy]; bar_item_changed(self); }
- (instancetype)init { if ((self = [super init])) { _hidesSearchBarWhenScrolling = YES; _searchBarPlacementAllowsToolbarIntegration = YES; } return self; }
- (void)setPreferredSearchBarPlacement:(UINavigationItemSearchBarPlacement)p { _preferredSearchBarPlacement = p; bar_item_changed(self); }
- (void)setSearchBarPlacementAllowsToolbarIntegration:(BOOL)b { _searchBarPlacementAllowsToolbarIntegration = b; bar_item_changed(self); }
/* the placement in effect: automatic is integrated where it goes in the toolbar (automatic_in_toolbar; known once the
   navigation controller has laid the item out), else stacked; before iOS 26 inline works on iPad only (stacked on iPhone) */
- (UINavigationItemSearchBarPlacement)searchBarPlacement {
    UINavigationItemSearchBarPlacement p = _preferredSearchBarPlacement;
    if (p == UINavigationItemSearchBarPlacementAutomatic) {
        UINavigationController *nav = _searchController._isim_host.navigationController;
        return automatic_in_toolbar(self, nav, nav.viewIfLoaded) ? UINavigationItemSearchBarPlacementIntegrated : UINavigationItemSearchBarPlacementStacked;
    }
    if (p == UINavigationItemSearchBarPlacementStacked) return p;
    if (!isim_ui_glass()) return UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad ? UINavigationItemSearchBarPlacementInline : UINavigationItemSearchBarPlacementStacked;
    return p;
}
/* the item marking where an integrated search bar goes among the toolbar items (iPhone, iOS 26) */
- (UIBarButtonItem *)searchBarPlacementBarButtonItem {
    if (!_searchPlacementItem) _searchPlacementItem = [UIBarButtonItem new];
    return _searchPlacementItem;
}
- (UIBarButtonItem *)_isim_searchPlacementItemIfAny { return _searchPlacementItem; }
/* the search button of the integratedButton placement (and of integrated in a narrow bar row) */
- (UIBarButtonItem *)_isim_searchButtonItem {
    if (!_searchButtonItem) {
        __weak UINavigationItem *ws = self;
        _searchButtonItem = [[UIBarButtonItem alloc] initWithPrimaryAction:[UIAction actionWithTitle:@"" image:[UIImage systemImageNamed:@"magnifyingglass"] identifier:nil
                                                                                               handler:^(UIAction *a) { ws.searchController.active = YES; }]];
        _searchButtonItem.accessibilityIdentifier = @"search-button";
        _searchButtonItem.accessibilityLabel = @"Search";
    }
    return _searchButtonItem;
}
static void check_bar_items(UINavigationItem *n, NSArray *a) {      /* like UIKit: the placement item is for toolbars only */
    UIBarButtonItem *p = [n _isim_searchPlacementItemIfAny];
    if (p && [a containsObject:p]) [NSException raise:NSInvalidArgumentException format:@"searchBarPlacementBarButtonItem cannot be used in leftBarButtonItems or rightBarButtonItems"];
}
- (instancetype)initWithTitle:(NSString *)t { if ((self = [self init])) _title = [t copy]; return self; }
- (void)setSearchController:(UISearchController *)s { _searchController = s; bar_item_changed(self); }
- (void)setTitle:(NSString *)t { _title = [t copy]; bar_item_changed(self); }
- (void)setTitleView:(UIView *)v { _titleView = v; bar_item_changed(self); }
- (CGSize)_isim_titleViewSizeForWidth:(CGFloat)width {
    __IsimTitleSize *sizes = objc_getAssociatedObject(_titleView, &kTitleSize);
    if (!sizes) {
        sizes = [__IsimTitleSize new];
        objc_setAssociatedObject(_titleView, &kTitleSize, sizes, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    }
    CGSize current = _titleView.bounds.size;
    if (!CGSizeEqualToSize(current, sizes.placed)) sizes.requested = current;
    CGSize size = CGSizeEqualToSize(sizes.requested, CGSizeZero) ? [_titleView sizeThatFits:CGSizeMake(width, 44)] : sizes.requested;
    size.width = fmax(0, fmin(size.width, width));
    sizes.placed = size;
    return size;
}
- (void)setPrompt:(NSString *)p { _prompt = [p copy]; bar_item_changed(self); }
- (void)setBackBarButtonItem:(UIBarButtonItem *)i { _backBarButtonItem = i; bar_item_changed(self); }
- (void)setBackButtonTitle:(NSString *)t { _backButtonTitle = [t copy]; bar_item_changed(self); }
- (void)setLeftItemsSupplementBackButton:(BOOL)b { _leftItemsSupplementBackButton = b; bar_item_changed(self); }
- (void)setHidesBackButton:(BOOL)h { _hidesBackButton = h; bar_item_changed(self); }
- (void)setLargeTitleDisplayMode:(UINavigationItemLargeTitleDisplayMode)m { _largeTitleDisplayMode = m; bar_item_changed(self); }
- (void)setStandardAppearance:(UINavigationBarAppearance *)a { _standardAppearance = [a copy]; bar_item_changed(self); }
- (void)setScrollEdgeAppearance:(UINavigationBarAppearance *)a { _scrollEdgeAppearance = [a copy]; bar_item_changed(self); }
- (void)setCompactAppearance:(UINavigationBarAppearance *)a { _compactAppearance = [a copy]; bar_item_changed(self); }
- (void)setCompactScrollEdgeAppearance:(UINavigationBarAppearance *)a { _compactScrollEdgeAppearance = [a copy]; bar_item_changed(self); }
- (void)setSubtitle:(NSString *)t { _subtitle = [t copy]; bar_item_changed(self); }
- (void)setAttributedSubtitle:(NSAttributedString *)t { _attributedSubtitle = [t copy]; bar_item_changed(self); }
- (void)setSubtitleView:(UIView *)v { _subtitleView = v; bar_item_changed(self); }
- (void)setLargeTitle:(NSString *)t { _largeTitle = [t copy]; bar_item_changed(self); }
- (void)setAttributedTitle:(NSAttributedString *)t { _attributedTitle = [t copy]; bar_item_changed(self); }
- (void)setLargeSubtitle:(NSString *)t { _largeSubtitle = [t copy]; bar_item_changed(self); }
- (void)setLargeAttributedSubtitle:(NSAttributedString *)t { _largeAttributedSubtitle = [t copy]; bar_item_changed(self); }
- (void)setLargeSubtitleView:(UIView *)v { _largeSubtitleView = v; bar_item_changed(self); }
/* iOS 26 subtitles: the inline one (attributed, else plain), the large one (falls back to the inline one) */
- (BOOL)_isim_hasSubtitle { return _subtitleView || _attributedSubtitle.length || _subtitle.length; }
- (BOOL)_isim_hasLargeSubtitle { return _largeSubtitleView || _largeAttributedSubtitle.length || _largeSubtitle.length || [self _isim_hasSubtitle]; }
- (UIBarButtonItem *)leftBarButtonItem { return _leftBarButtonItems.firstObject; }
- (UIBarButtonItem *)rightBarButtonItem { return _rightBarButtonItems.firstObject; }
- (void)setLeftBarButtonItem:(UIBarButtonItem *)i { self.leftBarButtonItems = i ? @[i] : nil; }
- (void)setRightBarButtonItem:(UIBarButtonItem *)i { self.rightBarButtonItems = i ? @[i] : nil; }
- (void)setLeftBarButtonItems:(NSArray *)a { check_bar_items(self, a); _leftBarButtonItems = [a copy]; bar_item_changed(self); }
- (void)setRightBarButtonItems:(NSArray *)a { check_bar_items(self, a); _rightBarButtonItems = [a copy]; bar_item_changed(self); }
- (void)setLeftBarButtonItem:(UIBarButtonItem *)i animated:(BOOL)a { self.leftBarButtonItem = i; }
- (void)setRightBarButtonItem:(UIBarButtonItem *)i animated:(BOOL)a { self.rightBarButtonItem = i; }
- (void)setLeftBarButtonItems:(NSArray *)i animated:(BOOL)a { self.leftBarButtonItems = i; }
- (void)setRightBarButtonItems:(NSArray *)i animated:(BOOL)a { self.rightBarButtonItems = i; }
@end

/* ---- bar button item groups (iOS 9; navigation item groups iOS 16) ---- */
@interface __IsimWeakBox : NSObject                  /* UIPresentation.m */
@property (nonatomic, weak) id value;
@end
static char kButtonGroup, kOwnerItem;
@implementation UIBarButtonItem (UIBarButtonItemGroup)
- (UIBarButtonItemGroup *)buttonGroup { return ((__IsimWeakBox *)objc_getAssociatedObject(self, &kButtonGroup)).value; }
@end
@implementation UIBarButtonItemGroup
- (instancetype)initWithBarButtonItems:(NSArray<UIBarButtonItem *> *)items representativeItem:(UIBarButtonItem *)rep {
    if ((self = [super init])) { self.barButtonItems = items ?: @[]; _representativeItem = rep; }
    return self;
}
- (instancetype)initWithCoder:(NSCoder *)coder { return [self initWithBarButtonItems:@[] representativeItem:nil]; }
- (instancetype)init { return [self initWithBarButtonItems:@[] representativeItem:nil]; }
- (void)encodeWithCoder:(NSCoder *)coder {}
- (void)setBarButtonItems:(NSArray<UIBarButtonItem *> *)items {
    for (UIBarButtonItem *it in _barButtonItems) if (it.buttonGroup == self) objc_setAssociatedObject(it, &kButtonGroup, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    _barButtonItems = [items copy] ?: @[];
    for (UIBarButtonItem *it in _barButtonItems) { __IsimWeakBox *b = [__IsimWeakBox new]; b.value = self; objc_setAssociatedObject(it, &kButtonGroup, b, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
    [self _isimChanged];
}
/* YES while the bar shows the representative item instead of the items (no room for them) */
- (BOOL)isDisplayingRepresentativeItem { return [objc_getAssociatedObject(self, "_isim_rep") boolValue]; }
- (void)_isim_setDisplayingRepresentative:(BOOL)d { objc_setAssociatedObject(self, "_isim_rep", @(d), OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
- (void)setHidden:(BOOL)h { _hidden = h; [self _isimChanged]; }
- (void)_isimChanged {
    UINavigationItem *owner = ((__IsimWeakBox *)objc_getAssociatedObject(self, &kOwnerItem)).value;
    if ([owner respondsToSelector:@selector(_isimGroupsChanged)]) [owner performSelector:@selector(_isimGroupsChanged)];
    bar_item_changed(self);
}
@end

static char kLeadingGroups, kCenterGroups, kTrailingGroups, kItemStyle, kOverflowSource, kAdditionalOverflow;
@interface UIBarButtonItemGroup (IsimCustomization)
- (BOOL)_isim_leftOutOfCustomization;
- (void)_isim_setDisplayingRepresentative:(BOOL)d;
@end
static NSArray<UIBarButtonItem *> *group_items(NSArray<UIBarButtonItemGroup *> *groups) {
    NSMutableArray *out = [NSMutableArray array];
    for (UIBarButtonItemGroup *g in groups) if (!g.hidden && ![g _isim_leftOutOfCustomization]) [out addObjectsFromArray:g.barButtonItems];
    return out;
}
@implementation UINavigationItem (UIBarButtonItemGroups)
- (UINavigationItemStyle)style { return [objc_getAssociatedObject(self, &kItemStyle) integerValue]; }
- (void)setStyle:(UINavigationItemStyle)st { objc_setAssociatedObject(self, &kItemStyle, @(st), OBJC_ASSOCIATION_RETAIN_NONATOMIC); bar_item_changed(self); }
- (void)_isimOwn:(NSArray<UIBarButtonItemGroup *> *)groups {
    for (UIBarButtonItemGroup *g in groups) { __IsimWeakBox *b = [__IsimWeakBox new]; b.value = self; objc_setAssociatedObject(g, &kOwnerItem, b, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
}
/* the groups read back as set while the item arrays still hold their items; after a direct leftBarButtonItems /
   rightBarButtonItems change, one fixed group of those items */
- (NSArray<UIBarButtonItemGroup *> *)_isimGroups:(const void *)key items:(NSArray *)items {
    NSArray<UIBarButtonItemGroup *> *g = objc_getAssociatedObject(self, key);
    if (g && [group_items(g) isEqualToArray:items ?: @[]]) return g;
    return items.count ? @[[[UIBarButtonItemGroup alloc] initWithBarButtonItems:items representativeItem:nil]] : @[];
}
- (NSArray<UIBarButtonItemGroup *> *)leadingItemGroups { return [self _isimGroups:&kLeadingGroups items:self.leftBarButtonItems]; }
- (NSArray<UIBarButtonItemGroup *> *)trailingItemGroups {
    /* trailing groups run leading to trailing; rightBarButtonItems run trailing to leading */
    NSArray<UIBarButtonItemGroup *> *g = objc_getAssociatedObject(self, &kTrailingGroups);
    if (g && [group_items(g) isEqualToArray:self.rightBarButtonItems.reverseObjectEnumerator.allObjects ?: @[]]) return g;
    NSArray *items = self.rightBarButtonItems.reverseObjectEnumerator.allObjects;
    return items.count ? @[[[UIBarButtonItemGroup alloc] initWithBarButtonItems:items representativeItem:nil]] : @[];
}
- (NSArray<UIBarButtonItemGroup *> *)centerItemGroups { return objc_getAssociatedObject(self, &kCenterGroups) ?: @[]; }
- (void)setLeadingItemGroups:(NSArray<UIBarButtonItemGroup *> *)g {
    objc_setAssociatedObject(self, &kLeadingGroups, [g copy] ?: @[], OBJC_ASSOCIATION_RETAIN_NONATOMIC); [self _isimOwn:g];
    self.leftBarButtonItems = group_items(g);
}
- (void)setTrailingItemGroups:(NSArray<UIBarButtonItemGroup *> *)g {
    objc_setAssociatedObject(self, &kTrailingGroups, [g copy] ?: @[], OBJC_ASSOCIATION_RETAIN_NONATOMIC); [self _isimOwn:g];
    self.rightBarButtonItems = group_items(g).reverseObjectEnumerator.allObjects;
}
/* iOS 16: elements the overflow menu adds after the items in it (the overflow button shows for them alone too) */
- (UIDeferredMenuElement *)additionalOverflowItems { return objc_getAssociatedObject(self, &kAdditionalOverflow); }
- (void)setAdditionalOverflowItems:(UIDeferredMenuElement *)e {
    objc_setAssociatedObject(self, &kAdditionalOverflow, e, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    bar_item_changed(self);
}
- (void)setCenterItemGroups:(NSArray<UIBarButtonItemGroup *> *)g {
    objc_setAssociatedObject(self, &kCenterGroups, [g copy] ?: @[], OBJC_ASSOCIATION_RETAIN_NONATOMIC); [self _isimOwn:g];
    bar_item_changed(self);
}
/* a group's items or visibility changed: refresh the item arrays the groups feed */
- (void)_isimGroupsChanged {
    NSArray *lg = objc_getAssociatedObject(self, &kLeadingGroups), *tg = objc_getAssociatedObject(self, &kTrailingGroups);
    if (lg) self.leftBarButtonItems = group_items(lg);
    if (tg) self.rightBarButtonItems = group_items(tg).reverseObjectEnumerator.allObjects;
    bar_item_changed(self);
}
- (NSArray<UIBarButtonItem *> *)_isim_centerItems { return group_items(self.centerItemGroups); }
@end

@implementation UIBarButtonItemStateAppearance
- (instancetype)init { if ((self = [super init])) _titleTextAttributes = @{}; return self; }
- (void)_isim_copyFrom:(UIBarButtonItemStateAppearance *)o {
    _titleTextAttributes = [o.titleTextAttributes copy] ?: @{}; _titlePositionAdjustment = o.titlePositionAdjustment;
    _backgroundImage = o.backgroundImage; _backgroundImagePositionAdjustment = o.backgroundImagePositionAdjustment;
}
@end
@implementation UIBarButtonItemAppearance
- (instancetype)init { return [self initWithStyle:UIBarButtonItemStylePlain]; }
- (instancetype)initWithStyle:(UIBarButtonItemStyle)style {
    if ((self = [super init])) {
        _normal = [UIBarButtonItemStateAppearance new]; _highlighted = [UIBarButtonItemStateAppearance new];
        _disabled = [UIBarButtonItemStateAppearance new]; _focused = [UIBarButtonItemStateAppearance new];
        [self configureWithDefaultForStyle:style];
    }
    return self;
}
- (void)configureWithDefaultForStyle:(UIBarButtonItemStyle)style {
    for (UIBarButtonItemStateAppearance *s in @[_normal, _highlighted, _disabled, _focused]) [s _isim_copyFrom:[UIBarButtonItemStateAppearance new]];
    if (style == UIBarButtonItemStyleDone) _normal.titleTextAttributes = @{ NSFontAttributeName: [UIFont systemFontOfSize:17 weight:UIFontWeightSemibold] };
}
- (id)copyWithZone:(NSZone *)z {
    UIBarButtonItemAppearance *c = [UIBarButtonItemAppearance new];
    [c.normal _isim_copyFrom:_normal]; [c.highlighted _isim_copyFrom:_highlighted]; [c.disabled _isim_copyFrom:_disabled]; [c.focused _isim_copyFrom:_focused];
    return c;
}
+ (BOOL)supportsSecureCoding { return YES; }
- (void)encodeWithCoder:(NSCoder *)c {}
- (instancetype)initWithCoder:(NSCoder *)c { return [self init]; }
@end

static char kProminentAppearance, kToolbarPlainAppearance, kToolbarDoneAppearance;
void isim_ui_copy_bar_extras(id to, id from);
@implementation UIBarAppearance { int _kind; }   /* 0 default (material), 1 opaque, 2 transparent */
- (instancetype)init { return [self initWithIdiom:UIDevice.currentDevice.userInterfaceIdiom]; }
- (instancetype)initWithIdiom:(UIUserInterfaceIdiom)idiom {
    if ((self = [super init])) { _idiom = idiom; _backgroundImageContentMode = UIViewContentModeScaleToFill; [self _isim_initSubclass]; [self configureWithDefaultBackground]; }
    return self;
}
- (instancetype)initWithBarAppearance:(UIBarAppearance *)a {
    if ((self = [self initWithIdiom:a.idiom])) [self _isim_copyFrom:a];
    return self;
}
- (void)_isim_initSubclass {}
- (void)_isim_copyFrom:(UIBarAppearance *)a {
    _kind = a->_kind; self.backgroundEffect = a.backgroundEffect; self.backgroundColor = a.backgroundColor;
    self.backgroundImage = a.backgroundImage; self.backgroundImageContentMode = a.backgroundImageContentMode;
    self.shadowColor = a.shadowColor; self.shadowImage = a.shadowImage;
    UIBarButtonItemAppearance *p = objc_getAssociatedObject(a, &kProminentAppearance);
    objc_setAssociatedObject(self, &kProminentAppearance, [p copy], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    isim_ui_copy_bar_extras(self, a);          /* UITabBarAppearance's item appearances and indicator (below) */
}
- (id)copyWithZone:(NSZone *)z {
    UIBarAppearance *c = [[[self class] alloc] initWithIdiom:_idiom];
    [c _isim_copyFrom:self];
    return c;
}
- (void)configureWithDefaultBackground { _kind = 0; self.backgroundEffect = [UIBlurEffect effectWithStyle:UIBlurEffectStyleSystemChromeMaterial]; self.backgroundColor = nil; self.shadowColor = UIColor.separatorColor; }
- (void)configureWithOpaqueBackground { _kind = 1; self.backgroundEffect = nil; self.backgroundColor = UIColor.systemBackgroundColor; self.shadowColor = UIColor.separatorColor; }
- (void)configureWithTransparentBackground { _kind = 2; self.backgroundEffect = nil; self.backgroundColor = nil; self.shadowColor = nil; }
@end
@implementation UINavigationBarAppearance
- (void)_isim_initSubclass {
    _titleTextAttributes = @{}; _largeTitleTextAttributes = @{}; _subtitleTextAttributes = @{}; _largeSubtitleTextAttributes = @{};
    _buttonAppearance = [[UIBarButtonItemAppearance alloc] initWithStyle:UIBarButtonItemStylePlain];
    _doneButtonAppearance = [[UIBarButtonItemAppearance alloc] initWithStyle:UIBarButtonItemStyleDone];
    _backButtonAppearance = [[UIBarButtonItemAppearance alloc] initWithStyle:UIBarButtonItemStylePlain];
}
- (void)_isim_copyFrom:(UIBarAppearance *)a {
    [super _isim_copyFrom:a];
    if (![a isKindOfClass:[UINavigationBarAppearance class]]) return;
    UINavigationBarAppearance *n = (UINavigationBarAppearance *)a;
    _titleTextAttributes = [n.titleTextAttributes copy]; _largeTitleTextAttributes = [n.largeTitleTextAttributes copy];
    _subtitleTextAttributes = [n.subtitleTextAttributes copy]; _largeSubtitleTextAttributes = [n.largeSubtitleTextAttributes copy];
    _titlePositionAdjustment = n.titlePositionAdjustment;
    _buttonAppearance = [n.buttonAppearance copy]; _doneButtonAppearance = [n.doneButtonAppearance copy]; _backButtonAppearance = [n.backButtonAppearance copy];
    _backIndicatorImage = n.backIndicatorImage; _backIndicatorTransitionMaskImage = n.backIndicatorTransitionMaskImage;
}
- (void)setBackIndicatorImage:(UIImage *)i transitionMaskImage:(UIImage *)m { _backIndicatorImage = i; _backIndicatorTransitionMaskImage = m; }
@end
@implementation UIToolbarAppearance
/* (the button appearances are UIToolbarAppearanceExtras' associated values) */
- (void)_isim_copyFrom:(UIBarAppearance *)a {
    [super _isim_copyFrom:a];
    if (![a isKindOfClass:[UIToolbarAppearance class]]) return;
    UIToolbarAppearance *t = (UIToolbarAppearance *)a;
    char *keys[] = { &kProminentAppearance, &kToolbarPlainAppearance, &kToolbarDoneAppearance };
    for (int i = 0; i < 3; i++) {
        char *k = keys[i];
        id v = objc_getAssociatedObject(t, k);
        if (v) objc_setAssociatedObject(self, k, [v copy], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    }
}
@end
@implementation UITabBarAppearance @end

@interface UIView (IsimEdgeScroll)
- (UIScrollView *)_isim_edgeScrollView;     /* bars: the scroll view whose edge effect they draw */
@end
/* shared bar chrome: an appearance's background + hairline */
@interface UINavigationBar (IsimEdgeScroll)
@property (nonatomic, weak) UIScrollView *_isim_edgeScrollView;
@end
@interface __IsimBarBackground : UIView
- (void)apply:(UIBarAppearance *)a;
@end
@implementation __IsimBarBackground { UIVisualEffectView *_fx; UIView *_color, *_line; UIImageView *_image, *_shadowImage; BOOL _fade, _tracks, _reached, _relayout; }
- (instancetype)initWithFrame:(CGRect)f {
    if ((self = [super initWithFrame:f])) {
        self.userInteractionEnabled = NO;
        _fx = [[UIVisualEffectView alloc] initWithEffect:nil]; _color = [UIView new]; _line = [UIView new];
        _image = [UIImageView new]; _image.clipsToBounds = YES; _shadowImage = [UIImageView new];
        for (UIView *v in @[_fx, _color, _image, _line, _shadowImage]) [self addSubview:v];
    }
    return self;
}
/* whether the content of the bar's scroll view gets under the bar */
- (BOOL)reaches:(UIScrollView *)sv { return [sv convertRect:sv.bounds toView:self.superview].origin.y < CGRectGetMaxY(self.frame) - .5; }
- (void)apply:(UIBarAppearance *)a {
    /* Liquid Glass: the default material becomes a soft edge fade, no hairline (custom colours stay) */
    BOOL fade = isim_ui_glass() && a.backgroundEffect && !a.backgroundColor, over = NO;
    UIScrollView *under = fade && self.tag != 1 ? ((UINavigationBar *)self.superview)._isim_edgeScrollView : nil;
    if (under) {
        /* The navigation bar over scrolled content keeps the chrome material and a hairline, unless the content asks for a soft
           or a hard edge itself. Content that starts below the bar never gets there, and there is nothing to draw. */
        int mode = isim_ui_edge_effect_mode(under, NO);
        _reached = [self reaches:under];
        over = _reached && mode == 0;
        if (over || !_reached) fade = NO;
    }
    if (under) _tracks = YES;
    if (fade != _fade) { _fade = fade; isim_ui_set_needs_display(); }
    if (fade) { _fx.hidden = YES; _color.hidden = YES; _line.hidden = YES; return; }
    if (under) {
        _color.hidden = _image.hidden = _shadowImage.hidden = YES;
        static UIBlurEffect *bar;
        if (!bar) bar = [UIBlurEffect effectWithStyle:IsimBarMaterial];
        BOOL chrome = [a.backgroundEffect isKindOfClass:UIBlurEffect.class] && ((UIBlurEffect *)a.backgroundEffect)._isim_style == UIBlurEffectStyleSystemChromeMaterial;
        _fx.effect = !over ? nil : chrome ? bar : a.backgroundEffect; _fx.hidden = _line.hidden = !over;
        _line.backgroundColor = [UIColor.labelColor colorWithAlphaComponent:.1];
        return;
    }
    _fx.effect = a.backgroundEffect; _fx.hidden = !a.backgroundEffect;
    _color.backgroundColor = a.backgroundColor; _color.hidden = !a.backgroundColor;
    _image.image = a.backgroundImage; _image.contentMode = a.backgroundImageContentMode; _image.hidden = !a.backgroundImage;
    /* a shadow image replaces the hairline (tinted with the shadow colour when it is a template) */
    _shadowImage.image = a.shadowImage; _shadowImage.hidden = !a.shadowImage || !a.shadowColor;
    _shadowImage.tintColor = a.shadowColor;
    _line.backgroundColor = a.shadowColor; _line.hidden = !a.shadowColor || a.shadowImage;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    CGRect b = self.bounds; _fx.frame = b; _color.frame = b; _image.frame = b;
    CGFloat sh = _shadowImage.image ? fmax(1.0 / 3, _shadowImage.image.size.height) : 0;
    _shadowImage.frame = self.tag == 1 ? CGRectMake(0, -sh, b.size.width, sh) : CGRectMake(0, b.size.height, b.size.width, sh);
    _line.frame = self.tag == 1 ? CGRectMake(0, 0, b.size.width, 1.0 / 3) : CGRectMake(0, b.size.height - 1.0 / 3, b.size.width, 1.0 / 3);   /* tag 1: top hairline */
}
- (void)_isim_drawContent {
    if (_tracks && !_relayout) {         /* the content was laid out, or replaced, after the bar */
        UIScrollView *now = ((UINavigationBar *)self.superview)._isim_edgeScrollView;
        if (!now.window || [self reaches:now] != _reached) {
            _relayout = YES;
            dispatch_async(dispatch_get_main_queue(), ^{ self->_relayout = NO; self->_tracks = NO; [self.superview.superview setNeedsLayout]; [self.superview setNeedsLayout]; });
        }
    }
    if (!_fade) return;
    /* iOS 26 scroll edge effect of the scroll view under the bar (its navigation controller's) */
    UIView *bar = self.superview;
    UIScrollView *sv = [bar respondsToSelector:@selector(_isim_edgeScrollView)] ? [(id)bar _isim_edgeScrollView] : nil;
    int mode = isim_ui_edge_effect_mode(sv, self.tag == 1);
    if (mode == 2 || (mode == 0 && self.tag == 1)) return;        /* a phone shows all of what is under a bar at the bottom */
    if (mode == 1) draw_edge_hard(self.bounds.size, self.tag == 1);
    else draw_edge_fade(self.bounds.size, self.tag == 1);
}
@end

/* ================= UINavigationBar ================= */
@interface __IsimBackButton : UIControl
@property (nonatomic, copy) NSString *text;
@property (nonatomic, strong) UIBarButtonItemAppearance *appearance;     /* backButtonAppearance */
@property (nonatomic, strong) UIImage *indicator;                        /* backIndicatorImage (else the chevron) */
@end
@implementation __IsimBackButton
- (CGFloat)_chevronWidth { UIImage *c = [UIImage systemImageNamed:@"chevron.left"]; return c.size.width * 22 / fmax(1, c.size.height); }
- (CGSize)sizeThatFits:(CGSize)s {
    if (isim_ui_glass()) return CGSizeMake(44, 44);          /* iOS 26: a glass circle with the chevron, no title */
    return CGSizeMake(8 + [self _chevronWidth] + 6 + ceil(isim_ui_measure(self.text ?: @"", [UIFont systemFontOfSize:17], 1000, 1).width) + 2, 44);
}
- (void)_isim_drawContent {
    CGSize s = self.bounds.size; UIColor *c = self.tintColor ?: UIColor.systemBlueColor; double a = self.highlighted ? 0.3 : 1;
    if (isim_ui_glass()) {
        bar_glass(self, CGRectMake(0, (s.height - 44) / 2, 44, 44), nil, self.highlighted ? 8 : 0);
        UIImage *chev = [UIImage systemImageNamed:@"chevron.left" withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:17 weight:UIImageSymbolWeightSemibold scale:UIImageSymbolScaleLarge]];
        if ([self _isim_isRTL]) chev = [chev imageWithHorizontallyFlippedOrientation];
        CGSize i = chev.size; double px = isim_ui_device()->scale;
        [chev _isim_drawInRect:CGRectMake(floor((44 - i.width) / 2 * px) / px, ceil((s.height - i.height) / 2 * px) / px, i.width, i.height) tint:isim_ui_glass_ink() alpha:glass_ink_alpha(self)];
        return;
    }
    BOOL rtl = [self _isim_isRTL];                     /* right to left: the chevron points right, after the title */
    UIImage *chev = self.indicator ?: [UIImage systemImageNamed:@"chevron.left"];
    // A directional back indicator already reflects itself at draw time.
    if (rtl && !chev.flipsForRightToLeftLayoutDirection) chev = [chev imageWithHorizontallyFlippedOrientation];
    CGSize i = chev.size; double k = self.indicator ? fmin(1, 22 / fmax(1, i.height)) : 22 / fmax(1, i.height);
    CGRect cr = CGRectMake(8, (s.height - i.height * k) / 2, i.width * k, i.height * k);
    [chev _isim_drawInRect:rtl ? isim_ui_mirror_rect(cr, s.width) : cr tint:c alpha:a];
    UIBarButtonItemStateAppearance *st = self.highlighted ? self.appearance.highlighted : self.appearance.normal;
    UIFont *f = [st.titleTextAttributes[NSFontAttributeName] isKindOfClass:[UIFont class]] ? st.titleTextAttributes[NSFontAttributeName] : [UIFont systemFontOfSize:17];
    UIColor *tc = [st.titleTextAttributes[NSForegroundColorAttributeName] isKindOfClass:[UIColor class]] ? st.titleTextAttributes[NSForegroundColorAttributeName] : nil;
    if (tc) c = tc;
    CGSize ts = isim_ui_measure(self.text ?: @"", f, s.width, 1);
    CGRect tr = CGRectMake(8 + i.width * k + 6, (s.height - ts.height) / 2, s.width - 8 - i.width * k - 6, ts.height);
    isim_ui_draw_text(self.text ?: @"", f, c, rtl ? isim_ui_mirror_rect(tr, s.width) : tr, rtl ? NSTextAlignmentRight : NSTextAlignmentLeft, 1, a);
}
@end

static UIImage *tiled(UIImage *i);
@interface UINavigationBar (IsimExtras)
- (CGFloat)_isim_titleVerticalAdjustment;
- (UIImage *)_isim_legacyBackgroundImage;
- (void)_isim_layoutTitleMenu:(UINavigationItem *)item title:(CGRect)title textWidth:(CGFloat)tw;
@end
@interface UINavigationBar ()
@property (nonatomic) CGFloat _isim_safeTop, _isim_largeExtra, _isim_searchExtra;
@property (nonatomic) BOOL _isim_scrolledEdge;
@property (nonatomic, copy) void (^_isim_back)(void);
@property (nonatomic, weak) UIScrollView *_isim_edgeScrollView;      /* iOS 26 scroll edge effect source */
@end
@interface UIToolbar (IsimEdge)
@property (nonatomic, weak) UIScrollView *_isim_edgeScrollView;
@property (nonatomic) BOOL _isim_loneSearch;         /* only an integrated search field: a taller capsule, further in */
@end
int search_spot(UINavigationItem *it, UINavigationController *nav, UIView *v) {
    if (!it.searchController) return SEARCH_STACKED;
    if (it.preferredSearchBarPlacement == UINavigationItemSearchBarPlacementAutomatic) return automatic_in_toolbar(it, nav, v) ? SEARCH_TOOLBAR : SEARCH_STACKED;
    UINavigationItemSearchBarPlacement p = it.searchBarPlacement;
    if (p == UINavigationItemSearchBarPlacementStacked) return SEARCH_STACKED;
    BOOL regular = v.traitCollection.horizontalSizeClass == UIUserInterfaceSizeClassRegular;
    if (!regular) return isim_ui_glass() && nav && it.searchBarPlacementAllowsToolbarIntegration ? SEARCH_TOOLBAR : SEARCH_BUTTON;
    if (p == UINavigationItemSearchBarPlacementIntegratedButton) return SEARCH_BUTTON;
    return p == UINavigationItemSearchBarPlacementIntegratedCentered ? SEARCH_FIELD_CENTERED : SEARCH_FIELD_TRAILING;
}
@interface UINavigationItem (IsimSubtitle)
- (BOOL)_isim_hasSubtitle; - (BOOL)_isim_hasLargeSubtitle;
@end
@implementation UINavigationBar { NSMutableArray<UINavigationItem *> *_stack; __IsimBarBackground *_bg; UILabel *_title, *_large; __IsimBackButton *_back; UIView *_largeClip;
                                  NSMutableArray<UIView *> *_itemViews; UIView *_titleViewHost; UILabel *_subtitle, *_largeSub; UIView *_subtitleHost, *_largeSubHost; }
- (instancetype)initWithFrame:(CGRect)f {
    if ((self = [super initWithFrame:f])) {
        _stack = [NSMutableArray array]; _itemViews = [NSMutableArray array]; _translucent = YES;
        _standardAppearance = [UINavigationBarAppearance new];
        if (hosts_bar_content(self)) return self;
        _bg = [__IsimBarBackground new]; [self addSubview:_bg];
        _largeClip = [UIView new]; _largeClip.clipsToBounds = YES; _largeClip.userInteractionEnabled = NO; [self addSubview:_largeClip];
        _large = [UILabel new]; _large.font = [UIFont systemFontOfSize:34 weight:UIFontWeightBold]; [_largeClip addSubview:_large];
        _title = [UILabel new]; _title.font = [UIFont systemFontOfSize:17 weight:UIFontWeightSemibold]; _title.textAlignment = NSTextAlignmentCenter; [self addSubview:_title];
        _subtitle = [UILabel new]; _subtitle.textAlignment = NSTextAlignmentCenter; _subtitle.hidden = YES; [self addSubview:_subtitle];
        _largeSub = [UILabel new]; _largeSub.hidden = YES; [_largeClip addSubview:_largeSub];
        _title.accessibilityIdentifier = @"nav-title"; _subtitle.accessibilityIdentifier = @"nav-subtitle";
        _large.accessibilityIdentifier = @"nav-large-title"; _largeSub.accessibilityIdentifier = @"nav-large-subtitle";
        _back = [__IsimBackButton new]; _back.accessibilityIdentifier = @"nav-back";
        [_back addTarget:self action:@selector(_isim_backTapped) forControlEvents:UIControlEventTouchUpInside]; [self addSubview:_back];
        self.accessibilityIdentifier = @"nav-bar";       /* not clipped, as in UIKit: the background reaches up behind the status bar (_largeClip clips the large title) */
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(_isim_itemChanged:) name:BarItemChanged object:nil];
    }
    return self;
}
- (void)_isim_itemChanged:(NSNotification *)n { [self setNeedsLayout]; }
/* the background behind the status bar is outside the bounds and still takes the touches there: content scrolled under it does not */
- (BOOL)pointInside:(CGPoint)p withEvent:(UIEvent *)e {
    if ([super pointInside:p withEvent:e]) return YES;
    return !self.clipsToBounds && p.y < 0 && p.y >= -self._isim_safeTop && p.x >= 0 && p.x < self.bounds.size.width;
}
- (UINavigationController *)_isim_navigationController {
    if (!self._isim_back) return nil;                           /* a standalone bar */
    UIResponder *r = self.superview.nextResponder;
    return [r isKindOfClass:[UINavigationController class]] ? (UINavigationController *)r : nil;
}
- (void)_isim_backTapped {
    UIAction *a = self.topItem.backAction;              /* iOS 16: the item's back action replaces the pop */
    if (a) { UIActionHandler h = [a valueForKey:@"handler"]; if (h) h(a); return; }
    if (self._isim_back) self._isim_back(); else [self popNavigationItemAnimated:YES];
}
- (UINavigationItem *)topItem { return _stack.lastObject; }
- (UINavigationItem *)backItem { return _stack.count > 1 ? _stack[_stack.count - 2] : nil; }
- (NSArray *)items { return [_stack copy]; }
- (void)setItems:(NSArray *)items { _stack = [items mutableCopy] ?: [NSMutableArray array]; [self setNeedsLayout]; }
- (void)setItems:(NSArray *)items animated:(BOOL)a { self.items = items; }
- (void)pushNavigationItem:(UINavigationItem *)item animated:(BOOL)a {
    id<UINavigationBarDelegate> d = _delegate;
    if ([d respondsToSelector:@selector(navigationBar:shouldPushItem:)] && ![d navigationBar:self shouldPushItem:item]) return;
    [_stack addObject:item]; [self setNeedsLayout];
    if ([d respondsToSelector:@selector(navigationBar:didPushItem:)]) [d navigationBar:self didPushItem:item];
}
- (UINavigationItem *)popNavigationItemAnimated:(BOOL)a {
    UINavigationItem *i = _stack.lastObject;
    id<UINavigationBarDelegate> d = _delegate;
    if (i && [d respondsToSelector:@selector(navigationBar:shouldPopItem:)] && ![d navigationBar:self shouldPopItem:i]) return nil;
    if (i) [_stack removeLastObject];
    [self setNeedsLayout];
    if (i && [d respondsToSelector:@selector(navigationBar:didPopItem:)]) [d navigationBar:self didPopItem:i];
    return i;
}
/* the appearance in effect: the top item's, else the bar's; at the scroll edge the scroll-edge one (else the standard
   one made transparent); in compact height (iPhone landscape) the compact ones first */
- (UINavigationBarAppearance *)_isim_appearance {
    UINavigationBarAppearance *a = [self _isim_itemAppearance];
    UIImage *bg = [self _isim_legacyBackgroundImage];
    if (!bg) return a;
    UINavigationBarAppearance *o = [a copy];
    o.backgroundEffect = nil; o.backgroundColor = nil; o.backgroundImage = tiled(bg); o.backgroundImageContentMode = UIViewContentModeScaleToFill;
    return o;
}
- (UINavigationBarAppearance *)_isim_itemAppearance {
    UINavigationItem *it = self.topItem;
    BOOL compact = self.traitCollection.verticalSizeClass == UIUserInterfaceSizeClassCompact;
    BOOL edge = !self._isim_scrolledEdge && self._isim_back != nil;      /* (a standalone bar has no scroll edge: standard) */
    UINavigationBarAppearance *standard = (compact ? (it.compactAppearance ?: _compactAppearance) : nil) ?: it.standardAppearance ?: _standardAppearance;
    if (!edge) return standard;
    UINavigationBarAppearance *e = (compact ? (it.compactScrollEdgeAppearance ?: _compactScrollEdgeAppearance) : nil) ?: it.scrollEdgeAppearance ?: _scrollEdgeAppearance;
    if (e) return e;
    UINavigationBarAppearance *t = [standard copy];
    [t configureWithTransparentBackground];
    return t;
}
/* the legacy black style: the bar takes the dark style (white title and items over a dark material) */
- (void)setBarStyle:(UIBarStyle)st { _barStyle = st; self.overrideUserInterfaceStyle = st == UIBarStyleDefault ? UIUserInterfaceStyleUnspecified : UIUserInterfaceStyleDark; [self setNeedsLayout]; }
- (void)setPrefersLargeTitles:(BOOL)p { _prefersLargeTitles = p; [self setNeedsLayout]; [self.superview setNeedsLayout]; }
/* large titles: Always/Never on the item, Automatic inherits from the item below (the root follows prefersLargeTitles) */
- (BOOL)_isim_topIsLarge {
    BOOL large = _prefersLargeTitles;
    for (UINavigationItem *i in _stack) {
        if (i.largeTitleDisplayMode == UINavigationItemLargeTitleDisplayModeAlways) large = _prefersLargeTitles || YES;
        else if (i.largeTitleDisplayMode == UINavigationItemLargeTitleDisplayModeNever || i.largeTitleDisplayMode == UINavigationItemLargeTitleDisplayModeInline) large = NO;
        if (!_prefersLargeTitles && i.largeTitleDisplayMode != UINavigationItemLargeTitleDisplayModeAlways) large = NO;
    }
    return large;
}
/* the large title band below the bar row: 52 pt, 20 more for a subtitle under the large title (iOS 26) */
- (CGFloat)_isim_largeHeight { return 52 + ([self.topItem _isim_hasLargeSubtitle] ? 20 : 0); }
- (CGSize)sizeThatFits:(CGSize)s { return CGSizeMake(s.width, 44); }
/* trailing items. When they do not fit, groups with a representative item collapse into it first (leading-most group
   first; a representative without an action or menu of its own opens a menu of the group's items); iOS 27: the items
   that still do not fit move to an overflow menu (ellipsis), lowest visibilityPriority first (then the leading-most),
   and the overflow button goes at the trailing edge */
- (NSArray<UIView *> *)_isim_placeRightItems:(NSArray<UIBarButtonItem *> *)items x:(CGFloat)x y:(CGFloat)y limit:(CGFloat)limit {
    NSMutableArray<UIBarButtonItem *> *kept = [items mutableCopy], *overflowed = [NSMutableArray array];
    NSMutableArray<UIBarButtonItemGroup *> *collapsed = [NSMutableArray array];
    NSMutableSet *wasShowing = [NSMutableSet set];
    for (UIBarButtonItem *it in items) {
        UIBarButtonItemGroup *g = it.buttonGroup;
        if (g.isDisplayingRepresentativeItem) [wasShowing addObject:g];
        [g _isim_setDisplayingRepresentative:NO];
    }
    for (;;) {
        NSMutableArray *list = [NSMutableArray array];
        NSMutableSet *placedGroups = [NSMutableSet set];
        for (UIBarButtonItem *it in kept) {                      /* a collapsed group: its representative, where its items were */
            UIBarButtonItemGroup *g = it.buttonGroup;
            if (![collapsed containsObject:g]) { [list addObject:it]; continue; }
            if ([placedGroups containsObject:g]) continue;
            [placedGroups addObject:g];
            [list addObject:[self _isim_representativeFor:g]];
        }
        if (overflowed.count) [list insertObject:[self _isim_overflowItemFor:overflowed] atIndex:0];     /* trailingmost */
        NSUInteger before = self.subviews.count;
        NSArray *views = place_items(self, list, x, y, 44, YES, limit);
        NSUInteger shown = 0; for (UIBarButtonItem *it in list) if (!it.hidden && ![it _isim_isFlexible] && ![it _isim_isFixed]) shown++;
        NSUInteger placed = 0; for (UIView *v in views) if (![v isKindOfClass:[__IsimBarGlass class]]) placed++;
        if (placed >= shown) return views;
        /* a group with a representative item that is not collapsed yet: the leading-most (kept runs trailing to leading) */
        UIBarButtonItemGroup *next = nil;
        for (UIBarButtonItem *it in kept.reverseObjectEnumerator) {
            UIBarButtonItemGroup *g = it.buttonGroup;
            if (g.representativeItem && !g.hidden && ![collapsed containsObject:g]) { next = g; break; }
        }
        if (!next && isim_ui_os_major() < 27) return views;
        for (UIView *v in views) [v removeFromSuperview];
        while (self.subviews.count > before) [self.subviews.lastObject removeFromSuperview];
        if (next) {
            [collapsed addObject:next]; [next _isim_setDisplayingRepresentative:YES];
            if (![wasShowing containsObject:next]) NSLog(@"isim: bar button group collapsed into its representative item (%lu items)", (unsigned long)next.barButtonItems.count);
            continue;
        }
        NSInteger low = -1;
        for (NSUInteger i = 0; i < kept.count; i++) {
            UIBarButtonItem *it = kept[i];
            if (it.hidden || [it _isim_isFlexible] || [it _isim_isFixed]) continue;
            if (low < 0 || it.visibilityPriority < kept[(NSUInteger)low].visibilityPriority) low = (NSInteger)i;
        }
        if (low < 0) return place_items(self, list, x, y, 44, YES, limit);
        [overflowed insertObject:kept[(NSUInteger)low] atIndex:0];
        [kept removeObjectAtIndex:(NSUInteger)low];
    }
}
/* the item a collapsed group shows: its representative item, given a menu of the group's items when it has no
   action or menu of its own */
- (UIBarButtonItem *)_isim_representativeFor:(UIBarButtonItemGroup *)g {
    UIBarButtonItem *rep = g.representativeItem;
    if (rep.menu || rep.primaryAction || rep.action) return rep;
    UIMenu *m = [UIMenu menuWithChildren:[self _isim_menuElementsFor:g.barButtonItems]];
    UIBarButtonItem *o = rep.image ? [[UIBarButtonItem alloc] initWithImage:rep.image menu:m] : [[UIBarButtonItem alloc] initWithTitle:rep.title ?: @"" menu:m];
    o.accessibilityIdentifier = rep.accessibilityIdentifier ?: @"nav-group-representative"; o.accessibilityLabel = rep.accessibilityLabel ?: rep.title;
    o.enabled = rep.enabled; o.tintColor = rep.tintColor;
    return o;
}
/* the menu elements of bar items (an overflow menu, a collapsed group's representative) */
- (NSArray<UIMenuElement *> *)_isim_menuElementsFor:(NSArray<UIBarButtonItem *> *)items {
    NSMutableArray *els = [NSMutableArray array];
    __weak UINavigationBar *ws = self;
    for (UIBarButtonItem *it in items) {
        NSString *t = @"";                                       /* the first non-empty name */
        for (NSString *c in @[it.title ?: @"", it.primaryAction.title ?: @"", it.accessibilityLabel ?: @"", it.accessibilityIdentifier ?: @""]) if (c.length) { t = c; break; }
        UIImage *img = it.image ?: it.primaryAction.image;
        if (it.menuRepresentation) { [els addObject:it.menuRepresentation]; continue; }        /* iOS 16: the item's own element */
        if (it.menu && !it.primaryAction && !it.action) { [els addObject:[UIMenu menuWithTitle:t image:img identifier:nil options:0 children:it.menu.children]]; continue; }
        UIAction *a = [UIAction actionWithTitle:t image:img identifier:nil handler:^(UIAction *x) { [it _isim_performFrom:ws]; }];
        if (!it.enabled) a.attributes = UIMenuElementAttributesDisabled;
        [els addObject:a];
    }
    return els;
}
- (UIBarButtonItem *)_isim_overflowItemFor:(NSArray<UIBarButtonItem *> *)items {
    NSArray *els = [self _isim_menuElementsFor:items];
    UIDeferredMenuElement *extra = self.topItem.additionalOverflowItems;
    if (extra) els = [els arrayByAddingObject:extra];
    UIBarButtonItem *o = [[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:isim_ui_glass() ? @"ellipsis" : @"ellipsis.circle"] menu:[UIMenu menuWithChildren:els]];
    o.accessibilityIdentifier = @"nav-overflow"; o.accessibilityLabel = @"More";
    if (self.topItem) objc_setAssociatedObject(self.topItem, &kOverflowSource, o, OBJC_ASSOCIATION_RETAIN_NONATOMIC);   /* overflowPresentationSource */
    return o;
}
/* iOS 26 subtitles: secondary label colour, 13 pt inline and 11 pt under a large title, unless the appearance says otherwise */
- (UIFont *)_isim_subtitleFont:(BOOL)large {
    UINavigationBarAppearance *ap = [self _isim_appearance];
    UIFont *f = (large ? ap.largeSubtitleTextAttributes : ap.subtitleTextAttributes)[NSFontAttributeName];
    return [f isKindOfClass:[UIFont class]] ? f : large && isim_ui_glass() ? [UIFont systemFontOfSize:11 weight:UIFontWeightMedium] : [UIFont systemFontOfSize:large ? 15 : 13];
}
- (UIColor *)_isim_subtitleColor:(BOOL)large {
    UINavigationBarAppearance *ap = [self _isim_appearance];
    UIColor *c = (large ? ap.largeSubtitleTextAttributes : ap.subtitleTextAttributes)[NSForegroundColorAttributeName];
    return [c isKindOfClass:[UIColor class]] ? c : UIColor.secondaryLabelColor;
}
/* a subtitle label (attributed text wins) or its custom view */
static void set_label_text(UILabel *l, NSString *plain, NSAttributedString *attributed) {   /* unchanged text: no relayout */
    if (attributed.length) { if (![l.attributedText isEqual:attributed]) l.attributedText = attributed; }
    else l.text = plain;
}
- (NSDictionary *)_isim_titleAttrs:(BOOL)large {
    UINavigationBarAppearance *ap = [self _isim_appearance];
    return large ? (ap.largeTitleTextAttributes.count ? ap.largeTitleTextAttributes : _largeTitleTextAttributes) : (ap.titleTextAttributes.count ? ap.titleTextAttributes : _titleTextAttributes);
}
- (UIColor *)_isim_titleColor:(BOOL)large {
    UIColor *c = [self _isim_titleAttrs:large][NSForegroundColorAttributeName];
    return [c isKindOfClass:[UIColor class]] ? c : UIColor.labelColor;
}
- (UIFont *)_isim_titleFont:(BOOL)large {
    UIFont *f = [self _isim_titleAttrs:large][NSFontAttributeName];
    return [f isKindOfClass:[UIFont class]] ? f : large ? [UIFont systemFontOfSize:34 weight:UIFontWeightBold] : [UIFont systemFontOfSize:17 weight:UIFontWeightSemibold];
}
/* Placing the bar's own buttons and setting its title fonts would otherwise
   dirty the bar on every pass. Custom views and explicit requests still relayout. */
static char kPlacingItems;
- (void)_isim_layoutForSubviewChange:(UIView *)child {
    if (objc_getAssociatedObject(self, &kPlacingItems) &&
        (child == _title || child == _subtitle || [child isKindOfClass:[__IsimBarButton class]] ||
         [child isKindOfClass:[__IsimBarGlass class]])) return;
    [super _isim_layoutForSubviewChange:child];
}
- (void)layoutSubviews {
    [super layoutSubviews];
    if (!_bg) return;                 /* SwiftUI owns the content */
    id previous = objc_getAssociatedObject(self, &kPlacingItems);
    objc_setAssociatedObject(self, &kPlacingItems, @YES, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    @try { [self _isim_placeBarItems]; }
    @finally { objc_setAssociatedObject(self, &kPlacingItems, previous, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
}
- (void)_isim_placeBarItems {
    CGFloat W = self.bounds.size.width, safeTop = self._isim_safeTop, extra = self._isim_largeExtra;
    BOOL large = [self _isim_topIsLarge];
    UINavigationItem *item = self.topItem, *prev = self.backItem;
    /* background: transparent at the scroll edge (iOS 15+), the standard appearance once content is under the bar */
    UINavigationBarAppearance *ap = [self _isim_appearance];
    if (_barTintColor && self._isim_scrolledEdge && !self.topItem.standardAppearance) { UINavigationBarAppearance *o = [ap copy]; o.backgroundColor = _barTintColor; ap = o; }
    _bg.frame = CGRectMake(0, -safeTop, W, self.bounds.size.height + safeTop); [_bg apply:ap]; [_bg setNeedsLayout];
    for (UIView *v in _itemViews) [v removeFromSuperview];
    [_itemViews removeAllObjects];
    CGFloat margin = (glass_phone_bar() ? W >= 414 : W > 400) ? 20 : 16, y = 0;
    /* back button or left items */
    CGFloat leftEnd = margin;
    BOOL showBack = prev && !item.hidesBackButton && (!item.leftBarButtonItems.count || item.leftItemsSupplementBackButton);
    _back.hidden = !showBack;
    if (showBack) {
        /* The previous item supplies the back title. The top item's backAction only replaces the tap. */
        NSString *custom = prev.backBarButtonItem.title;
        NSString *t = custom ?: prev.backButtonTitle ?: prev.title ?: @"Back";
        UINavigationItemBackButtonDisplayMode mode = prev.backButtonDisplayMode;
        if ((!custom && mode == UINavigationItemBackButtonDisplayModeGeneric) || isim_ui_measure(t, [UIFont systemFontOfSize:17], 1000, 1).width > W / 3) t = @"Back";
        if (mode == UINavigationItemBackButtonDisplayModeMinimal) t = @"";
        _back.accessibilityLabel = t.length ? t : @"Back";
        _back.semanticContentAttribute = self.semanticContentAttribute;
        _back.text = t; _back.tintColor = self.tintColor;
        _back.appearance = ap.backButtonAppearance; _back.indicator = ap.backIndicatorImage;
        CGSize bs = [_back sizeThatFits:CGSizeZero];
        _back.frame = CGRectMake(isim_ui_glass() ? margin : margin - 8 - 4, y, bs.width, 44); [_back setNeedsDisplay];
        leftEnd = CGRectGetMaxX(_back.frame) + 8;
    }
    NSArray *lv = place_items(self, item.leftBarButtonItems ?: @[], showBack ? leftEnd : margin, y, 44, NO, W / 2);
    for (UIView *v in lv) { leftEnd = fmax(leftEnd, CGRectGetMaxX(v.frame) + 8); }
    /* an integrated search (inline / iOS 26 integrated placements) in the bar row: a search button, or a field */
    int spot = search_spot(item, [self _isim_navigationController], self);
    NSArray *right = item.rightBarButtonItems ?: @[];
    UIBarButtonItemGroup *pinned = item.pinnedTrailingGroup;           /* iOS 26: at the trailing edge, after the trailing groups */
    if (pinned && !pinned.hidden) right = [pinned.barButtonItems.reverseObjectEnumerator.allObjects arrayByAddingObjectsFromArray:right];
    /* iOS 16 center groups: before the trailing items (browser / editor styles) or in the overflow menu (navigator) */
    NSArray<UIBarButtonItem *> *center = [item _isim_centerItems];
    BOOL navigator = item.style == UINavigationItemStyleNavigator;
    if ((center.count && navigator) || item.additionalOverflowItems)                  /* the additional items alone show it too */
        right = [@[[self _isim_overflowItemFor:navigator ? center : @[]]] arrayByAddingObjectsFromArray:right];
    if (center.count && !navigator) right = [right arrayByAddingObjectsFromArray:center.reverseObjectEnumerator.allObjects];
    if (spot == SEARCH_BUTTON) right = [@[[item _isim_searchButtonItem]] arrayByAddingObjectsFromArray:right];      /* trailingmost: the first item */
    NSArray *rv = [self _isim_placeRightItems:right x:W - margin y:y limit:W / 2];
    CGFloat rightStart = W - margin;
    for (UIView *v in rv) rightStart = fmin(rightStart, v.frame.origin.x - 8);
    [_itemViews addObjectsFromArray:lv]; [_itemViews addObjectsFromArray:rv];
    UISearchBar *field = spot == SEARCH_FIELD_TRAILING || spot == SEARCH_FIELD_CENTERED ? item.searchController.searchBar : nil;
    /* An active integrated field stays in this row. A field in separate search chrome belongs there. */
    if (field && (!item.searchController.active || field.superview == self)) {
        CGFloat fw = spot == SEARCH_FIELD_CENTERED ? fmin(360, W / 3) : fmin(260, (rightStart - leftEnd) / 2);
        CGFloat fx = spot == SEARCH_FIELD_CENTERED ? round((W - fw) / 2) : rightStart - fw;
        field._isim_integrated = YES; field._isim_inNavigationBar = YES;
        if (field.superview != self) [self addSubview:field];
        [UIView performWithoutAnimation:^{ field.frame = CGRectMake(fx, y + 4, fw, 36); field.alpha = 1; }];
        if (spot == SEARCH_FIELD_TRAILING) rightStart = fx - 8;
    } else if (spot == SEARCH_BUTTON && !item.searchController.active && item.searchController.searchBar.superview == self) {
        [item.searchController.searchBar removeFromSuperview];
    }
    /* inline title (centered), or the large title below the bar row */
    if (_titleViewHost != item.titleView) { [_titleViewHost removeFromSuperview]; _titleViewHost = nil; }
    if (_subtitleHost != item.subtitleView) [_subtitleHost removeFromSuperview];
    if (_largeSubHost != item.largeSubtitleView && _largeSubHost != item.subtitleView) [_largeSubHost removeFromSuperview];
    _subtitleHost = nil; _largeSubHost = nil; _subtitle.hidden = YES; _largeSub.hidden = YES;
    CGFloat side = fmax(leftEnd, W - rightStart);
    [self _isim_layoutTitleMenu:nil title:CGRectNull textWidth:0];
    if (item.titleView) {
        UIView *tv = item.titleView;
        CGFloat end = spot == SEARCH_FIELD_CENTERED && field.superview == self ? fmin(rightStart, CGRectGetMinX(field.frame) - 8) : rightStart;
        CGSize ts = [item _isim_titleViewSizeForWidth:fmax(0, end - leftEnd)];
        CGFloat x = fmax(leftEnd, fmin((W - ts.width) / 2, end - ts.width));
        tv.frame = CGRectMake(x, y + (44 - ts.height) / 2, ts.width, ts.height);
        /* Detaching the same view on every scroll tick resigns its first responder. */
        if (tv.superview != self) [self addSubview:tv];
        _titleViewHost = tv;
        _title.hidden = YES;
        [item.subtitleView removeFromSuperview];
    } else {
        _title.hidden = NO;
        _title.textColor = [self _isim_titleColor:NO]; _title.font = [self _isim_titleFont:NO];
        set_label_text(_title, item.title, item.attributedTitle);
        CGFloat tw = ceil(item.attributedTitle.length ? isim_ui_measure_attributed(item.attributedTitle, _title.font, _title.textColor, W, 1).width
                                                      : isim_ui_measure(item.title ?: @"", _title.font, W, 1).width);
        /* iOS 26: a subtitle makes the title a two-line stack (17 pt title over a 13 pt subtitle) centred in the row */
        BOOL sub = [item _isim_hasSubtitle];
        CGSize svs = CGSizeZero;
        if (sub && item.subtitleView) {
            UIView *sv = item.subtitleView;
            svs = CGSizeEqualToSize(sv.bounds.size, CGSizeZero) ? [sv sizeThatFits:CGSizeMake(W - 2 * side, 16)] : sv.bounds.size;
            tw = fmax(tw, svs.width);
        } else if (sub) {
            _subtitle.font = [self _isim_subtitleFont:NO]; _subtitle.textColor = [self _isim_subtitleColor:NO];
            set_label_text(_subtitle, item.subtitle, item.attributedSubtitle);
            tw = fmax(tw, ceil(item.attributedSubtitle.length ? isim_ui_measure_attributed(item.attributedSubtitle, _subtitle.font, _subtitle.textColor, W, 1).width
                                                              : isim_ui_measure(item.subtitle, _subtitle.font, W, 1).width));
        }
        /* centred in the bar when it fits between the items; otherwise in the space between them (like UIKit); with a
           centred search field the title is leading aligned */
        CGFloat x0 = side, x1 = W - side;
        _title.textAlignment = spot == SEARCH_FIELD_CENTERED ? NSTextAlignmentLeft : NSTextAlignmentCenter;
        if (spot == SEARCH_FIELD_CENTERED) { x0 = leftEnd; x1 = fmax(leftEnd, CGRectGetMinX(field.frame) - 8); }
        if (tw > x1 - x0) { CGFloat l = leftEnd, r = rightStart; x0 = fmax(l, fmin((W - tw) / 2, r - tw)); x1 = fmin(r, x0 + tw); }
        CGFloat tx = x0 + ap.titlePositionAdjustment.horizontal, ty = y + ap.titlePositionAdjustment.vertical + [self _isim_titleVerticalAdjustment];
        CGFloat alpha = large ? (extra < 6 ? 1 : 0) : 1;
        CGFloat space = fmax(0, x1 - x0), px = isim_ui_device()->scale;
        CGSize fit = sub || item.attributedTitle.length || _title.textAlignment != NSTextAlignmentCenter ? CGSizeZero : isim_ui_measure(item.title ?: @"", _title.font, W, 1);
        _title.frame = sub ? CGRectMake(tx, ty + 4, space, 20) : fit.width > 0 && fit.width < space ? CGRectMake(tx + floor((space - fit.width) / 2 * px + 1e-6) / px, ty, fit.width, 44)
                                                                                                     : CGRectMake(tx, ty, space, 44);
        if (!sub && fit.width > 0 && fit.width < space) {
            _title.textAlignment = NSTextAlignmentLeft;
            /* The inline label straddles the row centre. Keep the top and bottom on pixels,
               leaving the 44-point target for a title menu alone. */
            if (glass_phone_bar() && fit.height > 0 && fit.height < 44) {
                CGFloat inset = floor((44 - fit.height) / 2 * px + 1e-6) / px;
                _title.frame = CGRectInset(_title.frame, 0, inset);
            }
        }
        _title.alpha = alpha;
        [self _isim_layoutTitleMenu:item title:sub ? _title.frame : CGRectMake(tx, ty, space, 44) textWidth:fmin(tw, x1 - x0)];
        _subtitle.hidden = !sub || item.subtitleView;
        if (sub && item.subtitleView) {
            UIView *sv = item.subtitleView;
            sv.frame = CGRectMake(round(tx + (x1 - x0 - svs.width) / 2), ty + 24 + (16 - svs.height) / 2, svs.width, svs.height);
            sv.alpha = alpha;
            [self addSubview:sv]; _subtitleHost = sv;
        } else if (sub) { _subtitle.frame = CGRectMake(tx, ty + 24, fmax(0, x1 - x0), 16); _subtitle.alpha = alpha; }
    }
    /* the large title sits in the band below the bar row and slides up under it as content scrolls */
    _largeClip.hidden = !large || extra <= 0;
    if (large) {
        CGFloat L = [self _isim_largeHeight];
        CGFloat offset = glass_phone_bar() ? -2 : 0;
        _largeClip.frame = CGRectMake(0, y + nav_row_height(), W, extra);
        _large.textColor = [self _isim_titleColor:YES]; _large.font = [self _isim_titleFont:YES];
        if (item.largeTitle.length) set_label_text(_large, item.largeTitle, nil); else set_label_text(_large, item.title, item.attributedTitle);
        CGRect band = CGRectMake(margin, extra - L + offset, W - 2 * margin, glass_phone_bar() ? 52 : 50);
        if (glass_phone_bar()) {
            CGSize label = [_large sizeThatFits:CGSizeMake(CGFLOAT_MAX, band.size.height)];
            if (label.width > 0 && label.height > 0 && label.height <= band.size.height) {
                band.origin.y += isim_ui_centered(band.size.height, label.height);
                band.size = CGSizeMake(MIN(label.width, band.size.width), label.height);
            }
        }
        _large.frame = band;
        /* iOS 26: the large subtitle (else the subtitle) under the large title */
        if ([item _isim_hasLargeSubtitle]) {
            CGRect r = CGRectMake(margin, extra - L + 48 + offset, W - 2 * margin, 20);
            /* a subtitle view is shown in one place: under the large title while that shows, else in the bar row */
            BOOL ownLarge = item.largeSubtitle.length || item.largeAttributedSubtitle.length;
            UIView *lv = item.largeSubtitleView ?: (ownLarge || extra < 6 ? nil : item.subtitleView);
            if (lv) {
                CGSize ls = CGSizeEqualToSize(lv.bounds.size, CGSizeZero) ? [lv sizeThatFits:r.size] : lv.bounds.size;
                if (lv.superview != _largeClip) [lv removeFromSuperview];
                lv.frame = CGRectMake(r.origin.x, r.origin.y + (20 - ls.height) / 2, fmin(ls.width, r.size.width), ls.height);
                lv.alpha = 1;
                [_largeClip addSubview:lv]; _largeSubHost = lv;
            } else if (ownLarge || !item.subtitleView) {
                _largeSub.hidden = NO;
                _largeSub.font = [self _isim_subtitleFont:YES]; _largeSub.textColor = [self _isim_subtitleColor:YES];
                if (item.largeAttributedSubtitle.length || item.largeSubtitle.length) set_label_text(_largeSub, item.largeSubtitle, item.largeAttributedSubtitle);
                else set_label_text(_largeSub, item.subtitle, item.attributedSubtitle);
                _largeSub.frame = r;
            }
        }
    }
    if ([self _isim_isRTL]) {                          /* right to left: back and leading items on the right */
        if (showBack) _back.frame = isim_ui_mirror_rect(_back.frame, W);
        for (UIView *v in _itemViews) v.frame = isim_ui_mirror_rect(v.frame, W);
        if (field && field.superview == self) field.frame = isim_ui_mirror_rect(field.frame, W);
        if (_titleViewHost) _titleViewHost.frame = isim_ui_mirror_rect(_titleViewHost.frame, W);
        if (!_title.hidden) _title.frame = isim_ui_mirror_rect(_title.frame, W);
        if (!_subtitle.hidden) _subtitle.frame = isim_ui_mirror_rect(_subtitle.frame, W);
        /* A single subtitle view moves into the large title band while expanded. Mirror it once. */
        if (_subtitleHost && _subtitleHost != _largeSubHost) _subtitleHost.frame = isim_ui_mirror_rect(_subtitleHost.frame, W);
        if (_largeSubHost) _largeSubHost.frame = isim_ui_mirror_rect(_largeSubHost.frame, W);
        if (large && glass_phone_bar()) {               /* as wide as its text, from a whole pixel */
            CGRect r = _large.frame; r.size.width = MIN(r.size.width, [_large sizeThatFits:CGSizeMake(CGFLOAT_MAX, r.size.height)].width);
            _large.frame = isim_ui_mirror_rect(r, W);
        }
    }
    [self bringSubviewToFront:_back];
    [self _isim_placeSearchBarAtY:y + nav_row_height() + (large ? extra : 0) visible:self._isim_searchExtra];   /* UISearch.m */
}
@end

/* ================= UIToolbar ================= */
static char k_toolbar_edge;
@implementation UIToolbar (IsimEdge)
- (UIScrollView *)_isim_edgeScrollView { return objc_getAssociatedObject(self, &k_toolbar_edge); }
- (void)set_isim_edgeScrollView:(UIScrollView *)sv { objc_setAssociatedObject(self, &k_toolbar_edge, sv, OBJC_ASSOCIATION_ASSIGN); }
static char k_toolbar_lone;
- (BOOL)_isim_loneSearch { return [objc_getAssociatedObject(self, &k_toolbar_lone) boolValue]; }
- (void)set_isim_loneSearch:(BOOL)l {
    if (l == self._isim_loneSearch) return;
    objc_setAssociatedObject(self, &k_toolbar_lone, @(l), OBJC_ASSOCIATION_RETAIN_NONATOMIC); [self setNeedsLayout];
}
@end
/* legacy bar images (adapted): keyed by position (and metrics); an exact (position, metrics) image wins, then .any, then
   the default metrics' */
static NSNumber *bar_image_key(UIBarPosition p, UIBarMetrics m) { return @((long)p * 1000 + (long)m); }
@implementation UIToolbar { __IsimBarBackground *_bg; NSMutableArray<UIView *> *_views;
                            NSMutableDictionary<NSNumber *, UIImage *> *_bgImages, *_shadowImages; NSMutableSet<NSNumber *> *_fromAppearance; }
- (instancetype)initWithFrame:(CGRect)f {
    if ((self = [super initWithFrame:f])) {
        _views = [NSMutableArray array]; _translucent = YES;
        _bgImages = [NSMutableDictionary dictionary]; _shadowImages = [NSMutableDictionary dictionary]; _fromAppearance = [NSMutableSet set];
        _standardAppearance = [UIToolbarAppearance new];
        if (hosts_bar_content(self)) return self;
        _bg = [__IsimBarBackground new]; _bg.tag = 1; [self addSubview:_bg];
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(setNeedsLayout) name:BarItemChanged object:nil];
    }
    return self;
}
- (CGSize)sizeThatFits:(CGSize)s { return CGSizeMake(s.width, 44); }
- (void)setItems:(NSArray *)items { _items = [items copy]; [self setNeedsLayout]; }
- (void)setItems:(NSArray *)items animated:(BOOL)a { self.items = items; }
- (void)setDelegate:(id<UIToolbarDelegate>)d { _delegate = d; [self setNeedsLayout]; }
- (UIBarPosition)barPosition {
    id<UIToolbarDelegate> d = _delegate;
    return [d respondsToSelector:@selector(positionForBar:)] ? [d positionForBar:self] : UIBarPositionBottom;
}
static void set_bar_image(UIToolbar *t, NSMutableDictionary *dict, NSNumber *k, UIImage *i, NSMutableSet *fromAppearance) {
    if (i) dict[k] = i; else [dict removeObjectForKey:k];
    [fromAppearance removeObject:@([k longValue] + (dict == t->_shadowImages ? 100000 : 0))];
    [t setNeedsLayout]; isim_ui_set_needs_layout();
}
- (void)setBackgroundImage:(UIImage *)i forToolbarPosition:(UIBarPosition)p barMetrics:(UIBarMetrics)m { set_bar_image(self, _bgImages, bar_image_key(p, m), i, _fromAppearance); }
- (UIImage *)backgroundImageForToolbarPosition:(UIBarPosition)p barMetrics:(UIBarMetrics)m { return _bgImages[bar_image_key(p, m)]; }
- (void)setShadowImage:(UIImage *)i forToolbarPosition:(UIBarPosition)p { set_bar_image(self, _shadowImages, bar_image_key(p, 0), i, _fromAppearance); }
- (UIImage *)shadowImageForToolbarPosition:(UIBarPosition)p { return _shadowImages[bar_image_key(p, 0)]; }
/* UIAppearance (UIAppearance.m): a proxy's images go to a toolbar that has none of its own for that key */
- (void)_isim_appearanceCopyTo:(UIToolbar *)t {
    for (int shadow = 0; shadow < 2; shadow++) {
        NSDictionary *mine = shadow ? _shadowImages : _bgImages; NSMutableDictionary *theirs = shadow ? t->_shadowImages : t->_bgImages;
        for (NSNumber *k in mine) {
            NSNumber *tag = @(k.longValue + (shadow ? 100000 : 0));
            if (theirs[k] && ![t->_fromAppearance containsObject:tag]) continue;     /* the toolbar's own image wins */
            theirs[k] = mine[k]; [t->_fromAppearance addObject:tag];
        }
    }
    [t setNeedsLayout];
}
/* like UIKit, a bar image that is not resizable is tiled (an empty one draws nothing) */
static UIImage *tiled(UIImage *i) {   /* (declared above) */
    if (!i || i.resizingMode == UIImageResizingModeStretch || !UIEdgeInsetsEqualToEdgeInsets(i.capInsets, UIEdgeInsetsZero) || i.size.width <= 0 || i.size.height <= 0) return i;
    return [i resizableImageWithCapInsets:UIEdgeInsetsZero resizingMode:UIImageResizingModeTile];
}
/* the background: a legacy background image replaces the appearance's (blur, colour, bar tint) */
- (UIToolbarAppearance *)_isim_effectiveAppearance {
    UIBarPosition p = self.barPosition;
    UIBarMetrics m = self.traitCollection.verticalSizeClass == UIUserInterfaceSizeClassCompact ? UIBarMetricsCompact : UIBarMetricsDefault;
    UIImage *bg = nil;
    for (int i = 0; i < 4 && !bg; i++) bg = _bgImages[bar_image_key(i & 1 ? UIBarPositionAny : p, i < 2 ? m : UIBarMetricsDefault)];
    if (!bg) {
        if (!_barTintColor) return _standardAppearance;
        UIToolbarAppearance *o = [_standardAppearance copy]; o.backgroundColor = _barTintColor;
        return o;
    }
    UIToolbarAppearance *o = [_standardAppearance copy];
    o.backgroundEffect = nil; o.backgroundColor = nil; o.backgroundImage = tiled(bg); o.backgroundImageContentMode = UIViewContentModeScaleToFill;
    UIImage *shadow = _shadowImages[bar_image_key(p, 0)] ?: _shadowImages[bar_image_key(UIBarPositionAny, 0)];
    if (shadow) { o.shadowImage = tiled(shadow); if (!o.shadowColor) o.shadowColor = UIColor.separatorColor; }
    return o;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    if (!_bg) return;                 /* SwiftUI owns the content */
    _bg.frame = self.bounds; [_bg apply:[self _isim_effectiveAppearance]];
    for (UIView *v in _views) if (v.superview == self) [v removeFromSuperview];   /* (a search bar may have moved on) */
    [_views removeAllObjects];
    /* fixed widths and buttons first, then flexible spaces share what is left */
    BOOL lone = self._isim_loneSearch;
    CGFloat W = self.bounds.size.width, margin = lone ? 28 : W > 400 ? 20 : 16, used = 0; NSUInteger flex = 0, n = 0, fills = 0;
    NSMutableArray *sizes = [NSMutableArray array];
    for (UIBarButtonItem *it in _items) {
        if (it.hidden) { [sizes addObject:@0]; continue; }
        if (it._isim_fillsWidth && it.customView) { fills++; n++; [_views addObject:it.customView]; [sizes addObject:@(-2)]; continue; }   /* a search field */
        if ([it _isim_isFlexible]) { flex++; [sizes addObject:@(-1)]; continue; }
        if ([it _isim_isFixed]) { used += it.width; [sizes addObject:@(it.width)]; continue; }
        UIView *v = it.customView ?: [__IsimBarButton buttonFor:it host:self];
        CGSize s = it.customView && !CGSizeEqualToSize(v.bounds.size, CGSizeZero) ? v.bounds.size : [v sizeThatFits:CGSizeMake(200, 44)];
        if (it.width > 0) s.width = it.width;
        v.bounds = CGRectMake(0, 0, s.width, s.height);
        [_views addObject:v]; [sizes addObject:@(s.width)]; used += s.width; n++;
    }
    /* a filling item (an integrated search field) takes the free width instead of the flexible spaces */
    BOOL spaced = !flex || fills;
    CGFloat gap = isim_ui_glass() ? 8 : 16, gaps = n > 1 && spaced ? gap * (n - 1) : 0, free = fmax(0, W - 2 * margin - used - gaps);
    /* iOS 26 (#107): like navigation bars, neighbouring items that share their background sit on one glass capsule;
       flexible and fixed spaces, prominent items, items that do not share and filling items close a group */
    BOOL glass = isim_ui_glass();
    NSMutableArray *group = [NSMutableArray array], *glassViews = [NSMutableArray array];
    CGFloat x = margin; NSUInteger vi = 0;
    for (NSUInteger i = 0; i < _items.count; i++) {
        UIBarButtonItem *it = _items[i]; double w = [sizes[i] doubleValue];
        if (it.hidden) continue;
        if (w == -1) { if (glass) close_glass_group(self, group, glassViews); if (!fills) x += free / flex; continue; }
        if ([it _isim_isFixed]) { if (glass) close_glass_group(self, group, glassViews); x += w; continue; }
        UIView *v = _views[vi++];
        BOOL prominent = it.style == UIBarButtonItemStyleDone || it.style == UIBarButtonItemStyleProminent;
        BOOL shares = glass && w != -2 && !prominent && it.sharesBackground && !it.hidesSharedBackground;
        if (glass && !shares) close_glass_group(self, group, glassViews);
        if (glass && group.count && spaced) x -= gap;                        /* grouped: no gap between the items */
        if (w == -2) { w = free / fills; v.frame = lone ? CGRectMake(x, 10, w, 48) : CGRectMake(x, 0, w, 44); }
        else v.frame = CGRectMake(x, (44 - v.bounds.size.height) / 2, w, v.bounds.size.height);
        [self addSubview:v];
        if ([v isKindOfClass:[__IsimBarButton class]]) ((__IsimBarButton *)v).noGlass = glass && it.hidesSharedBackground;
        if (shares) [group addObject:v];
        x += w + (spaced ? gap : 0);
    }
    if (glass) close_glass_group(self, group, glassViews);
    [_views addObjectsFromArray:glassViews];
}
@end

/* ================= UITabBar(Item) ================= */
@implementation UITabBarItem { BOOL _isSystem; UITabBarSystemItem _system; }
- (instancetype)init { return [super init]; }
- (instancetype)initWithTitle:(NSString *)t image:(UIImage *)i tag:(NSInteger)tag { if ((self = [self init])) { self.title = t; self.image = i; self.tag = tag; } return self; }
- (instancetype)initWithTitle:(NSString *)t image:(UIImage *)i selectedImage:(UIImage *)s { if ((self = [self init])) { self.title = t; self.image = i; _selectedImage = s; } return self; }
- (instancetype)initWithTabBarSystemItem:(UITabBarSystemItem)item tag:(NSInteger)tag {
    static NSString *const names[][2] = { { @"More", @"ellipsis" }, { @"Favorites", @"star.fill" }, { @"Featured", @"star" }, { @"Top Rated", @"star" },
        { @"Recents", @"clock" }, { @"Contacts", @"person.crop.circle" }, { @"History", @"clock" }, { @"Bookmarks", @"book" }, { @"Search", @"magnifyingglass" },
        { @"Downloads", @"arrow.down.circle" }, { @"Most Recent", @"clock" }, { @"Most Viewed", @"list.number" } };
    if ((self = [self init])) {
        _isSystem = YES; _system = item; self.tag = tag;
        if ((NSUInteger)item < sizeof names / sizeof *names) { self.title = names[item][0]; self.image = [UIImage systemImageNamed:names[item][1]]; }
    }
    return self;
}
- (void)setBadgeValue:(NSString *)b { _badgeValue = [b copy]; bar_item_changed(self); }
- (void)setSelectedImage:(UIImage *)i { _selectedImage = i; bar_item_changed(self); }
@end

@interface __IsimTabButton : UIControl
@property (nonatomic, strong) UITabBarItem *item;
@property (nonatomic) BOOL on, compact;       /* compact: the minimized bar's selected tab (icon only, centred) */
@property (nonatomic) BOOL prominent;         /* iOS 27: the prominent tab on its own circle */
@property (nonatomic) BOOL lifted;            /* held under the bar's lens, which shows the press instead of dimming */
@property (nonatomic) int mode;                /* tabbar_mode() */
@property (nonatomic, strong) UIColor *onColor, *offColor;
@property (nonatomic, strong) UITabBarItemAppearance *itemAppearance;    /* the bar appearance's for this layout */
@property (nonatomic, strong) UIImage *indicatorImage;                   /* classic bar: behind the selected tab */
@property (nonatomic, strong) UIColor *indicatorTint;
@end
@interface UIBarItem (IsimAttrs)
- (NSDictionary *)_isim_attrs:(UIControlState)s;
@end
@interface UITabBar (IsimLens)
- (void)_isim_updateLens:(BOOL)animated;
@end
@implementation __IsimTabButton
/* VoiceOver visits the control. Read the item's overrides at focus time. */
- (NSString *)accessibilityLabel { return self.item.accessibilityLabel ?: self.item.title; }
- (NSString *)accessibilityValue { return self.item.accessibilityValue ?: self.item.badgeValue; }
- (NSString *)accessibilityHint { return self.item.accessibilityHint; }
- (UIAccessibilityTraits)accessibilityTraits {
    return self.item.accessibilityTraits | UIAccessibilityTraitButton | (self.on ? UIAccessibilityTraitSelected : 0);
}
- (void)setHighlighted:(BOOL)h { [super setHighlighted:h]; [(UITabBar *)self.superview _isim_updateLens:YES]; }
/* the item appearance's state: disabled, selected or normal */
- (UITabBarItemStateAppearance *)_st {
    UITabBarItemAppearance *a = self.itemAppearance;
    return !a ? nil : !self.item.enabled ? a.disabled : self.on ? a.selected : a.normal;
}
- (UIFont *)_f:(UIFont *)def {
    UIFont *f = [self.item _isim_attrs:self.on ? UIControlStateSelected : UIControlStateNormal][NSFontAttributeName] ?: [self _st].titleTextAttributes[NSFontAttributeName];
    return [f isKindOfClass:[UIFont class]] ? f : def;
}
- (UIColor *)_c:(UIColor *)def {
    UIColor *c = [self.item _isim_attrs:self.on ? UIControlStateSelected : UIControlStateNormal][NSForegroundColorAttributeName] ?: [self _st].titleTextAttributes[NSForegroundColorAttributeName];
    return [c isKindOfClass:[UIColor class]] ? c : def;
}
- (UIColor *)_icon:(UIColor *)def { return [self _st].iconColor ?: def; }
- (CGRect)_title:(CGRect)r { UIOffset o = [self _st].titlePositionAdjustment; return CGRectOffset(r, o.horizontal, o.vertical); }
/* the badge at the icon's top trailing corner: the appearance's colours and offsets, the item's badge colour and text
   attributes */
- (void)_isim_drawBadgeAtY:(double)y x:(double)left {
    NSString *b = self.item.badgeValue;
    if (!b) return;
    UITabBarItemStateAppearance *st = [self _st];
    NSDictionary *ta = [self.item badgeTextAttributesForState:self.on ? UIControlStateSelected : UIControlStateNormal] ?: st.badgeTextAttributes;
    UIFont *bf = [ta[NSFontAttributeName] isKindOfClass:[UIFont class]] ? ta[NSFontAttributeName] : (self.mode == 1 ? [UIFont systemFontOfSize:12 weight:UIFontWeightMedium] : [UIFont systemFontOfSize:13]);
    UIColor *tc = [ta[NSForegroundColorAttributeName] isKindOfClass:[UIColor class]] ? ta[NSForegroundColorAttributeName] : UIColor.whiteColor;
    CGFloat px = MAX(1, self.traitCollection.displayScale);
    double bh = self.mode == 1 ? ceil(bf.lineHeight * px) / px + 4 : 18;
    double bw = fmax(bh, isim_ui_measure(b, bf, 100, 1).width + 10);
    double bx = left + st.badgePositionAdjustment.horizontal;
    y += st.badgePositionAdjustment.vertical;
    if (self.mode == 1) {
        bx = round((self.frame.origin.x + bx) * px) / px - self.frame.origin.x;
        bw = round(bw * px) / px;
    }
    double rgba[4]; isim_ui_rgba(st.badgeBackgroundColor ?: self.item.badgeColor ?: UIColor.systemRedColor, rgba);
    isim_gfx_fill_rounded(bx, y, bw, bh, bh / 2, rgba);
    if (b.length) isim_ui_draw_text(b, bf, tc, CGRectMake(bx + st.badgeTitlePositionAdjustment.horizontal, y + 1 + st.badgeTitlePositionAdjustment.vertical, bw, 16), NSTextAlignmentCenter, 1, 1);
}
- (void)_isim_drawContent {
    CGSize s = self.bounds.size; UIColor *c = self.on ? self.onColor : self.offColor; double a = self.highlighted && !self.lifted ? 0.5 : 1;
    UIImage *img = self.on && self.item.selectedImage ? self.item.selectedImage : self.item.image;
    if (self.mode >= 2) {                     /* iPad top tab bar: titles in a capsule, the selected one on a pill */
        if (self.on) {
            if (self.mode == 3) isim_ui_draw_glass(CGRectMake(0, 0, s.width, s.height), s.height / 2, nil, 4 | 8);
            else { double p[4]; isim_ui_rgba(isim_ui_style() == UIUserInterfaceStyleDark ? [UIColor colorWithWhite:0.36 alpha:1] : UIColor.whiteColor, p); isim_gfx_fill_rounded(0, 0, s.width, s.height, s.height / 2, p); }
        }
        UIFont *f = [self _f:[UIFont systemFontOfSize:15 weight:self.on ? UIFontWeightSemibold : UIFontWeightMedium]];
        CGSize ts = isim_ui_measure(self.item.title ?: @"", f, s.width - 8, 1);
        isim_ui_draw_text(self.item.title ?: @"", f, [self _c:self.on ? self.onColor : UIColor.labelColor], [self _title:CGRectMake(4, (s.height - ts.height) / 2, s.width - 8, ts.height)], NSTextAlignmentCenter, 1, a);
        return;
    }
    if (self.mode == 1) {                     /* iOS 26 floating tab bar: the selected tab sits on a lighter pill */
        BOOL dark = isim_ui_style() == UIUserInterfaceStyleDark;
        if (self.tintAdjustmentMode == UIViewTintAdjustmentModeDimmed) {
            c = self.on ? UIColor.labelColor : self.offColor;
            a *= self.on ? (dark ? .32 : .21) : .8;
        } else if (!self.item.enabled) a *= .4;
        if (img.symbolImage) {                /* large 18 pt symbols at their own size, unless the image says otherwise */
            UIImageSymbolConfiguration *own = img.symbolConfiguration, *bar = [UIImageSymbolConfiguration configurationWithPointSize:18 weight:UIImageSymbolWeightMedium scale:UIImageSymbolScaleLarge];
            img = [img imageByApplyingSymbolConfiguration:own ? [bar configurationByApplyingConfiguration:own] : bar];
        }
        double badgeX = s.width / 2 + 8 + 1. / 3;
        if (img) {
            CGSize i = img.size;
            double k = img.symbolImage ? 1 : (self.compact ? 24 : 28) / fmax(1, fmax(i.width, i.height));
            double up = self.compact ? s.height / 2 - i.height * k / 2 : 20 - (img.symbolImage ? img._isim_middle : i.height * k / 2 + 1. / 3);       /* a symbol's line of text is centred, not its picture */
            CGFloat px = fmax(1, self.traitCollection.displayScale);
            CGFloat left = round((s.width - i.width * k) / 2 * px) / px;
            badgeX = MAX(badgeX, left + i.width * k - 5);
            [img _isim_drawInRect:CGRectMake(left, floor(up * px + .51) / px, i.width * k, i.height * k) tint:[self _icon:c] alpha:a];
        }
        if (!self.compact) {
            UIFont *f = [self _f:[UIFont systemFontOfSize:10 weight:self.on ? UIFontWeightSemibold : UIFontWeightMedium]];
            NSString *title = self.item.title ?: @"";
            CGRect r = CGRectMake(2, 35, s.width - 4, 12);
            CGFloat px = fmax(1, self.traitCollection.displayScale), fit = ceil([title sizeWithAttributes:@{ NSFontAttributeName: f }].width * px - .01) / px;
            if (fit > 0 && fit <= r.size.width) r = CGRectMake(round((s.width - fit) / 2 * px) / px, 35, fit, 12);      /* as wide as its text, from a whole pixel of the tab */
            isim_ui_draw_text(title, f, [self _c:c], [self _title:r], NSTextAlignmentCenter, 1, a);
        }
        [self _isim_drawBadgeAtY:2 x:badgeX];
        return;
    }
    if (self.on && self.indicatorImage) [self.indicatorImage _isim_drawInRect:CGRectMake(0, 0, s.width, 49) tint:self.indicatorTint alpha:1];
    if (img) {
        CGSize i = img.size; double k = 24 / fmax(1, fmax(i.width, i.height));
        [img _isim_drawInRect:CGRectMake((s.width - i.width * k) / 2, 7 + (25 - i.height * k) / 2, i.width * k, i.height * k) tint:[self _icon:c] alpha:a];
    }
    UIFont *f = [self _f:[UIFont systemFontOfSize:10 weight:UIFontWeightMedium]];
    isim_ui_draw_text(self.item.title ?: @"", f, [self _c:c], [self _title:CGRectMake(2, 34, s.width - 4, 13)], NSTextAlignmentCenter, 1, a);
    [self _isim_drawBadgeAtY:3 x:s.width / 2 + 6];
}
@end

@interface UITabBar ()
@property (nonatomic, weak) UITabBarItem *_isim_prominentItem;   /* iOS 27: on its own glass circle at the trailing end */
@property (nonatomic) BOOL _isim_minimized;              /* iOS 26 tabBarMinimizeBehavior: only the selected tab, on a circle */
@property (nonatomic) BOOL _isim_hasAccessory;           /* a full-width accessory also keeps the bar wide */
@property (nonatomic, copy) void (^_isim_expand)(void);  /* tapping the minimized bar's tab expands it */
@end
@interface UITabBar (IsimItemLayout)
- (UITabBarItemAppearance *)_isim_itemAppearance:(int)mode;
- (UIImage *)_isim_indicatorImage;
- (BOOL)_isim_centered;
- (CGRect)_isim_centeredFrame:(NSUInteger)i of:(NSUInteger)n;
@end
/* How far the selected tab's pill reaches past the tab on either side. From four tabs on it ends 13.4 points before the
   widest title it could meet next to it, but is never narrower than that title and 41 1/3 points, and two neighbours' pills share
   20 points at most: the room of the ends of the bar. Measured with four and five tabs, short and long titles and two
   widths of bar. A compact group of up to three tabs uses a separate inset, as in SwiftUI. */
static CGFloat tab_overhang(CGFloat width, NSUInteger count, CGFloat title) {
    if (count < 2) return 10;
    CGFloat n = count, pill = count < 4 ? (width - 41.1) / (n - 1 / 3.) : 0;
    if (count < 4) return MAX(1, MIN(10, (width - n * pill) / 2));
    pill = MAX((2 * width - (n - 1) * (title + 26.75)) / (n + 1), title + 124 / 3.);
    return MAX(1, MIN(10, (n * pill - width) / (n - 1) / 2));
}
/* A hosted search field depends on the bar's visibility even when its own
   bounds and additional safe area stay unchanged inside a navigation controller. */
static void tab_content_needs_layout(UIViewController *vc) {
    if (!vc.viewIfLoaded) return;
    [vc.viewIfLoaded setNeedsLayout];
    for (UIViewController *child in vc.childViewControllers) tab_content_needs_layout(child);
}
@implementation UITabBar {
    CGFloat _overhang, _compactWidth;
    __IsimBarBackground *_bg;
    NSMutableArray<__IsimTabButton *> *_buttons;
    UIPanGestureRecognizer *_scrub;
    __weak __IsimTabButton *_trackingTab, *_scrubButton;
    __weak UITabBarItem *_scrubOrigin;
    UIView *_lens;                  /* never in a window: its frame and alpha animate the held selection's lens and lift */
    BOOL _sliding, _overTab; CGFloat _slideX, _drawnLift;
}
- (void)setHidden:(BOOL)hidden {
    if (self.hidden == hidden) return;
    [super setHidden:hidden];
    UITabBarController *tabs = (UITabBarController *)[self.superview _isim_viewController];
    if ([tabs isKindOfClass:[UITabBarController class]] && tabs.tabBar == self) tab_content_needs_layout(tabs);
}
- (void)tintColorDidChange { [super tintColorDidChange]; [self setNeedsLayout]; }
- (instancetype)initWithFrame:(CGRect)f {
    if ((self = [super initWithFrame:f])) {
        _buttons = [NSMutableArray array]; _translucent = YES;
        _standardAppearance = [UITabBarAppearance new];
        if (hosts_bar_content(self)) return self;
        _bg = [__IsimBarBackground new]; _bg.tag = 1; [self addSubview:_bg];
        self.accessibilityIdentifier = @"tab-bar";
        if (tabbar_mode() == 1) {
            _scrub = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(_isim_scrub:)];
            _scrub.maximumNumberOfTouches = 1;
            [self addGestureRecognizer:_scrub];
        }
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(setNeedsLayout) name:BarItemChanged object:nil];
    }
    return self;
}
- (CGSize)sizeThatFits:(CGSize)s { return CGSizeMake(s.width, 49); }
- (void)setItems:(NSArray *)items {
    /* A button reused at the same index must not pass its press to a different item. */
    for (NSUInteger i = 0; i < _buttons.count; i++) {
        __IsimTabButton *b = _buttons[i];
        if (b.tracking && (i >= items.count || b.item != items[i])) [b touchesCancelled:[NSSet set] withEvent:nil];
    }
    _items = [items copy];
    if (![_items containsObject:_selectedItem]) _selectedItem = _items.firstObject;
    [self setNeedsLayout];
}
- (void)setItems:(NSArray *)items animated:(BOOL)a { self.items = items; }
- (void)setSelectedItem:(UITabBarItem *)i { _selectedItem = i; [self setNeedsLayout]; isim_ui_set_needs_display(); }
- (void)layoutSubviews {
    [super layoutSubviews];
    if (!_bg) return;                 /* SwiftUI owns the content */
    _bg.frame = self.bounds; [_bg apply:_standardAppearance];
    if (_barTintColor) { UITabBarAppearance *o = [_standardAppearance copy]; o.backgroundColor = _barTintColor; [_bg apply:o]; }
    NSArray *items = _items.count > 5 ? [_items subarrayWithRange:NSMakeRange(0, 5)] : _items;   /* (the controller puts More fifth) */
    while (_buttons.count < items.count) {
        __IsimTabButton *b = [[__IsimTabButton alloc] initWithFrame:CGRectZero];
        [b addTarget:self action:@selector(_isim_tapped:) forControlEvents:UIControlEventTouchUpInside];
        [self addSubview:b]; [_buttons addObject:b];
    }
    while (_buttons.count > items.count) { [_buttons.lastObject removeFromSuperview]; [_buttons removeLastObject]; }
    int mode = tabbar_mode();
    _bg.hidden = mode != 0;
    BOOL mini = mode == 1 && self._isim_minimized;
    NSUInteger prominent = mode == 1 && self._isim_prominentItem ? [items indexOfObjectIdenticalTo:self._isim_prominentItem] : NSNotFound;
    NSUInteger regular = items.count - (prominent != NSNotFound ? 1 : 0);
    /* The phone bar has at most five visible items. Redistribute spare
       room from short titles, keeping a minimum 44 pt target if possible. */
    CGFloat widths[5], x, slack = 0, needed = 0, widest = 0;
    BOOL fit = mode == 1 && !mini && items.count > 1;
    BOOL compact = mode == 1 && !mini && !self._isim_hasAccessory && prominent == NSNotFound && items.count && items.count <= 3;
    _compactWidth = compact ? 16 : 0;
    UIFont *font = (fit || compact) ? [UIFont systemFontOfSize:10 weight:UIFontWeightSemibold] : nil;       /* a selected title's */
    for (NSUInteger i = 0; i < items.count; i++) {
        __IsimTabButton *b = _buttons[i];
        isim_ui_apply_bar_item_appearance(items[i], self);    /* UITabBarItem.appearance() */
        b.item = items[i]; b.on = items[i] == _selectedItem; b.mode = mode;
        b.itemAppearance = [self _isim_itemAppearance:mode]; b.indicatorImage = [self _isim_indicatorImage]; b.indicatorTint = _standardAppearance.selectionIndicatorTintColor;
        b.onColor = self.tintColor ?: UIColor.systemBlueColor;
        b.offColor = _unselectedItemTintColor ?: (mode == 1 ? isim_ui_glass_ink() : UIColor.systemGrayColor);
        if (b.tracking && !b.item.enabled) [b touchesCancelled:[NSSet set] withEvent:nil];
        if (b.enabled != b.item.enabled) b.enabled = b.item.enabled;
        widths[i] = 0;
        if ((fit || compact) && i != prominent) {
            UIFont *normal = b.itemAppearance.normal.titleTextAttributes[NSFontAttributeName] ?: font;
            UIFont *custom = [b.item _isim_attrs:UIControlStateNormal][NSFontAttributeName] ?: normal;
            CGFloat title = isim_ui_measure(b.item.title, [custom isKindOfClass:UIFont.class] ? custom : font, 0, 1).width;
            widths[i] = MAX(44, title + 64 / 3.);
            if (compact) _compactWidth += MAX(86, title + 32);
            widest = MAX(widest, widths[i] - 64 / 3.);
        }
    }
    /* The pill extends some points either side of each tab. Reserve room
       for it inside the end caps, except for a single circular button. */
    CGFloat px = fmax(1, self.traitCollection.displayScale);
    CGRect area = mode == 1 ? [self _isim_capsule] : self.bounds;
    _overhang = !fit ? 0 : compact ? 4 : round(tab_overhang(area.size.width - 8, regular, widest) * px) / px;
    if (mode) area = CGRectInset(area, 4 + _overhang, 4);
    CGFloat w = area.size.width / fmax(1, regular);
    if (fit && w > 44) for (NSUInteger i = 0; i < items.count; i++) if (i != prominent) {
        if (widths[i] - w < .5) widths[i] = MIN(widths[i], w);                    /* (so little is not made up for) */
        slack += MAX(0, w - widths[i]);
        needed += MAX(0, widths[i] - w);
    }
    x = area.origin.x;
    /* With room for all, a title that needs more gets it and the others share the rest equally. */
    CGFloat share = w;
    for (BOOL more = slack > 0 && needed > 0 && needed <= slack; more;) {
        CGFloat rest = area.size.width; NSUInteger others = 0;
        for (NSUInteger i = 0; i < items.count; i++) if (i != prominent) { if (widths[i] > share) rest -= widths[i]; else others++; }
        CGFloat next = rest / fmax(1, others);
        more = next < share - .001;
        if (more) share = next;
    }
    for (NSUInteger i = 0; i < items.count; i++) {
        __IsimTabButton *b = _buttons[i];
        b.prominent = i == prominent;
        b.compact = (mini && b.on) || b.prominent; b.hidden = mini && !b.on && !b.prominent;
        if (b.prominent) b.frame = CGRectInset([self _isim_prominentCircle], 4, 4);
        else if (mini) b.frame = b.on ? area : b.frame;
        else if (!mode && [self _isim_centered]) b.frame = [self _isim_centeredFrame:i of:items.count];
        else if (mode) {
            CGFloat width = w;
            if (slack > 0 && needed > slack) width = widths[i] < w ? widths[i] : w + slack / needed * (widths[i] - w);
            else if (slack > 0 && needed > 0) width = MAX(widths[i], share);
            b.frame = CGRectMake(x, area.origin.y, width, area.size.height);
            x += width;
        } else b.frame = CGRectMake(i * w, 0, w, 49);
        b.accessibilityIdentifier = [@"tab-" stringByAppendingString:((UITabBarItem *)items[i]).title ?: [@(i) stringValue]];
        [b setNeedsDisplay];
    }
    [self _isim_updateLens:YES];
}
/* iOS 26 iPhone: the bar floats as a capsule inset from the screen edges, above the home indicator */
- (CGRect)_isim_capsule {
    CGSize s = self.bounds.size; CGFloat inset = s.width > 600 ? (s.width - 560) / 2 : 21;
    CGFloat w = s.width - 2 * inset - (self._isim_prominentItem && [_items containsObject:self._isim_prominentItem] ? 62 + 8 : 0);
    /* One to three ordinary tabs form a centred capsule. Place the whole bar on pixels,
       so drawing, hit testing and the drag lens share a common origin. */
    if (!self._isim_minimized && _compactWidth > 0 && _compactWidth < w) {
        CGFloat px = MAX(1, self.traitCollection.displayScale);
        w = _compactWidth;
        inset = round((s.width - w) / 2 * px) / px;
    }
    return CGRectMake(inset, 0, self._isim_minimized ? 62 : w, 62);   /* minimized: a 62 pt circle */
}
/* iOS 27: the prominent tab's circle at the trailing end (it stays while the bar is minimized) */
- (CGRect)_isim_prominentCircle {
    CGSize s = self.bounds.size; CGFloat inset = s.width > 600 ? (s.width - 560) / 2 : 21;
    return CGRectMake(s.width - inset - 62, 0, 62, 62);
}
/* Include the end caps but exclude the transparent space around the bar.
   Use the actual (possibly unequal) button frames for both taps and drags. */
static BOOL inTabCapsule(CGRect c, CGPoint p) {
    CGFloat r = c.size.height / 2;
    CGFloat x = MAX(CGRectGetMinX(c) + r, MIN(p.x, CGRectGetMaxX(c) - r));
    return hypot(x - p.x, CGRectGetMidY(c) - p.y) <= r;
}
- (__IsimTabButton *)_isim_tabAt:(CGPoint)p {
    if (self._isim_minimized || tabbar_mode() != 1 || !inTabCapsule([self _isim_capsule], p)) return nil;
    __IsimTabButton *last = nil;
    for (__IsimTabButton *b in _buttons) {
        if (b.hidden || b.compact) continue;
        last = b;
        if (p.x < CGRectGetMaxX(b.frame)) return b;
    }
    return last;
}
- (UIView *)hitTest:(CGPoint)p withEvent:(UIEvent *)e {
    UIView *v = [super hitTest:p withEvent:e];
    if (!_bg || tabbar_mode() != 1 || (v != self && ![v isKindOfClass:[__IsimTabButton class]])) return v;
    BOOL role = self._isim_prominentItem && inTabCapsule([self _isim_prominentCircle], p);
    if (!role && !inTabCapsule([self _isim_capsule], p)) return nil;
    if (v != self) return v;
    if (!role && !self._isim_minimized) return [self _isim_tabAt:p] ?: v;
    for (__IsimTabButton *button in _buttons)
        if (!button.hidden && button.prominent == role) return button;
    return v;
}
- (BOOL)gestureRecognizerShouldBegin:(UIGestureRecognizer *)gesture {
    if (gesture != _scrub) return [super gestureRecognizerShouldBegin:gesture];
    CGPoint d = [_scrub translationInView:self];
    if (self.hidden || self._isim_minimized || fabs(d.x) <= fabs(d.y)) return NO;
    /* The button that got the press is still tracking until the pan begins. */
    for (__IsimTabButton *b in _buttons)
        if (b.tracking && !b.compact && !b.hidden && b.item == _selectedItem && b.item.enabled) {
            _scrubButton = b; _scrubOrigin = b.item;
            return YES;
        }
    return NO;
}
/* Preview the destination during a horizontal slide from the selection.
   Dispatch the ordinary tap only on release over another enabled item. */
- (void)_isim_scrub:(UIPanGestureRecognizer *)gesture {
    /* Buttons are reused by position. The original selection must still own the press. */
    __IsimTabButton *origin = _scrubButton;
    BOOL valid = origin.superview == self && !origin.hidden && !origin.compact && !self.hidden &&
                 _scrubOrigin.enabled && origin.item == _scrubOrigin && _selectedItem == _scrubOrigin;
    __IsimTabButton *b = valid ? [self _isim_tabAt:[gesture locationInView:self]] : nil;
    BOOL moving = valid && (gesture.state == UIGestureRecognizerStateBegan || gesture.state == UIGestureRecognizerStateChanged);
    if (!moving) { _scrubButton = nil; _scrubOrigin = nil; }
    BOOL follows = _sliding && _overTab && moving && b;      /* already under the finger: stay there */
    _trackingTab = moving && b.enabled ? b : nil;
    _sliding = moving; _overTab = b != nil; _slideX = [gesture locationInView:self].x;
    isim_ui_set_needs_display();
    if (gesture.state == UIGestureRecognizerStateEnded && b.enabled && !b.on) [self _isim_tapped:b];
    [self _isim_updateLens:!follows];
}
/* While a finger holds the selected tab, its pill lifts into a clear lens above the labels that follows the finger along
   the tabs. Off the bar, where a release selects nothing, and on release it returns to the selected tab. Reduce Motion
   keeps the flat pill. The spring is the segmented control's. */
- (void)_isim_updateLens:(BOOL)animated {
    /* The pan cancels the button's highlight just before its first action. Keep the lift in flight. */
    if (_scrub.state == UIGestureRecognizerStateBegan && !_sliding) return;
    __IsimTabButton *on = nil, *first = nil, *last = nil;
    for (__IsimTabButton *b in _buttons) {
        b.lifted = NO;
        if (b.hidden || b.compact) continue;
        if (!first) first = b;
        last = b;
        if (b.item == _selectedItem) on = b;
    }
    if (!on || tabbar_mode() != 1) { _lens.hidden = YES; return; }
    BOOL lift = (_sliding || on.highlighted) && !UIAccessibilityIsReduceMotionEnabled();
    on.lifted = lift;
    if (!lift && (!_lens || _lens.hidden)) return;
    CGRect f = CGRectInset(on.frame, -_overhang, 0);
    if (!_lens) { _lens = [UIView new]; _lens.translatesAutoresizingMaskIntoConstraints = NO; _lens.hidden = YES; }
    UIView *lens = _lens;
    if (lens.hidden) isim_ui_without_animation(^{ lens.frame = f; lens.alpha = 0; lens.hidden = NO; });
    if (lift && _sliding && _overTab) f.origin.x = MAX(CGRectGetMidX(first.frame), MIN(_slideX, CGRectGetMidX(last.frame))) - f.size.width / 2;
    if (lift) f = CGRectInset(f, -8, -8);
    if (CGRectEqualToRect(lens.frame, f) && lens.alpha == lift) return;      /* there, or on its way: let that animation finish */
    void (^move)(void) = ^{ lens.frame = f; lens.alpha = lift; };
    if (!animated) { isim_ui_without_animation(move); return; }
    isim_ui_animate(.3, 0, 0, 1, .85, 0, move, ^(BOOL done) { if (done && !lens.alpha) lens.hidden = YES; });
}
- (void)set_isim_prominentItem:(UITabBarItem *)i { if (i == __isim_prominentItem) return; __isim_prominentItem = i; [self setNeedsLayout]; isim_ui_set_needs_display(); }
- (void)set_isim_minimized:(BOOL)m { if (m == __isim_minimized) return; __isim_minimized = m; [self setNeedsLayout]; isim_ui_set_needs_display(); }
- (void)_isim_drawContent {
    if (!_bg) return;                 /* SwiftUI owns the content */
    int mode = tabbar_mode();
    if (mode == 1) {
        CGRect c = [self _isim_capsule], lens = CGRectZero; CGFloat lift = 0;
        if (_lens) lens = [_lens _isim_presentedFrame:&lift radius:NULL];
        _drawnLift = lift = MAX(0, MIN(1, lift));
        if (lift > 0) {                       /* the whole bar grows a little around a held tab, until _isim_drawOverlay */
            double k = self._isim_prominentItem ? 1 : 1 + .04 * lift, x = CGRectGetMidX(c), y = CGRectGetMidY(c);
            isim_gfx_save();
            isim_gfx_translate(x, y); isim_gfx_scale(k, k); isim_gfx_translate(-x, -y);
        }
        /* The selection's pill goes under all labels: a wide one must never blur the neighbouring item's text or badge. It
           fades as the lens lifts. */
        CGRect pill = CGRectZero;
        for (__IsimTabButton *b in _buttons) {
            if (lift == 1) break;             /* all lens: no pill is left */
            if (b.hidden || b.compact || (_trackingTab ? b != _trackingTab : !b.on)) continue;
            pill = lift > 0 ? lens : CGRectInset(b.frame, -_overhang, 0);
            break;
        }
        isim_ui_draw_glass(c, c.size.height / 2, nil, 0);
        if (!CGRectIsEmpty(pill)) isim_gfx_glass_shapes(1, (double[]){ pill.origin.x, pill.origin.y, pill.size.width, pill.size.height, pill.size.height / 2 }, NULL, NULL, 1 - lift, isim_ui_style() == UIUserInterfaceStyleDark ? 33 : 32);
        if (self._isim_prominentItem && [_items containsObject:self._isim_prominentItem]) { CGRect p = [self _isim_prominentCircle]; isim_ui_draw_glass(p, 31, nil, 0); }
    }
    else if (mode == 3) isim_ui_draw_glass(self.bounds, self.bounds.size.height / 2, nil, 0);
    else if (mode == 2) {                     /* iPadOS 18: a thick-material capsule */
        CGSize s = self.bounds.size; double radius, tint[4];
        isim_ui_material(UIBlurEffectStyleSystemThickMaterial, isim_ui_style() == UIUserInterfaceStyleDark, &radius, tint);
        isim_gfx_backdrop_blur(0, 0, s.width, s.height, s.height / 2, radius);
        isim_gfx_fill_rounded(0, 0, s.width, s.height, s.height / 2, tint);
        double edge[4]; isim_ui_rgba([UIColor colorWithWhite:0.5 alpha:0.18], edge);
        isim_gfx_stroke_rounded(0, 0, s.width, s.height, s.height / 2, 0.5, edge);
    }
}
/* the lens goes over the icons, titles and badges */
- (void)_isim_drawOverlay {
    if (_drawnLift <= 0) return;
    CGRect r = [_lens _isim_presentedFrame:NULL radius:NULL];
    double q[] = { r.origin.x, r.origin.y, r.size.width, r.size.height, r.size.height / 2 };
    isim_gfx_glass_shapes(1, q, NULL, NULL, _drawnLift, 2 | 16 | (isim_ui_style() == UIUserInterfaceStyleDark ? 1 : 0));
    isim_gfx_restore();
    _drawnLift = 0;
}
- (void)_isim_tapped:(__IsimTabButton *)b {
    /* A touch retains its original view even if the bar or button goes away before release. */
    if (!b.item.enabled || b.hidden || b.superview != self || self.hidden || !self.window || ![_items containsObject:b.item]) return;
    if (b.compact && !b.prominent && self._isim_expand) { self._isim_expand(); return; }
    self.selectedItem = b.item;
    if ([self.delegate respondsToSelector:@selector(tabBar:didSelectItem:)]) [self.delegate tabBar:self didSelectItem:b.item];
}
@end

/* ================= UIViewController containment additions ================= */
static char kToolbarItems, kTabBarItem, kHidesBottom, kEditing, kEditItem;
@implementation UIViewController (UIContainers)
- (UINavigationController *)navigationController {
    for (UIViewController *p = self; p; p = p.parentViewController) if ([p isKindOfClass:[UINavigationController class]] && p != self) return (UINavigationController *)p;
    return nil;
}
- (UITabBarController *)tabBarController {
    for (UIViewController *p = self.parentViewController; p; p = p.parentViewController) if ([p isKindOfClass:[UITabBarController class]]) return (UITabBarController *)p;
    return nil;
}
- (NSArray *)toolbarItems { return objc_getAssociatedObject(self, &kToolbarItems); }
- (void)setToolbarItems:(NSArray *)items { [self setToolbarItems:items animated:NO]; }
- (void)setToolbarItems:(NSArray *)items animated:(BOOL)a {
    objc_setAssociatedObject(self, &kToolbarItems, items, OBJC_ASSOCIATION_COPY_NONATOMIC);
    [self.navigationController.view setNeedsLayout]; isim_ui_set_needs_layout();
}
- (UITabBarItem *)tabBarItem {
    UITabBarItem *i = objc_getAssociatedObject(self, &kTabBarItem);
    if (!i) { i = [[UITabBarItem alloc] initWithTitle:self.title image:nil tag:0]; objc_setAssociatedObject(self, &kTabBarItem, i, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
    return i;
}
- (void)setTabBarItem:(UITabBarItem *)i {
    UITabBarItem *old = objc_getAssociatedObject(self, &kTabBarItem);
    objc_setAssociatedObject(self, &kTabBarItem, i, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    if (old && old != i) {
        UITabBarController *tabs = self.tabBarController;
        /* A controller pushed onto the More navigation stack still owns its tab. */
        if (tabs && (self.parentViewController == tabs || [tabs.viewControllers indexOfObjectIdenticalTo:self] != NSNotFound))
            [tabs _isim_refreshTabItems];
    }
    bar_item_changed(i);
}
- (BOOL)hidesBottomBarWhenPushed { return [objc_getAssociatedObject(self, &kHidesBottom) boolValue]; }
- (void)setHidesBottomBarWhenPushed:(BOOL)h { objc_setAssociatedObject(self, &kHidesBottom, @(h), OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
- (BOOL)isEditing { return [objc_getAssociatedObject(self, &kEditing) boolValue]; }
- (void)setEditing:(BOOL)e { [self setEditing:e animated:NO]; }
- (void)setEditing:(BOOL)e animated:(BOOL)a {
    objc_setAssociatedObject(self, &kEditing, @(e), OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    UIBarButtonItem *b = objc_getAssociatedObject(self, &kEditItem);
    if (b) { b.title = e ? @"Done" : @"Edit"; b.style = e ? UIBarButtonItemStyleDone : UIBarButtonItemStylePlain; }
}
- (UIBarButtonItem *)editButtonItem {
    UIBarButtonItem *b = objc_getAssociatedObject(self, &kEditItem);
    if (!b) {
        b = [[UIBarButtonItem alloc] initWithTitle:self.isEditing ? @"Done" : @"Edit" style:UIBarButtonItemStylePlain target:self action:@selector(_isim_toggleEditing)];
        objc_setAssociatedObject(self, &kEditItem, b, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    }
    return b;
}
- (void)_isim_toggleEditing { [self setEditing:!self.isEditing animated:YES]; }
- (BOOL)isMovingToParentViewController { return NO; }
- (BOOL)isMovingFromParentViewController { return NO; }
@end

/* ================= UINavigationController ================= */
@interface UINavigationController (IsimPop)
- (BOOL)_isim_canBeginPop:(UIPanGestureRecognizer *)pan;
@end
@interface __IsimContainerView : UIView
@property (nonatomic, weak) UIViewController *owner;
@end
@implementation __IsimContainerView
- (void)layoutSubviews { [super layoutSubviews]; [(id)self.owner _isim_layoutContainer]; }
- (BOOL)gestureRecognizerShouldBegin:(UIGestureRecognizer *)g {
    if ([self.owner isKindOfClass:[UINavigationController class]]) {
        UINavigationController *nav = (UINavigationController *)self.owner;
        if (g == nav.interactivePopGestureRecognizer) return [nav _isim_canBeginPop:(UIPanGestureRecognizer *)g];
    }
    return [super gestureRecognizerShouldBegin:g];
}
@end

@interface UINavigationController (IsimBarHiding)
- (void)_isim_installBarHiding:(UIView *)v;
- (void)_isim_applyCompactHiding;
@end
@implementation UINavigationController { NSMutableArray<UIViewController *> *_stack; UINavigationBar *_bar; UIToolbar *_toolbar;
    UIPanGestureRecognizer *_popPan; BOOL _transitioning, _swiping; __weak UIScrollView *_tracked; UIView *_dim;
    NSUInteger _transitionGen; __weak UIViewController *_transitionFrom;
    __weak UINavigationItem *_minimizedItem; CGFloat _lastScrollY; }    /* iOS 27 navigationBarMinimization */
- (instancetype)initWithNibName:(NSString *)n bundle:(NSBundle *)b {
    if ((self = [super initWithNibName:n bundle:b])) {
        _stack = [NSMutableArray array];
        _bar = [[UINavigationBar alloc] initWithFrame:CGRectZero];
        _toolbar = [[UIToolbar alloc] initWithFrame:CGRectZero];
        self.toolbarHidden = YES;
        __weak UINavigationController *ws = self;
        _bar._isim_back = ^{ [ws popViewControllerAnimated:YES]; };
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(_isim_scrolled:) name:@"_IsimScrollViewDidScroll" object:nil];
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(_isim_keyboardWillShow:) name:UIKeyboardWillShowNotification object:nil];
    }
    return self;
}
- (instancetype)initWithRootViewController:(UIViewController *)root { if ((self = [self initWithNibName:nil bundle:nil])) [self pushViewController:root animated:NO]; return self; }
- (instancetype)initWithNavigationBarClass:(Class)nb toolbarClass:(Class)tb {
    if ((self = [self initWithNibName:nil bundle:nil])) {
        if (nb) { _bar = [nb new]; __weak UINavigationController *ws = self; _bar._isim_back = ^{ [ws popViewControllerAnimated:YES]; }; }
        if (tb) _toolbar = [tb new];
    }
    return self;
}
- (void)loadView {
    __IsimContainerView *v = [[__IsimContainerView alloc] initWithFrame:UIScreen.mainScreen.bounds];
    v.owner = self; v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    v.backgroundColor = UIColor.systemBackgroundColor;
    self.view = v;
    [v addSubview:_bar]; [v addSubview:_toolbar];
    _popPan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(_isim_swipe:)];
    _popPan.maximumNumberOfTouches = 1;
    [_popPan _isim_setExclusive:YES];
    [v addGestureRecognizer:_popPan];
    [self _isim_installBarHiding:v];                    /* UINavigationExtras: hidesBarsOnTap / OnSwipe */
    if (self.topViewController) [self _isim_install:self.topViewController];
}
- (UIGestureRecognizer *)interactivePopGestureRecognizer { return _popPan; }
- (void)setHidesBarsOnSwipe:(BOOL)h { _hidesBarsOnSwipe = h; self.barHideOnSwipeGestureRecognizer.enabled = h; }
- (UINavigationBar *)navigationBar { return _bar; }
- (UIToolbar *)toolbar { return _toolbar; }
- (NSArray *)viewControllers { return [_stack copy]; }
- (UIViewController *)topViewController { return _stack.lastObject; }
- (UIViewController *)visibleViewController {               /* presented by this controller or one in its stack, not by another tab */
    UIViewController *t = self.topViewController, *p = t.presentedViewController;
    for (UIViewController *x = p.presentingViewController; x; x = x.parentViewController) if (x == self) return p;
    return t;
}
- (NSArray<UIViewController *> *)_isim_visibleChildren { UIViewController *t = self.topViewController; return t ? @[t] : @[]; }
- (NSString *)title { return [super title] ?: self.topViewController.title; }
- (void)setNavigationBarHidden:(BOOL)h { [self setNavigationBarHidden:h animated:NO]; }
- (void)setNavigationBarHidden:(BOOL)h animated:(BOOL)a { _navigationBarHidden = h; _bar.hidden = h; [self.view setNeedsLayout]; [self _isim_updateInsets]; }
- (void)setToolbarHidden:(BOOL)h { [self setToolbarHidden:h animated:NO]; }
- (void)setToolbarHidden:(BOOL)h animated:(BOOL)a { _toolbarHidden = h; _toolbar.hidden = h; [self.viewIfLoaded setNeedsLayout]; [self _isim_updateInsets]; }

/* the bar's height below the status bar: 54 with glass or 44 otherwise, plus 52 for a large title (72 with a large subtitle) */
- (CGFloat)_isim_barContent { return (_navigationBarHidden ? 0 : nav_row_height() + ([_bar _isim_topIsLarge] ? [_bar _isim_largeHeight] : 0)) + [self _isim_searchBarHeight]; }
/* the toolbar shows when not hidden, and on iPhone under iOS 26 for an integrated search (not while it is active:
   the field is then above the keyboard) */
- (BOOL)_isim_toolbarShown {
    if (!_toolbarHidden) return YES;
    UINavigationItem *ni = self.topViewController.navigationItem;
    return search_spot(ni, self, _bar) == SEARCH_TOOLBAR && !ni.searchController.active;
}
/* an integrated search field alone in the toolbar of a portrait iPhone with a home indicator (measured on iOS 27.3.1):
   48 pt high, 28 pt from the sides and the bottom of the screen, with 52 pt of safe area above the home indicator */
- (BOOL)_isim_loneSearchField {
    UIViewController *top = self.topViewController; UINavigationItem *ni = top.navigationItem; UIView *host = self.viewIfLoaded;
    if (!glass_phone_bar() || search_spot(ni, self, _bar) != SEARCH_TOOLBAR || ni.preferredSearchBarPlacement == UINavigationItemSearchBarPlacementIntegratedButton) return NO;
    if (_bar.traitCollection.verticalSizeClass == UIUserInterfaceSizeClassCompact) return NO;
    for (UIBarButtonItem *it in top.toolbarItems) if (!it.hidden && it != [ni _isim_searchPlacementItemIfAny] && ![it _isim_isFlexible] && ![it _isim_isFixed]) return NO;
    return (host.window ? isim_ui_safe_insets_for_rect(host, [host convertRect:host.bounds toView:nil]).bottom : isim_ui_device()->safe_bottom) > 0;
}
- (CGFloat)_isim_toolbarHeight { return [self _isim_loneSearchField] ? 52 : 44; }
- (CGFloat)_isim_toolbarContent {
    CGFloat search = [self.topViewController.navigationItem.searchController _isim_bottomSearchInset];
    if (search > 0) return search;
    return [self _isim_toolbarShown] ? [self _isim_toolbarHeight] : 0;
}
- (void)_isim_updateInsets {
    if (_minimizedItem && _minimizedItem != self.topViewController.navigationItem) { _minimizedItem = nil; _bar.alpha = 1; _bar.userInteractionEnabled = YES; }   /* another item on top */
    CGFloat top = [self _isim_barMinimizedAdjustingSafeArea] ? 0 : [self _isim_barContent];
    for (UIViewController *vc in _stack) vc.additionalSafeAreaInsets = UIEdgeInsetsMake(top, 0, [self _isim_toolbarContent], 0);
}
- (void)_isim_install:(UIViewController *)vc {
    UIView *v = vc.view, *host = self.viewIfLoaded;
    if (!host) return;
    v.frame = host.bounds; v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    if (v.superview != host) [host insertSubview:v belowSubview:_bar];
}
- (UIScrollView *)_isim_findScroll:(UIView *)v depth:(int)d {
    if ([v isKindOfClass:[UIScrollView class]]) return (UIScrollView *)v;
    if (d > 4) return nil;
    for (UIView *s in v.subviews) { UIScrollView *f = [self _isim_findScroll:s depth:d + 1]; if (f) return f; }
    return nil;
}
- (void)_isim_scrolled:(NSNotification *)n {
    if (!_tracked.window && [n.object window] && [n.object isDescendantOfView:self.topViewController.viewIfLoaded]) [self.view setNeedsLayout];     /* added after the last layout */
    if (n.object == _tracked) {
        UIScrollView *sv = _tracked; CGFloat title = _bar._isim_largeExtra;
        [self _isim_layoutBar];
        /* An app that jumps past a large title loses its inset at once, and UIKit moves the offset by as much. */
        if (title > 0 && _bar.window && title >= [_bar _isim_largeHeight] - .5 && _bar._isim_largeExtra <= 0 && _bar._isim_topIsLarge &&
            !sv.isTracking && !sv.isDragging && !sv.isDecelerating && !sv.isScrollAnimating) sv.contentOffset = CGPointMake(sv.contentOffset.x, sv.contentOffset.y + title);
        [self _isim_updateMinimization]; }
}
/* iOS 27 navigationBarMinimization: dragging the content down (onScrollDown) or up (onScrollUp) away from the top fades
   the bar away; the reverse drag brings it back (restorationBehavior .atScrollEdge: only back at the top); with
   safeAreaAdjustment .enabled the content's top safe area gives up the bar's height while it is minimized */
- (void)_isim_updateMinimization {
    UIScrollView *sv = _tracked; UINavigationItem *item = self.topViewController.navigationItem;
    if (!sv || !item) return;
    /* (measured against the full bar: a minimized bar that gave up its safe area shifted the content inset) */
    CGFloat y = sv.contentOffset.y + sv.adjustedContentInset.top + ([self _isim_barMinimizedAdjustingSafeArea] ? [self _isim_barContent] : 0), dy = y - _lastScrollY;
    _lastScrollY = y;
    UIBarMinimization *m = item.navigationBarMinimization;
    BOOL minimizes = m.minimizationBehavior == UIBarMinimizationBehaviorOnScrollDown || m.minimizationBehavior == UIBarMinimizationBehaviorOnScrollUp;
    BOOL minimized = _minimizedItem == item;
    if (!minimizes || y <= 10) { if (minimized) [self _isim_setBarMinimized:NO]; return; }
    if (fabs(dy) <= 0.5 || !(sv.isDragging || sv.isTracking)) return;
    BOOL want = (m.minimizationBehavior == UIBarMinimizationBehaviorOnScrollDown) == (dy > 0);
    if (!want && m.restorationBehavior == UIBarMinimizationRestorationBehaviorAtScrollEdge) return;   /* back only at the top */
    if (want != minimized) [self _isim_setBarMinimized:want];
}
- (void)_isim_setBarMinimized:(BOOL)on {
    _minimizedItem = on ? self.topViewController.navigationItem : nil;
    NSLog(@"isim: navigation bar %@", on ? @"minimized" : @"restored");
    _bar.userInteractionEnabled = !on;
    [UIView animateWithDuration:0.25 animations:^{ self->_bar.alpha = on ? 0 : 1; }];
    [self _isim_updateInsets];
}
- (BOOL)_isim_barMinimizedAdjustingSafeArea {
    UINavigationItem *item = self.topViewController.navigationItem;
    return _minimizedItem && _minimizedItem == item && item.navigationBarMinimization.safeAreaAdjustment == UIBarMinimizationSafeAreaAdjustmentEnabled;
}
- (void)_isim_layoutBar {
    UIView *host = self.viewIfLoaded; if (!host) return;
    CGFloat W = host.bounds.size.width, safeTop = isim_ui_safe_insets_for_rect(host, [host convertRect:host.bounds toView:nil]).top;
    if (!host.window) safeTop = isim_ui_device()->safe_top;
    BOOL large = [_bar _isim_topIsLarge];
    UIScrollView *sv = _tracked;
    CGFloat y = sv ? sv.contentOffset.y + sv.adjustedContentInset.top : 0;   /* 0 = resting at the top */
    /* a search bar below the title collapses first (hidesSearchBarWhenScrolling), then the large title */
    CGFloat searchH = [self _isim_searchBarHeight], search = searchH;
    if (searchH > 0 && self.topViewController.navigationItem.hidesSearchBarWhenScrolling) { search = fmin(searchH, fmax(0, searchH - y)); y = fmax(0, y - searchH); }
    CGFloat L = [_bar _isim_largeHeight], extra = large ? fmin(L, fmax(0, L - y)) : 0;
    _bar._isim_safeTop = safeTop; _bar._isim_largeExtra = extra; _bar._isim_searchExtra = search;
    _bar._isim_scrolledEdge = large ? y > L - 0.5 : y > 0.5;
    NSMutableArray *stops = [NSMutableArray array];
    if (!_navigationBarHidden && !self.topViewController.navigationItem.searchController.active) {
        CGFloat gone = searchH > 0 && self.topViewController.navigationItem.hidesSearchBarWhenScrolling ? searchH : 0;
        if (gone > 0) [stops addObject:@(gone)];
        if (large) [stops addObject:@(gone + L)];
    }
    [sv _isim_setBarStops:stops];
    _bar._isim_edgeScrollView = sv; if (_toolbar) _toolbar._isim_edgeScrollView = sv;
    _bar.frame = CGRectMake(0, safeTop, W, nav_row_height() + extra + search);       /* below the status bar, as on the phone */
    [_bar setNeedsLayout]; [_bar layoutIfNeeded];
}
- (void)_isim_layoutContainer {
    UIView *host = self.viewIfLoaded; if (!host) return;
    NSMutableArray *items = [NSMutableArray array]; for (UIViewController *vc in _stack) [items addObject:vc.navigationItem];
    _bar.items = items;
    [self _isim_applyCompactHiding];
    _tracked = self.topViewController ? ([self.topViewController contentScrollViewForEdge:NSDirectionalRectEdgeTop] ?: [self _isim_findScroll:self.topViewController.viewIfLoaded depth:0]) : nil;
    [self _isim_updateInsets];
    [self _isim_layoutBar];
    CGFloat H = host.bounds.size.height, W = host.bounds.size.width;
    CGFloat safeBottom = isim_ui_safe_insets_for_rect(host, [host convertRect:host.bounds toView:nil]).bottom;
    _toolbar.items = [self _isim_toolbarItemsWithSearch:self.topViewController.toolbarItems];    /* UISearch.m */
    BOOL searching = search_spot(self.topViewController.navigationItem, self, _bar) == SEARCH_TOOLBAR && self.topViewController.navigationItem.searchController.active;
    _toolbar.hidden = ![self _isim_toolbarShown] || searching;
    CGFloat bottomH = [self _isim_toolbarHeight];
    _toolbar._isim_loneSearch = bottomH > 44;
    _toolbar.frame = CGRectMake(0, H - bottomH - safeBottom, W, bottomH + safeBottom);
    [host bringSubviewToFront:_bar]; [host bringSubviewToFront:_toolbar];
    if (!_transitioning && !_swiping) for (UIViewController *vc in _stack) if (vc == self.topViewController) vc.viewIfLoaded.frame = host.bounds;
}

/* ---- push / pop ---- */
- (void)_isim_transitionFrom:(UIViewController *)from to:(UIViewController *)to push:(BOOL)push animated:(BOOL)animated continuingSwipe:(BOOL)swipe done:(void (^)(void))done {
    UIView *host = self.viewIfLoaded;
    if (swipe) _transitioning = YES;
    if ([self.delegate respondsToSelector:@selector(navigationController:willShowViewController:animated:)]) [self.delegate navigationController:self willShowViewController:to animated:animated];
    BOOL visible = [self _isim_isVisible];
    if (to && host && !swipe) [self _isim_install:to];       /* a swipe has already installed both views */
    [self.view setNeedsLayout]; [self.view layoutIfNeeded];
    [self.tabBarController _isim_updateTabBar];
    if (visible) { [to _isim_appear:YES]; }
    /* a push/pop that starts before this one has finished retargets its frames, which ends this one's animation
       (finished NO) while the newer transition runs: its completion must leave the views that one shows alone */
    NSUInteger gen = ++_transitionGen;
    _transitionFrom = from;
    __block UIView *dim = nil;
    void (^finish)(BOOL) = ^(BOOL f) {
        BOOL latest = gen == _transitionGen;
        BOOL shown = from == self.topViewController || (!latest && _transitioning && from == _transitionFrom);
        if (latest) _transitioning = NO;
        if (from && from != to && !shown) { [from.viewIfLoaded removeFromSuperview]; if (visible) [from _isim_appear:NO]; }
        [dim removeFromSuperview]; if (_dim == dim) _dim = nil;
        if (latest && to) to.viewIfLoaded.frame = host.bounds;
        if (visible && to == self.topViewController) [to _isim_didAppear];
        if (done) done();
        if (latest && [self.delegate respondsToSelector:@selector(navigationController:didShowViewController:animated:)]) [self.delegate navigationController:self didShowViewController:to animated:animated];
        [self.view setNeedsLayout];
    };
    if (!animated || !host.window || !from || from == to) { finish(YES); return; }
    _transitioning = YES;
    {   /* the transition as a signpost interval (XCTOSSignpostMetric.navigationTransitionMetric): until it finishes */
        const char *sp = "NavigationTransition";
        void (^inner)(BOOL) = finish;
        isim_ui_perf_signpost(sp, 1, (__bridge void *)self);
        finish = ^(BOOL f) { inner(f); isim_ui_perf_signpost(sp, 0, (__bridge void *)self); };
    }
    CGFloat W = host.bounds.size.width;
    if (swipe) {
        /* Continue from the finger, sharing ordinary pop's insets, lifecycle, delegate and stale-completion guards. */
        CGFloat side = [host _isim_isRTL] ? -1 : 1;
        [UIView animateWithDuration:0.3 delay:0 options:UIViewAnimationOptionCurveEaseOut animations:^{
            from.view.frame = CGRectOffset(host.bounds, side * W, 0); to.view.frame = host.bounds;
        } completion:finish];
        return;
    }
    /* iOS 18 zoom (preferredTransition): the pushed view grows from its source view / shrinks back into it */
    extern BOOL isim_ui_zoom_transition(UIViewController *zoomed, UIViewController *source, UIView *zv, UIView *host, BOOL appearing, void (^done)(void));
    UIViewController *zoomed = push ? to : from;
    if ([zoomed.preferredTransition respondsToSelector:@selector(_isim_isZoom)] && [(id)zoomed.preferredTransition _isim_isZoom]) {
        to.view.frame = host.bounds;
        if (push) [host bringSubviewToFront:to.view]; else [host insertSubview:to.view belowSubview:from.view];
        if (isim_ui_zoom_transition(zoomed, push ? from : to, zoomed.view, host, push, ^{ finish(YES); })) {
            [host bringSubviewToFront:_bar]; [host bringSubviewToFront:_toolbar];
            return;
        }
    }
    UIView *fv = from.view, *tv = to.view;
    if (!push) [host insertSubview:tv belowSubview:fv];
    [_dim removeFromSuperview];
    dim = _dim = [[UIView alloc] initWithFrame:host.bounds]; _dim.backgroundColor = UIColor.blackColor; _dim.userInteractionEnabled = NO;
    [host insertSubview:_dim belowSubview:push ? tv : fv];
    [host bringSubviewToFront:_bar]; [host bringSubviewToFront:_toolbar];
    CGFloat s = [self.view _isim_isRTL] ? -1 : 1;              /* right to left: pushed screens come in from the left */
    [UIView performWithoutAnimation:^{
        tv.frame = CGRectOffset(host.bounds, s * (push ? W : -W * 0.3), 0);
        _dim.alpha = push ? 0 : 0.08;
    }];
    [UIView animateWithDuration:0.5 delay:0 usingSpringWithDamping:1 initialSpringVelocity:0 options:0 animations:^{
        tv.frame = host.bounds;
        fv.frame = CGRectOffset(host.bounds, s * (push ? -W * 0.3 : W), 0);
        _dim.alpha = push ? 0.08 : 0;
    } completion:finish];
}
/* A programmatic stack change owns the views now. A later move/up must not operate on a different pair. */
- (void)_isim_interruptSwipe {
    if (!_swiping) return;
    _swiping = NO;
    if (_stack.count > 1) [_stack[_stack.count - 2].viewIfLoaded removeFromSuperview];
    self.topViewController.viewIfLoaded.frame = self.view.bounds;
    _popPan.enabled = NO; _popPan.enabled = YES;
}
- (void)pushViewController:(UIViewController *)vc animated:(BOOL)animated {
    if (!vc || [_stack containsObject:vc] || [vc isKindOfClass:[UITabBarController class]]) return;
    [self _isim_interruptSwipe];
    UIViewController *from = self.topViewController;
    [self addChildViewController:vc];
    [_stack addObject:vc];
    [self _isim_updateInsets];
    [self _isim_transitionFrom:from to:vc push:YES animated:animated continuingSwipe:NO done:^{ [vc didMoveToParentViewController:self]; }];
}
- (UIViewController *)popViewControllerAnimated:(BOOL)animated {
    [self _isim_interruptSwipe];
    return [self _isim_popAnimated:animated continuingSwipe:NO];
}
- (UIViewController *)_isim_popAnimated:(BOOL)animated continuingSwipe:(BOOL)swipe {
    if (_stack.count < 2) return nil;
    UIViewController *top = self.topViewController;
    [_stack removeLastObject];
    [top willMoveToParentViewController:nil];
    [self _isim_transitionFrom:top to:self.topViewController push:NO animated:animated continuingSwipe:swipe done:^{ [top removeFromParentViewController]; }];
    return top;
}
- (NSArray *)popToViewController:(UIViewController *)vc animated:(BOOL)animated {
    NSUInteger i = [_stack indexOfObjectIdenticalTo:vc];
    if (i == NSNotFound || i == _stack.count - 1) return @[];
    [self _isim_interruptSwipe];
    NSArray *removed = [_stack subarrayWithRange:NSMakeRange(i + 1, _stack.count - i - 1)];
    UIViewController *top = self.topViewController;
    while (_stack.count > i + 1) [_stack removeLastObject];
    for (UIViewController *r in removed) if (r != top) { [r willMoveToParentViewController:nil]; [r removeFromParentViewController]; }
    [top willMoveToParentViewController:nil];
    [self _isim_transitionFrom:top to:vc push:NO animated:animated continuingSwipe:NO done:^{ [top removeFromParentViewController]; }];
    return removed;
}
- (NSArray *)popToRootViewControllerAnimated:(BOOL)a { return _stack.count ? [self popToViewController:_stack.firstObject animated:a] : @[]; }
- (void)setViewControllers:(NSArray *)vcs { [self setViewControllers:vcs animated:NO]; }
- (void)setViewControllers:(NSArray *)vcs animated:(BOOL)animated {
    [self _isim_interruptSwipe];
    UIViewController *from = self.topViewController;
    for (UIViewController *old in [_stack copy]) if (![vcs containsObject:old]) { [old willMoveToParentViewController:nil]; if (old != from) [old.viewIfLoaded removeFromSuperview]; [old removeFromParentViewController]; }
    for (UIViewController *n in vcs) if (n.parentViewController != self) [self addChildViewController:n];
    BOOL push = ![_stack containsObject:vcs.lastObject];
    _stack = [vcs mutableCopy];
    [self _isim_updateInsets];
    UIViewController *to = self.topViewController;
    if (from == to) { [self.viewIfLoaded setNeedsLayout]; return; }
    [self _isim_transitionFrom:from to:to push:push animated:animated continuingSwipe:NO done:^{ for (UIViewController *n in vcs) [n didMoveToParentViewController:self]; }];
}

/* ---- interactive pop: a swipe that starts at the leading edge (the right one, right to left) ---- */
- (BOOL)_isim_canBeginPop:(UIPanGestureRecognizer *)pan {
    UIView *host = self.view;
    if (_stack.count < 2 || _transitioning || _swiping || host.bounds.size.width <= 0) return NO;
    /* Decide before the pan resets its translation at Began. A vertical scroll may drift far sideways later. */
    CGPoint t = [pan translationInView:host];
    CGFloat startX = [pan _isim_downLocationInView:host].x;
    return [host _isim_isRTL] ? startX > CGRectGetMaxX(host.bounds) - 30 && -t.x > fabs(t.y)
                              : startX < CGRectGetMinX(host.bounds) + 30 && t.x > fabs(t.y);
}
- (void)_isim_swipe:(UIPanGestureRecognizer *)g {
    UIView *host = self.view;
    CGFloat s = [self.view _isim_isRTL] ? -1 : 1;
    CGFloat W = host.bounds.size.width, dx = s * [g translationInView:host].x;
    if (g.state == UIGestureRecognizerStateBegan) {
        if (_stack.count < 2 || _transitioning) return;
        _swiping = YES;
        UIViewController *below = _stack[_stack.count - 2];
        [self _isim_install:below];
        [host insertSubview:below.view belowSubview:self.topViewController.view];
        [UIView performWithoutAnimation:^{ below.view.frame = CGRectOffset(host.bounds, -s * W * 0.3, 0); }];
    }
    if (!_swiping || _stack.count < 2) return;
    if (W <= 0) { [self _isim_interruptSwipe]; return; }
    UIViewController *top = self.topViewController, *below = _stack[_stack.count - 2];
    CGFloat d = fmax(0, fmin(W, dx));
    if (g.state == UIGestureRecognizerStateChanged || g.state == UIGestureRecognizerStateBegan) {
        [UIView performWithoutAnimation:^{
            top.view.frame = CGRectOffset(host.bounds, s * d, 0);
            below.view.frame = CGRectOffset(host.bounds, -s * W * 0.3 * (1 - d / W), 0);
        }];
        return;
    }
    _swiping = NO;
    CGFloat speed = s * [g velocityInView:host].x;
    BOOL complete = g.state == UIGestureRecognizerStateEnded && (fabs(speed) > 600 ? speed > 0 : d > W / 3);
    if (complete) {
        [self _isim_popAnimated:YES continuingSwipe:YES];
    } else {
        NSUInteger generation = ++_transitionGen;
        _transitioning = YES; _transitionFrom = below;
        [UIView animateWithDuration:0.3 delay:0 usingSpringWithDamping:1 initialSpringVelocity:0 options:0 animations:^{
            top.view.frame = host.bounds; below.view.frame = CGRectOffset(host.bounds, -s * W * 0.3, 0);
        } completion:^(BOOL f) {
            if (generation == _transitionGen) _transitioning = NO;
            if (below != self.topViewController && !(_transitioning && below == _transitionFrom)) [below.viewIfLoaded removeFromSuperview];
        }];
    }
}
@end

@interface UITabBarController (IsimTabs)
- (void)_isim_tabsChanged; - (void)_isim_groupSelectionChanged:(UITabGroup *)g; - (void)_isim_sidebarChanged;
@end
@interface UITab (IsimTabs)
- (UITabBarItem *)_isim_item;
@end
@interface UITabGroup (IsimTabs)
- (void)_isim_setSelectedChildQuiet:(UITab *)c;
@end
@interface UITabBarControllerSidebar ()
@property (nonatomic, weak) UITabBarController *tabBarController;
@end
@interface UITabBarController (IsimSidebar)
- (BOOL)_isim_sidebarAvailable;
@end
/* ================= UITab, UITabGroup (iOS 18) ================= */
@interface UITab ()
@property (nonatomic, readwrite, weak) UITabGroup *parent;
@property (nonatomic, readwrite, weak) UITabBarController *tabBarController;
@property (nonatomic, copy) UIViewController * (^_isim_provider)(UITab *);
@end
@implementation UITab { UIViewController *_vc; UITabBarItem *_item; }
- (instancetype)initWithTitle:(NSString *)title image:(UIImage *)image identifier:(NSString *)identifier viewControllerProvider:(UIViewController *(^)(UITab *))provider {
    if ((self = [super init])) { _title = [title copy] ?: @""; _image = image; _identifier = [identifier copy] ?: @""; __isim_provider = [provider copy]; _allowsHiding = YES; }
    return self;
}
- (instancetype)init { return [self initWithTitle:@"" image:nil identifier:NSUUID.UUID.UUIDString viewControllerProvider:nil]; }
/* the tab's view controller: made once by its provider (UIKit asks for it when the tab is first shown) */
- (UIViewController *)viewController {
    if (!_vc && __isim_provider) { _vc = __isim_provider(self); _vc.tabBarItem = self._isim_item; }
    return _vc;
}
- (UIViewController *)_isim_loadedViewController { return _vc; }
- (UITabBarItem *)_isim_item {
    if (!_item) { _item = [[UITabBarItem alloc] initWithTitle:_title image:_image tag:0]; _item.badgeValue = _badgeValue; _item.accessibilityIdentifier = _identifier; }
    return _item;
}
- (void)_isim_changed { _item.title = _title; _item.image = _image; _item.badgeValue = _badgeValue; [_tabBarController _isim_tabsChanged]; }
- (void)setTitle:(NSString *)t { _title = [t copy] ?: @""; [self _isim_changed]; }
- (void)setImage:(UIImage *)i { _image = i; [self _isim_changed]; }
- (void)setBadgeValue:(NSString *)b { _badgeValue = [b copy]; [self _isim_changed]; }
- (void)setHidden:(BOOL)h {
    if (h == _hidden) return;
    _hidden = h; [_tabBarController _isim_tabsChanged];
    id<UITabBarControllerDelegate> d = _tabBarController.delegate;
    if ([d respondsToSelector:@selector(tabBarController:visibilityDidChangeForTabs:)]) [d tabBarController:_tabBarController visibilityDidChangeForTabs:@[self]];
}
- (UITabGroup *)managingTabGroup { return _parent; }
- (NSString *)description { return [NSString stringWithFormat:@"<%@ %@ “%@”>", [self class], _identifier, _title]; }
@end
@implementation UISearchTab
- (instancetype)initWithViewControllerProvider:(UIViewController *(^)(UITab *))provider {
    return [super initWithTitle:@"Search" image:[UIImage systemImageNamed:@"magnifyingglass"] identifier:@"com.apple.UIKit.UISearchTab" viewControllerProvider:provider];
}
- (instancetype)initWithTitle:(NSString *)title image:(UIImage *)image identifier:(NSString *)identifier viewControllerProvider:(UIViewController *(^)(UITab *))provider {
    return [super initWithTitle:title image:image ?: [UIImage systemImageNamed:@"magnifyingglass"] identifier:identifier viewControllerProvider:provider];
}
@end
@implementation UITabGroup
- (instancetype)initWithTitle:(NSString *)title image:(UIImage *)image identifier:(NSString *)identifier children:(NSArray<UITab *> *)children viewControllerProvider:(UIViewController *(^)(UITab *))provider {
    if ((self = [super initWithTitle:title image:image identifier:identifier viewControllerProvider:provider])) self.children = children;
    return self;
}
- (void)setChildren:(NSArray<UITab *> *)children {
    _children = [children copy] ?: @[];
    for (UITab *c in _children) { c.parent = self; c.tabBarController = self.tabBarController; }
    if (![_children containsObject:_selectedChild]) _selectedChild = nil;
    [self.tabBarController _isim_tabsChanged];
}
- (void)setSelectedChild:(UITab *)c { if (c && ![_children containsObject:c]) return; _selectedChild = c; [self.tabBarController _isim_groupSelectionChanged:self]; }
- (void)_isim_setSelectedChildQuiet:(UITab *)c { _selectedChild = c; }
- (NSArray<NSString *> *)displayOrderIdentifiers { if (!_displayOrderIdentifiers) { NSMutableArray *a = [NSMutableArray array]; for (UITab *t in _children) [a addObject:t.identifier]; return a; } return _displayOrderIdentifiers; }
- (UITab *)tabForIdentifier:(NSString *)identifier {
    for (UITab *t in _children) {
        if ([t.identifier isEqualToString:identifier]) return t;
        if ([t isKindOfClass:[UITabGroup class]]) { UITab *f = [(UITabGroup *)t tabForIdentifier:identifier]; if (f) return f; }
    }
    return nil;
}
/* what the group shows: its own controller, else its managing navigation controller over the selected child's */
- (UIViewController *)viewController {
    UIViewController *own = [super viewController];
    if (own) return own;
    UITab *child = _selectedChild ?: (self.defaultChildIdentifier ? [self tabForIdentifier:self.defaultChildIdentifier] : nil) ?: _children.firstObject;
    if (!child) return nil;
    if (!_managingNavigationController) { _managingNavigationController = [[UINavigationController alloc] initWithRootViewController:child.viewController]; _managingNavigationController.tabBarItem = self._isim_item; }
    else if (_managingNavigationController.viewControllers.firstObject != child.viewController) [_managingNavigationController setViewControllers:@[child.viewController] animated:NO];
    return _managingNavigationController;
}
@end
/* the animator handed to sidebarVisibilityWillChange: animations run with the change, completions after it */
@interface __IsimSidebarAnimator : NSObject <UITabBarControllerSidebarAnimating>
@property (nonatomic, strong) NSMutableArray *animations, *completions;
@end
@implementation __IsimSidebarAnimator
- (instancetype)init { if ((self = [super init])) { _animations = [NSMutableArray array]; _completions = [NSMutableArray array]; } return self; }
- (void)addAnimations:(void (^)(void))a { if (a) [_animations addObject:[a copy]]; }
- (void)addCompletion:(void (^)(void))c { if (c) [_completions addObject:[c copy]]; }
- (void)runWith:(void (^)(void))change {
    NSArray *anims = _animations, *comps = _completions;
    [UIView animateWithDuration:0.3 animations:^{ change(); for (void (^a)(void) in anims) a(); }
                     completion:^(BOOL f) { for (void (^c)(void) in comps) c(); }];
}
@end
@implementation UITabBarControllerSidebar
- (void)setHidden:(BOOL)h {
    if (h == _hidden) return;
    UITabBarController *c = self.tabBarController;
    __IsimSidebarAnimator *anim = [__IsimSidebarAnimator new];
    id<UITabBarControllerSidebarDelegate> d = _delegate;
    if (c && [d respondsToSelector:@selector(tabBarController:sidebarVisibilityWillChange:animator:)]) [d tabBarController:c sidebarVisibilityWillChange:self animator:anim];
    _hidden = h;
    [anim runWith:^{ [c _isim_sidebarChanged]; [c.viewIfLoaded layoutIfNeeded]; }];
}
- (BOOL)isAvailable { return [self.tabBarController _isim_sidebarAvailable]; }
@end

/* the sidebar (iPad, UITabBarController.Mode.tabSidebar): the tabs, groups with their children indented */
@interface __IsimSidebarRow : UIControl
@property (nonatomic, strong) UITab *tab;
@property (nonatomic, strong) UIAction *action;             /* a group's sidebar action */
@property (nonatomic, copy) NSString *title;                /* a sidebar item's content: replaces the tab's */
@property (nonatomic, strong) UIImage *image;
@property (nonatomic, strong) UIColor *fill;                /* its background colour */
@property (nonatomic) BOOL header, on;
@end
@interface UITabSidebarItemRequest (Isim)
+ (instancetype)_isim_requestForTab:(UITab *)tab action:(UIAction *)action;
@end
@implementation __IsimSidebarRow
- (void)_isim_drawContent {
    CGSize s = self.bounds.size;
    if (self.on || self.highlighted || self.fill) {
        double c[4]; isim_ui_rgba(self.on ? self.tintColor : self.highlighted ? UIColor.tertiarySystemFillColor : self.fill, c);
        isim_gfx_fill_rounded(8, 2, s.width - 16, s.height - 4, 10, c);
    }
    UIColor *fg = self.on ? UIColor.whiteColor : self.header ? UIColor.secondaryLabelColor : UIColor.labelColor;
    CGFloat x = (self.tab.parent || self.action) && !self.header ? 40 : 20;
    UIImage *img = self.image ?: self.tab ? self.tab.image : self.action.image;
    NSString *title = self.title ?: self.tab ? self.tab.title : self.action.title;
    if (img && !self.header) {
        [img _isim_drawInRect:CGRectMake(x, (s.height - 20) / 2, 20, 20) tint:self.on ? UIColor.whiteColor : self.tintColor alpha:1];
        x += 32;
    }
    UIFont *f = self.header ? [UIFont systemFontOfSize:15 weight:UIFontWeightSemibold] : [UIFont systemFontOfSize:17];
    CGSize ts = isim_ui_measure(title ?: @"", f, s.width - x - 50, 1);
    isim_ui_draw_text(title ?: @"", f, self.action && !self.on ? self.tintColor : fg, CGRectMake(x, (s.height - ts.height) / 2, s.width - x - 50, ts.height), NSTextAlignmentLeft, 1, 1);
    if (self.tab.badgeValue.length && !self.header) {
        UIFont *bf = [UIFont systemFontOfSize:15]; CGSize bs = isim_ui_measure(self.tab.badgeValue, bf, 80, 1);
        isim_ui_draw_text(self.tab.badgeValue, bf, self.on ? UIColor.whiteColor : UIColor.secondaryLabelColor, CGRectMake(s.width - 24 - bs.width, (s.height - bs.height) / 2, bs.width, bs.height), NSTextAlignmentRight, 1, 1);
    }
}
@end
@interface __IsimSidebar : UIView
@property (nonatomic, weak) UITabBarController *owner;
@end
@implementation __IsimSidebar
- (void)_isim_drawContent {
    if (isim_ui_glass()) { isim_ui_draw_glass(self.bounds, 24, nil, 0); return; }     /* iOS 26: a floating glass panel */
    double c[4]; isim_ui_rgba(UIColor.secondarySystemBackgroundColor, c);
    isim_gfx_fill_rounded(0, 0, self.bounds.size.width, self.bounds.size.height, 0, c);
    double l[4]; isim_ui_rgba(UIColor.separatorColor, l);
    isim_gfx_fill_rounded(self.bounds.size.width - 0.5, 0, 0.5, self.bounds.size.height, 0, l);
}
@end
/* ================= UITabBarController ================= */
static char kMoreNav, kMoreBorrowed;
@interface UITabBarController (IsimMore)
- (NSArray<UIViewController *> *)_isim_moreControllers;
- (void)_isim_moreChose:(UIViewController *)vc;
- (void)_isim_moreListShown;
@end
/* the More tab's list: the view controllers after the fourth, with their tab icons and titles */
@interface __IsimMoreList : UIViewController <UITableViewDataSource, UITableViewDelegate>
@property (nonatomic, weak) UITabBarController *owner;
@property (nonatomic, strong) UITableView *table;
@end
@implementation __IsimMoreList
- (void)loadView {
    self.title = @"More";
    _table = [[UITableView alloc] initWithFrame:UIScreen.mainScreen.bounds style:UITableViewStylePlain];
    _table.dataSource = self; _table.delegate = self; _table.accessibilityIdentifier = @"more-list";
    [_table registerClass:[UITableViewCell class] forCellReuseIdentifier:@"more"];
    self.view = _table;
}
- (void)_isim_reloadMore { [_table reloadData]; }
- (void)viewDidAppear:(BOOL)animated { [super viewDidAppear:animated]; [self.owner _isim_moreListShown]; }
- (NSInteger)tableView:(UITableView *)tv numberOfRowsInSection:(NSInteger)section { return (NSInteger)self.owner._isim_moreControllers.count; }
- (UITableViewCell *)tableView:(UITableView *)tv cellForRowAtIndexPath:(NSIndexPath *)ip {
    UITableViewCell *c = [tv dequeueReusableCellWithIdentifier:@"more" forIndexPath:ip];
    UIViewController *vc = self.owner._isim_moreControllers[(NSUInteger)ip.row];
    c.textLabel.text = vc.tabBarItem.title ?: vc.title; c.imageView.image = vc.tabBarItem.image;
    c.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
    c.accessibilityIdentifier = [@"more-" stringByAppendingString:vc.tabBarItem.title ?: vc.title ?: @(ip.row).stringValue];
    return c;
}
- (void)tableView:(UITableView *)tv didSelectRowAtIndexPath:(NSIndexPath *)ip {
    [tv deselectRowAtIndexPath:ip animated:YES];
    NSArray *vcs = self.owner._isim_moreControllers;
    if ((NSUInteger)ip.row < vcs.count) [self.owner _isim_moreChose:vcs[(NSUInteger)ip.row]];
}
@end
@interface UIViewController (IsimMoreReload)
- (void)_isim_reloadMore;
@end
@implementation UIViewController (IsimMoreReload)
- (void)_isim_reloadMore {}
@end
/* ---- iOS 26 bottom accessory: a glass capsule holding the app's content view ---- */
@implementation UITabAccessory
- (instancetype)initWithContentView:(UIView *)contentView { if ((self = [super init])) _contentView = contentView; return self; }
@end
@interface __IsimTabAccessoryView : UIView
@end
@implementation __IsimTabAccessoryView
- (void)_isim_drawContent { CGSize s = self.bounds.size; isim_ui_draw_glass(CGRectMake(0, 0, s.width, s.height), s.height / 2, nil, 0); }
@end

/* iOS 18 tabs: tabs / UITabGroup build the bar (top-level tabs; a group shows its selected child in a managing
   navigation controller). On iPad with mode .tabSidebar the sidebar lists the tabs and the groups' children (iOS 26:
   a floating glass panel) and the tab bar hides; UIBackgroundExtensionView content reaches under it. */
@implementation UITabBarController { UITabBar *_bar; NSArray *_vcs; NSUInteger _sel; BOOL _barHidden;
    NSArray<UITab *> *_tabs, *_barTabs; UITab *_selectedTab; UITabBarControllerSidebar *_sidebar; __IsimSidebar *_sidebarView;
    BOOL _tabBarHiddenFlag, _settingTabs; UITabBarControllerMode _mode;
    NSInteger _batching; BOOL _batchPending, _lastSidebarAvailable;      /* iOS 27: performBatchUpdates, sidebar availability */
    UITabAccessory *_bottomAccessory; __IsimTabAccessoryView *_accessoryView; BOOL _minimized; NSMapTable<UIScrollView *, NSNumber *> *_lastScroll;
    UILayoutGuide *_contentLayoutGuide; BOOL _moreList; }
- (instancetype)initWithNibName:(NSString *)n bundle:(NSBundle *)b {
    if ((self = [super initWithNibName:n bundle:b])) {
        _bar = [[UITabBar alloc] initWithFrame:CGRectZero]; _bar.delegate = self; _vcs = @[];
        __weak UITabBarController *ws = self;
        _bar._isim_expand = ^{ [ws _isim_setMinimized:NO]; };
        _lastScroll = [NSMapTable weakToStrongObjectsMapTable];
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(_isim_contentScrolled:) name:@"_IsimScrollViewDidScroll" object:nil];
    }
    return self;
}
- (void)dealloc { [NSNotificationCenter.defaultCenter removeObserver:self]; }

/* ---- iOS 26: minimizing and the bottom accessory (adapted to isim's glass; iPhone floating bar only) ---- */
- (void)setTabBarMinimizeBehavior:(UITabBarMinimizeBehavior)b { _tabBarMinimizeBehavior = b; if (![self _isim_minimizes]) [self _isim_setMinimized:NO]; }
- (BOOL)_isim_minimizes {
    return tabbar_mode() == 1 && (_tabBarMinimizeBehavior == UITabBarMinimizeBehaviorOnScrollDown || _tabBarMinimizeBehavior == UITabBarMinimizeBehaviorOnScrollUp);
}
/* a drag in the selected tab's content: scrolling down (onScrollDown) or up (onScrollUp) away from the top minimizes the
   bar, the other way expands it; momentum (no finger down) changes nothing */
- (void)_isim_contentScrolled:(NSNotification *)n {
    UIScrollView *sv = n.object; UIView *content = self.selectedViewController.viewIfLoaded;
    if (![self _isim_minimizes] || !content || ![sv isDescendantOfView:content]) return;
    CGFloat y = sv.contentOffset.y + sv.adjustedContentInset.top;
    NSNumber *last = [_lastScroll objectForKey:sv];
    [_lastScroll setObject:@(y) forKey:sv];
    CGFloat dy = last ? y - last.doubleValue : 0;
    if (fabs(dy) <= 0.5 || !(sv.isDragging || sv.isTracking)) return;
    BOOL want = (_tabBarMinimizeBehavior == UITabBarMinimizeBehaviorOnScrollDown) == (dy > 0) && y > 10;
    if (want != _minimized) [self _isim_setMinimized:want];
}
- (void)_isim_setMinimized:(BOOL)m {
    if (m == _minimized) return;
    _minimized = m;
    NSLog(@"isim: tab bar %@", m ? @"minimized" : @"expanded");
    [UIView animateWithDuration:0.3 animations:^{
        self->_bar._isim_minimized = m;
        [self->_bar layoutIfNeeded];
        [self _isim_layoutContainer];
    }];
    [self _isim_updateAccessoryEnvironment];
}
- (void)setBottomAccessory:(UITabAccessory *)a { [self setBottomAccessory:a animated:NO]; }
- (void)setBottomAccessory:(UITabAccessory *)a animated:(BOOL)animated {
    if (a == _bottomAccessory) return;
    if (_bottomAccessory.contentView.superview == _accessoryView) [_bottomAccessory.contentView removeFromSuperview];
    _bottomAccessory = a;
    _bar._isim_hasAccessory = a != nil;
    [_bar setNeedsLayout];
    if (a && !_accessoryView) { _accessoryView = [__IsimTabAccessoryView new]; _accessoryView.accessibilityIdentifier = @"tab-accessory"; }
    if (a) [_accessoryView addSubview:a.contentView];
    [self _isim_updateAccessoryEnvironment];
    [self _isim_updateTabBar];
}
- (void)_isim_updateAccessoryEnvironment {
    UIView *v = _bottomAccessory.contentView;
    if (v) [v.traitOverrides setNSIntegerValue:_minimized ? UITabAccessoryEnvironmentInline : UITabAccessoryEnvironmentRegular forTrait:[UITraitTabAccessoryEnvironment class]];
}
- (BOOL)_isim_accessoryShown { return _bottomAccessory && !_barHidden && isim_ui_glass(); }
- (void)_isim_layoutAccessory {
    UIView *host = self.viewIfLoaded;
    if (!host || ![self _isim_accessoryShown]) { [_accessoryView removeFromSuperview]; return; }
    CGFloat W = host.bounds.size.width, inset = W > 600 ? (W - 560) / 2 : 21, barTop = _bar.frame.origin.y;
    CGRect f;
    if (tabbar_mode() >= 2) {                 /* iPad (top tab bar): at the bottom of the screen */
        CGFloat safeBottom = host.window ? isim_ui_safe_insets_for_rect(host, [host convertRect:host.bounds toView:nil]).bottom : isim_ui_device()->safe_bottom;
        f = CGRectMake(inset, host.bounds.size.height - safeBottom - 56, W - 2 * inset, 48);
    } else if (_minimized) f = CGRectMake(inset + 62 + 10, barTop + 7, W - 2 * inset - 62 - 10 - (_bar._isim_prominentItem ? 62 + 10 : 0), 48);   /* inline, beside the circle(s) */
    else f = CGRectMake(inset, barTop - 8 - 48, W - 2 * inset, 48);                                  /* expanded, above the bar */
    if (_accessoryView.superview != host) [host addSubview:_accessoryView];
    [host bringSubviewToFront:_accessoryView];
    _accessoryView.frame = f;
    _bottomAccessory.contentView.frame = CGRectMake(16, 0, f.size.width - 32, 48);
    [_accessoryView setNeedsDisplay];
}
/* the content area not covered by the tab bar or the sidebar (contentLayoutGuide) */
- (CGRect)_isim_contentArea {
    UIView *v = self.viewIfLoaded;
    if (!v) return CGRectZero;
    CGFloat side = [self _isim_sidebarWidth], top = 0, bottom = v.bounds.size.height;
    if (!_barHidden && _bar.superview == v) {
        if (CGRectIsEmpty(_bar.frame)) [v layoutIfNeeded];           /* not laid out yet (asked right after launch) */
        if (tabbar_mode() >= 2) top = CGRectGetMaxY(_bar.frame);      /* iPad: the bar at the top */
        else bottom = _bar.frame.origin.y;
    }
    return CGRectMake(side, top, v.bounds.size.width - side, fmax(0, bottom - top));
}
- (UILayoutGuide *)contentLayoutGuide {
    if (!_contentLayoutGuide) {
        _contentLayoutGuide = [UILayoutGuide new]; _contentLayoutGuide.identifier = @"UITabBarController-contentLayoutGuide";
        _contentLayoutGuide.owningView = self.view;
        __weak UITabBarController *ws = self;
        [_contentLayoutGuide _isim_setFrameProvider:^CGRect {
            UITabBarController *c = ws; UIView *v = c.viewIfLoaded;
            if (!v) return CGRectZero;
            return [c _isim_contentArea];
        }];
    }
    return _contentLayoutGuide;
}
- (void)loadView {
    __IsimContainerView *v = [[__IsimContainerView alloc] initWithFrame:UIScreen.mainScreen.bounds];
    v.owner = self; v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    v.backgroundColor = UIColor.systemBackgroundColor;
    self.view = v;
    [v addSubview:_bar];
    [self _isim_showSelected];
}
- (UITabBar *)tabBar { return _bar; }
- (NSArray *)viewControllers { return _vcs; }
- (NSArray<UIViewController *> *)_isim_visibleChildren { UIViewController *s = self.selectedViewController; return s ? @[s] : @[]; }
- (void)setViewControllers:(NSArray *)vcs { [self setViewControllers:vcs animated:NO]; }
- (void)setViewControllers:(NSArray *)vcs animated:(BOOL)a {
    if (!_settingTabs) { _tabs = nil; _barTabs = nil; _selectedTab = nil; }     /* the classic API replaces tabs */
    for (UIViewController *old in _vcs) if (![vcs containsObject:old]) { [old willMoveToParentViewController:nil]; [old.viewIfLoaded removeFromSuperview]; [old removeFromParentViewController]; }
    _vcs = [vcs copy] ?: @[];
    for (UIViewController *n in _vcs) if (n.parentViewController != self) { [self addChildViewController:n]; [n didMoveToParentViewController:self]; }
    [self _isim_refreshTabItems];
    [self _isim_showSelected];
}
- (void)_isim_refreshTabItems {
    NSMutableArray *items = [NSMutableArray array]; for (UIViewController *c in _vcs) [items addObject:c.tabBarItem];
    BOOL more = [self _isim_usesMore];
    if (more) { [items removeObjectsInRange:NSMakeRange(4, items.count - 4)]; [items addObject:self.moreNavigationController.tabBarItem]; }
    else if (_moreList || [self _isim_moreBorrowed]) { [self _isim_moreRestore]; _moreList = NO; [self.moreNavigationController.viewIfLoaded removeFromSuperview]; }
    _bar.items = items;
    if (_sel >= _vcs.count) _sel = 0;
    _bar.selectedItem = [self _isim_moreSelected] ? self.moreNavigationController.tabBarItem : _vcs.count ? ((UIViewController *)_vcs[_sel]).tabBarItem : nil;
    [self.moreNavigationController.viewControllers.firstObject _isim_reloadMore];
}
/* in the tab bar or the sidebar (UITab.hasVisiblePlacement) */
- (BOOL)_isim_tabIsPlaced:(UITab *)t {
    if (t.hidden || t.hiddenByDefault) return NO;
    if ([_barTabs indexOfObjectIdenticalTo:t] != NSNotFound) return YES;
    return [self _isim_sidebarShown] && (!t.parent || !t.parent.hidden);
}
/* ---- the More tab: more than five view controllers on iPhone (classic API) ---- */
- (BOOL)_isim_usesMore { return _vcs.count > 5 && tabbar_mode() < 2 && !_tabs.count; }
- (BOOL)_isim_moreSelected { return [self _isim_usesMore] && (_moreList || _sel >= 4); }
- (NSArray<UIViewController *> *)_isim_moreControllers { return [self _isim_usesMore] ? [_vcs subarrayWithRange:NSMakeRange(4, _vcs.count - 4)] : @[]; }
- (BOOL)_isim_moreBorrowed { return objc_getAssociatedObject(self, &kMoreBorrowed) != nil; }
/* a navigation controller chosen in More lends its stack to the More navigation controller; it gets it back when
   the list shows again or another one is chosen */
- (void)_isim_moreRestore {
    NSArray *b = objc_getAssociatedObject(self, &kMoreBorrowed);
    if (!b) return;
    objc_setAssociatedObject(self, &kMoreBorrowed, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    UINavigationController *more = self.moreNavigationController;
    if (more.viewControllers.count > 1) [more setViewControllers:@[more.viewControllers.firstObject] animated:NO];
    [(UINavigationController *)b[0] setViewControllers:b[1] animated:NO];
}
- (void)_isim_morePush:(UIViewController *)vc animated:(BOOL)animated {
    UINavigationController *more = self.moreNavigationController;
    [self _isim_moreRestore];
    UIViewController *list = more.viewControllers.firstObject;
    NSArray *stack = @[vc];
    if ([vc isKindOfClass:[UINavigationController class]]) {
        UINavigationController *nav = (UINavigationController *)vc;
        stack = nav.viewControllers;
        objc_setAssociatedObject(self, &kMoreBorrowed, @[nav, stack], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        [nav setViewControllers:@[] animated:NO];
    }
    [more setViewControllers:[@[list] arrayByAddingObjectsFromArray:stack] animated:animated];
}
/* the More list root reappeared (popped back to it) */
- (void)_isim_moreListShown {
    if (![self _isim_moreSelected]) return;
    [self _isim_moreRestore];
    _moreList = YES;
}
/* a row of the More list */
- (void)_isim_moreChose:(UIViewController *)vc {
    NSUInteger i = [_vcs indexOfObjectIdenticalTo:vc];
    if (i == NSNotFound) return;
    id<UITabBarControllerDelegate> d = self.delegate;
    if ([d respondsToSelector:@selector(tabBarController:shouldSelectViewController:)] && ![d tabBarController:self shouldSelectViewController:vc]) return;
    _sel = i; _moreList = NO;
    [self _isim_morePush:vc animated:YES];
    if ([d respondsToSelector:@selector(tabBarController:didSelectViewController:)]) [d tabBarController:self didSelectViewController:vc];
}
/* show the More navigation controller (its list, or with vc pushed) in place of the shown controller */
- (void)_isim_showMoreWith:(UIViewController *)vc {
    UIViewController *old = self.selectedViewController;
    BOOL visible = [self _isim_isVisible];
    UINavigationController *more = self.moreNavigationController;
    if (vc) { _sel = [_vcs indexOfObjectIdenticalTo:vc]; _moreList = NO; [self _isim_morePush:vc animated:NO]; }
    else { _moreList = YES; [self _isim_moreRestore]; }
    _bar.selectedItem = more.tabBarItem;
    if (old == more) return;
    if (visible) [old _isim_appear:NO];
    [old.viewIfLoaded removeFromSuperview];
    [self _isim_showSelected];
    if (visible) { [more _isim_appear:YES]; [more _isim_didAppear]; }
}
- (UINavigationController *)moreNavigationController {
    UINavigationController *m = objc_getAssociatedObject(self, &kMoreNav);
    if (!m) {
        __IsimMoreList *list = [__IsimMoreList new]; list.owner = self;
        m = [[UINavigationController alloc] initWithRootViewController:list];
        m.tabBarItem = [[UITabBarItem alloc] initWithTabBarSystemItem:UITabBarSystemItemMore tag:0];
        objc_setAssociatedObject(self, &kMoreNav, m, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        [self addChildViewController:m]; [m didMoveToParentViewController:self];
    }
    return m;
}
- (UIViewController *)selectedViewController {
    if ([self _isim_moreSelected]) return self.moreNavigationController;
    return _sel < _vcs.count ? _vcs[_sel] : nil;
}
- (void)setSelectedViewController:(UIViewController *)vc {
    if (vc == objc_getAssociatedObject(self, &kMoreNav) && [self _isim_usesMore]) { [self _isim_showMoreWith:nil]; return; }
    NSUInteger i = [_vcs indexOfObjectIdenticalTo:vc]; if (i != NSNotFound) self.selectedIndex = i;
}
- (NSUInteger)selectedIndex { return _moreList && [self _isim_usesMore] ? NSNotFound : _sel; }
- (void)setSelectedIndex:(NSUInteger)i {
    if (i < _barTabs.count && _selectedTab.parent != _barTabs[i] && _selectedTab != _barTabs[i]) _selectedTab = _barTabs[i];
    BOOL inMore = [self _isim_usesMore] && i >= 4 && i < _vcs.count;
    if (inMore) { if (i != _sel || _moreList || ![self _isim_moreBorrowed]) [self _isim_showMoreWith:_vcs[i]]; return; }
    BOOL wasMore = [self _isim_moreSelected];
    if (i >= _vcs.count || (i == _sel && !wasMore)) { _sel = MIN(i, _vcs.count ? _vcs.count - 1 : 0); [self _isim_layoutSidebar]; return; }
    UIViewController *old = self.selectedViewController;
    BOOL visible = [self _isim_isVisible];
    _sel = i; _moreList = NO;
    _bar.selectedItem = ((UIViewController *)_vcs[i]).tabBarItem;
    if (visible) [old _isim_appear:NO];
    [old.viewIfLoaded removeFromSuperview];
    [self _isim_showSelected];
    if (visible) { [self.selectedViewController _isim_appear:YES]; [self.selectedViewController _isim_didAppear]; }
}
- (void)tabBar:(UITabBar *)tb didSelectItem:(UITabBarItem *)item {
    UINavigationController *more = objc_getAssociatedObject(self, &kMoreNav);
    if (more && item == more.tabBarItem && [self _isim_usesMore]) {
        id<UITabBarControllerDelegate> d = self.delegate;
        if ([d respondsToSelector:@selector(tabBarController:shouldSelectViewController:)] && ![d tabBarController:self shouldSelectViewController:more]) {
            _bar.selectedItem = self.selectedViewController.tabBarItem; return;
        }
        if ([self _isim_moreSelected]) {                                                  /* tap again: back to the list */
            if ([self _isim_moreBorrowed]) [self _isim_moreRestore]; else [more popToRootViewControllerAnimated:YES];
            _moreList = YES;
        }
        else [self _isim_showMoreWith:nil];
        if ([d respondsToSelector:@selector(tabBarController:didSelectViewController:)]) [d tabBarController:self didSelectViewController:more];
        return;
    }
    NSUInteger i = 0;
    for (; i < _vcs.count; i++) if (((UIViewController *)_vcs[i]).tabBarItem == item) break;
    if (i >= _vcs.count) return;
    if (i < _barTabs.count) { [self _isim_userSelectedTab:_barTabs[i]]; return; }
    UIViewController *vc = _vcs[i];
    if ([self.delegate respondsToSelector:@selector(tabBarController:shouldSelectViewController:)] && ![self.delegate tabBarController:self shouldSelectViewController:vc]) {
        _bar.selectedItem = self.selectedViewController.tabBarItem; return;
    }
    if (i == _sel && [vc isKindOfClass:[UINavigationController class]]) [(UINavigationController *)vc popToRootViewControllerAnimated:YES];   /* tap again: back to the root */
    self.selectedIndex = i;
    if ([self.delegate respondsToSelector:@selector(tabBarController:didSelectViewController:)]) [self.delegate tabBarController:self didSelectViewController:vc];
}

/* ---- iOS 18 tabs ---- */
- (NSArray<UITab *> *)tabs { return _tabs ?: @[]; }
- (void)setTabs:(NSArray<UITab *> *)tabs { [self setTabs:tabs animated:NO]; }
static void adopt_tab(UITab *t, UITabBarController *c, UITabGroup *parent) {
    t.tabBarController = c; t.parent = parent;
    if ([t isKindOfClass:[UITabGroup class]]) for (UITab *k in ((UITabGroup *)t).children) adopt_tab(k, c, (UITabGroup *)t);
}
- (void)setTabs:(NSArray<UITab *> *)tabs animated:(BOOL)a {
    _tabs = [tabs copy] ?: @[];
    for (UITab *t in _tabs) adopt_tab(t, self, nil);
    if (_selectedTab && ![self tabForIdentifier:_selectedTab.identifier]) _selectedTab = nil;
    [self _isim_tabsChanged];
}
- (UITab *)tabForIdentifier:(NSString *)identifier {
    for (UITab *t in _tabs) {
        if ([t.identifier isEqualToString:identifier]) return t;
        if ([t isKindOfClass:[UITabGroup class]]) { UITab *f = [(UITabGroup *)t tabForIdentifier:identifier]; if (f) return f; }
    }
    return nil;
}
/* the bar: the visible top-level tabs (sidebar-only ones live in the sidebar); providers make their controllers */
/* ---- iOS 27: batch updates, the prominent tab, sidebar availability ---- */
- (void)performBatchUpdates:(void (NS_NOESCAPE ^)(void))updates {
    _batching++;
    if (updates) updates();
    if (--_batching > 0 || !_batchPending) return;
    _batchPending = NO;
    NSLog(@"isim: tab bar batch update");
    [UIView animateWithDuration:0.3 animations:^{ [self _isim_tabsChanged]; [self.viewIfLoaded layoutIfNeeded]; [self->_bar layoutIfNeeded]; }];
}
- (void)setProminentTabIdentifier:(NSString *)i { [self setProminentTabIdentifier:i animated:NO]; }
- (void)setProminentTabIdentifier:(NSString *)i animated:(BOOL)animated {
    _prominentTabIdentifier = [i copy];
    if (animated) [UIView animateWithDuration:0.3 animations:^{ [self _isim_updateProminent]; [self->_bar layoutIfNeeded]; }];
    else [self _isim_updateProminent];
}
/* the tab on its own circle (iOS 26+, like SwiftUI's search / prominent roles): the named one (iOS 27), else the search
   tab; only a tab in the bar */
- (UITab *)_isim_prominentTab {
    UITab *t = _prominentTabIdentifier ? [self tabForIdentifier:_prominentTabIdentifier] : nil;
    if (!_prominentTabIdentifier) for (UITab *x in _barTabs) if ([x isKindOfClass:[UISearchTab class]]) t = x;
    return t && [_barTabs indexOfObjectIdenticalTo:t] != NSNotFound ? t : nil;
}
- (void)_isim_updateProminent {
    UITab *t = [self _isim_prominentTab];
    _bar._isim_prominentItem = t._isim_item;
    [_bar setNeedsLayout]; isim_ui_set_needs_display();
}
- (BOOL)_isim_sidebarAvailable {
    return _tabs.count && _mode == UITabBarControllerModeTabSidebar && UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad && isim_ui_os_major() >= 18;
}
- (void)_isim_checkSidebarAvailability {
    BOOL a = [self _isim_sidebarAvailable];
    if (a == _lastSidebarAvailable) return;
    _lastSidebarAvailable = a;
    id<UITabBarControllerSidebarDelegate> d = self.sidebar.delegate;
    if ([d respondsToSelector:@selector(tabBarController:sidebarAvailabilityDidChange:)]) [d tabBarController:self sidebarAvailabilityDidChange:self.sidebar];
}
- (void)_isim_tabsChanged {
    if (!_tabs) return;
    if (_batching) { _batchPending = YES; return; }
    NSMutableArray *bar = [NSMutableArray array], *vcs = [NSMutableArray array];
    NSArray<UITab *> *top = _tabs;
    NSArray<NSString *> *compactIds = self.compactTabIdentifiers;       /* iOS 18: the compact bar's own tabs */
    if (compactIds && tabbar_mode() < 2) {
        NSMutableArray *c = [NSMutableArray array];
        for (NSString *i in compactIds) { UITab *t = [self tabForIdentifier:i]; if (t && ![c containsObject:t]) [c addObject:t]; }
        top = c;
    }
    for (UITab *t in top) {
        if (t.hidden || t.hiddenByDefault || t.preferredPlacement == UITabPlacementSidebarOnly) continue;
        UIViewController *vc = t.viewController ?: [UIViewController new];
        vc.tabBarItem = t._isim_item;
        [bar addObject:t]; [vcs addObject:vc];
    }
    NSUInteger sel = _selectedTab ? [bar indexOfObjectIdenticalTo:_selectedTab] : 0;
    if (sel == NSNotFound && _selectedTab.parent) sel = [bar indexOfObjectIdenticalTo:_selectedTab.parent];
    _barTabs = bar;
    _settingTabs = YES;
    _sel = sel == NSNotFound ? 0 : sel;
    [self setViewControllers:vcs animated:NO];
    _settingTabs = NO;
    if (!_selectedTab && bar.count) _selectedTab = bar[_sel];
    [self _isim_layoutSidebar];
    [self _isim_updateProminent];
    [self _isim_checkSidebarAvailability];
}
- (UITab *)selectedTab { return _selectedTab; }
- (void)setSelectedTab:(UITab *)t {
    if (!t || ![self tabForIdentifier:t.identifier]) return;
    _selectedTab = t;
    if (t.parent) { [t.parent _isim_setSelectedChildQuiet:t]; [self _isim_groupSelectionChanged:t.parent]; }
    UITab *top = t.parent ?: t;
    NSUInteger i = [_barTabs indexOfObjectIdenticalTo:t];             /* (a compact tab may be a group's child) */
    if (i == NSNotFound) i = [_barTabs indexOfObjectIdenticalTo:top];
    if (i != NSNotFound) self.selectedIndex = i;
    [self _isim_layoutSidebar];
}
/* a group's selected child changed: its managing navigation controller shows that child */
- (void)_isim_groupSelectionChanged:(UITabGroup *)g {
    NSUInteger i = [_barTabs indexOfObjectIdenticalTo:g];
    if (i == NSNotFound || i >= _vcs.count) { [self _isim_layoutSidebar]; return; }
    UIViewController *vc = g.viewController;
    if (vc && vc != _vcs[i]) { NSMutableArray *a = [_vcs mutableCopy]; a[i] = vc; vc.tabBarItem = g._isim_item; _settingTabs = YES; [self setViewControllers:a animated:NO]; _settingTabs = NO; }
    [self _isim_layoutSidebar];
}
/* a tab chosen in the bar or the sidebar: the delegate may refuse it, then is told (with the previous tab) */
- (void)_isim_userSelectedTab:(UITab *)t {
    id<UITabBarControllerDelegate> d = self.delegate;
    if ([d respondsToSelector:@selector(tabBarController:shouldSelectTab:)] && ![d tabBarController:self shouldSelectTab:t]) {
        _bar.selectedItem = self.selectedViewController.tabBarItem; return;
    }
    UITab *prev = _selectedTab;
    if (t == prev && !t.parent && [t.viewController isKindOfClass:[UINavigationController class]]) [(UINavigationController *)t.viewController popToRootViewControllerAnimated:YES];
    self.selectedTab = t;
    if ([t isKindOfClass:[UISearchTab class]] && ((UISearchTab *)t).automaticallyActivatesSearch) {   /* the search field comes up */
        UIViewController *vc = t.viewController;
        if ([vc isKindOfClass:[UINavigationController class]]) vc = ((UINavigationController *)vc).topViewController;
        UISearchController *sc = vc.navigationItem.searchController;
        if (sc) dispatch_async(dispatch_get_main_queue(), ^{ sc.active = YES; });
    }
    if ([d respondsToSelector:@selector(tabBarController:didSelectTab:previousTab:)]) [d tabBarController:self didSelectTab:t previousTab:prev];
    if ([d respondsToSelector:@selector(tabBarController:didSelectViewController:)]) [d tabBarController:self didSelectViewController:self.selectedViewController];
}
- (UITabBarControllerMode)mode { return _mode; }
- (void)setMode:(UITabBarControllerMode)m { _mode = m; [self _isim_sidebarChanged]; }
- (UITabBarControllerSidebar *)sidebar {
    if (!_sidebar) { _sidebar = [UITabBarControllerSidebar new]; _sidebar.tabBarController = self; }
    return _sidebar;
}
- (BOOL)isTabBarHidden { return _tabBarHiddenFlag; }
- (void)setTabBarHidden:(BOOL)h { [self setTabBarHidden:h animated:NO]; }
- (void)setTabBarHidden:(BOOL)h animated:(BOOL)a { _tabBarHiddenFlag = h; [self _isim_updateTabBar]; }
/* the sidebar shows on iPad in tabSidebar mode while it is not hidden */
- (BOOL)_isim_sidebarShown {
    return _tabs.count && _mode == UITabBarControllerModeTabSidebar && !self.sidebar.hidden && UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad && isim_ui_os_major() >= 18;
}
- (void)_isim_sidebarChanged { [self _isim_updateTabBar]; [self _isim_layoutSidebar]; [self.viewIfLoaded setNeedsLayout]; [self _isim_checkSidebarAvailability]; }
- (CGFloat)_isim_sidebarWidth { return [self _isim_sidebarShown] ? 320 : 0; }
- (void)_isim_layoutSidebar {
    UIView *host = self.viewIfLoaded;
    if (!host) return;
    if (![self _isim_sidebarShown]) { [_sidebarView removeFromSuperview]; _sidebarView = nil; [self _isim_sidebarDisplaying:@[]]; return; }
    if (!_sidebarView) { _sidebarView = [__IsimSidebar new]; _sidebarView.owner = self; _sidebarView.accessibilityIdentifier = @"tab-sidebar"; }
    if (_sidebarView.superview != host) [host addSubview:_sidebarView];
    BOOL glass = isim_ui_glass();
    CGFloat safeTop = host.window ? isim_ui_safe_insets_for_rect(host, [host convertRect:host.bounds toView:nil]).top : isim_ui_device()->safe_top;
    _sidebarView.frame = glass ? CGRectMake(8, safeTop + 8, 320 - 16, host.bounds.size.height - safeTop - 16) : CGRectMake(0, 0, 320, host.bounds.size.height);
    _sidebarView.layer.cornerRadius = glass ? 24 : 0; _sidebarView.layer.cornerCurve = kCACornerCurveContinuous;
    _sidebarView.backgroundColor = nil;
    for (UIView *s in _sidebarView.subviews) [s removeFromSuperview];
    __block CGFloat y = glass ? 12 : safeTop + 12; CGFloat w = _sidebarView.bounds.size.width;
    UITabBarControllerSidebar *sb = self.sidebar;
    id<UITabBarControllerSidebarDelegate> sd = sb.delegate;
    NSMutableArray<UITab *> *shown = [NSMutableArray array];        /* the tabs whose rows are on screen after this layout */
    /* iOS 18 sidebar items: the delegate's item for a tab or an action; its list content's text and image are drawn */
    void (^row)(UITab *, UIAction *, BOOL) = ^(UITab *t, UIAction *action, BOOL header) {
        __IsimSidebarRow *r = [[__IsimSidebarRow alloc] initWithFrame:CGRectMake(0, y, w, header ? 36 : 44)];
        r.tab = t; r.action = action; r.header = header;
        r.on = t && !header && (t == self->_selectedTab || (!t.parent && t == self->_selectedTab.parent && ![t isKindOfClass:[UITabGroup class]]));
        if (!header && [sd respondsToSelector:@selector(tabBarController:sidebar:itemForRequest:)]) {
            UITabSidebarItem *item = [sd tabBarController:self sidebar:sb itemForRequest:[UITabSidebarItemRequest _isim_requestForTab:t action:action]];
            if (item && [sd respondsToSelector:@selector(tabBarController:sidebar:updateItem:)]) [sd tabBarController:self sidebar:sb updateItem:item];
            id cc = item.contentConfiguration;
            if ([cc isKindOfClass:[UIListContentConfiguration class]]) { r.title = [cc text]; r.image = [cc image]; }
            r.fill = item.backgroundConfiguration.backgroundColor;
        }
        if (t && !header) [shown addObject:t];
        r.accessibilityIdentifier = [@"sidebar-" stringByAppendingString:t ? t.identifier : action.identifier ?: action.title ?: @""];
        r.accessibilityLabel = r.title ?: t ? t.title : action.title;
        [r addTarget:self action:@selector(_isim_sidebarTapped:) forControlEvents:UIControlEventTouchUpInside];
        [self->_sidebarView addSubview:r];
        y += r.frame.size.height;
    };
    UILabel *(^note)(id) = ^UILabel *(id cfg) {      /* the header / footer content (a list configuration's text) */
        if (![cfg isKindOfClass:[UIListContentConfiguration class]] || ![cfg text].length) return nil;
        UILabel *l = [[UILabel alloc] initWithFrame:CGRectMake(20, y, w - 40, 22)];
        l.text = [cfg text]; l.font = [UIFont systemFontOfSize:13]; l.textColor = UIColor.secondaryLabelColor;
        [self->_sidebarView addSubview:l]; y += 30;
        return l;
    };
    note(sb.headerContentConfiguration).accessibilityIdentifier = @"sidebar-header";
    for (UITab *t in _tabs) {
        if (t.hidden || t.hiddenByDefault) continue;
        if ([t isKindOfClass:[UITabGroup class]]) {
            UITabGroup *g = (UITabGroup *)t;
            y += 8; row(t, nil, YES);
            for (UITab *c in g.displayOrder) if (!c.hidden && !c.hiddenByDefault) row(c, nil, NO);
            for (UIAction *a in g.sidebarActions) row(nil, a, NO);
        } else row(t, nil, NO);
    }
    note(sb.footerContentConfiguration).accessibilityIdentifier = @"sidebar-footer";
    UIView *bottom = sb.bottomBarView;
    if (bottom) {
        CGFloat bh = bottom.bounds.size.height > 0 ? bottom.bounds.size.height : 44;
        bottom.frame = CGRectMake(0, _sidebarView.bounds.size.height - bh - 8, w, bh);
        [_sidebarView addSubview:bottom];
    }
    [self _isim_sidebarDisplaying:shown];
    if (glass) isim_ui_set_needs_display();
}
/* tells the sidebar delegate which tabs' rows came on screen and which went away */
static char kSidebarShown;
- (void)_isim_sidebarDisplaying:(NSArray<UITab *> *)now {
    UITabBarControllerSidebar *sb = self.sidebar; id<UITabBarControllerSidebarDelegate> sd = sb.delegate;
    NSArray<UITab *> *before = objc_getAssociatedObject(self, &kSidebarShown) ?: @[];
    for (UITab *t in before) if (![now containsObject:t] && [sd respondsToSelector:@selector(tabBarController:sidebar:didEndDisplayingTab:)]) [sd tabBarController:self sidebar:sb didEndDisplayingTab:t];
    for (UITab *t in now) if (![before containsObject:t] && [sd respondsToSelector:@selector(tabBarController:sidebar:willBeginDisplayingTab:)]) [sd tabBarController:self sidebar:sb willBeginDisplayingTab:t];
    objc_setAssociatedObject(self, &kSidebarShown, [now copy], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}
- (void)_isim_sidebarTapped:(__IsimSidebarRow *)r {
    if (r.action) { [r.action setSender:r]; UIActionHandler h = [r.action valueForKey:@"handler"]; if (h) h(r.action); return; }
    if (r.header) {
        if ([r.tab isKindOfClass:[UITabGroup class]] && (((UITabGroup *)r.tab).isSidebarDestination || [r.tab viewController])) [self _isim_userSelectedTab:r.tab];
        return;
    }
    [self _isim_userSelectedTab:r.tab];
}
- (void)_isim_showSelected {
    UIView *host = self.viewIfLoaded; UIViewController *s = self.selectedViewController;
    if (!host || !s) return;
    UIView *v = s.view;
    CGFloat side = [self _isim_sidebarWidth];
    v.frame = CGRectMake(side, 0, host.bounds.size.width - side, host.bounds.size.height); v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    if (v.superview != host) [host insertSubview:v belowSubview:_bar];
    [self _isim_updateTabBar];
}
/* the bar hides under a pushed controller with hidesBottomBarWhenPushed, with isTabBarHidden, or for the sidebar */
- (void)_isim_updateTabBar {
    UIViewController *s = self.selectedViewController;
    BOOL hide = _tabBarHiddenFlag || [self _isim_sidebarShown];
    if ([s isKindOfClass:[UINavigationController class]]) for (UIViewController *c in ((UINavigationController *)s).viewControllers) if (c != ((UINavigationController *)s).viewControllers.firstObject && c.hidesBottomBarWhenPushed) hide = YES;
    _barHidden = hide;
    _bar.hidden = hide;
    int mode = tabbar_mode();                 /* iPad top bar (iOS 18+): sits in the navigation bar row, no bottom inset */
    CGFloat accessory = _bottomAccessory && !hide && isim_ui_glass() ? 56 : 0;   /* iOS 26: the accessory above the bar */
    NSArray *all = _vcs; UIViewController *more = objc_getAssociatedObject(self, &kMoreNav);
    if (more) all = [all arrayByAddingObject:more];
    CGFloat bottom = mode == 1 ? MAX(49, 70 - isim_ui_device()->safe_bottom) : 49;
    for (UIViewController *c in all) c.additionalSafeAreaInsets = UIEdgeInsetsMake(0, 0, (hide || mode >= 2 ? 0 : bottom) + accessory, 0);
    [self.viewIfLoaded setNeedsLayout];
}
- (void)_isim_layoutContainer {
    UIView *host = self.viewIfLoaded; if (!host) return;
    CGFloat H = host.bounds.size.height, W = host.bounds.size.width;
    CGFloat safeBottom = isim_ui_safe_insets_for_rect(host, [host convertRect:host.bounds toView:nil]).bottom;
    if (!host.window) safeBottom = isim_ui_device()->safe_bottom;
    if (tabbar_mode() >= 2) {                 /* iPadOS 18+: a capsule centered at the top */
        CGFloat safeTop = host.window ? isim_ui_safe_insets_for_rect(host, [host convertRect:host.bounds toView:nil]).top : isim_ui_device()->safe_top;
        NSUInteger n = MAX(1, MIN(_bar.items.count, 5));
        CGFloat bw = fmin(W - 240, 8 + n * 112);
        _bar.frame = CGRectMake(round((W - bw) / 2), safeTop + 3, bw, 44);
    } else {
        CGFloat height = tabbar_mode() == 1 ? MAX(70, 49 + safeBottom) : 49 + safeBottom;
        _bar.frame = CGRectMake(0, H - height, W, height);
    }
    [host bringSubviewToFront:_bar];
    CGFloat side = [self _isim_sidebarWidth];
    self.selectedViewController.viewIfLoaded.frame = CGRectMake(side, 0, W - side, H);
    [self _isim_layoutSidebar];
    [self _isim_layoutAccessory];
    if (_sidebarView) [host bringSubviewToFront:_sidebarView];
}
/* the sidebar's frame in window coordinates when shown (UIBackgroundExtensionView reaches under it) */
- (CGRect)_isim_sidebarFrameInWindow { return _sidebarView.window ? [_sidebarView convertRect:_sidebarView.bounds toView:nil] : CGRectNull; }
@end

/* ======== UINavigationExtras.h: members from the documentation sweep (#9) ======== */
static char kLandscapeImage, kLandscapeInsets, kLargeImage, kLargeInsets, kImageInsets;
static id assoc(id o, const void *k) { return objc_getAssociatedObject(o, k); }
static void set_assoc(id o, const void *k, id v) { objc_setAssociatedObject(o, k, v, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
static UIEdgeInsets insets_of(id o, const void *k) { NSValue *v = assoc(o, k); return v ? v.UIEdgeInsetsValue : UIEdgeInsetsZero; }
@implementation UIBarItem (UIBarItemExtras)
- (UIImage *)landscapeImagePhone { return assoc(self, &kLandscapeImage); }
- (void)setLandscapeImagePhone:(UIImage *)i { set_assoc(self, &kLandscapeImage, i); }
- (UIEdgeInsets)landscapeImagePhoneInsets { return insets_of(self, &kLandscapeInsets); }
- (void)setLandscapeImagePhoneInsets:(UIEdgeInsets)i { set_assoc(self, &kLandscapeInsets, [NSValue valueWithUIEdgeInsets:i]); }
- (UIImage *)largeContentSizeImage { return assoc(self, &kLargeImage); }
- (void)setLargeContentSizeImage:(UIImage *)i { set_assoc(self, &kLargeImage, i); }
- (UIEdgeInsets)largeContentSizeImageInsets { return insets_of(self, &kLargeInsets); }
- (void)setLargeContentSizeImageInsets:(UIEdgeInsets)i { set_assoc(self, &kLargeInsets, [NSValue valueWithUIEdgeInsets:i]); }
- (UIEdgeInsets)imageInsets { return insets_of(self, &kImageInsets); }
- (void)setImageInsets:(UIEdgeInsets)i { set_assoc(self, &kImageInsets, [NSValue valueWithUIEdgeInsets:i]); }
@end

/* per state / metrics values, keyed "<what>.<state>.<metrics>" */
static char kMetrics, kPossibleTitles, kSymbolAnimation, kMenuRepresentation, kPaddingRemoved, kItemSelected, kChangesSelection, kMenuOrder, kItemIdentifier;
static NSMutableDictionary *metrics_of(id o) {
    NSMutableDictionary *d = assoc(o, &kMetrics);
    if (!d) { d = [NSMutableDictionary dictionary]; set_assoc(o, &kMetrics, d); }
    return d;
}
static NSString *metrics_key(NSString *what, NSUInteger state, NSInteger m) { return [NSString stringWithFormat:@"%@.%lu.%ld", what, (unsigned long)state, (long)m]; }
/* a bar button item as a popover anchor: its button (or custom view) on screen */
@implementation UIBarButtonItem (UIPopoverPresentationControllerSourceItem)
- (CGRect)frameInView:(UIView *)ref {
    if (self.customView.window) return [self.customView convertRect:self.customView.bounds toView:ref];
    NSMutableArray *stack = [NSMutableArray arrayWithObject:ref.window ?: ref];
    while (stack.count) {
        UIView *v = stack.lastObject; [stack removeLastObject];
        if ([v isKindOfClass:[__IsimBarButton class]] && ((__IsimBarButton *)v).item == self) return [v convertRect:v.bounds toView:ref];
        [stack addObjectsFromArray:v.subviews];
    }
    return CGRectNull;
}
@end
@implementation UIBarButtonItem (UIBarButtonItemExtras)
+ (instancetype)fixedSpaceItem { return [self fixedSpaceItemOfWidth:0]; }
- (UIBarButtonItemGroup *)creatingFixedGroup { return [UIBarButtonItemGroup fixedGroupWithRepresentativeItem:nil items:@[self]]; }
- (UIBarButtonItemGroup *)creatingMovableGroupWithCustomizationIdentifier:(NSString *)i {
    return [UIBarButtonItemGroup movableGroupWithCustomizationIdentifier:i representativeItem:nil items:@[self]];
}
- (UIBarButtonItemGroup *)creatingOptionalGroupWithCustomizationIdentifier:(NSString *)i inDefaultCustomization:(BOOL)d {
    return [UIBarButtonItemGroup optionalGroupWithCustomizationIdentifier:i inDefaultCustomization:d representativeItem:nil items:@[self]];
}
- (instancetype)initWithImage:(UIImage *)image landscapeImagePhone:(UIImage *)landscape style:(UIBarButtonItemStyle)style target:(id)target action:(SEL)action {
    if ((self = [self initWithImage:image style:style target:target action:action])) self.landscapeImagePhone = landscape;
    return self;
}
- (instancetype)initWithTitle:(NSString *)title image:(UIImage *)image target:(id)target action:(SEL)action menu:(UIMenu *)menu {
    if ((self = [self init])) { self.title = title; self.image = image; self.target = target; self.action = action; self.menu = menu; }
    return self;
}
- (instancetype)initWithCoder:(NSCoder *)coder { return [self init]; }
- (BOOL)isSelected { return [assoc(self, &kItemSelected) boolValue]; }
- (void)setSelected:(BOOL)s { set_assoc(self, &kItemSelected, @(s)); }
- (BOOL)changesSelectionAsPrimaryAction { return [assoc(self, &kChangesSelection) boolValue]; }
- (void)setChangesSelectionAsPrimaryAction:(BOOL)c { set_assoc(self, &kChangesSelection, @(c)); }
- (UIContextMenuConfigurationElementOrder)preferredMenuElementOrder { return [assoc(self, &kMenuOrder) integerValue]; }
- (void)setPreferredMenuElementOrder:(UIContextMenuConfigurationElementOrder)o { set_assoc(self, &kMenuOrder, @(o)); }
- (NSString *)identifier { return assoc(self, &kItemIdentifier); }
- (void)setIdentifier:(NSString *)i { set_assoc(self, &kItemIdentifier, [i copy]); }
- (void)setBackgroundImage:(UIImage *)i forState:(UIControlState)s barMetrics:(UIBarMetrics)m { metrics_of(self)[metrics_key(@"bg", s, m)] = i ?: NSNull.null; }
- (UIImage *)backgroundImageForState:(UIControlState)s barMetrics:(UIBarMetrics)m { id i = metrics_of(self)[metrics_key(@"bg", s, m)]; return [i isKindOfClass:[UIImage class]] ? i : nil; }
- (void)setBackgroundImage:(UIImage *)i forState:(UIControlState)s style:(UIBarButtonItemStyle)st barMetrics:(UIBarMetrics)m {
    metrics_of(self)[metrics_key([NSString stringWithFormat:@"bg%ld", (long)st], s, m)] = i ?: NSNull.null;
}
- (UIImage *)backgroundImageForState:(UIControlState)s style:(UIBarButtonItemStyle)st barMetrics:(UIBarMetrics)m {
    id i = metrics_of(self)[metrics_key([NSString stringWithFormat:@"bg%ld", (long)st], s, m)]; return [i isKindOfClass:[UIImage class]] ? i : nil;
}
- (NSSet<NSString *> *)possibleTitles { return assoc(self, &kPossibleTitles); }
- (void)setPossibleTitles:(NSSet<NSString *> *)t { set_assoc(self, &kPossibleTitles, [t copy]); }
- (void)setBackButtonBackgroundImage:(UIImage *)i forState:(UIControlState)s barMetrics:(UIBarMetrics)m { metrics_of(self)[metrics_key(@"backbg", s, m)] = i ?: NSNull.null; }
- (UIImage *)backButtonBackgroundImageForState:(UIControlState)s barMetrics:(UIBarMetrics)m {
    id i = metrics_of(self)[metrics_key(@"backbg", s, m)]; return [i isKindOfClass:[UIImage class]] ? i : nil;
}
- (void)setBackButtonTitlePositionAdjustment:(UIOffset)a forBarMetrics:(UIBarMetrics)m { metrics_of(self)[metrics_key(@"backtitle", 0, m)] = [NSValue valueWithUIOffset:a]; }
- (UIOffset)backButtonTitlePositionAdjustmentForBarMetrics:(UIBarMetrics)m { NSValue *v = metrics_of(self)[metrics_key(@"backtitle", 0, m)]; return v ? v.UIOffsetValue : UIOffsetZero; }
- (void)setBackButtonBackgroundVerticalPositionAdjustment:(CGFloat)a forBarMetrics:(UIBarMetrics)m { metrics_of(self)[metrics_key(@"backbgy", 0, m)] = @(a); }
- (CGFloat)backButtonBackgroundVerticalPositionAdjustmentForBarMetrics:(UIBarMetrics)m { return [metrics_of(self)[metrics_key(@"backbgy", 0, m)] doubleValue]; }
- (void)setBackgroundVerticalPositionAdjustment:(CGFloat)a forBarMetrics:(UIBarMetrics)m { metrics_of(self)[metrics_key(@"bgy", 0, m)] = @(a); }
- (CGFloat)backgroundVerticalPositionAdjustmentForBarMetrics:(UIBarMetrics)m { return [metrics_of(self)[metrics_key(@"bgy", 0, m)] doubleValue]; }
- (void)setTitlePositionAdjustment:(UIOffset)a forBarMetrics:(UIBarMetrics)m { metrics_of(self)[metrics_key(@"title", 0, m)] = [NSValue valueWithUIOffset:a]; }
- (UIOffset)titlePositionAdjustmentForBarMetrics:(UIBarMetrics)m { NSValue *v = metrics_of(self)[metrics_key(@"title", 0, m)]; return v ? v.UIOffsetValue : UIOffsetZero; }
- (BOOL)isSymbolAnimationEnabled { NSNumber *n = assoc(self, &kSymbolAnimation); return n ? n.boolValue : YES; }
- (void)setSymbolAnimationEnabled:(BOOL)e { set_assoc(self, &kSymbolAnimation, @(e)); }
- (UIMenuElement *)menuRepresentation { return assoc(self, &kMenuRepresentation); }
- (void)setMenuRepresentation:(UIMenuElement *)m { set_assoc(self, &kMenuRepresentation, [m copy]); }
- (BOOL)isPaddingRemoved { return [assoc(self, &kPaddingRemoved) boolValue]; }
- (void)setPaddingRemoved:(BOOL)r { set_assoc(self, &kPaddingRemoved, @(r)); bar_item_changed(self); }
@end

/* customizable groups: 0 plain, 1 fixed, 2 movable, 3 optional; an optional group left out of the default
   customization is not shown */
static char kGroupKind, kGroupIdentifier, kGroupInDefault, kAlwaysAvailable;
@implementation UIBarButtonItemGroup (UIBarButtonItemGroupExtras)
+ (UIBarButtonItemGroup *)_isim_group:(int)kind identifier:(NSString *)i inDefault:(BOOL)d representative:(UIBarButtonItem *)r items:(NSArray *)items {
    UIBarButtonItemGroup *g = [[UIBarButtonItemGroup alloc] initWithBarButtonItems:items representativeItem:r];
    set_assoc(g, &kGroupKind, @(kind)); set_assoc(g, &kGroupIdentifier, [i copy]); set_assoc(g, &kGroupInDefault, @(d));
    return g;
}
+ (UIBarButtonItemGroup *)fixedGroupWithRepresentativeItem:(UIBarButtonItem *)r items:(NSArray<UIBarButtonItem *> *)items {
    return [self _isim_group:1 identifier:nil inDefault:YES representative:r items:items];
}
+ (UIBarButtonItemGroup *)movableGroupWithCustomizationIdentifier:(NSString *)i representativeItem:(UIBarButtonItem *)r items:(NSArray<UIBarButtonItem *> *)items {
    return [self _isim_group:2 identifier:i inDefault:YES representative:r items:items];
}
+ (UIBarButtonItemGroup *)optionalGroupWithCustomizationIdentifier:(NSString *)i inDefaultCustomization:(BOOL)d representativeItem:(UIBarButtonItem *)r
                                                              items:(NSArray<UIBarButtonItem *> *)items {
    return [self _isim_group:3 identifier:i inDefault:d representative:r items:items];
}
+ (UIBarButtonItemGroup *)groupWithFixedSpace { return [self fixedGroupWithRepresentativeItem:nil items:@[[UIBarButtonItem fixedSpaceItem]]]; }
- (BOOL)_isim_leftOutOfCustomization { return [assoc(self, &kGroupKind) intValue] == 3 && ![assoc(self, &kGroupInDefault) boolValue]; }
- (BOOL)alwaysAvailable { return [assoc(self, &kAlwaysAvailable) boolValue]; }
- (void)setAlwaysAvailable:(BOOL)a { set_assoc(self, &kAlwaysAvailable, @(a)); }
- (UIMenuElement *)menuRepresentation { return assoc(self, &kMenuRepresentation); }
- (void)setMenuRepresentation:(UIMenuElement *)m { set_assoc(self, &kMenuRepresentation, [m copy]); }
@end

/* ---- the navigation bar ---- */
static char kPreferredBehavioral, kTitleMenuViews, kRenameField;
@interface __IsimRenameField : UITextField <UITextFieldDelegate>
@property (nonatomic, weak) UINavigationItem *item;
@property (nonatomic, weak) UINavigationBar *bar;
@end
@implementation UINavigationBar (UINavigationBarExtras)
- (UIBehavioralStyle)preferredBehavioralStyle { return [assoc(self, &kPreferredBehavioral) unsignedIntegerValue]; }
- (void)setPreferredBehavioralStyle:(UIBehavioralStyle)s { set_assoc(self, &kPreferredBehavioral, @(s)); }
- (UIBehavioralStyle)behavioralStyle { return UIBehavioralStylePad; }
- (UINavigationBarNSToolbarSection)currentNSToolbarSection { return UINavigationBarNSToolbarSectionNone; }
- (UIBarMetrics)_isim_metrics { return self.traitCollection.verticalSizeClass == UIUserInterfaceSizeClassCompact ? UIBarMetricsCompact : UIBarMetricsDefault; }
- (void)setTitleVerticalPositionAdjustment:(CGFloat)a forBarMetrics:(UIBarMetrics)m { metrics_of(self)[metrics_key(@"titley", 0, m)] = @(a); [self setNeedsLayout]; }
- (CGFloat)titleVerticalPositionAdjustmentForBarMetrics:(UIBarMetrics)m { return [metrics_of(self)[metrics_key(@"titley", 0, m)] doubleValue]; }
- (CGFloat)_isim_titleVerticalAdjustment {
    NSNumber *n = metrics_of(self)[metrics_key(@"titley", 0, [self _isim_metrics])] ?: metrics_of(self)[metrics_key(@"titley", 0, UIBarMetricsDefault)];
    return n.doubleValue;
}
- (void)setBackgroundImage:(UIImage *)i forBarMetrics:(UIBarMetrics)m { [self setBackgroundImage:i forBarPosition:UIBarPositionAny barMetrics:m]; }
- (UIImage *)backgroundImageForBarMetrics:(UIBarMetrics)m { return [self backgroundImageForBarPosition:UIBarPositionAny barMetrics:m]; }
- (void)setBackgroundImage:(UIImage *)i forBarPosition:(UIBarPosition)p barMetrics:(UIBarMetrics)m {
    NSString *k = metrics_key(@"bg", p, m);
    if (i) metrics_of(self)[k] = i; else [metrics_of(self) removeObjectForKey:k];
    [self setNeedsLayout];
}
- (UIImage *)backgroundImageForBarPosition:(UIBarPosition)p barMetrics:(UIBarMetrics)m { return metrics_of(self)[metrics_key(@"bg", p, m)]; }
/* the image for the bar's place (top attached under the status bar in a navigation controller), else for any place;
   compact metrics fall back to the default ones */
- (UIImage *)_isim_legacyBackgroundImage {
    NSMutableDictionary *d = assoc(self, &kMetrics);
    if (!d.count) return nil;
    UIBarPosition p = self._isim_back ? UIBarPositionTopAttached : UIBarPositionTop;
    UIBarMetrics m = [self _isim_metrics];
    UIImage *bg = nil;
    for (int i = 0; i < 4 && !bg; i++) bg = d[metrics_key(@"bg", i & 1 ? UIBarPositionAny : p, i < 2 ? m : UIBarMetricsDefault)];
    return bg;
}
/* the title menu: a chevron after the title, and a control over the title that opens the provider's menu */
- (void)_isim_layoutTitleMenu:(UINavigationItem *)item title:(CGRect)title textWidth:(CGFloat)tw {
    for (UIView *v in assoc(self, &kTitleMenuViews)) [v removeFromSuperview];
    set_assoc(self, &kTitleMenuViews, nil);
    __IsimRenameField *field = assoc(self, &kRenameField);
    if (!item) return;
    if (field.item == item) {
        field.frame = CGRectMake(CGRectGetMidX(title) - fmax(tw, 160) / 2 - 8, CGRectGetMidY(title) - 16, fmax(tw, 160) + 16, 32);
        if (field.superview != self) [self addSubview:field];
        [self _isim_titleLabel].alpha = 0;
        return;
    }
    if (!item.titleMenuProvider) return;
    UIImage *chev = [UIImage systemImageNamed:@"chevron.down.circle.fill"];
    UIImageView *iv = [[UIImageView alloc] initWithImage:chev];
    iv.tintColor = UIColor.secondaryLabelColor;
    CGFloat cx = CGRectGetMidX(title) + tw / 2 + 4;
    iv.frame = CGRectMake(cx, CGRectGetMidY(title) - 8, 16, 16);
    iv.accessibilityIdentifier = @"nav-title-chevron";
    UIControl *hit = [[UIControl alloc] initWithFrame:CGRectMake(CGRectGetMidX(title) - tw / 2 - 4, CGRectGetMinY(title), tw + 28, CGRectGetHeight(title))];
    hit.accessibilityIdentifier = @"nav-title-menu"; hit.accessibilityLabel = item.title;
    [hit addTarget:self action:@selector(_isim_titleMenuTapped:) forControlEvents:UIControlEventTouchUpInside];
    [self addSubview:iv]; [self addSubview:hit];
    set_assoc(self, &kTitleMenuViews, @[iv, hit]);
}
- (UILabel *)_isim_titleLabel { return _title; }
- (void)_isim_titleMenuTapped:(UIControl *)sender {
    UINavigationItem *item = self.topItem;
    if (!item.titleMenuProvider) return;
    NSMutableArray<UIMenuElement *> *suggested = [NSMutableArray array];
    if (item.renameDelegate) {
        __weak UINavigationBar *ws = self;
        [suggested addObject:[UIAction actionWithTitle:@"Rename" image:[UIImage systemImageNamed:@"pencil"] identifier:@"com.apple.menu.rename"
                                               handler:^(UIAction *a) { [ws _isim_beginRenaming:item]; }]];
    }
    UIMenu *menu = item.titleMenuProvider(suggested);
    if (menu) [sender _isim_presentMenu:menu fromRect:sender.bounds];
}
- (void)_isim_beginRenaming:(UINavigationItem *)item {
    id<UINavigationItemRenameDelegate> d = item.renameDelegate;
    if (!d || ([d respondsToSelector:@selector(navigationItemShouldBeginRenaming:)] && ![d navigationItemShouldBeginRenaming:item])) return;
    NSString *t = item.title ?: @"";
    NSRange sel = NSMakeRange(0, t.length);
    if ([d respondsToSelector:@selector(navigationItem:willBeginRenamingWithSuggestedTitle:selectedRange:)]) t = [d navigationItem:item willBeginRenamingWithSuggestedTitle:t selectedRange:&sel] ?: t;
    __IsimRenameField *f = [__IsimRenameField new];
    f.item = item; f.bar = self; f.delegate = f; f.text = t;
    f.borderStyle = UITextBorderStyleRoundedRect; f.textAlignment = NSTextAlignmentCenter;
    f.font = [UIFont systemFontOfSize:17 weight:UIFontWeightSemibold]; f.returnKeyType = UIReturnKeyDone;
    f.accessibilityIdentifier = @"nav-rename";
    set_assoc(self, &kRenameField, f);
    NSLog(@"isim: renaming the title began");
    [self setNeedsLayout]; [self layoutIfNeeded];
    [f becomeFirstResponder];
    /* the suggested range is selected (the whole title unless the delegate says otherwise): typing replaces it */
    sel = NSIntersectionRange(sel, NSMakeRange(0, t.length));
    UITextPosition *a = [f positionFromPosition:f.beginningOfDocument offset:(NSInteger)sel.location];
    UITextPosition *b = [f positionFromPosition:f.beginningOfDocument offset:(NSInteger)NSMaxRange(sel)];
    if (a && b) f.selectedTextRange = [f textRangeFromPosition:a toPosition:b];
}
- (void)_isim_endRenaming:(__IsimRenameField *)f commit:(BOOL)commit {
    if (assoc(self, &kRenameField) != f) return;
    UINavigationItem *item = f.item; id<UINavigationItemRenameDelegate> d = item.renameDelegate;
    NSString *t = f.text ?: @"";
    if (commit && [d respondsToSelector:@selector(navigationItem:shouldEndRenamingWithTitle:)] && ![d navigationItem:item shouldEndRenamingWithTitle:t]) return;
    set_assoc(self, &kRenameField, nil);
    [f resignFirstResponder]; [f removeFromSuperview];
    [self _isim_titleLabel].alpha = 1;
    if (commit) { item.title = t; [d navigationItem:item didEndRenamingWithTitle:t]; }
    [self setNeedsLayout];
}
@end
@implementation __IsimRenameField
- (BOOL)textFieldShouldReturn:(UITextField *)tf { [self.bar _isim_endRenaming:self commit:YES]; return NO; }
@end

@implementation UINavigationBarAppearance (UINavigationBarAppearanceExtras)
- (UIBarButtonItemAppearance *)prominentButtonAppearance {
    UIBarButtonItemAppearance *a = assoc(self, &kProminentAppearance);
    if (!a) { a = [[UIBarButtonItemAppearance alloc] initWithStyle:UIBarButtonItemStyleProminent]; set_assoc(self, &kProminentAppearance, a); }
    return a;
}
- (void)setProminentButtonAppearance:(UIBarButtonItemAppearance *)a { set_assoc(self, &kProminentAppearance, [a copy]); }
@end
@implementation UIToolbarAppearance (UIToolbarAppearanceExtras)
- (UIBarButtonItemAppearance *)prominentButtonAppearance {
    UIBarButtonItemAppearance *a = assoc(self, &kProminentAppearance);
    if (!a) { a = [[UIBarButtonItemAppearance alloc] initWithStyle:UIBarButtonItemStyleProminent]; set_assoc(self, &kProminentAppearance, a); }
    return a;
}
- (void)setProminentButtonAppearance:(UIBarButtonItemAppearance *)a { set_assoc(self, &kProminentAppearance, [a copy]); }
- (UIBarButtonItemAppearance *)buttonAppearance {
    UIBarButtonItemAppearance *a = assoc(self, &kToolbarPlainAppearance);
    if (!a) { a = [[UIBarButtonItemAppearance alloc] initWithStyle:UIBarButtonItemStylePlain]; set_assoc(self, &kToolbarPlainAppearance, a); }
    return a;
}
- (void)setButtonAppearance:(UIBarButtonItemAppearance *)a { set_assoc(self, &kToolbarPlainAppearance, [a copy]); }
- (UIBarButtonItemAppearance *)doneButtonAppearance {
    UIBarButtonItemAppearance *a = assoc(self, &kToolbarDoneAppearance);
    if (!a) { a = [[UIBarButtonItemAppearance alloc] initWithStyle:UIBarButtonItemStyleDone]; set_assoc(self, &kToolbarDoneAppearance, a); }
    return a;
}
- (void)setDoneButtonAppearance:(UIBarButtonItemAppearance *)a { set_assoc(self, &kToolbarDoneAppearance, [a copy]); }
@end

@implementation UIDocumentProperties { NSURL *_url; }
- (instancetype)initWithMetadata:(LPLinkMetadata *)metadata { if ((self = [super init])) _metadata = [(id)metadata copy]; return self; }
- (instancetype)initWithURL:(NSURL *)url { if ((self = [super init])) _url = [url copy]; return self; }
@end

/* ---- the navigation item ---- */
static char kBackDisplayMode, kBackAction, kPinnedGroup, kCustomizationId, kTitleMenuProvider, kDocumentProperties, kRenameDelegate;
@implementation UINavigationItem (UINavigationItemExtras)
- (UINavigationItemBackButtonDisplayMode)backButtonDisplayMode { return [assoc(self, &kBackDisplayMode) integerValue]; }
- (void)setBackButtonDisplayMode:(UINavigationItemBackButtonDisplayMode)m { set_assoc(self, &kBackDisplayMode, @(m)); bar_item_changed(self); }
- (void)setHidesBackButton:(BOOL)h animated:(BOOL)a { self.hidesBackButton = h; }
- (UIAction *)backAction { return assoc(self, &kBackAction); }
- (id<UIPopoverPresentationControllerSourceItem>)overflowPresentationSource { return assoc(self, &kOverflowSource); }
- (void)setBackAction:(UIAction *)a { set_assoc(self, &kBackAction, [a copy]); bar_item_changed(self); }
- (UIBarButtonItemGroup *)pinnedTrailingGroup { return assoc(self, &kPinnedGroup); }
- (void)setPinnedTrailingGroup:(UIBarButtonItemGroup *)g { set_assoc(self, &kPinnedGroup, g); bar_item_changed(self); }
- (NSString *)customizationIdentifier { return assoc(self, &kCustomizationId); }
- (void)setCustomizationIdentifier:(NSString *)i { set_assoc(self, &kCustomizationId, [i copy]); }
- (UIMenu *(^)(NSArray<UIMenuElement *> *))titleMenuProvider { return assoc(self, &kTitleMenuProvider); }
- (void)setTitleMenuProvider:(UIMenu *(^)(NSArray<UIMenuElement *> *))p { set_assoc(self, &kTitleMenuProvider, [p copy]); bar_item_changed(self); }
- (UIDocumentProperties *)documentProperties { return assoc(self, &kDocumentProperties); }
- (void)setDocumentProperties:(UIDocumentProperties *)p { set_assoc(self, &kDocumentProperties, p); }
- (id<UINavigationItemRenameDelegate>)renameDelegate { return ((__IsimWeakBox *)assoc(self, &kRenameDelegate)).value; }
- (void)setRenameDelegate:(id<UINavigationItemRenameDelegate>)d { __IsimWeakBox *b = [__IsimWeakBox new]; b.value = d; set_assoc(self, &kRenameDelegate, b); }
@end

/* ---- the navigation controller: hiding the bars ---- */
const CGFloat UINavigationControllerHideShowBarDuration = 0.2;
static char kHidesOnTap, kHidesOnKeyboard, kHidesCompact, kTapHide, kSwipeHide, kHidToolbar, kWasCompact;
@implementation UINavigationController (UINavigationControllerExtras)
- (UIGestureRecognizer *)interactiveContentPopGestureRecognizer { return self.interactivePopGestureRecognizer; }
- (BOOL)hidesBarsOnTap { return [assoc(self, &kHidesOnTap) boolValue]; }
- (void)setHidesBarsOnTap:(BOOL)h { set_assoc(self, &kHidesOnTap, @(h)); self.barHideOnTapGestureRecognizer.enabled = h; }
- (BOOL)hidesBarsWhenKeyboardAppears { return [assoc(self, &kHidesOnKeyboard) boolValue]; }
- (void)setHidesBarsWhenKeyboardAppears:(BOOL)h { set_assoc(self, &kHidesOnKeyboard, @(h)); }
- (BOOL)hidesBarsWhenVerticallyCompact { return [assoc(self, &kHidesCompact) boolValue]; }
- (void)setHidesBarsWhenVerticallyCompact:(BOOL)h { set_assoc(self, &kHidesCompact, @(h)); set_assoc(self, &kWasCompact, nil); [self.viewIfLoaded setNeedsLayout]; }
- (UITapGestureRecognizer *)barHideOnTapGestureRecognizer {
    UITapGestureRecognizer *t = assoc(self, &kTapHide);
    if (!t) {
        t = [[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(_isim_barHideTap:)];
        t.cancelsTouchesInView = NO; t.enabled = self.hidesBarsOnTap;
        set_assoc(self, &kTapHide, t);
    }
    return t;
}
- (UIPanGestureRecognizer *)barHideOnSwipeGestureRecognizer {
    UIPanGestureRecognizer *p = assoc(self, &kSwipeHide);
    if (!p) {
        p = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(_isim_barHideSwipe:)];
        p.cancelsTouchesInView = NO; p.enabled = self.hidesBarsOnSwipe;
        set_assoc(self, &kSwipeHide, p);
    }
    return p;
}
@end
@implementation UINavigationController (IsimBarHiding)
- (void)_isim_installBarHiding:(UIView *)v {
    [v addGestureRecognizer:self.barHideOnTapGestureRecognizer];
    [v addGestureRecognizer:self.barHideOnSwipeGestureRecognizer];
}
/* hide or show the navigation bar, and the toolbar when it was showing */
- (void)_isim_setBarsHidden:(BOOL)hidden {
    if (hidden == self.navigationBarHidden) return;
    NSLog(@"isim: navigation bars %@", hidden ? @"hidden" : @"shown");
    [self setNavigationBarHidden:hidden animated:YES];
    if (hidden && !self.toolbarHidden) { set_assoc(self, &kHidToolbar, @YES); [self setToolbarHidden:YES animated:YES]; }
    else if (!hidden && [assoc(self, &kHidToolbar) boolValue]) { set_assoc(self, &kHidToolbar, nil); [self setToolbarHidden:NO animated:YES]; }
}
/* a tap in the content (not on a bar or a control) toggles the bars */
- (void)_isim_barHideTap:(UITapGestureRecognizer *)g {
    if (!self.hidesBarsOnTap || g.state != UIGestureRecognizerStateEnded) return;
    UIView *host = self.view, *hit = [host hitTest:[g locationInView:host] withEvent:nil];
    for (UIView *v = hit; v && v != host; v = v.superview)
        if ([v isKindOfClass:[UIControl class]] || v == self.navigationBar || v == self.toolbar) return;
    [self _isim_setBarsHidden:!self.navigationBarHidden];
}
/* a swipe up hides the bars, a swipe down shows them */
- (void)_isim_barHideSwipe:(UIPanGestureRecognizer *)g {
    if (!self.hidesBarsOnSwipe || (g.state != UIGestureRecognizerStateChanged && g.state != UIGestureRecognizerStateEnded)) return;
    CGPoint t = [g translationInView:self.view];
    if (fabs(t.y) < 24 || fabs(t.y) < fabs(t.x)) return;
    [self _isim_setBarsHidden:t.y < 0];
}
- (void)_isim_keyboardWillShow:(NSNotification *)n {
    if (self.hidesBarsWhenKeyboardAppears && self.viewIfLoaded.window) [self _isim_setBarsHidden:YES];
}
/* compact height hides the bars, back to regular shows them (on the change only, so the app can still show them) */
- (void)_isim_applyCompactHiding {
    if (!self.hidesBarsWhenVerticallyCompact || !self.viewIfLoaded.window) return;
    BOOL compact = self.traitCollection.verticalSizeClass == UIUserInterfaceSizeClassCompact;
    NSNumber *was = assoc(self, &kWasCompact);
    if (was && was.boolValue == compact) return;
    set_assoc(self, &kWasCompact, @(compact));
    if (was || compact) [self _isim_setBarsHidden:compact];
}
@end

/* ======== UITabBarExtras.h ======== */
@implementation UITabBarItemStateAppearance
- (instancetype)init { if ((self = [super init])) { _titleTextAttributes = @{}; _badgeTextAttributes = @{}; } return self; }
- (void)_isim_copyFrom:(UITabBarItemStateAppearance *)o {
    _titleTextAttributes = [o.titleTextAttributes copy] ?: @{}; _titlePositionAdjustment = o.titlePositionAdjustment; _iconColor = o.iconColor;
    _badgePositionAdjustment = o.badgePositionAdjustment; _badgeBackgroundColor = o.badgeBackgroundColor;
    _badgeTextAttributes = [o.badgeTextAttributes copy] ?: @{}; _badgeTitlePositionAdjustment = o.badgeTitlePositionAdjustment;
}
@end
@implementation UITabBarItemAppearance
- (instancetype)init { return [self initWithStyle:UITabBarItemAppearanceStyleStacked]; }
- (instancetype)initWithStyle:(UITabBarItemAppearanceStyle)style {
    if ((self = [super init])) { _normal = [UITabBarItemStateAppearance new]; _selected = [UITabBarItemStateAppearance new]; _disabled = [UITabBarItemStateAppearance new]; _focused = [UITabBarItemStateAppearance new]; }
    return self;
}
- (instancetype)initWithCoder:(NSCoder *)c { return [self initWithStyle:UITabBarItemAppearanceStyleStacked]; }
- (void)encodeWithCoder:(NSCoder *)c {}
+ (BOOL)supportsSecureCoding { return YES; }
- (void)configureWithDefaultForStyle:(UITabBarItemAppearanceStyle)style {
    UITabBarItemStateAppearance *blank = [UITabBarItemStateAppearance new];
    for (UITabBarItemStateAppearance *s in @[_normal, _selected, _disabled, _focused]) [s _isim_copyFrom:blank];
}
- (id)copyWithZone:(NSZone *)z {
    UITabBarItemAppearance *c = [UITabBarItemAppearance new];
    [c.normal _isim_copyFrom:_normal]; [c.selected _isim_copyFrom:_selected]; [c.disabled _isim_copyFrom:_disabled]; [c.focused _isim_copyFrom:_focused];
    return c;
}
@end

/* a bar appearance's extra values: one dictionary, copied with the appearance (UIBarAppearance _isim_copyFrom:) */
static char kBarExtras;
static NSMutableDictionary *bar_extras(id a) {
    NSMutableDictionary *d = objc_getAssociatedObject(a, &kBarExtras);
    if (!d) { d = [NSMutableDictionary dictionary]; objc_setAssociatedObject(a, &kBarExtras, d, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
    return d;
}
void isim_ui_copy_bar_extras(id to, id from) {
    NSDictionary *d = objc_getAssociatedObject(from, &kBarExtras);
    NSMutableDictionary *c = [NSMutableDictionary dictionary];
    for (id k in d) c[k] = [d[k] conformsToProtocol:@protocol(NSCopying)] && ![d[k] isKindOfClass:[UIImage class]] ? [d[k] copy] : d[k];
    objc_setAssociatedObject(to, &kBarExtras, d ? c : nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}
@implementation UITabBarAppearance (UITabBarAppearanceExtras)
- (UITabBarItemAppearance *)_isim_layout:(NSString *)k style:(UITabBarItemAppearanceStyle)st {
    UITabBarItemAppearance *a = bar_extras(self)[k];
    if (!a) { a = [[UITabBarItemAppearance alloc] initWithStyle:st]; bar_extras(self)[k] = a; }
    return a;
}
- (UITabBarItemAppearance *)stackedLayoutAppearance { return [self _isim_layout:@"stacked" style:UITabBarItemAppearanceStyleStacked]; }
- (void)setStackedLayoutAppearance:(UITabBarItemAppearance *)a { bar_extras(self)[@"stacked"] = [a copy]; }
- (UITabBarItemAppearance *)inlineLayoutAppearance { return [self _isim_layout:@"inline" style:UITabBarItemAppearanceStyleInline]; }
- (void)setInlineLayoutAppearance:(UITabBarItemAppearance *)a { bar_extras(self)[@"inline"] = [a copy]; }
- (UITabBarItemAppearance *)compactInlineLayoutAppearance { return [self _isim_layout:@"compact" style:UITabBarItemAppearanceStyleCompactInline]; }
- (void)setCompactInlineLayoutAppearance:(UITabBarItemAppearance *)a { bar_extras(self)[@"compact"] = [a copy]; }
- (UITabBarItemPositioning)stackedItemPositioning { return [bar_extras(self)[@"positioning"] integerValue]; }
- (void)setStackedItemPositioning:(UITabBarItemPositioning)p { bar_extras(self)[@"positioning"] = @(p); }
- (CGFloat)stackedItemSpacing { return [bar_extras(self)[@"spacing"] doubleValue]; }
- (void)setStackedItemSpacing:(CGFloat)v { bar_extras(self)[@"spacing"] = @(v); }
- (CGFloat)stackedItemWidth { return [bar_extras(self)[@"width"] doubleValue]; }
- (void)setStackedItemWidth:(CGFloat)v { bar_extras(self)[@"width"] = @(v); }
- (UIColor *)selectionIndicatorTintColor { return bar_extras(self)[@"indicatorTint"]; }
- (void)setSelectionIndicatorTintColor:(UIColor *)c { if (c) bar_extras(self)[@"indicatorTint"] = c; else [bar_extras(self) removeObjectForKey:@"indicatorTint"]; }
- (UIImage *)selectionIndicatorImage { return bar_extras(self)[@"indicator"]; }
- (void)setSelectionIndicatorImage:(UIImage *)i { if (i) bar_extras(self)[@"indicator"] = i; else [bar_extras(self) removeObjectForKey:@"indicator"]; }
@end

static char kBadgeAttrs;
@implementation UITabBarItem (UITabBarItemExtras)
- (void)setBadgeTextAttributes:(NSDictionary<NSAttributedStringKey, id> *)a forState:(UIControlState)s {
    NSMutableDictionary *d = assoc(self, &kBadgeAttrs);
    if (!d) { d = [NSMutableDictionary dictionary]; set_assoc(self, &kBadgeAttrs, d); }
    if (a) d[@(s)] = [a copy]; else [d removeObjectForKey:@(s)];
    bar_item_changed(self);
}
- (NSDictionary<NSAttributedStringKey, id> *)badgeTextAttributesForState:(UIControlState)s {
    NSDictionary *d = assoc(self, &kBadgeAttrs);
    return d[@(s)] ?: (s != UIControlStateNormal ? d[@(UIControlStateNormal)] : nil);
}
@end

static char kItemPositioning, kItemSpacing, kItemWidth, kIndicatorImage, kCustomizing;
@implementation UITabBar (UITabBarExtras)
- (UITabBarItemPositioning)itemPositioning { return [assoc(self, &kItemPositioning) integerValue]; }
- (void)setItemPositioning:(UITabBarItemPositioning)p { set_assoc(self, &kItemPositioning, @(p)); [self setNeedsLayout]; }
- (CGFloat)itemSpacing { return [assoc(self, &kItemSpacing) doubleValue]; }
- (void)setItemSpacing:(CGFloat)v { set_assoc(self, &kItemSpacing, @(v)); [self setNeedsLayout]; }
- (CGFloat)itemWidth { return [assoc(self, &kItemWidth) doubleValue]; }
- (void)setItemWidth:(CGFloat)v { set_assoc(self, &kItemWidth, @(v)); [self setNeedsLayout]; }
- (UIImage *)selectionIndicatorImage { return assoc(self, &kIndicatorImage); }
- (void)setSelectionIndicatorImage:(UIImage *)i { set_assoc(self, &kIndicatorImage, i); [self setNeedsLayout]; isim_ui_set_needs_display(); }
- (BOOL)isCustomizing { return [assoc(self, &kCustomizing) boolValue]; }
- (void)beginCustomizingItems:(NSArray<UITabBarItem *> *)items {
    id<UITabBarDelegate> d = self.delegate;
    if ([d respondsToSelector:@selector(tabBar:willBeginCustomizingItems:)]) [d tabBar:self willBeginCustomizingItems:items];
    set_assoc(self, &kCustomizing, @YES);
    if ([d respondsToSelector:@selector(tabBar:didBeginCustomizingItems:)]) [d tabBar:self didBeginCustomizingItems:items];
}
- (BOOL)endCustomizingAnimated:(BOOL)animated {
    if (!self.isCustomizing) return NO;
    id<UITabBarDelegate> d = self.delegate; NSArray *items = self.items ?: @[];
    if ([d respondsToSelector:@selector(tabBar:willEndCustomizingItems:changed:)]) [d tabBar:self willEndCustomizingItems:items changed:NO];
    set_assoc(self, &kCustomizing, nil);
    if ([d respondsToSelector:@selector(tabBar:didEndCustomizingItems:changed:)]) [d tabBar:self didEndCustomizingItems:items changed:NO];
    return YES;
}
/* the item appearance for the bar's layout: inline on iPad (top bar), compact inline in iPhone landscape, else stacked */
- (UITabBarItemAppearance *)_isim_itemAppearance:(int)mode {
    UITabBarAppearance *a = self.standardAppearance;
    if (!objc_getAssociatedObject(a, &kBarExtras)) return nil;
    if (mode >= 2) return bar_extras(a)[@"inline"];
    if (self.traitCollection.verticalSizeClass == UIUserInterfaceSizeClassCompact) return bar_extras(a)[@"compact"] ?: bar_extras(a)[@"inline"];
    return bar_extras(a)[@"stacked"];
}
- (UIImage *)_isim_indicatorImage { return self.selectionIndicatorImage ?: self.standardAppearance.selectionIndicatorImage; }
/* centred items (classic bar): the bar's positioning, else the appearance's stacked positioning */
- (UITabBarItemPositioning)_isim_positioning { return self.itemPositioning ?: self.standardAppearance.stackedItemPositioning; }
- (BOOL)_isim_centered { return [self _isim_positioning] == UITabBarItemPositioningCentered; }
- (CGRect)_isim_centeredFrame:(NSUInteger)i of:(NSUInteger)n {
    UITabBarAppearance *a = self.standardAppearance;
    CGFloat w = self.itemWidth > 0 ? self.itemWidth : a.stackedItemWidth > 0 ? a.stackedItemWidth : 76;
    CGFloat gap = self.itemSpacing > 0 ? self.itemSpacing : a.stackedItemSpacing > 0 ? a.stackedItemSpacing : 34;
    CGFloat total = n * w + (n > 1 ? (n - 1) * gap : 0), x0 = round((self.bounds.size.width - total) / 2);
    return CGRectMake(x0 + i * (w + gap), 0, w, 49);
}
@end

/* ---- tabs ---- */
static char kHiddenByDefault, kDefaultChild, kSidebarAppearance, kSidebarActions, kCollapsed, kSidebarDestination;
@interface UITabBarController (IsimTabVisibility)
- (BOOL)_isim_tabIsPlaced:(UITab *)t;
@end
@implementation UITab (UITabExtras)
- (BOOL)isHiddenByDefault { return [assoc(self, &kHiddenByDefault) boolValue]; }
- (void)setHiddenByDefault:(BOOL)h { set_assoc(self, &kHiddenByDefault, @(h)); [self.tabBarController _isim_tabsChanged]; }
- (BOOL)hasVisiblePlacement { return [self.tabBarController _isim_tabIsPlaced:self]; }
@end
@implementation UITabGroup (UITabGroupExtras)
- (NSString *)defaultChildIdentifier { return assoc(self, &kDefaultChild); }
- (void)setDefaultChildIdentifier:(NSString *)i { set_assoc(self, &kDefaultChild, [i copy]); }
- (UITabGroupSidebarAppearance)sidebarAppearance { return [assoc(self, &kSidebarAppearance) integerValue]; }
- (void)setSidebarAppearance:(UITabGroupSidebarAppearance)a { set_assoc(self, &kSidebarAppearance, @(a)); }
- (NSArray<UITab *> *)displayOrder {
    NSMutableArray *out = [NSMutableArray array];
    for (NSString *i in self.displayOrderIdentifiers) for (UITab *c in self.children) if ([c.identifier isEqualToString:i] && ![out containsObject:c]) [out addObject:c];
    for (UITab *c in self.children) if (![out containsObject:c]) [out addObject:c];
    return out;
}
- (NSArray<UIAction *> *)sidebarActions { return assoc(self, &kSidebarActions) ?: @[]; }
- (void)setSidebarActions:(NSArray<UIAction *> *)a { set_assoc(self, &kSidebarActions, [a copy]); [self.tabBarController _isim_tabsChanged]; }
- (BOOL)isCollapsedByDefault { return [assoc(self, &kCollapsed) boolValue]; }
- (void)setCollapsedByDefault:(BOOL)c { set_assoc(self, &kCollapsed, @(c)); }
- (BOOL)isSidebarDestination { return [assoc(self, &kSidebarDestination) boolValue]; }
- (void)setSidebarDestination:(BOOL)d { set_assoc(self, &kSidebarDestination, @(d)); }
@end

@implementation UITabSidebarItemRequest { UITab *_tab; UIAction *_action; }
+ (instancetype)_isim_requestForTab:(UITab *)tab action:(UIAction *)action { UITabSidebarItemRequest *r = [super new]; r->_tab = tab; r->_action = action; return r; }
- (UITab *)tab { return _tab; }
- (UIAction *)action { return _action; }
@end
@implementation UITabSidebarItem { UITab *_tab; UIAction *_action; NSArray *_accessories; }
+ (instancetype)itemFromRequest:(UITabSidebarItemRequest *)request { UITabSidebarItem *i = [super new]; i->_tab = request.tab; i->_action = request.action; return i; }
- (UITab *)tab { return _tab; }
- (UIAction *)action { return _action; }
- (UIListContentConfiguration *)defaultContentConfiguration {
    UIListContentConfiguration *c = [UIListContentConfiguration sidebarCellConfiguration];
    c.text = _tab ? _tab.title : _action.title; c.image = _tab ? _tab.image : _action.image;
    return c;
}
- (UIBackgroundConfiguration *)defaultBackgroundConfiguration { return [UIBackgroundConfiguration clearConfiguration]; }
- (void)setNeedsUpdateConfiguration { [_tab.tabBarController _isim_tabsChanged]; }
- (NSArray<UICellAccessory *> *)accessories { return _accessories ?: @[]; }
- (void)setAccessories:(NSArray<UICellAccessory *> *)a { _accessories = [a copy]; }
- (UICellConfigurationState *)configurationState {
    UITabBarController *tbc = _tab.tabBarController;
    UICellConfigurationState *s = [[UICellConfigurationState alloc] initWithTraitCollection:tbc ? tbc.traitCollection : UITraitCollection.currentTraitCollection];
    s.selected = _tab && tbc.selectedTab == _tab;
    return s;
}
- (id)copyWithZone:(NSZone *)z {
    UITabSidebarItem *c = [UITabSidebarItem new]; c->_tab = _tab; c->_action = _action; c->_accessories = _accessories;
    c.contentConfiguration = self.contentConfiguration; c.backgroundConfiguration = self.backgroundConfiguration;
    return c;
}
@end

@implementation UITabSidebarScrollTarget { @public int _kind; UITab *_tab; }   /* 0 header, 1 footer, 2 tab */
+ (instancetype)_isim_kind:(int)k tab:(UITab *)t { UITabSidebarScrollTarget *s = [super new]; s->_kind = k; s->_tab = t; return s; }
+ (instancetype)targetForHeader { return [self _isim_kind:0 tab:nil]; }
+ (instancetype)targetForFooter { return [self _isim_kind:1 tab:nil]; }
+ (instancetype)targetForTab:(UITab *)tab { return [self _isim_kind:2 tab:tab]; }
- (NSString *)description { return _kind == 0 ? @"header" : _kind == 1 ? @"footer" : [@"tab " stringByAppendingString:_tab.identifier ?: @""]; }
@end
static char kSidebarLayout, kSidebarHeader, kSidebarFooter, kSidebarBottom, kSidebarOverflow, kSidebarScroll;
@implementation UITabBarControllerSidebar (UITabBarControllerSidebarExtras)
- (UITabBarControllerSidebarLayout)preferredLayout { return [assoc(self, &kSidebarLayout) integerValue]; }
- (void)setPreferredLayout:(UITabBarControllerSidebarLayout)l { set_assoc(self, &kSidebarLayout, @(l)); }
- (void)reconfigureItemForTab:(UITab *)tab { [self.tabBarController _isim_sidebarChanged]; }
- (UIDeferredMenuElement *)navigationOverflowItems { return assoc(self, &kSidebarOverflow); }
- (void)setNavigationOverflowItems:(UIDeferredMenuElement *)e { set_assoc(self, &kSidebarOverflow, e); }
- (void)scrollToTarget:(UITabSidebarScrollTarget *)target animated:(BOOL)animated { set_assoc(self, &kSidebarScroll, target); }
- (UITabSidebarScrollTarget *)_isim_lastScrollTarget { return assoc(self, &kSidebarScroll); }
- (id<UIContentConfiguration>)headerContentConfiguration { return assoc(self, &kSidebarHeader); }
- (void)setHeaderContentConfiguration:(id<UIContentConfiguration>)c { set_assoc(self, &kSidebarHeader, [(id)c copy]); [self.tabBarController _isim_sidebarChanged]; }
- (id<UIContentConfiguration>)footerContentConfiguration { return assoc(self, &kSidebarFooter); }
- (void)setFooterContentConfiguration:(id<UIContentConfiguration>)c { set_assoc(self, &kSidebarFooter, [(id)c copy]); [self.tabBarController _isim_sidebarChanged]; }
- (UIView *)bottomBarView { return assoc(self, &kSidebarBottom); }
- (void)setBottomBarView:(UIView *)v { [self.bottomBarView removeFromSuperview]; set_assoc(self, &kSidebarBottom, v); [self.tabBarController _isim_sidebarChanged]; }
@end

static char kCompactTabs, kTabCustomizationId, kCustomizable;
@implementation UITabBarController (UITabBarControllerExtras)
- (instancetype)initWithTabs:(NSArray<UITab *> *)tabs { if ((self = [self initWithNibName:nil bundle:nil])) self.tabs = tabs; return self; }
- (NSArray<NSString *> *)compactTabIdentifiers { return assoc(self, &kCompactTabs); }
- (void)setCompactTabIdentifiers:(NSArray<NSString *> *)ids { set_assoc(self, &kCompactTabs, [ids copy]); [self _isim_tabsChanged]; }
- (NSString *)customizationIdentifier { return assoc(self, &kTabCustomizationId); }
- (void)setCustomizationIdentifier:(NSString *)i { set_assoc(self, &kTabCustomizationId, [i copy]); }
- (NSArray<UIViewController *> *)customizableViewControllers { NSArray *a = assoc(self, &kCustomizable); return a ? (a == (id)NSNull.null ? nil : a) : self.viewControllers; }
- (void)setCustomizableViewControllers:(NSArray<UIViewController *> *)a { set_assoc(self, &kCustomizable, a ? [a copy] : NSNull.null); }
@end
