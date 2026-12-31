/* UIKit attributed-string keys, NSParagraphStyle, NSShadow, string drawing (NSString / NSAttributedString),
 * offscreen image contexts (UIGraphicsBeginImageContext, UIGraphicsImageRenderer) and PNG/JPEG export.
 * Attributed text is turned into Pango markup and drawn by the host. */
#import "UIKitPrivate.h"
#import "UITextKitPrivate.h"
#include <math.h>

NSAttributedStringKey const NSFontAttributeName = @"NSFont";
NSAttributedStringKey const NSParagraphStyleAttributeName = @"NSParagraphStyle";
NSAttributedStringKey const NSForegroundColorAttributeName = @"NSColor";
NSAttributedStringKey const NSBackgroundColorAttributeName = @"NSBackgroundColor";
NSAttributedStringKey const NSLigatureAttributeName = @"NSLigature";
NSAttributedStringKey const NSKernAttributeName = @"NSKern";
NSAttributedStringKey const NSTrackingAttributeName = @"NSTracking";
NSAttributedStringKey const NSStrikethroughStyleAttributeName = @"NSStrikethrough";
NSAttributedStringKey const NSUnderlineStyleAttributeName = @"NSUnderline";
NSAttributedStringKey const NSStrokeColorAttributeName = @"NSStrokeColor";
NSAttributedStringKey const NSStrokeWidthAttributeName = @"NSStrokeWidth";
NSAttributedStringKey const NSShadowAttributeName = @"NSShadow";
NSAttributedStringKey const NSAttachmentAttributeName = @"NSAttachment";
NSAttributedStringKey const NSLinkAttributeName = @"NSLink";
NSAttributedStringKey const NSBaselineOffsetAttributeName = @"NSBaselineOffset";
NSAttributedStringKey const NSUnderlineColorAttributeName = @"NSUnderlineColor";
NSAttributedStringKey const NSStrikethroughColorAttributeName = @"NSStrikethroughColor";
NSAttributedStringKey const NSObliquenessAttributeName = @"NSObliqueness";
NSAttributedStringKey const NSExpansionAttributeName = @"NSExpansion";
NSAttributedStringKey const NSTextHighlightStyleAttributeName = @"NSTextHighlightStyle";
NSAttributedStringKey const NSTextHighlightColorSchemeAttributeName = @"NSTextHighlightColorScheme";
NSAttributedStringTextHighlightStyle const NSTextHighlightStyleDefault = @"NSTextHighlightStyleDefault";
NSAttributedStringTextHighlightColorScheme const NSTextHighlightColorSchemeDefault = @"NSTextHighlightColorSchemeDefault",
    NSTextHighlightColorSchemePurple = @"NSTextHighlightColorSchemePurple", NSTextHighlightColorSchemePink = @"NSTextHighlightColorSchemePink",
    NSTextHighlightColorSchemeOrange = @"NSTextHighlightColorSchemeOrange", NSTextHighlightColorSchemeMint = @"NSTextHighlightColorSchemeMint",
    NSTextHighlightColorSchemeBlue = @"NSTextHighlightColorSchemeBlue";

/* ================= paragraph style, shadow ================= */
@interface NSParagraphStyle () {
@public
    CGFloat _ls, _ps, _hi, _ti, _fhi, _minLH, _maxLH, _lhm, _psb; NSTextAlignment _al; NSLineBreakMode _lbm; NSWritingDirection _wd; float _hy;
    NSArray<NSTextBlock *> *_tb;
    NSArray<NSTextTab *> *_tabs; NSArray<NSTextList *> *_lists; CGFloat _dti; NSLineBreakStrategy _lbs; BOOL _tighten, _hyphen;
}
- (id)_isim_copyAs:(Class)c;
@end
/* Apple's default stops: 12 left tabs 28 points apart */
static NSArray<NSTextTab *> *default_tabs(void) {
    static NSArray *tabs;
    if (!tabs) {
        NSMutableArray *a = [NSMutableArray array];
        for (int i = 1; i <= 12; i++) [a addObject:[[NSTextTab alloc] initWithTextAlignment:NSTextAlignmentLeft location:28 * i options:@{}]];
        tabs = a;
    }
    return tabs;
}
@implementation NSParagraphStyle
+ (NSWritingDirection)defaultWritingDirectionForLanguage:(NSString *)language {
    if (!language.length) return NSWritingDirectionNatural;
    return [NSLocale characterDirectionForLanguage:language] == NSLocaleLanguageDirectionRightToLeft ? NSWritingDirectionRightToLeft : NSWritingDirectionLeftToRight;
}
- (NSArray<NSTextTab *> *)tabStops { return _tabs ?: default_tabs(); }
- (CGFloat)defaultTabInterval { return _dti; }
- (NSArray<NSTextList *> *)textLists { return _lists ?: @[]; }
- (NSLineBreakStrategy)lineBreakStrategy { return _lbs; }
- (BOOL)allowsDefaultTighteningForTruncation { return _tighten; }
- (BOOL)usesDefaultHyphenation { return _hyphen; }
+ (NSParagraphStyle *)defaultParagraphStyle { static NSParagraphStyle *d; if (!d) d = [NSParagraphStyle new]; return d; }
- (instancetype)init { if ((self = [super init])) { _al = NSTextAlignmentNatural; _lbm = NSLineBreakByWordWrapping; _wd = NSWritingDirectionNatural; } return self; }
- (CGFloat)lineSpacing { return _ls; }
- (CGFloat)paragraphSpacing { return _ps; }
- (NSTextAlignment)alignment { return _al; }
- (CGFloat)headIndent { return _hi; }
- (CGFloat)tailIndent { return _ti; }
- (CGFloat)firstLineHeadIndent { return _fhi; }
- (CGFloat)minimumLineHeight { return _minLH; }
- (CGFloat)maximumLineHeight { return _maxLH; }
- (NSLineBreakMode)lineBreakMode { return _lbm; }
- (NSWritingDirection)baseWritingDirection { return _wd; }
- (CGFloat)lineHeightMultiple { return _lhm; }
- (CGFloat)paragraphSpacingBefore { return _psb; }
- (float)hyphenationFactor { return _hy; }
- (NSArray<NSTextBlock *> *)textBlocks { return _tb ?: @[]; }
- (id)_isim_copyAs:(Class)c {
    NSParagraphStyle *p = [c new];
    p->_ls = _ls; p->_ps = _ps; p->_hi = _hi; p->_ti = _ti; p->_fhi = _fhi; p->_minLH = _minLH; p->_maxLH = _maxLH; p->_lhm = _lhm; p->_psb = _psb;
    p->_al = _al; p->_lbm = _lbm; p->_wd = _wd; p->_hy = _hy; p->_tb = _tb;
    p->_tabs = _tabs; p->_lists = _lists; p->_dti = _dti; p->_lbs = _lbs; p->_tighten = _tighten; p->_hyphen = _hyphen;
    return p;
}
- (id)copyWithZone:(NSZone *)z { return [self _isim_copyAs:[NSParagraphStyle class]]; }
- (id)mutableCopyWithZone:(NSZone *)z { return [self _isim_copyAs:[NSMutableParagraphStyle class]]; }
- (BOOL)isEqual:(NSParagraphStyle *)o {
    return [o isKindOfClass:[NSParagraphStyle class]] && o->_ls == _ls && o->_ps == _ps && o->_al == _al && o->_lbm == _lbm && o->_hi == _hi && o->_fhi == _fhi && o->_ti == _ti
        && (o->_tb == _tb || [o.textBlocks isEqualToArray:self.textBlocks]) && [o.tabStops isEqualToArray:self.tabStops] && o->_dti == _dti
        && [o.textLists isEqualToArray:self.textLists] && o->_lbs == _lbs;     /* blocks compare by identity (a cell is not another cell) */
}
- (NSUInteger)hash { return (NSUInteger)_al * 31 + (NSUInteger)_lbm + (NSUInteger)(_ls * 7); }
@end
@implementation NSMutableParagraphStyle
@dynamic lineSpacing, paragraphSpacing, alignment, firstLineHeadIndent, headIndent, tailIndent, lineBreakMode, minimumLineHeight, maximumLineHeight,
         baseWritingDirection, lineHeightMultiple, paragraphSpacingBefore, hyphenationFactor, textBlocks, tabStops, defaultTabInterval, textLists,
         lineBreakStrategy, allowsDefaultTighteningForTruncation, usesDefaultHyphenation;
