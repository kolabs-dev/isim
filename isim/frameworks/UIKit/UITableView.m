/* UITableView (plain, grouped, inset grouped), UITableViewCell (styles, content configurations, accessories,
 * selection, swipe actions, editing), header/footer views, UIListContentConfiguration, NSIndexPath additions.
 * Cells are reused; rows self-size with Auto Layout (or the style's metrics) when rowHeight is automatic;
 * row inserts/deletes/moves animate; plain section headers and footers float. iOS 17 metrics. */
#import "UIKitPrivate.h"
#import <UIKit/UIConfigurationState.h>
#import <objc/message.h>
#include <math.h>

const CGFloat UITableViewAutomaticDimension = -1;
NSNotificationName const UITableViewSelectionDidChangeNotification = @"UITableViewSelectionDidChangeNotification";
@protocol _IsimIndexSet <NSObject>
- (void)enumerateIndexesUsingBlock:(void (^)(NSUInteger idx, BOOL *stop))block;
@end

/* ================= NSIndexPath (UIKitAdditions) ================= */
@implementation NSIndexPath (UIKitAdditions)
+ (instancetype)indexPathForRow:(NSInteger)row inSection:(NSInteger)section { NSUInteger ix[2] = { (NSUInteger)section, (NSUInteger)row }; return [self indexPathWithIndexes:ix length:2]; }
+ (instancetype)indexPathForItem:(NSInteger)item inSection:(NSInteger)section { return [self indexPathForRow:item inSection:section]; }
- (NSInteger)section { return (NSInteger)[self indexAtPosition:0]; }
- (NSInteger)row { return (NSInteger)[self indexAtPosition:1]; }
- (NSInteger)item { return (NSInteger)[self indexAtPosition:1]; }
@end

/* ================= content configurations ================= */
@implementation UIListContentTextProperties
- (void)setAlignment:(UIListContentTextAlignment)a {
    /* NSTextAlignment's natural / justified from older binaries; anything else that is not one of the three: natural */
    _alignment = a == 4 ? UIListContentTextAlignmentNatural : a == 3 ? UIListContentTextAlignmentJustified
        : (a >= UIListContentTextAlignmentNatural && a <= UIListContentTextAlignmentJustified) ? a : UIListContentTextAlignmentNatural;
}
- (id)copyWithZone:(NSZone *)z { UIListContentTextProperties *c = [[self class] new]; c.font = _font; c.color = _color; c.alignment = _alignment; c.numberOfLines = _numberOfLines; isim_ui_copy_extras(self, c); return c; }
@end
@implementation UIListContentImageProperties
- (id)copyWithZone:(NSZone *)z { UIListContentImageProperties *c = [[self class] new]; c.tintColor = _tintColor; c.reservedLayoutSize = _reservedLayoutSize; c.maximumSize = _maximumSize; c.cornerRadius = _cornerRadius; isim_ui_copy_extras(self, c); return c; }
@end
@interface UIListContentConfiguration ()
@property (nonatomic) int _isim_kind;     /* 0 cell, 1 subtitle, 2 value, 3 header, 4 footer */
@end
@implementation UIListContentConfiguration {
    UIListContentTextProperties *_tp, *_sp; UIListContentImageProperties *_ip;
}
+ (instancetype)_kind:(int)k {
    UIListContentConfiguration *c = [self new];
    c->_tp = [UIListContentTextProperties new]; c->_sp = [UIListContentTextProperties new]; c->_ip = [UIListContentImageProperties new];
    c._isim_kind = k;
    c->_tp.font = [UIFont systemFontOfSize:17]; c->_tp.color = UIColor.labelColor;
    c->_sp.font = [UIFont systemFontOfSize:k == 2 ? 17 : 15]; c->_sp.color = UIColor.secondaryLabelColor;
    if (k == 3 || k == 4) { c->_tp.font = [UIFont systemFontOfSize:13]; c->_tp.color = UIColor.secondaryLabelColor; c->_tp.numberOfLines = 0; }
    c.prefersSideBySideTextAndSecondaryText = k == 2;
    c.textToSecondaryTextVerticalPadding = 3;
    c.directionalLayoutMargins = k == 3 ? NSDirectionalEdgeInsetsMake(17, 20, 6, 20) : k == 4 ? NSDirectionalEdgeInsetsMake(6, 20, 17, 20) : NSDirectionalEdgeInsetsMake(11, 20, 11, 20);
    return c;
}
+ (instancetype)cellConfiguration { return [self _kind:0]; }
+ (instancetype)subtitleCellConfiguration { return [self _kind:1]; }
+ (instancetype)valueCellConfiguration { return [self _kind:2]; }
+ (instancetype)sidebarCellConfiguration { return [self _kind:0]; }
+ (instancetype)groupedHeaderConfiguration { return [self _kind:3]; }
+ (instancetype)groupedFooterConfiguration { return [self _kind:4]; }
+ (instancetype)plainHeaderConfiguration {
    UIListContentConfiguration *c = [self _kind:3]; c.textProperties.font = [UIFont systemFontOfSize:15 weight:UIFontWeightSemibold]; c.textProperties.color = UIColor.labelColor;
    c.directionalLayoutMargins = NSDirectionalEdgeInsetsMake(6, 20, 6, 20); return c;
}
+ (instancetype)plainFooterConfiguration { return [self _kind:4]; }
+ (instancetype)headerConfiguration { return [self groupedHeaderConfiguration]; }
+ (instancetype)footerConfiguration { return [self groupedFooterConfiguration]; }
- (UIListContentTextProperties *)textProperties { return _tp; }
- (UIListContentTextProperties *)secondaryTextProperties { return _sp; }
- (UIListContentImageProperties *)imageProperties { return _ip; }
- (id)copyWithZone:(NSZone *)z {
    UIListContentConfiguration *c = [[self class] new];
    c->_tp = [_tp copy]; c->_sp = [_sp copy]; c->_ip = [_ip copy]; c._isim_kind = self._isim_kind;
    c.text = self.text; c.secondaryText = self.secondaryText; c.image = self.image;
    c.prefersSideBySideTextAndSecondaryText = self.prefersSideBySideTextAndSecondaryText;
    c.textToSecondaryTextVerticalPadding = self.textToSecondaryTextVerticalPadding; c.directionalLayoutMargins = self.directionalLayoutMargins;
    isim_ui_copy_extras(self, c);
    return c;
}
@end
@implementation UIBackgroundConfiguration
+ (instancetype)listPlainCellConfiguration { UIBackgroundConfiguration *b = [self new]; b.backgroundColor = UIColor.systemBackgroundColor; return b; }
+ (instancetype)listGroupedCellConfiguration { UIBackgroundConfiguration *b = [self new]; b.backgroundColor = UIColor.secondarySystemGroupedBackgroundColor; return b; }
+ (instancetype)clearConfiguration { UIBackgroundConfiguration *b = [self new]; b.backgroundColor = UIColor.clearColor; return b; }
- (id)copyWithZone:(NSZone *)z { UIBackgroundConfiguration *b = [[self class] new]; b.backgroundColor = _backgroundColor; b.cornerRadius = _cornerRadius; isim_ui_copy_extras(self, b); return b; }
@end

/* ================= swipe actions ================= */
@implementation UIContextualAction
+ (instancetype)contextualActionWithStyle:(UIContextualActionStyle)style title:(NSString *)title handler:(UIContextualActionHandler)handler {
    UIContextualAction *a = [self new]; a->_style = style; a.title = title; a->_handler = [handler copy]; return a;
}
@end
@implementation UISwipeActionsConfiguration
+ (instancetype)configurationWithActions:(NSArray *)actions { UISwipeActionsConfiguration *c = [self new]; c->_actions = [actions copy]; c.performsFirstActionWithFullSwipe = YES; return c; }
@end

/* ================= UITableViewCell ================= */
@interface UITableViewCell ()
@property (nonatomic, weak) UITableView *_isim_table;
@property (nonatomic, strong) NSIndexPath *_isim_indexPath;
@property (nonatomic) BOOL _isim_separator;
@property (nonatomic) CGFloat _isim_separatorLeft;
@property (nonatomic) CGFloat _isim_swipe;              /* <0: trailing actions revealed, >0: leading ones */
@property (nonatomic) BOOL _isim_fullSwipe;             /* the configuration's performsFirstActionWithFullSwipe */
@property (nonatomic, strong) NSArray<UIContextualAction *> *_isim_actions;
@property (nonatomic, strong) UIView *_isim_actionsView;
@end
@interface UITableView (IsimCells)
- (void)_isim_cellTapped:(UITableViewCell *)cell;
- (void)_isim_highlight:(UITableViewCell *)cell on:(BOOL)on;
- (NSArray<UIContextualAction *> *)_isim_trailingActionsFor:(UITableViewCell *)cell full:(BOOL *)full;
- (NSArray<UIContextualAction *> *)_isim_leadingActionsFor:(UITableViewCell *)cell full:(BOOL *)full;
- (void)_isim_closeSwipesExcept:(UITableViewCell *)cell;
- (void)_isim_swipeEditing:(UITableViewCell *)cell began:(BOOL)began;
- (void)_isim_editingControlTapped:(UITableViewCell *)cell;
- (void)_isim_accessoryTapped:(UITableViewCell *)cell;
- (UITableViewStyle)style;
@end

@implementation UITableViewCell {
    UITableViewCellStyle _cellStyle; UIView *_content; UILabel *_text, *_detail; UIImageView *_image; BOOL _usedText, _usedDetail, _usedImage;
    UIPanGestureRecognizer *_swipePan; CGFloat _swipeStart; BOOL _swipeTracking, _swipeLeading; UIControl *_accessoryButton;
    BOOL _isimNeedsConfig;
}
/* configuration updates (iOS 14): -updateConfigurationUsingState: (UIConfigurationState.m) before the next layout */
- (void)setNeedsUpdateConfiguration { _isimNeedsConfig = YES; [self setNeedsLayout]; }
- (instancetype)initWithStyle:(UITableViewCellStyle)style reuseIdentifier:(NSString *)rid {
    if ((self = [super initWithFrame:CGRectMake(0, 0, 320, 44)])) {
        _cellStyle = style; _reuseIdentifier = [rid copy];
        _content = [[UIView alloc] initWithFrame:self.bounds];
        [self addSubview:_content];
        _selectionStyle = UITableViewCellSelectionStyleDefault;
        _separatorInset = UIEdgeInsetsMake(0, 20, 0, 0);
        _automaticallyUpdatesContentConfiguration = YES;
        _isimNeedsConfig = YES;                     /* the first update runs before the cell first shows */
        self.backgroundColor = nil;
        _swipePan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(_isim_swiped:)];
        [_swipePan _isim_setExclusive:YES];         /* a row swipe locks out the table's vertical scroll */
        [self addGestureRecognizer:_swipePan];
    }
    return self;
}
- (instancetype)initWithFrame:(CGRect)f { return [self initWithStyle:UITableViewCellStyleDefault reuseIdentifier:nil]; }
- (instancetype)initWithCoder:(NSCoder *)c { return isim_ib_init_with_coder(self, c); }   /* UIStoryboard.m */
- (UIView *)contentView { return _content; }
- (UILabel *)textLabel {
    if (!_text) { _text = [UILabel new]; _text.font = [UIFont systemFontOfSize:17]; _text.numberOfLines = 1; [_content addSubview:_text]; }
    _usedText = YES; return _text;
}
- (UILabel *)detailTextLabel {
    if (_cellStyle == UITableViewCellStyleDefault) return nil;
    if (!_detail) {
        _detail = [UILabel new]; _detail.textColor = UIColor.secondaryLabelColor;
        _detail.font = [UIFont systemFontOfSize:_cellStyle == UITableViewCellStyleSubtitle ? 15 : 17];
        [_content addSubview:_detail];
    }
    _usedDetail = YES; return _detail;
}
- (UIImageView *)imageView {
    if (!_image) { _image = [UIImageView new]; _image.contentMode = UIViewContentModeScaleAspectFit; [_content addSubview:_image]; }
    _usedImage = YES; return _image;
}
- (UIListContentConfiguration *)defaultContentConfiguration {
    switch (_cellStyle) {
    case UITableViewCellStyleSubtitle: return [UIListContentConfiguration subtitleCellConfiguration];
    case UITableViewCellStyleValue1: case UITableViewCellStyleValue2: return [UIListContentConfiguration valueCellConfiguration];
    default: return [UIListContentConfiguration cellConfiguration];
    }
}
- (void)setContentConfiguration:(id<UIContentConfiguration>)c {
    extern UIView *isim_ui_install_content_configuration(UIView *contentView, id cfg);      /* UICollectionView.m */
    /* The style label can be measured before the next layout. Setting text also clears attributedText. */
    if (_detail && [(id)_contentConfiguration isKindOfClass:UIListContentConfiguration.class] && ![(id)c isKindOfClass:UIListContentConfiguration.class]) {
        _detail.text = nil;
        _detail.hidden = YES;
    }
    _contentConfiguration = [(id)c copy];
    isim_ui_install_content_configuration(self.contentView, _contentConfiguration);
    [self setNeedsLayout]; isim_ui_set_needs_display();
}
- (void)_isim_stateChanged {                          /* a Swift content configuration's updated(for:) */
    extern id isim_ui_content_configuration_for_state(id cfg, UIView *cell, BOOL selected, BOOL highlighted, BOOL editing, BOOL swiped, BOOL expanded);
    extern UIView *isim_ui_install_content_configuration(UIView *contentView, id cfg);
    [self setNeedsUpdateConfiguration];
    if (!_contentConfiguration) return;
    id next = isim_ui_content_configuration_for_state(_contentConfiguration, self, _selected, _highlighted, _editing, self._isim_swipe != 0, NO);
    if (next != _contentConfiguration) { _contentConfiguration = next; isim_ui_install_content_configuration(self.contentView, next); }
}
- (void)prepareForReuse { self._isim_swipe = 0; [self._isim_actionsView removeFromSuperview]; self._isim_actionsView = nil; self.highlighted = NO; self.selected = NO; [self setNeedsUpdateConfiguration]; }
- (void)setSelected:(BOOL)s { [self setSelected:s animated:NO]; }
- (void)setSelected:(BOOL)s animated:(BOOL)a { BOOL changed = _selected != s; _selected = s; isim_ui_set_needs_display(); if (changed) [self _isim_stateChanged]; }
- (void)setHighlighted:(BOOL)h { [self setHighlighted:h animated:NO]; }
- (void)setHighlighted:(BOOL)h animated:(BOOL)a { BOOL changed = _highlighted != h; _highlighted = h; isim_ui_set_needs_display(); if (changed) [self _isim_stateChanged]; }
- (void)setEditing:(BOOL)e { [self setEditing:e animated:NO]; }
/* the edit control and delete confirmation states (willTransitionToState: / didTransitionToState:) */
- (UITableViewCellStateMask)_isim_stateMask { return (_editing ? UITableViewCellStateShowingEditControlMask : 0) | (self._isim_swipe < 0 ? UITableViewCellStateShowingDeleteConfirmationMask : 0); }
- (void)_isim_changeState:(void (NS_NOESCAPE ^)(void))change {
    UITableViewCellStateMask was = [self _isim_stateMask];
    change();
    UITableViewCellStateMask now = (_editing ? UITableViewCellStateShowingEditControlMask : 0) | (self._isim_swipe < 0 ? UITableViewCellStateShowingDeleteConfirmationMask : 0);
    if (now == was) return;
    [self willTransitionToState:now];
    dispatch_async(dispatch_get_main_queue(), ^{ [self didTransitionToState:now]; });
}
- (void)setEditing:(BOOL)e animated:(BOOL)a {
    [self _isim_changeState:^{ self->_editing = e; }];
    if (a && self.window) [UIView animateWithDuration:0.3 animations:^{ [self setNeedsLayout]; [self layoutIfNeeded]; }];
    else [self setNeedsLayout];
}
- (void)setAccessoryType:(UITableViewCellAccessoryType)t { _accessoryType = t; [self setNeedsLayout]; isim_ui_set_needs_display(); }
- (void)setAccessoryView:(UIView *)v { [_accessoryView removeFromSuperview]; _accessoryView = v; if (v) [self addSubview:v]; [self setNeedsLayout]; }

