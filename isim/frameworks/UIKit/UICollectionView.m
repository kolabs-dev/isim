/* UICollectionView with UICollectionViewFlowLayout and UICollectionViewCompositionalLayout (items, nested groups,
 * fractional/absolute/estimated sizes, boundary supplementaries, orthogonal scrolling sections) and list sections
 * (UICollectionLayoutListConfiguration: plain / grouped / inset grouped, separators, accessories).
 * Cells and supplementary views are reused; estimated sizes are replaced by the cells' preferred sizes;
 * inserts/deletes/moves animate. Vertical scrolling for compositional layouts; flow layouts scroll either way. */
#import "UIKitPrivate.h"
#import <UIKit/UIConfigurationState.h>
#include <math.h>
#include <objc/runtime.h>
#include <objc/message.h>

NSString *const UICollectionElementKindSectionHeader = @"UICollectionElementKindSectionHeader";
NSString *const UICollectionElementKindSectionFooter = @"UICollectionElementKindSectionFooter";
const CGSize UICollectionViewFlowLayoutAutomaticSize = { 1.7976931348623157e308, 1.7976931348623157e308 };
@protocol _IsimIndexSet2 <NSObject>
- (void)enumerateIndexesUsingBlock:(void (^)(NSUInteger idx, BOOL *stop))block;
@end

static NSString *supp_key(NSString *kind, NSIndexPath *ip) { return [NSString stringWithFormat:@"%@|%ld|%ld", kind, (long)ip.section, (long)ip.item]; }

/* ================= layout attributes ================= */
@interface UICollectionViewLayoutAttributes ()
@property (nonatomic, readwrite) UICollectionElementCategory representedElementCategory;
@property (nullable, nonatomic, readwrite, copy) NSString *representedElementKind;
@property (nonatomic) int _isim_estimatedAxes;          /* bit 0 width, bit 1 height */
@end
@implementation UICollectionViewLayoutAttributes
- (instancetype)init { if ((self = [super init])) { _alpha = 1; _transform = CGAffineTransformIdentity; } return self; }
+ (instancetype)layoutAttributesForCellWithIndexPath:(NSIndexPath *)ip { UICollectionViewLayoutAttributes *a = [self new]; a.indexPath = ip; return a; }
+ (instancetype)layoutAttributesForSupplementaryViewOfKind:(NSString *)kind withIndexPath:(NSIndexPath *)ip {
    UICollectionViewLayoutAttributes *a = [self new]; a.indexPath = ip; a.representedElementKind = kind;
    a.representedElementCategory = UICollectionElementCategorySupplementaryView; a.zIndex = 10; return a;
}
+ (instancetype)layoutAttributesForDecorationViewOfKind:(NSString *)kind withIndexPath:(NSIndexPath *)ip {
    UICollectionViewLayoutAttributes *a = [self new]; a.indexPath = ip; a.representedElementKind = kind;
    a.representedElementCategory = UICollectionElementCategoryDecorationView; a.zIndex = -1; return a;
}
- (CGPoint)center { return CGPointMake(CGRectGetMidX(_frame), CGRectGetMidY(_frame)); }
- (void)setCenter:(CGPoint)c { _frame.origin = CGPointMake(c.x - _frame.size.width / 2, c.y - _frame.size.height / 2); }
- (CGSize)size { return _frame.size; }
- (void)setSize:(CGSize)s { CGPoint c = self.center; _frame.size = s; self.center = c; }
- (CGRect)bounds { return CGRectMake(0, 0, _frame.size.width, _frame.size.height); }
- (void)setBounds:(CGRect)b { self.size = b.size; }
- (id)copyWithZone:(NSZone *)z {
    UICollectionViewLayoutAttributes *a = [[self class] new];
    a.frame = _frame; a.transform = _transform; a.alpha = _alpha; a.zIndex = _zIndex; a.hidden = _hidden; a.indexPath = _indexPath;
    a.representedElementCategory = _representedElementCategory; a.representedElementKind = _representedElementKind; a._isim_estimatedAxes = __isim_estimatedAxes;
    return a;
}
- (NSString *)description { return [NSString stringWithFormat:@"<%@ %@ %@ %@>", [self class], _representedElementKind ?: @"cell", _indexPath, NSStringFromCGRect(_frame)]; }
@end

/* ================= list content (shared by list cells and cells with a UIListContentConfiguration) ================= */
@interface UIListContentConfiguration (IsimKind)
- (int)_isim_kind;                  /* 0 cell, 1 subtitle, 2 value, 3 header, 4 footer */
@end
/* lays out text/secondary text/image of a list content configuration in `content`; returns the height it needs */
static CGFloat list_content(UIView *content, UIListContentConfiguration *cfg, NSMutableDictionary *views, CGFloat W, BOOL apply, CGFloat leading, CGFloat trailing, CGFloat *textX) {
    NSString *text = [cfg _isim_shownText], *detail = [cfg _isim_shownSecondaryText]; UIImage *img = cfg.image;
    NSAttributedString *atext = cfg.attributedText, *adetail = cfg.secondaryAttributedText;
    BOOL side = cfg.prefersSideBySideTextAndSecondaryText;
    CGFloat x = leading, right = W - trailing, imgW = 0;
    if (img) { CGSize is = img.size; CGFloat k = img.isSymbolImage ? 22 / fmax(1, is.height) : fmin(1, 29 / fmax(1, fmax(is.width, is.height))); imgW = fmax(29, is.width * k); x += imgW + (cfg.imageToTextPadding == -CGFLOAT_MAX ? 16 : cfg.imageToTextPadding); }
    CGFloat avail = fmax(10, right - x);
    CGFloat hpad = cfg.textToSecondaryTextHorizontalPadding;
    CGSize ts = isim_ui_list_measure(atext, text, cfg.textProperties.font, side && detail.length ? avail * 0.6 : avail, cfg.textProperties.numberOfLines);
    CGSize ds = isim_ui_list_measure(adetail, detail, cfg.secondaryTextProperties.font, side ? fmax(10, avail - ts.width - hpad) : avail, side ? 1 : cfg.secondaryTextProperties.numberOfLines);
    CGFloat pad = cfg.textToSecondaryTextVerticalPadding;
    CGFloat h = side || !detail.length ? fmax(ts.height, ds.height) : ts.height + pad + ds.height;
    NSDirectionalEdgeInsets m = cfg.directionalLayoutMargins;
    if (textX) *textX = x;
    if (apply) {
        CGFloat H = content.bounds.size.height, y = (H - (h + m.top + m.bottom)) / 2 + m.top;
        UILabel *tl = views[@"t"]; if (!tl) { tl = [UILabel new]; views[@"t"] = tl; [content addSubview:tl]; }
        tl.textAlignment = isim_ui_list_alignment(cfg.textProperties.alignment); tl.numberOfLines = cfg.textProperties.numberOfLines; isim_ui_list_label(tl, atext, text, cfg.textProperties);
        tl.frame = CGRectMake(x, side ? y + (h - ts.height) / 2 : y, ts.width, ts.height); tl.hidden = !text.length;
        UILabel *dl = views[@"d"]; if (!dl && detail.length) { dl = [UILabel new]; views[@"d"] = dl; [content addSubview:dl]; }
        isim_ui_list_label(dl, adetail, detail, cfg.secondaryTextProperties); dl.numberOfLines = side ? 1 : 0;
        dl.frame = side ? CGRectMake(right - ds.width, y + (h - ds.height) / 2, ds.width, ds.height) : CGRectMake(x, y + ts.height + pad, ds.width, ds.height);
        dl.hidden = !detail.length;
        UIImageView *iv = views[@"i"]; if (!iv && img) { iv = [UIImageView new]; iv.contentMode = UIViewContentModeScaleAspectFit; views[@"i"] = iv; [content addSubview:iv]; }
        iv.image = img; iv.tintColor = cfg.imageProperties.tintColor || cfg.imageProperties.tintColorTransformer ? [cfg.imageProperties resolvedTintColorForTintColor:content.tintColor] : nil; iv.hidden = !img;
        if (img) { CGSize is = img.size; CGFloat k = img.isSymbolImage ? 22 / fmax(1, is.height) : fmin(1, 29 / fmax(1, fmax(is.width, is.height)));
                   iv.frame = CGRectMake(leading + (imgW - is.width * k) / 2, (H - is.height * k) / 2, is.width * k, is.height * k);
                   if (cfg.imageProperties.cornerRadius > 0) { iv.layer.cornerRadius = cfg.imageProperties.cornerRadius; iv.clipsToBounds = YES; } }
        tl.alpha = dl.alpha = iv.alpha = cfg.alpha;
    }
    return cfg._isim_kind >= 3 ? ceil(h + m.top + m.bottom) : fmax(44, h + m.top + m.bottom);
}

/* ================= content views ================= */
/* UIListContentView: a list content configuration laid out on its own (like a list cell's content) */
@implementation UIListContentView { UIListContentConfiguration *_cfg; NSMutableDictionary *_views; }
- (instancetype)initWithConfiguration:(UIListContentConfiguration *)c { if ((self = [super initWithFrame:CGRectZero])) { _cfg = [c copy]; _views = [NSMutableDictionary dictionary]; } return self; }
- (UIListContentConfiguration *)configuration { return [_cfg copy]; }
- (void)setConfiguration:(UIListContentConfiguration *)c { _cfg = [c copy]; [self setNeedsLayout]; [self invalidateIntrinsicContentSize]; isim_ui_set_needs_display(); }
- (void)layoutSubviews { [super layoutSubviews]; if (_cfg) list_content(self, _cfg, _views, self.bounds.size.width, YES, _cfg.directionalLayoutMargins.leading, _cfg.directionalLayoutMargins.trailing, NULL); }
- (UIView *)_isim_contentPart:(NSString *)name { return _views[name]; }
- (CGSize)sizeThatFits:(CGSize)size {
    CGFloat W = size.width > 0 ? size.width : 320;
    return CGSizeMake(W, _cfg ? list_content(self, _cfg, [NSMutableDictionary dictionary], W, NO, _cfg.directionalLayoutMargins.leading, _cfg.directionalLayoutMargins.trailing, NULL) : 44);
}
- (CGSize)intrinsicContentSize { return CGSizeMake(UIViewNoIntrinsicMetric, [self sizeThatFits:CGSizeMake(self.bounds.size.width, 0)].height); }
@end
@implementation UIListContentConfiguration (IsimContentView)
- (UIView *)makeContentView { return [[UIListContentView alloc] initWithConfiguration:self]; }
@end
/* a custom content configuration (an ObjC one, or a Swift one boxed by the UIKit overlay): its content view fills the
   cell's contentView (pinned with constraints, so the cell sizes to it); an installed view that supports the new
   configuration takes it, else a new view replaces it */
