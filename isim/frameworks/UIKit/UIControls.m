/* isim UIKit: UILabel, UIControl/UIAction, UIButton (+configuration), UISwitch, UIStackView,
 * gesture recognizers (ARC). */
#import "UIKitPrivate.h"
#import <objc/runtime.h>
#include <math.h>

/* ================= UILabel ================= */
/* the label's fonts at a scale (adjustsFontSizeToFitWidth); distances given in points shrink along with them */
static UIFont *scale_font(UIFont *f, CGFloat scale) { return scale < 1 ? [f fontWithSize:f.pointSize * scale] : f; }
static NSAttributedString *scale_text(NSAttributedString *s, CGFloat scale) {
    if (!s.length || scale >= 1) return s;
    NSMutableAttributedString *m = [s mutableCopy];
    [s enumerateAttributesInRange:NSMakeRange(0, s.length) options:0 usingBlock:^(NSDictionary *attrs, NSRange r, BOOL *stop) {
        UIFont *f = attrs[NSFontAttributeName];
        if (f) [m addAttribute:NSFontAttributeName value:scale_font(f, scale) range:r];
        for (NSAttributedStringKey key in @[NSKernAttributeName, NSTrackingAttributeName, NSBaselineOffsetAttributeName]) {
            NSNumber *n = attrs[key];
            if (n.doubleValue) [m addAttribute:key value:@(n.doubleValue * scale) range:r];
        }
    }];
    return m;
}
@implementation UILabel {
    BOOL _swiftUIText;
}
@synthesize sizingRule = _sizingRule;     /* UILetterformAwareAdjusting (iOS 17) */
@synthesize lineBreakMode = _lineBreakMode, textAlignment = _textAlignment;
- (instancetype)initWithFrame:(CGRect)f {
    if ((self = [super initWithFrame:f])) {
        _font = [UIFont systemFontOfSize:17]; _textColor = UIColor.labelColor; _numberOfLines = 1; _enabled = YES;
        _textAlignment = NSTextAlignmentNatural; _lineBreakMode = NSLineBreakByTruncatingTail; _minimumScaleFactor = 0;
        _shadowOffset = CGSizeMake(0, -1);
        self.userInteractionEnabled = NO;
        [self setContentHuggingPriority:251 forAxis:UILayoutConstraintAxisHorizontal];
        [self setContentHuggingPriority:251 forAxis:UILayoutConstraintAxisVertical];
    }
    return self;
}
- (void)_changed { [self invalidateIntrinsicContentSize]; isim_ui_set_needs_display(); }
- (void)setText:(NSString *)t { BOOL had = _attributedText != nil; _attributedText = nil; if (!had && (t == _text || [t isEqualToString:_text])) return; _text = [t copy]; [self _changed]; }
@synthesize attributedText = _attributedText;
- (void)setAttributedText:(NSAttributedString *)a {
    _attributedText = [a copy]; _text = [a.string copy];
    UIFont *f = a.length ? [a attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL] : nil;
    if (f) _font = f;                                   /* the label takes on the text's first font */
    [self _changed];
}
- (NSAttributedString *)attributedText {
    if (_attributedText) return _attributedText;
    if (!_text) return nil;
    return [[NSAttributedString alloc] initWithString:_text attributes:@{ NSFontAttributeName: _font, NSForegroundColorAttributeName: _textColor }];
}
/* Setting a font, colour, alignment or line break mode after the attributed text applies to all of it. Text without an
   attribute of its own is drawn with the label's, so only the attributes that are there change. */
- (void)_isim_replace:(NSAttributedStringKey)key with:(id (^)(id own))value {
    if (!_attributedText.length) return;
    __block NSMutableAttributedString *m = nil;
    [_attributedText enumerateAttribute:key inRange:NSMakeRange(0, _attributedText.length) options:0 usingBlock:^(id own, NSRange r, BOOL *stop) {
        if (!own) return;
        if (!m) m = [self->_attributedText mutableCopy];
        [m addAttribute:key value:value(own) range:r];
    }];
    if (m) _attributedText = [m copy];
}
/* a text size change: each part of an attributed text scales by its own font (nil: it stays as it is) */
- (void)_isim_mapFonts:(UIFont *(^)(UIFont *font))map {
    _font = map(_font) ?: _font;
    [self _isim_replace:NSFontAttributeName with:^id(UIFont *own) { return map(own) ?: own; }];
    [self _changed]; [self setNeedsLayout];
}
- (NSAttributedString *)_isim_ownAttributedText { return _attributedText; }
- (void)_isim_changeParagraphs:(void (^)(NSMutableParagraphStyle *style))change {
    [self _isim_replace:NSParagraphStyleAttributeName with:^id(NSParagraphStyle *own) {
        NSMutableParagraphStyle *style = [own mutableCopy]; change(style); return style;
    }];
}
/* a paragraph style in the attributed text says how lines break and are aligned, otherwise the label does */
- (NSParagraphStyle *)_isim_ownParagraph { return _attributedText.length ? [_attributedText attribute:NSParagraphStyleAttributeName atIndex:0 effectiveRange:NULL] : nil; }
- (NSTextAlignment)textAlignment { NSParagraphStyle *ps = [self _isim_ownParagraph]; return ps ? ps.alignment : _textAlignment; }
- (NSLineBreakMode)lineBreakMode { NSParagraphStyle *ps = [self _isim_ownParagraph]; return ps ? ps.lineBreakMode : _lineBreakMode; }
- (void)setLineBreakMode:(NSLineBreakMode)mode {
    if (mode == _lineBreakMode && !_attributedText.length) return;
    _lineBreakMode = mode;
    [self _isim_changeParagraphs:^(NSMutableParagraphStyle *style) { style.lineBreakMode = mode; }];
    [self _changed];
}
- (void)setAdjustsFontSizeToFitWidth:(BOOL)b { if (b == _adjustsFontSizeToFitWidth) return; _adjustsFontSizeToFitWidth = b; isim_ui_set_needs_display(); }
- (void)setMinimumScaleFactor:(CGFloat)s { if (s == _minimumScaleFactor) return; _minimumScaleFactor = s; isim_ui_set_needs_display(); }
- (void)setAllowsDefaultTighteningForTruncation:(BOOL)b { if (b == _allowsDefaultTighteningForTruncation) return; _allowsDefaultTighteningForTruncation = b; isim_ui_set_needs_display(); }
/* SwiftUI hyphenates words that are too long for the line, UIKit breaks them after any letter */
- (void)set_isimHyphenates:(BOOL)b { _swiftUIText = b; }
- (BOOL)_isimHyphenates { return _swiftUIText; }
- (IsimLabelStyle)_isim_labelStyle {
    switch (self.lineBreakMode) {
        case NSLineBreakByTruncatingHead: return IsimLabelText | IsimLabelTruncateHead;
        case NSLineBreakByTruncatingMiddle: return IsimLabelText | IsimLabelTruncateMiddle;
        case NSLineBreakByCharWrapping: return IsimLabelText | IsimLabelBreakCharacters;
        default: return IsimLabelText | (_swiftUIText ? IsimLabelHyphenates : 0);
    }
}
/* the label's text measured with its attributes when it has some; with the oversize sizing rule (iOS 17) the ink of
   tall scripts that reaches outside the line boxes is added. attributed: the attributed text, maybe scaled */
- (UIEdgeInsets)_isim_overhang:(CGFloat)maxw lines:(NSInteger)lines font:(UIFont *)f attributed:(NSAttributedString *)a {
    if (_sizingRule != UILetterformAwareSizingRuleOversize || !_text.length) return UIEdgeInsetsZero;
    return isim_ui_ink_overhang(a ?: self.attributedText, f, _textColor, maxw, lines);
}
- (CGSize)_isim_textSize:(CGFloat)maxw lines:(NSInteger)lines font:(UIFont *)f attributed:(NSAttributedString *)a {
    IsimLabelStyle style = [self _isim_labelStyle];
    return a ? isim_ui_measure_attributed_label(a, f, _textColor, maxw, lines, style) : isim_ui_measure_label(_text, f, maxw, lines, style);
}
- (CGSize)_isim_measure:(CGFloat)maxw lines:(NSInteger)lines font:(UIFont *)f {
    CGSize s = [self _isim_textSize:maxw lines:lines font:f attributed:_attributedText];
    UIEdgeInsets o = [self _isim_overhang:maxw lines:lines font:f attributed:_attributedText];
    s.height += o.top + o.bottom;
    return s;
}
- (void)setSizingRule:(UILetterformAwareSizingRule)r { if (r == _sizingRule) return; _sizingRule = r; [self _changed]; }
- (void)setBaselineAdjustment:(UIBaselineAdjustment)b { if (b == _baselineAdjustment) return; _baselineAdjustment = b; isim_ui_set_needs_display(); }
/* a truncated label shows its full text as a tooltip on iPad (UIToolTipInteraction, UIHover.m) */
- (void)setShowsExpansionTextWhenTruncated:(BOOL)b { _showsExpansionTextWhenTruncated = b; [self _isim_updateExpansion]; }
- (BOOL)_isim_truncated {
    if (!_text.length || self.bounds.size.width <= 0) return NO;
    CGSize size = self.bounds.size;
    CGFloat scale = [self _isim_scaleToFit:size];
    UIFont *f = scale_font(_font, scale); NSAttributedString *a = scale_text(_attributedText, scale);
    CGSize full = [self _isim_textSize:_numberOfLines == 1 ? 0 : size.width lines:0 font:f attributed:a];
    CGSize shown = [self _isim_textSize:_numberOfLines == 1 ? 0 : size.width lines:[self _isim_lines:size font:f attributed:a] font:f attributed:a];
    return full.width > size.width + 0.5 || full.height > shown.height + 0.5;
}
- (void)_isim_updateExpansion {
    static char k;
    UIToolTipInteraction *i = objc_getAssociatedObject(self, &k);
    BOOL want = _showsExpansionTextWhenTruncated && [self _isim_truncated];
    if (want && !i) { i = [[UIToolTipInteraction alloc] init]; objc_setAssociatedObject(self, &k, i, OBJC_ASSOCIATION_RETAIN_NONATOMIC); [self addInteraction:i]; self.userInteractionEnabled = YES; }
    i.defaultToolTip = want ? _text : nil;
}
- (void)layoutSubviews { [super layoutSubviews]; if (_showsExpansionTextWhenTruncated) [self _isim_updateExpansion]; }
- (void)setFont:(UIFont *)f {
    /* Even the current font, color or alignment can override an attributed run. */
    f = f ?: [UIFont systemFontOfSize:17];
    if (f == _font && !_attributedText.length) return;
    _font = f;
    [self _isim_replace:NSFontAttributeName with:^id(id own) { return f; }]; [self _changed];
}
- (void)setTextColor:(UIColor *)c {
    c = c ?: UIColor.labelColor;
    if (isim_ui_same_color(_textColor, c) && !_attributedText.length) return;
    _textColor = c;
    [self _isim_replace:NSForegroundColorAttributeName with:^id(id own) { return c; }]; isim_ui_set_needs_display();
}
- (void)setShadowColor:(UIColor *)c { if (isim_ui_same_color(_shadowColor, c)) return; _shadowColor = c; isim_ui_set_needs_display(); }
- (void)setShadowOffset:(CGSize)o {
    if (!CGSizeEqualToSize(o, _shadowOffset)) isim_ui_set_needs_display();
    _shadowOffset = o;
}
- (void)setTextAlignment:(NSTextAlignment)a {
    if (a == _textAlignment && !_attributedText.length) return;
    _textAlignment = a;
    [self _isim_changeParagraphs:^(NSMutableParagraphStyle *style) { style.alignment = a; }]; isim_ui_set_needs_display();
}
- (void)setNumberOfLines:(NSInteger)n { if (n == _numberOfLines) return; _numberOfLines = n; [self _changed]; }
- (void)setPreferredMaxLayoutWidth:(CGFloat)w {
    CGFloat old = _preferredMaxLayoutWidth; _preferredMaxLayoutWidth = w;
    if (w != old) [self _changed];
}
- (void)setEnabled:(BOOL)e { if (e == _enabled) return; _enabled = e; isim_ui_set_needs_display(); }
- (void)setHighlighted:(BOOL)h { if (h == _highlighted) return; _highlighted = h; isim_ui_set_needs_display(); }
- (void)setHighlightedTextColor:(UIColor *)c { if (isim_ui_same_color(_highlightedTextColor, c)) return; _highlightedTextColor = c; if (_highlighted) isim_ui_set_needs_display(); }
- (CGFloat)_wrapWidth {
    if (_numberOfLines == 1) return 0;
    if (_preferredMaxLayoutWidth > 0) return _preferredMaxLayoutWidth;
    /* like UIKit, wrap against the space the container offers, never against our own last width
     * (that would feed back and shrink the label on every pass) */
    for (UIView *s = self.superview; s; s = s.superview) {
        UIEdgeInsets pad = [s isKindOfClass:[UIStackView class]] && ((UIStackView *)s).layoutMarginsRelativeArrangement ? s.layoutMargins : UIEdgeInsetsZero;
        CGFloat w = s.bounds.size.width - pad.left - pad.right;
        if (w > 0) return w;
    }
    return UIScreen.mainScreen.bounds.size.width;
}
/* Whether the whole text has room at a scale: on the label's one line, or in its lines and height. */
- (BOOL)_isim_fits:(CGSize)size scale:(CGFloat)scale width:(CGFloat *)width {
    UIFont *f = scale_font(_font, scale); NSAttributedString *a = scale_text(_attributedText, scale);
    if (_numberOfLines == 1) {
        *width = [self _isim_textSize:0 lines:1 font:f attributed:a].width;
        return *width <= size.width + 0.01;                    /* Auto Layout's arithmetic can offer a hair less */
    }
    CGFloat all = [self _isim_textSize:size.width lines:0 font:f attributed:a].height;
    return (size.height <= 0 || all <= size.height + 0.5) &&
           (_numberOfLines <= 0 || all <= [self _isim_textSize:size.width lines:_numberOfLines font:f attributed:a].height + 0.01);
}
/* adjustsFontSizeToFitWidth: the largest scale, down to minimumScaleFactor, at which the text fits */
- (CGFloat)_isim_scaleToFit:(CGSize)size {
    CGFloat low = _minimumScaleFactor > 0 ? _minimumScaleFactor : 0.5, high = 1, wide, narrow;
    if (!_adjustsFontSizeToFitWidth || !_text.length || size.width <= 0 || low >= 1) return 1;
    if ([self _isim_fits:size scale:1 width:&wide]) return 1;
    BOOL one = _numberOfLines == 1;
    /* Modern single-line drawing uses quarter-point sizes. Searching in
       points and stopping within a pixel can skip the last size that fits. */
    if (one && isim_ui_glass()) {
        CGFloat units = 4 * _font.pointSize;
        if (!isfinite(units) || units < 1) return low;
        CGFloat lo = MAX(1, floor(units * low)), hi = ceil(units);
        while (hi - lo > 1) {
            CGFloat mid = floor(lo + (hi - lo) / 2);
            if (!(mid > lo && mid < hi)) break;
            if ([self _isim_fits:size scale:mid / units width:&narrow]) lo = mid;
            else hi = mid;
        }
        /* The minimum can lie between quarter points. Use it exactly
           if no larger step fits, as SwiftUI's fitted line does. */
        return MAX(low, lo / units);
    }
    if (![self _isim_fits:size scale:low width:&narrow]) return low;
    CGFloat pixel = 1 / isim_ui_device()->scale;
    for (int i = 0; i < 12 && (high - low) * _font.pointSize > (one ? 1.0 / 64 : 1.0 / 8); i++) {
        if (one && size.width - narrow < pixel) break;
        /* the width is nearly proportional to the size: start where a straight line would fit */
        CGFloat middle = one && i < 6 ? low + (high - low) * (size.width - narrow) / (wide - narrow) : (low + high) / 2, w = 0;
        if ([self _isim_fits:size scale:middle width:&w]) { low = middle; narrow = w; }
        else { high = middle; wide = w; }
    }
    return low;
}
/* the lines that are drawn: no more than are allowed, nor than have room in the label's height (at least one) */
- (NSInteger)_isim_lines:(CGSize)size font:(UIFont *)f attributed:(NSAttributedString *)a {
    if (_numberOfLines == 1 || size.height <= 0) return _numberOfLines;
    /* SwiftUI fits whole lines using fractional font metrics. The fallback font
       backend rounds the measured block up to whole points; don't lose its last line. */
    CGFloat room = size.height + (_swiftUIText && !a && isim_ui_glass() ? 1.0 : 0.5);
    if ([self _isim_textSize:size.width lines:_numberOfLines font:f attributed:a].height <= room) return _numberOfLines;
    NSInteger n = MAX(1, (NSInteger)(room / fmax(1, f.lineHeight)));
    if (_numberOfLines > 0) n = MIN(n, _numberOfLines);
    while (n > 1 && [self _isim_textSize:size.width lines:n font:f attributed:a].height > room) n--;
    while ((_numberOfLines <= 0 || n < _numberOfLines) && [self _isim_textSize:size.width lines:n + 1 font:f attributed:a].height <= room) n++;
    return n;
}
/* a label is as large as its text, which from iOS 26 is measured in whole pixels */
static CGSize label_size(CGSize s) { return isim_ui_glass() ? s : CGSizeMake(ceil(s.width), ceil(s.height)); }
- (CGSize)intrinsicContentSize {
    if (!_text.length) return CGSizeZero;
    CGSize s = [self _isim_measure:[self _wrapWidth] lines:_numberOfLines font:_font];
    return label_size(s);
}
- (CGSize)_isim_intrinsicSizeForWidth:(CGFloat)w {
    if (_numberOfLines == 1 || _preferredMaxLayoutWidth > 0 || w <= 0) return [self intrinsicContentSize];
    if (!_text.length) return CGSizeZero;
    CGSize s = [self _isim_measure:w lines:_numberOfLines font:_font];
    return label_size(s);
}
- (CGSize)sizeThatFits:(CGSize)size {
    /* SwiftUI text takes the width of the truncated line. A standalone
       single-line UIKit label still measures its ideal width. */
    CGFloat width = _numberOfLines == 1 && !(_swiftUIText && isim_ui_glass()) ? 0 : size.width;
    CGSize s = [self _isim_measure:width lines:_numberOfLines font:_font];
    return label_size(s);
}
- (CGRect)textRectForBounds:(CGRect)b limitedToNumberOfLines:(NSInteger)n {
    CGSize s = [self _isim_measure:n == 1 ? 0 : b.size.width lines:n font:_font];
    return CGRectMake(b.origin.x, b.origin.y, MIN(s.width, b.size.width), MIN(s.height, b.size.height));
}
/* allowsDefaultTighteningForTruncation: a one-line text a little too wide draws with its letters closer together
   (up to 5% of the font size per letter) before it is truncated */