- (CGFloat)_margin { return self.bounds.size.width > 400 && [self._isim_table style] == UITableViewStylePlain ? 20 : ([self._isim_table style] == UITableViewStyleInsetGrouped ? 16 : 20); }
/* the accessory view shown: the editing one while editing (when there is one) */
- (UIView *)_isim_shownAccessoryView { UIView *e = self.editingAccessoryView; return _editing && e ? e : _accessoryView; }
- (CGFloat)_accessoryWidth {
    UIView *shown = [self _isim_shownAccessoryView];
    if (shown) return shown.bounds.size.width + 12;
    switch (_editing ? _editingAccessoryType : _accessoryType) {
    case UITableViewCellAccessoryDisclosureIndicator: return 22;
    case UITableViewCellAccessoryCheckmark: return 26;
    case UITableViewCellAccessoryDetailButton: return 30;
    case UITableViewCellAccessoryDetailDisclosureButton: return 52;
    default: return 0;
    }
}
- (CGFloat)_editInset { return _editing && self.shouldIndentWhileEditing && [self._isim_table respondsToSelector:@selector(style)] ? 38 : 0; }
/* the content configuration (or the cell style's labels) laid out in contentView; returns the needed height */
- (CGFloat)_layoutContentForWidth:(CGFloat)W apply:(BOOL)apply {
    UIListContentConfiguration *cfg = [(id)_contentConfiguration isKindOfClass:[UIListContentConfiguration class]] ? (UIListContentConfiguration *)_contentConfiguration : nil;
    if (_contentConfiguration && !cfg) {                  /* a custom configuration's content view: its fitting height */
        CGSize fit = [self.contentView systemLayoutSizeFittingSize:CGSizeMake(W, 0) withHorizontalFittingPriority:UILayoutPriorityRequired verticalFittingPriority:UILayoutPriorityFittingSizeLevel];
        return fmax(44, ceil(fit.height));
    }
    NSString *text = cfg ? [cfg _isim_shownText] : (_usedText ? _text.text : nil), *detail = cfg ? [cfg _isim_shownSecondaryText] : (_usedDetail ? _detail.text : nil);
    UIImage *img = cfg ? cfg.image : (_usedImage ? _image.image : nil);
    UIFont *tf = cfg ? cfg.textProperties.font : (_text.font ?: [UIFont systemFontOfSize:17]);
    UIFont *df = cfg ? cfg.secondaryTextProperties.font : (_detail.font ?: [UIFont systemFontOfSize:15]);
    BOOL side = cfg ? cfg.prefersSideBySideTextAndSecondaryText : (_cellStyle == UITableViewCellStyleValue1 || _cellStyle == UITableViewCellStyleValue2);
    CGFloat m = [self _margin], x = m, right = W - m;
    CGFloat imgW = 0;
    if (img) { CGSize is = img.size; CGFloat k = fmin(1, 29 / fmax(1, fmax(is.width, is.height))); if (img.isSymbolImage) k = 22 / fmax(1, is.height); imgW = fmax(29, is.width * k); }
    if (img) x += imgW + 16;
    NSInteger tl = cfg ? cfg.textProperties.numberOfLines : (_text ? _text.numberOfLines : 1);
    CGFloat avail = fmax(10, right - x);
    CGSize ts = isim_ui_list_measure(cfg ? cfg.attributedText : _text._isim_ownAttributedText, text, tf, side && detail.length ? avail * 0.6 : avail, tl);
    CGSize ds = isim_ui_list_measure(cfg ? cfg.secondaryAttributedText : _detail._isim_ownAttributedText, detail, df, side ? fmax(10, avail - ts.width - (cfg ? cfg.textToSecondaryTextHorizontalPadding : 8)) : avail, side ? 1 : 0);
    CGFloat h = side || !detail.length ? fmax(ts.height, ds.height) : ts.height + (detail.length ? (cfg ? cfg.textToSecondaryTextVerticalPadding : 3) + ds.height : 0);
    CGFloat height = fmax(44, h + 22);
    if (apply) {
        CGFloat H = self.contentView.bounds.size.height, y = (H - h) / 2;
        UILabel *tl2 = text.length || _usedText ? self.textLabel : nil;
        tl2.numberOfLines = tl;                        /* (without a configuration the label has its text and font already) */
        if (cfg) { tl2.textAlignment = isim_ui_list_alignment(cfg.textProperties.alignment); isim_ui_list_label(tl2, cfg.attributedText, text, cfg.textProperties); }
        else if (!tl2.textColor) tl2.textColor = UIColor.labelColor;
        tl2.frame = CGRectMake(x, side ? (H - ts.height) / 2 : y, ts.width, ts.height);
        /* A configuration can create the subtitle without going through detailTextLabel.
           Update that label even when the next row has no subtitle. */
        if (detail.length || _detail) {
            if (!_detail) { _detail = [UILabel new]; [_content addSubview:_detail]; }
            UILabel *dl = _detail;
            dl.numberOfLines = side ? 1 : 0;
            if (cfg) isim_ui_list_label(dl, cfg.secondaryAttributedText, detail, cfg.secondaryTextProperties);
            dl.frame = side ? CGRectMake(right - ds.width, (H - ds.height) / 2, ds.width, ds.height)
                            : CGRectMake(x, y + ts.height + (cfg ? cfg.textToSecondaryTextVerticalPadding : 3), ds.width, ds.height);
            dl.hidden = !detail.length;
        }
        if (img || _usedImage) {
            UIImageView *iv = self.imageView; iv.image = img;
            if (cfg.imageProperties.tintColor || cfg.imageProperties.tintColorTransformer) iv.tintColor = [cfg.imageProperties resolvedTintColorForTintColor:self.tintColor];
            CGSize is = img.size; CGFloat k = img.isSymbolImage ? 22 / fmax(1, is.height) : fmin(1, 29 / fmax(1, fmax(is.width, is.height)));
            iv.frame = CGRectMake(m + (imgW - is.width * k) / 2, (H - is.height * k) / 2, is.width * k, is.height * k);
            iv.hidden = !img;
        }
    }
    self._isim_separatorLeft = img ? x : m;
    return height;
}
- (CGSize)sizeThatFits:(CGSize)s {
    CGFloat W = s.width > 0 ? s.width : 320;
    if (_contentConfiguration || (!_content.subviews.count) || [self _usesStyleLabelsOnly]) return CGSizeMake(W, [self _layoutContentForWidth:W - [self _accessoryWidth] - [self _editInset] apply:NO]);
    /* custom content: Auto Layout in contentView */
    CGSize fit = [_content systemLayoutSizeFittingSize:CGSizeMake(W - [self _accessoryWidth] - [self _editInset], 0) withHorizontalFittingPriority:UILayoutPriorityRequired verticalFittingPriority:UILayoutPriorityFittingSizeLevel];
    return CGSizeMake(W, fmax(44, ceil(fit.height)));
}
- (BOOL)_usesStyleLabelsOnly {
    for (UIView *v in _content.subviews) if (v != _text && v != _detail && v != _image) return NO;
    return YES;
}
- (void)layoutSubviews {
    if (_isimNeedsConfig) { _isimNeedsConfig = NO; [self _isim_runConfigurationUpdate]; }
    [super layoutSubviews];
    CGRect b = self.bounds;
    CGFloat acc = [self _accessoryWidth], ed = [self _editInset];
    _content.frame = CGRectMake(ed + self._isim_swipe, 0, b.size.width - acc - ed, b.size.height);
    if (_contentConfiguration || [self _usesStyleLabelsOnly]) [self _layoutContentForWidth:_content.bounds.size.width apply:YES];
    else self._isim_separatorLeft = [self _margin];
    UIView *shownAcc = [self _isim_shownAccessoryView], *editAcc = self.editingAccessoryView;
    if (editAcc && editAcc.superview != self && shownAcc == editAcc) [self addSubview:editAcc];
    if (editAcc) editAcc.hidden = shownAcc != editAcc;
    _accessoryView.hidden = shownAcc != _accessoryView;
    if (shownAcc) {
        CGSize s = shownAcc.bounds.size;
        shownAcc.frame = CGRectMake(b.size.width - [self _margin] - s.width + self._isim_swipe, (b.size.height - s.height) / 2, s.width, s.height);
    }
    UITableViewCellAccessoryType at = _editing ? _editingAccessoryType : _accessoryType;
    BOOL detailButton = at == UITableViewCellAccessoryDetailButton || at == UITableViewCellAccessoryDetailDisclosureButton;
    if (detailButton && !_accessoryButton) {
        _accessoryButton = [UIControl new];
        [_accessoryButton addTarget:self action:@selector(_isim_accessory) forControlEvents:UIControlEventTouchUpInside];
        [self addSubview:_accessoryButton];
    }
    _accessoryButton.hidden = !detailButton;
    _accessoryButton.frame = CGRectMake(b.size.width - [self _margin] - acc + 4 + self._isim_swipe, 0, 30, b.size.height);
    if ([self _isim_isRTL]) {                          /* right to left: content from the right, accessories on the left */
        BOOL styled = _contentConfiguration || [self _usesStyleLabelsOnly];
        _content.frame = isim_ui_mirror_rect(_content.frame, b.size.width);
        if (styled) for (UIView *v in _content.subviews) v.frame = isim_ui_mirror_rect(v.frame, _content.bounds.size.width);
        if (shownAcc) shownAcc.frame = isim_ui_mirror_rect(shownAcc.frame, b.size.width);
        _accessoryButton.frame = isim_ui_mirror_rect(_accessoryButton.frame, b.size.width);
    }
    [self bringSubviewToFront:self._isim_actionsView];
}
- (void)_isim_accessory { [self._isim_table _isim_accessoryTapped:self]; }