- (void)setLineSpacing:(CGFloat)v { _ls = v; }
- (void)setParagraphSpacing:(CGFloat)v { _ps = v; }
- (void)setAlignment:(NSTextAlignment)v { _al = v; }
- (void)setFirstLineHeadIndent:(CGFloat)v { _fhi = v; }
- (void)setHeadIndent:(CGFloat)v { _hi = v; }
- (void)setTailIndent:(CGFloat)v { _ti = v; }
- (void)setLineBreakMode:(NSLineBreakMode)v { _lbm = v; }
- (void)setMinimumLineHeight:(CGFloat)v { _minLH = v; }
- (void)setMaximumLineHeight:(CGFloat)v { _maxLH = v; }
- (void)setBaseWritingDirection:(NSWritingDirection)v { _wd = v; }
- (void)setLineHeightMultiple:(CGFloat)v { _lhm = v; }
- (void)setParagraphSpacingBefore:(CGFloat)v { _psb = v; }
- (void)setHyphenationFactor:(float)v { _hy = v; }
- (void)setTextBlocks:(NSArray<NSTextBlock *> *)v { _tb = v.count ? [v copy] : nil; }
/* nil resets the default stops; stops are kept in location order */
- (void)setTabStops:(NSArray<NSTextTab *> *)v {
    _tabs = v ? [v sortedArrayUsingComparator:^NSComparisonResult(NSTextTab *a, NSTextTab *b) { return a.location < b.location ? NSOrderedAscending : a.location > b.location ? NSOrderedDescending : NSOrderedSame; }] : nil;
}
- (void)setDefaultTabInterval:(CGFloat)v { _dti = MAX(0, v); }
- (void)setTextLists:(NSArray<NSTextList *> *)v { _lists = v.count ? [v copy] : nil; }
- (void)setLineBreakStrategy:(NSLineBreakStrategy)v { _lbs = v; }
- (void)setAllowsDefaultTighteningForTruncation:(BOOL)v { _tighten = v; }
- (void)setUsesDefaultHyphenation:(BOOL)v { _hyphen = v; }
- (void)addTabStop:(NSTextTab *)t { self.tabStops = [self.tabStops arrayByAddingObject:t]; }
- (void)removeTabStop:(NSTextTab *)t {
    NSMutableArray *a = [self.tabStops mutableCopy];
    for (NSUInteger i = 0; i < a.count; i++)
        if (((NSTextTab *)a[i]).location == t.location && ((NSTextTab *)a[i]).alignment == t.alignment) { [a removeObjectAtIndex:i]; break; }
    _tabs = a;
}
- (void)setParagraphStyle:(NSParagraphStyle *)o {
    NSParagraphStyle *c = [o _isim_copyAs:[NSParagraphStyle class]];
    _ls = c->_ls; _ps = c->_ps; _hi = c->_hi; _ti = c->_ti; _fhi = c->_fhi; _minLH = c->_minLH; _maxLH = c->_maxLH; _lhm = c->_lhm; _psb = c->_psb;
    _al = c->_al; _lbm = c->_lbm; _wd = c->_wd; _hy = c->_hy; _tb = c->_tb;
    _tabs = c->_tabs; _lists = c->_lists; _dti = c->_dti; _lbs = c->_lbs; _tighten = c->_tighten; _hyphen = c->_hyphen;
}
@end
@implementation NSShadow
- (instancetype)init { if ((self = [super init])) { _shadowOffset = CGSizeMake(0, -3); } return self; }
- (id)copyWithZone:(NSZone *)z { NSShadow *s = [NSShadow new]; s.shadowOffset = _shadowOffset; s.shadowBlurRadius = _shadowBlurRadius; s.shadowColor = _shadowColor; return s; }
- (BOOL)isEqual:(NSShadow *)o {
    return o == self || ([o isKindOfClass:[NSShadow class]] && CGSizeEqualToSize(o.shadowOffset, _shadowOffset) && o.shadowBlurRadius == _shadowBlurRadius &&
                         (o.shadowColor == _shadowColor || [o.shadowColor isEqual:_shadowColor]));
}
- (NSUInteger)hash { return (NSUInteger)(_shadowOffset.width * 31 + _shadowOffset.height * 7 + _shadowBlurRadius); }
@end
@implementation NSStringDrawingContext
- (CGFloat)actualScaleFactor { return 1; }
@end