static char kContentView;
UIView *isim_ui_install_content_configuration(UIView *contentView, id cfg) {
    UIView *cur = objc_getAssociatedObject(contentView, &kContentView);
    if (!cfg || [cfg isKindOfClass:[UIListContentConfiguration class]] || ![cfg respondsToSelector:@selector(makeContentView)]) {
        [cur removeFromSuperview]; objc_setAssociatedObject(contentView, &kContentView, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        return nil;
    }
    BOOL applied = NO;
    if (cur) {
        if ([cfg respondsToSelector:@selector(_isimApplyTo:)]) applied = ((BOOL (*)(id, SEL, UIView *))objc_msgSend)(cfg, @selector(_isimApplyTo:), cur);
        else if ([cur respondsToSelector:@selector(setConfiguration:)] && [cur isKindOfClass:[[cfg makeContentView] class]]) { [(id)cur setConfiguration:cfg]; applied = YES; }
    }
    if (!applied) {
        [cur removeFromSuperview];
        cur = [cfg makeContentView];
        if (!cur) return nil;
        cur.translatesAutoresizingMaskIntoConstraints = NO;
        [contentView addSubview:cur];
        [NSLayoutConstraint activateConstraints:@[[cur.leadingAnchor constraintEqualToAnchor:contentView.leadingAnchor], [cur.trailingAnchor constraintEqualToAnchor:contentView.trailingAnchor],
                                                  [cur.topAnchor constraintEqualToAnchor:contentView.topAnchor], [cur.bottomAnchor constraintEqualToAnchor:contentView.bottomAnchor]]];
        objc_setAssociatedObject(contentView, &kContentView, cur, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    }
    [cur setNeedsLayout];
    return cur;
}
/* the configuration for the cell's state (automaticallyUpdatesContentConfiguration; Swift configurations' updated(for:)) */
id isim_ui_content_configuration_for_state(id cfg, UIView *cell, BOOL selected, BOOL highlighted, BOOL editing, BOOL swiped, BOOL expanded) {
    if (![cfg respondsToSelector:@selector(_isimUpdatedWithState:)]) {      /* an app's own Objective-C configuration */
        extern UICellConfigurationState *isim_ui_cell_state(UIView *, BOOL, BOOL, BOOL, BOOL, BOOL);
        if (![cfg respondsToSelector:@selector(updatedConfigurationForState:)] || [cfg isKindOfClass:[UIListContentConfiguration class]]) return cfg;
        return [cfg updatedConfigurationForState:isim_ui_cell_state(cell, selected, highlighted, editing, swiped, expanded)] ?: cfg;
    }
    NSDictionary *state = @{ @"selected": @(selected), @"highlighted": @(highlighted), @"editing": @(editing), @"swiped": @(swiped), @"expanded": @(expanded),
                             @"disabled": @(!cell.userInteractionEnabled), @"traits": cell.traitCollection };
    return ((id (*)(id, SEL, NSDictionary *))objc_msgSend)(cfg, @selector(_isimUpdatedWithState:), state) ?: cfg;
}

/* ================= reusable views and cells ================= */
@interface UICollectionReusableView ()
@property (nullable, nonatomic, readwrite, copy) NSString *reuseIdentifier;
@property (nonatomic, weak) UICollectionView *_isim_cv;
@property (nonatomic, strong) NSMutableDictionary *_isim_listViews;
@end
@interface UICollectionView (IsimCells)
- (void)_isim_cellTouched:(UICollectionViewCell *)c phase:(int)phase;   /* 0 began, 1 ended inside, 2 cancelled */
- (void)_isim_interactiveMoveFrom:(NSIndexPath *)from to:(NSIndexPath *)to;
- (UICollectionLayoutListConfiguration *)_isim_listConfigForSection:(NSInteger)s;
@end
@interface UICollectionReusableView (IsimMetrics)
- (CGFloat)_isim_accessoryWidth;
- (CGFloat)_isim_leading;
@end
@implementation UICollectionReusableView
- (void)prepareForReuse {}
- (void)applyLayoutAttributes:(UICollectionViewLayoutAttributes *)a {}
- (UICollectionViewLayoutAttributes *)preferredLayoutAttributesFittingAttributes:(UICollectionViewLayoutAttributes *)a {
    int axes = a._isim_estimatedAxes;
    if (!axes) return a;
    UICollectionViewLayoutAttributes *r = [a copy];
    CGSize s = [self _isim_fitWidth:(axes & 1) ? 0 : a.size.width height:(axes & 2) ? 0 : a.size.height];
    r.size = CGSizeMake((axes & 1) ? s.width : a.size.width, (axes & 2) ? s.height : a.size.height);
    return r;
}
/* the size the view wants; 0 means "free" in that axis */
- (CGSize)_isim_fitWidth:(CGFloat)w height:(CGFloat)h {
    UIView *root = [self respondsToSelector:@selector(contentView)] ? [(id)self contentView] : self;
    id cfg = [self respondsToSelector:@selector(contentConfiguration)] ? [(id)self contentConfiguration] : nil;
    if ([cfg isKindOfClass:[UIListContentConfiguration class]]) {
        UIListContentConfiguration *c = cfg; CGFloat W = w > 0 ? w : 320;
        CGFloat acc = [self respondsToSelector:@selector(_isim_accessoryWidth)] ? [(id)self _isim_accessoryWidth] : 0;
        CGFloat lead = [self respondsToSelector:@selector(_isim_leading)] ? [(id)self _isim_leading] : c.directionalLayoutMargins.leading;
        CGFloat hh = list_content(root, c, [NSMutableDictionary dictionary], W - acc, NO, lead, c.directionalLayoutMargins.trailing, NULL);
        if (w <= 0) { CGSize ts = isim_ui_measure(c.text ?: @"", c.textProperties.font, 10000, 1); W = ts.width + lead + c.directionalLayoutMargins.trailing + acc; }
        return CGSizeMake(W, h > 0 ? h : hh);
    }
    CGSize fit;
    if (w > 0) fit = [root systemLayoutSizeFittingSize:CGSizeMake(w, 0) withHorizontalFittingPriority:UILayoutPriorityRequired verticalFittingPriority:UILayoutPriorityFittingSizeLevel];
    else if (h > 0) fit = [root systemLayoutSizeFittingSize:CGSizeMake(0, h) withHorizontalFittingPriority:UILayoutPriorityFittingSizeLevel verticalFittingPriority:UILayoutPriorityRequired];
    else fit = [root systemLayoutSizeFittingSize:UILayoutFittingCompressedSize];
    return CGSizeMake(ceil(fit.width), ceil(fit.height));
}
@end

@implementation UICollectionViewCell { UIView *_content; BOOL _isimNeedsConfig; }
- (instancetype)initWithFrame:(CGRect)f {
    if ((self = [super initWithFrame:f])) {
        _isimNeedsConfig = YES;
        _content = [[UIView alloc] initWithFrame:self.bounds];
        _content.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        [self addSubview:_content];
        _automaticallyUpdatesContentConfiguration = YES; _automaticallyUpdatesBackgroundConfiguration = YES;
    }
    return self;
}
- (instancetype)initWithCoder:(NSCoder *)c { return isim_ib_init_with_coder(self, c); }   /* UIStoryboard.m */
- (UIView *)contentView { return _content; }
- (void)setBackgroundView:(UIView *)v { [_backgroundView removeFromSuperview]; _backgroundView = v; if (v) { [self insertSubview:v atIndex:0]; v.frame = self.bounds; } }
- (void)setSelectedBackgroundView:(UIView *)v { [_selectedBackgroundView removeFromSuperview]; _selectedBackgroundView = v; if (v) { [self insertSubview:v atIndex:_backgroundView ? 1 : 0]; v.frame = self.bounds; } [self _isim_updateSelectionViews]; }
- (void)_isim_updateSelectionViews { _selectedBackgroundView.hidden = !(_selected || _highlighted); isim_ui_set_needs_display(); [self _isim_stateChanged]; }
- (void)setSelected:(BOOL)s { if (_selected == s) return; _selected = s; [self _isim_updateSelectionViews]; }
- (void)setHighlighted:(BOOL)h { if (_highlighted == h) return; _highlighted = h; [self _isim_updateSelectionViews]; }
- (void)setContentConfiguration:(id<UIContentConfiguration>)c {
    _contentConfiguration = [(id)c copy];
    if (![(id)_contentConfiguration isKindOfClass:[UIListContentConfiguration class]]) {     /* a reused list row's labels go */
        for (UIView *v in self._isim_listViews.allValues) [v removeFromSuperview];
        self._isim_listViews = nil;
    }
    isim_ui_install_content_configuration(_content, _contentConfiguration);
    [self setNeedsLayout]; isim_ui_set_needs_display();
}
- (BOOL)_isim_expandedState { return NO; }
- (BOOL)_isim_swipedState { return NO; }
/* a state change re-derives a Swift content configuration (updated(for:)) */
- (void)_isim_stateChanged {
    [self setNeedsUpdateConfiguration];
    if (!_automaticallyUpdatesContentConfiguration || !_contentConfiguration) return;
    id next = isim_ui_content_configuration_for_state(_contentConfiguration, self, _selected, _highlighted, self._isim_cv.isEditing, [self _isim_swipedState], [self _isim_expandedState]);
    if (next != _contentConfiguration) { _contentConfiguration = next; isim_ui_install_content_configuration(_content, next); }
}
- (void)prepareForReuse { [super prepareForReuse]; self.selected = NO; self.highlighted = NO; [self setNeedsUpdateConfiguration]; }
- (void)setNeedsUpdateConfiguration { _isimNeedsConfig = YES; [self setNeedsLayout]; }
- (CGFloat)_isim_leading { UIListContentConfiguration *c = (id)_contentConfiguration; return [c isKindOfClass:[UIListContentConfiguration class]] ? c.directionalLayoutMargins.leading : 0; }
- (CGFloat)_isim_accessoryWidth { return 0; }
- (void)layoutSubviews {
    if (_isimNeedsConfig) {                              /* the Swift configurationUpdateHandler (UIKit overlay) */
        _isimNeedsConfig = NO;
        [self _isim_runConfigurationUpdate];                  /* the override point (Swift subclasses too), then the handler */
    }
    [super layoutSubviews];
    _backgroundView.frame = self.bounds; _selectedBackgroundView.frame = self.bounds;
    UIListContentConfiguration *cfg = [(id)_contentConfiguration isKindOfClass:[UIListContentConfiguration class]] ? (id)_contentConfiguration : nil;
    if (cfg) {
        if (!self._isim_listViews) self._isim_listViews = [NSMutableDictionary dictionary];
        list_content(_content, cfg, self._isim_listViews, _content.bounds.size.width, YES, [self _isim_leading], cfg.directionalLayoutMargins.trailing, NULL);
    }
}
- (void)_isim_drawContent {
    if (_backgroundConfiguration && !self.backgroundColor) isim_ui_draw_background_configuration(_backgroundConfiguration, self, nil);
}
/* touches: highlight, select on touch up; a scroll pan cancels them */
- (void)touchesBegan:(NSSet *)t withEvent:(UIEvent *)e { [self._isim_cv _isim_cellTouched:self phase:0]; }
- (void)touchesMoved:(NSSet *)t withEvent:(UIEvent *)e {}
- (void)touchesEnded:(NSSet *)t withEvent:(UIEvent *)e { [self._isim_cv _isim_cellTouched:self phase:CGRectContainsPoint(self.bounds, [t.anyObject locationInView:self]) ? 1 : 2]; }
- (void)touchesCancelled:(NSSet *)t withEvent:(UIEvent *)e { [self._isim_cv _isim_cellTouched:self phase:2]; }
@end

/* ---- cell accessories ---- */
const CGFloat UICellAccessoryStandardDimension = -CGFLOAT_MAX;
@implementation UICellAccessory
- (instancetype)init { if ((self = [super init])) _reservedLayoutWidth = UICellAccessoryStandardDimension; return self; }
- (id)copyWithZone:(NSZone *)z { return self; }       /* immutable once configured */
@end
@implementation UICellAccessoryDisclosureIndicator @end
@implementation UICellAccessoryCheckmark @end
@implementation UICellAccessoryDetail @end
@implementation UICellAccessoryDelete
- (instancetype)init { if ((self = [super init])) self.displayedState = UICellAccessoryDisplayedWhenEditing; return self; }
@end
@implementation UICellAccessoryReorder
- (instancetype)init { if ((self = [super init])) { self.displayedState = UICellAccessoryDisplayedWhenEditing; _showsVerticalSeparator = YES; } return self; }
@end
@implementation UICellAccessoryOutlineDisclosure @end
@implementation UICellAccessoryLabel
- (instancetype)initWithText:(NSString *)text {
    if ((self = [super init])) { _text = [text copy]; _font = [UIFont preferredFontForTextStyle:UIFontTextStyleBody]; _adjustsFontForContentSizeCategory = YES; }
    return self;
}
@end
@implementation UICellAccessoryCustomView
- (instancetype)initWithCustomView:(UIView *)v placement:(NSInteger)p { if ((self = [super init])) { _customView = v; _placement = p; } return self; }
@end

@interface UICollectionViewListCell ()
@property (nonatomic) BOOL _isim_separator;
@property (nonatomic) int _isim_style;           /* 0 plain, 1 grouped, 2 inside an inset-grouped card, 3 supplementary */
@end
@implementation UICollectionViewListCell { NSMutableArray<UIControl *> *_accButtons;
    UIPanGestureRecognizer *_swipePan; CGFloat _swipe, _swipeStart; BOOL _swipeLeading, _swipeTracking, _fullSwipe;
    NSArray<UIContextualAction *> *_swipeActions; UIView *_actionsView; }
- (instancetype)initWithFrame:(CGRect)f {
    if ((self = [super initWithFrame:f])) {
        _indentationWidth = 10;
        _swipePan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(_isim_swiped:)];
        [_swipePan _isim_setExclusive:YES];          /* a row swipe locks out the list's scrolling */
        [self addGestureRecognizer:_swipePan];
    }
    return self;
}
/* ---- swipe actions (UICollectionLayoutListConfiguration leading/trailing providers), like table rows ---- */
- (NSArray<UIContextualAction *> *)_isim_swipeActionsLeading:(BOOL)leading full:(BOOL *)full {
    UICollectionView *cv = self._isim_cv;
    NSIndexPath *ip = [cv indexPathForCell:self];
    UICollectionLayoutListConfiguration *lc = ip ? [cv _isim_listConfigForSection:ip.section] : nil;
    UICollectionLayoutListSwipeActionsConfigurationProvider p = leading ? lc.leadingSwipeActionsConfigurationProvider : lc.trailingSwipeActionsConfigurationProvider;
    UISwipeActionsConfiguration *c = p ? p(ip) : nil;
    if (full) *full = c.performsFirstActionWithFullSwipe;
    return c.actions ?: @[];
}
- (BOOL)gestureRecognizerShouldBegin:(UIGestureRecognizer *)g {
    if (g != _swipePan) return [super gestureRecognizerShouldBegin:g];
    CGPoint tr = [_swipePan translationInView:self];
    if (fabs(tr.x) < fabs(tr.y) * 1.2) return NO;                   /* vertical: the list scrolls */
    if (_swipe != 0) return YES;
    _swipeLeading = tr.x > 0;
    return [self _isim_swipeActionsLeading:_swipeLeading full:NULL].count > 0;
}
- (CGFloat)_isim_actionWidth:(UIContextualAction *)a { return fmax(74, isim_ui_measure(a.title ?: @"", [UIFont systemFontOfSize:15], 300, 1).width + 30); }
- (CGFloat)_isim_actionsWidth { CGFloat w = 0; for (UIContextualAction *a in _swipeActions) w += [self _isim_actionWidth:a]; return w; }
- (void)_isim_swiped:(UIPanGestureRecognizer *)g {
    CGPoint tr = [g translationInView:self];
    if (g.state == UIGestureRecognizerStateBegan) {
        if (_swipe != 0) _swipeLeading = _swipe > 0;
        BOOL full = NO;
        _swipeActions = [self _isim_swipeActionsLeading:_swipeLeading full:&full];
        _swipeTracking = _swipeActions.count > 0;
        if (!_swipeTracking) return;
        _fullSwipe = full; _swipeStart = _swipe;
        for (UICollectionViewCell *c in self._isim_cv.visibleCells) if (c != self && [c isKindOfClass:[UICollectionViewListCell class]]) [(UICollectionViewListCell *)c _isim_closeSwipe];
        self.highlighted = NO;
        [self _isim_buildActionsView];
    }
    if (!_swipeTracking) return;
    CGFloat W = self.bounds.size.width, open = [self _isim_actionsWidth], sign = _swipeLeading ? 1 : -1;
    CGFloat x = _swipeLeading ? fmax(0, _swipeStart + tr.x) : fmin(0, _swipeStart + tr.x);
    if (g.state == UIGestureRecognizerStateChanged || g.state == UIGestureRecognizerStateBegan) { [UIView performWithoutAnimation:^{ [self _isim_setSwipe:x]; }]; return; }
    _swipeTracking = NO;
    UIContextualAction *first = _swipeActions.firstObject;
    if (sign * x > W * 0.6 && first && _fullSwipe) { [self _isim_perform:first]; return; }
    BOOL stay = sign * x > open / 2 || sign * [g velocityInView:self].x > 500;
    [UIView animateWithDuration:0.3 delay:0 usingSpringWithDamping:1 initialSpringVelocity:0 options:0 animations:^{ [self _isim_setSwipe:stay ? sign * open : 0]; }
                     completion:^(BOOL f) { if (!stay) { [self->_actionsView removeFromSuperview]; self->_actionsView = nil; } }];
}
- (void)_isim_buildActionsView {
    [_actionsView removeFromSuperview];
    UIView *v = [UIView new]; v.clipsToBounds = YES;
    for (UIContextualAction *a in _swipeActions) {
        UIButton *b = [UIButton buttonWithType:UIButtonTypeCustom];
        [b setTitle:a.title forState:UIControlStateNormal];
        [b setTitleColor:UIColor.whiteColor forState:UIControlStateNormal];
        b.titleLabel.font = [UIFont systemFontOfSize:15];
        if (a.image && !a.title.length) [b setImage:a.image forState:UIControlStateNormal];
        b.backgroundColor = a.backgroundColor ?: (a.style == UIContextualActionStyleDestructive ? UIColor.systemRedColor : UIColor.systemGrayColor);
        b.accessibilityIdentifier = [@"swipe-" stringByAppendingString:a.title ?: @"action"];
        __weak UICollectionViewListCell *ws = self; __weak UIContextualAction *wa = a;
        [b addAction:[UIAction actionWithHandler:^(UIAction *x) { [ws _isim_perform:wa]; }] forControlEvents:UIControlEventTouchUpInside];
        [v addSubview:b];
    }
    _actionsView = v;
    [self addSubview:v];
}
- (void)_isim_setSwipe:(CGFloat)x {
    _swipe = x;
    CGRect b = self.bounds; CGFloat w = fabs(x); BOOL leading = x > 0;
    _actionsView.frame = leading ? CGRectMake(0, 0, w, b.size.height) : CGRectMake(b.size.width - w, 0, w, b.size.height);
    CGFloat total = [self _isim_actionsWidth], left = w;
    for (NSUInteger i = 0; i < _swipeActions.count && i < _actionsView.subviews.count; i++) {
        CGFloat aw = total > 0 ? [self _isim_actionWidth:_swipeActions[i]] * (w / total) : 0;
        if (i + 1 == _swipeActions.count) aw = left;
        _actionsView.subviews[i].frame = leading ? CGRectMake(w - left, 0, aw, b.size.height) : CGRectMake(left - aw, 0, aw, b.size.height);
        left -= aw;
    }
    [self setNeedsLayout]; [self layoutIfNeeded];
    isim_ui_set_needs_display();
}
- (void)_isim_closeSwipe {
    if (_swipe == 0) return;
    [UIView animateWithDuration:0.3 delay:0 usingSpringWithDamping:1 initialSpringVelocity:0 options:0 animations:^{ [self _isim_setSwipe:0]; }
                     completion:^(BOOL f) { [self->_actionsView removeFromSuperview]; self->_actionsView = nil; }];
}
- (void)_isim_perform:(UIContextualAction *)a {
    if (!a) return;
    NSLog(@"isim: list swipe action %@", a.title ?: @"(image)");
    __weak UICollectionViewListCell *ws = self;
    a.handler(a, _actionsView ?: self, ^(BOOL performed) { [ws _isim_closeSwipe]; });
}
- (void)prepareForReuse { [super prepareForReuse]; _swipe = 0; [_actionsView removeFromSuperview]; _actionsView = nil; }
- (BOOL)_isim_expandedState { return [self _isim_outlineState] == 2; }
/* reordering: the row follows the finger; on release it moves where its center is (the data source decides) */
- (void)_isim_reorderPan:(UIPanGestureRecognizer *)g {
    UICollectionView *cv = self._isim_cv;
    CGFloat dy = [g translationInView:cv].y;
    if (g.state == UIGestureRecognizerStateBegan) { [self.superview bringSubviewToFront:self]; self.alpha = 0.9; }
    if (g.state == UIGestureRecognizerStateBegan || g.state == UIGestureRecognizerStateChanged) { self.transform = CGAffineTransformMakeTranslation(0, dy); return; }
    NSIndexPath *from = [cv indexPathForCell:self];
    CGPoint c = [self.superview convertPoint:self.center toView:cv];
    c.y += dy;                                                         /* the transform moved it; center did not */
    self.transform = CGAffineTransformIdentity; self.alpha = 1;
    NSIndexPath *to = [cv indexPathForItemAtPoint:c];
    if (!to) {                                                         /* past the last row of a section: its end */
        NSInteger s = from.section, n = [cv numberOfItemsInSection:s];
        UICollectionViewLayoutAttributes *last = n ? [cv layoutAttributesForItemAtIndexPath:[NSIndexPath indexPathForItem:n - 1 inSection:s]] : nil;
        if (last && c.y > CGRectGetMaxY(last.frame)) to = last.indexPath; else if (n) to = [NSIndexPath indexPathForItem:0 inSection:s];
    }
    if (g.state == UIGestureRecognizerStateEnded && from && to && ![from isEqual:to]) [cv _isim_interactiveMoveFrom:from to:to];
}
- (BOOL)_isim_swipedState { return _swipe != 0; }
/* outlines (diffable section snapshots in the Swift overlay): 0 none, 1 collapsed, 2 expanded */
- (NSInteger)_isim_outlineState {
    UICollectionView *cv = self._isim_cv; id ds = cv.dataSource; NSIndexPath *ip = [cv indexPathForCell:self];
    return ip && [ds respondsToSelector:@selector(_isim_outlineStateAt:)] ? ((NSInteger (*)(id, SEL, NSIndexPath *))objc_msgSend)(ds, @selector(_isim_outlineStateAt:), ip) : 0;
}
- (void)_isim_toggleOutline {
    UICollectionView *cv = self._isim_cv; id ds = cv.dataSource; NSIndexPath *ip = [cv indexPathForCell:self];
    if (ip && [ds respondsToSelector:@selector(_isim_toggleOutlineAt:)]) ((void (*)(id, SEL, NSIndexPath *))objc_msgSend)(ds, @selector(_isim_toggleOutlineAt:), ip);
    else NSLog(@"isim: outline disclosure: the data source has no section snapshot for this row");
}
- (void)touchesBegan:(NSSet *)t withEvent:(UIEvent *)e {
    if (_swipe != 0) { [self _isim_closeSwipe]; return; }                /* a tap on an open row closes it */
    [super touchesBegan:t withEvent:e];
}
- (UIListContentConfiguration *)defaultContentConfiguration { return [UIListContentConfiguration cellConfiguration]; }
- (void)setAccessories:(NSArray<UICellAccessory *> *)a {
    for (UICellAccessory *o in _accessories) if ([o isKindOfClass:[UICellAccessoryCustomView class]]) [((UICellAccessoryCustomView *)o).customView removeFromSuperview];
    _accessories = [a copy];
    for (UICellAccessory *o in _accessories) if ([o isKindOfClass:[UICellAccessoryCustomView class]]) [self addSubview:((UICellAccessoryCustomView *)o).customView];
    [self setNeedsLayout]; isim_ui_set_needs_display();
}
- (BOOL)_isim_editing { return self._isim_cv.isEditing; }
- (BOOL)_isim_shown:(UICellAccessory *)a {
    if (a.hidden) return NO;
    BOOL e = [self _isim_editing];
    return a.displayedState == UICellAccessoryDisplayedAlways || (e && a.displayedState == UICellAccessoryDisplayedWhenEditing) || (!e && a.displayedState == UICellAccessoryDisplayedWhenNotEditing);
}
static NSString *popup_title(UICellAccessoryPopUpMenu *a) {       /* the pop-up menu accessory shows the selected item */
    NSMutableArray *stack = [NSMutableArray arrayWithObject:a.menu]; UIAction *first = nil;
    while (stack.count) {
        UIMenu *m = stack.firstObject; [stack removeObjectAtIndex:0];
        for (UIMenuElement *e in m.children) {
            if ([e isKindOfClass:[UIMenu class]]) [stack addObject:e];
            else if ([e isKindOfClass:[UIAction class]]) { if (((UIAction *)e).state == UIMenuElementStateOn) return e.title; if (!first) first = (UIAction *)e; }
        }
    }
    return first.title ?: @"";
}
static CGFloat acc_natural_width(UICellAccessory *a);
/* the width an accessory takes: its own, or the width it reserves when that is wider */
static CGFloat acc_width(UICellAccessory *a) {
    CGFloat w = acc_natural_width(a), r = a.reservedLayoutWidth;
    return r > 0 ? fmax(w, r) : w;
}
static UIFont *acc_label_font(UICellAccessoryLabel *a) { return a.font ?: [UIFont systemFontOfSize:17]; }
static CGFloat acc_natural_width(UICellAccessory *a) {
    if ([a isKindOfClass:[UICellAccessoryInsert class]] || [a isKindOfClass:[UICellAccessoryMultiselect class]]) return 22 + 16;
    if ([a isKindOfClass:[UICellAccessoryPopUpMenu class]]) return ceil(isim_ui_measure(popup_title((UICellAccessoryPopUpMenu *)a), [UIFont systemFontOfSize:17], 300, 1).width) + 6 + 12 + 12;
    if ([a isKindOfClass:[UICellAccessoryDisclosureIndicator class]]) return 9 + 12;
    if ([a isKindOfClass:[UICellAccessoryCheckmark class]]) return 16 + 12;
    if ([a isKindOfClass:[UICellAccessoryDetail class]]) return 22 + 12;
    if ([a isKindOfClass:[UICellAccessoryDelete class]]) return 22 + 16;
    if ([a isKindOfClass:[UICellAccessoryReorder class]]) return 20 + 12;
    if ([a isKindOfClass:[UICellAccessoryOutlineDisclosure class]]) return 13 + 12;
    if ([a isKindOfClass:[UICellAccessoryLabel class]]) return isim_ui_measure(((UICellAccessoryLabel *)a).text, acc_label_font((UICellAccessoryLabel *)a), 300, 1).width + 8;
    if ([a isKindOfClass:[UICellAccessoryCustomView class]]) return ((UICellAccessoryCustomView *)a).customView.bounds.size.width + 12;
    return 0;
}
static BOOL acc_leading(UICellAccessory *a) {
    return [a isKindOfClass:[UICellAccessoryDelete class]] || [a isKindOfClass:[UICellAccessoryInsert class]] || [a isKindOfClass:[UICellAccessoryMultiselect class]] || ([a isKindOfClass:[UICellAccessoryCustomView class]] && ((UICellAccessoryCustomView *)a).placement == 0);
}
- (CGFloat)_isim_accessoryWidth { CGFloat w = 0; for (UICellAccessory *a in _accessories) if ([self _isim_shown:a] && !acc_leading(a)) w += acc_width(a); return w; }
- (CGFloat)_isim_leadingAccessoryWidth { CGFloat w = 0; for (UICellAccessory *a in _accessories) if ([self _isim_shown:a] && acc_leading(a)) w += acc_width(a); return w; }
- (CGFloat)_isim_leading {
    UIListContentConfiguration *c = (id)self.contentConfiguration;
    CGFloat base = [c isKindOfClass:[UIListContentConfiguration class]] ? c.directionalLayoutMargins.leading : 20;
    return base + _indentationLevel * _indentationWidth;
}
- (void)layoutSubviews {
    CGRect b = self.bounds; CGFloat lead = [self _isim_leadingAccessoryWidth], trail = [self _isim_accessoryWidth];
    self.contentView.autoresizingMask = UIViewAutoresizingNone;
    self.contentView.frame = CGRectMake(lead + _swipe, 0, b.size.width - lead - trail, b.size.height);
    [super layoutSubviews];
    if (_actionsView) [self bringSubviewToFront:_actionsView];
    /* tappable accessories and custom views */
    for (UIControl *c in _accButtons) [c removeFromSuperview];
    _accButtons = [NSMutableArray array];
    CGFloat right = b.size.width - 4 + _swipe, left = 4 + _swipe;
    for (UICellAccessory *a in _accessories.reverseObjectEnumerator) {
        if (![self _isim_shown:a] || acc_leading(a)) continue;
        CGFloat w = acc_width(a);
        if ([a isKindOfClass:[UICellAccessoryCustomView class]]) { UIView *v = ((UICellAccessoryCustomView *)a).customView; CGSize s = v.bounds.size; v.frame = CGRectMake(right - w + 4, (b.size.height - s.height) / 2, s.width, s.height); }
        void (^h)(void) = [a respondsToSelector:@selector(actionHandler)] ? (void (^)(void))((id (*)(id, SEL))objc_msgSend)(a, @selector(actionHandler)) : nil;
        if (!h && [a isKindOfClass:[UICellAccessoryOutlineDisclosure class]]) {   /* no handler: the data source expands / collapses the row */
            __weak UICollectionViewListCell *ws = self;
            h = ^{ [ws _isim_toggleOutline]; };
        }
        if (!h && [a isKindOfClass:[UICellAccessoryPopUpMenu class]]) {      /* a tap shows the menu */
            __weak UICollectionViewListCell *ws = self; UIMenu *menu = ((UICellAccessoryPopUpMenu *)a).menu; CGRect r = CGRectMake(right - w, 0, w, b.size.height);
            h = ^{ [ws _isim_presentMenu:menu fromRect:r]; };
        }
        if (h) [self _isim_button:CGRectMake(right - w, 0, w, b.size.height) handler:h name:a];
        if ([a isKindOfClass:[UICellAccessoryReorder class]]) {                 /* the grip: drag the row to reorder */
            UIControl *grip = [[UIControl alloc] initWithFrame:CGRectMake(right - w, 0, w, b.size.height)];
            grip.accessibilityIdentifier = @"accessory-reorder";
            UIPanGestureRecognizer *pan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(_isim_reorderPan:)];
            [pan _isim_setExclusive:YES];
            [grip addGestureRecognizer:pan];
            [self addSubview:grip]; [_accButtons addObject:grip];
        }
        right -= w;
    }
    for (UICellAccessory *a in _accessories) {
        if (![self _isim_shown:a] || !acc_leading(a)) continue;
        CGFloat w = acc_width(a);
        if ([a isKindOfClass:[UICellAccessoryCustomView class]]) { UIView *v = ((UICellAccessoryCustomView *)a).customView; CGSize s = v.bounds.size; v.frame = CGRectMake(left + 12, (b.size.height - s.height) / 2, s.width, s.height); }
        void (^h)(void) = [a respondsToSelector:@selector(actionHandler)] ? (void (^)(void))((id (*)(id, SEL))objc_msgSend)(a, @selector(actionHandler)) : nil;
        if (h) [self _isim_button:CGRectMake(left, 0, w, b.size.height) handler:h name:a];
        left += w;
    }
}
- (void)_isim_button:(CGRect)r handler:(void (^)(void))h name:(UICellAccessory *)a {
    UIControl *c = [[UIControl alloc] initWithFrame:r];
    NSString *kind = [NSStringFromClass([a class]) stringByReplacingOccurrencesOfString:@"UICellAccessory" withString:@""].lowercaseString;
    c.accessibilityIdentifier = [@"accessory-" stringByAppendingString:kind];
    [c addAction:[UIAction actionWithHandler:^(UIAction *x) { h(); }] forControlEvents:UIControlEventTouchUpInside];
    [self addSubview:c]; [_accButtons addObject:c];
}
- (void)_isim_drawContent {
    CGSize s = self.bounds.size;
    int st = self._isim_style;
    UIColor *bg = st == 1 ? UIColor.secondarySystemGroupedBackgroundColor : st == 0 ? UIColor.systemBackgroundColor : nil;
    double c[4];
    if (!self.backgroundColor && self.backgroundConfiguration) isim_ui_draw_background_configuration(self.backgroundConfiguration, self, bg);
    else if (!self.backgroundColor && bg) { isim_ui_rgba(bg, c); isim_gfx_fill_rounded(0, 0, s.width, s.height, 0, c); }
    if (self.highlighted || self.selected) { isim_ui_rgba(UIColor.systemGray4Color, c); isim_gfx_fill_rounded(0, 0, s.width, s.height, 0, c); }
}
- (void)_isim_drawOverlay {
    CGSize s = self.bounds.size;
    CGFloat right = s.width + _swipe, left = _swipe;                 /* accessories move with a swiped row */
    for (UICellAccessory *a in _accessories.reverseObjectEnumerator) {
        if (![self _isim_shown:a] || acc_leading(a)) continue;
        CGFloat w = acc_width(a); UIColor *tint = a.tintColor;
        NSString *sym = nil; CGFloat h = 0; UIColor *def = UIColor.tertiaryLabelColor;
        if ([a isKindOfClass:[UICellAccessoryDisclosureIndicator class]]) { sym = @"chevron.right"; h = 13; }
        else if ([a isKindOfClass:[UICellAccessoryCheckmark class]]) { sym = @"checkmark"; h = 15; def = self.tintColor ?: UIColor.systemBlueColor; }
        else if ([a isKindOfClass:[UICellAccessoryDetail class]]) { sym = @"info.circle"; h = 22; def = self.tintColor ?: UIColor.systemBlueColor; }
        else if ([a isKindOfClass:[UICellAccessoryReorder class]]) {
            sym = @"line.3.horizontal"; h = 14;
            if (((UICellAccessoryReorder *)a).showsVerticalSeparator) {           /* a hairline between the content and the grip */
                double sep[4]; isim_ui_rgba(UIColor.separatorColor, sep);
                isim_gfx_fill_rounded(right - w, s.height * 0.2, 1.0 / 3, s.height * 0.6, 0, sep);
            }
        }
        else if ([a isKindOfClass:[UICellAccessoryOutlineDisclosure class]]) { sym = [self _isim_outlineState] == 2 ? @"chevron.down" : @"chevron.right"; h = 13; def = self.tintColor ?: UIColor.systemBlueColor; }
        if (sym) {
            UIImage *im = [UIImage systemImageNamed:sym]; CGSize i = im.size; double k = h / fmax(1, i.height);
            if (isim_ui_glass() && [sym hasPrefix:@"chevron."]) {               /* the symbol's own size */
                im = [UIImage systemImageNamed:sym withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:17 weight:UIImageSymbolWeightSemibold scale:UIImageSymbolScaleSmall]];
                i = im.size; h = i.height; k = 1;
            }
            CGFloat u = isim_ui_device()->scale, y = (s.height - h) / 2;
            [im _isim_drawInRect:CGRectMake(right - 12 - i.width * k + 4, isim_ui_glass() ? ceil(y * u - .51) / u : y, i.width * k, h) tint:tint ?: def alpha:1];
        } else if ([a isKindOfClass:[UICellAccessoryPopUpMenu class]]) {
            NSString *t = popup_title((UICellAccessoryPopUpMenu *)a); UIFont *f = [UIFont systemFontOfSize:17]; CGSize ts = isim_ui_measure(t, f, 300, 1);
            UIImage *ch = [UIImage systemImageNamed:@"chevron.up.chevron.down"]; CGSize ci = ch.size; double k = 14 / fmax(1, ci.height);
            [ch _isim_drawInRect:CGRectMake(right - 12 - ci.width * k + 4, (s.height - 14) / 2, ci.width * k, 14) tint:tint ?: UIColor.secondaryLabelColor alpha:1];
            isim_ui_draw_text(t, f, tint ?: UIColor.secondaryLabelColor, CGRectMake(right - 12 - ci.width * k - 2 - ts.width, (s.height - ts.height) / 2, ts.width, ts.height), NSTextAlignmentLeft, 1, 1);
        } else if ([a isKindOfClass:[UICellAccessoryLabel class]]) {
            NSString *t = ((UICellAccessoryLabel *)a).text; UIFont *f = acc_label_font((UICellAccessoryLabel *)a); CGSize ts = isim_ui_measure(t, f, 300, 1);
            isim_ui_draw_text(t, f, tint ?: UIColor.secondaryLabelColor, CGRectMake(right - ts.width - 4, (s.height - ts.height) / 2, ts.width, ts.height), NSTextAlignmentLeft, 1, 1);
        }
        right -= w;
    }
    for (UICellAccessory *a in _accessories) {
        if (![self _isim_shown:a] || !acc_leading(a)) continue;
        if ([a isKindOfClass:[UICellAccessoryDelete class]]) {
            UIImage *minus = [UIImage systemImageNamed:@"minus.circle.fill"];
            [minus _isim_drawInRect:CGRectMake(left + 16, (s.height - 22) / 2, 22, 22) tint:a.tintColor ?: UIColor.systemRedColor alpha:1];
        } else if ([a isKindOfClass:[UICellAccessoryInsert class]]) {          /* a green plus */
            UIImage *plus = [UIImage systemImageNamed:@"plus.circle.fill"];
            [plus _isim_drawInRect:CGRectMake(left + 16, (s.height - 22) / 2, 22, 22) tint:a.tintColor ?: UIColor.systemGreenColor alpha:1];
        } else if ([a isKindOfClass:[UICellAccessoryMultiselect class]]) {     /* an empty circle, checked while selected */
            UIImage *mark = [UIImage systemImageNamed:self.selected ? @"checkmark.circle.fill" : @"circle"];
            [mark _isim_drawInRect:CGRectMake(left + 16, (s.height - 22) / 2, 22, 22) tint:self.selected ? (a.tintColor ?: self.tintColor ?: UIColor.systemBlueColor) : UIColor.tertiaryLabelColor alpha:1];
        }
        left += acc_width(a);
    }
    NSIndexPath *myPath = [self._isim_cv indexPathForCell:self];
    UIListSeparatorConfiguration *sc = isim_ui_row_separator(myPath ? [self._isim_cv _isim_listConfigForSection:myPath.section] : nil, myPath);
    BOOL showSep = self._isim_separator;
    if (sc.bottomSeparatorVisibility == UIListSeparatorVisibilityHidden) showSep = NO;
    else if (sc.bottomSeparatorVisibility == UIListSeparatorVisibilityVisible) showSep = YES;
    if (showSep) {
        double sep[4]; isim_ui_rgba(sc ? (self.selected && self._isim_cv.allowsMultipleSelection ? sc.multipleSelectionColor : sc.color) : UIColor.separatorColor, sep);
        CGFloat x = [self _isim_leadingAccessoryWidth] + [self _isim_leading];
        UIListContentConfiguration *cfg = (id)self.contentConfiguration;
        if ([cfg isKindOfClass:[UIListContentConfiguration class]] && cfg.image) { CGFloat tx = 0; list_content(self.contentView, cfg, [NSMutableDictionary dictionary], self.contentView.bounds.size.width, NO, [self _isim_leading], 0, &tx); x = [self _isim_leadingAccessoryWidth] + tx; }
        CGFloat gx = isim_ui_separator_guide_x(self), endX = s.width;
        if (!isnan(gx)) x = gx;                                          /* separatorLayoutGuide moved it */
        NSDirectionalEdgeInsets bi = sc ? sc.bottomSeparatorInsets : UIListSeparatorAutomaticInsets;
        if (bi.leading != UIListSeparatorAutomaticInsets.leading) x = bi.leading;
        if (bi.trailing != UIListSeparatorAutomaticInsets.trailing) endX = s.width - bi.trailing;
        isim_gfx_fill_rounded(x, s.height - 1.0 / 3, fmax(0, endX - x), 1.0 / 3, 0, sep);
    }
}
@end