- (void)_isim_drawContent {
    CGSize s = self.bounds.size;
    UIColor *def = [self._isim_table style] == UITableViewStylePlain ? UIColor.systemBackgroundColor : UIColor.secondarySystemGroupedBackgroundColor;
    if (_backgroundConfiguration && !self.backgroundColor) isim_ui_draw_background_configuration(_backgroundConfiguration, self, def);
    else { UIColor *bg = self.backgroundColor ?: def; double c[4]; isim_ui_rgba(bg, c); if (c[3] > 0 && !self.backgroundColor) isim_gfx_fill_rounded(0, 0, s.width, s.height, 0, c); }
    if ((_highlighted || _selected) && _selectionStyle != UITableViewCellSelectionStyleNone) {
        double h[4]; isim_ui_rgba(UIColor.systemGray4Color, h); isim_gfx_fill_rounded(self._isim_swipe, 0, s.width, s.height, 0, h);
    }
}
- (void)_isim_drawOverlay {
    CGSize s = self.bounds.size; double off = self._isim_swipe;
    UITableViewCellAccessoryType at = _editing ? _editingAccessoryType : _accessoryType;
    CGFloat m = [self _margin];
    BOOL rtl = [self _isim_isRTL];
    #define MX(r) (rtl ? isim_ui_mirror_rect((r), s.width) : (r))         /* right to left: drawn mirrored */
    if (![self _isim_shownAccessoryView] && at != UITableViewCellAccessoryNone) {
        if (at == UITableViewCellAccessoryDisclosureIndicator || at == UITableViewCellAccessoryDetailDisclosureButton) {
            UIImage *chev = [UIImage systemImageNamed:@"chevron.right"]; CGSize i = chev.size; double k = 13 / fmax(1, i.height);
            CGRect at = CGRectMake(s.width - m - i.width * k + off, (s.height - 13) / 2, i.width * k, 13);
            if (isim_ui_glass()) {                         /* iOS 26: a small semibold symbol 5/3 pt inside the margin, on whole pixels */
                chev = [UIImage systemImageNamed:@"chevron.right" withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:17 weight:UIImageSymbolWeightSemibold scale:UIImageSymbolScaleSmall]];
                i = chev.size; CGFloat u = isim_ui_device()->scale; at = CGRectMake(s.width - m - 5 / 3. - i.width + off, ceil((s.height - i.height) / 2 * u - .51) / u, i.width, i.height);
            }
            if (rtl) chev = [chev imageWithHorizontallyFlippedOrientation];
            [chev _isim_drawInRect:MX(at) tint:UIColor.tertiaryLabelColor alpha:1];
        }
        if (at == UITableViewCellAccessoryCheckmark) {
            UIImage *ck = [UIImage systemImageNamed:@"checkmark"]; CGSize i = ck.size; double k = 15 / fmax(1, i.height);
            [ck _isim_drawInRect:MX(CGRectMake(s.width - m - i.width * k + off, (s.height - 15) / 2, i.width * k, 15)) tint:self.tintColor ?: UIColor.systemBlueColor alpha:1];
        }
        if (at == UITableViewCellAccessoryDetailButton || at == UITableViewCellAccessoryDetailDisclosureButton) {
            UIImage *info = [UIImage systemImageNamed:@"info.circle"]; double x = s.width - m - (at == UITableViewCellAccessoryDetailButton ? 22 : 44) + off;
            [info _isim_drawInRect:MX(CGRectMake(x, (s.height - 22) / 2, 22, 22)) tint:self.tintColor ?: UIColor.systemBlueColor alpha:1];
        }
    }
    if (_editing) {                                    /* delete control */
        UIImage *minus = [UIImage systemImageNamed:@"minus.circle.fill"];
        [minus _isim_drawInRect:MX(CGRectMake(m - 4 + off, (s.height - 22) / 2, 22, 22)) tint:UIColor.systemRedColor alpha:1];
        if (_showsReorderControl) {
            UIImage *grip = [UIImage systemImageNamed:@"line.3.horizontal"];
            [grip _isim_drawInRect:MX(CGRectMake(s.width - m - 20 + off, (s.height - 14) / 2, 20, 14)) tint:UIColor.tertiaryLabelColor alpha:1];
        }
    }
    if (self._isim_separator) {
        double sep[4]; isim_ui_rgba(self._isim_table.separatorColor ?: UIColor.separatorColor, sep);
        UITableView *tv = self._isim_table;
        CGFloat left = (tv && tv.separatorInsetReference == UITableViewSeparatorInsetFromCellEdges ? tv.separatorInset.left : self._isim_separatorLeft) + [self _editInset];
        CGRect line = MX(CGRectMake(left, s.height - 1.0 / 3, s.width - left, 1.0 / 3));
        isim_gfx_fill_rounded(line.origin.x, line.origin.y, line.size.width, line.size.height, 0, sep);
    }
    #undef MX
}
/* touches: highlight, then select on touch up (a scroll pan cancels them) */
- (void)touchesBegan:(NSSet *)t withEvent:(UIEvent *)e {
    CGPoint p = [t.anyObject locationInView:self];
    CGFloat cx = [self _isim_isRTL] ? self.bounds.size.width - p.x : p.x;      /* the delete control is on the leading side */
    if (_editing && cx < [self _margin] + 30) { [self._isim_table _isim_editingControlTapped:self]; return; }
    if (self._isim_swipe != 0) { _swipeTracking = NO; [self _isim_closeSwipe]; return; }
    [self._isim_table _isim_closeSwipesExcept:self];
    [self._isim_table _isim_highlight:self on:YES];
}
- (void)touchesMoved:(NSSet *)t withEvent:(UIEvent *)e {}
- (void)touchesEnded:(NSSet *)t withEvent:(UIEvent *)e {
    if (!self.highlighted) return;
    [self._isim_table _isim_highlight:self on:NO];
    if (CGRectContainsPoint(self.bounds, [t.anyObject locationInView:self])) [self._isim_table _isim_cellTapped:self];
}
- (void)touchesCancelled:(NSSet *)t withEvent:(UIEvent *)e { [self._isim_table _isim_highlight:self on:NO]; }

/* ---- swipe actions ---- */
- (BOOL)gestureRecognizerShouldBegin:(UIGestureRecognizer *)g {
    if (g != _swipePan) return [super gestureRecognizerShouldBegin:g];
    CGPoint tr = [_swipePan translationInView:self];
    if (fabs(tr.x) < fabs(tr.y) * 1.2) return NO;                   /* vertical: the table scrolls */
    if (self._isim_swipe != 0) return YES;                           /* open: the swipe closes it (or opens it further) */
    _swipeLeading = tr.x > 0;                                        /* the side to open (the translation restarts at Began) */
    BOOL full = NO;
    if (tr.x > 0) return [self._isim_table _isim_leadingActionsFor:self full:&full].count > 0;   /* none: back swipe etc. */
    return [self._isim_table _isim_trailingActionsFor:self full:&full].count > 0;
}
- (void)_isim_swiped:(UIPanGestureRecognizer *)g {
    CGPoint tr = [g translationInView:self];
    if (g.state == UIGestureRecognizerStateBegan) {
        BOOL full = NO;
        if (self._isim_swipe != 0) _swipeLeading = self._isim_swipe > 0;
        NSArray *actions = _swipeLeading ? [self._isim_table _isim_leadingActionsFor:self full:&full] : [self._isim_table _isim_trailingActionsFor:self full:&full];
        _swipeTracking = actions.count > 0;
        if (!_swipeTracking) return;
        self._isim_actions = actions; self._isim_fullSwipe = full; _swipeStart = self._isim_swipe;
        if (_swipeStart == 0) [self._isim_table _isim_swipeEditing:self began:YES];
        [self._isim_table _isim_highlight:self on:NO];
        [self _isim_buildActionsView];
    }
    if (!_swipeTracking) return;
    CGFloat W = self.bounds.size.width, open = [self _isim_actionsWidth];
    CGFloat sign = _swipeLeading ? 1 : -1;                           /* leading actions open to the right */
    CGFloat x = _swipeLeading ? fmax(0, _swipeStart + tr.x) : fmin(0, _swipeStart + tr.x);
    if (g.state == UIGestureRecognizerStateChanged || g.state == UIGestureRecognizerStateBegan) { [UIView performWithoutAnimation:^{ [self _isim_setSwipe:x]; }]; return; }
    _swipeTracking = NO;
    UIContextualAction *first = self._isim_actions.firstObject;
    BOOL fullSwipe = sign * x > W * 0.6 && first && self._isim_fullSwipe;
    if (fullSwipe) { [self _isim_perform:first]; return; }
    BOOL stayOpen = sign * x > open / 2 || sign * [g velocityInView:self].x > 500;
    [UIView animateWithDuration:0.3 delay:0 usingSpringWithDamping:1 initialSpringVelocity:0 options:0 animations:^{ [self _isim_setSwipe:stayOpen ? sign * open : 0]; } completion:^(BOOL f) {
        if (!stayOpen) { [self._isim_actionsView removeFromSuperview]; self._isim_actionsView = nil; [self._isim_table _isim_swipeEditing:self began:NO]; }
    }];
}
- (CGFloat)_isim_actionsWidth { CGFloat w = 0; for (UIContextualAction *a in self._isim_actions) w += [self _isim_widthFor:a]; return w; }
- (CGFloat)_isim_widthFor:(UIContextualAction *)a { return fmax(74, isim_ui_measure(a.title ?: @"", [UIFont systemFontOfSize:15], 300, 1).width + 30); }
- (void)_isim_buildActionsView {
    [self._isim_actionsView removeFromSuperview];
    UIView *v = [[UIView alloc] initWithFrame:CGRectZero];
    v.clipsToBounds = YES;
    for (UIContextualAction *a in self._isim_actions) {
        UIButton *b = [UIButton buttonWithType:UIButtonTypeCustom];
        [b setTitle:a.title forState:UIControlStateNormal];
        [b setTitleColor:UIColor.whiteColor forState:UIControlStateNormal];
        b.titleLabel.font = [UIFont systemFontOfSize:15];
        if (a.image && !a.title.length) [b setImage:a.image forState:UIControlStateNormal];
        b.backgroundColor = a.backgroundColor ?: (a.style == UIContextualActionStyleDestructive ? UIColor.systemRedColor : UIColor.systemGrayColor);
        b.accessibilityIdentifier = [@"swipe-" stringByAppendingString:a.title ?: @"action"];
        __weak UITableViewCell *ws = self; __weak UIContextualAction *wa = a;
        [b addAction:[UIAction actionWithHandler:^(UIAction *x) { [ws _isim_perform:wa]; }] forControlEvents:UIControlEventTouchUpInside];
        [v addSubview:b];
    }
    self._isim_actionsView = v;
    [self addSubview:v];
}
- (void)_isim_setSwipe:(CGFloat)x {
    [self _isim_changeState:^{ self._isim_swipe = x; }];
    CGRect b = self.bounds; CGFloat w = fabs(x); BOOL leading = x > 0;
    self._isim_actionsView.frame = leading ? CGRectMake(0, 0, w, b.size.height) : CGRectMake(b.size.width - w, 0, w, b.size.height);
    CGFloat total = [self _isim_actionsWidth], left = w;       /* the first action sits at the edge the row moved away from */
    for (NSUInteger i = 0; i < self._isim_actions.count; i++) {
        UIView *bt = self._isim_actionsView.subviews[i];
        CGFloat aw = total > 0 ? [self _isim_widthFor:self._isim_actions[i]] * (w / total) : 0;
        if (i + 1 == self._isim_actions.count) aw = left;
        bt.frame = leading ? CGRectMake(w - left, 0, aw, b.size.height) : CGRectMake(left - aw, 0, aw, b.size.height);
        left -= aw;
    }
    [self setNeedsLayout]; [self layoutIfNeeded];
    isim_ui_set_needs_display();
}
- (void)_isim_closeSwipe {
    if (self._isim_swipe == 0) return;
    [UIView animateWithDuration:0.3 delay:0 usingSpringWithDamping:1 initialSpringVelocity:0 options:0 animations:^{ [self _isim_setSwipe:0]; }
                     completion:^(BOOL f) { [self._isim_actionsView removeFromSuperview]; self._isim_actionsView = nil; [self._isim_table _isim_swipeEditing:self began:NO]; }];
}
- (void)_isim_perform:(UIContextualAction *)a {
    if (!a) return;
    __weak UITableViewCell *ws = self;
    a.handler(a, self._isim_actionsView ?: self, ^(BOOL performed) { [ws _isim_closeSwipe]; });
}
@end