/* ================= attributed text -> Pango markup ================= */
static void escape_into(NSMutableString *m, NSString *s) {
    NSUInteger from = m.length;            /* whole strings: a character may take two UTF-16 units */
    [m appendString:s];
    for (NSString *pair in @[@"&&amp;", @"<&lt;", @">&gt;"])
        [m replaceOccurrencesOfString:[pair substringToIndex:1] withString:[pair substringFromIndex:1] options:NSLiteralSearch range:NSMakeRange(from, m.length - from)];
}
static NSString *hex_of(UIColor *c, double *alpha) {
    double v[4]; isim_ui_rgba(c, v); if (alpha) *alpha = v[3];
    /* Keep the Pango #RRGGBB colour at two digits per channel even for extended sRGB. */
    for (int i = 0; i < 3; i++) v[i] = fmin(1, fmax(0, v[i]));
    return [NSString stringWithFormat:@"#%02x%02x%02x", (int)lround(v[0] * 255), (int)lround(v[1] * 255), (int)lround(v[2] * 255)];
}
/* Pango rejects 0% and drops the entire paragraph, including its measured width.
   Use the same subpixel alpha as a hidden shadow run for clear foregrounds. */
static void foreground_attrs(NSMutableString *m, UIColor *color) {
    double alpha;
    NSString *hex = hex_of(color, &alpha);
    int percent = (int)lround(fmin(1, fmax(0, alpha)) * 100);
    if (percent) [m appendFormat:@" foreground=\"%@\" fgalpha=\"%d%%\"", hex, percent];
    else [m appendFormat:@" foreground=\"%@\" fgalpha=\"1\"", hex];
}
/* UIFont.Weight (-1...1) to CSS weights, the same steps the host uses for plain text */
static int css_weight(double w) {
    return w < -0.7 ? 100 : w < -0.5 ? 200 : w < -0.1 ? 300 : w < 0.1 ? 400 : w < 0.26 ? 500 : w < 0.35 ? 600 : w < 0.5 ? 700 : w < 0.6 ? 800 : 900;
}
static void font_attrs(NSMutableString *m, UIFont *f, BOOL unkerned) {
    if (unkerned || f._isim_tabular)
        [m appendFormat:@" font_features=\"%@\"", unkerned && f._isim_tabular ? @"tnum, kern=0" : unkerned ? @"kern=0" : @"tnum"];
    if (!f) return;
    [m appendFormat:@" size=\"%ld\" weight=\"%d\"", lround(f.pointSize * 1024), css_weight(f._isim_weight)];   /* 1024ths of a point; the host lays out at 72 dpi (1 pt = 1 px) */
    if (f._isim_family.length) { [m appendString:@" font_family=\""]; escape_into(m, f._isim_family); [m appendString:@"\""]; }
    else if (f._isim_stretch) {
        int stretch = f._isim_stretch;
        if (isim_ui_glass()) [m appendFormat:@" font_family=\"system-ui wdth=%d\"", stretch];
        else [m appendFormat:@" font_desc=\"@wdth=%d.%d\"", stretch / 10, stretch % 10];
    }
    else if (isim_ui_glass()) [m appendFormat:@" font_family=\"system-ui%@\"", f._isim_mono ? @" mono" : f._isim_rounded ? @" rounded" : @""];
    else if (f._isim_mono) [m appendString:@" font_family=\"monospace\""];
    if (f._isim_italic) [m appendString:@" style=\"italic\""];
}
/* markup for the whole string; default font/colour apply where the string has none. Reports the first paragraph's
   alignment and line spacing (Pango lays out a paragraph style per layout). A shadow pass (shadow non-nil) keeps
   the glyphs that cast that shadow and hides the rest, with the same layout */