@interface UICollectionViewLayout ()
@property (nullable, nonatomic, readwrite, weak) UICollectionView *collectionView;
@property (nonatomic) BOOL _isim_valid;
@property (nonatomic, strong) NSMutableDictionary<NSString *, Class> *_isim_decorationClasses;
@end

/* ================= transition layout ================= */
@implementation UICollectionViewTransitionLayout { NSMutableDictionary<NSString *, NSNumber *> *_values; }
- (instancetype)initWithCurrentLayout:(UICollectionViewLayout *)a nextLayout:(UICollectionViewLayout *)b {
    if ((self = [super init])) { _currentLayout = a; _nextLayout = b; _values = [NSMutableDictionary dictionary]; }
    return self;
}
- (instancetype)initWithCoder:(NSCoder *)c { return [self initWithCurrentLayout:[UICollectionViewLayout new] nextLayout:[UICollectionViewLayout new]]; }
- (void)setTransitionProgress:(CGFloat)p { _transitionProgress = p; [self invalidateLayout]; }
- (void)updateValue:(CGFloat)v forAnimatedKey:(NSString *)k { if (k) _values[k] = @(v); }
- (CGFloat)valueForAnimatedKey:(NSString *)k { return _values[k].doubleValue; }
- (void)prepareLayout {
    UICollectionView *cv = self.collectionView;
    for (UICollectionViewLayout *l in @[_currentLayout, _nextLayout]) {          /* both layouts see the collection view */
        [l setValue:cv forKey:@"collectionView"];
        if (!l._isim_valid) { [l prepareLayout]; l._isim_valid = YES; }
    }
}
static CGFloat lerp(CGFloat a, CGFloat b, CGFloat t) { return a + (b - a) * t; }
- (CGSize)collectionViewContentSize {
    CGSize a = _currentLayout.collectionViewContentSize, b = _nextLayout.collectionViewContentSize;
    CGFloat t = fmax(0, fmin(1, _transitionProgress));
    return CGSizeMake(lerp(a.width, b.width, t), lerp(a.height, b.height, t));
}
static NSString *attr_key(UICollectionViewLayoutAttributes *a) {
    return [NSString stringWithFormat:@"%ld/%@/%ld/%ld", (long)a.representedElementCategory, a.representedElementKind ?: @"", (long)a.indexPath.section, (long)a.indexPath.item];
}
- (UICollectionViewLayoutAttributes *)_isim_mix:(UICollectionViewLayoutAttributes *)a with:(UICollectionViewLayoutAttributes *)b {
    CGFloat t = fmax(0, fmin(1, _transitionProgress));
    UICollectionViewLayoutAttributes *r = [(a ?: b) copy];
    if (a && b) {
        r.center = CGPointMake(lerp(a.center.x, b.center.x, t), lerp(a.center.y, b.center.y, t));
        r.size = CGSizeMake(lerp(a.size.width, b.size.width, t), lerp(a.size.height, b.size.height, t));
        r.alpha = lerp(a.alpha, b.alpha, t);
        CGAffineTransform x = a.transform, y = b.transform;
        r.transform = CGAffineTransformMake(lerp(x.a, y.a, t), lerp(x.b, y.b, t), lerp(x.c, y.c, t), lerp(x.d, y.d, t), lerp(x.tx, y.tx, t), lerp(x.ty, y.ty, t));
        r.zIndex = t < 0.5 ? a.zIndex : b.zIndex;
    } else r.alpha = (a ? 1 - t : t) * r.alpha;       /* only in one layout: fades */
    return r;
}
- (NSArray *)layoutAttributesForElementsInRect:(CGRect)rect {
    CGRect big = CGRectInset(rect, -rect.size.width, -rect.size.height);            /* items moving in from outside */
    NSMutableDictionary *from = [NSMutableDictionary dictionary], *to = [NSMutableDictionary dictionary];
    for (UICollectionViewLayoutAttributes *a in [_currentLayout layoutAttributesForElementsInRect:big]) from[attr_key(a)] = a;
    for (UICollectionViewLayoutAttributes *b in [_nextLayout layoutAttributesForElementsInRect:big]) to[attr_key(b)] = b;
    NSMutableArray *out = [NSMutableArray array];
    NSMutableSet *keys = [NSMutableSet setWithArray:from.allKeys]; [keys addObjectsFromArray:to.allKeys];
    for (NSString *k in keys) {
        UICollectionViewLayoutAttributes *a = from[k], *b = to[k];
        if (!a && b.representedElementCategory == UICollectionElementCategoryCell) a = [_currentLayout layoutAttributesForItemAtIndexPath:b.indexPath];
        if (!b && a.representedElementCategory == UICollectionElementCategoryCell) b = [_nextLayout layoutAttributesForItemAtIndexPath:a.indexPath];
        UICollectionViewLayoutAttributes *m = [self _isim_mix:a with:b];
        if (CGRectIntersectsRect(m.frame, rect)) [out addObject:m];
    }
    return out;
}
- (UICollectionViewLayoutAttributes *)layoutAttributesForItemAtIndexPath:(NSIndexPath *)ip {
    return [self _isim_mix:[_currentLayout layoutAttributesForItemAtIndexPath:ip] with:[_nextLayout layoutAttributesForItemAtIndexPath:ip]];
}
- (UICollectionViewLayoutAttributes *)layoutAttributesForSupplementaryViewOfKind:(NSString *)k atIndexPath:(NSIndexPath *)ip {
    return [self _isim_mix:[_currentLayout layoutAttributesForSupplementaryViewOfKind:k atIndexPath:ip] with:[_nextLayout layoutAttributesForSupplementaryViewOfKind:k atIndexPath:ip]];
}
@end

/* ================= base layout ================= */
@implementation UICollectionViewLayout
- (instancetype)init { return [super init]; }
- (instancetype)initWithCoder:(NSCoder *)c { return [self init]; }
- (void)encodeWithCoder:(NSCoder *)c {}
- (void)invalidateLayout { [self invalidateLayoutWithContext:isim_ui_everything_context(self)]; }   /* UICollectionLayoutExtras.m */
- (void)_isim_invalidate { self._isim_valid = NO; [self.collectionView setNeedsLayout]; }
- (void)prepareLayout {}
- (CGSize)collectionViewContentSize { return CGSizeZero; }
- (NSArray *)layoutAttributesForElementsInRect:(CGRect)r { return @[]; }
- (UICollectionViewLayoutAttributes *)layoutAttributesForItemAtIndexPath:(NSIndexPath *)ip { return nil; }
- (UICollectionViewLayoutAttributes *)layoutAttributesForSupplementaryViewOfKind:(NSString *)k atIndexPath:(NSIndexPath *)ip { return nil; }
- (BOOL)shouldInvalidateLayoutForBoundsChange:(CGRect)b { CGRect o = self.collectionView.bounds; return !CGSizeEqualToSize(o.size, b.size); }
- (CGPoint)targetContentOffsetForProposedContentOffset:(CGPoint)p withScrollingVelocity:(CGPoint)v { return p; }
- (void)registerClass:(Class)c forDecorationViewOfKind:(NSString *)kind {
    if (!self._isim_decorationClasses) self._isim_decorationClasses = [NSMutableDictionary dictionary];
    if (c) self._isim_decorationClasses[kind] = c; else [self._isim_decorationClasses removeObjectForKey:kind];
}
- (UICollectionViewLayoutAttributes *)layoutAttributesForDecorationViewOfKind:(NSString *)k atIndexPath:(NSIndexPath *)ip { return nil; }
- (void)prepareForTransitionToLayout:(UICollectionViewLayout *)l {}
- (void)prepareForTransitionFromLayout:(UICollectionViewLayout *)l {}
- (void)finalizeLayoutTransition {}
/* isim private hooks for the collection view */
- (BOOL)_isim_updateInsetInputs { return NO; }
- (BOOL)_isim_setPreferredSize:(CGSize)s forAttributes:(UICollectionViewLayoutAttributes *)a { return NO; }
- (BOOL)_isim_orthogonalSection:(NSInteger)s band:(CGRect *)band contentWidth:(CGFloat *)w { return NO; }
- (UICollectionLayoutListConfiguration *)_isim_listConfigForSection:(NSInteger)s { return nil; }
- (CGRect)_isim_itemsRectForSection:(NSInteger)s { return CGRectNull; }
- (UIColor *)_isim_backgroundColor { return nil; }
- (NSArray *)_isim_adjustVisible:(NSArray *)cells section:(NSInteger)s offset:(CGPoint)o { return cells; }
- (BOOL)_isim_hasVisibleItemsHandler:(NSInteger)s { return NO; }
@end