/* ================= header / footer views ================= */
@interface UITableViewHeaderFooterView ()
@property (nonatomic) int _isim_kind;                  /* bit 0: inset grouped, bit 1: footer */
@end
@implementation UITableViewHeaderFooterView { UIView *_content; UILabel *_label, *_detail; BOOL _isimNeedsConfig; }
- (void)setNeedsUpdateConfiguration { _isimNeedsConfig = YES; [self setNeedsLayout]; }
- (void)didMoveToWindow { [super didMoveToWindow]; if (self.window) [self setNeedsUpdateConfiguration]; }
- (instancetype)initWithReuseIdentifier:(NSString *)rid {
    if ((self = [super initWithFrame:CGRectZero])) { _reuseIdentifier = [rid copy]; _content = [[UIView alloc] initWithFrame:CGRectZero]; [self addSubview:_content]; }
    return self;
}
- (instancetype)initWithFrame:(CGRect)f { return [self initWithReuseIdentifier:nil]; }
- (instancetype)initWithCoder:(NSCoder *)c { return isim_ib_init_with_coder(self, c); }   /* UIStoryboard.m */
- (UIView *)contentView { return _content; }
- (UILabel *)textLabel { if (!_label) { _label = [UILabel new]; _label.font = [UIFont systemFontOfSize:13]; _label.textColor = UIColor.secondaryLabelColor; _label.numberOfLines = 0; [_content addSubview:_label]; } return _label; }
- (UILabel *)detailTextLabel {
    if (!_detail) { _detail = [UILabel new]; _detail.font = [UIFont systemFontOfSize:12]; _detail.textColor = UIColor.secondaryLabelColor; _detail.numberOfLines = 0; [_content addSubview:_detail]; }
    return _detail;
}
- (UIListContentConfiguration *)defaultContentConfiguration { return [UIListContentConfiguration groupedHeaderConfiguration]; }
- (void)setContentConfiguration:(id<UIContentConfiguration>)c { _contentConfiguration = [(id)c copy]; [self setNeedsLayout]; }
- (void)prepareForReuse {}
- (void)layoutSubviews {
    if (_isimNeedsConfig) { _isimNeedsConfig = NO; [self _isim_runConfigurationUpdate]; }
    [super layoutSubviews];
    _content.frame = self.bounds;
    UIListContentConfiguration *cfg = [(id)_contentConfiguration isKindOfClass:[UIListContentConfiguration class]] ? (UIListContentConfiguration *)_contentConfiguration : nil;
    if (cfg) { self.textLabel.text = cfg.text; self.textLabel.font = cfg.textProperties.font; self.textLabel.textColor = cfg.textProperties.color; }
    if (_label) {
        BOOL inset = self._isim_kind & 1, footer = self._isim_kind & 2;
        CGFloat m = inset ? 16 + 20 : 20;
        CGFloat w = self.bounds.size.width - 2 * m;
        CGSize s = isim_ui_measure(_label.text ?: @"", _label.font, w, 0);
        CGSize d = _detail.text.length ? isim_ui_measure(_detail.text, _detail.font, w, 0) : CGSizeZero;
        CGFloat gap = d.height > 0 ? 2 : 0;
        CGFloat y = footer ? 7 : self.bounds.size.height - s.height - gap - d.height - 7;
        _label.frame = CGRectMake(m, y, w, s.height);
        _detail.frame = CGRectMake(m, y + s.height + gap, w, d.height);
    }
}
@end

/* ================= section index ================= */
NSString *const UITableViewIndexSearch = @"{search}";
@interface _IsimTableIndexView : UIView
@property (nonatomic, weak) UITableView *table;
@property (nonatomic, copy) NSArray<NSString *> *titles;
@property (nonatomic, strong) UIColor *color, *trackingColor, *idleColor;
@end
@interface UITableView (IsimIndex)
- (void)_isim_indexSelected:(NSInteger)i title:(NSString *)t;
@end
@implementation _IsimTableIndexView { NSMutableArray<UIView *> *_items; }
- (void)setTitles:(NSArray<NSString *> *)titles {
    if ([titles isEqualToArray:_titles]) return;
    _titles = [titles copy];
    for (UIView *v in _items) [v removeFromSuperview];
    _items = [NSMutableArray array];
    for (NSString *t in _titles) {
        UIView *item;
        if ([t isEqualToString:UITableViewIndexSearch]) {
            UIImageView *iv = [[UIImageView alloc] initWithImage:[UIImage systemImageNamed:@"magnifyingglass"]];
            iv.contentMode = UIViewContentModeScaleAspectFit; item = iv;
        } else {
            UILabel *l = [UILabel new]; l.text = t; l.font = [UIFont systemFontOfSize:11 weight:UIFontWeightSemibold];
            l.textAlignment = NSTextAlignmentCenter; item = l;
        }
        item.userInteractionEnabled = NO;
        item.accessibilityIdentifier = [@"isim-index-" stringByAppendingString:[t isEqualToString:UITableViewIndexSearch] ? @"search" : t];
        [self addSubview:item]; [_items addObject:item];
    }
    [self setNeedsLayout];
}
- (void)layoutSubviews {
    [super layoutSubviews];
    CGSize b = self.bounds.size; CGFloat lh = 14, total = lh * _items.count, y = fmax(0, (b.height - total) / 2);
    UIColor *c = _color ?: self.tintColor ?: UIColor.systemBlueColor;
    for (UIView *v in _items) {
        v.frame = [v isKindOfClass:[UIImageView class]] ? CGRectMake((b.width - 10) / 2, y + 2, 10, 10) : CGRectMake(0, y, b.width, lh);
        if ([v isKindOfClass:[UILabel class]]) ((UILabel *)v).textColor = c; else v.tintColor = c;
        y += lh;
    }
}
- (NSInteger)_indexAt:(CGFloat)y {
    if (!_items.count) return -1;
    CGFloat lh = 14, top = fmax(0, (self.bounds.size.height - lh * _items.count) / 2);
    return MIN((NSInteger)_items.count - 1, MAX(0, (NSInteger)floor((y - top) / lh)));
}
- (void)_track:(NSSet *)t {
    NSInteger i = [self _indexAt:[t.anyObject locationInView:self].y];
    if (i >= 0) [_table _isim_indexSelected:i title:_titles[i]];
}
- (void)touchesBegan:(NSSet *)t withEvent:(UIEvent *)e { self.backgroundColor = _trackingColor ?: _idleColor; [self _track:t]; }
- (void)touchesMoved:(NSSet *)t withEvent:(UIEvent *)e { [self _track:t]; }
- (void)touchesEnded:(NSSet *)t withEvent:(UIEvent *)e { self.backgroundColor = _idleColor; }
- (void)touchesCancelled:(NSSet *)t withEvent:(UIEvent *)e { self.backgroundColor = _idleColor; }
@end

/* ================= UITableView ================= */
enum { TVRowBlock = 64 };
typedef struct {
    NSInteger rows; CGFloat headerH, footerH, top; CGFloat *heights; BOOL *measured;
    CGFloat rowsTop, rowsEnd, rowsH; BOOL indexed;
} tv_section;

/* Store an absolute Y after each full block in the tail of heights. Accumulate
   from both origins in row order: adding the total to rowsTop can round differently. */
static void tv_indexRows(tv_section *sec) {
    CGFloat y = sec->top + sec->headerH;
    if (sec->indexed && sec->rowsTop == y) return;
    sec->rowsTop = y;
    CGFloat total = 0;
    for (NSInteger r = 0; r < sec->rows; r++) {
        CGFloat h = sec->heights[r];
        y += h; total += h;
        if ((r + 1) % TVRowBlock == 0) sec->heights[sec->rows + r / TVRowBlock] = y;
    }
    sec->rowsEnd = y;
    sec->rowsH = total;
    sec->indexed = YES;
}

/* Layout keeps rows touching the overscan edge. Hit tests and prefetch
   exclude rows ending at the edge, even across whole zero-height blocks. */
static NSInteger tv_startRow(tv_section *sec, CGFloat top, BOOL includeTouching, CGFloat *y) {
    tv_indexRows(sec);
    NSInteger lo = 0, hi = sec->rows / TVRowBlock;
    while (lo < hi) {
        NSInteger mid = lo + (hi - lo) / 2;
        CGFloat end = sec->heights[sec->rows + mid];
        if (includeTouching ? end < top : end <= top) lo = mid + 1;
        else hi = mid;
    }
    *y = lo ? sec->heights[sec->rows + lo - 1] : sec->rowsTop;
    return lo * TVRowBlock;
}

@implementation UITableView {
    tv_section *_secs; NSInteger _nsecs; NSUInteger _modelGeneration;
    NSMutableDictionary<NSIndexPath *, UITableViewCell *> *_visible;
    NSMutableDictionary<NSString *, NSMutableArray<UITableViewCell *> *> *_reuse;
    NSMutableDictionary<NSString *, Class> *_cellClasses, *_hfClasses;
    NSMutableDictionary<NSString *, NSMutableArray<UITableViewHeaderFooterView *> *> *_hfReuse;
    NSMutableDictionary<NSNumber *, UIView *> *_headers, *_footers, *_cards;
    NSInteger _scrollSection;
    UIView *_scrollHeader, *_scrollFooter;
    NSMutableSet<NSIndexPath *> *_selected;
    BOOL _loaded, _batching; NSInteger _updateDepth;
    CGFloat _modelWidth; /* _positions may update contentSize before rows are resized. */
    NSMutableArray *_pendingDeletes, *_pendingInserts;
    _IsimTableIndexView *_index; NSArray<NSString *> *_indexTitles; BOOL _indexLoaded;
    NSMutableSet<NSIndexPath *> *_prefetched; CGFloat _lastPrefetchY;
}
- (instancetype)initWithFrame:(CGRect)f style:(UITableViewStyle)style {
    if ((self = [super initWithFrame:f])) {
        _style = style;
        _rowHeight = UITableViewAutomaticDimension; _estimatedRowHeight = 44;
        _sectionHeaderHeight = UITableViewAutomaticDimension; _sectionFooterHeight = UITableViewAutomaticDimension;
        _sectionHeaderTopPadding = style == UITableViewStylePlain ? 0 : 0;
        _visible = [NSMutableDictionary dictionary]; _reuse = [NSMutableDictionary dictionary];
        _cellClasses = [NSMutableDictionary dictionary]; _hfClasses = [NSMutableDictionary dictionary]; _hfReuse = [NSMutableDictionary dictionary];
        _headers = [NSMutableDictionary dictionary]; _footers = [NSMutableDictionary dictionary]; _cards = [NSMutableDictionary dictionary];
        _selected = [NSMutableSet set];
        _allowsSelection = YES; _separatorStyle = UITableViewCellSeparatorStyleSingleLine;
        _separatorInset = UIEdgeInsetsMake(0, 20, 0, 0);
        self.backgroundColor = style == UITableViewStylePlain ? UIColor.systemBackgroundColor : UIColor.systemGroupedBackgroundColor;
        self.alwaysBounceVertical = YES;
        _prefetchingEnabled = YES;
    }
    return self;
}
- (instancetype)initWithFrame:(CGRect)f { return [self initWithFrame:f style:UITableViewStylePlain]; }
- (instancetype)initWithCoder:(NSCoder *)c { return isim_ib_init_with_coder(self, c); }   /* UIStoryboard.m */
- (void)dealloc { [self _freeModel]; }
- (void)_freeModel { for (NSInteger s = 0; s < _nsecs; s++) { free(_secs[s].heights); free(_secs[s].measured); } free(_secs); _secs = NULL; _nsecs = 0; }
- (id<UITableViewDelegate>)delegate { return (id<UITableViewDelegate>)[super delegate]; }
- (void)setDelegate:(id<UITableViewDelegate>)d { [super setDelegate:d]; [self setNeedsLayout]; extern void isim_ui_list_context_menus(UIScrollView *); isim_ui_list_context_menus(self); }
- (void)setDataSource:(id<UITableViewDataSource>)d {
    if (d && _dataSource == d) return;
    _dataSource = d;
    _loaded = NO;
    [self setNeedsLayout];
}
- (BOOL)_grouped { return _style != UITableViewStylePlain; }
- (CGFloat)_inset { return _style == UITableViewStyleInsetGrouped ? (self.bounds.size.width > 400 ? 20 : 16) : 0; }