static NSString *markup(NSAttributedString *s, UIFont *defFont, UIColor *defColor, NSTextAlignment *align, CGFloat *spacing, NSShadow *shadow) {
    NSMutableString *m = [NSMutableString stringWithString:@"<span"];
    /* A legacy width is inherited separately from the font family. Apply it only to runs without a font.
       A label takes the first attributed font as its default. When that is the system serif, keep the
       outer system-ui marker that selects modern metrics, just as for a standalone attributed string. */
    BOOL modern = isim_ui_glass();
    BOOL perRun = modern ? [defFont._isim_design isEqualToString:UIFontDescriptorSystemDesignSerif] : defFont._isim_stretch != 0;
    UIFont *fallback = perRun ? defFont : nil;
    if (!fallback) font_attrs(m, defFont ?: [UIFont systemFontOfSize:17], NO);
    else if (modern) [m appendString:@" font_family=\"system-ui\""];
    foreground_attrs(m, defColor ?: UIColor.labelColor);
    [m appendString:@">"];
    __block BOOL first = YES;
    [s enumerateAttributesInRange:NSMakeRange(0, s.length) options:0 usingBlock:^(NSDictionary *attrs, NSRange r, BOOL *stop) {
        NSParagraphStyle *ps = attrs[NSParagraphStyleAttributeName];
        if (first) { first = NO; if (ps && align) *align = ps.alignment; if (ps && spacing) *spacing = ps.lineSpacing; }
        NSMutableString *span = [NSMutableString stringWithString:@"<span"];
        NSNumber *kern = attrs[NSKernAttributeName];
        font_attrs(span, attrs[NSFontAttributeName] ?: fallback, kern && !kern.doubleValue && isim_ui_glass());      /* a kern of 0 turns the font's own kerning off */
        BOOL hidden = shadow && ![shadow isEqual:attrs[NSShadowAttributeName]];
        UIColor *fg = attrs[NSForegroundColorAttributeName] ?: (attrs[NSLinkAttributeName] ? UIColor.linkColor : nil);
        if (hidden) [span appendString:@" fgalpha=\"1\""];         /* 1/65536: Pango has no fully transparent text */
        else if (fg) foreground_attrs(span, fg);
        UIColor *bg = shadow ? nil : attrs[NSBackgroundColorAttributeName];
        if (bg) { double al; NSString *h = hex_of(bg, &al); [span appendFormat:@" background=\"%@\" bgalpha=\"%d%%\"", h, (int)fmax(1, lround(al * 100))]; }
        if (!kern) kern = attrs[NSTrackingAttributeName];
        if (kern) [span appendFormat:@" letter_spacing=\"%ld\"", lround(kern.doubleValue * 1024)];
        NSInteger ul = hidden ? 0 : [attrs[NSUnderlineStyleAttributeName] integerValue];
        if (ul) [span appendFormat:@" underline=\"%@\"", (ul & 0xff) == NSUnderlineStyleDouble ? @"double" : @"single"];
        if (ul && attrs[NSUnderlineColorAttributeName]) [span appendFormat:@" underline_color=\"%@\"", hex_of(attrs[NSUnderlineColorAttributeName], NULL)];
        if (!hidden && [attrs[NSStrikethroughStyleAttributeName] integerValue]) {
            [span appendString:@" strikethrough=\"true\""];
            if (attrs[NSStrikethroughColorAttributeName]) [span appendFormat:@" strikethrough_color=\"%@\"", hex_of(attrs[NSStrikethroughColorAttributeName], NULL)];
        }
        NSNumber *rise = attrs[NSBaselineOffsetAttributeName];
        if (rise.doubleValue) [span appendFormat:@" rise=\"%ld\"", lround(rise.doubleValue * 1024)];
        if ([attrs[NSObliquenessAttributeName] doubleValue] > 0) [span appendString:@" style=\"italic\""];
        [span appendString:@">"];
        [m appendString:span];
        escape_into(m, [s.string substringWithRange:r]);
        [m appendString:@"</span>"];
    }];
    [m appendString:@"</span>"];
    return m;
}
NSString *isim_ui_markup(NSAttributedString *s, UIFont *defFont, UIColor *defColor, NSTextAlignment *align, CGFloat *spacing) {
    return markup(s, defFont, defColor, align, spacing, nil);
}
/* NSShadow: the distinct shadows in a string, and the markup of one's shadow pass */
NSArray<NSShadow *> *isim_ui_shadows(NSAttributedString *s) {
    NSMutableArray *out = [NSMutableArray array];
    if (s.length) [s enumerateAttribute:NSShadowAttributeName inRange:NSMakeRange(0, s.length) options:0 usingBlock:^(id v, NSRange r, BOOL *stop) {
        if ([v isKindOfClass:[NSShadow class]] && ![out containsObject:v]) [out addObject:v];
    }];
    return out;
}
NSString *isim_ui_shadow_markup(NSAttributedString *s, UIFont *defFont, UIColor *defColor, NSShadow *shadow) {
    return markup(s, defFont, defColor, NULL, NULL, shadow);
}
/* the shadow is painted from the alpha of what is drawn between begin and end (the shadow pass), which is discarded:
   blurred by shadowBlurRadius (a Gaussian of sigma radius / 2, like CALayer's), offset, in shadowColor (default
   black at 1/3 alpha) */
void isim_ui_shadow_begin(void) { isim_gfx_push_group(); }
void isim_ui_shadow_end(NSShadow *shadow, CGFloat alpha) {
    double c[4] = { 0, 0, 0, 1.0 / 3 };
    if ([shadow.shadowColor isKindOfClass:[UIColor class]]) isim_ui_rgba(shadow.shadowColor, c);
    else if (shadow.shadowColor) { CGColorRef cg = (__bridge CGColorRef)shadow.shadowColor; isim_ui_rgba([UIColor colorWithCGColor:cg], c); }
    c[3] *= alpha;
    isim_gfx_pop_group_shadow(c, fmax(0, shadow.shadowBlurRadius), shadow.shadowOffset.width, shadow.shadowOffset.height);
}
static int pango_align(NSTextAlignment a) {
    if (a == NSTextAlignmentNatural) a = isim_ui_drawing_rtl ? NSTextAlignmentRight : NSTextAlignmentLeft;   /* natural follows the layout direction */
    return a == NSTextAlignmentCenter ? 1 : a == NSTextAlignmentRight ? 2 : 0;
}
/* NSTextAttachment: a string with attachments is laid out by the TextKit engine (UITextKitEngine.m), which leaves
   room for each attachment at its character and draws its image there. The alignment given applies to paragraphs
   without a style */