/* ================= flow layout ================= */
@implementation UICollectionViewFlowLayout {
    NSMutableArray<NSMutableArray<UICollectionViewLayoutAttributes *> *> *_cells;
    NSMutableArray *_headers, *_footers;     /* NSNull for none */
    NSMutableDictionary<NSIndexPath *, NSValue *> *_preferred;
    CGSize _content;
    UIEdgeInsets _lastCrossInsets, _lastConditionalSafeInsets;
}
/* written left to right, mirrored in a right-to-left app (UIKit's flow and compositional layouts do the same) */
- (BOOL)flipsHorizontallyInOppositeLayoutDirection { return YES; }
- (instancetype)init {
    if ((self = [super init])) { _itemSize = CGSizeMake(50, 50); _minimumLineSpacing = 10; _minimumInteritemSpacing = 10; _preferred = [NSMutableDictionary dictionary]; }
    return self;
}
- (id<UICollectionViewDelegateFlowLayout>)_d { id d = self.collectionView.delegate; return [d conformsToProtocol:@protocol(UICollectionViewDelegateFlowLayout)] || [d respondsToSelector:@selector(collectionView:layout:sizeForItemAtIndexPath:)] ? d : d; }
- (void)setItemSize:(CGSize)s { _itemSize = s; [self invalidateLayout]; }
- (void)setEstimatedItemSize:(CGSize)s { _estimatedItemSize = s; [self invalidateLayout]; }
- (void)setScrollDirection:(UICollectionViewScrollDirection)d { _scrollDirection = d; [self invalidateLayout]; }
- (void)setSectionInset:(UIEdgeInsets)i { _sectionInset = i; [self invalidateLayout]; }
- (void)setMinimumLineSpacing:(CGFloat)v { _minimumLineSpacing = v; [self invalidateLayout]; }
- (void)setMinimumInteritemSpacing:(CGFloat)v { _minimumInteritemSpacing = v; [self invalidateLayout]; }
- (void)setHeaderReferenceSize:(CGSize)s { _headerReferenceSize = s; [self invalidateLayout]; }
- (void)setFooterReferenceSize:(CGSize)s { _footerReferenceSize = s; [self invalidateLayout]; }
- (BOOL)_isim_updateInsetInputs {
    UICollectionView *cv = self.collectionView;
    /* With scrollableAxes, adjustedContentInset depends on our own content size.
       Track the two inputs separately so fitting a row cannot invalidate itself. */
    BOOL conditional = cv.contentInsetAdjustmentBehavior == UIScrollViewContentInsetAdjustmentScrollableAxes;
    UIEdgeInsets inset = conditional ? cv.contentInset : cv.adjustedContentInset;
    UIEdgeInsets safe = conditional ? cv.safeAreaInsets : UIEdgeInsetsZero;
    /* Section inset references can distinguish opposite edges with the same total. */
    if (_scrollDirection == UICollectionViewScrollDirectionVertical) inset.top = inset.bottom = safe.top = safe.bottom = 0;
    else inset.left = inset.right = safe.left = safe.right = 0;
    if (UIEdgeInsetsEqualToEdgeInsets(inset, _lastCrossInsets) &&
        UIEdgeInsetsEqualToEdgeInsets(safe, _lastConditionalSafeInsets)) return NO;
    _lastCrossInsets = inset;
    _lastConditionalSafeInsets = safe;
    return YES;
}
- (BOOL)_estimating { return _estimatedItemSize.width > 0 && _estimatedItemSize.height > 0; }
- (CGSize)_sizeFor:(NSIndexPath *)ip {
    NSValue *p = _preferred[ip]; if (p && [self _estimating]) return p.CGSizeValue;
    id d = self.collectionView.delegate;
    if ([d respondsToSelector:@selector(collectionView:layout:sizeForItemAtIndexPath:)]) return [d collectionView:self.collectionView layout:self sizeForItemAtIndexPath:ip];
    if ([self _estimating]) return CGSizeEqualToSize(_estimatedItemSize, UICollectionViewFlowLayoutAutomaticSize) ? CGSizeMake(50, 50) : _estimatedItemSize;
    return _itemSize;
}
- (void)prepareLayout {
    UICollectionView *cv = self.collectionView;
    id d = cv.delegate;
    BOOL vertical = _scrollDirection == UICollectionViewScrollDirectionVertical;
    CGSize B = cv.bounds.size; UIEdgeInsets ai = cv.adjustedContentInset;
    CGFloat cross = vertical ? B.width - ai.left - ai.right : B.height - ai.top - ai.bottom;
    _cells = [NSMutableArray array]; _headers = [NSMutableArray array]; _footers = [NSMutableArray array];
    __block CGFloat pos = 0;                                    /* along the scroll axis */
    NSInteger ns = cv.numberOfSections;
    for (NSInteger s = 0; s < ns; s++) {
        UIEdgeInsets in = isim_ui_flow_reference_insets([d respondsToSelector:@selector(collectionView:layout:insetForSectionAtIndex:)] ? [d collectionView:cv layout:self insetForSectionAtIndex:s] : _sectionInset, self, cv);
        CGFloat line = [d respondsToSelector:@selector(collectionView:layout:minimumLineSpacingForSectionAtIndex:)] ? [d collectionView:cv layout:self minimumLineSpacingForSectionAtIndex:s] : _minimumLineSpacing;
        CGFloat inter = [d respondsToSelector:@selector(collectionView:layout:minimumInteritemSpacingForSectionAtIndex:)] ? [d collectionView:cv layout:self minimumInteritemSpacingForSectionAtIndex:s] : _minimumInteritemSpacing;
        CGSize hs = [d respondsToSelector:@selector(collectionView:layout:referenceSizeForHeaderInSection:)] ? [d collectionView:cv layout:self referenceSizeForHeaderInSection:s] : _headerReferenceSize;
        CGSize fs = [d respondsToSelector:@selector(collectionView:layout:referenceSizeForFooterInSection:)] ? [d collectionView:cv layout:self referenceSizeForFooterInSection:s] : _footerReferenceSize;
        CGFloat hlen = vertical ? hs.height : hs.width, flen = vertical ? fs.height : fs.width;
        NSIndexPath *sip = [NSIndexPath indexPathForItem:0 inSection:s];
        if (hlen > 0) {
            UICollectionViewLayoutAttributes *h = [[[self class] layoutAttributesClass] layoutAttributesForSupplementaryViewOfKind:UICollectionElementKindSectionHeader withIndexPath:sip];
            h.frame = vertical ? CGRectMake(0, pos, B.width - ai.left - ai.right, hlen) : CGRectMake(pos, 0, hlen, cross);
            [_headers addObject:h]; pos += hlen;
        } else [_headers addObject:NSNull.null];
        pos += vertical ? in.top : in.left;
        CGFloat lead = vertical ? in.left : in.top, avail = cross - (vertical ? in.left + in.right : in.top + in.bottom);
        NSMutableArray *sec = [NSMutableArray array];
        NSInteger n = [cv numberOfItemsInSection:s];
        NSMutableArray *lineItems = [NSMutableArray array]; __block CGFloat used = 0, thick = 0;
        void (^flush)(void) = ^{
            if (!lineItems.count) return;
            NSUInteger k = lineItems.count; CGFloat total = 0;
            for (UICollectionViewLayoutAttributes *a in lineItems) total += vertical ? a.size.width : a.size.height;
            CGFloat gap = k > 1 ? (avail - total) / (k - 1) : 0, x = k == 1 ? lead + (avail - total) / 2 : lead;
            for (UICollectionViewLayoutAttributes *a in lineItems) {
                CGSize sz = a.size;
                a.frame = vertical ? CGRectMake(x, pos + (thick - sz.height) / 2, sz.width, sz.height) : CGRectMake(pos + (thick - sz.width) / 2, x, sz.width, sz.height);
                x += (vertical ? sz.width : sz.height) + gap;
            }
        };
        for (NSInteger i = 0; i < n; i++) {
            NSIndexPath *ip = [NSIndexPath indexPathForItem:i inSection:s];
            CGSize sz = [self _sizeFor:ip];
            CGFloat len = vertical ? sz.width : sz.height, th = vertical ? sz.height : sz.width;
            if (lineItems.count && used + inter + len > avail + 0.01) { flush(); pos += thick + line; [lineItems removeAllObjects]; used = 0; thick = 0; }
            UICollectionViewLayoutAttributes *a = [[[self class] layoutAttributesClass] layoutAttributesForCellWithIndexPath:ip];
            a.frame = CGRectMake(0, 0, sz.width, sz.height);
            if ([self _estimating] && !_preferred[ip]) a._isim_estimatedAxes = 3;
            [lineItems addObject:a]; [sec addObject:a];
            used += (lineItems.count > 1 ? inter : 0) + len; thick = fmax(thick, th);
        }
        flush(); if (lineItems.count) pos += thick;
        pos += vertical ? in.bottom : in.right;
        if (flen > 0) {
            UICollectionViewLayoutAttributes *f = [[[self class] layoutAttributesClass] layoutAttributesForSupplementaryViewOfKind:UICollectionElementKindSectionFooter withIndexPath:sip];
            f.frame = vertical ? CGRectMake(0, pos, B.width - ai.left - ai.right, flen) : CGRectMake(pos, 0, flen, cross);
            [_footers addObject:f]; pos += flen;
        } else [_footers addObject:NSNull.null];
        [_cells addObject:sec];
    }
    _content = vertical ? CGSizeMake(B.width - ai.left - ai.right, pos) : CGSizeMake(pos, cross);
    self._isim_valid = YES;
}
- (CGSize)collectionViewContentSize { return _content; }
- (UICollectionViewLayoutAttributes *)_pinned:(UICollectionViewLayoutAttributes *)h section:(NSInteger)s {
    if (!_sectionHeadersPinToVisibleBounds || _scrollDirection != UICollectionViewScrollDirectionVertical) return h;
    UICollectionView *cv = self.collectionView;
    CGFloat top = cv.contentOffset.y + cv.adjustedContentInset.top, end = h.frame.origin.y;
    NSArray *sec = _cells[s]; for (UICollectionViewLayoutAttributes *a in sec) end = fmax(end, CGRectGetMaxY(a.frame));
    if ([_footers[s] isKindOfClass:[UICollectionViewLayoutAttributes class]]) end = CGRectGetMaxY([_footers[s] frame]);
    UICollectionViewLayoutAttributes *p = [h copy];
    CGRect f = p.frame; f.origin.y = fmax(f.origin.y, fmin(top, end - f.size.height)); p.frame = f; p.zIndex = 1024;
    return p;
}
- (NSArray *)layoutAttributesForElementsInRect:(CGRect)r {
    NSMutableArray *out = [NSMutableArray array];
    for (NSUInteger s = 0; s < _cells.count; s++) {
        for (UICollectionViewLayoutAttributes *a in _cells[s]) if (CGRectIntersectsRect(a.frame, r)) [out addObject:a];
        if ([_headers[s] isKindOfClass:[UICollectionViewLayoutAttributes class]]) {
            UICollectionViewLayoutAttributes *h = [self _pinned:_headers[s] section:s];
            if (CGRectIntersectsRect(h.frame, r)) [out addObject:h];
        }
        if ([_footers[s] isKindOfClass:[UICollectionViewLayoutAttributes class]] && CGRectIntersectsRect([_footers[s] frame], r)) [out addObject:_footers[s]];
    }
    return out;
}
- (UICollectionViewLayoutAttributes *)layoutAttributesForItemAtIndexPath:(NSIndexPath *)ip {
    if (ip.section < (NSInteger)_cells.count && ip.item < (NSInteger)_cells[ip.section].count) return _cells[ip.section][ip.item];
    return nil;
}
- (UICollectionViewLayoutAttributes *)layoutAttributesForSupplementaryViewOfKind:(NSString *)k atIndexPath:(NSIndexPath *)ip {
    NSArray *src = [k isEqualToString:UICollectionElementKindSectionHeader] ? _headers : [k isEqualToString:UICollectionElementKindSectionFooter] ? _footers : nil;
    id a = ip.section < (NSInteger)src.count ? src[ip.section] : nil;
    return [a isKindOfClass:[UICollectionViewLayoutAttributes class]] ? a : nil;
}
- (BOOL)_isim_setPreferredSize:(CGSize)s forAttributes:(UICollectionViewLayoutAttributes *)a {
    if (a.representedElementCategory != UICollectionElementCategoryCell || ![self _estimating]) return NO;
    NSValue *old = _preferred[a.indexPath];
    if (old && CGSizeEqualToSize(old.CGSizeValue, s)) return NO;
    _preferred[a.indexPath] = [NSValue valueWithCGSize:s];
    self._isim_valid = NO;
    return YES;
}
- (void)_isim_forgetPreferredSizes { [_preferred removeAllObjects]; }
@end

/* ================= compositional layout: model objects ================= */
@implementation NSCollectionLayoutDimension { int _kind; }   /* 0 fw, 1 fh, 2 abs, 3 est, 4 uniform */
+ (instancetype)_k:(int)k v:(CGFloat)v { NSCollectionLayoutDimension *d = [self new]; d->_kind = k; d->_dimension = v; return d; }
+ (instancetype)fractionalWidthDimension:(CGFloat)v { return [self _k:0 v:v]; }
+ (instancetype)fractionalHeightDimension:(CGFloat)v { return [self _k:1 v:v]; }
+ (instancetype)absoluteDimension:(CGFloat)v { return [self _k:2 v:v]; }
+ (instancetype)estimatedDimension:(CGFloat)v { return [self _k:3 v:v]; }
+ (instancetype)uniformAcrossSiblingsWithEstimate:(CGFloat)v { return [self _k:4 v:v]; }
- (BOOL)isFractionalWidth { return _kind == 0; }
- (BOOL)isFractionalHeight { return _kind == 1; }
- (BOOL)isAbsolute { return _kind == 2; }
- (BOOL)isEstimated { return _kind == 3 || _kind == 4; }
- (int)_isim_kind { return _kind; }
- (id)copyWithZone:(NSZone *)z { return self; }
/* resolved against the container */
- (CGFloat)_isim_resolveW:(CGFloat)w H:(CGFloat)h { return _kind == 0 ? w * _dimension : _kind == 1 ? h * _dimension : _dimension; }
@end
@implementation NSCollectionLayoutSize
+ (instancetype)sizeWithWidthDimension:(NSCollectionLayoutDimension *)w heightDimension:(NSCollectionLayoutDimension *)h { NSCollectionLayoutSize *s = [self new]; s->_widthDimension = w; s->_heightDimension = h; return s; }
- (id)copyWithZone:(NSZone *)z { return self; }
@end
@implementation NSCollectionLayoutSpacing
+ (instancetype)flexibleSpacing:(CGFloat)v { NSCollectionLayoutSpacing *s = [self new]; s->_spacing = v; s->_isFlexibleSpacing = YES; return s; }
+ (instancetype)fixedSpacing:(CGFloat)v { NSCollectionLayoutSpacing *s = [self new]; s->_spacing = v; s->_isFixedSpacing = YES; return s; }
- (id)copyWithZone:(NSZone *)z { return self; }
@end
@implementation NSCollectionLayoutEdgeSpacing
+ (instancetype)spacingForLeading:(NSCollectionLayoutSpacing *)l top:(NSCollectionLayoutSpacing *)t trailing:(NSCollectionLayoutSpacing *)tr bottom:(NSCollectionLayoutSpacing *)b {
    NSCollectionLayoutEdgeSpacing *e = [self new]; e->_leading = l; e->_top = t; e->_trailing = tr; e->_bottom = b; return e;
}
- (id)copyWithZone:(NSZone *)z { return self; }
@end
@implementation NSCollectionLayoutItem
+ (instancetype)itemWithLayoutSize:(NSCollectionLayoutSize *)s { NSCollectionLayoutItem *i = [self new]; i->_layoutSize = s; return i; }
- (id)copyWithZone:(NSZone *)z { NSCollectionLayoutItem *i = [[self class] new]; i->_layoutSize = _layoutSize; i.contentInsets = _contentInsets; i.edgeSpacing = _edgeSpacing; return i; }
- (void)_isim_setLayoutSize:(NSCollectionLayoutSize *)s { _layoutSize = s; }
@end
@implementation NSCollectionLayoutSupplementaryItem
- (void)_isim_setKind:(NSString *)k { _elementKind = [k copy]; }
@end
@implementation NSCollectionLayoutBoundarySupplementaryItem
+ (instancetype)boundarySupplementaryItemWithLayoutSize:(NSCollectionLayoutSize *)s elementKind:(NSString *)k alignment:(NSRectAlignment)a {
    NSCollectionLayoutBoundarySupplementaryItem *b = [self itemWithLayoutSize:s];
    [b _isim_setKind:k]; b->_alignment = a; b.extendsBoundary = YES; b.zIndex = 10; return b;
}
- (id)copyWithZone:(NSZone *)z { return self; }
@end
@implementation NSCollectionLayoutGroup { BOOL _vertical; NSInteger _count; }
+ (instancetype)_g:(NSCollectionLayoutSize *)s items:(NSArray *)items vertical:(BOOL)v count:(NSInteger)count {
    NSCollectionLayoutGroup *g = [self itemWithLayoutSize:s]; g->_subitems = [items copy]; g->_vertical = v; g->_count = count; return g;
}
+ (instancetype)horizontalGroupWithLayoutSize:(NSCollectionLayoutSize *)s subitems:(NSArray *)items { return [self _g:s items:items vertical:NO count:0]; }
+ (instancetype)horizontalGroupWithLayoutSize:(NSCollectionLayoutSize *)s repeatingSubitem:(NSCollectionLayoutItem *)i count:(NSInteger)c { return [self _g:s items:@[i] vertical:NO count:c]; }
+ (instancetype)horizontalGroupWithLayoutSize:(NSCollectionLayoutSize *)s subitem:(NSCollectionLayoutItem *)i count:(NSInteger)c { return [self _g:s items:@[i] vertical:NO count:c]; }
+ (instancetype)verticalGroupWithLayoutSize:(NSCollectionLayoutSize *)s subitems:(NSArray *)items { return [self _g:s items:items vertical:YES count:0]; }
+ (instancetype)verticalGroupWithLayoutSize:(NSCollectionLayoutSize *)s repeatingSubitem:(NSCollectionLayoutItem *)i count:(NSInteger)c { return [self _g:s items:@[i] vertical:YES count:c]; }
+ (instancetype)verticalGroupWithLayoutSize:(NSCollectionLayoutSize *)s subitem:(NSCollectionLayoutItem *)i count:(NSInteger)c { return [self _g:s items:@[i] vertical:YES count:c]; }
- (BOOL)_isim_vertical { return _vertical; }
- (NSInteger)_isim_count { return _count; }
- (id)copyWithZone:(NSZone *)z { return self; }
@end
@implementation NSCollectionLayoutGroupCustomItem
+ (instancetype)customItemWithFrame:(CGRect)f { return [self customItemWithFrame:f zIndex:0]; }
+ (instancetype)customItemWithFrame:(CGRect)f zIndex:(NSInteger)z { NSCollectionLayoutGroupCustomItem *i = [self new]; i->_frame = f; i->_zIndex = z; return i; }
- (id)copyWithZone:(NSZone *)z { return self; }
@end
static char kCustomProvider;
@interface NSCollectionLayoutGroup (IsimCustomPrivate)
- (NSCollectionLayoutGroupCustomItemProvider)_isim_customProvider;
@end
@implementation NSCollectionLayoutGroup (IsimCustom)
+ (instancetype)customGroupWithLayoutSize:(NSCollectionLayoutSize *)s itemProvider:(NSCollectionLayoutGroupCustomItemProvider)provider {
    NSCollectionLayoutGroup *g = [self horizontalGroupWithLayoutSize:s subitems:@[]];
    objc_setAssociatedObject(g, &kCustomProvider, provider, OBJC_ASSOCIATION_COPY_NONATOMIC);
    return g;
}
- (NSCollectionLayoutGroupCustomItemProvider)_isim_customProvider { return objc_getAssociatedObject(self, &kCustomProvider); }
@end
@implementation NSCollectionLayoutDecorationItem
+ (instancetype)backgroundDecorationItemWithElementKind:(NSString *)kind {
    NSCollectionLayoutDecorationItem *d = [self itemWithLayoutSize:[NSCollectionLayoutSize sizeWithWidthDimension:[NSCollectionLayoutDimension fractionalWidthDimension:1]
                                                                                                    heightDimension:[NSCollectionLayoutDimension fractionalHeightDimension:1]]];
    d->_elementKind = [kind copy]; d->_zIndex = -1;
    return d;
}
- (id)copyWithZone:(NSZone *)z { return self; }
@end
/* a visible item handed to visibleItemsInvalidationHandler: edits go to (a copy of) its layout attributes */
@interface __IsimVisibleItem : NSObject <NSCollectionLayoutVisibleItem>
@property (nonatomic, strong) UICollectionViewLayoutAttributes *attrs;
@end
@implementation __IsimVisibleItem
- (CGFloat)alpha { return _attrs.alpha; } - (void)setAlpha:(CGFloat)a { _attrs.alpha = a; }
- (NSInteger)zIndex { return _attrs.zIndex; } - (void)setZIndex:(NSInteger)z { _attrs.zIndex = z; }
- (BOOL)isHidden { return _attrs.hidden; } - (void)setHidden:(BOOL)h { _attrs.hidden = h; }
- (CGPoint)center { return _attrs.center; } - (void)setCenter:(CGPoint)c { _attrs.center = c; }
- (CGAffineTransform)transform { return _attrs.transform; } - (void)setTransform:(CGAffineTransform)t { _attrs.transform = t; }
- (NSString *)name { return [NSString stringWithFormat:@"%@-%ld-%ld", _attrs.representedElementKind ?: @"cell", (long)_attrs.indexPath.section, (long)_attrs.indexPath.item]; }
- (NSIndexPath *)indexPath { return _attrs.indexPath; }
- (CGRect)frame { return _attrs.frame; }
- (CGRect)bounds { return _attrs.bounds; }
- (UICollectionElementCategory)representedElementCategory { return _attrs.representedElementCategory; }
- (NSString *)representedElementKind { return _attrs.representedElementKind; }
@end

@interface NSCollectionLayoutSection ()
@property (nonatomic, strong) NSCollectionLayoutGroup *_isim_group;
@property (nonatomic, strong) UICollectionLayoutListConfiguration *_isim_list;
@end
@implementation NSCollectionLayoutSection
+ (instancetype)sectionWithGroup:(NSCollectionLayoutGroup *)g { NSCollectionLayoutSection *s = [self new]; s._isim_group = g; s.boundarySupplementaryItems = @[]; s.decorationItems = @[]; s.supplementariesFollowContentInsets = YES; return s; }
+ (instancetype)sectionWithListConfiguration:(UICollectionLayoutListConfiguration *)cfg layoutEnvironment:(id<NSCollectionLayoutEnvironment>)env {
    NSCollectionLayoutSize *rowSize = [NSCollectionLayoutSize sizeWithWidthDimension:[NSCollectionLayoutDimension fractionalWidthDimension:1] heightDimension:[NSCollectionLayoutDimension estimatedDimension:44]];
    NSCollectionLayoutItem *row = [NSCollectionLayoutItem itemWithLayoutSize:rowSize];
    NSCollectionLayoutGroup *g = [NSCollectionLayoutGroup verticalGroupWithLayoutSize:rowSize subitems:@[row]];
    NSCollectionLayoutSection *s = [self sectionWithGroup:g];
    s._isim_list = cfg;
    BOOL inset = cfg.appearance == UICollectionLayoutListAppearanceInsetGrouped, grouped = inset || cfg.appearance == UICollectionLayoutListAppearanceGrouped;
    CGFloat side = inset ? (env.container.contentSize.width > 400 ? 20 : 16) : 0;
    s.contentInsets = NSDirectionalEdgeInsetsMake(grouped && cfg.headerMode != UICollectionLayoutListHeaderModeSupplementary ? 18 : 0, side, grouped && cfg.footerMode != UICollectionLayoutListFooterModeSupplementary ? 18 : 0, side);
    NSMutableArray *sup = [NSMutableArray array];
    NSCollectionLayoutSize *hs = [NSCollectionLayoutSize sizeWithWidthDimension:[NSCollectionLayoutDimension fractionalWidthDimension:1] heightDimension:[NSCollectionLayoutDimension estimatedDimension:grouped ? 38 : 28]];
    if (cfg.headerMode == UICollectionLayoutListHeaderModeSupplementary) {
        NSCollectionLayoutBoundarySupplementaryItem *h = [NSCollectionLayoutBoundarySupplementaryItem boundarySupplementaryItemWithLayoutSize:hs elementKind:UICollectionElementKindSectionHeader alignment:NSRectAlignmentTop];
        h.pinToVisibleBounds = cfg.appearance == UICollectionLayoutListAppearancePlain;
        [sup addObject:h];
    }
    if (cfg.footerMode == UICollectionLayoutListFooterModeSupplementary)
        [sup addObject:[NSCollectionLayoutBoundarySupplementaryItem boundarySupplementaryItemWithLayoutSize:hs elementKind:UICollectionElementKindSectionFooter alignment:NSRectAlignmentBottom]];
    s.boundarySupplementaryItems = sup;
    s.supplementariesFollowContentInsets = YES;
    return s;
}
- (id)copyWithZone:(NSZone *)z {
    NSCollectionLayoutSection *s = [[self class] sectionWithGroup:__isim_group];
    s.contentInsets = _contentInsets; s.interGroupSpacing = _interGroupSpacing; s.orthogonalScrollingBehavior = _orthogonalScrollingBehavior;
    s.boundarySupplementaryItems = _boundarySupplementaryItems; s.supplementariesFollowContentInsets = _supplementariesFollowContentInsets; s._isim_list = __isim_list;
    s.decorationItems = _decorationItems; s.visibleItemsInvalidationHandler = _visibleItemsInvalidationHandler;
    return s;
}
@end
@implementation UICollectionViewCompositionalLayoutConfiguration
- (instancetype)init { if ((self = [super init])) _boundarySupplementaryItems = @[]; return self; }
- (id)copyWithZone:(NSZone *)z { UICollectionViewCompositionalLayoutConfiguration *c = [[self class] new]; c.scrollDirection = _scrollDirection; c.interSectionSpacing = _interSectionSpacing; c.boundarySupplementaryItems = _boundarySupplementaryItems; return c; }
@end
@implementation UICollectionLayoutListConfiguration
- (instancetype)initWithAppearance:(UICollectionLayoutListAppearance)a { if ((self = [super init])) { _appearance = a; _showsSeparators = YES; } return self; }
- (instancetype)init { return [self initWithAppearance:UICollectionLayoutListAppearancePlain]; }
- (id)copyWithZone:(NSZone *)z {
    UICollectionLayoutListConfiguration *c = [[[self class] alloc] initWithAppearance:_appearance];
    c.showsSeparators = _showsSeparators; c.backgroundColor = _backgroundColor; c.headerMode = _headerMode; c.footerMode = _footerMode; c.headerTopPadding = _headerTopPadding;
    c.leadingSwipeActionsConfigurationProvider = _leadingSwipeActionsConfigurationProvider; c.trailingSwipeActionsConfigurationProvider = _trailingSwipeActionsConfigurationProvider;
    isim_ui_copy_extras(self, c);
    return c;
}
@end