/* ---- model ---- */
- (CGFloat)_headerHeight:(NSInteger)s {
    NSUInteger generation = _modelGeneration;
    id<UITableViewDelegate> d = self.delegate;
    if ([d respondsToSelector:@selector(tableView:heightForHeaderInSection:)]) { CGFloat h = [d tableView:self heightForHeaderInSection:s]; if (h >= 0) return h; }
    if (!_loaded || generation != _modelGeneration) return 0;
    if (_sectionHeaderHeight >= 0) return _sectionHeaderHeight;
    BOOL hasView = [d respondsToSelector:@selector(tableView:viewForHeaderInSection:)] && [d tableView:self viewForHeaderInSection:s];
    if (!_loaded || generation != _modelGeneration) return 0;
    NSString *t = [_dataSource respondsToSelector:@selector(tableView:titleForHeaderInSection:)] ? [_dataSource tableView:self titleForHeaderInSection:s] : nil;
    if (hasView) return 38;
    if (t.length) return [self _grouped] ? 38 : 28;
    return [self _grouped] ? (s == 0 ? 18 : 18) : 0;
}
- (CGFloat)_footerHeight:(NSInteger)s {
    NSUInteger generation = _modelGeneration;
    id<UITableViewDelegate> d = self.delegate;
    if ([d respondsToSelector:@selector(tableView:heightForFooterInSection:)]) { CGFloat h = [d tableView:self heightForFooterInSection:s]; if (h >= 0) return h; }
    if (!_loaded || generation != _modelGeneration) return 0;
    if (_sectionFooterHeight >= 0) return _sectionFooterHeight;
    NSString *t = [_dataSource respondsToSelector:@selector(tableView:titleForFooterInSection:)] ? [_dataSource tableView:self titleForFooterInSection:s] : nil;
    if (t.length) {
        CGFloat m = 20 + [self _inset];
        return isim_ui_measure(t, [UIFont systemFontOfSize:13], fmax(10, self.bounds.size.width - 2 * m), 0).height + 14 + ([self _grouped] ? 10 : 0);
    }
    return [self _grouped] ? 18 : 0;
}
- (void)_rebuildModel {
    _scrollHeader = _scrollFooter = nil;
    NSUInteger generation = ++_modelGeneration;
    [self _freeModel];
    /* Geometry queries during the initial load can read the partial model.
       A nested reload or invalidation owns all subsequent model writes. */
    _loaded = YES;
    _modelWidth = self.bounds.size.width;
    id<UITableViewDataSource> ds = _dataSource;
    NSInteger sections = !ds ? 0 : [ds respondsToSelector:@selector(numberOfSectionsInTableView:)] ? [ds numberOfSectionsInTableView:self] : 1;
    if (!_loaded || generation != _modelGeneration) goto interrupted;
    _nsecs = sections;
    _secs = calloc((size_t)MAX(_nsecs, 1), sizeof *_secs);
    for (NSInteger s = 0; s < _nsecs; s++) {
        NSInteger n = [ds tableView:self numberOfRowsInSection:s];
        if (!_loaded || generation != _modelGeneration) goto interrupted;
        _secs[s].rows = n;
        _secs[s].heights = calloc((size_t)MAX(n, 1) + (size_t)MAX(n, 0) / TVRowBlock, sizeof(CGFloat));
        _secs[s].measured = calloc((size_t)MAX(n, 1), sizeof(BOOL));
        if (![self _isim_refreshSection:s footer:NO] || ![self _isim_refreshSection:s footer:YES]) goto interrupted;
        for (NSInteger r = 0; r < n; r++) if (![self _setInitialHeight:s row:r]) goto interrupted;
    }
    [self _positions];
    return;
interrupted:
    /* A query that started the build must not see an invalidated prefix. */
    if (generation == _modelGeneration) [self _freeModel];
}
- (BOOL)_setInitialHeight:(NSInteger)s row:(NSInteger)r {
    NSUInteger generation = _modelGeneration;
    id<UITableViewDelegate> d = self.delegate;
    NSIndexPath *ip = [NSIndexPath indexPathForRow:r inSection:s];
    CGFloat h = [d respondsToSelector:@selector(tableView:heightForRowAtIndexPath:)] ? [d tableView:self heightForRowAtIndexPath:ip] : UITableViewAutomaticDimension;
    if (!_loaded || generation != _modelGeneration) return NO;
    h = h >= 0 ? h : _rowHeight;
    BOOL fixed = h >= 0;
    if (!fixed) {
        CGFloat est = [d respondsToSelector:@selector(tableView:estimatedHeightForRowAtIndexPath:)] ? [d tableView:self estimatedHeightForRowAtIndexPath:ip] : _estimatedRowHeight;
        if (!_loaded || generation != _modelGeneration) return NO;
        h = est > 0 ? est : 44;
    }
    /* A delegate may have queried geometry partway through a rebuild. */
    _secs[s].heights[r] = h; _secs[s].measured[r] = fixed; _secs[s].indexed = NO;
    return YES;
}
- (void)_positions {
    CGFloat y = _tableHeaderView ? _tableHeaderView.bounds.size.height : 0;
    for (NSInteger s = 0; s < _nsecs; s++) {
        _secs[s].top = y;
        tv_indexRows(&_secs[s]);
        y = _secs[s].rowsEnd + _secs[s].footerH;
    }
    if (_tableFooterView) y += _tableFooterView.bounds.size.height;
    CGSize cs = CGSizeMake(self.bounds.size.width, y);
    if (!CGSizeEqualToSize(cs, self.contentSize)) self.contentSize = cs;
}
- (CGFloat)_rowY:(NSInteger)s row:(NSInteger)r {
    tv_section *sec = &_secs[s];
    CGFloat y = sec->top + sec->headerH;
    NSInteger block = sec->indexed && sec->rowsTop == y ? r / TVRowBlock : 0;
    if (block) y = sec->heights[sec->rows + block - 1];
    for (NSInteger i = block * TVRowBlock; i < r; i++) y += sec->heights[i];
    return y;
}
- (NSInteger)numberOfSections { if (!_loaded) [self _rebuildModel]; return _nsecs; }
- (NSInteger)numberOfRowsInSection:(NSInteger)s { if (!_loaded) [self _rebuildModel]; return s >= 0 && s < _nsecs ? _secs[s].rows : 0; }
- (CGRect)rectForRowAtIndexPath:(NSIndexPath *)ip {
    if (!_loaded) [self _rebuildModel];
    if (ip.section >= _nsecs || ip.row >= _secs[ip.section].rows) return CGRectZero;
    CGFloat in = [self _inset];
    return CGRectMake(in, [self _rowY:ip.section row:ip.row], self.bounds.size.width - 2 * in, _secs[ip.section].heights[ip.row]);
}
- (CGRect)rectForSection:(NSInteger)s {
    if (!_loaded) [self _rebuildModel];
    if (s >= _nsecs) return CGRectZero;
    CGFloat h = _secs[s].headerH + _secs[s].footerH; for (NSInteger r = 0; r < _secs[s].rows; r++) h += _secs[s].heights[r];
    return CGRectMake(0, _secs[s].top, self.bounds.size.width, h);
}