- (NSAttributedString *)_isim_tightened:(CGFloat)width font:(UIFont *)f color:(UIColor *)c {
    if (!_allowsDefaultTighteningForTruncation || _numberOfLines != 1 || _attributedText || _text.length < 2 || self.lineBreakMode < NSLineBreakByTruncatingHead) return nil;
    CGFloat w = isim_ui_measure_label(_text, f, 0, 1, IsimLabelText).width;
    if (w <= width) return nil;
    CGFloat kern = fmax((width - w) / (CGFloat)(_text.length - 1), -0.05 * f.pointSize);
    return [[NSAttributedString alloc] initWithString:_text attributes:@{ NSFontAttributeName: f, NSForegroundColorAttributeName: c, NSKernAttributeName: @(kern) }];
}
/* from iOS 26 lines and baselines are drawn on whole pixels (isim_text_draw_box) */
static CGFloat on_line_pixel(CGFloat v) { CGFloat u = isim_ui_device()->scale; return isim_ui_glass() ? floor(v * u + 0.501) / u : v; }
/* the first baseline below the top of one line of the text, as it is drawn */
- (CGFloat)_isim_baseline:(UIFont *)f attributed:(NSAttributedString *)a {
    CGFloat baseline = 0.952 * f.pointSize;
    if (!isim_ui_glass() || a || f._isim_family) {
        NSAttributedString *s = a ?: [[NSAttributedString alloc] initWithString:_text attributes:@{ NSFontAttributeName: f }];
        void *layout = isim_tl_create(isim_ui_markup(s, f, _textColor, NULL, NULL).UTF8String, 0, 0, 0, 0, 0, NULL, NULL);
        int start, length; double box[4];
        isim_tl_line(layout, 0, &start, &length, box, &baseline);
        isim_tl_free(layout);
    }
    return on_line_pixel(baseline);
}
- (void)_isim_draw:(NSAttributedString *)a font:(UIFont *)f color:(UIColor *)c rect:(CGRect)r lines:(NSInteger)lines style:(IsimLabelStyle)style {
    CGFloat alpha = _enabled ? 1 : 0.4;
    if (a) isim_ui_draw_attributed_label(a, f, c, r, _textAlignment, lines, alpha, style);
    else isim_ui_draw_label(_text, f, c, r, _textAlignment, lines, alpha, style);
}
- (BOOL)_isim_usesWholePointTitleInset { return NO; }
/* SwiftUI keeps offscreen List rows mounted. Reject only the text draw,
   in the current context's coordinates, before computing the line count. */
static BOOL outside_text_clip(CGRect r, UIFont *font, NSString *text) {
    CGContextRef cg = isim_cg_current_context();
    if (!cg || !(r.size.height > 0 && r.size.width > 0)) return NO;
    CGRect clip = CGContextGetClipBoundingBox(cg);
    /* A short frame still draws one line. With explicit spacing each
       baseline step can also round up a pixel. Keep the full path for
       tiny type and tall paragraphs where that drift can accumulate. */
    CGFloat line = font.lineHeight;
    if (!(line >= 12 && r.size.height <= 16 * line)) return NO;
    CGFloat pad = 3 * line;
    if (!(CGRectGetMaxY(r) + pad < CGRectGetMinY(clip) || CGRectGetMinY(r) - pad > CGRectGetMaxY(clip))) return NO;
    /* Nonuniform or subpixel scaling can change wrapping at draw time. */
    CGAffineTransform m = CGContextGetCTM(cg);
    if (m.b || m.c || !(m.a >= 1 && fabs(m.d) == m.a)) return NO;
    /* Only Latin-1. Stacked combining marks and fallback fonts can escape
       ordinary line metrics. UTF-8 above U+00FF starts above 0xc3. */
    const unsigned char *p = (const unsigned char *)text.UTF8String;
    if (!p) return NO;
    while (*p && *p <= 0xc3) p++;
    return !*p;
}
- (void)drawTextInRect:(CGRect)r {
    if (!_text.length) return;
    /* Above the text optical size, drawing can register another font face. */
    if (_swiftUIText && !_attributedText && !_shadowColor && !_adjustsFontSizeToFitWidth &&
        _lineBreakMode == NSLineBreakByTruncatingTail && _sizingRule != UILetterformAwareSizingRuleOversize &&
        _font.pointSize <= 17 && !_font._isim_family && isim_ui_glass() && outside_text_clip(r, _font, _text)) return;
    UIColor *c = _highlighted && _highlightedTextColor ? _highlightedTextColor : _textColor;
    BOOL one = _numberOfLines == 1;
    CGFloat scale = [self _isim_scaleToFit:r.size];
    UIFont *f = scale_font(_font, scale);
    NSAttributedString *a = scale_text(_attributedText, scale);
    r = UIEdgeInsetsInsetRect(r, [self _isim_overhang:one ? 0 : r.size.width lines:_numberOfLines font:f attributed:a]);
    /* Glass labels centre a fitted line within the full line box. Menu actions
       round their top inset up to a point instead of the nearest display pixel. */
    if (scale < 1 && one && _baselineAdjustment != UIBaselineAdjustmentAlignCenters) {
        if (isim_ui_glass() && _baselineAdjustment == UIBaselineAdjustmentAlignBaselines) {
            if ([self _isim_usesWholePointTitleInset]) {
                CGFloat height = [self _isim_textSize:0 lines:1 font:f attributed:a].height;
                CGFloat spare = fmax(0, r.size.height - height);
                r.origin.y += fmin(spare, ceil(spare / 2 - 1e-6));
                r.size.height -= spare;
            }
        } else {
            /* shrunk text: keep the original line's baseline, or its top (the drawing centres the rect it is given) */
            CGFloat before = [self _isim_textSize:0 lines:1 font:_font attributed:_attributedText].height;
            CGFloat after = [self _isim_textSize:0 lines:1 font:f attributed:a].height;
            CGFloat top = on_line_pixel(fmax(0, (r.size.height - before) / 2));
            if (_baselineAdjustment == UIBaselineAdjustmentAlignBaselines) top += [self _isim_baseline:_font attributed:_attributedText] - [self _isim_baseline:f attributed:a];
            r = CGRectMake(r.origin.x, r.origin.y + top, r.size.width, after);
        }
    }
    NSAttributedString *tight = [self _isim_tightened:r.size.width font:f color:c];
    if (tight) a = tight;
    NSLineBreakMode mode = self.lineBreakMode;
    IsimLabelStyle style = [self _isim_labelStyle];
    NSInteger lines = [self _isim_lines:r.size font:f attributed:a];
    BOOL clipped = NO;
    if (mode < NSLineBreakByTruncatingHead && lines > 0) {
        /* no ellipsis: the whole text, laid out from the first visible line and cut off after the last. One line that clips
           runs on past the edge; lines that wrap end after the last word or character that fits */
        BOOL runs = one && mode == NSLineBreakByClipping;
        CGSize shown = [self _isim_textSize:one ? 0 : r.size.width lines:lines font:f attributed:a];
        CGSize all = [self _isim_textSize:runs ? 0 : r.size.width lines:0 font:f attributed:a];
        if (all.height > shown.height + 0.01 || (runs && all.width > r.size.width + 0.01)) {
            clipped = YES;
            CGFloat top = r.origin.y + on_line_pixel(fmax(0, (r.size.height - shown.height) / 2));
            isim_gfx_save();
            isim_gfx_clip_rounded(r.origin.x, top, r.size.width, shown.height, 0);
            CGFloat width = runs ? fmax(all.width, r.size.width) : r.size.width;
            r = CGRectMake(isim_ui_drawing_rtl ? CGRectGetMaxX(r) - width : r.origin.x, top, width, all.height);
            lines = 0; style &= ~IsimLabelText;            /* the words of the visible lines stay where they are */
        }
    }
    if (_shadowColor) {
        /* the text again in the shadow colour, offset, unblurred, under it */
        CGRect sr = CGRectOffset(r, _shadowOffset.width, _shadowOffset.height);
        NSMutableAttributedString *m = [a mutableCopy];
        [m removeAttribute:NSBackgroundColorAttributeName range:NSMakeRange(0, m.length)];
        [m addAttribute:NSForegroundColorAttributeName value:_shadowColor range:NSMakeRange(0, m.length)];
        [self _isim_draw:m font:f color:_shadowColor rect:sr lines:lines style:style];
    }
    [self _isim_draw:a font:f color:c rect:r lines:lines style:style];
    if (clipped) isim_gfx_restore();
}
- (void)_isim_drawContent { [self drawTextInRect:self.bounds]; }
- (NSString *)description { return [NSString stringWithFormat:@"%@; text = '%@'>", [[super description] substringToIndex:[super description].length - 1], _text]; }
@end

/* ================= UIAction ================= */
@interface UIAction ()
@property (nonatomic, copy) UIActionHandler handler;
@property (nonatomic, weak) id sender;
@end
@implementation UIMenuElement
- (instancetype)init { if ((self = [super init])) _title = @""; return self; }
- (id)copyWithZone:(NSZone *)z { return self; }
@end
@implementation UIAction
+ (instancetype)actionWithHandler:(UIActionHandler)h { UIAction *a = [self new]; a.handler = h; a.title = @""; return a; }
+ (instancetype)actionWithTitle:(NSString *)t image:(UIImage *)i identifier:(NSString *)ident handler:(UIActionHandler)h {
    UIAction *a = [self actionWithHandler:h]; a.title = t ?: @""; a.image = i; a.identifier = ident; return a;
}
+ (instancetype)actionWithTitle:(NSString *)t image:(UIImage *)i identifier:(NSString *)ident discoverabilityTitle:(NSString *)d
                     attributes:(UIMenuElementAttributes)attr state:(UIMenuElementState)st handler:(UIActionHandler)h {
    UIAction *a = [self actionWithTitle:t image:i identifier:ident handler:h]; a.attributes = attr; a.state = st; a.discoverabilityTitle = d; return a;
}
@end

/* ================= UIControl ================= */
@interface __IsimTargetAction : NSObject
@property (nonatomic, weak) id target;
@property (nonatomic) BOOL hasTarget;
@property (nonatomic) SEL action;
@property (nonatomic, strong) UIAction *uiAction;
@property (nonatomic) UIControlEvents events;
@end
@implementation __IsimTargetAction @end