@interface __IsimLayoutContainer : NSObject <NSCollectionLayoutContainer>
@property (nonatomic) CGSize contentSize, effectiveContentSize;
@property (nonatomic) NSDirectionalEdgeInsets contentInsets, effectiveContentInsets;
@end
@implementation __IsimLayoutContainer @end
@interface __IsimLayoutEnvironment : NSObject <NSCollectionLayoutEnvironment>
@property (nonatomic, strong) __IsimLayoutContainer *container;
@property (nonatomic, strong) UITraitCollection *traitCollection;
@end
@implementation __IsimLayoutEnvironment @end

/* ================= compositional layout: engine ================= */
typedef struct { CGRect band; CGFloat contentW; BOOL ortho; CGRect items; CGFloat groupW, spacing, leading; NSInteger behavior; } comp_sec;
@implementation UICollectionViewCompositionalLayout {
    NSCollectionLayoutSection *_section;
    UICollectionViewCompositionalLayoutSectionProvider _provider;
    NSMutableArray<NSMutableArray<UICollectionViewLayoutAttributes *> *> *_cells;
    NSMutableArray<NSMutableArray<UICollectionViewLayoutAttributes *> *> *_supps;
    NSMutableArray<NSCollectionLayoutSection *> *_sections;
    NSMutableDictionary<NSString *, NSValue *> *_preferred;    /* "kind|s|i" -> size */
    comp_sec *_cs; NSInteger _ncs;
    CGSize _content;
    NSMutableArray<NSMutableArray<UICollectionViewLayoutAttributes *> *> *_decos;
    id<NSCollectionLayoutEnvironment> _env;
}
/* written left to right, mirrored in a right-to-left app (UIKit's flow and compositional layouts do the same) */
- (BOOL)flipsHorizontallyInOppositeLayoutDirection { return YES; }
- (instancetype)_init { if ((self = [super init])) { _preferred = [NSMutableDictionary dictionary]; _configuration = [UICollectionViewCompositionalLayoutConfiguration new]; } return self; }
- (instancetype)initWithSection:(NSCollectionLayoutSection *)s { if ((self = [self _init])) _section = s; return self; }
- (instancetype)initWithSection:(NSCollectionLayoutSection *)s configuration:(UICollectionViewCompositionalLayoutConfiguration *)c { if ((self = [self initWithSection:s])) _configuration = [c copy]; return self; }
- (instancetype)initWithSectionProvider:(UICollectionViewCompositionalLayoutSectionProvider)p { if ((self = [self _init])) _provider = [p copy]; return self; }
- (instancetype)initWithSectionProvider:(UICollectionViewCompositionalLayoutSectionProvider)p configuration:(UICollectionViewCompositionalLayoutConfiguration *)c { if ((self = [self initWithSectionProvider:p])) _configuration = [c copy]; return self; }
+ (instancetype)layoutWithListConfiguration:(UICollectionLayoutListConfiguration *)cfg {
    UICollectionLayoutListConfiguration *c = [cfg copy];
    return [[self alloc] initWithSectionProvider:^NSCollectionLayoutSection *(NSInteger s, id<NSCollectionLayoutEnvironment> env) { return [NSCollectionLayoutSection sectionWithListConfiguration:c layoutEnvironment:env]; }];
}
- (void)dealloc { free(_cs); }
- (void)setConfiguration:(UICollectionViewCompositionalLayoutConfiguration *)c { _configuration = [c copy]; [self invalidateLayout]; }

static NSString *pkey(NSString *kind, NSInteger s, NSInteger i) { return [NSString stringWithFormat:@"%@|%ld|%ld", kind ?: @"", (long)s, (long)i]; }
/* lays out one group instance at origin, consuming leaves from *next (< n); appends cell attributes; returns the group's actual size */
- (CGSize)_group:(NSCollectionLayoutGroup *)g origin:(CGPoint)o container:(CGSize)c section:(NSInteger)s next:(NSInteger *)next count:(NSInteger)n out:(NSMutableArray *)out {
    NSCollectionLayoutSize *ls = g.layoutSize;
    CGFloat gw = [(id)ls.widthDimension _isim_resolveW:c.width H:c.height], gh = [(id)ls.heightDimension _isim_resolveW:c.width H:c.height];
    NSCollectionLayoutGroupCustomItemProvider custom = [g _isim_customProvider];
    if (custom) {                                   /* custom group: the provider gives each item's frame (group coordinates) */
        __IsimLayoutEnvironment *genv = [__IsimLayoutEnvironment new];
        __IsimLayoutContainer *box = [__IsimLayoutContainer new];
        box.contentSize = box.effectiveContentSize = CGSizeMake(gw, gh);
        genv.container = box; genv.traitCollection = _env.traitCollection;
        for (NSCollectionLayoutGroupCustomItem *ci in custom(genv)) {
            if (*next >= n) break;
            UICollectionViewLayoutAttributes *a = [[[self class] layoutAttributesClass] layoutAttributesForCellWithIndexPath:[NSIndexPath indexPathForItem:(*next)++ inSection:s]];
            a.frame = CGRectOffset(ci.frame, o.x, o.y); a.zIndex = ci.zIndex;
            [out addObject:a];
        }
        return CGSizeMake(gw, gh);
    }
    BOOL vertical = [g _isim_vertical], estH = ls.heightDimension.isEstimated, estW = ls.widthDimension.isEstimated;
    NSArray *subs = g.subitems; NSInteger count = [g _isim_count];
    NSMutableArray *list = [NSMutableArray array];
    if (count > 0) for (NSInteger k = 0; k < count; k++) [list addObject:subs.firstObject];
    else {
        /* the subitems repeat while they fit along the group's axis (a 0.5-wide item fills a row twice) */
        BOOL fixedAlong = vertical ? !estH : !estW;
        CGFloat limit = vertical ? gh : gw, sum = 0, sp = g.interItemSpacing.isFixedSpacing ? g.interItemSpacing.spacing : 0;
        for (NSUInteger k = 0; subs.count && k < 1000; k++) {
            NSCollectionLayoutItem *it = subs[k % subs.count];
            NSCollectionLayoutDimension *d = vertical ? it.layoutSize.heightDimension : it.layoutSize.widthDimension;
            CGFloat len = d.isEstimated ? d.dimension : [(id)d _isim_resolveW:gw H:gh];
            if (k >= subs.count && (!fixedAlong || len <= 0 || sum + (k ? sp : 0) + len > limit + 0.5)) break;
            sum += (k ? sp : 0) + len;
            [list addObject:it];
            if (!fixedAlong && k + 1 >= subs.count) break;
        }
    }
    CGFloat spacing = g.interItemSpacing.spacing;
    CGFloat along = 0, thick = 0;
    NSUInteger first = out.count;
    for (NSUInteger k = 0; k < list.count && *next < n; k++) {
        NSCollectionLayoutItem *it = list[k];
        if (k > 0) along += spacing;
        CGSize inner = CGSizeMake(gw, gh);
        if (count > 0) {      /* N equal subitems fill the group */
            CGFloat share = ((vertical ? gh : gw) - spacing * (count - 1)) / count;
            if (vertical) inner.height = share; else inner.width = share;
        }
        CGPoint io = vertical ? CGPointMake(o.x, o.y + along) : CGPointMake(o.x + along, o.y);
        CGSize used;
        if ([it isKindOfClass:[NSCollectionLayoutGroup class]]) {
            used = [self _group:(NSCollectionLayoutGroup *)it origin:io container:CGSizeMake(gw, gh) section:s next:next count:n out:out];
        } else {
            NSCollectionLayoutSize *is = it.layoutSize;
            CGFloat w = count > 0 && !vertical ? inner.width : [(id)is.widthDimension _isim_resolveW:gw H:gh];
            CGFloat h = count > 0 && vertical ? inner.height : [(id)is.heightDimension _isim_resolveW:gw H:gh];
            NSIndexPath *ip = [NSIndexPath indexPathForItem:(*next)++ inSection:s];
            NSValue *pref = _preferred[pkey(nil, s, ip.item)];
            int axes = (is.widthDimension.isEstimated ? 1 : 0) | (is.heightDimension.isEstimated ? 2 : 0);
            if (pref) { CGSize p = pref.CGSizeValue; if (axes & 1) w = p.width; if (axes & 2) h = p.height; }
            NSDirectionalEdgeInsets ci = it.contentInsets;
            UICollectionViewLayoutAttributes *a = [[[self class] layoutAttributesClass] layoutAttributesForCellWithIndexPath:ip];
            a.frame = CGRectMake(io.x + ci.leading, io.y + ci.top, fmax(0, w - ci.leading - ci.trailing), fmax(0, h - ci.top - ci.bottom));
            if (axes && !pref) a._isim_estimatedAxes = axes;
            [out addObject:a];
            isim_ui_add_item_supplementaries(it, a.frame, ip, [[self class] layoutAttributesClass], out);   /* badges (UICollectionLayoutExtras.m) */
            used = CGSizeMake(w, h);
        }
        along += vertical ? used.height : used.width;
        thick = fmax(thick, vertical ? used.width : used.height);
    }
    /* flexible spacing spreads leftover room; estimated group dimensions follow their content */
    if (g.interItemSpacing.isFlexibleSpacing && list.count > 1) {
        CGFloat extra = (vertical ? gh : gw) - along;
        NSUInteger made = out.count - first;
        if (extra > 0 && made > 1) for (NSUInteger k = 1; k < made; k++) { UICollectionViewLayoutAttributes *a = out[first + k]; CGRect f = a.frame; if (vertical) f.origin.y += extra * k / (made - 1); else f.origin.x += extra * k / (made - 1); a.frame = f; }
    }
    CGFloat W = estW && !vertical ? along : estW ? thick : gw, H = estH && vertical ? along : estH ? thick : gh;
    if (out.count > first) isim_ui_add_item_supplementaries(g, CGRectMake(o.x, o.y, W, H), [out[first] indexPath], [[self class] layoutAttributesClass], out);
    return CGSizeMake(W, H);
}
- (NSCollectionLayoutSection *)_sectionAt:(NSInteger)s env:(id<NSCollectionLayoutEnvironment>)env {
    NSCollectionLayoutSection *sec = _provider ? _provider(s, env) : _section;
    return sec;
}
- (void)prepareLayout {
    UICollectionView *cv = self.collectionView;
    CGSize B = cv.bounds.size; UIEdgeInsets ai = cv.adjustedContentInset;
    __IsimLayoutEnvironment *env = [__IsimLayoutEnvironment new];
    __IsimLayoutContainer *box = [__IsimLayoutContainer new];
    box.contentSize = B; box.effectiveContentSize = CGSizeMake(B.width - ai.left - ai.right, B.height - ai.top - ai.bottom);
    box.effectiveContentInsets = NSDirectionalEdgeInsetsMake(0, ai.left, 0, ai.right);
    env.container = box; env.traitCollection = cv.traitCollection;
    _env = env;
    if (_configuration.scrollDirection == UICollectionViewScrollDirectionHorizontal) { [self _isim_prepareHorizontal:env]; return; }
    NSInteger ns = cv.numberOfSections;
    free(_cs); _cs = calloc((size_t)MAX(ns, 1), sizeof *_cs); _ncs = ns;
    _cells = [NSMutableArray array]; _supps = [NSMutableArray array]; _sections = [NSMutableArray array]; _decos = [NSMutableArray array];
    CGFloat W = B.width - ai.left - ai.right, Hc = B.height - ai.top - ai.bottom, y = 0;
    for (NSInteger s = 0; s < ns; s++) {
        NSCollectionLayoutSection *sec = [self _sectionAt:s env:env];
        if (!sec) [NSException raise:NSInternalInconsistencyException format:@"UICollectionViewCompositionalLayout: the section provider returned nil for section %ld", (long)s];
        [_sections addObject:sec];
        if (s > 0) y += _configuration.interSectionSpacing;
        NSDirectionalEdgeInsets in = isim_ui_reference_insets(sec.contentInsets, sec, _configuration, cv);   /* contentInsetsReference */
        NSMutableArray *cells = [NSMutableArray array], *supps = [NSMutableArray array];
        NSIndexPath *sip = [NSIndexPath indexPathForItem:0 inSection:s];
        CGFloat secTop = y;
        CGFloat suppX = sec.supplementariesFollowContentInsets ? in.leading : 0, suppW = sec.supplementariesFollowContentInsets ? W - in.leading - in.trailing : W;
        /* top boundary supplementaries */
        for (NSCollectionLayoutBoundarySupplementaryItem *b in sec.boundarySupplementaryItems) {
            if (b.alignment != NSRectAlignmentTop && b.alignment != NSRectAlignmentTopLeading && b.alignment != NSRectAlignmentTopTrailing) continue;
            CGFloat w = [(id)b.layoutSize.widthDimension _isim_resolveW:suppW H:Hc], h = [(id)b.layoutSize.heightDimension _isim_resolveW:suppW H:Hc];
            NSValue *p = _preferred[pkey(b.elementKind, s, 0)]; if (p && b.layoutSize.heightDimension.isEstimated) h = p.CGSizeValue.height;
            UICollectionViewLayoutAttributes *a = [[[self class] layoutAttributesClass] layoutAttributesForSupplementaryViewOfKind:b.elementKind withIndexPath:sip];
            CGFloat x = b.alignment == NSRectAlignmentTopTrailing ? suppX + suppW - w : b.alignment == NSRectAlignmentTop ? suppX + (suppW - w) / 2 : suppX;
            a.frame = CGRectMake(x, y, w, h); a.zIndex = b.zIndex;
            if (b.layoutSize.heightDimension.isEstimated && !p) a._isim_estimatedAxes = 2;
            objc_setAssociatedObject(a, "pin", @(b.pinToVisibleBounds), OBJC_ASSOCIATION_RETAIN_NONATOMIC);
            [supps addObject:a];
            if (b.extendsBoundary) y += h;
        }
        CGFloat contentTop = y;                    /* the section's content area (decoration items) starts here */
        y += in.top;
        NSInteger n = [cv numberOfItemsInSection:s], next = 0;
        CGSize container = CGSizeMake(W - in.leading - in.trailing, Hc);
        BOOL ortho = sec.orthogonalScrollingBehavior != UICollectionLayoutSectionOrthogonalScrollingBehaviorNone;
        CGFloat itemsTop = y, x = in.leading, bandH = 0;
        while (next < n) {
            NSInteger before = next;
            CGSize g = [self _group:sec._isim_group origin:CGPointMake(ortho ? x : in.leading, y) container:container section:s next:&next count:n out:cells];
            if (next == before) break;
            if (ortho) { if (before == 0) _cs[s].groupW = g.width; x += g.width + sec.interGroupSpacing; bandH = fmax(bandH, g.height); }
            else y += g.height + (next < n ? sec.interGroupSpacing : 0);
        }
        if (ortho) {
            _cs[s].ortho = YES; _cs[s].contentW = x - sec.interGroupSpacing + in.trailing;
            _cs[s].spacing = sec.interGroupSpacing; _cs[s].leading = in.leading; _cs[s].behavior = sec.orthogonalScrollingBehavior;
            _cs[s].band = CGRectMake(0, itemsTop, W, bandH);
            y += bandH;
        }
        _cs[s].items = CGRectMake(in.leading, itemsTop, W - in.leading - in.trailing, y - itemsTop);
        y += in.bottom;
        [_decos addObject:[self _isim_decorations:sec section:s rect:CGRectMake(0, contentTop, W, y - contentTop)]];
        /* bottom boundary supplementaries */
        for (NSCollectionLayoutBoundarySupplementaryItem *b in sec.boundarySupplementaryItems) {
            if (b.alignment != NSRectAlignmentBottom && b.alignment != NSRectAlignmentBottomLeading && b.alignment != NSRectAlignmentBottomTrailing) continue;
            CGFloat w = [(id)b.layoutSize.widthDimension _isim_resolveW:suppW H:Hc], h = [(id)b.layoutSize.heightDimension _isim_resolveW:suppW H:Hc];
            NSValue *p = _preferred[pkey(b.elementKind, s, 0)]; if (p && b.layoutSize.heightDimension.isEstimated) h = p.CGSizeValue.height;
            UICollectionViewLayoutAttributes *a = [[[self class] layoutAttributesClass] layoutAttributesForSupplementaryViewOfKind:b.elementKind withIndexPath:sip];
            CGFloat x2 = b.alignment == NSRectAlignmentBottomTrailing ? suppX + suppW - w : b.alignment == NSRectAlignmentBottom ? suppX + (suppW - w) / 2 : suppX;
            a.frame = CGRectMake(x2, y, w, h); a.zIndex = b.zIndex;
            if (b.layoutSize.heightDimension.isEstimated && !p) a._isim_estimatedAxes = 2;
            [supps addObject:a];
            if (b.extendsBoundary) y += h;
        }
        (void)secTop;
        isim_ui_split_supplementaries(cells, supps); [_cells addObject:cells]; [_supps addObject:supps];
    }
    _content = CGSizeMake(W, y);
    self._isim_valid = YES;
}
/* a section's decoration items (backgrounds): its content area, inset by each item's contentInsets */
- (NSMutableArray *)_isim_decorations:(NSCollectionLayoutSection *)sec section:(NSInteger)s rect:(CGRect)r {
    NSMutableArray *a = [NSMutableArray array];
    for (NSCollectionLayoutDecorationItem *d in sec.decorationItems) {
        NSDirectionalEdgeInsets ci = d.contentInsets;
        UICollectionViewLayoutAttributes *x = [[[self class] layoutAttributesClass] layoutAttributesForDecorationViewOfKind:d.elementKind withIndexPath:[NSIndexPath indexPathForItem:0 inSection:s]];
        x.frame = CGRectMake(r.origin.x + ci.leading, r.origin.y + ci.top, fmax(0, r.size.width - ci.leading - ci.trailing), fmax(0, r.size.height - ci.top - ci.bottom));
        x.zIndex = d.zIndex;
        [a addObject:x];
    }
    return a;
}
/* horizontal scrolling (configuration.scrollDirection): sections side by side, each section's groups along x;
   leading/trailing boundary supplementaries widen the section, top/bottom ones sit above/below its items */