/* ---- cells ---- */
- (void)registerClass:(Class)c forCellReuseIdentifier:(NSString *)rid { if (c) _cellClasses[rid] = c; else [_cellClasses removeObjectForKey:rid]; }
- (void)registerClass:(Class)c forHeaderFooterViewReuseIdentifier:(NSString *)rid { if (c) _hfClasses[rid] = c; }
- (UITableViewCell *)dequeueReusableCellWithIdentifier:(NSString *)rid {
    NSMutableArray *pool = _reuse[rid];
    UITableViewCell *c = pool.lastObject;
    if (c) { [pool removeLastObject]; [c prepareForReuse]; return c; }
    Class cls = _cellClasses[rid];
    if (!cls) return isim_ib_dequeue_table_cell(self, rid);      /* registered nib / storyboard prototype */
    return [[cls alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:rid];
}
- (UITableViewCell *)dequeueReusableCellWithIdentifier:(NSString *)rid forIndexPath:(NSIndexPath *)ip {
    UITableViewCell *c = [self dequeueReusableCellWithIdentifier:rid];
    if (!c) [NSException raise:NSInternalInconsistencyException format:@"unable to dequeue a cell with identifier %@ - must register a nib or a class for the identifier", rid];
    return c;
}
- (UITableViewHeaderFooterView *)dequeueReusableHeaderFooterViewWithIdentifier:(NSString *)rid {
    NSMutableArray *pool = _hfReuse[rid];
    UITableViewHeaderFooterView *v = pool.lastObject;
    if (v) { [pool removeLastObject]; [v prepareForReuse]; return v; }
    Class cls = _hfClasses[rid];
    return cls ? [[cls alloc] initWithReuseIdentifier:rid] : (UITableViewHeaderFooterView *)isim_ib_dequeue_table_header(self, rid);
}
- (UITableViewCell *)_cellFor:(NSIndexPath *)ip {
    UITableViewCell *c = [_dataSource tableView:self cellForRowAtIndexPath:ip];
    if (!c) [NSException raise:NSInternalInconsistencyException format:@"UITableView dataSource returned a nil cell for row at index path: %@", ip];
    c._isim_table = self; c._isim_indexPath = ip;
    c.selected = [_selected containsObject:ip];
    c.editing = self.editing;
    if (self.editing && [_dataSource respondsToSelector:@selector(tableView:canMoveRowAtIndexPath:)] && [_dataSource respondsToSelector:@selector(tableView:moveRowAtIndexPath:toIndexPath:)])
        c.showsReorderControl = [_dataSource tableView:self canMoveRowAtIndexPath:ip];
    return c;
}
- (void)_recycle:(UITableViewCell *)c at:(NSIndexPath *)ip {
    [c removeFromSuperview];
    if ([self.delegate respondsToSelector:@selector(tableView:didEndDisplayingCell:forRowAtIndexPath:)]) [self.delegate tableView:self didEndDisplayingCell:c forRowAtIndexPath:ip];
    if (c.reuseIdentifier) { NSMutableArray *p = _reuse[c.reuseIdentifier] ?: (_reuse[c.reuseIdentifier] = [NSMutableArray array]); [p addObject:c]; }
}
- (UIView *)_cardFor:(NSInteger)s {
    UIView *card = _cards[@(s)];
    if (!card) { card = [UIView new]; card.userInteractionEnabled = YES; card.layer.cornerRadius = 10; card.layer.cornerCurve = kCACornerCurveContinuous; card.clipsToBounds = YES; _cards[@(s)] = card; }
    return card;
}

/* Height callbacks can invalidate the model or reload it, even at the same address. */
- (BOOL)_isim_refreshSection:(NSInteger)s footer:(BOOL)footer {
    NSUInteger generation = _modelGeneration;
    CGFloat height = footer ? [self _footerHeight:s] : [self _headerHeight:s];
    if (!_loaded || generation != _modelGeneration) return NO;
    if (footer) _secs[s].footerH = height;
    else _secs[s].headerH = height;
    return YES;
}
/* self-sizing rows measure again (new width, edit mode) */
- (BOOL)_invalidateHeights {
    if (!_loaded) return NO;
    NSUInteger generation = _modelGeneration;
    /* Title headers and footers wrap to the width. */
    for (NSInteger s = 0; s < _nsecs; s++) {
        if (![self _isim_refreshSection:s footer:NO] || ![self _isim_refreshSection:s footer:YES]) return NO;
    }
    for (NSInteger s = 0; s < _nsecs; s++) for (NSInteger r = 0; r < _secs[s].rows; r++) {
        BOOL fixed = _secs[s].measured[r] && _rowHeight >= 0;
        /* a height from the delegate stays; UITableViewAutomaticDimension from it self-sizes like no delegate height */
        if (!fixed && [self.delegate respondsToSelector:@selector(tableView:heightForRowAtIndexPath:)])
            fixed = [self.delegate tableView:self heightForRowAtIndexPath:[NSIndexPath indexPathForRow:r inSection:s]] >= 0;
        if (!_loaded || generation != _modelGeneration) return NO;
        if (!fixed) _secs[s].measured[r] = NO;
    }
    return YES;
}
/* ---- layout: visible rows, headers/footers, section cards ---- */
- (void)layoutSubviews {
    [super layoutSubviews];
    if (!_loaded) [self _rebuildModel];
    CGFloat width = self.bounds.size.width;
    if (fabs(_modelWidth - width) > 0.5 || fabs(self.contentSize.width - width) > 0.5) {
        if (![self _invalidateHeights]) return;
        _modelWidth = width;
        [self _positions];
    }
    for (int pass = 0; pass < 3; pass++) if (![self _layoutVisible]) break;   /* self-sizing may move rows: redo */
    [self _isim_layoutIndex];
    [self _isim_prefetch];
}
/* ---- section index ---- */
- (void)reloadSectionIndexTitles { _indexLoaded = NO; [self setNeedsLayout]; }
- (void)_isim_layoutIndex {
    if (!_indexLoaded) {
        _indexTitles = [_dataSource respondsToSelector:@selector(sectionIndexTitlesForTableView:)] ? [_dataSource sectionIndexTitlesForTableView:self] : nil;
        _indexLoaded = YES;
    }
    NSInteger rows = 0; for (NSInteger s = 0; s < _nsecs; s++) rows += _secs[s].rows;
    BOOL show = _indexTitles.count > 0 && rows >= _sectionIndexMinimumDisplayRowCount;
    if (!show) { [_index removeFromSuperview]; _index = nil; return; }
    if (!_index) { _index = [_IsimTableIndexView new]; _index.table = self; _index.accessibilityIdentifier = @"isim-section-index"; }
    _index.titles = _indexTitles;
    _index.color = _sectionIndexColor; _index.trackingColor = _sectionIndexTrackingBackgroundColor; _index.idleColor = _sectionIndexBackgroundColor;
    if (!_index.backgroundColor || _index.backgroundColor == _sectionIndexBackgroundColor) _index.backgroundColor = _sectionIndexBackgroundColor;
    UIEdgeInsets in = self.adjustedContentInset;
    CGRect b = self.bounds;
    CGRect f = CGRectMake(CGRectGetMaxX(b) - 16 - self.safeAreaInsets.right, b.origin.y + in.top, 16, b.size.height - in.top - in.bottom);
    if (!CGRectEqualToRect(_index.frame, f)) _index.frame = f;
    if (_index.superview != self) [self addSubview:_index];
    [self bringSubviewToFront:_index];
}
- (void)_isim_indexSelected:(NSInteger)i title:(NSString *)t {
    UIEdgeInsets in = self.adjustedContentInset;
    if ([t isEqualToString:UITableViewIndexSearch]) { self.contentOffset = CGPointMake(self.contentOffset.x, -in.top); return; }
    NSInteger s = [_dataSource respondsToSelector:@selector(tableView:sectionForSectionIndexTitle:atIndex:)] ? [_dataSource tableView:self sectionForSectionIndexTitle:t atIndex:i] : i;
    if (s < 0 || s >= _nsecs) return;
    for (int pass = 0; pass < 4; pass++) {                           /* rows measured on the way in move the section: settle */
        CGFloat maxY = fmax(-in.top, self.contentSize.height + in.bottom - self.bounds.size.height);
        CGFloat y = fmin(maxY, fmax(-in.top, _secs[s].top - in.top));
        if (pass && fabs(y - self.contentOffset.y) < 0.5) break;
        self.contentOffset = CGPointMake(self.contentOffset.x, y);
        [self layoutIfNeeded];
    }
}
/* ---- prefetching: the rows within a screen ahead in the scrolling direction (behind too while still) ---- */
- (void)_isim_prefetch {
    id<UITableViewDataSourcePrefetching> pf = _prefetchDataSource;
    if (!pf || !_prefetchingEnabled || !_nsecs) return;
    if (!_prefetched) _prefetched = [NSMutableSet set];
    CGRect b = self.bounds; CGFloat H = b.size.height, dy = b.origin.y - _lastPrefetchY; _lastPrefetchY = b.origin.y;
    CGFloat top = b.origin.y - 100, bottom = CGRectGetMaxY(b) + 100;     /* the laid-out range (see _layoutVisible) */
    CGFloat from = dy < 0 ? top - H : bottom, to = dy < 0 ? top : bottom + H;
    NSMutableSet *window = [NSMutableSet set];
    for (NSInteger s = 0; s < _nsecs; s++) {
        CGFloat y;
        for (NSInteger r = tv_startRow(&_secs[s], from, NO, &y); r < _secs[s].rows; r++) {
            CGFloat h = _secs[s].heights[r];
            if (y + h > from && y < to) [window addObject:[NSIndexPath indexPathForRow:r inSection:s]];
            y += h;
            if (y > to) break;
        }
    }
    for (NSIndexPath *ip in _visible) [window removeObject:ip];
    NSMutableSet *fresh = [window mutableCopy]; [fresh minusSet:_prefetched];
    NSMutableSet *gone = [_prefetched mutableCopy]; [gone minusSet:window];
    for (NSIndexPath *ip in _visible) [gone removeObject:ip];           /* shown: no cancel */
    _prefetched = window;
    if (gone.count && [pf respondsToSelector:@selector(tableView:cancelPrefetchingForRowsAtIndexPaths:)])
        [pf tableView:self cancelPrefetchingForRowsAtIndexPaths:[gone.allObjects sortedArrayUsingSelector:@selector(compare:)]];
    if (fresh.count) [pf tableView:self prefetchRowsAtIndexPaths:[fresh.allObjects sortedArrayUsingSelector:@selector(compare:)]];
}
- (UITableViewHeaderFooterView *)footerViewForSection:(NSInteger)s { id v = _footers[@(s)]; return [v isKindOfClass:[UITableViewHeaderFooterView class]] ? v : nil; }
/* returns YES if measured heights changed the geometry */
- (BOOL)_layoutVisible {
    NSUInteger generation = _modelGeneration;
    CGRect b = self.bounds; CGFloat W = b.size.width, in = [self _inset];
    CGFloat top = b.origin.y - 100, bottom = CGRectGetMaxY(b) + 100;
    BOOL grouped = [self _grouped], changed = NO;
    NSMutableSet *keep = [NSMutableSet set];
    if (_tableHeaderView) { if (_tableHeaderView.superview != self) [self addSubview:_tableHeaderView]; _tableHeaderView.frame = CGRectMake(0, 0, W, _tableHeaderView.bounds.size.height); }
    for (NSInteger s = 0; s < _nsecs; s++) {
        CGFloat y;
        NSInteger first = tv_startRow(&_secs[s], top, YES, &y);
        CGFloat rowsTop = _secs[s].rowsTop, rowsH = _secs[s].rowsH;
        BOOL secVisible = _secs[s].top < bottom && rowsTop + rowsH + _secs[s].footerH > top;
        /* inset grouped: the section's rows sit in a rounded card */
        UIView *card = nil;
        if (_style == UITableViewStyleInsetGrouped && _secs[s].rows > 0) {
            card = [self _cardFor:s];
            if (card.superview != self) [self insertSubview:card atIndex:0];
            card.frame = CGRectMake(in, rowsTop, W - 2 * in, rowsH);
            card.backgroundColor = UIColor.secondarySystemGroupedBackgroundColor;
            card.hidden = !secVisible;
        }
        /* Keep advancing by the pre-measurement height until the next pass. */
        for (NSInteger r = first; r < _secs[s].rows && y <= bottom; r++) {
            CGFloat h = _secs[s].heights[r];
            if (y + h >= top) {
                NSIndexPath *ip = [NSIndexPath indexPathForRow:r inSection:s];
                UITableViewCell *c = _visible[ip];
                BOOL fresh = !c;
                if (fresh) {
                    c = [self _cellFor:ip];
                    if (!_loaded || generation != _modelGeneration) return NO;
                    _visible[ip] = c;
                }
                if (!_secs[s].measured[r]) {
                    CGFloat mh = ceil([c sizeThatFits:CGSizeMake(W - 2 * in, 0)].height);
                    if (!_loaded || generation != _modelGeneration) return NO;
                    _secs[s].measured[r] = YES;
                    if (fabs(mh - h) > 0.5) { _secs[s].heights[r] = mh; _secs[s].indexed = NO; changed = YES; }
                }
                UIView *host = card ?: self;
                if (c.superview != host) {
                    [host addSubview:c];
                    if (!_loaded || generation != _modelGeneration) return NO;
                }
                CGRect f = card ? CGRectMake(0, y - rowsTop, W - 2 * in, _secs[s].heights[r]) : CGRectMake(0, y, W, _secs[s].heights[r]);
                if (!CGRectEqualToRect(c.frame, f)) c.frame = f;
                c._isim_separator = _separatorStyle != UITableViewCellSeparatorStyleNone && (!grouped || r + 1 < _secs[s].rows);
                if (fresh && [self.delegate respondsToSelector:@selector(tableView:willDisplayCell:forRowAtIndexPath:)]) [self.delegate tableView:self willDisplayCell:c forRowAtIndexPath:ip];
                if (!_loaded || generation != _modelGeneration) return NO;
                [keep addObject:ip];
            }
            y += h;
        }
        [self _layoutHeaderFooter:s visible:secVisible];
        if (!_loaded || generation != _modelGeneration) return NO;
    }
    for (NSIndexPath *ip in [_visible allKeys]) if (![keep containsObject:ip]) { [self _recycle:_visible[ip] at:ip]; [_visible removeObjectForKey:ip]; }
    for (NSNumber *k in [_cards allKeys]) if (k.integerValue >= _nsecs) { [_cards[k] removeFromSuperview]; [_cards removeObjectForKey:k]; }
    if (_tableFooterView) {
        if (_tableFooterView.superview != self) [self addSubview:_tableFooterView];
        _tableFooterView.frame = CGRectMake(0, self.contentSize.height - _tableFooterView.bounds.size.height, W, _tableFooterView.bounds.size.height);
    }
    if (changed) [self _positions];
    return changed;
}
- (void)_layoutHeaderFooter:(NSInteger)s visible:(BOOL)visible {
    NSUInteger generation = _modelGeneration;
    for (int footer = 0; footer < 2; footer++) {
        if (!_loaded || generation != _modelGeneration) return;
        NSMutableDictionary *map = footer ? _footers : _headers;
        CGFloat h = footer ? _secs[s].footerH : _secs[s].headerH;
        UIView *v = map[@(s)];
        if (!visible || h <= 0) {
            if (v) {
                SEL end = footer ? @selector(tableView:didEndDisplayingFooterView:forSection:) : @selector(tableView:didEndDisplayingHeaderView:forSection:);
                if ([self.delegate respondsToSelector:end]) ((void (*)(id, SEL, id, id, NSInteger))objc_msgSend)(self.delegate, end, self, v, s);
            }
            [v removeFromSuperview]; [map removeObjectForKey:@(s)]; continue;
        }
        if (!v) {
            id<UITableViewDelegate> d = self.delegate;
            SEL sel = footer ? @selector(tableView:viewForFooterInSection:) : @selector(tableView:viewForHeaderInSection:);
            if (s == _scrollSection) {
                if (footer) { v = _scrollFooter; _scrollFooter = nil; }
                else { v = _scrollHeader; _scrollHeader = nil; }
            }
            if (!v && [d respondsToSelector:sel]) v = footer ? [d tableView:self viewForFooterInSection:s] : [d tableView:self viewForHeaderInSection:s];
            if (!_loaded || generation != _modelGeneration) return;
            if (!v) {
                SEL tsel = footer ? @selector(tableView:titleForFooterInSection:) : @selector(tableView:titleForHeaderInSection:);
                NSString *t = [_dataSource respondsToSelector:tsel] ? (footer ? [_dataSource tableView:self titleForFooterInSection:s] : [_dataSource tableView:self titleForHeaderInSection:s]) : nil;
                if (t.length) {
                    UITableViewHeaderFooterView *hv = [[UITableViewHeaderFooterView alloc] initWithReuseIdentifier:nil];
                    hv._isim_kind = (_style == UITableViewStyleInsetGrouped ? 1 : 0) | (footer ? 2 : 0);
                    hv.textLabel.text = [self _grouped] && !footer ? t.uppercaseString : t;
                    if (![self _grouped]) {
                        hv.backgroundColor = UIColor.secondarySystemBackgroundColor;
                        if (footer) hv.clipsToBounds = YES;
                        else { hv.textLabel.font = [UIFont systemFontOfSize:15 weight:UIFontWeightSemibold]; hv.textLabel.textColor = UIColor.labelColor; }
                    }
                    v = hv;
                }
            }
            if (!_loaded || generation != _modelGeneration) return;
            if (!v) continue;
            map[@(s)] = v;
            SEL will = footer ? @selector(tableView:willDisplayFooterView:forSection:) : @selector(tableView:willDisplayHeaderView:forSection:);
            if ([d respondsToSelector:will]) ((void (*)(id, SEL, id, id, NSInteger))objc_msgSend)(d, will, self, v, s);
        }
        if (!_loaded || generation != _modelGeneration) return;
        if (v.superview != self) {
            [self addSubview:v];
            if (!_loaded || generation != _modelGeneration) return;
        }
        tv_indexRows(&_secs[s]);   /* self-sizing may have changed this section */
        CGFloat rowsH = _secs[s].rowsH;
        CGFloat y = footer ? _secs[s].top + _secs[s].headerH + rowsH : _secs[s].top;
        if (_style == UITableViewStylePlain) {
            UIEdgeInsets inset = self.adjustedContentInset;
            if (footer) {
                /* Float above the bottom inset, within this section and below its header. */
                CGFloat pin = CGRectGetMaxY(self.bounds) - inset.bottom - h;
                CGFloat start = _secs[s].top + _secs[s].headerH;
                UIView *header = _headers[@(s)];
                if (header) start = fmax(start, CGRectGetMaxY(header.frame));
                /* A footer that fills the remaining viewport would hide every row. */
                if (h + (header ? _secs[s].headerH : 0) < self.bounds.size.height - inset.top - inset.bottom)
                    y = fmin(y, fmax(pin, start));
            } else {
                CGFloat pin = self.bounds.origin.y + inset.top;
                y = fmax(y, fmin(pin, y + rowsH));
            }
            [self bringSubviewToFront:v];
        }
        v.frame = CGRectMake(0, y, self.bounds.size.width, h);
    }
}

- (void)setBounds:(CGRect)b {
    BOOL moved = !CGPointEqualToPoint(b.origin, self.bounds.origin) || !CGSizeEqualToSize(b.size, self.bounds.size);
    [super setBounds:b];
    if (moved) [self setNeedsLayout];                /* scrolling brings rows in and out */
}
- (void)setFrame:(CGRect)f { [super setFrame:f]; [self setNeedsLayout]; }
/* like UIKit, queries about visible rows bring the visible cells up to date first */
- (void)_ensureCells { if (!_loaded) [self _rebuildModel]; if (_nsecs) for (int i = 0; i < 3 && [self _layoutVisible]; i++) {} }

/* ---- queries ---- */
- (UITableViewCell *)cellForRowAtIndexPath:(NSIndexPath *)ip { [self _ensureCells]; return _visible[ip]; }
- (NSIndexPath *)indexPathForCell:(UITableViewCell *)c { for (NSIndexPath *ip in _visible) if (_visible[ip] == c) return ip; return nil; }
- (NSIndexPath *)indexPathForRowAtPoint:(CGPoint)p {
    if (!_loaded) [self _rebuildModel];
    for (NSInteger s = 0; s < _nsecs; s++) {
        CGFloat y;
        for (NSInteger r = tv_startRow(&_secs[s], p.y, NO, &y); r < _secs[s].rows && y <= p.y; r++) {
            y += _secs[s].heights[r];
            if (p.y < y) return [NSIndexPath indexPathForRow:r inSection:s];
        }
    }
    return nil;
}
- (NSArray *)visibleCells { NSArray *ips = self.indexPathsForVisibleRows; NSMutableArray *a = [NSMutableArray array]; for (NSIndexPath *ip in ips) [a addObject:_visible[ip]]; return a; }
- (NSArray *)indexPathsForVisibleRows {
    [self _ensureCells];
    CGRect b = self.bounds; NSMutableArray *a = [NSMutableArray array];
    for (NSIndexPath *ip in [_visible.allKeys sortedArrayUsingSelector:@selector(compare:)]) {
        CGRect r = [self rectForRowAtIndexPath:ip];
        if (CGRectGetMaxY(r) > b.origin.y && r.origin.y < CGRectGetMaxY(b)) [a addObject:ip];
    }
    return a;
}
- (UITableViewHeaderFooterView *)headerViewForSection:(NSInteger)s { id v = _headers[@(s)]; return [v isKindOfClass:[UITableViewHeaderFooterView class]] ? v : nil; }
- (NSIndexPath *)indexPathForSelectedRow { return [[_selected allObjects] sortedArrayUsingSelector:@selector(compare:)].firstObject; }
- (NSArray *)indexPathsForSelectedRows { return _selected.count ? [[_selected allObjects] sortedArrayUsingSelector:@selector(compare:)] : nil; }

/* ---- selection ---- */
- (void)_isim_highlight:(UITableViewCell *)c on:(BOOL)on {
    NSIndexPath *ip = [self indexPathForCell:c];
    if (on && (!ip || (!_allowsSelection && !self.editing) || (self.editing && !_allowsSelectionDuringEditing))) return;
    if (on && [self.delegate respondsToSelector:@selector(tableView:shouldHighlightRowAtIndexPath:)] && ![self.delegate tableView:self shouldHighlightRowAtIndexPath:ip]) return;
    BOOL was = c.highlighted;
    [c setHighlighted:on animated:NO];
    if (ip && was != on) {
        SEL sel = on ? @selector(tableView:didHighlightRowAtIndexPath:) : @selector(tableView:didUnhighlightRowAtIndexPath:);
        if ([self.delegate respondsToSelector:sel]) ((void (*)(id, SEL, id, id))objc_msgSend)(self.delegate, sel, self, ip);
    }
}
- (void)_isim_cellTapped:(UITableViewCell *)c {
    NSIndexPath *ip = [self indexPathForCell:c];
    if (!ip) return;
    id<UITableViewDelegate> d = self.delegate;
    if ([d respondsToSelector:@selector(tableView:willSelectRowAtIndexPath:)]) { ip = [d tableView:self willSelectRowAtIndexPath:ip]; if (!ip) return; }
    if (!_allowsMultipleSelection) for (NSIndexPath *o in [_selected allObjects]) if (![o isEqual:ip]) [self deselectRowAtIndexPath:o animated:NO notify:YES];
    if (_allowsMultipleSelection && [_selected containsObject:ip]) {
        if ([d respondsToSelector:@selector(tableView:willDeselectRowAtIndexPath:)]) { ip = [d tableView:self willDeselectRowAtIndexPath:ip]; if (!ip) return; }
        [self deselectRowAtIndexPath:ip animated:YES notify:YES];
        [NSNotificationCenter.defaultCenter postNotificationName:UITableViewSelectionDidChangeNotification object:self];
        return;
    }
    [_selected addObject:ip];
    [_visible[ip] setSelected:YES animated:NO];
    if ([d respondsToSelector:@selector(tableView:didSelectRowAtIndexPath:)]) [d tableView:self didSelectRowAtIndexPath:ip];
    [NSNotificationCenter.defaultCenter postNotificationName:UITableViewSelectionDidChangeNotification object:self];   /* user selections only, like UIKit */
    isim_ib_cell_selected(c);                    /* storyboard selection segue */
    /* iOS 16 primary actions: outside editing, a tap performs the row's action and the selection does not stay */
    if (!self.editing && [d respondsToSelector:@selector(tableView:performPrimaryActionForRowAtIndexPath:)]
        && (![d respondsToSelector:@selector(tableView:canPerformPrimaryActionForRowAtIndexPath:)] || [d tableView:self canPerformPrimaryActionForRowAtIndexPath:ip])) {
        [d tableView:self performPrimaryActionForRowAtIndexPath:ip];
        if (!_allowsMultipleSelection) [self deselectRowAtIndexPath:ip animated:YES];
    }
}
- (void)selectRowAtIndexPath:(NSIndexPath *)ip animated:(BOOL)a scrollPosition:(UITableViewScrollPosition)pos {
    if (!ip) { for (NSIndexPath *o in [_selected allObjects]) [self deselectRowAtIndexPath:o animated:a]; return; }
    if (!_allowsMultipleSelection) for (NSIndexPath *o in [_selected allObjects]) [self deselectRowAtIndexPath:o animated:NO];
    [_selected addObject:ip];
    [_visible[ip] setSelected:YES animated:a];
    if (pos != UITableViewScrollPositionNone) [self scrollToRowAtIndexPath:ip atScrollPosition:pos animated:a];
}
- (void)deselectRowAtIndexPath:(NSIndexPath *)ip animated:(BOOL)a { [self deselectRowAtIndexPath:ip animated:a notify:NO]; }
- (void)deselectRowAtIndexPath:(NSIndexPath *)ip animated:(BOOL)a notify:(BOOL)notify {
    [_selected removeObject:ip];
    [_visible[ip] setSelected:NO animated:a];
    if (notify && [self.delegate respondsToSelector:@selector(tableView:didDeselectRowAtIndexPath:)]) [self.delegate tableView:self didDeselectRowAtIndexPath:ip];
}
- (void)_isim_accessoryTapped:(UITableViewCell *)c {
    NSIndexPath *ip = [self indexPathForCell:c];
    if (ip && [self.delegate respondsToSelector:@selector(tableView:accessoryButtonTappedForRowWithIndexPath:)]) [self.delegate tableView:self accessoryButtonTappedForRowWithIndexPath:ip];
}
/* A positive section height may be spacing only. Resolve just the target
   section, retaining any custom view for its first actual layout. */
- (CGFloat)_isim_floatingHeight:(NSInteger)s footer:(BOOL)footer {
    CGFloat h = footer ? _secs[s].footerH : _secs[s].headerH;
    if (h <= 0 || (footer ? _footers : _headers)[@(s)]) return h;
    if (footer ? _scrollFooter : _scrollHeader) return h;
    NSUInteger generation = _modelGeneration;
    SEL title = footer ? @selector(tableView:titleForFooterInSection:) : @selector(tableView:titleForHeaderInSection:);
    if ([_dataSource respondsToSelector:title]) {
        NSString *t = footer ? [_dataSource tableView:self titleForFooterInSection:s] : [_dataSource tableView:self titleForHeaderInSection:s];
        if (t.length) return h;
        if (!_loaded || generation != _modelGeneration || s != _scrollSection) return 0;
    }
    id<UITableViewDelegate> d = self.delegate;
    SEL view = footer ? @selector(tableView:viewForFooterInSection:) : @selector(tableView:viewForHeaderInSection:);
    if (![d respondsToSelector:view]) return 0;
    UIView *v = footer ? [d tableView:self viewForFooterInSection:s] : [d tableView:self viewForHeaderInSection:s];
    if (!_loaded || generation != _modelGeneration || s != _scrollSection) return 0;
    if (footer) _scrollFooter = v;
    else _scrollHeader = v;
    return v ? h : 0;
}
- (void)scrollToRowAtIndexPath:(NSIndexPath *)ip atScrollPosition:(UITableViewScrollPosition)pos animated:(BOOL)a {
    CGRect r = [self rectForRowAtIndexPath:ip]; UIEdgeInsets in = self.adjustedContentInset; CGFloat H = self.bounds.size.height;
    /* Align the row inside the floating views. Only the scroll view's own
       insets extend the range of valid offsets. */
    CGFloat minY = -in.top, maxY = self.contentSize.height + in.bottom - H;
    if (_style == UITableViewStylePlain && ip.section >= 0 && ip.section < _nsecs) {
        NSInteger s = ip.section;
        if (s != _scrollSection) { _scrollSection = s; _scrollHeader = _scrollFooter = nil; }
        NSUInteger generation = _modelGeneration;
        CGFloat header = [self _isim_floatingHeight:s footer:NO];
        if (!_loaded || generation != _modelGeneration || s != _scrollSection) return;
        CGFloat footer = pos == UITableViewScrollPositionTop ? 0 : [self _isim_floatingHeight:s footer:YES];
        if (!_loaded || generation != _modelGeneration || s != _scrollSection) return;
        in.top += header;
        if (footer < H - in.top - in.bottom) in.bottom += footer;
    }
    CGFloat y;
    switch (pos) {
    case UITableViewScrollPositionTop: y = r.origin.y - in.top; break;
    case UITableViewScrollPositionMiddle: y = CGRectGetMidY(r) - (H - in.top - in.bottom) / 2 - in.top; break;
    case UITableViewScrollPositionBottom: y = CGRectGetMaxY(r) - H + in.bottom; break;
    default: { CGFloat vis0 = self.contentOffset.y + in.top, vis1 = self.contentOffset.y + H - in.bottom;
               if (r.origin.y < vis0) y = r.origin.y - in.top; else if (CGRectGetMaxY(r) > vis1) y = CGRectGetMaxY(r) - H + in.bottom; else return; }
    }
    y = fmax(minY, fmin(y, maxY));
    [self setContentOffset:CGPointMake(self.contentOffset.x, y) animated:a];
}

/* ---- editing & swipe actions ---- */
- (void)setEditing:(BOOL)e { [self setEditing:e animated:NO]; }
- (void)setEditing:(BOOL)e animated:(BOOL)a {
    _editing = e;
    for (UITableViewCell *c in _visible.allValues) {
        if (e && [_dataSource respondsToSelector:@selector(tableView:canMoveRowAtIndexPath:)] && [_dataSource respondsToSelector:@selector(tableView:moveRowAtIndexPath:toIndexPath:)])
            c.showsReorderControl = [_dataSource tableView:self canMoveRowAtIndexPath:[self indexPathForCell:c]];
        [c setEditing:e animated:NO]; [c _isim_closeSwipe];
    }
    BOOL refreshed = [self _invalidateHeights];
    if (refreshed) [self _positions]; /* Section heights may change even when fitted rows do not. */
    if (refreshed && a && self.window) [UIView animateWithDuration:0.3 animations:^{ [self _layoutVisible]; [self _layoutVisible]; for (UITableViewCell *c in self->_visible.allValues) [c layoutIfNeeded]; }];
    else [self setNeedsLayout];
    isim_ui_set_needs_display();
}
- (BOOL)_canDelete:(NSIndexPath *)ip {
    if (![_dataSource respondsToSelector:@selector(tableView:commitEditingStyle:forRowAtIndexPath:)]) return NO;
    if ([_dataSource respondsToSelector:@selector(tableView:canEditRowAtIndexPath:)] && ![_dataSource tableView:self canEditRowAtIndexPath:ip]) return NO;
    if ([self.delegate respondsToSelector:@selector(tableView:editingStyleForRowAtIndexPath:)] && [self.delegate tableView:self editingStyleForRowAtIndexPath:ip] != UITableViewCellEditingStyleDelete) return NO;
    return YES;
}
- (NSArray<UIContextualAction *> *)_isim_trailingActionsFor:(UITableViewCell *)c full:(BOOL *)full {
    NSIndexPath *ip = [self indexPathForCell:c];
    if (!ip || self.editing) return nil;
    if ([self.delegate respondsToSelector:@selector(tableView:trailingSwipeActionsConfigurationForRowAtIndexPath:)]) {
        UISwipeActionsConfiguration *cfg = [self.delegate tableView:self trailingSwipeActionsConfigurationForRowAtIndexPath:ip];
        if (cfg) { *full = cfg.performsFirstActionWithFullSwipe; return cfg.actions; }
    }
    if (![self _canDelete:ip]) return nil;
    NSString *title = [self.delegate respondsToSelector:@selector(tableView:titleForDeleteConfirmationButtonForRowAtIndexPath:)] ? [self.delegate tableView:self titleForDeleteConfirmationButtonForRowAtIndexPath:ip] : nil;
    __weak UITableView *ws = self; __weak UITableViewCell *wc = c;
    *full = YES;
    return @[[UIContextualAction contextualActionWithStyle:UIContextualActionStyleDestructive title:title ?: @"Delete" handler:^(UIContextualAction *a, UIView *v, void (^done)(BOOL)) {
        NSIndexPath *now = [ws indexPathForCell:wc];
        if (now) [ws.dataSource tableView:ws commitEditingStyle:UITableViewCellEditingStyleDelete forRowAtIndexPath:now];
        done(YES);
    }]];
}
- (NSArray<UIContextualAction *> *)_isim_leadingActionsFor:(UITableViewCell *)c full:(BOOL *)full {
    NSIndexPath *ip = [self indexPathForCell:c];
    if (!ip || self.editing || ![self.delegate respondsToSelector:@selector(tableView:leadingSwipeActionsConfigurationForRowAtIndexPath:)]) return nil;
    UISwipeActionsConfiguration *cfg = [self.delegate tableView:self leadingSwipeActionsConfigurationForRowAtIndexPath:ip];
    *full = cfg.performsFirstActionWithFullSwipe;
    return cfg.actions;
}
- (void)_isim_closeSwipesExcept:(UITableViewCell *)cell { for (UITableViewCell *c in _visible.allValues) if (c != cell) [c _isim_closeSwipe]; }
/* a row's swipe actions open (willBeginEditingRowAt) and close (didEndEditingRowAt) */
- (void)_isim_swipeEditing:(UITableViewCell *)c began:(BOOL)began {
    NSIndexPath *ip = [self indexPathForCell:c];
    id<UITableViewDelegate> d = self.delegate;
    if (began && ip && [d respondsToSelector:@selector(tableView:willBeginEditingRowAtIndexPath:)]) [d tableView:self willBeginEditingRowAtIndexPath:ip];
    if (!began && [d respondsToSelector:@selector(tableView:didEndEditingRowAtIndexPath:)]) [d tableView:self didEndEditingRowAtIndexPath:ip];
}
- (void)_isim_editingControlTapped:(UITableViewCell *)c {
    NSIndexPath *ip = [self indexPathForCell:c];
    if (!ip || ![self _canDelete:ip]) return;
    /* reveal the Delete button, like a swipe */
    BOOL full = NO;
    _editing = NO; NSArray *acts = [self _isim_trailingActionsFor:c full:&full]; _editing = YES;
    c._isim_actions = acts; c._isim_fullSwipe = full; [c _isim_buildActionsView];
    [UIView animateWithDuration:0.3 delay:0 usingSpringWithDamping:1 initialSpringVelocity:0 options:0 animations:^{ [c _isim_setSwipe:-[c _isim_actionsWidth]]; } completion:nil];
}

/* ---- updates ---- */
- (void)reloadData {
    for (NSIndexPath *ip in [_visible allKeys]) [self _recycle:_visible[ip] at:ip];
    [_visible removeAllObjects];
    for (UIView *v in _headers.allValues) [v removeFromSuperview];
    for (UIView *v in _footers.allValues) [v removeFromSuperview];
    [_headers removeAllObjects]; [_footers removeAllObjects];
    [_selected removeAllObjects];
    _indexLoaded = NO; [_prefetched removeAllObjects];
    [self _rebuildModel];
    [self setNeedsLayout];
}
- (void)_reloadKeepingCells:(NSDictionary<NSIndexPath *, NSIndexPath *> *)moved deleted:(NSSet<NSIndexPath *> *)deleted animated:(BOOL)animated {
    /* existing cells follow their rows to their new positions; deleted ones fade out; new ones fade in */
    NSMutableDictionary *next = [NSMutableDictionary dictionary];
    NSMutableArray *gone = [NSMutableArray array];
    for (NSIndexPath *ip in _visible) {
        UITableViewCell *c = _visible[ip];
        if ([deleted containsObject:ip]) { [gone addObject:c]; continue; }
        NSIndexPath *to = moved[ip] ?: ip;
        c._isim_indexPath = to; next[to] = c;
    }
    _visible = next;
    NSMutableSet *sel = [NSMutableSet set]; for (NSIndexPath *ip in _selected) if (![deleted containsObject:ip]) [sel addObject:moved[ip] ?: ip];
    _selected = sel;
    for (UIView *v in _headers.allValues) [v removeFromSuperview];
    for (UIView *v in _footers.allValues) [v removeFromSuperview];
    [_headers removeAllObjects]; [_footers removeAllObjects];
    NSSet *before = [NSSet setWithArray:_visible.allKeys];
    [self _rebuildModel];
    for (NSIndexPath *ip in [_visible allKeys]) if (ip.section >= _nsecs || ip.row >= _secs[ip.section].rows) { [self _recycle:_visible[ip] at:ip]; [_visible removeObjectForKey:ip]; }
    if (!animated || !self.window) {
        for (UITableViewCell *c in gone) [self _recycle:c at:c._isim_indexPath];
        [self setNeedsLayout]; return;
    }
    [UIView animateWithDuration:0.3 animations:^{
        for (UITableViewCell *c in gone) c.alpha = 0;
        [self _layoutVisible];
    } completion:^(BOOL f) {
        for (UITableViewCell *c in gone) { c.alpha = 1; [self _recycle:c at:c._isim_indexPath]; }
    }];
    for (NSIndexPath *ip in _visible) if (![before containsObject:ip]) {
        UITableViewCell *c = _visible[ip];
        [UIView performWithoutAnimation:^{ c.alpha = 0; }];
        [UIView animateWithDuration:0.3 animations:^{ c.alpha = 1; }];
    }
}
- (void)deleteRowsAtIndexPaths:(NSArray *)ips withRowAnimation:(UITableViewRowAnimation)a {
    if (_updateDepth) { [_pendingDeletes addObjectsFromArray:ips]; return; }
    [self _applyDeletes:ips inserts:@[] animated:a != UITableViewRowAnimationNone];
}
- (void)insertRowsAtIndexPaths:(NSArray *)ips withRowAnimation:(UITableViewRowAnimation)a {
    if (_updateDepth) { [_pendingInserts addObjectsFromArray:ips]; return; }
    [self _applyDeletes:@[] inserts:ips animated:a != UITableViewRowAnimationNone];
}
/* index mapping for row deletes (old paths) and inserts (new paths) within sections */
- (void)_applyDeletes:(NSArray<NSIndexPath *> *)dels inserts:(NSArray<NSIndexPath *> *)ins animated:(BOOL)animated {
    NSMutableDictionary *moved = [NSMutableDictionary dictionary];
    NSSet *delSet = [NSSet setWithArray:dels];
    for (NSIndexPath *ip in _visible) {
        if ([delSet containsObject:ip]) continue;
        NSInteger r = ip.row;
        for (NSIndexPath *d in dels) if (d.section == ip.section && d.row < ip.row) r--;
        NSArray *sortedIns = [ins sortedArrayUsingSelector:@selector(compare:)];
        for (NSIndexPath *n in sortedIns) if (n.section == ip.section && n.row <= r) r++;
        if (r != ip.row) moved[ip] = [NSIndexPath indexPathForRow:r inSection:ip.section];
    }
    [self _reloadKeepingCells:moved deleted:delSet animated:animated];
}
- (void)reloadRowsAtIndexPaths:(NSArray *)ips withRowAnimation:(UITableViewRowAnimation)a {
    for (NSIndexPath *ip in ips) {
        UITableViewCell *old = _visible[ip];
        if (old) { [self _recycle:old at:ip]; [_visible removeObjectForKey:ip]; }
        if (ip.section < _nsecs && ip.row < _secs[ip.section].rows && ![self _setInitialHeight:ip.section row:ip.row]) return;
    }
    [self _positions]; [self setNeedsLayout];
}
- (void)reconfigureRowsAtIndexPaths:(NSArray *)ips { [self reloadRowsAtIndexPaths:ips withRowAnimation:UITableViewRowAnimationNone]; }
- (void)reloadSections:(id)sections withRowAnimation:(UITableViewRowAnimation)a { [self reloadData]; }
- (void)insertSections:(id)sections withRowAnimation:(UITableViewRowAnimation)a { [self _reloadKeepingCells:@{} deleted:[NSSet set] animated:NO]; }
- (void)deleteSections:(id)sections withRowAnimation:(UITableViewRowAnimation)a {
    NSMutableSet *gone = [NSMutableSet set];
    [(id<_IsimIndexSet>)sections enumerateIndexesUsingBlock:^(NSUInteger idx, BOOL *stop) {
        for (NSIndexPath *ip in self->_visible) if ((NSUInteger)ip.section == idx) [gone addObject:ip];
    }];
    [self _reloadKeepingCells:@{} deleted:gone animated:a != UITableViewRowAnimationNone];
}
- (void)moveRowAtIndexPath:(NSIndexPath *)from toIndexPath:(NSIndexPath *)to {
    NSMutableDictionary *moved = [NSMutableDictionary dictionary];
    for (NSIndexPath *ip in _visible) {
        if ([ip isEqual:from]) { moved[ip] = to; continue; }
        NSInteger r = ip.row;
        if (ip.section == from.section && ip.row > from.row) r--;
        if (ip.section == to.section && r >= to.row) r++;
        if (r != ip.row) moved[ip] = [NSIndexPath indexPathForRow:r inSection:ip.section];
    }
    [self _reloadKeepingCells:moved deleted:[NSSet set] animated:YES];
}
- (void)beginUpdates { if (_updateDepth++ == 0) { _pendingDeletes = [NSMutableArray array]; _pendingInserts = [NSMutableArray array]; } }
- (void)endUpdates {
    if (_updateDepth == 0 || --_updateDepth > 0) return;
    NSArray *d = _pendingDeletes, *i = _pendingInserts; _pendingDeletes = _pendingInserts = nil;
    [self _applyDeletes:d inserts:i animated:YES];
}
- (void)performBatchUpdates:(void (^)(void))updates completion:(void (^)(BOOL))completion {
    [self beginUpdates]; if (updates) updates(); [self endUpdates];
    if (completion) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.31 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ completion(YES); });
}
- (void)setTableHeaderView:(UIView *)v { [_tableHeaderView removeFromSuperview]; _tableHeaderView = v; [self _positions]; [self setNeedsLayout]; }
- (void)setTableFooterView:(UIView *)v { [_tableFooterView removeFromSuperview]; _tableFooterView = v; [self _positions]; [self setNeedsLayout]; }
- (void)setRowHeight:(CGFloat)h {
    /* A data source may configure the same height on every request.
       Invalidating a model under construction would abort every pass. */
    if (_rowHeight == h) return;
    _rowHeight = h;
    _loaded = NO;
    [self setNeedsLayout];
}
- (void)_isim_updateSectionHeightsForFooter:(BOOL)footer {
    if (!_loaded) return;   /* the next model build reads the new height */
    /* Keep measured rows when only the section spacing changed. */
    CGFloat width = self.bounds.size.width;
    if (fabs(_modelWidth - width) > 0.5 || fabs(self.contentSize.width - width) > 0.5) {
        if (![self _invalidateHeights]) return;
        _modelWidth = width;
    } else for (NSInteger s = 0; s < _nsecs; s++) {
        if (![self _isim_refreshSection:s footer:footer]) return;
    }
    [self _positions];
    [self setNeedsLayout];
}
- (void)setSectionHeaderHeight:(CGFloat)h {
    if (_sectionHeaderHeight == h) return;
    _sectionHeaderHeight = h;
    [self _isim_updateSectionHeightsForFooter:NO];
}
- (void)setSectionFooterHeight:(CGFloat)h {
    if (_sectionFooterHeight == h) return;
    _sectionFooterHeight = h;
    [self _isim_updateSectionHeightsForFooter:YES];
}
- (void)setSeparatorStyle:(UITableViewCellSeparatorStyle)s { _separatorStyle = s; [self setNeedsLayout]; }
@end