static BOOL has_attachments(NSAttributedString *s) {
    __block BOOL found = NO;
    if (s.length) [s enumerateAttribute:NSAttachmentAttributeName inRange:NSMakeRange(0, s.length) options:0 usingBlock:^(id v, NSRange r, BOOL *stop) {
        if ([v isKindOfClass:[NSTextAttachment class]]) { found = YES; *stop = YES; }
    }];
    return found;
}
static __IsimTextEngine *attachment_engine(NSAttributedString *s, UIFont *f, UIColor *c, CGFloat maxw, NSInteger lines, NSTextAlignment align) {
    if (align != NSTextAlignmentNatural) {
        NSMutableAttributedString *m = [s mutableCopy];
        NSMutableParagraphStyle *ps = [NSMutableParagraphStyle new]; ps.alignment = align;
        [s enumerateAttribute:NSParagraphStyleAttributeName inRange:NSMakeRange(0, s.length) options:0 usingBlock:^(id v, NSRange r, BOOL *stop) {
            if (!v) [m addAttribute:NSParagraphStyleAttributeName value:ps range:r];
        }];
        s = m;
    }
    return [[__IsimTextEngine alloc] initWithString:s width:maxw padding:0 font:f ?: [UIFont systemFontOfSize:17] color:c ?: UIColor.labelColor
                                           maxLines:(NSUInteger)MAX(0, lines) extraLine:NO];
}
BOOL isim_ui_has_text_blocks(NSAttributedString *s);
CGSize isim_ui_text_blocks_layout(NSAttributedString *s, UIFont *font, UIColor *color, CGFloat maxw, CGPoint origin, BOOL draw, CGFloat alpha);
CGSize isim_ui_measure_attributed(NSAttributedString *s, UIFont *f, UIColor *c, CGFloat maxw, NSInteger lines) {
    return isim_ui_measure_attributed_label(s, f, c, maxw, lines, 0);
}
CGSize isim_ui_measure_attributed_label(NSAttributedString *s, UIFont *f, UIColor *c, CGFloat maxw, NSInteger lines, IsimLabelStyle style) {
    if (!s.length) return CGSizeZero;
    if (isim_ui_has_text_blocks(s)) return isim_ui_text_blocks_layout(s, f, c, maxw, CGPointZero, NO, 1);   /* UITextBlocks.m */
    if (has_attachments(s)) { CGRect u = attachment_engine(s, f, c, maxw, lines, NSTextAlignmentNatural).usedRect; return CGSizeMake(CGRectGetMaxX(u), CGRectGetMaxY(u)); }
    NSTextAlignment al = NSTextAlignmentNatural; CGFloat sp = 0;
    NSString *mk = isim_ui_markup(s, f, c, &al, &sp);
    double w, h; isim_text_measure_markup(mk.UTF8String, maxw, (int)lines, pango_align(al) | style, sp, &w, &h);
    return CGSizeMake(w, h);
}
/* Strings report the exact size of their text; labels round it up to pixels. */
enum { IsimExactSize = 512 };
/* the ink of tall scripts outside the line boxes (UILetterformAwareSizingRuleOversize) */
UIEdgeInsets isim_ui_ink_overhang(NSAttributedString *s, UIFont *f, UIColor *c, CGFloat maxw, NSInteger lines) {
    if (!s.length || isim_ui_has_text_blocks(s)) return UIEdgeInsetsZero;
    NSTextAlignment al = NSTextAlignmentNatural; CGFloat sp = 0;
    NSString *mk = isim_ui_markup(s, f, c, &al, &sp);
    double above, below; isim_text_ink_markup(mk.UTF8String, maxw, (int)lines, pango_align(al), sp, &above, &below);
    return UIEdgeInsetsMake(above, 0, below, 0);
}
void isim_ui_draw_attributed(NSAttributedString *s, UIFont *f, UIColor *c, CGRect r, NSTextAlignment align, NSInteger lines, CGFloat alpha) {
    isim_ui_draw_attributed_label(s, f, c, r, align, lines, alpha, 0);
}
void isim_ui_draw_attributed_label(NSAttributedString *s, UIFont *f, UIColor *c, CGRect r, NSTextAlignment align, NSInteger lines, CGFloat alpha, IsimLabelStyle style) {
    if (!s.length) return;
    if (isim_ui_has_text_blocks(s)) {
        CGSize sz = isim_ui_text_blocks_layout(s, f, c, r.size.width, CGPointZero, NO, 1);
        isim_ui_text_blocks_layout(s, f, c, r.size.width, CGPointMake(r.origin.x, r.origin.y + fmax(0, (r.size.height - sz.height) / 2)), YES, alpha);
        return;
    }
    if (has_attachments(s)) {
        __IsimTextEngine *e = attachment_engine(s, f, c, r.size.width, lines, align);
        double y = r.origin.y + fmax(0, isim_ui_centered(r.size.height, CGRectGetMaxY(e.usedRect)));   /* vertically centred like UILabel */
        isim_gfx_save();
        if (alpha < 1) isim_gfx_push_group();
        [e drawRange:NSMakeRange(0, s.length) atPoint:CGPointMake(r.origin.x, y) skipAttachmentViews:NO];
        if (alpha < 1) isim_gfx_pop_group(alpha);
        isim_gfx_restore();
        return;
    }
    NSTextAlignment al = align; CGFloat sp = 0;
    NSString *mk = isim_ui_markup(s, f, c, &al, &sp);
    double rgba[4] = { 0, 0, 0, alpha };
    int layout = pango_align(al) | style;
    double w, h; isim_text_measure_markup(mk.UTF8String, r.size.width, (int)lines, layout, sp, &w, &h);
    double y = r.origin.y + fmax(0, isim_ui_centered(r.size.height, h));     /* vertically centred like UILabel */
    isim_gfx_save();
    for (NSShadow *sh in isim_ui_shadows(s)) {
        isim_ui_shadow_begin();
        isim_text_draw_markup(isim_ui_shadow_markup(s, f, c, sh).UTF8String, r.origin.x, y, r.size.width, (int)lines, layout, sp, rgba);
        isim_ui_shadow_end(sh, alpha);
    }
    if (alpha < 1) isim_gfx_push_group();
    isim_text_draw_markup(mk.UTF8String, r.origin.x, y, r.size.width, (int)lines, layout, sp, rgba);
    if (alpha < 1) isim_gfx_pop_group(alpha);
    isim_gfx_restore();
}