- (void)_isim_prepareHorizontal:(id<NSCollectionLayoutEnvironment>)env {
    UICollectionView *cv = self.collectionView;
    CGSize B = cv.bounds.size; UIEdgeInsets ai = cv.adjustedContentInset;
    NSInteger ns = cv.numberOfSections;
    free(_cs); _cs = calloc((size_t)MAX(ns, 1), sizeof *_cs); _ncs = ns;
    _cells = [NSMutableArray array]; _supps = [NSMutableArray array]; _sections = [NSMutableArray array]; _decos = [NSMutableArray array];
    CGFloat W = B.width - ai.left - ai.right, H = B.height - ai.top - ai.bottom, x = 0;
    for (NSInteger s = 0; s < ns; s++) {
        NSCollectionLayoutSection *sec = [self _sectionAt:s env:env];
        if (!sec) [NSException raise:NSInternalInconsistencyException format:@"UICollectionViewCompositionalLayout: the section provider returned nil for section %ld", (long)s];
        [_sections addObject:sec];
        if (s > 0) x += _configuration.interSectionSpacing;
        NSDirectionalEdgeInsets in = sec.contentInsets;
        NSMutableArray *cells = [NSMutableArray array], *supps = [NSMutableArray array];
        NSIndexPath *sip = [NSIndexPath indexPathForItem:0 inSection:s];
        CGFloat top = 0, bottom = 0;
        NSMutableArray *topBottom = [NSMutableArray array];
        for (NSCollectionLayoutBoundarySupplementaryItem *b in sec.boundarySupplementaryItems) {
            NSRectAlignment al = b.alignment;
            CGFloat w = [(id)b.layoutSize.widthDimension _isim_resolveW:W H:H], h = [(id)b.layoutSize.heightDimension _isim_resolveW:W H:H];
            UICollectionViewLayoutAttributes *a = [[[self class] layoutAttributesClass] layoutAttributesForSupplementaryViewOfKind:b.elementKind withIndexPath:sip];
            a.zIndex = b.zIndex;
            if (al == NSRectAlignmentLeading) { a.frame = CGRectMake(x, 0, w, H); x += w; [supps addObject:a]; }
            else if (al == NSRectAlignmentTop || al == NSRectAlignmentTopLeading || al == NSRectAlignmentTopTrailing) { a.frame = CGRectMake(0, top, w, h); top += h; [topBottom addObject:a]; [supps addObject:a]; }
            else if (al == NSRectAlignmentBottom || al == NSRectAlignmentBottomLeading || al == NSRectAlignmentBottomTrailing) { a.frame = CGRectMake(0, H - bottom - h, w, h); bottom += h; [topBottom addObject:a]; [supps addObject:a]; }
        }
        CGFloat start = x;
        x += in.leading;
        CGSize container = CGSizeMake(W, H - top - bottom - in.top - in.bottom);
        NSInteger n = [cv numberOfItemsInSection:s], next = 0;
        while (next < n) {
            NSInteger before = next;
            CGSize g = [self _group:sec._isim_group origin:CGPointMake(x, top + in.top) container:container section:s next:&next count:n out:cells];
            if (next == before) break;
            x += g.width + (next < n ? sec.interGroupSpacing : 0);
        }
        x += in.trailing;
        for (UICollectionViewLayoutAttributes *a in topBottom) { CGRect f = a.frame; f.origin.x = start; f.size.width = fmax(f.size.width > 0 && f.size.width < W ? f.size.width : 0, x - start); a.frame = f; }
        for (NSCollectionLayoutBoundarySupplementaryItem *b in sec.boundarySupplementaryItems) {
            if (b.alignment != NSRectAlignmentTrailing) continue;
            CGFloat w = [(id)b.layoutSize.widthDimension _isim_resolveW:W H:H];
            UICollectionViewLayoutAttributes *a = [[[self class] layoutAttributesClass] layoutAttributesForSupplementaryViewOfKind:b.elementKind withIndexPath:sip];
            a.frame = CGRectMake(x, 0, w, H); a.zIndex = b.zIndex; x += w; [supps addObject:a];
        }
        _cs[s].items = CGRectMake(start + in.leading, top + in.top, x - start - in.leading - in.trailing, container.height);
        [_decos addObject:[self _isim_decorations:sec section:s rect:CGRectMake(start, top, x - start, H - top - bottom)]];
        isim_ui_split_supplementaries(cells, supps); [_cells addObject:cells]; [_supps addObject:supps];
    }
    _content = CGSizeMake(x, H);
    self._isim_valid = YES;
}
- (CGSize)collectionViewContentSize { return _content; }
- (UICollectionViewLayoutAttributes *)_pinned:(UICollectionViewLayoutAttributes *)a section:(NSInteger)s {
    if (![objc_getAssociatedObject(a, "pin") boolValue]) return a;
    UICollectionView *cv = self.collectionView;
    CGFloat top = cv.contentOffset.y + cv.adjustedContentInset.top, end = CGRectGetMaxY(_cs[s].items);
    UICollectionViewLayoutAttributes *p = [a copy]; CGRect f = p.frame;
    f.origin.y = fmax(f.origin.y, fmin(top, end - f.size.height)); p.frame = f; p.zIndex = 1024;
    return p;
}
- (NSArray *)layoutAttributesForElementsInRect:(CGRect)r {
    NSMutableArray *out = [NSMutableArray array];
    for (NSUInteger s = 0; s < _cells.count; s++) {
        if (_cs[s].ortho) { if (CGRectIntersectsRect(CGRectMake(r.origin.x, _cs[s].band.origin.y, r.size.width, _cs[s].band.size.height), r)) [out addObjectsFromArray:_cells[s]]; }
        else for (UICollectionViewLayoutAttributes *a in _cells[s]) if (CGRectIntersectsRect(a.frame, r)) [out addObject:a];
        for (UICollectionViewLayoutAttributes *a in _supps[s]) { UICollectionViewLayoutAttributes *p = [self _pinned:a section:s]; if (CGRectIntersectsRect(p.frame, r)) [out addObject:p]; }
        if (s < _decos.count) for (UICollectionViewLayoutAttributes *a in _decos[s]) if (CGRectIntersectsRect(a.frame, r)) [out addObject:a];
    }
    return out;
}
- (UICollectionViewLayoutAttributes *)layoutAttributesForDecorationViewOfKind:(NSString *)k atIndexPath:(NSIndexPath *)ip {
    if (ip.section >= (NSInteger)_decos.count) return nil;
    for (UICollectionViewLayoutAttributes *a in _decos[ip.section]) if ([a.representedElementKind isEqualToString:k]) return a;
    return nil;
}
/* visibleItemsInvalidationHandler: the section's on-screen cells, as visible items it may adjust */
- (BOOL)_isim_hasVisibleItemsHandler:(NSInteger)s { return s < (NSInteger)_sections.count && _sections[s].visibleItemsInvalidationHandler != nil; }
- (NSArray *)_isim_adjustVisible:(NSArray *)cells section:(NSInteger)s offset:(CGPoint)o {
    if (![self _isim_hasVisibleItemsHandler:s] || !cells.count) return cells;
    NSMutableArray *items = [NSMutableArray array], *out = [NSMutableArray array];
    for (UICollectionViewLayoutAttributes *a in cells) { __IsimVisibleItem *v = [__IsimVisibleItem new]; v.attrs = [a copy]; [items addObject:v]; [out addObject:v.attrs]; }
    _sections[s].visibleItemsInvalidationHandler(items, o, _env);
    return out;
}
- (UICollectionViewLayoutAttributes *)layoutAttributesForItemAtIndexPath:(NSIndexPath *)ip {
    if (ip.section >= (NSInteger)_cells.count) return nil;
    for (UICollectionViewLayoutAttributes *a in _cells[ip.section]) if (a.indexPath.item == ip.item) return a;
    return nil;
}
- (UICollectionViewLayoutAttributes *)layoutAttributesForSupplementaryViewOfKind:(NSString *)k atIndexPath:(NSIndexPath *)ip {
    if (ip.section >= (NSInteger)_supps.count) return nil;
    for (UICollectionViewLayoutAttributes *a in _supps[ip.section]) if ([a.representedElementKind isEqualToString:k] && a.indexPath.item == ip.item) return a;
    return nil;
}
- (BOOL)_isim_setPreferredSize:(CGSize)s forAttributes:(UICollectionViewLayoutAttributes *)a {
    if (!a._isim_estimatedAxes) return NO;
    NSString *k = pkey(a.representedElementCategory == UICollectionElementCategoryCell ? nil : a.representedElementKind, a.indexPath.section, a.indexPath.item);
    NSValue *old = _preferred[k];
    if (old && CGSizeEqualToSize(old.CGSizeValue, s)) return NO;
    _preferred[k] = [NSValue valueWithCGSize:s];
    self._isim_valid = NO;
    return YES;
}
- (void)_isim_forgetPreferredSizes { [_preferred removeAllObjects]; }
- (BOOL)_isim_orthogonalSection:(NSInteger)s band:(CGRect *)band contentWidth:(CGFloat *)w {
    if (s >= _ncs || !_cs[s].ortho) return NO;
    *band = _cs[s].band; *w = _cs[s].contentW; return YES;
}
- (NSCollectionLayoutSection *)_isim_sectionObject:(NSInteger)s { return s >= 0 && s < (NSInteger)_sections.count ? _sections[s] : nil; }
- (UICollectionLayoutListConfiguration *)_isim_listConfigForSection:(NSInteger)s { return s < (NSInteger)_sections.count ? _sections[s]._isim_list : nil; }
/* where an orthogonal section's scrolling should come to rest */
- (CGFloat)_isim_orthoTarget:(NSInteger)s from:(CGFloat)start proposed:(CGFloat)proposed velocity:(CGFloat)v width:(CGFloat)W {
    if (s >= _ncs || !_cs[s].ortho) return proposed;
    comp_sec c = _cs[s]; CGFloat step = c.groupW + c.spacing, maxX = fmax(0, c.contentW - W);
    if (step <= 0) return proposed;
    CGFloat center = c.behavior == UICollectionLayoutSectionOrthogonalScrollingBehaviorGroupPagingCentered ? c.leading + c.groupW / 2 - W / 2 : 0;
    CGFloat (^at)(CGFloat) = ^CGFloat(CGFloat i) { return fmax(0, fmin(maxX, i * step + center)); };
    switch (c.behavior) {
    case UICollectionLayoutSectionOrthogonalScrollingBehaviorContinuousGroupLeadingBoundary: return at(round((proposed - center) / step));
    case UICollectionLayoutSectionOrthogonalScrollingBehaviorPaging: {
        CGFloat base = round(start / W), idx = fabs(v) > 0.3 ? base + (v > 0 ? 1 : -1) : round(proposed / W);
        return fmax(0, fmin(maxX, fmax(base - 1, fmin(base + 1, idx)) * W)); }
    case UICollectionLayoutSectionOrthogonalScrollingBehaviorGroupPaging:
    case UICollectionLayoutSectionOrthogonalScrollingBehaviorGroupPagingCentered: {
        CGFloat base = round((start - center) / step), idx = fabs(v) > 0.3 ? base + (v > 0 ? 1 : -1) : round((proposed - center) / step);
        return at(fmax(base - 1, fmin(base + 1, idx))); }
    default: return proposed;
    }
}
- (CGRect)_isim_itemsRectForSection:(NSInteger)s { return s < _ncs ? _cs[s].items : CGRectNull; }
- (UIColor *)_isim_backgroundColor {
    UICollectionLayoutListConfiguration *c = _sections.firstObject._isim_list;
    if (!c) return nil;
    if (c.backgroundColor) return c.backgroundColor;
    return c.appearance == UICollectionLayoutListAppearancePlain ? UIColor.systemBackgroundColor
         : c.appearance == UICollectionLayoutListAppearanceSidebar ? UIColor.secondarySystemBackgroundColor : UIColor.systemGroupedBackgroundColor;
}
@end

/* ================= UICollectionView ================= */
@interface __IsimOrthoPager : NSObject <UIScrollViewDelegate>
@property (nonatomic, weak) UICollectionView *cv;
@property (nonatomic) NSInteger section;
@property (nonatomic) CGFloat dragStart;
@end
@implementation __IsimOrthoPager
- (void)scrollViewWillBeginDragging:(UIScrollView *)sv { _dragStart = sv.contentOffset.x; }
- (void)scrollViewDidScroll:(UIScrollView *)sv {                  /* visibleItemsInvalidationHandler follows the section's scrolling */
    if ([_cv.collectionViewLayout _isim_hasVisibleItemsHandler:_section]) [_cv setNeedsLayout];
}
- (void)scrollViewWillEndDragging:(UIScrollView *)sv withVelocity:(CGPoint)v targetContentOffset:(inout CGPoint *)t {
    id layout = _cv.collectionViewLayout;
    if ([layout respondsToSelector:@selector(_isim_orthoTarget:from:proposed:velocity:width:)])
        t->x = [layout _isim_orthoTarget:_section from:_dragStart proposed:t->x velocity:v.x width:sv.bounds.size.width];
}
@end

@interface UICollectionViewLayout (IsimHooks)
- (CGFloat)_isim_orthoTarget:(NSInteger)s from:(CGFloat)start proposed:(CGFloat)proposed velocity:(CGFloat)v width:(CGFloat)W;
- (BOOL)_isim_setPreferredSize:(CGSize)s forAttributes:(UICollectionViewLayoutAttributes *)a;
- (BOOL)_isim_orthogonalSection:(NSInteger)s band:(CGRect *)band contentWidth:(CGFloat *)w;
- (UICollectionLayoutListConfiguration *)_isim_listConfigForSection:(NSInteger)s;
- (CGRect)_isim_itemsRectForSection:(NSInteger)s;
- (UIColor *)_isim_backgroundColor;
- (BOOL)_isim_hasVisibleItemsHandler:(NSInteger)s;
- (NSArray *)_isim_adjustVisible:(NSArray *)cells section:(NSInteger)s offset:(CGPoint)o;
@end