/* ================= UITableViewController ================= */
@implementation UITableViewController { UITableViewStyle _tvStyle; }
- (instancetype)initWithStyle:(UITableViewStyle)style {
    if ((self = [super initWithNibName:nil bundle:nil])) { _tvStyle = style; _clearsSelectionOnViewWillAppear = YES; }
    return self;
}
- (instancetype)initWithNibName:(NSString *)n bundle:(NSBundle *)b { if ((self = [super initWithNibName:n bundle:b])) { _tvStyle = UITableViewStylePlain; _clearsSelectionOnViewWillAppear = YES; } return self; }
- (instancetype)initWithCoder:(NSCoder *)c { return isim_ib_init_with_coder(self, c); }   /* UIStoryboard.m */
- (void)loadView {
    if (isim_ib_vc_load_view(self)) return;      /* storyboard / nib */
    UITableView *tv = [[UITableView alloc] initWithFrame:UIScreen.mainScreen.bounds style:_tvStyle];
    tv.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    tv.dataSource = self; tv.delegate = self;
    self.view = tv;
}
- (UITableView *)tableView { return (UITableView *)self.view; }
- (void)setTableView:(UITableView *)tv { self.view = tv; }
- (void)viewWillAppear:(BOOL)a {
    [super viewWillAppear:a];
    if (_clearsSelectionOnViewWillAppear) for (NSIndexPath *ip in self.tableView.indexPathsForSelectedRows) [self.tableView deselectRowAtIndexPath:ip animated:a];
}
- (void)setEditing:(BOOL)e animated:(BOOL)a { [super setEditing:e animated:a]; [self.tableView setEditing:e animated:a]; }
/* The data source and delegate of a table: empty, or a storyboard's static cells (dataMode="static"); subclasses
   that override these and call super get the static content, as on iOS */