/* ================= string drawing ================= */
static NSAttributedString *attributed(NSString *s, NSDictionary *attrs) { return [[NSAttributedString alloc] initWithString:s ?: @"" attributes:attrs]; }
@implementation NSString (NSStringDrawing)
- (CGSize)sizeWithAttributes:(NSDictionary *)attrs { return attributed(self, attrs).size; }
- (void)drawAtPoint:(CGPoint)p withAttributes:(NSDictionary *)attrs { [attributed(self, attrs) drawAtPoint:p]; }
- (void)drawInRect:(CGRect)r withAttributes:(NSDictionary *)attrs { [attributed(self, attrs) drawInRect:r]; }
- (void)drawWithRect:(CGRect)r options:(NSStringDrawingOptions)o attributes:(NSDictionary *)attrs context:(NSStringDrawingContext *)c { [attributed(self, attrs) drawWithRect:r options:o context:c]; }
- (CGRect)boundingRectWithSize:(CGSize)size options:(NSStringDrawingOptions)o attributes:(NSDictionary *)attrs context:(NSStringDrawingContext *)c {
    return [attributed(self, attrs) boundingRectWithSize:size options:o context:c];
}
@end
@implementation NSAttributedString (NSStringDrawing)
- (CGSize)size { return isim_ui_measure_attributed_label(self, nil, nil, 0, 0, IsimExactSize); }
- (void)_isim_drawTop:(CGRect)r lines:(NSInteger)lines {
    if (!self.length) return;
    if (isim_ui_has_text_blocks(self)) {
        isim_gfx_save();
        if (r.size.width > 0 && r.size.height > 0) isim_gfx_clip_rounded(r.origin.x, r.origin.y, r.size.width, r.size.height, 0);
        isim_ui_text_blocks_layout(self, nil, nil, r.size.width, r.origin, YES, 1);
        isim_gfx_restore();
        return;
    }
    if (has_attachments(self)) {
        isim_gfx_save();
        if (r.size.width > 0 && r.size.height > 0) isim_gfx_clip_rounded(r.origin.x, r.origin.y, r.size.width, r.size.height, 0);
        [attachment_engine(self, nil, nil, r.size.width, lines, NSTextAlignmentNatural) drawRange:NSMakeRange(0, self.length) atPoint:r.origin skipAttachmentViews:NO];
        isim_gfx_restore();
        return;
    }
    NSTextAlignment al = NSTextAlignmentNatural; CGFloat sp = 0;
    NSString *mk = isim_ui_markup(self, nil, nil, &al, &sp);
    double rgba[4] = { 0, 0, 0, 1 };
    isim_gfx_save();
    if (r.size.width > 0 && r.size.height > 0) isim_gfx_clip_rounded(r.origin.x, r.origin.y, r.size.width, r.size.height, 0);
    for (NSShadow *sh in isim_ui_shadows(self)) {
        isim_ui_shadow_begin();
        isim_text_draw_markup(isim_ui_shadow_markup(self, nil, nil, sh).UTF8String, r.origin.x, r.origin.y, r.size.width, (int)lines, pango_align(al), sp, rgba);
        isim_ui_shadow_end(sh, 1);
    }
    isim_text_draw_markup(mk.UTF8String, r.origin.x, r.origin.y, r.size.width, (int)lines, pango_align(al), sp, rgba);
    isim_gfx_restore();
}
- (void)drawAtPoint:(CGPoint)p { [self _isim_drawTop:CGRectMake(p.x, p.y, 0, 0) lines:0]; }
- (void)drawInRect:(CGRect)r { [self _isim_drawTop:r lines:0]; }
- (void)drawWithRect:(CGRect)r options:(NSStringDrawingOptions)o context:(NSStringDrawingContext *)c {
    if (o & NSStringDrawingUsesLineFragmentOrigin) [self _isim_drawTop:r lines:0];
    else [self _isim_drawTop:CGRectMake(r.origin.x, r.origin.y, 0, 0) lines:1];      /* single line at the baseline origin */
}
- (CGRect)boundingRectWithSize:(CGSize)size options:(NSStringDrawingOptions)o context:(NSStringDrawingContext *)c {
    CGFloat w = (o & NSStringDrawingUsesLineFragmentOrigin) && size.width > 0 && size.width < 1e7 ? size.width : 0;
    CGSize s = isim_ui_measure_attributed_label(self, nil, nil, w, 0, IsimExactSize);
    return CGRectMake(0, 0, s.width, fmin(s.height, size.height > 0 ? size.height : s.height));
}
@end