@implementation UICollectionView {
    NSMutableArray<NSNumber *> *_counts; BOOL _loaded, _isimStartedAtLeadingEdge;
    NSMutableDictionary<NSIndexPath *, UICollectionViewCell *> *_cells;
    NSMutableDictionary<NSString *, UICollectionReusableView *> *_supps;
    NSMutableDictionary<NSString *, NSMutableArray<UICollectionReusableView *> *> *_pool;
    NSMutableDictionary<NSString *, Class> *_cellClasses, *_suppClasses;
    NSMutableDictionary<NSNumber *, UIScrollView *> *_orthos;
    NSMutableDictionary<NSNumber *, UIView *> *_cards;
    NSMutableSet<NSIndexPath *> *_selected;
    NSInteger _updateDepth; NSMutableArray *_pendingOps;
    CGSize _lastSize;
    NSMutableDictionary<NSString *, UICollectionReusableView *> *_decos;
    NSMutableSet<NSIndexPath *> *_prefetched; CGPoint _lastPrefetch; BOOL _prefetchStarted;
}
- (instancetype)initWithFrame:(CGRect)f collectionViewLayout:(UICollectionViewLayout *)layout {
    if ((self = [super initWithFrame:f])) {
        _cells = [NSMutableDictionary dictionary]; _supps = [NSMutableDictionary dictionary]; _pool = [NSMutableDictionary dictionary];
        _cellClasses = [NSMutableDictionary dictionary]; _suppClasses = [NSMutableDictionary dictionary];
        _orthos = [NSMutableDictionary dictionary]; _cards = [NSMutableDictionary dictionary]; _selected = [NSMutableSet set];
        _allowsSelection = YES; _prefetchingEnabled = YES; _decos = [NSMutableDictionary dictionary];
        self.collectionViewLayout = layout;
        self.alwaysBounceVertical = YES;
    }
    return self;
}
- (instancetype)initWithFrame:(CGRect)f { return [self initWithFrame:f collectionViewLayout:[UICollectionViewFlowLayout new]]; }
- (instancetype)initWithCoder:(NSCoder *)c { return isim_ib_init_with_coder(self, c); }   /* UIStoryboard.m */
- (id<UICollectionViewDelegate>)delegate { return (id<UICollectionViewDelegate>)[super delegate]; }
- (void)setDelegate:(id<UICollectionViewDelegate>)d { [super setDelegate:d]; [_collectionViewLayout invalidateLayout]; extern void isim_ui_list_context_menus(UIScrollView *); isim_ui_list_context_menus(self); }
- (void)setDataSource:(id<UICollectionViewDataSource>)d { _dataSource = d; _loaded = NO; [_collectionViewLayout invalidateLayout]; [self setNeedsLayout]; }
- (void)setCollectionViewLayout:(UICollectionViewLayout *)l {
    if (_collectionViewLayout.collectionView == self) _collectionViewLayout.collectionView = nil;
    _collectionViewLayout = l; l.collectionView = self; l._isim_valid = NO;
    [self setNeedsLayout];
}
- (void)setCollectionViewLayout:(UICollectionViewLayout *)l animated:(BOOL)a { [self setCollectionViewLayout:l animated:a completion:nil]; }
- (void)setCollectionViewLayout:(UICollectionViewLayout *)l animated:(BOOL)a completion:(void (^)(BOOL))done {
    UICollectionViewLayout *old = _collectionViewLayout;
    [old prepareForTransitionToLayout:l]; [l prepareForTransitionFromLayout:old];
    NSArray *views = [(NSArray *)_cells.allValues arrayByAddingObjectsFromArray:_supps.allValues];
    for (UICollectionReusableView *v in views) [v willTransitionFromLayout:old toLayout:l];
    self.collectionViewLayout = l;
    void (^fin)(BOOL) = ^(BOOL f) {
        [old finalizeLayoutTransition]; [l finalizeLayoutTransition];
        for (UICollectionReusableView *v in views) [v didTransitionFromLayout:old toLayout:l];
        if (done) done(f);
    };
    if (a && self.window) [UIView animateWithDuration:0.3 animations:^{ [self _isim_cvLayoutPass]; } completion:fin];
    else { [self _isim_cvLayoutPass]; fin(YES); }
}
/* ---- interactive layout transitions ---- */
- (UICollectionViewTransitionLayout *)startInteractiveTransitionToCollectionViewLayout:(UICollectionViewLayout *)l completion:(UICollectionViewLayoutInteractiveTransitionCompletion)done {
    UICollectionViewLayout *old = _collectionViewLayout;
    id<UICollectionViewDelegate> d = self.delegate;
    UICollectionViewTransitionLayout *t = [d respondsToSelector:@selector(collectionView:transitionLayoutForOldLayout:newLayout:)]
        ? [d collectionView:self transitionLayoutForOldLayout:old newLayout:l] : nil;
    if (!t) t = [[UICollectionViewTransitionLayout alloc] initWithCurrentLayout:old nextLayout:l];
    [old prepareForTransitionToLayout:l]; [l prepareForTransitionFromLayout:old];
    objc_setAssociatedObject(self, "isim.cv.transition", t, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    objc_setAssociatedObject(self, "isim.cv.transitionDone", done, OBJC_ASSOCIATION_COPY_NONATOMIC);
    if (_collectionViewLayout.collectionView == self) _collectionViewLayout.collectionView = nil;
    _collectionViewLayout = t; t.collectionView = self; t._isim_valid = NO;
    [self setNeedsLayout];
    NSLog(@"isim: collection view layout transition started (%@ -> %@)", NSStringFromClass([old class]), NSStringFromClass([l class]));
    return t;
}
- (void)_isim_endInteractiveTransition:(BOOL)finish {
    UICollectionViewTransitionLayout *t = objc_getAssociatedObject(self, "isim.cv.transition");
    if (!t) return;
    UICollectionViewLayoutInteractiveTransitionCompletion done = objc_getAssociatedObject(self, "isim.cv.transitionDone");
    objc_setAssociatedObject(self, "isim.cv.transition", nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    objc_setAssociatedObject(self, "isim.cv.transitionDone", nil, OBJC_ASSOCIATION_COPY_NONATOMIC);
    UICollectionViewLayout *target = finish ? t.nextLayout : t.currentLayout;
    _collectionViewLayout = target; target.collectionView = self; target._isim_valid = NO;
    NSLog(@"isim: collection view layout transition %@", finish ? @"finished" : @"cancelled");
    [UIView animateWithDuration:0.25 animations:^{ [self _isim_cvLayoutPass]; } completion:^(BOOL f) {
        [t.currentLayout finalizeLayoutTransition]; [t.nextLayout finalizeLayoutTransition];
        if (done) done(finish, YES);
    }];
}
- (void)finishInteractiveTransition { [self _isim_endInteractiveTransition:YES]; }
- (void)cancelInteractiveTransition { [self _isim_endInteractiveTransition:NO]; }
- (void)setBackgroundView:(UIView *)v { [_backgroundView removeFromSuperview]; _backgroundView = v; if (v) [self insertSubview:v atIndex:0]; [self setNeedsLayout]; }
- (void)setBounds:(CGRect)b {
    CGRect old = self.bounds;
    BOOL inval = !CGRectEqualToRect(old, b) && [_collectionViewLayout shouldInvalidateLayoutForBoundsChange:b];
    UICollectionViewLayoutInvalidationContext *ctx = inval ? [_collectionViewLayout invalidationContextForBoundsChange:b] : nil;
    [super setBounds:b];
    if (ctx) [_collectionViewLayout invalidateLayoutWithContext:ctx];
    if (!CGRectEqualToRect(old, b)) [self setNeedsLayout];
}
- (void)setFrame:(CGRect)f { [super setFrame:f]; [self setNeedsLayout]; }
- (void)_isim_drawContent {
    if (self.backgroundColor) return;
    UIColor *bg = [_collectionViewLayout _isim_backgroundColor] ?: UIColor.systemBackgroundColor;
    double c[4]; isim_ui_rgba(bg, c); CGSize sz = self.bounds.size; isim_gfx_fill_rounded(0, 0, sz.width, sz.height, 0, c);   /* view-local, not scrolled */
}

/* ---- data ---- */
- (void)_loadCounts {
    id<UICollectionViewDataSource> ds = _dataSource;
    NSInteger ns = !ds ? 0 : [ds respondsToSelector:@selector(numberOfSectionsInCollectionView:)] ? [ds numberOfSectionsInCollectionView:self] : 1;
    _counts = [NSMutableArray array];
    for (NSInteger s = 0; s < ns; s++) [_counts addObject:@([ds collectionView:self numberOfItemsInSection:s])];
    _loaded = YES;
}
- (NSInteger)numberOfSections { if (!_loaded) [self _loadCounts]; return (NSInteger)_counts.count; }
- (NSInteger)numberOfItemsInSection:(NSInteger)s { if (!_loaded) [self _loadCounts]; return s >= 0 && s < (NSInteger)_counts.count ? _counts[s].integerValue : 0; }

/* ---- registration and reuse ---- */
- (void)registerClass:(Class)c forCellWithReuseIdentifier:(NSString *)rid { if (c) _cellClasses[rid] = c; }
- (void)registerClass:(Class)c forSupplementaryViewOfKind:(NSString *)kind withReuseIdentifier:(NSString *)rid { if (c) _suppClasses[[kind stringByAppendingFormat:@"/%@", rid]] = c; }
- (UICollectionReusableView *)_dequeue:(NSString *)key class:(Class)cls rid:(NSString *)rid {
    NSMutableArray *p = _pool[key];
    UICollectionReusableView *v = p.lastObject;
    if (v) { [p removeLastObject]; [v prepareForReuse]; return v; }
    if (!cls) {                                  /* registered nib / storyboard prototype */
        v = (UICollectionReusableView *)isim_ib_dequeue_collection(self, key, rid);
        if (v) v._isim_cv = self;
        return v;
    }
    v = [[cls alloc] initWithFrame:CGRectZero];
    v.reuseIdentifier = rid; v._isim_cv = self;
    return v;
}
- (UICollectionViewCell *)dequeueReusableCellWithReuseIdentifier:(NSString *)rid forIndexPath:(NSIndexPath *)ip {
    UICollectionViewCell *c = (UICollectionViewCell *)[self _dequeue:[@"cell/" stringByAppendingString:rid] class:_cellClasses[rid] rid:rid];
    if (!c) [NSException raise:NSInternalInconsistencyException format:@"could not dequeue a view of kind: UICollectionElementKindCell with identifier %@ - must register a nib or a class for the identifier", rid];
    return c;
}
- (UICollectionReusableView *)dequeueReusableSupplementaryViewOfKind:(NSString *)kind withReuseIdentifier:(NSString *)rid forIndexPath:(NSIndexPath *)ip {
    NSString *key = [kind stringByAppendingFormat:@"/%@", rid];
    UICollectionReusableView *v = [self _dequeue:key class:_suppClasses[key] rid:rid];
    if (!v) [NSException raise:NSInternalInconsistencyException format:@"could not dequeue a view of kind: %@ with identifier %@ - must register a nib or a class for the identifier", kind, rid];
    objc_setAssociatedObject(v, "kind", kind, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    return v;
}
- (void)_recycle:(UICollectionReusableView *)v key:(NSString *)key {
    [v removeFromSuperview];
    if (!v.reuseIdentifier) return;
    NSMutableArray *p = _pool[key] ?: (_pool[key] = [NSMutableArray array]);
    [p addObject:v];
}
- (void)_recycleCell:(UICollectionViewCell *)c at:(NSIndexPath *)ip {
    if ([self.delegate respondsToSelector:@selector(collectionView:didEndDisplayingCell:forItemAtIndexPath:)]) [self.delegate collectionView:self didEndDisplayingCell:c forItemAtIndexPath:ip];
    [self _recycle:c key:[@"cell/" stringByAppendingString:c.reuseIdentifier ?: @""]];
}
- (void)_recycleSupp:(UICollectionReusableView *)v {
    NSString *kind = objc_getAssociatedObject(v, "kind") ?: @"";
    [self _recycle:v key:[kind stringByAppendingFormat:@"/%@", v.reuseIdentifier ?: @""]];
}

/* ---- layout pass ---- */
- (void)layoutSubviews {
    [super layoutSubviews];
    [self _isim_cvLayoutPass];
}
- (void)_prepareIfNeeded {
    if (!_loaded) { [self _loadCounts]; _collectionViewLayout._isim_valid = NO; }
    /* The available space can change without a resize, even before the next layoutSubviews. */
    CGSize size = self.bounds.size;
    if ([_collectionViewLayout _isim_updateInsetInputs] || !CGSizeEqualToSize(_lastSize, size)) {
        _lastSize = size;
        _collectionViewLayout._isim_valid = NO;
        if ([_collectionViewLayout respondsToSelector:@selector(_isim_forgetPreferredSizes)]) [(id)_collectionViewLayout _isim_forgetPreferredSizes];
    }
    if (!_collectionViewLayout._isim_valid) {
        _collectionViewLayout.collectionView = self;
        [_collectionViewLayout prepareLayout];
        _collectionViewLayout._isim_valid = YES;
        CGSize cs = _collectionViewLayout.collectionViewContentSize;
        if (!CGSizeEqualToSize(cs, self.contentSize)) self.contentSize = cs;
        /* right to left: horizontally scrolling content starts at its leading (right) end */
        UIEdgeInsets in = self.adjustedContentInset;
        CGFloat extra = cs.width + in.right - self.bounds.size.width;
        if (!_isimStartedAtLeadingEdge && [self _isim_flipWidth] >= 0 && self.bounds.size.width > 0 && extra > 0 && self.contentOffset.x <= -in.left) {
            _isimStartedAtLeadingEdge = YES;
            self.contentOffset = CGPointMake(extra, self.contentOffset.y);
        }
    }
}
- (void)_isim_cvLayoutPass {
    for (int pass = 0; pass < 4; pass++) {
        [self _prepareIfNeeded];
        if (![self _placeVisible]) break;
    }
}
/* returns YES when self-sizing changed the layout (another pass is needed) */
- (BOOL)_placeVisible {
    CGRect b = self.bounds; UIEdgeInsets ai = self.adjustedContentInset;
    CGRect rect = CGRectInset(b, -60, -120);
    CGFloat flipW = [self _isim_flipWidth];                 /* right to left: the layout's left-to-right frames, mirrored */
    if (flipW >= 0) rect.origin.x = ai.left + flipW - CGRectGetMaxX(rect);
    NSArray *attrs = [_collectionViewLayout layoutAttributesForElementsInRect:rect];
    NSMutableSet *keepCells = [NSMutableSet set], *keepSupps = [NSMutableSet set], *orthoSecs = [NSMutableSet set];
    BOOL changed = NO;
    _backgroundView.frame = b;
    /* list sections: inset-grouped cards behind the rows */
    NSInteger ns = self.numberOfSections;
    for (NSInteger s = 0; s < ns; s++) {
        UICollectionLayoutListConfiguration *lc = [_collectionViewLayout _isim_listConfigForSection:s];
        CGRect items = [_collectionViewLayout _isim_itemsRectForSection:s];
        UIView *card = _cards[@(s)];
        if (lc.appearance == UICollectionLayoutListAppearanceInsetGrouped && !CGRectIsNull(items) && items.size.height > 0 && CGRectIntersectsRect(items, rect)) {
            if (!card) { card = [UIView new]; card.layer.cornerRadius = 10; card.layer.cornerCurve = kCACornerCurveContinuous; card.clipsToBounds = YES; card.userInteractionEnabled = NO; _cards[@(s)] = card; }
            card.backgroundColor = UIColor.secondarySystemGroupedBackgroundColor;
            if (card.superview != self) [self insertSubview:card atIndex:_backgroundView ? 1 : 0];
            card.frame = CGRectOffset(flipW >= 0 ? isim_ui_mirror_rect(items, flipW) : items, ai.left, 0);
        } else { [card removeFromSuperview]; [_cards removeObjectForKey:@(s)]; }
    }
    /* visibleItemsInvalidationHandler: the section's cells, as the handler adjusted them */
    NSMutableDictionary<NSNumber *, NSMutableArray *> *bySection = [NSMutableDictionary dictionary];
    for (UICollectionViewLayoutAttributes *a in attrs)
        if (a.representedElementCategory == UICollectionElementCategoryCell && [_collectionViewLayout _isim_hasVisibleItemsHandler:a.indexPath.section])
            [bySection[@(a.indexPath.section)] ?: (bySection[@(a.indexPath.section)] = [NSMutableArray array]) addObject:a];
    if (bySection.count) {
        NSMutableArray *all = [attrs mutableCopy];
        for (NSNumber *sec in bySection) {
            UIScrollView *ortho = _orthos[sec];
            NSArray *in = bySection[sec], *adj = [_collectionViewLayout _isim_adjustVisible:in section:sec.integerValue offset:ortho ? ortho.contentOffset : self.contentOffset];
            for (NSUInteger k = 0; k < in.count && k < adj.count; k++) [all replaceObjectAtIndex:[all indexOfObjectIdenticalTo:in[k]] withObject:adj[k]];
        }
        attrs = all;
    }
    /* cells that left the rect go to the reuse pool before new ones are dequeued, like UIKit: a scroll that jumps a whole
       screen in one frame reuses them instead of creating a second screenful of cells */
    NSMutableSet *wanted = [NSMutableSet set];
    for (UICollectionViewLayoutAttributes *a in attrs) if (a.representedElementCategory == UICollectionElementCategoryCell) [wanted addObject:a.indexPath];
    for (NSIndexPath *ip in _cells.allKeys) if (![wanted containsObject:ip]) { [self _recycleCell:_cells[ip] at:ip]; [_cells removeObjectForKey:ip]; }
    NSMutableSet *keepDecos = [NSMutableSet set];
    BOOL flip = flipW >= 0;
    for (UICollectionViewLayoutAttributes *a in attrs) {
        NSIndexPath *ip = a.indexPath;
        CGRect f = CGRectOffset(a.frame, ai.left, 0);
        if (flip) f.origin.x = ai.left + flipW - CGRectGetMaxX(a.frame);       /* a left-to-right layout, mirrored */
        if (a.representedElementCategory == UICollectionElementCategoryDecorationView) {   /* layout-owned views (section backgrounds) */
            NSString *kind = a.representedElementKind ?: @"", *key = [@"deco|" stringByAppendingString:supp_key(kind, ip)];
            UICollectionReusableView *v = _decos[key];
            if (!v) {
                Class cls = _collectionViewLayout._isim_decorationClasses[kind];
                if (!cls) continue;
                NSMutableArray *pool = _pool[[@"deco/" stringByAppendingString:kind]];
                v = pool.lastObject;
                if (v) { [pool removeLastObject]; [v prepareForReuse]; }
                else { v = [[cls alloc] initWithFrame:CGRectZero]; v.reuseIdentifier = kind; v._isim_cv = self; }
                _decos[key] = v;
                [UIView performWithoutAnimation:^{ v.frame = f; }];
            } else if (!CGRectEqualToRect(v.frame, f)) v.frame = f;
            if (v.superview != self) {
                [self insertSubview:v atIndex:0];
                for (UIView *card in _cards.allValues) if (card.superview == self) [self sendSubviewToBack:card];
                if (_backgroundView) [self sendSubviewToBack:_backgroundView];
            }
            v.hidden = a.hidden; v.alpha = a.alpha;
            [v applyLayoutAttributes:a];
            [keepDecos addObject:key];
            continue;
        }
        if (a.representedElementCategory == UICollectionElementCategoryCell) {
            if (ip.section >= ns || ip.item >= [self numberOfItemsInSection:ip.section]) continue;
            UICollectionViewCell *c = _cells[ip];
            BOOL fresh = !c;
            if (fresh) {
                c = [_dataSource collectionView:self cellForItemAtIndexPath:ip];
                if (!c) [NSException raise:NSInternalInconsistencyException format:@"the cell returned from -collectionView:cellForItemAtIndexPath: is nil (%@)", ip];
                c._isim_cv = self; _cells[ip] = c;
                c.selected = [_selected containsObject:ip];
            }
            UICollectionLayoutListConfiguration *lc = [_collectionViewLayout _isim_listConfigForSection:ip.section];
            if ([c isKindOfClass:[UICollectionViewListCell class]]) {
                UICollectionViewListCell *lcell = (UICollectionViewListCell *)c;
                BOOL last = ip.item + 1 >= [self numberOfItemsInSection:ip.section];
                lcell._isim_separator = lc ? lc.showsSeparators && !(last && lc.appearance != UICollectionLayoutListAppearancePlain) : NO;
                lcell._isim_style = !lc || lc.appearance == UICollectionLayoutListAppearancePlain ? 0 : lc.appearance == UICollectionLayoutListAppearanceInsetGrouped ? 2 : 1;
            }
            /* self-sizing: the cell's preferred size replaces an estimate */
            if (a._isim_estimatedAxes) {
                [UIView performWithoutAnimation:^{ c.frame = (CGRect){ c.frame.origin, a.frame.size }; [c layoutIfNeeded]; }];
                UICollectionViewLayoutAttributes *pref = [c preferredLayoutAttributesFittingAttributes:a];
                if ([_collectionViewLayout _isim_setPreferredSize:pref.size forAttributes:a]) changed = YES;
                else a._isim_estimatedAxes = 0;
            }
            CGRect band; CGFloat cw;
            UIView *host = self;
            if ([_collectionViewLayout _isim_orthogonalSection:ip.section band:&band contentWidth:&cw]) {
                UIScrollView *sv = [self _orthoFor:ip.section band:CGRectOffset(band, ai.left, 0) width:cw];
                [orthoSecs addObject:@(ip.section)];
                host = sv; f = CGRectOffset(a.frame, 0, -band.origin.y);
            }
            if (c.superview != host) [host addSubview:c];
            /* bounds + center + transform (a transformed cell's frame is its transformed box) */
            CGRect bnd = CGRectMake(0, 0, f.size.width, f.size.height); CGPoint ctr = CGPointMake(CGRectGetMidX(f), CGRectGetMidY(f));
            void (^place)(void) = ^{
                if (!CGRectEqualToRect(c.bounds, bnd)) c.bounds = bnd;
                if (!CGPointEqualToPoint(c.center, ctr)) c.center = ctr;
                if (!CGAffineTransformEqualToTransform(c.transform, a.transform)) c.transform = a.transform;
                c.alpha = a.alpha;
            };
            if (fresh) [UIView performWithoutAnimation:place]; else place();
            c.hidden = a.hidden;
            [c applyLayoutAttributes:a];
            isim_ui_collection_place_moving(self, c, ip);           /* interactive movement (UIListExtras.m) */
            if (fresh && [self.delegate respondsToSelector:@selector(collectionView:willDisplayCell:forItemAtIndexPath:)]) [self.delegate collectionView:self willDisplayCell:c forItemAtIndexPath:ip];
            [keepCells addObject:ip];
        } else if (a.representedElementCategory == UICollectionElementCategorySupplementaryView) {
            NSString *key = supp_key(a.representedElementKind, ip);
            UICollectionReusableView *v = _supps[key];
            BOOL fresh = !v;
            if (fresh) {
                if (![_dataSource respondsToSelector:@selector(collectionView:viewForSupplementaryElementOfKind:atIndexPath:)]) continue;
                v = [_dataSource collectionView:self viewForSupplementaryElementOfKind:a.representedElementKind atIndexPath:ip];
                if (!v) continue;
                v._isim_cv = self; _supps[key] = v;
                if ([v isKindOfClass:[UICollectionViewListCell class]] && [_collectionViewLayout _isim_listConfigForSection:ip.section].appearance != UICollectionLayoutListAppearancePlain)
                    ((UICollectionViewListCell *)v)._isim_style = 3;       /* grouped list headers sit on the grouped background */
            }
            if (a._isim_estimatedAxes) {
                [UIView performWithoutAnimation:^{ v.frame = (CGRect){ v.frame.origin, a.frame.size }; [v layoutIfNeeded]; }];
                UICollectionViewLayoutAttributes *pref = [v preferredLayoutAttributesFittingAttributes:a];
                if ([_collectionViewLayout _isim_setPreferredSize:pref.size forAttributes:a]) changed = YES;
            }
            if (v.superview != self) [self addSubview:v];
            if (fresh) [UIView performWithoutAnimation:^{ v.frame = f; }]; else if (!CGRectEqualToRect(v.frame, f)) v.frame = f;
            v.hidden = a.hidden;
            [v applyLayoutAttributes:a];
            if (a.zIndex > 0) [self bringSubviewToFront:v];
            if (fresh && [self.delegate respondsToSelector:@selector(collectionView:willDisplaySupplementaryView:forElementKind:atIndexPath:)])
                [self.delegate collectionView:self willDisplaySupplementaryView:v forElementKind:a.representedElementKind atIndexPath:ip];
            [keepSupps addObject:key];
        }
    }
    for (NSIndexPath *ip in _cells.allKeys) if (![keepCells containsObject:ip]) { [self _recycleCell:_cells[ip] at:ip]; [_cells removeObjectForKey:ip]; }
    for (NSString *k in _supps.allKeys) if (![keepSupps containsObject:k]) {
        UICollectionReusableView *v = _supps[k];
        NSArray<NSString *> *parts = [k componentsSeparatedByString:@"|"];          /* kind|section|item */
        if (parts.count >= 3 && [self.delegate respondsToSelector:@selector(collectionView:didEndDisplayingSupplementaryView:forElementOfKind:atIndexPath:)]) {
            NSString *kind = [[parts subarrayWithRange:NSMakeRange(0, parts.count - 2)] componentsJoinedByString:@"|"];
            NSIndexPath *sip = [NSIndexPath indexPathForItem:parts[parts.count - 1].integerValue inSection:parts[parts.count - 2].integerValue];
            [self.delegate collectionView:self didEndDisplayingSupplementaryView:v forElementOfKind:kind atIndexPath:sip];
        }
        [self _recycleSupp:v]; [_supps removeObjectForKey:k];
    }
    for (NSNumber *s in _orthos.allKeys) if (![orthoSecs containsObject:s]) { [_orthos[s] removeFromSuperview]; [_orthos removeObjectForKey:s]; }
    for (NSString *k in _decos.allKeys) if (![keepDecos containsObject:k]) {
        UICollectionReusableView *v = _decos[k];
        [_decos removeObjectForKey:k];
        [self _recycle:v key:[@"deco/" stringByAppendingString:v.reuseIdentifier ?: @""]];
    }
    [self _isim_prefetchAround:rect visible:keepCells];
    return changed;
}
/* prefetching: the items within a screen ahead in the scrolling direction (forward before any scrolling) */
- (void)_isim_prefetchAround:(CGRect)rect visible:(NSSet<NSIndexPath *> *)visible {
    id<UICollectionViewDataSourcePrefetching> pf = _prefetchDataSource;
    if (!pf || !_prefetchingEnabled) return;
    if (!_prefetched) _prefetched = [NSMutableSet set];
    CGPoint o = self.contentOffset; CGFloat dx = o.x - _lastPrefetch.x, dy = o.y - _lastPrefetch.y;
    if (!_prefetchStarted) { _prefetchStarted = YES; dx = dy = 0; }
    if (dx == 0 && dy == 0 && _prefetched.count) return;              /* no scrolling since: the same window */
    _lastPrefetch = o;
    CGSize B = self.bounds.size;
    BOOL horizontal = fabs(dx) > fabs(dy) || (dx == 0 && dy == 0 && self.contentSize.width > B.width + 1 && self.contentSize.height <= B.height + 1);
    CGRect ahead = horizontal ? (dx < 0 ? CGRectMake(rect.origin.x - B.width, rect.origin.y, B.width, rect.size.height) : CGRectMake(CGRectGetMaxX(rect), rect.origin.y, B.width, rect.size.height))
                              : (dy < 0 ? CGRectMake(rect.origin.x, rect.origin.y - B.height, rect.size.width, B.height) : CGRectMake(rect.origin.x, CGRectGetMaxY(rect), rect.size.width, B.height));
    NSMutableSet *window = [NSMutableSet set];
    for (UICollectionViewLayoutAttributes *a in [_collectionViewLayout layoutAttributesForElementsInRect:ahead])
        if (a.representedElementCategory == UICollectionElementCategoryCell && ![visible containsObject:a.indexPath]) [window addObject:a.indexPath];
    NSMutableSet *fresh = [window mutableCopy]; [fresh minusSet:_prefetched];
    NSMutableSet *gone = [_prefetched mutableCopy]; [gone minusSet:window]; [gone minusSet:visible];
    _prefetched = window;
    if (gone.count && [pf respondsToSelector:@selector(collectionView:cancelPrefetchingForItemsAtIndexPaths:)])
        [pf collectionView:self cancelPrefetchingForItemsAtIndexPaths:[gone.allObjects sortedArrayUsingSelector:@selector(compare:)]];
    if (fresh.count) [pf collectionView:self prefetchItemsAtIndexPaths:[fresh.allObjects sortedArrayUsingSelector:@selector(compare:)]];
}
- (UIScrollView *)_orthoFor:(NSInteger)s band:(CGRect)band width:(CGFloat)w {
    UIScrollView *sv = _orthos[@(s)];
    if (!sv) {
        sv = [[UIScrollView alloc] initWithFrame:band];
        sv.showsHorizontalScrollIndicator = NO; sv.alwaysBounceHorizontal = YES; sv.alwaysBounceVertical = NO;
        sv.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
        sv.clipsToBounds = NO;
        sv.accessibilityIdentifier = [NSString stringWithFormat:@"orthogonal-%ld", (long)s];
        __IsimOrthoPager *pager = [__IsimOrthoPager new]; pager.cv = self; pager.section = s;
        objc_setAssociatedObject(sv, "pager", pager, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        sv.delegate = pager;
        _orthos[@(s)] = sv;
    }
    if (sv.superview != self) [self addSubview:sv];
    if ([_collectionViewLayout respondsToSelector:@selector(_isim_sectionObject:)]) isim_ui_apply_ortho_properties(sv, [(id)_collectionViewLayout _isim_sectionObject:s]);
    if (!CGRectEqualToRect(sv.frame, band)) sv.frame = band;
    CGSize cs = CGSizeMake(w, band.size.height);
    if (!CGSizeEqualToSize(sv.contentSize, cs)) sv.contentSize = cs;
    return sv;
}
- (void)_ensureCells { [self _isim_cvLayoutPass]; }
- (NSDictionary *)_isim_supplementaryViews { return _supps; }

/* ---- queries ---- */
/* right to left: a layout that flips (flow and compositional layouts, written left to right) is shown mirrored across its
   content width; -1 when it is shown as laid out */
- (CGFloat)_isim_flipWidth {
    UICollectionViewLayout *lay = _collectionViewLayout;
    if (!lay.flipsHorizontallyInOppositeLayoutDirection || self.effectiveUserInterfaceLayoutDirection == lay.developmentLayoutDirection) return -1;
    return fmax(lay.collectionViewContentSize.width, self.bounds.size.width - self.adjustedContentInset.left - self.adjustedContentInset.right);
}
- (UICollectionViewLayoutAttributes *)_isim_flipped:(UICollectionViewLayoutAttributes *)a {
    CGFloat w = [self _isim_flipWidth];
    if (!a || w < 0) return a;
    a = [a copy]; a.frame = isim_ui_mirror_rect(a.frame, w);
    return a;
}
- (UICollectionViewLayoutAttributes *)layoutAttributesForItemAtIndexPath:(NSIndexPath *)ip { [self _prepareIfNeeded]; return [self _isim_flipped:[_collectionViewLayout layoutAttributesForItemAtIndexPath:ip]]; }
- (UICollectionViewLayoutAttributes *)layoutAttributesForSupplementaryElementOfKind:(NSString *)k atIndexPath:(NSIndexPath *)ip { [self _prepareIfNeeded]; return [self _isim_flipped:[_collectionViewLayout layoutAttributesForSupplementaryViewOfKind:k atIndexPath:ip]]; }
- (UICollectionViewCell *)cellForItemAtIndexPath:(NSIndexPath *)ip { [self _ensureCells]; return _cells[ip]; }
- (NSIndexPath *)indexPathForCell:(UICollectionViewCell *)c { for (NSIndexPath *ip in _cells) if (_cells[ip] == c) return ip; return nil; }
- (NSIndexPath *)indexPathForItemAtPoint:(CGPoint)p {
    [self _prepareIfNeeded];
    UIEdgeInsets ai = self.adjustedContentInset;
    CGFloat fw = [self _isim_flipWidth];
    if (fw >= 0) p.x = ai.left + fw - (p.x - ai.left);         /* into the layout's left-to-right coordinates */
    for (UICollectionViewLayoutAttributes *a in [_collectionViewLayout layoutAttributesForElementsInRect:CGRectMake(p.x - 1, p.y - 1, 2, 2)])
        if (a.representedElementCategory == UICollectionElementCategoryCell && CGRectContainsPoint(CGRectOffset(a.frame, ai.left, 0), p)) return a.indexPath;
    return nil;
}
- (NSArray *)indexPathsForVisibleItems {
    [self _ensureCells];
    NSMutableArray *out = [NSMutableArray array];
    for (NSIndexPath *ip in [_cells.allKeys sortedArrayUsingSelector:@selector(compare:)]) {
        UICollectionViewCell *c = _cells[ip];
        CGRect r = [c.superview convertRect:c.frame toView:self];
        if (CGRectIntersectsRect(r, self.bounds)) [out addObject:ip];
    }
    return out;
}
- (NSArray *)visibleCells { NSMutableArray *a = [NSMutableArray array]; for (NSIndexPath *ip in self.indexPathsForVisibleItems) [a addObject:_cells[ip]]; return a; }
- (UICollectionReusableView *)supplementaryViewForElementKind:(NSString *)k atIndexPath:(NSIndexPath *)ip { [self _ensureCells]; return _supps[supp_key(k, ip)]; }
- (NSArray *)visibleSupplementaryViewsOfKind:(NSString *)k {
    [self _ensureCells];
    NSMutableArray *a = [NSMutableArray array];
    for (NSString *key in _supps) if ([key hasPrefix:[k stringByAppendingString:@"|"]]) [a addObject:_supps[key]];
    return a;
}
- (NSArray *)indexPathsForSelectedItems { return [[_selected allObjects] sortedArrayUsingSelector:@selector(compare:)]; }
- (UICollectionLayoutListConfiguration *)_isim_listConfigForSection:(NSInteger)s { return [_collectionViewLayout _isim_listConfigForSection:s]; }

/* ---- selection ---- */
- (void)_isim_cellTouched:(UICollectionViewCell *)c phase:(int)phase {
    NSIndexPath *ip = [self indexPathForCell:c];
    if (!ip) return;
    id<UICollectionViewDelegate> d = self.delegate;
    if (phase == 0) {
        if (!_allowsSelection) return;
        if ([d respondsToSelector:@selector(collectionView:shouldHighlightItemAtIndexPath:)] && ![d collectionView:self shouldHighlightItemAtIndexPath:ip]) return;
        c.highlighted = YES;
        if ([d respondsToSelector:@selector(collectionView:didHighlightItemAtIndexPath:)]) [d collectionView:self didHighlightItemAtIndexPath:ip];
        return;
    }
    if (!c.highlighted) return;
    c.highlighted = NO;
    if ([d respondsToSelector:@selector(collectionView:didUnhighlightItemAtIndexPath:)]) [d collectionView:self didUnhighlightItemAtIndexPath:ip];
    if (phase != 1) return;
    if ([_selected containsObject:ip] && _allowsMultipleSelection) {
        if ([d respondsToSelector:@selector(collectionView:shouldDeselectItemAtIndexPath:)] && ![d collectionView:self shouldDeselectItemAtIndexPath:ip]) return;
        [self _deselect:ip notify:YES];
        return;
    }
    if ([d respondsToSelector:@selector(collectionView:shouldSelectItemAtIndexPath:)] && ![d collectionView:self shouldSelectItemAtIndexPath:ip]) return;
    if (!_allowsMultipleSelection) for (NSIndexPath *o in [_selected allObjects]) if (![o isEqual:ip]) [self _deselect:o notify:YES];
    [_selected addObject:ip]; c.selected = YES;
    if ([d respondsToSelector:@selector(collectionView:didSelectItemAtIndexPath:)]) [d collectionView:self didSelectItemAtIndexPath:ip];
    isim_ib_cell_selected(c);                    /* storyboard selection segue */
    /* iOS 16 primary actions: outside editing, a tap performs the item's action and the selection does not stay */
    BOOL editing = self.isEditing;
    if (!editing && [d respondsToSelector:@selector(collectionView:performPrimaryActionForItemAtIndexPath:)]
        && (![d respondsToSelector:@selector(collectionView:canPerformPrimaryActionForItemAtIndexPath:)] || [d collectionView:self canPerformPrimaryActionForItemAtIndexPath:ip])) {
        [d collectionView:self performPrimaryActionForItemAtIndexPath:ip];
        if (!_allowsMultipleSelection) [self _deselect:ip notify:NO];
    }
}
- (void)_deselect:(NSIndexPath *)ip notify:(BOOL)notify {
    [_selected removeObject:ip]; _cells[ip].selected = NO;
    if (notify && [self.delegate respondsToSelector:@selector(collectionView:didDeselectItemAtIndexPath:)]) [self.delegate collectionView:self didDeselectItemAtIndexPath:ip];
}
- (void)selectItemAtIndexPath:(NSIndexPath *)ip animated:(BOOL)a scrollPosition:(UICollectionViewScrollPosition)pos {
    if (!ip) { for (NSIndexPath *o in [_selected allObjects]) [self _deselect:o notify:NO]; return; }
    if (!_allowsMultipleSelection) for (NSIndexPath *o in [_selected allObjects]) [self _deselect:o notify:NO];
    [_selected addObject:ip]; _cells[ip].selected = YES;
    if (pos != UICollectionViewScrollPositionNone) [self scrollToItemAtIndexPath:ip atScrollPosition:pos animated:a];
}
- (void)deselectItemAtIndexPath:(NSIndexPath *)ip animated:(BOOL)a { [self _deselect:ip notify:NO]; }
- (void)scrollToItemAtIndexPath:(NSIndexPath *)ip atScrollPosition:(UICollectionViewScrollPosition)pos animated:(BOOL)animated {
    UICollectionViewLayoutAttributes *a = [self layoutAttributesForItemAtIndexPath:ip];
    if (!a) return;
    CGRect band; CGFloat cw;
    if ([_collectionViewLayout _isim_orthogonalSection:ip.section band:&band contentWidth:&cw]) {
        UIScrollView *sv = _orthos[@(ip.section)];
        CGFloat x = fmax(0, fmin(a.frame.origin.x - 16, cw - band.size.width));
        [sv setContentOffset:CGPointMake(x, 0) animated:animated];
        a = [a copy]; a.frame = CGRectMake(0, band.origin.y, band.size.width, band.size.height);
    }
    UIEdgeInsets in = self.adjustedContentInset; CGSize B = self.bounds.size; CGRect r = a.frame;
    CGPoint o = self.contentOffset;
    if (pos & UICollectionViewScrollPositionTop) o.y = r.origin.y - in.top;
    else if (pos & UICollectionViewScrollPositionCenteredVertically) o.y = CGRectGetMidY(r) - (B.height - in.top - in.bottom) / 2 - in.top;
    else if (pos & UICollectionViewScrollPositionBottom) o.y = CGRectGetMaxY(r) - B.height + in.bottom;
    if (pos & UICollectionViewScrollPositionLeft) o.x = r.origin.x - in.left;
    else if (pos & UICollectionViewScrollPositionCenteredHorizontally) o.x = CGRectGetMidX(r) - B.width / 2;
    else if (pos & UICollectionViewScrollPositionRight) o.x = CGRectGetMaxX(r) - B.width + in.right;
    o.y = fmax(-in.top, fmin(o.y, fmax(-in.top, self.contentSize.height + in.bottom - B.height)));
    o.x = fmax(-in.left, fmin(o.x, fmax(-in.left, self.contentSize.width + in.right - B.width)));
    [self setContentOffset:o animated:animated];
}
- (void)setEditing:(BOOL)e {
    _editing = e;
    for (UICollectionViewCell *c in _cells.allValues) { [c setNeedsLayout]; }
    [UIView animateWithDuration:0.3 animations:^{ for (UICollectionViewCell *c in self->_cells.allValues) [c layoutIfNeeded]; }];
    isim_ui_set_needs_display();
}

/* ---- updates ---- */
- (void)reloadData {
    for (NSIndexPath *ip in _cells.allKeys) [self _recycleCell:_cells[ip] at:ip];
    for (NSString *k in _supps.allKeys) [self _recycleSupp:_supps[k]];
    [_cells removeAllObjects]; [_supps removeAllObjects]; [_selected removeAllObjects];
    [_prefetched removeAllObjects]; _prefetchStarted = NO;
    _loaded = NO;
    if ([_collectionViewLayout respondsToSelector:@selector(_isim_forgetPreferredSizes)]) [(id)_collectionViewLayout _isim_forgetPreferredSizes];
    [_collectionViewLayout invalidateLayout];
    [self setNeedsLayout];
}
/* old index path -> new one for an item that survives the given row deletes (old paths) and inserts (new paths) */
static NSIndexPath *map_path(NSIndexPath *ip, NSArray<NSIndexPath *> *dels, NSArray<NSIndexPath *> *ins, NSArray<NSNumber *> *delSecs, NSArray<NSNumber *> *insSecs) {
    NSInteger s = ip.section, r = ip.item;
    for (NSNumber *d in delSecs) if (d.integerValue == s) return nil;
    for (NSIndexPath *d in dels) if (d.section == s && d.item == r) return nil;
    NSInteger r2 = r;
    for (NSIndexPath *d in dels) if (d.section == s && d.item < r) r2--;
    NSInteger s2 = s;
    for (NSNumber *d in delSecs) if (d.integerValue < s) s2--;
    for (NSNumber *n in [insSecs sortedArrayUsingSelector:@selector(compare:)]) if (n.integerValue <= s2) s2++;
    for (NSIndexPath *n in [ins sortedArrayUsingSelector:@selector(compare:)]) if (n.section == s2 && n.item <= r2) r2++;
    return [NSIndexPath indexPathForItem:r2 inSection:s2];
}
- (void)_applyDeletes:(NSArray *)dels inserts:(NSArray *)ins deletedSections:(NSArray *)delSecs insertedSections:(NSArray *)insSecs reloads:(NSArray *)reloads moves:(NSArray *)moves {
    NSMutableDictionary *next = [NSMutableDictionary dictionary];
    NSMutableArray *gone = [NSMutableArray array];
    NSMutableDictionary *moveMap = [NSMutableDictionary dictionary];
    for (NSArray *m in moves) moveMap[m[0]] = m[1];
    for (NSIndexPath *ip in _cells) {
        UICollectionViewCell *c = _cells[ip];
        NSIndexPath *to = moveMap[ip] ?: map_path(ip, dels, ins, delSecs, insSecs);
        if (!to || [reloads containsObject:ip]) [gone addObject:@[c, ip]];
        else next[to] = c;
    }
    _cells = next;
    NSMutableSet *sel = [NSMutableSet set];
    for (NSIndexPath *ip in _selected) { NSIndexPath *to = moveMap[ip] ?: map_path(ip, dels, ins, delSecs, insSecs); if (to) [sel addObject:to]; }
    _selected = sel;
    for (NSString *k in _supps.allKeys) [self _recycleSupp:_supps[k]];
    [_supps removeAllObjects];
    NSSet *before = [NSSet setWithArray:_cells.allKeys];
    [self _loadCounts];
    if ([_collectionViewLayout respondsToSelector:@selector(_isim_forgetPreferredSizes)] && (delSecs.count || insSecs.count)) [(id)_collectionViewLayout _isim_forgetPreferredSizes];
    _collectionViewLayout._isim_valid = NO;
    for (NSIndexPath *ip in _cells.allKeys) if (ip.section >= (NSInteger)_counts.count || ip.item >= _counts[ip.section].integerValue) { [self _recycleCell:_cells[ip] at:ip]; [_cells removeObjectForKey:ip]; }
    if (!self.window) { for (NSArray *g in gone) [self _recycleCell:g[0] at:g[1]]; [self setNeedsLayout]; return; }
    UICollectionViewLayout *layout = _collectionViewLayout;
    [UIView animateWithDuration:0.3 animations:^{
        /* disappearing items end at the layout's final attributes (default: they fade) */
        for (NSArray *g in gone) {
            UIView *v = g[0]; UICollectionViewLayoutAttributes *fa = [layout finalLayoutAttributesForDisappearingItemAtIndexPath:g[1]];
            if (fa) { v.center = fa.center; v.transform = fa.transform; v.alpha = fa.alpha; } else v.alpha = 0;
        }
        [self _isim_cvLayoutPass];
    } completion:^(BOOL f) {
        for (NSArray *g in gone) { UIView *v = g[0]; v.alpha = 1; v.transform = CGAffineTransformIdentity; [self _recycleCell:g[0] at:g[1]]; }
    }];
    for (NSIndexPath *ip in _cells) if (![before containsObject:ip]) {
        /* appearing items start at the layout's initial attributes (default: transparent) */
        UICollectionViewCell *c = _cells[ip];
        UICollectionViewLayoutAttributes *ia = [layout initialLayoutAttributesForAppearingItemAtIndexPath:ip];
        CGPoint center = c.center; CGAffineTransform t = c.transform; CGFloat alpha = c.alpha;
        if (ia) {
            [UIView performWithoutAnimation:^{ c.center = ia.center; c.transform = ia.transform; c.alpha = ia.alpha; }];
            [UIView animateWithDuration:0.3 animations:^{ c.center = center; c.transform = t; c.alpha = alpha; }];
        } else {
            [UIView performWithoutAnimation:^{ c.alpha = 0; }];
            [UIView animateWithDuration:0.3 animations:^{ c.alpha = 1; }];
        }
    }
}
static NSArray *index_set_array(id set) {
    NSMutableArray *a = [NSMutableArray array];
    [(id<_IsimIndexSet2>)set enumerateIndexesUsingBlock:^(NSUInteger i, BOOL *stop) { [a addObject:@(i)]; }];
    return a;
}
- (void)_op:(NSString *)kind items:(NSArray *)items {
    if (_updateDepth) { [_pendingOps addObject:@[kind, items]]; return; }
    [self _flushOps:@[@[kind, items]]];
}
- (void)_flushOps:(NSArray *)ops {
    NSMutableArray *dels = [NSMutableArray array], *ins = [NSMutableArray array], *ds = [NSMutableArray array], *is = [NSMutableArray array], *rel = [NSMutableArray array], *mv = [NSMutableArray array];
    for (NSArray *op in ops) {
        NSString *k = op[0];
        if ([k isEqualToString:@"del"]) [dels addObjectsFromArray:op[1]];
        else if ([k isEqualToString:@"ins"]) [ins addObjectsFromArray:op[1]];
        else if ([k isEqualToString:@"dsec"]) [ds addObjectsFromArray:op[1]];
        else if ([k isEqualToString:@"isec"]) [is addObjectsFromArray:op[1]];
        else if ([k isEqualToString:@"rel"]) [rel addObjectsFromArray:op[1]];
        else if ([k isEqualToString:@"mv"]) { [mv addObject:op[1]]; [dels addObject:op[1][0]]; [ins addObject:op[1][1]]; }
    }
    NSMutableArray<UICollectionViewUpdateItem *> *items = [NSMutableArray array];        /* what the layout's prepareForCollectionViewUpdates: sees */
    #define UPD(act, b, a) [items addObject:[[UICollectionViewUpdateItem alloc] initWithIsimAction:(act) before:(b) after:(a)]]
    NSMutableSet *movedPaths = [NSMutableSet set]; for (NSArray *m in mv) { [movedPaths addObject:m[0]]; [movedPaths addObject:m[1]]; UPD(UICollectionUpdateActionMove, m[0], m[1]); }
    for (NSNumber *x in ds) UPD(UICollectionUpdateActionDelete, [NSIndexPath indexPathForItem:NSNotFound inSection:x.integerValue], nil);
    for (NSNumber *x in is) UPD(UICollectionUpdateActionInsert, nil, [NSIndexPath indexPathForItem:NSNotFound inSection:x.integerValue]);
    for (NSIndexPath *x in dels) if (![movedPaths containsObject:x]) UPD(UICollectionUpdateActionDelete, x, nil);
    for (NSIndexPath *x in ins) if (![movedPaths containsObject:x]) UPD(UICollectionUpdateActionInsert, nil, x);
    for (NSIndexPath *x in rel) UPD(UICollectionUpdateActionReload, x, x);
    #undef UPD
    [_collectionViewLayout prepareForCollectionViewUpdates:items];
    [self _applyDeletes:dels inserts:ins deletedSections:ds insertedSections:is reloads:rel moves:mv];
    [_collectionViewLayout finalizeCollectionViewUpdates];
}
- (void)insertItemsAtIndexPaths:(NSArray *)ips { [self _op:@"ins" items:ips]; }
- (void)deleteItemsAtIndexPaths:(NSArray *)ips { [self _op:@"del" items:ips]; }
- (void)reloadItemsAtIndexPaths:(NSArray *)ips { [self _op:@"rel" items:ips]; }
- (void)reconfigureItemsAtIndexPaths:(NSArray *)ips {
    for (NSIndexPath *ip in ips) {
        UICollectionViewCell *old = _cells[ip];
        if (!old) continue;
        [self _recycleCell:old at:ip]; [_cells removeObjectForKey:ip];
    }
    [self setNeedsLayout];
}
- (void)moveItemAtIndexPath:(NSIndexPath *)from toIndexPath:(NSIndexPath *)to { [self _op:@"mv" items:@[from, to]]; }
/* a reorder made by the user: the data source moves the item (if it allows it), then the list shows the move */
- (void)_isim_interactiveMoveFrom:(NSIndexPath *)from to:(NSIndexPath *)to {
    id<UICollectionViewDataSource> ds = _dataSource;
    if ([ds respondsToSelector:@selector(collectionView:canMoveItemAtIndexPath:)] && ![ds collectionView:self canMoveItemAtIndexPath:from]) { NSLog(@"isim: reorder of %@ not allowed", from); return; }
    if (![ds respondsToSelector:@selector(collectionView:moveItemAtIndexPath:toIndexPath:)]) return;
    [ds collectionView:self moveItemAtIndexPath:from toIndexPath:to];
    NSLog(@"isim: reordered item %ld-%ld to %ld-%ld", (long)from.section, (long)from.item, (long)to.section, (long)to.item);
    [self moveItemAtIndexPath:from toIndexPath:to];
}
- (void)insertSections:(id)sections { [self _op:@"isec" items:index_set_array(sections)]; }
- (void)deleteSections:(id)sections { [self _op:@"dsec" items:index_set_array(sections)]; }
- (void)reloadSections:(id)sections {
    NSMutableArray *ips = [NSMutableArray array];
    for (NSIndexPath *ip in _cells) if ([index_set_array(sections) containsObject:@(ip.section)]) [ips addObject:ip];
    [self _op:@"rel" items:ips];
}
- (void)performBatchUpdates:(void (^)(void))updates completion:(void (^)(BOOL))completion {
    if (_updateDepth++ == 0) _pendingOps = [NSMutableArray array];
    if (updates) updates();
    if (--_updateDepth == 0) { NSArray *ops = _pendingOps; _pendingOps = nil; [self _flushOps:ops]; }
    if (completion) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.31 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ completion(YES); });
}
@end

/* ================= UICollectionViewController ================= */
@implementation UICollectionViewController { UICollectionViewLayout *_initialLayout; }
- (instancetype)initWithCollectionViewLayout:(UICollectionViewLayout *)layout {
    if ((self = [super initWithNibName:nil bundle:nil])) { _initialLayout = layout; _clearsSelectionOnViewWillAppear = YES; }
    return self;
}
- (instancetype)initWithNibName:(NSString *)n bundle:(NSBundle *)b { if ((self = [super initWithNibName:n bundle:b])) { _initialLayout = [UICollectionViewFlowLayout new]; _clearsSelectionOnViewWillAppear = YES; } return self; }
- (instancetype)initWithCoder:(NSCoder *)c { return isim_ib_init_with_coder(self, c); }   /* UIStoryboard.m */
- (void)loadView {
    if (isim_ib_vc_load_view(self)) return;      /* storyboard / nib */
    UICollectionView *cv = [[UICollectionView alloc] initWithFrame:UIScreen.mainScreen.bounds collectionViewLayout:_initialLayout];
    cv.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    cv.dataSource = self; cv.delegate = self;
    self.view = cv;
    isim_ui_collection_controller_movement(self);                   /* the standard reorder gesture (UIListExtras.m) */
}
- (UICollectionView *)collectionView { return (UICollectionView *)self.view; }
- (void)setCollectionView:(UICollectionView *)cv { self.view = cv; }
- (UICollectionViewLayout *)collectionViewLayout { return self.collectionView.collectionViewLayout; }
- (void)viewWillAppear:(BOOL)a {
    [super viewWillAppear:a];
    if (_clearsSelectionOnViewWillAppear) for (NSIndexPath *ip in self.collectionView.indexPathsForSelectedItems) [self.collectionView deselectItemAtIndexPath:ip animated:a];
}
- (void)setEditing:(BOOL)e animated:(BOOL)a { [super setEditing:e animated:a]; self.collectionView.editing = e; }
- (NSInteger)collectionView:(UICollectionView *)cv numberOfItemsInSection:(NSInteger)s { return 0; }
- (UICollectionViewCell *)collectionView:(UICollectionView *)cv cellForItemAtIndexPath:(NSIndexPath *)ip { return nil; }
@end

/* a pop-up menu accessory's item chosen: it becomes the selected one, and the handler gets the menu */
void isim_ui_list_popup_chose(UICollectionViewListCell *cell, UIAction *a) {
    for (UICellAccessory *acc in cell.accessories) {
        if (![acc isKindOfClass:[UICellAccessoryPopUpMenu class]]) continue;
        UICellAccessoryPopUpMenu *p = (UICellAccessoryPopUpMenu *)acc;
        NSMutableArray *stack = [NSMutableArray arrayWithObject:p.menu], *leaves = [NSMutableArray array];
        while (stack.count) { UIMenu *m = stack.firstObject; [stack removeObjectAtIndex:0];
            for (UIMenuElement *e in m.children) { if ([e isKindOfClass:[UIMenu class]]) [stack addObject:e]; else if ([e isKindOfClass:[UIAction class]]) [leaves addObject:e]; } }
        if (![leaves containsObject:a]) continue;
        for (UIAction *x in leaves) x.state = x == a ? UIMenuElementStateOn : UIMenuElementStateOff;
        NSLog(@"isim: pop-up menu accessory shows %@", a.title);
        if (p.selectedElementDidChangeHandler) p.selectedElementDidChangeHandler(p.menu);
        [cell setNeedsLayout]; isim_ui_set_needs_display();
        return;
    }
}