- (NSInteger)numberOfSectionsInTableView:(UITableView *)tv { NSInteger n = isim_ib_static_count(tv, -1); return n >= 0 ? n : 1; }
- (NSInteger)tableView:(UITableView *)tv numberOfRowsInSection:(NSInteger)s { NSInteger n = isim_ib_static_count(tv, s); return n >= 0 ? n : 0; }
- (UITableViewCell *)tableView:(UITableView *)tv cellForRowAtIndexPath:(NSIndexPath *)ip {
    return isim_ib_static_cell(tv, ip) ?: [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:nil];
}
- (NSString *)tableView:(UITableView *)tv titleForHeaderInSection:(NSInteger)s { return isim_ib_static_title(tv, s, NO); }
- (NSString *)tableView:(UITableView *)tv titleForFooterInSection:(NSInteger)s { return isim_ib_static_title(tv, s, YES); }
- (CGFloat)tableView:(UITableView *)tv heightForRowAtIndexPath:(NSIndexPath *)ip { return isim_ib_static_height(tv, ip); }
- (CGFloat)tableView:(UITableView *)tv heightForHeaderInSection:(NSInteger)s { return UITableViewAutomaticDimension; }
- (CGFloat)tableView:(UITableView *)tv heightForFooterInSection:(NSInteger)s { return UITableViewAutomaticDimension; }
@end