/* ================= offscreen image contexts ================= */
@interface UIImage (IsimHandle)
+ (UIImage *)_isim_imageWithHandle:(int)h scale:(CGFloat)scale;
@end
static __thread CGFloat ctx_scales[16]; static __thread int nscales;   /* this thread's image contexts, as on iOS (#717) */
void UIGraphicsBeginImageContextWithOptions(CGSize size, BOOL opaque, CGFloat scale) {
    if (scale <= 0) scale = isim_ui_device()->scale;
    if (!isim_gfx_offscreen_begin(size.width, size.height, scale, opaque)) { NSLog(@"isim: UIGraphicsBeginImageContext: invalid size %@", NSStringFromCGSize(size)); return; }
    ctx_scales[nscales++] = scale;            /* isim_gfx_offscreen_begin allows 16 per thread */
    CGContextSaveGState(UIGraphicsGetCurrentContext());
}
void UIGraphicsBeginImageContext(CGSize size) { UIGraphicsBeginImageContextWithOptions(size, NO, 1); }
UIImage *UIGraphicsGetImageFromCurrentImageContext(void) {
    if (!nscales) return nil;
    int h = isim_gfx_offscreen_snapshot();
    return h ? [UIImage _isim_imageWithHandle:h scale:ctx_scales[nscales - 1]] : nil;
}
void UIGraphicsEndImageContext(void) {
    if (!nscales) return;
    CGContextRestoreGState(UIGraphicsGetCurrentContext());
    nscales--;
    isim_gfx_offscreen_end();
}
/* a bitmap/PDF context pushed here becomes the target of UIKit drawing (UIImage/NSString/UIBezierPath) until popped */
void UIGraphicsPushContext(CGContextRef c) { if (!c) return; isim_cg_push_current(c); CGContextSaveGState(c); }
void UIGraphicsPopContext(void) { CGContextRestoreGState(UIGraphicsGetCurrentContext()); isim_cg_pop_current(); }

NSData *UIImagePNGRepresentation(UIImage *img) {
    if (!img) return nil;
    CGSize s = img.size; CGFloat sc = img.scale > 0 ? img.scale : 1;
    if (s.width <= 0 || s.height <= 0) return nil;
    UIGraphicsBeginImageContextWithOptions(s, NO, sc);
    [img drawInRect:CGRectMake(0, 0, s.width, s.height)];
    int h = isim_gfx_offscreen_snapshot();
    UIGraphicsEndImageContext();
    unsigned char *bytes = NULL; long n = h ? isim_image_encode(h, 0, 1, &bytes) : 0;
    if (h) isim_image_free(h);
    NSData *d = n > 0 ? [NSData dataWithBytes:bytes length:(NSUInteger)n] : nil;
    isim_image_bytes_free(bytes);
    return d;
}
NSData *UIImageJPEGRepresentation(UIImage *img, CGFloat q) {
    if (!img) return nil;
    CGSize s = img.size; CGFloat sc = img.scale > 0 ? img.scale : 1;
    if (s.width <= 0 || s.height <= 0) return nil;
    UIGraphicsBeginImageContextWithOptions(s, YES, sc);
    [img drawInRect:CGRectMake(0, 0, s.width, s.height)];
    int h = isim_gfx_offscreen_snapshot();
    UIGraphicsEndImageContext();
    unsigned char *bytes = NULL; long n = h ? isim_image_encode(h, 1, q, &bytes) : 0;
    if (h) isim_image_free(h);
    NSData *d = n > 0 ? [NSData dataWithBytes:bytes length:(NSUInteger)n] : nil;
    isim_image_bytes_free(bytes);
    return d;
}
/* iOS 17: HEIC through host_heif.c (ffmpeg's libx265); nil without the encoder */
NSData *UIImageHEICRepresentation(UIImage *img) {
    if (!img) return nil;
    CGSize s = img.size; CGFloat sc = img.scale > 0 ? img.scale : 1;
    if (s.width <= 0 || s.height <= 0) return nil;
    UIGraphicsBeginImageContextWithOptions(s, YES, sc);
    [img drawInRect:CGRectMake(0, 0, s.width, s.height)];
    int h = isim_gfx_offscreen_snapshot();
    UIGraphicsEndImageContext();
    unsigned char *bytes = NULL; long n = h ? isim_image_encode(h, 3, 0.8, &bytes) : 0;
    if (h) isim_image_free(h);
    NSData *d = n > 0 ? [NSData dataWithBytes:bytes length:(NSUInteger)n] : nil;
    isim_image_bytes_free(bytes);
    return d;
}

/* ================= UIGraphicsImageRenderer ================= */
@interface UIGraphicsRendererFormat ()
@property (nonatomic, readwrite) CGRect bounds;
@end
@implementation UIGraphicsRendererFormat
+ (instancetype)defaultFormat { return [self new]; }
+ (instancetype)preferredFormat { return [self new]; }
- (id)copyWithZone:(NSZone *)z { UIGraphicsRendererFormat *f = [[self class] new]; f.bounds = _bounds; return f; }
@end
@implementation UIGraphicsImageRendererFormat
- (instancetype)init { if ((self = [super init])) { _scale = isim_ui_device()->scale; _preferredRange = UIGraphicsImageRendererFormatRangeAutomatic; } return self; }
/* the scale of a trait collection (its display scale; else the device's) */
+ (instancetype)formatForTraitCollection:(UITraitCollection *)traits {
    UIGraphicsImageRendererFormat *f = [self new];
    if (traits.displayScale > 0) f.scale = traits.displayScale;
    return f;
}
- (BOOL)supportsHighDynamicRange { return NO; }      /* isim renders standard dynamic range */
- (id)copyWithZone:(NSZone *)z { UIGraphicsImageRendererFormat *f = [super copyWithZone:z]; f.scale = _scale; f.opaque = _opaque; f.preferredRange = _preferredRange; return f; }
@end
@interface UIGraphicsRendererContext ()
@property (nonatomic, readwrite, strong) UIGraphicsRendererFormat *format;
@end
@implementation UIGraphicsRendererContext { CGContextRef _isimCG; }
- (CGContextRef)CGContext { return _isimCG ?: UIGraphicsGetCurrentContext(); }
- (void)_isim_setCG:(CGContextRef)c { _isimCG = c; }
- (void)fillRect:(CGRect)r { CGContextFillRect(self.CGContext, r); }
- (void)strokeRect:(CGRect)r { CGContextStrokeRect(self.CGContext, r); }
- (void)clipToRect:(CGRect)r { CGContextClipToRect(self.CGContext, r); }
@end
@implementation UIGraphicsImageRendererContext
- (UIImage *)currentImage { return UIGraphicsGetImageFromCurrentImageContext(); }
@end
@interface UIGraphicsRenderer ()
@property (nonatomic, readwrite, strong) UIGraphicsRendererFormat *format;
@property (nonatomic) CGRect isimBounds;
@end
@implementation UIGraphicsRenderer
- (instancetype)initWithBounds:(CGRect)b { return [self initWithBounds:b format:[UIGraphicsImageRendererFormat defaultFormat]]; }
- (instancetype)initWithBounds:(CGRect)b format:(UIGraphicsRendererFormat *)f {
    if ((self = [super init])) { _isimBounds = b; _format = [f copy]; _format.bounds = b; }
    return self;
}
- (BOOL)allowsImageOutput { return YES; }
/* subclassing hooks (UIGraphicsRendererProtected): a renderer draws into the CGContext its class makes for the format,
   handing the actions a context object of its class */