@implementation UIControl { NSMutableArray<__IsimTargetAction *> *_ta; BOOL _tracking, _inside; CGPoint _start; }
- (instancetype)initWithFrame:(CGRect)f {
    if ((self = [super initWithFrame:f])) { _enabled = YES; _ta = [NSMutableArray array]; }
    return self;
}
- (instancetype)initWithFrame:(CGRect)f primaryAction:(UIAction *)a {
    if ((self = [self initWithFrame:f]) && a) [self addAction:a forControlEvents:UIControlEventPrimaryActionTriggered];
    return self;
}
- (UIControlState)state {
    return (_highlighted ? UIControlStateHighlighted : 0) | (_enabled ? 0 : UIControlStateDisabled) | (_selected ? UIControlStateSelected : 0);
}
- (void)setContentHorizontalAlignment:(UIControlContentHorizontalAlignment)a { if (a == _contentHorizontalAlignment) return; _contentHorizontalAlignment = a; [self setNeedsLayout]; }
- (void)setEnabled:(BOOL)e { _enabled = e; isim_ui_set_needs_display(); }
- (void)setSelected:(BOOL)s { _selected = s; isim_ui_set_needs_display(); }
- (void)setHighlighted:(BOOL)h { _highlighted = h; isim_ui_set_needs_display(); }
- (BOOL)isTracking { return _tracking; }
- (BOOL)isTouchInside { return _inside; }
- (void)addTarget:(id)target action:(SEL)action forControlEvents:(UIControlEvents)ev {
    __IsimTargetAction *t = [__IsimTargetAction new]; t.target = target; t.hasTarget = target != nil; t.action = action; t.events = ev;
    [_ta addObject:t];
}
- (void)removeTarget:(id)target action:(SEL)action forControlEvents:(UIControlEvents)ev {
    for (__IsimTargetAction *t in [_ta copy])
        if ((!target || t.target == target) && (!action || t.action == action) && (t.events & ev)) [_ta removeObjectIdenticalTo:t];
}
- (void)addAction:(UIAction *)a forControlEvents:(UIControlEvents)ev { __IsimTargetAction *t = [__IsimTargetAction new]; t.uiAction = a; t.events = ev; [_ta addObject:t]; }
- (void)removeAction:(UIAction *)a forControlEvents:(UIControlEvents)ev { for (__IsimTargetAction *t in [_ta copy]) if (t.uiAction == a && (t.events & ev)) [_ta removeObjectIdenticalTo:t]; }
- (NSSet *)allTargets { NSMutableSet *s = [NSMutableSet set]; for (__IsimTargetAction *t in _ta) if (t.target) [s addObject:t.target]; return s; }
- (UIControlEvents)allControlEvents { UIControlEvents e = 0; for (__IsimTargetAction *t in _ta) e |= t.events; return e; }
- (NSArray *)actionsForTarget:(id)target forControlEvent:(UIControlEvents)ev {
    NSMutableArray *a = [NSMutableArray array];
    for (__IsimTargetAction *t in _ta) if (t.target == target && (t.events & ev) && t.action) [a addObject:NSStringFromSelector(t.action)];
    return a.count ? a : nil;
}
/* iOS 14: an action run as the control's: the control is its sender */
- (void)sendAction:(UIAction *)action {
    if (!action) return;
    [action setSender:self];
    UIActionHandler h = [action valueForKey:@"handler"];
    if (h) h(action);
}
static char kControlSymbolAnimation;
- (BOOL)isSymbolAnimationEnabled { NSNumber *n = objc_getAssociatedObject(self, &kControlSymbolAnimation); return n ? n.boolValue : YES; }
- (void)setSymbolAnimationEnabled:(BOOL)e { objc_setAssociatedObject(self, &kControlSymbolAnimation, @(e), OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
- (void)sendAction:(SEL)action to:(id)target forEvent:(UIEvent *)event { [UIApplication.sharedApplication sendAction:action to:target from:self forEvent:event]; }
- (void)_isim_sendEvents:(UIControlEvents)ev withEvent:(UIEvent *)event {
    for (__IsimTargetAction *t in [_ta copy]) {
        if (!(t.events & ev)) continue;
        if (t.uiAction) { t.uiAction.sender = self; if (t.uiAction.handler) t.uiAction.handler(t.uiAction); }
        else if (t.hasTarget && !t.target) continue;     /* target was deallocated */
        else [self sendAction:t.action to:t.target forEvent:event];
    }
}
- (void)sendActionsForControlEvents:(UIControlEvents)ev { [self _isim_sendEvents:ev withEvent:nil]; }
- (BOOL)_isim_inside:(CGPoint)p { return CGRectContainsPoint(CGRectInset(self.bounds, -70, -70), p); }  /* UIKit-like touch slop */
- (BOOL)beginTrackingWithTouch:(UITouch *)touch withEvent:(UIEvent *)event { return YES; }
- (BOOL)continueTrackingWithTouch:(UITouch *)touch withEvent:(UIEvent *)event { return YES; }
- (void)endTrackingWithTouch:(UITouch *)touch withEvent:(UIEvent *)event {}
- (void)cancelTrackingWithEvent:(UIEvent *)event {}
- (void)touchesBegan:(NSSet *)touches withEvent:(UIEvent *)e {
    if (!_enabled) return;
    _tracking = YES; _inside = YES; _start = [touches.anyObject locationInView:self];
    self.highlighted = YES;
    [self _isim_sendEvents:UIControlEventTouchDown withEvent:e];
    if (![self beginTrackingWithTouch:touches.anyObject withEvent:e]) _tracking = NO;
}
- (void)touchesMoved:(NSSet *)touches withEvent:(UIEvent *)e {
    if (!_tracking) return;
    if (![self continueTrackingWithTouch:touches.anyObject withEvent:e]) { _tracking = NO; self.highlighted = NO; return; }
    BOOL inside = [self _isim_inside:[touches.anyObject locationInView:self]];
    if (inside != _inside) [self _isim_sendEvents:inside ? UIControlEventTouchDragEnter : UIControlEventTouchDragExit withEvent:e];
    _inside = inside; self.highlighted = inside;
    [self _isim_sendEvents:inside ? UIControlEventTouchDragInside : UIControlEventTouchDragOutside withEvent:e];
}
- (void)touchesEnded:(NSSet *)touches withEvent:(UIEvent *)e {
    if (!_tracking) return;
    _tracking = NO; self.highlighted = NO;
    [self endTrackingWithTouch:touches.anyObject withEvent:e];
    BOOL inside = [self _isim_inside:[touches.anyObject locationInView:self]];
    if (inside) { [self _isim_touchUpInside]; [self _isim_sendEvents:UIControlEventTouchUpInside | UIControlEventPrimaryActionTriggered withEvent:e]; }
    else [self _isim_sendEvents:UIControlEventTouchUpOutside withEvent:e];
}
- (void)touchesCancelled:(NSSet *)touches withEvent:(UIEvent *)e {
    if (!_tracking) return;
    _tracking = NO; self.highlighted = NO;
    [self cancelTrackingWithEvent:e];
    [self _isim_sendEvents:UIControlEventTouchCancel withEvent:e];
}
- (void)_isim_touchUpInside {}
- (NSMutableArray *)_isim_handlers { return _ta; }
@end

/* ================= UISymbolContentTransition (iOS 26) ================= */
@implementation UISymbolContentTransition
- (instancetype)initWithIsimKind:(NSInteger)kind direction:(NSInteger)direction speed:(double)speed box:(id)box {
    if ((self = [super init])) { __isim_effectKind = kind; __isim_effectDirection = direction; __isim_effectSpeed = speed > 0 ? speed : 1; __isim_box = box; }
    return self;
}
- (id)copyWithZone:(NSZone *)z { return self; }     /* immutable */
@end

/* ================= UIButtonConfiguration ================= */
typedef NS_ENUM(NSInteger, IsimButtonStyle) { IsimPlain, IsimTinted, IsimGray, IsimFilled, IsimBordered,
    IsimGlass, IsimProminentGlass, IsimClearGlass, IsimProminentClearGlass };   /* glass: iOS 26 */
@interface UIButtonConfiguration ()
@property (nonatomic) IsimButtonStyle style;
@end
@implementation UIButtonConfiguration
+ (instancetype)_style:(IsimButtonStyle)s { UIButtonConfiguration *c = [self new]; c.style = s; c.cornerStyle = UIButtonConfigurationCornerStyleDynamic; c.contentInsets = NSDirectionalEdgeInsetsMake(7, 12, 7, 12); c.imagePadding = 0; c.imagePlacement = NSDirectionalRectEdgeLeading; return c; }
+ (instancetype)plainButtonConfiguration { return [self _style:IsimPlain]; }
+ (instancetype)tintedButtonConfiguration { return [self _style:IsimTinted]; }
+ (instancetype)grayButtonConfiguration { return [self _style:IsimGray]; }
+ (instancetype)filledButtonConfiguration { return [self _style:IsimFilled]; }
+ (instancetype)borderlessButtonConfiguration { return [self _style:IsimPlain]; }
+ (instancetype)borderedButtonConfiguration { return [self _style:IsimGray]; }
+ (instancetype)borderedTintedButtonConfiguration { return [self _style:IsimTinted]; }
+ (instancetype)borderedProminentButtonConfiguration { return [self _style:IsimFilled]; }
+ (instancetype)glassButtonConfiguration { UIButtonConfiguration *c = [self _style:IsimGlass]; c.cornerStyle = UIButtonConfigurationCornerStyleCapsule; return c; }     /* (the same insets as the others) */
+ (instancetype)prominentGlassButtonConfiguration { UIButtonConfiguration *c = [self glassButtonConfiguration]; c.style = IsimProminentGlass; return c; }
+ (instancetype)clearGlassButtonConfiguration { UIButtonConfiguration *c = [self glassButtonConfiguration]; c.style = IsimClearGlass; return c; }
+ (instancetype)prominentClearGlassButtonConfiguration { UIButtonConfiguration *c = [self glassButtonConfiguration]; c.style = IsimProminentClearGlass; return c; }
- (id)copyWithZone:(NSZone *)z {
    UIButtonConfiguration *c = [UIButtonConfiguration _style:_style];
    c.title = _title; c.subtitle = _subtitle; c.image = _image; c.baseForegroundColor = _baseForegroundColor; c.baseBackgroundColor = _baseBackgroundColor;
    c.cornerStyle = _cornerStyle; c.buttonSize = _buttonSize; c.contentInsets = _contentInsets; c.imagePadding = _imagePadding;
    c.attributedTitle = _attributedTitle; c.attributedSubtitle = _attributedSubtitle; c.showsActivityIndicator = _showsActivityIndicator;
    c.imagePlacement = _imagePlacement; c.titlePadding = _titlePadding; c.titleAlignment = _titleAlignment;
    c.symbolContentTransition = _symbolContentTransition;
    [self _isim_copyExtrasTo:c];
    return c;
}
- (NSDirectionalEdgeInsets)_isim_defaultContentInsets { return _style >= IsimGlass ? NSDirectionalEdgeInsetsMake(10, 16, 10, 16) : NSDirectionalEdgeInsetsMake(7, 12, 7, 12); }
@end

/* ================= UIButton ================= */
/* the menu (of a menu tree) holding an action */
static UIMenu *menu_holding(UIMenu *m, UIAction *a) {
    for (UIMenuElement *e in m.children) {
        if (e == a) return m;
        if ([e isKindOfClass:[UIMenu class]]) { UIMenu *f = menu_holding((UIMenu *)e, a); if (f) return f; }
    }
    return nil;
}
static void leaves(UIMenu *m, NSMutableArray *out) { for (UIMenuElement *e in m.children) { if ([e isKindOfClass:[UIMenu class]]) leaves((UIMenu *)e, out); else if ([e isKindOfClass:[UIAction class]]) [out addObject:e]; } }
/* an action chosen from a menu: in a single-selection menu (or a pop-up button's menu) it becomes the checked one */
void isim_ui_menu_chose(UIView *source, UIAction *a) {
    if ([source isKindOfClass:[UICollectionViewListCell class]]) { isim_ui_list_popup_chose((UICollectionViewListCell *)source, a); return; }
    if (![source isKindOfClass:[UIButton class]]) return;
    UIButton *b = (UIButton *)source;
    UIMenu *holder = menu_holding(b.menu, a);
    BOOL popup = b.changesSelectionAsPrimaryAction && b.showsMenuAsPrimaryAction;
    if (!holder || (!popup && !(holder.options & UIMenuOptionsSingleSelection))) return;
    NSMutableArray *all = [NSMutableArray array]; leaves(popup ? b.menu : holder, all);
    for (UIAction *x in all) x.state = x == a ? UIMenuElementStateOn : UIMenuElementStateOff;
    if (popup) { NSLog(@"isim: pop-up button shows %@", a.title); [b invalidateIntrinsicContentSize]; [b setNeedsUpdateConfiguration]; isim_ui_set_needs_display(); }
}
/* button contents stand on whole points, from iOS 26 on whole pixels; a title half a pixel off goes to the one above */
static CGFloat button_unit(void) { return isim_ui_glass() ? isim_ui_device()->scale : 1; }
static CGFloat text_up(CGFloat v) { CGFloat u = button_unit(); return ceil(v * u - (u > 1 ? 0.02 : 0)) / u; }
static CGFloat on_pixel(CGFloat v) { CGFloat u = button_unit(); return round(v * u) / u; }
static CGFloat halves_down(CGFloat v) { CGFloat u = button_unit(); return isim_ui_glass() ? ceil(v * u - .51) / u : round(v * u) / u; }
static CGFloat title_top(CGRect r, CGFloat h) {
    CGFloat y = r.origin.y + (r.size.height - h) / 2;
    return isim_ui_glass() ? floor(y * button_unit() + 0.02) / button_unit() : y;
}
@implementation UIButton { NSMutableDictionary<NSNumber *, NSString *> *_titles; NSMutableDictionary<NSNumber *, UIColor *> *_colors; UILabel *_label;
    NSMutableDictionary<NSNumber *, UIImage *> *_images; NSMutableDictionary<NSNumber *, UIImageSymbolConfiguration *> *_symbolConfigs;
    NSMutableDictionary<NSNumber *, UIImage *> *_backgrounds; NSMutableDictionary<NSNumber *, UIColor *> *_shadowColors;
    BOOL _needsConfigUpdate, _configShown; UIActivityIndicatorView *_spinner;
    UIImage *_transFrom, *_configImage; double _transStart; CADisplayLink *_transLink; BOOL _held; UIImageView *_imageView; }
@dynamic adjustsImageSizeForAccessibilityContentSizeCategory;      /* UIAccessibilityExtras.m */
/* configuration updates: state changes, setNeedsUpdateConfiguration, and the first time the button shows */
- (void)updateConfiguration { if (_configurationUpdateHandler) _configurationUpdateHandler(self); }
- (void)setNeedsUpdateConfiguration {
    if (!_configuration && !_configurationUpdateHandler) { isim_ui_set_needs_display(); return; }
    _needsConfigUpdate = YES; [self setNeedsLayout]; isim_ui_set_needs_layout();
}
- (void)setConfigurationUpdateHandler:(UIButtonConfigurationUpdateHandler)h { _configurationUpdateHandler = [h copy]; [self setNeedsUpdateConfiguration]; }
- (void)setHighlighted:(BOOL)h {
    BOOL was = self.highlighted; [super setHighlighted:h];
    if (was != h && _automaticallyUpdatesConfiguration) [self setNeedsUpdateConfiguration];
    /* held: a touch that stays down on the button for half a second (iOS 15's isHeld); ends with the touch */
    if (h && !was) [self performSelector:@selector(_isim_holdCheck) withObject:nil afterDelay:0.5];
    else if (!h) {
        [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(_isim_holdCheck) object:nil];
        if (_held) { _held = NO; [self setNeedsUpdateConfiguration]; }
    }
}
- (void)_isim_holdCheck {
    if (!self.highlighted || !self.tracking || _held) return;
    _held = YES;
    [self setNeedsUpdateConfiguration];
}
- (BOOL)isHeld { return _held; }
- (void)setSelected:(BOOL)s { BOOL was = self.selected; [super setSelected:s]; if (was != s && _automaticallyUpdatesConfiguration) [self setNeedsUpdateConfiguration]; }
- (void)setEnabled:(BOOL)e { BOOL was = self.enabled; [super setEnabled:e]; if (was != e && _automaticallyUpdatesConfiguration) [self setNeedsUpdateConfiguration]; }
- (void)didMoveToWindow { [super didMoveToWindow]; if (self.window && !_configShown) { _configShown = YES; if (_configuration || _configurationUpdateHandler) [self setNeedsUpdateConfiguration]; } }
- (void)layoutSubviews {
    [super layoutSubviews];
    if (_needsConfigUpdate) { _needsConfigUpdate = NO; [self updateConfiguration]; }
    [self _isim_syncImageView];
    /* the configuration's activity indicator, where the image goes */
    BOOL spin = _configuration.showsActivityIndicator;
    if (spin && !_spinner) { _spinner = [[UIActivityIndicatorView alloc] initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleMedium]; _spinner.userInteractionEnabled = NO; _spinner.accessibilityIdentifier = @"isim-button-activity"; [self addSubview:_spinner]; }
    if (_spinner) {
        _spinner.hidden = !spin;
        if (spin) { UIConfigurationColorTransformer ct = _configuration.activityIndicatorColorTransformer; _spinner.color = ct ? ct([self _fg]) : [self _fg]; CGRect r = [self _isim_imageRect]; _spinner.frame = r; [_spinner startAnimating]; } else [_spinner stopAnimating];
    }
}
- (void)_isim_touchUpInside {
    if (self.changesSelectionAsPrimaryAction && !(self.showsMenuAsPrimaryAction && self.menu)) self.selected = !self.selected;      /* toggle buttons (iOS 15) */
    if (self.showsMenuAsPrimaryAction && self.menu) [self _isim_presentMenu:self.menu fromRect:self.bounds];
}
+ (instancetype)buttonWithType:(UIButtonType)t { UIButton *b = [[self alloc] initWithFrame:CGRectZero]; b->_buttonType = t; [b _isim_applyType]; return b; }
+ (instancetype)buttonWithType:(UIButtonType)t primaryAction:(UIAction *)action {
    UIButton *b = [self buttonWithType:t];
    if (action) { if (action.title.length) [b setTitle:action.title forState:UIControlStateNormal]; if (action.image) [b setImage:action.image forState:UIControlStateNormal];
                  [b addAction:action forControlEvents:UIControlEventPrimaryActionTriggered]; }
    return b;
}
+ (instancetype)systemButtonWithPrimaryAction:(UIAction *)a {
    UIButton *b = [self buttonWithType:UIButtonTypeSystem];
    if (a) { [b addAction:a forControlEvents:UIControlEventPrimaryActionTriggered]; [b setTitle:a.title forState:UIControlStateNormal]; }
    return b;
}
+ (instancetype)buttonWithConfiguration:(UIButtonConfiguration *)c primaryAction:(UIAction *)a {
    UIButton *b = [self buttonWithType:UIButtonTypeSystem];
    if (a && (a.title.length || a.image) && !c.title && !c.image) { c = [c copy]; c.title = a.title.length ? a.title : nil; c.image = a.image; }   /* like UIKit: the action's title/image */
    b.configuration = c;
    if (a) [b addAction:a forControlEvents:UIControlEventPrimaryActionTriggered];
    return b;
}
- (instancetype)initWithFrame:(CGRect)f {
    if ((self = [super initWithFrame:f])) {
        _titles = [NSMutableDictionary dictionary]; _colors = [NSMutableDictionary dictionary]; _images = [NSMutableDictionary dictionary]; _symbolConfigs = [NSMutableDictionary dictionary];
        _automaticallyUpdatesConfiguration = YES;
        _label = [[UILabel alloc] initWithFrame:CGRectZero];
        _label.textAlignment = NSTextAlignmentCenter;
        _label.font = [UIFont systemFontOfSize:15];
        _buttonType = UIButtonTypeCustom;
        [self _isim_applyType];
    }
    return self;
}
- (void)_isim_applyType {
    if (_buttonType == UIButtonTypeCustom) _label.font = [UIFont systemFontOfSize:15];
}
- (UILabel *)titleLabel { return _label; }
/* the image view: the current image at the frame the button draws it in. The button draws the image itself, as it
   draws its title label; the image view's isHidden and alpha apply to it */
- (UIImageView *)imageView {
    if (!_imageView) { _imageView = [[UIImageView alloc] initWithFrame:CGRectZero]; _imageView.userInteractionEnabled = NO; }
    [self _isim_syncImageView];
    return _imageView;
}
- (void)_isim_syncImageView {
    if (!_imageView) return;
    UIImage *img = _configuration.showsActivityIndicator ? nil : self.currentImage;
    if (_imageView.image != img) _imageView.image = img;
    CGRect r = img ? [self _isim_imageRect] : CGRectZero;
    if (!CGRectEqualToRect(_imageView.frame, r)) _imageView.frame = r;
}
- (void)setConfiguration:(UIButtonConfiguration *)c {
    /* the image of the configuration set last time (a configuration read back from the button and changed is the same
       object here, so its own image is already the new one) */
    UIImage *old = _configImage;
    _configuration = [c copy];
    UIImage *now = _configImage = _configuration.image;
    /* iOS 26 symbolContentTransition: a different symbol image animates in (only on screen) */
    BOOL changed = old && now && old != now && !(old._isim_symbolName && [old._isim_symbolName isEqualToString:now._isim_symbolName]);
    if (_configuration.symbolContentTransition && changed && self.window) [self _isim_startSymbolTransitionFrom:old];
    [self invalidateIntrinsicContentSize]; [self setNeedsLayout]; isim_ui_set_needs_display();
}
- (void)_isim_startSymbolTransitionFrom:(UIImage *)old {
    _transFrom = old; _transStart = CACurrentMediaTime();
    NSLog(@"isim: symbol content transition %@ -> %@", old._isim_symbolName ?: @"image", _configuration.image._isim_symbolName ?: @"image");
    if (!_transLink) { _transLink = [CADisplayLink _isim_displayLinkWithWeakTarget:self selector:@selector(_isim_transitionTick:)]; [_transLink addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes]; }
}
- (void)_isim_transitionTick:(CADisplayLink *)l {
    if ([self _isim_transitionProgress] >= 1) { [_transLink invalidate]; _transLink = nil; _transFrom = nil; _transStart = 0; }
    isim_ui_set_needs_display();
}
- (double)_isim_transitionProgress {
    if (_transStart <= 0) return 1;
    return (CACurrentMediaTime() - _transStart) * _configuration.symbolContentTransition._isim_effectSpeed / 0.4;
}
/* the image, or mid-transition (like an image view's replace effect): the old symbol shrinks and fades out, then the new
   one grows in, both nudged along the transition's direction */
- (void)_isim_drawImage:(UIImage *)img inRect:(CGRect)r tint:(UIColor *)tint alpha:(double)a {
    if (_imageView) { if (_imageView.hidden) return; a *= _imageView.alpha; }
    double u = [self _isim_transitionProgress];
    if (u >= 1 || !_transFrom) { [img _isim_drawInRect:r tint:tint alpha:a]; return; }
    BOOL first = u < 0.5; double x = first ? u * 2 : (u - 0.5) * 2, h = x * x * (3 - 2 * x);
    UIImage *show = first ? _transFrom : img;
    double k = first ? 1 - 0.4 * h : 0.6 + 0.4 * h, al = first ? 1 - h : h, dir = _configuration.symbolContentTransition._isim_effectDirection;
    double dy = first ? dir * -4 * h : dir * 4 * (1 - h);
    CGSize sz = show.size; CGFloat cx = CGRectGetMidX(r), cy = CGRectGetMidY(r) + dy;
    [show _isim_drawInRect:CGRectMake(cx - sz.width * k / 2, cy - sz.height * k / 2, sz.width * k, sz.height * k) tint:tint alpha:a * al];
}
- (void)setContentEdgeInsets:(UIEdgeInsets)i { _contentEdgeInsets = i; [self invalidateIntrinsicContentSize]; }
- (void)setTitle:(NSString *)t forState:(UIControlState)s {
    NSString *old = _titles[@(s)];
    if (old == t || [old isEqualToString:t]) return;
    if (t) _titles[@(s)] = [t copy]; else [_titles removeObjectForKey:@(s)];
    [self invalidateIntrinsicContentSize]; isim_ui_set_needs_display();
}
- (void)setTitleColor:(UIColor *)c forState:(UIControlState)s { if (c) _colors[@(s)] = c; else [_colors removeObjectForKey:@(s)]; isim_ui_set_needs_display(); }
- (void)setImage:(UIImage *)i forState:(UIControlState)s {
    if (i) _images[@(s)] = i; else [_images removeObjectForKey:@(s)];
    [self invalidateIntrinsicContentSize]; isim_ui_set_needs_display();
}
- (UIImage *)imageForState:(UIControlState)s { return _images[@(s)] ?: _images[@(UIControlStateNormal)]; }
- (void)setBackgroundImage:(UIImage *)i forState:(UIControlState)s {
    if (!_backgrounds) _backgrounds = [NSMutableDictionary dictionary];
    if (i) _backgrounds[@(s)] = i; else [_backgrounds removeObjectForKey:@(s)];
    isim_ui_set_needs_display();
}
- (UIImage *)backgroundImageForState:(UIControlState)s { return _backgrounds[@(s)] ?: _backgrounds[@(UIControlStateNormal)]; }
/* what the button itself set for a state (UIAppearance does not override it) */
- (UIColor *)_isim_explicitTitleColorForState:(UIControlState)s { return _colors[@(s)]; }
- (UIImage *)_isim_explicitBackgroundImageForState:(UIControlState)s { return _backgrounds[@(s)]; }
- (UIColor *)_isim_explicitTitleShadowColorForState:(UIControlState)s { return _shadowColors[@(s)]; }
- (UIImage *)currentBackgroundImage { return [self backgroundImageForState:self.state]; }
- (void)setTitleShadowColor:(UIColor *)c forState:(UIControlState)s {
    if (!_shadowColors) _shadowColors = [NSMutableDictionary dictionary];
    if (c) _shadowColors[@(s)] = c; else [_shadowColors removeObjectForKey:@(s)];
}
- (UIColor *)titleShadowColorForState:(UIControlState)s { return _shadowColors[@(s)] ?: _shadowColors[@(UIControlStateNormal)]; }
- (void)setPreferredSymbolConfiguration:(UIImageSymbolConfiguration *)c forImageInState:(UIControlState)s {
    if (c) _symbolConfigs[@(s)] = c; else [_symbolConfigs removeObjectForKey:@(s)];
    [self invalidateIntrinsicContentSize]; isim_ui_set_needs_display();
}
- (UIImageSymbolConfiguration *)_isim_symbolConfigurationForState:(UIControlState)s { return _symbolConfigs[@(s)] ?: _symbolConfigs[@(UIControlStateNormal)]; }
/* setting a menu turns on the context menu interaction (a long press shows it) */
- (void)setMenu:(UIMenu *)m { _menu = [m copy]; self.contextMenuInteractionEnabled = m != nil; }
/* iOS 26: a system button without a title shows a large symbol of body text, and is as large as that */
- (BOOL)_isim_onlySymbol { return isim_ui_glass() && !_configuration && _buttonType == UIButtonTypeSystem && !self.currentTitle.length && !self.currentAttributedTitle.length && [self imageForState:self.state].symbolImage; }
- (UIImage *)currentImage {
    UIImage *i = _configuration.image ?: [self imageForState:self.state];
    UIImageSymbolConfiguration *c = [self _isim_symbolConfigurationForState:self.state] ?: _configuration.preferredSymbolConfigurationForImage;
    if (c && i.symbolImage) i = [i imageByApplyingSymbolConfiguration:c];
    else if (i.symbolImage && !i.symbolConfiguration) {
        UIFont *font = [self _font];
        /* a configured button's symbol is the large one, unless its own configuration says otherwise */
        UIImageSymbolScale scale = _configuration && isim_ui_glass() ? UIImageSymbolScaleLarge : UIImageSymbolScaleDefault;
        if ([self _isim_onlySymbol]) { font = [UIFont systemFontOfSize:17]; scale = UIImageSymbolScaleLarge; }
        i = [i imageByApplyingSymbolConfiguration:[UIImageSymbolConfiguration configurationWithFont:font scale:scale]];
    }
    return i;
}
- (NSString *)titleForState:(UIControlState)s { return _titles[@(s)] ?: _titles[@(UIControlStateNormal)]; }
- (UIColor *)titleColorForState:(UIControlState)s {
    UIColor *c = _colors[@(s)] ?: _colors[@(UIControlStateNormal)];
    if (c) return c;
    if (_buttonType == UIButtonTypeSystem) return (s & UIControlStateDisabled) ? UIColor.tertiaryLabelColor : self.tintColor;
    return UIColor.whiteColor;
}
- (NSString *)currentTitle { return _configuration.attributedTitle.string ?: _configuration.title ?: [self _isim_popupTitle] ?: self.currentAttributedTitle.string ?: [self titleForState:self.state]; }
/* a pop-up button (a menu as its primary action that changes selection) shows its selected item's title (the first
   item's when none is selected) */
- (NSString *)_isim_popupTitle {
    if (!self.menu || !self.showsMenuAsPrimaryAction || !self.changesSelectionAsPrimaryAction) return nil;
    NSMutableArray<UIAction *> *all = [NSMutableArray array]; leaves(self.menu, all);
    for (UIAction *x in all) if (x.state == UIMenuElementStateOn) return x.title;
    return all.firstObject.title;
}
/* the attributed title drawn: the configuration's, else (without a configuration) the state's */
- (NSAttributedString *)_isim_attributedTitle { return _configuration ? _configuration.attributedTitle : self.currentAttributedTitle; }
- (UIColor *)currentTitleColor { return [self titleColorForState:self.state]; }
- (void)tintColorDidChange { isim_ui_set_needs_display(); }

/* configuration-derived appearance */
- (UIFont *)_font { return _configuration ? [UIFont systemFontOfSize:_configuration.buttonSize == UIButtonConfigurationSizeLarge ? 20 : _configuration.buttonSize == UIButtonConfigurationSizeSmall ? 15 : _configuration.buttonSize == UIButtonConfigurationSizeMini ? 12 : 17] : _label.font; }
- (UIEdgeInsets)_insets {
    if (!_configuration) return _contentEdgeInsets;
    NSDirectionalEdgeInsets d = _configuration.contentInsets;
    UIImage *ind = [self _isim_indicatorImage];
    CGFloat trailing = d.trailing + (ind ? ind.size.width + 6 : 0);
    return [self _isim_isRTL] ? UIEdgeInsetsMake(d.top, trailing, d.bottom, d.leading) : UIEdgeInsetsMake(d.top, d.leading, d.bottom, trailing);
}
/* the pop-up indicator after the title: asked for, or automatic for a menu button that changes its selection */
- (UIImage *)_isim_indicatorImage {
    UIButtonConfigurationIndicator k = _configuration.indicator;
    BOOL show = k == UIButtonConfigurationIndicatorPopup || (k == UIButtonConfigurationIndicatorAutomatic && self.menu && self.showsMenuAsPrimaryAction && self.changesSelectionAsPrimaryAction);
    if (!_configuration || !show) return nil;
    return [UIImage systemImageNamed:@"chevron.up.chevron.down" withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:[self _font].pointSize * 0.75 weight:UIImageSymbolWeightSemibold]];
}
/* the configuration's title / subtitle attributes, through its transformers */
- (NSDictionary *)_isim_textAttributes:(BOOL)subtitle {
    NSDictionary *a = @{ NSFontAttributeName: subtitle ? [self _isim_subtitleFont] : [self _font], NSForegroundColorAttributeName: [self _fg] };
    UIConfigurationTextAttributesTransformer t = subtitle ? _configuration.subtitleTextAttributesTransformer : _configuration.titleTextAttributesTransformer;
    return t ? (t(a) ?: a) : a;
}
- (UIFont *)_isim_titleFont { if (!_configuration.titleTextAttributesTransformer) return [self _font]; UIFont *f = [self _isim_textAttributes:NO][NSFontAttributeName]; return [f isKindOfClass:[UIFont class]] ? f : [self _font]; }
- (UIColor *)_isim_titleColor { if (!_configuration.titleTextAttributesTransformer) return [self _fg]; UIColor *c = [self _isim_textAttributes:NO][NSForegroundColorAttributeName]; return [c isKindOfClass:[UIColor class]] ? c : [self _fg]; }
- (UIFont *)_isim_subtitleFont { return [UIFont systemFontOfSize:fmax(9, [self _font].pointSize - 2)]; }
- (BOOL)_isim_hasSubtitle { return _configuration && (_configuration.attributedSubtitle.length || _configuration.subtitle.length); }
- (CGSize)_isim_subtitleSize {
    if (_configuration.attributedSubtitle.length) return isim_ui_measure_attributed(_configuration.attributedSubtitle, [self _isim_subtitleFont], [self _fg], 0, 1);
    NSDictionary *a = [self _isim_textAttributes:YES];
    return isim_ui_measure(_configuration.subtitle, a[NSFontAttributeName], 0, 1);
}
- (CGFloat)_isim_subtitleGap { return _configuration.titlePadding > 0 ? _configuration.titlePadding : 2; }
- (UIColor *)_isim_imageTint { UIConfigurationColorTransformer t = _configuration.imageColorTransformer; return t ? t([self _fg]) : [self _fg]; }
/* a selected toggle looks tinted (plain, gray), or filled (tinted) */
- (BOOL)_isim_selectionLook {
    IsimButtonStyle s = _configuration.style;
    return _configuration && self.selected && _configuration.automaticallyUpdateForSelection && (s == IsimPlain || s == IsimGray || s == IsimTinted || s == IsimBordered);
}
- (UIColor *)_fg {
    if (!_configuration) return self.currentTitleColor;
    if (!self.enabled) return UIColor.tertiaryLabelColor;
    if (_configuration.baseForegroundColor) return _configuration.baseForegroundColor;
    if ([self _isim_selectionLook]) return _configuration.style == IsimTinted ? UIColor.whiteColor : self.tintColor;
    if (_configuration.style == IsimGlass) return isim_ui_glass_ink();
    if (_configuration.style == IsimClearGlass || (_configuration.style == IsimGray && isim_ui_glass())) return UIColor.labelColor;   /* glass glyphs are monochrome */
    return _configuration.style == IsimFilled || _configuration.style == IsimProminentGlass || _configuration.style == IsimProminentClearGlass ? UIColor.whiteColor : self.tintColor;
}
- (BOOL)_isim_glassStyle { IsimButtonStyle s = _configuration.style; return _configuration && s >= IsimGlass; }
- (UIColor *)_bg {
    if (!_configuration) return nil;
    UIColor *base = _configuration.baseBackgroundColor;
    if ([self _isim_selectionLook]) return _configuration.style == IsimTinted ? (base ?: self.tintColor) : [(base ?: self.tintColor) colorWithAlphaComponent:0.15];
    switch (_configuration.style) {
    case IsimFilled: return self.enabled ? (base ?: self.tintColor) : UIColor.tertiarySystemFillColor;
    case IsimTinted: return [(base ?: self.tintColor) colorWithAlphaComponent:!isim_ui_glass() ? .15 : isim_ui_style() == UIUserInterfaceStyleDark ? .25 : .18];
    case IsimGray: case IsimBordered: return base ?: (isim_ui_glass() ? UIColor.secondarySystemFillColor : UIColor.tertiarySystemFillColor);
    default: return base;
    }
}
- (CGFloat)_radius:(CGSize)sz {
    if (!_configuration) return self.layer.cornerRadius;
    switch (_configuration.cornerStyle) {
    case UIButtonConfigurationCornerStyleCapsule: return sz.height / 2;
    case UIButtonConfigurationCornerStyleSmall: return 4;
    case UIButtonConfigurationCornerStyleLarge: return 12;
    case UIButtonConfigurationCornerStyleFixed: return self.layer.cornerRadius;
    default: return isim_ui_glass() && _configuration.style != IsimPlain ? MIN(17, sz.height / 2) : 8;   /* a capsule at the default height; taller buttons keep its corners */
    }
}
- (CGFloat)_imagePadding { return _configuration ? (_configuration.imagePadding ?: 6) : 0; }
/* the room a configured button this wide leaves its title, which wraps in it; 0: any */
- (CGFloat)_isim_titleRoom:(CGFloat)width {
    if (!_configuration || width <= 0) return 0;
    UIEdgeInsets in = [self _insets]; CGFloat room = width - in.left - in.right;
    if ((self.currentImage || _configuration.showsActivityIndicator) && ![self _isim_vertical]) room -= [self _isim_imageSize].width + [self _imagePadding];
    return fmax(1, room);
}
- (BOOL)_isim_titleWraps { return [self _isim_titleRoom:self.bounds.size.width] > 0; }
- (CGSize)_isim_titleSize { return [self _isim_titleSizeIn:[self _isim_titleRoom:self.bounds.size.width]]; }
- (CGSize)_isim_titleSizeIn:(CGFloat)room {
    NSString *t = self.currentTitle;
    NSAttributedString *at = [self _isim_attributedTitle];
    CGSize s = CGSizeZero;
    if (at) {
        s = isim_ui_measure_attributed(at, [self _isim_titleFont], [self _isim_titleColor], 0, 1);
        if (room > 0 && s.width > room + .05) s = isim_ui_measure_attributed(at, [self _isim_titleFont], [self _isim_titleColor], room, 0);
    } else if (t.length || !self.currentImage) {
        s = isim_ui_measure(t ?: @"", [self _isim_titleFont], 0, 1);
        if (room > 0 && s.width > room + .05) s = isim_ui_measure(t ?: @"", [self _isim_titleFont], room, 0);
    }
    if ([self _isim_hasSubtitle]) {               /* the subtitle under the title */
        CGSize ss = [self _isim_subtitleSize];
        s = CGSizeMake(fmax(s.width, ss.width), s.height + [self _isim_subtitleGap] + ss.height);
    }
    return s;
}
- (CGSize)_isim_imageSize {
    if (_configuration.showsActivityIndicator) return CGSizeMake(20, 20);
    CGSize s = self.currentImage.size; CGFloat r = _configuration.imageReservation;
    if (r > 0 && self.currentImage) { if ([self _isim_vertical]) s.height = fmax(s.height, r); else s.width = fmax(s.width, r); }   /* (the image centred in its reserved room) */
    return s;
}
- (BOOL)_isim_vertical { return _configuration && (_configuration.imagePlacement == NSDirectionalRectEdgeTop || _configuration.imagePlacement == NSDirectionalRectEdgeBottom); }
/* the top of an image beside a title: a symbol stands on the line of a one-line title, other images are centred */
- (CGFloat)_isim_topOf:(UIImage *)img in:(CGRect)r {
    CGFloat h = [self _isim_titleSize].height, up = img._isim_symbolBaseline; UIFont *font = [self _isim_titleFont];
    if (!_configuration || !isim_ui_glass() || up == 0 || h > 1.5 * font.lineHeight) return on_pixel(r.origin.y + (r.size.height - img.size.height) / 2);
    return title_top(r, h) + on_pixel(font.ascender) + up - img.size.height;
}
/* an image beside the title is before it (or after it, placed at the trailing edge) in the button's layout direction,
   also without a configuration */
- (BOOL)_isim_imageOnRight { return (_configuration.imagePlacement == NSDirectionalRectEdgeTrailing) != [self _isim_isRTL]; }
/* where the image and title, this wide together, start in a rect */
- (CGFloat)_isim_startOf:(CGFloat)width in:(CGRect)r {
    switch (self.effectiveContentHorizontalAlignment) {
    case UIControlContentHorizontalAlignmentLeft: return r.origin.x;
    case UIControlContentHorizontalAlignmentRight: return CGRectGetMaxX(r) - width;
    default: return r.origin.x + (r.size.width - width) / 2;
    }
}
/* where the image (or activity indicator) goes, for the configuration's placement */
- (CGRect)_isim_imageRect {
    CGRect tr = UIEdgeInsetsInsetRect(self.bounds, [self _insets]);
    CGSize is = [self _isim_imageSize], ts = [self _isim_titleSize];
    BOOL hasTitle = self.currentTitle.length > 0; CGFloat pad = hasTitle ? [self _imagePadding] : 0;
    if ([self _isim_vertical]) {
        CGFloat total = is.height + pad + (hasTitle ? ts.height : 0), y = tr.origin.y + (tr.size.height - total) / 2;
        if (_configuration.imagePlacement == NSDirectionalRectEdgeBottom) y += (hasTitle ? ts.height : 0) + pad;
        return CGRectMake(on_pixel(CGRectGetMidX(tr) - is.width / 2), on_pixel(y), is.width, is.height);
    }
    CGFloat total = is.width + pad + (hasTitle ? text_up(ts.width) : 0), x = [self _isim_startOf:total in:tr];
    if ([self _isim_imageOnRight]) x += (hasTitle ? text_up(ts.width) : 0) + pad;
    return CGRectMake(halves_down(x), on_pixel(tr.origin.y + (tr.size.height - is.height) / 2), is.width, is.height);
}
- (CGSize)intrinsicContentSize { return [self _isim_sizeIn:0]; }
/* Keep the natural width for hugging, but give a wrapped title the height it draws at the solved width. */
- (BOOL)_isim_heightTracksWidth { return _configuration && self.currentTitle.length; }
- (CGSize)_isim_intrinsicSizeForWidth:(CGFloat)width {
    CGSize s = self.intrinsicContentSize;
    if (_configuration && width > 0 && s.width > width + .05) s.height = [self _isim_sizeIn:width].height;
    return s;
}
- (CGSize)sizeThatFits:(CGSize)size {
    CGSize s = [self _isim_sizeIn:0];
    return _configuration && size.width > 0 && s.width > size.width + .05 ? [self _isim_sizeIn:size.width] : s;
}
- (CGSize)_isim_sizeIn:(CGFloat)width {
    if ([self _isim_onlySymbol] && UIEdgeInsetsEqualToEdgeInsets(_contentEdgeInsets, UIEdgeInsetsZero)) return self.currentImage.size;
    NSString *t = self.currentTitle;
    CGSize s = [self _isim_titleSizeIn:[self _isim_titleRoom:width]];
    UIImage *img = self.currentImage;
    BOOL spin = _configuration.showsActivityIndicator;
    if (img || spin) {
        CGSize is = [self _isim_imageSize];
        /* iOS 26: a symbol's alignment rect is one line of its text size high, at every scale (measured) */
        if (_configuration && img._isim_symbolBaseline != 0) {
            is.height = fmin(is.height, [UIFont systemFontOfSize:img.symbolConfiguration._isim_pointSize ?: 17].lineHeight);
            /* The line-height cap applies to the symbol, not the slot reserved above or below the title. */
            if (!spin && [self _isim_vertical]) is.height = fmax(is.height, _configuration.imageReservation);
        }
        if ([self _isim_vertical]) { s.height += is.height + (t.length ? [self _imagePadding] : 0); s.width = MAX(s.width, is.width); }
        else { s.width += is.width + (t.length ? [self _imagePadding] : 0); s.height = MAX(s.height, is.height); }
    }
    UIEdgeInsets in = [self _insets];
    if (!_configuration && _buttonType == UIButtonTypeSystem && UIEdgeInsetsEqualToEdgeInsets(in, UIEdgeInsetsZero)) in = UIEdgeInsetsMake(6, 0, 6, 0);
    CGFloat h = text_up(s.height) + in.top + in.bottom;
    if (!_configuration && _buttonType == UIButtonTypeSystem) h = MAX(h, 30);
    return CGSizeMake(text_up(s.width) + in.left + in.right, h);
}
- (void)_isim_drawContent {
    CGRect b = self.bounds;
    UIColor *bg = [self _bg];
    int lines = [self _isim_titleWraps] ? 0 : 1;
    double hl = self.highlighted ? (_configuration ? 0.75 : 0.2) : 1;
    UIImage *bgImage = _configuration ? nil : self.currentBackgroundImage;
    if (bgImage) [bgImage _isim_drawInRect:b tint:self.tintColor alpha:1];
    if ([self _isim_glassStyle]) {          /* Liquid Glass button: glass body, tinted when prominent */
        IsimButtonStyle st = _configuration.style;
        UIColor *tint = st == IsimProminentGlass || st == IsimProminentClearGlass ? (_configuration.baseBackgroundColor ?: self.tintColor) : nil;   /* plain glass takes no base colour */
        BOOL clear = st == IsimClearGlass || st == IsimProminentClearGlass;
        isim_ui_draw_glass(b, [self _radius:b.size], tint, (clear ? 2 : 0) | (self.highlighted ? 8 : 0));
        bg = nil;
    }
    if (bg) {
        double c[4]; isim_ui_rgba(bg, c);
        if (self.highlighted) c[3] *= 0.75;
        isim_gfx_fill_rounded(0, 0, b.size.width, b.size.height, [self _radius:b.size], c);
    }
    NSString *t = self.currentTitle;
    UIImage *img = _configuration.showsActivityIndicator ? nil : self.currentImage;
    double fgAlpha = (bg && _configuration) ? 1 : hl;
    if (self.highlighted && _buttonType == UIButtonTypeCustom && !_configuration) fgAlpha = 1;
    UIImage *ind = [self _isim_indicatorImage];
    if (ind) {                                     /* the pop-up indicator, at the trailing edge */
        CGSize is = ind.size; UIConfigurationColorTransformer ct = _configuration.indicatorColorTransformer;
        CGRect r = CGRectMake(on_pixel(b.size.width - _configuration.contentInsets.trailing - is.width), on_pixel((b.size.height - is.height) / 2), is.width, is.height);
        if ([self _isim_isRTL]) r = isim_ui_mirror_rect(r, b.size.width);
        [ind _isim_drawInRect:r tint:ct ? ct([self _fg]) : [self _fg] alpha:fgAlpha];
    }
    if (!t.length && !img) return;
    UIEdgeInsets in = [self _insets];
    CGRect tr = UIEdgeInsetsInsetRect(b, in);
    if (_configuration && (_configuration.attributedTitle || _configuration.showsActivityIndicator || [self _isim_vertical] || _configuration.imagePlacement == NSDirectionalRectEdgeTrailing
                           || [self _isim_hasSubtitle] || _configuration.imageReservation > 0 || _configuration.imageColorTransformer || _configuration.titleAlignment != UIButtonConfigurationTitleAlignmentAutomatic)) {
        /* configuration layout: image / activity indicator at its placement, then the (attributed) title and subtitle */
        CGRect ir = [self _isim_imageRect];
        if (img) {
            CGSize is = img.size;
            CGFloat y = t.length && ![self _isim_vertical] ? [self _isim_topOf:img in:tr] : on_pixel(CGRectGetMidY(ir) - is.height / 2);
            [self _isim_drawImage:img inRect:CGRectMake(on_pixel(CGRectGetMidX(ir) - is.width / 2), y, is.width, is.height) tint:[self _isim_imageTint] alpha:fgAlpha];
        }
        if (!t.length) return;
        CGSize ts = [self _isim_titleSize]; CGFloat pad = (img || _configuration.showsActivityIndicator) ? [self _imagePadding] : 0;
        BOOL hasImage = img || _configuration.showsActivityIndicator;
        CGRect title;
        if ([self _isim_vertical]) {
            CGFloat y = _configuration.imagePlacement == NSDirectionalRectEdgeTop && hasImage ? CGRectGetMaxY(ir) + pad : (hasImage ? ir.origin.y - pad - ts.height : tr.origin.y + (tr.size.height - ts.height) / 2);
            title = CGRectMake(tr.origin.x, y, tr.size.width, ts.height);
        } else {
            CGFloat x = !hasImage ? [self _isim_startOf:text_up(ts.width) in:tr] : [self _isim_imageOnRight] ? ir.origin.x - pad - text_up(ts.width) : CGRectGetMaxX(ir) + pad;
            title = CGRectMake(x, title_top(tr, ts.height), text_up(ts.width) + (isim_ui_glass() ? 0 : 1), ts.height);
        }
        UIButtonConfigurationTitleAlignment ta = _configuration.titleAlignment;
        BOOL rtl = [self _isim_isRTL]; NSTextAlignment leading = rtl ? NSTextAlignmentRight : NSTextAlignmentLeft, trailing = rtl ? NSTextAlignmentLeft : NSTextAlignmentRight;
        NSTextAlignment al = ta == UIButtonConfigurationTitleAlignmentLeading ? leading : ta == UIButtonConfigurationTitleAlignmentTrailing ? trailing
            : ta == UIButtonConfigurationTitleAlignmentCenter || [self _isim_vertical] || !hasImage ? NSTextAlignmentCenter : leading;
        if (ta != UIButtonConfigurationTitleAlignmentAutomatic && !hasImage) title = CGRectMake(tr.origin.x, title.origin.y, tr.size.width, title.size.height);
        CGSize ss = [self _isim_hasSubtitle] ? [self _isim_subtitleSize] : CGSizeZero;
        CGRect line = title; line.size.height -= ss.height ? ss.height + [self _isim_subtitleGap] : 0;
        if (_configuration.attributedTitle) isim_ui_draw_attributed(_configuration.attributedTitle, [self _isim_titleFont], [self _isim_titleColor], line, al, lines, fgAlpha);
        else isim_ui_draw_text(t, [self _isim_titleFont], [self _isim_titleColor], line, al, lines, fgAlpha);
        if (ss.height) {
            CGRect sub = CGRectMake(title.origin.x, CGRectGetMaxY(title) - ss.height, title.size.width, ss.height);
            if (_configuration.attributedSubtitle.length) isim_ui_draw_attributed(_configuration.attributedSubtitle, [self _isim_subtitleFont], [self _fg], sub, al, 1, fgAlpha);
            else { NSDictionary *a = [self _isim_textAttributes:YES]; UIColor *c = a[NSForegroundColorAttributeName];
                   isim_ui_draw_text(_configuration.subtitle, a[NSFontAttributeName], [c isKindOfClass:[UIColor class]] ? c : [self _fg], sub, al, 1, fgAlpha * 0.85); }
        }
        return;
    }
    if (img) {
        CGSize is = img.size;
        NSAttributedString *at = [self _isim_attributedTitle];
        CGFloat tw = t.length ? text_up(_configuration ? [self _isim_titleSize].width : at ? isim_ui_measure_attributed(at, [self _isim_titleFont], [self _isim_titleColor], 0, 1).width : isim_ui_measure(t, [self _isim_titleFont], 0, 1).width) + [self _imagePadding] : 0;
        BOOL right = [self _isim_imageOnRight];
        CGFloat x = [self _isim_startOf:is.width + tw in:tr];
        CGRect ir = CGRectMake(halves_down(right ? x + tw : x), t.length ? [self _isim_topOf:img in:tr] : on_pixel(tr.origin.y + (tr.size.height - is.height) / 2), is.width, is.height);
        UIColor *tint = _configuration || _buttonType == UIButtonTypeSystem ? [self _fg] : self.tintColor;
        [self _isim_drawImage:img inRect:ir tint:tint alpha:fgAlpha];
        if (!t.length) return;
        tr = CGRectMake(right ? ir.origin.x - tw : ir.origin.x + is.width + [self _imagePadding], tr.origin.y, tw - [self _imagePadding], tr.size.height);
        if (_configuration && isim_ui_glass()) { CGFloat h = [self _isim_titleSize].height; tr = CGRectMake(tr.origin.x, title_top(tr, h), tr.size.width, h); }
        if (at) isim_ui_draw_attributed(at, [self _isim_titleFont], [self _isim_titleColor], tr, NSTextAlignmentLeft, lines, fgAlpha);
        else isim_ui_draw_text(t, [self _isim_titleFont], [self _isim_titleColor], tr, NSTextAlignmentLeft, lines, fgAlpha);
        return;
    }
    UIControlContentHorizontalAlignment side = self.effectiveContentHorizontalAlignment;
    NSTextAlignment align = side == UIControlContentHorizontalAlignmentLeft ? NSTextAlignmentLeft : side == UIControlContentHorizontalAlignmentRight ? NSTextAlignmentRight : NSTextAlignmentCenter;
    if (_configuration && isim_ui_glass()) { CGFloat h = [self _isim_titleSize].height; tr = CGRectMake(tr.origin.x, title_top(tr, h), tr.size.width, h); }
    NSAttributedString *at = [self _isim_attributedTitle];
    if (align == NSTextAlignmentCenter) {         /* the title's label is as wide as its text, from a whole pixel */
        CGFloat w = text_up(at ? isim_ui_measure_attributed(at, [self _isim_titleFont], [self _isim_titleColor], 0, 1).width : isim_ui_measure(t, [self _isim_titleFont], 0, 1).width);
        CGFloat u = button_unit();
        if (w <= tr.size.width) { tr = CGRectMake(ceil((CGRectGetMidX(tr) - w / 2) * u - .51) / u, tr.origin.y, w, tr.size.height); align = NSTextAlignmentLeft; }      /* halves down */
    }
    if (at) isim_ui_draw_attributed(at, [self _isim_titleFont], [self _isim_titleColor], tr, align, lines, fgAlpha);
    else isim_ui_draw_text(t, [self _isim_titleFont], [self _isim_titleColor], tr, align, lines, fgAlpha);
}
@end

/* ================= UISwitch ================= */
@implementation UISwitch
static CGSize switch_size(void) { return isim_ui_glass() ? CGSizeMake(63, 28) : CGSizeMake(51, 31); }   /* iOS 26: wider track */
- (instancetype)initWithFrame:(CGRect)f { CGSize z = switch_size(); if ((self = [super initWithFrame:CGRectMake(f.origin.x, f.origin.y, z.width, z.height)])) {} return self; }
- (CGSize)intrinsicContentSize { return switch_size(); }
- (CGSize)sizeThatFits:(CGSize)s { return switch_size(); }
- (void)setOn:(BOOL)on { if (on == _on) return; _on = on; isim_ui_set_needs_display(); }
- (void)setOnTintColor:(UIColor *)c { if (isim_ui_same_color(_onTintColor, c)) return; _onTintColor = c; if (_on) isim_ui_set_needs_display(); }
- (void)setThumbTintColor:(UIColor *)c { if (isim_ui_same_color(_thumbTintColor, c)) return; _thumbTintColor = c; isim_ui_set_needs_display(); }
- (void)setOn:(BOOL)on animated:(BOOL)a { self.on = on; }
- (void)_isim_touchUpInside { self.on = !_on; [self _isim_sendEvents:UIControlEventValueChanged withEvent:nil]; }
- (void)_isim_drawContent {
    double track[4], thumb[4], edge[4];
    isim_ui_paint_rgba(_on ? (_onTintColor ?: UIColor.systemGreenColor) : UIColor.secondarySystemFillColor, track);
    isim_ui_paint_rgba(_thumbTintColor ?: UIColor.whiteColor, thumb);
    isim_ui_rgba([UIColor colorWithWhite:0 alpha:0.08], edge);
    if (isim_ui_glass()) {
        /* Dim the assembled switch. Otherwise the colored track shows
           through the thumb and changes the thumb tint. */
        if (!self.enabled) {
            isim_gfx_save();
            isim_gfx_clip_rounded(0, 0, 63, 28, 0);
            isim_gfx_push_group();
        }
        /* The neutral track remains behind the active tint. The two
           coverages overlap at the curved edges and dim as a unit. */
        double base[4]; isim_ui_rgba(UIColor.tertiaryLabelColor, base);
        isim_gfx_fill_rounded(0, 0, 63, 28, 14, base);
        if (_on) isim_gfx_fill_rounded(0, 0, 63, 28, 14, track);
        double w = self.highlighted ? 44 : 37, x = _on ? 63 - 2 - w : 2;
        if (self.highlighted) isim_ui_draw_glass(CGRectMake(x, 0, w, 28), 14, nil, 0);
        else isim_gfx_fill_rounded(x, 2, w, 24, 12, thumb);
        if (!self.enabled) { isim_gfx_pop_group(.5); isim_gfx_restore(); }
        return;
    }
    if (!self.enabled) track[3] *= .5;
    isim_gfx_fill_rounded(0, 0, 51, 31, 15.5, track);
    double x = _on ? 51 - 2 - 27 : 2;
    if (self.highlighted) x = _on ? x - 6 : x;
    isim_gfx_fill_ellipse(x - 0.5, 1.5, self.highlighted ? 34 : 28, 28, edge);
    isim_gfx_fill_rounded(x, 2, self.highlighted ? 33 : 27, 27, 13.5, thumb);
}
@end

/* ================= UIStackView ================= */
const CGFloat UIStackViewSpacingUseDefault = 3.4028234663852886e38;
const CGFloat UIStackViewSpacingUseSystem = 1.1754943508222875e-38;
@implementation UIStackView { NSMutableArray<UIView *> *_arranged; NSMutableDictionary<NSValue *, NSNumber *> *_customSpacing; }
- (instancetype)initWithFrame:(CGRect)f { if ((self = [super initWithFrame:f])) { _arranged = [NSMutableArray array]; _customSpacing = [NSMutableDictionary dictionary]; } return self; }
- (instancetype)initWithArrangedSubviews:(NSArray *)views { if ((self = [self initWithFrame:CGRectZero])) for (UIView *v in views) [self addArrangedSubview:v]; return self; }
- (NSArray *)arrangedSubviews { return [_arranged copy]; }
- (void)addArrangedSubview:(UIView *)v { [self insertArrangedSubview:v atIndex:_arranged.count]; }
- (void)insertArrangedSubview:(UIView *)v atIndex:(NSUInteger)i {
    [_arranged removeObjectIdenticalTo:v];
    [_arranged insertObject:v atIndex:MIN(i, _arranged.count)];
    v.translatesAutoresizingMaskIntoConstraints = NO;
    if (v.superview != self) [self addSubview:v];
    isim_ui_constraints_changed(); [self setNeedsLayout];
}
/* Custom spacing belongs to the arrangement. Hiding or reordering keeps it. */
- (void)_isim_forgetArrangedSubview:(UIView *)v {
    [_arranged removeObjectIdenticalTo:v];
    [_customSpacing removeObjectForKey:[NSValue valueWithNonretainedObject:v]];
    [self invalidateIntrinsicContentSize];
}
- (void)removeArrangedSubview:(UIView *)v { [self _isim_forgetArrangedSubview:v]; [self setNeedsLayout]; }
- (void)willRemoveSubview:(UIView *)v { [self _isim_forgetArrangedSubview:v]; }
- (void)setAxis:(UILayoutConstraintAxis)a { _axis = a; isim_ui_constraints_changed(); [self invalidateIntrinsicContentSize]; [self setNeedsLayout]; }
- (void)setSpacing:(CGFloat)s { _spacing = s; isim_ui_constraints_changed(); [self invalidateIntrinsicContentSize]; [self setNeedsLayout]; }
- (void)setAlignment:(UIStackViewAlignment)a { _alignment = a; isim_ui_constraints_changed(); [self setNeedsLayout]; }
- (void)setDistribution:(UIStackViewDistribution)d { _distribution = d; isim_ui_constraints_changed(); [self setNeedsLayout]; }
- (void)setCustomSpacing:(CGFloat)s afterView:(UIView *)v { _customSpacing[[NSValue valueWithNonretainedObject:v]] = @(s); [self invalidateIntrinsicContentSize]; [self setNeedsLayout]; }
- (CGFloat)customSpacingAfterView:(UIView *)v { NSNumber *n = _customSpacing[[NSValue valueWithNonretainedObject:v]]; return n ? n.doubleValue : UIStackViewSpacingUseDefault; }
- (void)setBaselineRelativeArrangement:(BOOL)b { _baselineRelativeArrangement = b; isim_ui_constraints_changed(); [self setNeedsLayout]; }
- (CGFloat)_spacingAfter:(UIView *)v {
    NSNumber *n = _customSpacing[[NSValue valueWithNonretainedObject:v]];
    CGFloat sp = n ? n.doubleValue : _spacing;
    if (sp == UIStackViewSpacingUseDefault) sp = _spacing;
    if (sp == UIStackViewSpacingUseSystem) sp = 8;
    return sp;
}
- (NSArray<UIView *> *)_visible { NSMutableArray *a = [NSMutableArray array]; for (UIView *v in _arranged) if (!v.hidden) [a addObject:v]; return a; }
- (UIEdgeInsets)_pad { return _layoutMarginsRelativeArrangement ? self.layoutMargins : UIEdgeInsetsZero; }
/* Arrangement is expressed as engine constraints (as UIKit's UISV-* constraints). */
- (CGSize)intrinsicContentSize { return CGSizeMake(UIViewNoIntrinsicMetric, UIViewNoIntrinsicMetric); }
- (void)_isim_addEngineConstraints:(isim_al *)al {
    NSArray<UIView *> *vs = [self _visible];
    NSUInteger n = vs.count;
    if (!n) return;
    BOOL h = _axis == UILayoutConstraintAxisHorizontal;
    NSLayoutAttribute mMin = h ? NSLayoutAttributeLeading : NSLayoutAttributeTop, mMax = h ? NSLayoutAttributeTrailing : NSLayoutAttributeBottom;
    NSLayoutAttribute mSize = h ? NSLayoutAttributeWidth : NSLayoutAttributeHeight, mCen = h ? NSLayoutAttributeCenterX : NSLayoutAttributeCenterY;
    NSLayoutAttribute cMin = h ? NSLayoutAttributeTop : NSLayoutAttributeLeading, cMax = h ? NSLayoutAttributeBottom : NSLayoutAttributeTrailing;
    NSLayoutAttribute cSize = h ? NSLayoutAttributeHeight : NSLayoutAttributeWidth, cCen = h ? NSLayoutAttributeCenterY : NSLayoutAttributeCenterX;
    UIEdgeInsets p = [self _pad];
    CGFloat mLead = h ? p.left : p.top, mTrail = h ? p.right : p.bottom, cLead = h ? p.top : p.left, cTrail = h ? p.bottom : p.right;
    const UILayoutPriority R = UILayoutPriorityRequired;
    const NSLayoutRelation EQ = NSLayoutRelationEqual, GE = NSLayoutRelationGreaterThanOrEqual, LE = NSLayoutRelationLessThanOrEqual;
    BOOL spaced = _distribution == UIStackViewDistributionEqualSpacing || _distribution == UIStackViewDistributionEqualCentering;

    /* main axis: edges and spacing */
    isim_al_add(al, vs[0], mMin, EQ, self, mMin, 1, mLead, R);
    CGFloat gaps = 0;
    for (NSUInteger i = 0; i + 1 < n; i++) {
        CGFloat sp = [self _spacingAfter:vs[i]]; gaps += sp;
        if (_baselineRelativeArrangement && !h)      /* vertical: spacing from one view's last baseline to the next's first */
            isim_al_add(al, vs[i + 1], NSLayoutAttributeFirstBaseline, spaced ? GE : EQ, vs[i], NSLayoutAttributeLastBaseline, 1, sp, R);
        else isim_al_add(al, vs[i + 1], mMin, spaced ? GE : EQ, vs[i], mMax, 1, sp, R);
    }
    isim_al_add(al, vs[n - 1], mMax, EQ, self, mMax, 1, -mTrail, R);
    switch (_distribution) {
    case UIStackViewDistributionFillEqually:
        for (NSUInteger i = 1; i < n; i++) isim_al_add(al, vs[i], mSize, EQ, vs[0], mSize, 1, 0, R);
        break;
    case UIStackViewDistributionFillProportionally: {
        CGFloat sum = 0, sizes[n];
        for (NSUInteger i = 0; i < n; i++) { CGSize s = [vs[i] intrinsicContentSize]; sizes[i] = MAX(0, h ? s.width : s.height); sum += sizes[i]; }
        if (sum > 0) for (NSUInteger i = 0; i < n; i++) {
            CGFloat k = sizes[i] / sum;
            __unsafe_unretained id items[2] = { vs[i], self }; NSLayoutAttribute at[2] = { mSize, mSize }; CGFloat co[2] = { 1, -k };
            isim_al_add_expr(al, 2, items, at, co, k * (mLead + mTrail + gaps), EQ, 999);
        }
        break; }
    case UIStackViewDistributionEqualSpacing: case UIStackViewDistributionEqualCentering:
        for (NSUInteger i = 0; i + 2 < n; i++) {
            if (_distribution == UIStackViewDistributionEqualSpacing) {
                __unsafe_unretained id items[4] = { vs[i + 1], vs[i], vs[i + 2], vs[i + 1] };
                NSLayoutAttribute at[4] = { mMin, mMax, mMin, mMax }; CGFloat co[4] = { 1, -1, -1, 1 };
                isim_al_add_expr(al, 4, items, at, co, 0, EQ, R);
            } else {
                __unsafe_unretained id items[3] = { vs[i + 1], vs[i], vs[i + 2] };
                NSLayoutAttribute at[3] = { mCen, mCen, mCen }; CGFloat co[3] = { 2, -1, -1 };
                isim_al_add_expr(al, 3, items, at, co, 0, EQ, 999);
            }
        }
        break;
    default:
        /* fill: when hugging priorities tie, the first arranged view stretches (UIKit resolves by index) */
        for (NSUInteger i = 1; i < n; i++) {
            CGSize s = [vs[i] intrinsicContentSize]; CGFloat want = h ? s.width : s.height;
            if (want >= 0) isim_al_add(al, vs[i], mSize, LE, nil, NSLayoutAttributeNotAnAttribute, 1, want, 0.001 * i);
        }
    }

    /* cross axis */
    for (UIView *v in vs) {
        switch (_alignment) {
        case UIStackViewAlignmentFill:
            isim_al_add(al, v, cMin, EQ, self, cMin, 1, cLead, R);
            isim_al_add(al, v, cMax, EQ, self, cMax, 1, -cTrail, R);
            break;
        case UIStackViewAlignmentLeading:
            isim_al_add(al, v, cMin, EQ, self, cMin, 1, cLead, R);
            isim_al_add(al, v, cMax, LE, self, cMax, 1, -cTrail, R);
            break;
        case UIStackViewAlignmentTrailing:
            isim_al_add(al, v, cMax, EQ, self, cMax, 1, -cTrail, R);
            isim_al_add(al, v, cMin, GE, self, cMin, 1, cLead, R);
            break;
        case UIStackViewAlignmentCenter:
            isim_al_add(al, v, cCen, EQ, self, cCen, 1, (cLead - cTrail) / 2, R);
            isim_al_add(al, v, cMin, GE, self, cMin, 1, cLead, R);
            break;
        default: {   /* first / last baseline (horizontal stacks) */
            NSLayoutAttribute b = _alignment == UIStackViewAlignmentFirstBaseline ? NSLayoutAttributeFirstBaseline : NSLayoutAttributeLastBaseline;
            if (v != vs[0]) isim_al_add(al, v, b, EQ, vs[0], b, 1, 0, R);
            isim_al_add(al, v, cMin, GE, self, cMin, 1, cLead, R);
            isim_al_add(al, v, cMax, LE, self, cMax, 1, -cTrail, R);
        } }
    }
    /* non-fill alignments: the stack hugs its tallest/widest arranged view */
    if (_alignment != UIStackViewAlignmentFill) isim_al_add(al, self, cSize, EQ, nil, NSLayoutAttributeNotAnAttribute, 1, 0, 0.5);
}
@end

/* ================= gesture recognizers ================= */
@interface __IsimWeakRecognizer : NSObject
@property (nonatomic, weak) UIGestureRecognizer *recognizer;
@end
@implementation __IsimWeakRecognizer @end
@interface UIGestureRecognizer ()
@property (nonatomic, readwrite) UIGestureRecognizerState state;
@property (nonatomic, weak) UIView *view;
@property (nonatomic, strong) NSMutableArray<__IsimTargetAction *> *targets;
@property (nonatomic) CGPoint startPoint, lastPoint;
@property (nonatomic) NSTimeInterval startTime;
@property (nonatomic) BOOL isimExclusive;
@property (nonatomic) BOOL isimTakesControlTaps;
@property (nonatomic, strong) NSMutableArray *isimFailureRequirements;   /* __IsimWeakRecognizer */
@property (nonatomic) double isimRecognizedAt;
@property (nonatomic) BOOL isimTracking;
@property (nonatomic, strong) NSMutableArray<UITouch *> *isimTouches;   /* touches down on it (multi-touch aware recognizers) */
@property (nonatomic) BOOL isimHeldBegan;                               /* a continuous recognizer waiting for failures */
@property (nonatomic) double isimHeldSince;
@property (nonatomic, copy) NSArray<NSNumber *> *isimAllowedTouchTypes, *isimAllowedPressTypes;
@property (nonatomic, weak) UIEvent *isimLastEvent;                      /* the event being handled (modifierFlags, buttonMask) */
@end
@implementation UIView (UIGestureRecognizerShouldBegin)
- (BOOL)gestureRecognizerShouldBegin:(UIGestureRecognizer *)g { return YES; }
@end
/* a recognizer recognized during (or just before) a touch sequence started at `start` (never recognized: 0) */
static BOOL recognized_since(UIGestureRecognizer *o, double start);
@implementation UIGestureRecognizer
- (instancetype)init { return [self initWithTarget:nil action:NULL]; }
- (instancetype)initWithTarget:(id)target action:(SEL)action {
    if ((self = [super init])) { _targets = [NSMutableArray array]; _enabled = YES; _cancelsTouchesInView = YES; if (target && action) [self addTarget:target action:action]; }
    return self;
}
- (void)addTarget:(id)target action:(SEL)action { __IsimTargetAction *t = [__IsimTargetAction new]; t.target = target; t.action = action; [_targets addObject:t]; }
- (void)removeTarget:(id)target action:(SEL)action { for (__IsimTargetAction *t in [_targets copy]) if ((!target || t.target == target) && (!action || t.action == action)) [_targets removeObjectIdenticalTo:t]; }
- (void)_isim_setView:(UIView *)v { _view = v; }
- (BOOL)_isim_exclusive { return self.isimExclusive; }
- (void)_isim_setExclusive:(BOOL)e { self.isimExclusive = e; }
- (BOOL)_isim_takesControlTaps { return self.isimTakesControlTaps; }
- (void)_isim_setTakesControlTaps:(BOOL)t { self.isimTakesControlTaps = t; }
- (BOOL)_isim_shouldBegin {
    id<UIGestureRecognizerDelegate> d = _delegate;
    if ([d respondsToSelector:@selector(gestureRecognizerShouldBegin:)] && ![d gestureRecognizerShouldBegin:self]) return NO;
    return _view ? [_view gestureRecognizerShouldBegin:self] : YES;
}
- (CGPoint)locationInView:(UIView *)v { return [self.view convertPoint:_lastPoint toView:v]; }
- (void)_fire {
    if (_state == UIGestureRecognizerStateBegan || _state == UIGestureRecognizerStateEnded) { isim_ui_gesture_recognized(self); self.isimRecognizedAt = isim_time(); }
    for (__IsimTargetAction *t in [_targets copy]) { id tg = t.target; if (tg) ((void (*)(id, SEL, id))[tg methodForSelector:t.action])(tg, t.action, self); }
}
- (CGPoint)locationOfTouch:(NSUInteger)i inView:(UIView *)v { return i < self.isimTouches.count ? [self.isimTouches[i] locationInView:v] : [self locationInView:v]; }
- (NSUInteger)numberOfTouches { return self.isimTouches.count ?: (self.isimTracking ? 1 : 0); }
/* multi-touch: recognizers that only look at one finger (tap, long press, swipe) don't get the second finger;
   UIGestureRecognizer subclasses that use touchesBegan:... (and pan, pinch, rotation) get every touch in their view */
- (BOOL)_isim_usesTouchCallbacks {
    static IMP base;
    if (!base) base = class_getMethodImplementation([UIGestureRecognizer class], @selector(_isim_touch:phase:event:));
    return class_getMethodImplementation(object_getClass(self), @selector(_isim_touch:phase:event:)) == base;
}
- (BOOL)_isim_acceptsExtraTouches { return [self _isim_usesTouchCallbacks]; }
- (void)_isim_beginTouchSequence { [self.isimTouches removeAllObjects]; }
/* A competing recognizer began. We were still Possible, so no target
   action is due. Finish precisely the touches we actually received:
   a second finger may lie outside our view and some recognizers have
   not even seen the first down yet. Custom subclasses get one set. */
- (void)_isim_yieldTouchSequence:(UITouch *)first event:(UIEvent *)event {
    self.isimHeldBegan = NO;
    if ([self _isim_usesTouchCallbacks]) {
        if (!self.isimTouches.count) return;
        [self touchesCancelled:[NSSet setWithArray:self.isimTouches] withEvent:event];
        [self.isimTouches removeAllObjects];
        self.isimTracking = NO;
        _state = UIGestureRecognizerStatePossible;
        [self reset];
    } else if (self.isimTouches.count) {
        for (UITouch *touch in [self.isimTouches copy]) [self _isim_touch:touch phase:UITouchPhaseCancelled event:event];
        [self.isimTouches removeAllObjects];
    } else if (first && ![self _isim_acceptsExtraTouches]) {
        /* The single-touch built-ins have no touch array. Cancel any
           pending tap, long-press timer or text interaction. */
        [self _isim_touch:first phase:UITouchPhaseCancelled event:event];
    }
}
- (CGPoint)_isim_centroidInView:(UIView *)v {
    CGPoint c = CGPointZero; NSUInteger n = 0;
    for (UITouch *t in self.isimTouches) { CGPoint p = [t locationInView:v]; c.x += p.x; c.y += p.y; n++; }
    return n ? CGPointMake(c.x / n, c.y / n) : [self locationInView:v];
}
/* ---- failure requirements (require(toFail:)) ---- */
- (void)requireGestureRecognizerToFail:(UIGestureRecognizer *)other {
    if (!self.isimFailureRequirements) self.isimFailureRequirements = [NSMutableArray array];
    __IsimWeakRecognizer *w = [__IsimWeakRecognizer new]; w.recognizer = other;
    [self.isimFailureRequirements addObject:w];
}
- (BOOL)shouldRequireFailureOfGestureRecognizer:(UIGestureRecognizer *)o { return NO; }
- (BOOL)shouldBeRequiredToFailByGestureRecognizer:(UIGestureRecognizer *)o { return NO; }
- (BOOL)canPreventGestureRecognizer:(UIGestureRecognizer *)o { return YES; }
- (BOOL)canBePreventedByGestureRecognizer:(UIGestureRecognizer *)o { return YES; }
/* the recognizers this one must wait for: require(toFail:), plus — among the recognizers on the touched view and its
   ancestors — those it (shouldRequireFailureOf / its delegate) or they (shouldBeRequiredToFailBy / their delegate)
   say must fail first */
- (NSArray<UIGestureRecognizer *> *)_isim_failureRequirements {
    NSMutableArray *out = [NSMutableArray array];
    for (__IsimWeakRecognizer *w in self.isimFailureRequirements) { UIGestureRecognizer *o = w.recognizer; if (o.enabled && o.view.window) [out addObject:o]; }
    UIView *hit = self.isimTouches.firstObject.view ?: self.view;
    id<UIGestureRecognizerDelegate> d = _delegate;
    for (UIView *v = hit; v; v = v.superview) for (UIGestureRecognizer *o in v.gestureRecognizers) {
        if (o == self || !o.enabled || [out containsObject:o]) continue;
        id<UIGestureRecognizerDelegate> od = o.delegate;
        if ([self shouldRequireFailureOfGestureRecognizer:o] || [o shouldBeRequiredToFailByGestureRecognizer:self]
            || ([d respondsToSelector:@selector(gestureRecognizer:shouldRequireFailureOfGestureRecognizer:)] && [d gestureRecognizer:self shouldRequireFailureOfGestureRecognizer:o])
            || ([od respondsToSelector:@selector(gestureRecognizer:shouldBeRequiredToFailByGestureRecognizer:)] && [od gestureRecognizer:o shouldBeRequiredToFailByGestureRecognizer:self]))
            [out addObject:o];
    }
    return out;
}
static BOOL recognized_since(UIGestureRecognizer *o, double start) { return o.isimRecognizedAt > 0 && o.isimRecognizedAt >= start - 0.1; }
/* 0: nothing to wait for (or they failed), 1: still deciding, 2: one of them recognized (this one fails) */
- (int)_isim_failureStatusSince:(double)start {
    BOOL pending = NO, down = self.isimTouches.count > 0 || self.isimTracking;      /* while the touch is down, the others still see it */
    for (UIGestureRecognizer *o in [self _isim_failureRequirements]) {
        if (recognized_since(o, start) || o.state == UIGestureRecognizerStateBegan || o.state == UIGestureRecognizerStateChanged) return 2;
        if (o.state == UIGestureRecognizerStatePossible && (o.isimTracking || down)) pending = YES;
    }
    return pending ? 1 : 0;
}
/* a discrete recognizer that requires others to fail waits until they fail (or time out) before firing */
- (BOOL)_isim_deferUntilFailures:(void (^)(void))fire {
    NSArray *waiting = [self _isim_failureRequirements];
    if (!waiting.count) return NO;
    double start = isim_time();
    for (UIGestureRecognizer *o in waiting) if (recognized_since(o, start)) return YES;      /* it just won: we fail */
    __weak UIGestureRecognizer *ws = self;
    __block NSTimer *t = isim_scheduled_common_timer(0.03, YES, ^(NSTimer *timer) {
        BOOL won = NO, pending = NO;
        for (UIGestureRecognizer *o in waiting) {
            if (recognized_since(o, start)) won = YES;
            else if (o.state == UIGestureRecognizerStateBegan || o.state == UIGestureRecognizerStateChanged || (o.isimTracking && o.state == UIGestureRecognizerStatePossible)) pending = YES;
        }
        if (won) { [timer invalidate]; return; }
        if (pending || isim_time() - start < 0.36) return;      /* a double tap has 0.35 s for its second tap */
        [timer invalidate];
        if (ws) fire();
    });
    (void)t;
    return YES;
}
- (void)ignoreTouch:(UITouch *)touch forEvent:(UIEvent *)event {}
- (void)ignorePress:(UIPress *)press forEvent:(UIPressesEvent *)event {}
- (void)touchesEstimatedPropertiesUpdated:(NSSet *)touches {}
/* touch types: all by default; the touch dispatch (UIApplication.m) skips recognizers that don't allow a touch's type */
- (NSArray<NSNumber *> *)allowedTouchTypes { return _isimAllowedTouchTypes ?: @[@(UITouchTypeDirect), @(UITouchTypeIndirect), @(UITouchTypePencil), @(UITouchTypeIndirectPointer)]; }
- (void)setAllowedTouchTypes:(NSArray<NSNumber *> *)a { _isimAllowedTouchTypes = [a copy]; }
- (NSArray<NSNumber *> *)allowedPressTypes { return _isimAllowedPressTypes ?: @[@(UIPressTypeUpArrow), @(UIPressTypeDownArrow), @(UIPressTypeLeftArrow), @(UIPressTypeRightArrow), @(UIPressTypeSelect), @(UIPressTypeMenu), @(UIPressTypePlayPause)]; }
- (void)setAllowedPressTypes:(NSArray<NSNumber *> *)a { _isimAllowedPressTypes = [a copy]; }
- (BOOL)_isim_allowsTouch:(UITouch *)t { return [self.allowedTouchTypes containsObject:@(t.type)]; }
- (void)_isim_setLastEvent:(UIEvent *)e { self.isimLastEvent = e; }
- (BOOL)shouldReceiveEvent:(UIEvent *)e {
    id<UIGestureRecognizerDelegate> d = _delegate;
    return ![d respondsToSelector:@selector(gestureRecognizer:shouldReceiveEvent:)] || [d gestureRecognizer:self shouldReceiveEvent:e];
}
- (UIKeyModifierFlags)modifierFlags { return self.isimLastEvent.modifierFlags; }
- (UIEventButtonMask)buttonMask { return self.isimLastEvent.buttonMask; }
- (void)reset {}
/* custom subclasses: touches go to touchesBegan/Moved/Ended; setting `state` sends the actions */
- (void)touchesBegan:(NSSet *)touches withEvent:(UIEvent *)event {}
- (void)touchesMoved:(NSSet *)touches withEvent:(UIEvent *)event {}
- (void)touchesEnded:(NSSet *)touches withEvent:(UIEvent *)event {}
- (void)touchesCancelled:(NSSet *)touches withEvent:(UIEvent *)event {}
- (void)_isim_touch:(UITouch *)touch phase:(UITouchPhase)phase event:(UIEvent *)event {
    NSSet *set = [NSSet setWithObject:touch];
    if (!self.isimTouches) self.isimTouches = [NSMutableArray array];
    if (phase == UITouchPhaseBegan) {
        if (!self.isimTouches.count && _state != UIGestureRecognizerStatePossible) { _state = UIGestureRecognizerStatePossible; [self reset]; }
        self.isimTracking = YES;
        if (![self.isimTouches containsObject:touch]) [self.isimTouches addObject:touch];
    }
    BOOL lifting = phase == UITouchPhaseEnded || phase == UITouchPhaseCancelled;
    BOOL lastUp = lifting && (self.isimTouches.count <= 1);
    UIGestureRecognizerState before = _state;
    if (before == UIGestureRecognizerStateFailed || before == UIGestureRecognizerStateCancelled || before == UIGestureRecognizerStateEnded) {
        if (lifting) [self.isimTouches removeObjectIdenticalTo:touch];
        if (lastUp) { self.isimTracking = NO; _state = UIGestureRecognizerStatePossible; [self reset]; }
        return;
    }
    self.lastPoint = [self _isim_centroidInView:self.view];
    if (phase == UITouchPhaseBegan) [self touchesBegan:set withEvent:event];
    else if (phase == UITouchPhaseMoved) [self touchesMoved:set withEvent:event];
    else if (phase == UITouchPhaseEnded) [self touchesEnded:set withEvent:event];
    else [self touchesCancelled:set withEvent:event];
    UIGestureRecognizerState after = _state;
    if ((after == UIGestureRecognizerStateBegan && before != UIGestureRecognizerStateBegan) || after == UIGestureRecognizerStateChanged ||
        (after == UIGestureRecognizerStateEnded && before != UIGestureRecognizerStateEnded) || (after == UIGestureRecognizerStateCancelled && before != UIGestureRecognizerStateCancelled)) {
        if (after == UIGestureRecognizerStateBegan && ![self _isim_shouldBegin]) { _state = UIGestureRecognizerStateFailed; }
        else if ((after == UIGestureRecognizerStateBegan && before == UIGestureRecognizerStatePossible) || self.isimHeldBegan) {
            /* a continuous recognizer that requires others to fail: hold Began until they fail; fail if one wins */
            if (!self.isimHeldBegan) { self.isimHeldBegan = YES; self.isimHeldSince = isim_time(); }
            int st = [self _isim_failureStatusSince:self.isimHeldSince];
            if (st == 2) { self.isimHeldBegan = NO; _state = UIGestureRecognizerStateFailed; }
            else if (st == 0) {
                self.isimHeldBegan = NO;
                UIGestureRecognizerState now = _state;
                _state = UIGestureRecognizerStateBegan; [self _fire];
                if (now != UIGestureRecognizerStateBegan) { _state = now; [self _fire]; }
            } else _state = UIGestureRecognizerStatePossible;            /* still waiting: the next touch event decides */
        }
        else if (after == UIGestureRecognizerStateEnded && before == UIGestureRecognizerStatePossible) {
            __weak UIGestureRecognizer *ws = self;
            if (![self _isim_deferUntilFailures:^{ UIGestureRecognizer *s = ws; s->_state = UIGestureRecognizerStateEnded; [s _fire]; s->_state = UIGestureRecognizerStatePossible; }]) [self _fire];
        }
        else [self _fire];
    }
    if (lifting) [self.isimTouches removeObjectIdenticalTo:touch];
    if (lastUp) {
        self.isimTracking = NO;
        if (_state != UIGestureRecognizerStatePossible) { _state = UIGestureRecognizerStatePossible; [self reset]; }
    }
}
@end
@implementation UITapGestureRecognizer
- (instancetype)initWithTarget:(id)t action:(SEL)a { if ((self = [super initWithTarget:t action:a])) { _numberOfTapsRequired = 1; _numberOfTouchesRequired = 1; _buttonMaskRequired = UIEventButtonMaskPrimary; } return self; }
- (void)_isim_touch:(UITouch *)touch phase:(UITouchPhase)phase event:(UIEvent *)event {
    CGPoint p = [touch locationInView:self.view];
    if (phase == UITouchPhaseBegan) {
        self.startPoint = p; self.startTime = touch.timestamp; self.state = UIGestureRecognizerStatePossible;
        /* a pointer click is the primary button: a recognizer requiring another one fails (isim has no secondary click) */
        if (touch.type == UITouchTypeIndirectPointer && (event.buttonMask & _buttonMaskRequired) != _buttonMaskRequired) self.state = UIGestureRecognizerStateFailed;
    }
    else if (phase == UITouchPhaseMoved) { if (hypot(p.x - self.startPoint.x, p.y - self.startPoint.y) > 10) self.state = UIGestureRecognizerStateFailed; }
    else if (phase == UITouchPhaseEnded && self.state == UIGestureRecognizerStatePossible && touch.timestamp - self.startTime < 0.75 && touch.tapCount >= _numberOfTapsRequired) {
        self.lastPoint = p;
        if (![self _isim_shouldBegin]) { self.state = UIGestureRecognizerStateFailed; self.isimTracking = NO; return; }
        __weak UITapGestureRecognizer *ws = self;
        void (^fire)(void) = ^{ UITapGestureRecognizer *s = ws; s.state = UIGestureRecognizerStateEnded; [s _fire]; s.state = UIGestureRecognizerStatePossible; };
        if (![self _isim_deferUntilFailures:fire]) fire();
    }
    self.isimTracking = phase != UITouchPhaseEnded && phase != UITouchPhaseCancelled;
    self.lastPoint = p;
}
@end
@implementation UIPanGestureRecognizer { CGPoint _samples[8], _down; double _times[8]; int _ns; BOOL _waitAllUp; }
- (instancetype)initWithTarget:(id)t action:(SEL)a {
    if ((self = [super initWithTarget:t action:a])) { _minimumNumberOfTouches = 1; _maximumNumberOfTouches = NSUIntegerMax; }
    return self;
}
- (void)setEnabled:(BOOL)enabled {
    if (enabled == self.enabled) return;
    [super setEnabled:enabled];
    if (enabled) return;
    BOOL active = self.state == UIGestureRecognizerStateBegan || self.state == UIGestureRecognizerStateChanged;
    /* A quick disable/enable is also a cancellation. The current fingers cannot resume the old pan. */
    _waitAllUp = YES;
    self.isimHeldBegan = NO;
    [self.isimTouches removeAllObjects];
    if (active) { self.state = UIGestureRecognizerStateCancelled; [self _fire]; }
    self.state = UIGestureRecognizerStatePossible;
}
- (void)_sample:(CGPoint)p time:(double)t {
    if (_ns == 8) { memmove(_samples, _samples + 1, 7 * sizeof *_samples); memmove(_times, _times + 1, 7 * sizeof *_times); _ns = 7; }
    _samples[_ns] = p; _times[_ns++] = t;
}
- (BOOL)_isim_acceptsExtraTouches { return YES; }
/* the pan follows the centroid of its touches (window coordinates: stable while the view scrolls); a finger
   joining or lifting moves the centroid without moving the translation */
- (CGPoint)_centroid {
    CGPoint c = CGPointZero; NSUInteger n = 0;
    for (UITouch *t in self.isimTouches) { CGPoint p = [t locationInView:self.view.window]; c.x += p.x; c.y += p.y; n++; }
    return n ? CGPointMake(c.x / n, c.y / n) : self.lastPoint;
}
- (void)_isim_touch:(UITouch *)touch phase:(UITouchPhase)phase event:(UIEvent *)event {
    if (!self.enabled) return;
    if (!self.isimTouches) self.isimTouches = [NSMutableArray array];
    NSMutableArray *ts = self.isimTouches;
    BOOL active = self.state == UIGestureRecognizerStateBegan || self.state == UIGestureRecognizerStateChanged;
    if (phase == UITouchPhaseBegan) {
        if (!ts.count) { _waitAllUp = NO; self.state = UIGestureRecognizerStatePossible; _ns = 0; self.isimHeldBegan = NO; }
        if ([ts containsObject:touch]) return;
        if (ts.count >= _maximumNumberOfTouches || _waitAllUp) {
            /* Keep tracking releases so a remaining finger cannot restart the pan. */
            [ts addObject:touch];
            _waitAllUp = YES;
            self.isimHeldBegan = NO;
            self.state = active ? UIGestureRecognizerStateCancelled : UIGestureRecognizerStateFailed;
            if (active) [self _fire];
            return;
        }
        BOOL had = ts.count > 0;
        CGPoint before = [self _centroid];
        [ts addObject:touch];
        CGPoint c = [self _centroid];
        if (had) { self.startPoint = CGPointMake(self.startPoint.x + c.x - before.x, self.startPoint.y + c.y - before.y); _ns = 0; }
        else self.startPoint = _down = c;
        self.lastPoint = c;
        [self _sample:c time:touch.timestamp];
        return;
    }
    if (![ts containsObject:touch]) return;
    if (phase == UITouchPhaseMoved) {
        if (_waitAllUp) return;
        CGPoint p = [self _centroid];
        [self _sample:p time:touch.timestamp];
        if (self.state == UIGestureRecognizerStatePossible) {
            if (ts.count >= _minimumNumberOfTouches && hypot(p.x - self.startPoint.x, p.y - self.startPoint.y) > 10) {
                self.lastPoint = p;                     /* translation/velocity are readable from gestureRecognizerShouldBegin: */
                if (isim_ui_scroll_pan_waits(self)) return;
                if (![self _isim_shouldBegin]) { self.state = UIGestureRecognizerStateFailed; _waitAllUp = YES; return; }
                /* failure requirements: wait while they decide; fail if one of them recognizes */
                if (!self.isimHeldBegan) self.isimHeldSince = isim_time();
                int st = [self _isim_failureStatusSince:self.isimHeldSince];
                if (st == 2) { self.isimHeldBegan = NO; self.state = UIGestureRecognizerStateFailed; _waitAllUp = YES; return; }
                if (st == 1) { self.isimHeldBegan = YES; return; }
                self.isimHeldBegan = NO;
                self.startPoint = p; self.state = UIGestureRecognizerStateBegan; [self _fire];
            }
        } else if (active) { self.state = UIGestureRecognizerStateChanged; self.lastPoint = p; [self _fire]; }
        return;
    }
    /* ended / cancelled */
    CGPoint before = [self _centroid];
    [ts removeObjectIdenticalTo:touch];
    if (ts.count) {                                     /* a finger lifted, others stay down */
        if (_waitAllUp) return;
        if (active && ts.count < _minimumNumberOfTouches) {
            self.lastPoint = before; self.state = UIGestureRecognizerStateEnded; [self _fire]; self.state = UIGestureRecognizerStateFailed; _waitAllUp = YES;
            return;
        }
        CGPoint c = [self _centroid];
        self.startPoint = CGPointMake(self.startPoint.x + c.x - before.x, self.startPoint.y + c.y - before.y);
        if (active) self.lastPoint = c;
        _ns = 0; [self _sample:c time:touch.timestamp];
        return;
    }
    if (!_waitAllUp && active) {
        [self _sample:before time:touch.timestamp];
        self.lastPoint = before;
        self.state = phase == UITouchPhaseCancelled ? UIGestureRecognizerStateCancelled : UIGestureRecognizerStateEnded;
        [self _fire];
    }
    self.state = UIGestureRecognizerStatePossible;
    _waitAllUp = NO;
}
/* a scroll event as a pan (UIApplication.m handle_scroll): 0 starts at the pointer, 1 moves the translation by d,
   2 ends it; NO when the pan does not take it (touches down, or gestureRecognizerShouldBegin: says no) */
- (BOOL)_isim_scrollPhase:(int)phase delta:(CGPoint)d at:(CGPoint)wp time:(double)t {
    if (!self.enabled || (phase && _waitAllUp)) return NO;
    BOOL active = self.state == UIGestureRecognizerStateBegan || self.state == UIGestureRecognizerStateChanged;
    if (phase == 0) {
        if (self.isimTouches.count || active) return NO;
        _ns = 0; _waitAllUp = NO; self.startPoint = self.lastPoint = _down = wp; self.state = UIGestureRecognizerStatePossible;
        [self _sample:wp time:t];
        return YES;
    }
    if (phase == 1) {
        CGPoint p = CGPointMake(self.lastPoint.x + d.x, self.lastPoint.y + d.y);
        [self _sample:p time:t];
        self.lastPoint = p;
        if (active) { self.state = UIGestureRecognizerStateChanged; [self _fire]; return YES; }
        if (![self _isim_shouldBegin]) { self.state = UIGestureRecognizerStatePossible; return NO; }
        self.state = UIGestureRecognizerStateBegan; [self _fire];
        return YES;
    }
    if (active) { self.state = UIGestureRecognizerStateEnded; [self _fire]; }      /* the velocity of the last movement carries on */
    self.state = UIGestureRecognizerStatePossible;
    return YES;
}
- (CGPoint)locationInView:(UIView *)v { return [self.view.window convertPoint:self.lastPoint toView:v]; }
- (CGPoint)_isim_downLocationInView:(UIView *)v { return [self.view.window convertPoint:_down toView:v]; }
/* Samples live in window space so moving the recognizer's view cannot change the translation.
   Convert vectors with two points to cancel the destination's origin, including any scroll offset. */
static CGPoint pan_vector(CGPoint v, UIView *space, BOOL toWindow) {
    if (!space) return v;
    CGPoint origin = toWindow ? [space convertPoint:CGPointZero toView:nil] : [space convertPoint:CGPointZero fromView:nil];
    CGPoint end = toWindow ? [space convertPoint:v toView:nil] : [space convertPoint:v fromView:nil];
    return CGPointMake(end.x - origin.x, end.y - origin.y);
}
- (CGPoint)translationInView:(UIView *)v { return pan_vector(CGPointMake(self.lastPoint.x - self.startPoint.x, self.lastPoint.y - self.startPoint.y), v, NO); }
- (CGPoint)_isim_downPoint { return _down; }          /* where the touches went down (before the movement threshold) */
- (void)setTranslation:(CGPoint)t inView:(UIView *)v {
    t = pan_vector(t, v, YES);
    self.startPoint = CGPointMake(self.lastPoint.x - t.x, self.lastPoint.y - t.y);
}
/* points per second over the last ~100 ms of movement */
- (CGPoint)velocityInView:(UIView *)v {
    if (_ns < 2) return CGPointZero;
    int last = _ns - 1, first = last;
    while (first > 0 && _times[last] - _times[first - 1] <= 0.1) first--;
    double dt = _times[last] - _times[first];
    if (dt <= 0.001) return CGPointZero;
    return pan_vector(CGPointMake((_samples[last].x - _samples[first].x) / dt, (_samples[last].y - _samples[first].y) / dt), v, NO);
}
@end