+ (Class)rendererContextClass { return [UIGraphicsRendererContext class]; }
+ (CGContextRef)contextWithFormat:(UIGraphicsRendererFormat *)f {
    CGRect b = f.bounds;
    CGFloat sc = [f isKindOfClass:[UIGraphicsImageRendererFormat class]] && ((UIGraphicsImageRendererFormat *)f).scale > 0 ? ((UIGraphicsImageRendererFormat *)f).scale : 1;
    size_t w = (size_t)ceil(b.size.width * sc), h = (size_t)ceil(b.size.height * sc);
    if (!w || !h) return NULL;
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, w, h, 8, 0, cs, (CGBitmapInfo)kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(cs);
    if (!c) return NULL;
    CGContextTranslateCTM(c, 0, h); CGContextScaleCTM(c, sc, -sc);       /* UIKit coordinates: origin top left, points */
    CGContextTranslateCTM(c, -b.origin.x, -b.origin.y);
    return c;
}
+ (void)prepareCGContext:(CGContextRef)context withRendererContext:(UIGraphicsRendererContext *)rendererContext {}
- (BOOL)runDrawingActions:(UIGraphicsDrawingActions)actions completionActions:(UIGraphicsDrawingActions)completion error:(NSError **)error {
    CGContextRef c = [self.class contextWithFormat:self.format];
    if (!c) {
        if (error) *error = [NSError errorWithDomain:NSCocoaErrorDomain code:256 userInfo:@{ NSLocalizedDescriptionKey: @"The renderer could not make a context." }];
        return NO;
    }
    UIGraphicsRendererContext *rc = [[self.class rendererContextClass] new];
    rc.format = self.format; [rc _isim_setCG:c];
    [self.class prepareCGContext:c withRendererContext:rc];
    UIGraphicsPushContext(c);
    if (actions) actions(rc);
    if (completion) completion(rc);
    UIGraphicsPopContext();
    [rc _isim_setCG:NULL];
    CGContextRelease(c);
    return YES;
}
@end
@implementation UIGraphicsImageRenderer
+ (Class)rendererContextClass { return [UIGraphicsImageRendererContext class]; }
- (instancetype)initWithSize:(CGSize)s { return [self initWithBounds:CGRectMake(0, 0, s.width, s.height) format:[UIGraphicsImageRendererFormat defaultFormat]]; }
- (instancetype)initWithSize:(CGSize)s format:(UIGraphicsImageRendererFormat *)f { return [self initWithBounds:CGRectMake(0, 0, s.width, s.height) format:f]; }
- (instancetype)initWithBounds:(CGRect)b format:(UIGraphicsImageRendererFormat *)f { return [super initWithBounds:b format:f]; }
- (int)_render:(UIGraphicsImageDrawingActions)actions scale:(CGFloat *)scaleOut {
    UIGraphicsImageRendererFormat *f = (UIGraphicsImageRendererFormat *)self.format;
    CGRect b = self.isimBounds; CGFloat scale = [f isKindOfClass:[UIGraphicsImageRendererFormat class]] && f.scale > 0 ? f.scale : isim_ui_device()->scale;
    BOOL opaque = [f isKindOfClass:[UIGraphicsImageRendererFormat class]] && f.opaque;
    UIGraphicsBeginImageContextWithOptions(b.size, opaque, scale);
    if (!nscales) return 0;
    CGContextTranslateCTM(UIGraphicsGetCurrentContext(), -b.origin.x, -b.origin.y);
    UIGraphicsImageRendererContext *ctx = [UIGraphicsImageRendererContext new]; ctx.format = f;
    if (actions) actions(ctx);
    int h = isim_gfx_offscreen_snapshot();
    UIGraphicsEndImageContext();
    *scaleOut = scale;
    return h;
}
- (UIImage *)imageWithActions:(UIGraphicsImageDrawingActions)actions {
    CGFloat scale = 1; int h = [self _render:actions scale:&scale];
    return h ? [UIImage _isim_imageWithHandle:h scale:scale] : [UIImage new];
}
- (NSData *)_encode:(int)fmt quality:(CGFloat)q actions:(UIGraphicsImageDrawingActions)actions {
    CGFloat scale = 1; int h = [self _render:actions scale:&scale];
    unsigned char *bytes = NULL; long n = h ? isim_image_encode(h, fmt, q, &bytes) : 0;
    if (h) isim_image_free(h);
    NSData *d = [NSData dataWithBytes:bytes length:(NSUInteger)MAX(n, 0)];
    isim_image_bytes_free(bytes);
    return d;
}
- (NSData *)PNGDataWithActions:(UIGraphicsImageDrawingActions)actions { return [self _encode:0 quality:1 actions:actions]; }
- (NSData *)JPEGDataWithCompressionQuality:(CGFloat)q actions:(UIGraphicsImageDrawingActions)actions { return [self _encode:1 quality:q actions:actions]; }
@end
