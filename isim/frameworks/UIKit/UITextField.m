/* UITextField: single-line text input implementing UITextInput (selection, marked text, edit menu, selection
 * gestures and keyboard navigation shared with UITextView in UITextInput.m). Becoming first responder brings up
 * isim's system keyboard (UIKeyboard.m); the hardware keyboard and ISIM_SCRIPT "type"/"key" also edit it.
 * A private multi-line mode (_isim_minLines/_isim_maxLines) backs SwiftUI's TextField(axis: .vertical) and
 * TextEditor. The caret does not blink (stable screenshots). */
#import "UITextInputImpl.h"
#import <objc/runtime.h>
#include <math.h>

NSNotificationName const UITextFieldTextDidBeginEditingNotification = @"UITextFieldTextDidBeginEditingNotification";
NSNotificationName const UITextFieldTextDidEndEditingNotification = @"UITextFieldTextDidEndEditingNotification";
NSNotificationName const UITextFieldTextDidChangeNotification = @"UITextFieldTextDidChangeNotification";

@interface UITextField () <IsimEditableText>
@end
NSString *const UITextFieldDidEndEditingReasonKey = @"UITextFieldDidEndEditingReasonKey";
@implementation UITextField {
    NSString *_storage;
    NSRange _sel;
    BOOL _editing;
    CGFloat _scrollX;                       /* single line: horizontal scroll that keeps the caret visible */
    NSInteger _isim_minLines, _isim_maxLines; BOOL _isim_multi;
}
@dynamic supportsAdaptiveImageGlyph;                         /* (IsimAdaptiveImageGlyph) */
@synthesize sizingRule = _sizingRule;     /* UILetterformAwareAdjusting (iOS 17) */
/* the alignment text is laid out with: natural is right aligned right to left */
- (NSTextAlignment)_isim_alignment { return _textAlignment == NSTextAlignmentNatural ? ([self _isim_isRTL] ? NSTextAlignmentRight : NSTextAlignmentLeft) : _textAlignment; }
- (void)_isim_setLineLimitMin:(NSInteger)minLines max:(NSInteger)maxLines { _isim_minLines = minLines; _isim_maxLines = maxLines; _isim_multi = YES; [self _changed]; }
@synthesize autocapitalizationType = _autocapitalizationType, autocorrectionType = _autocorrectionType, spellCheckingType = _spellCheckingType,
    keyboardType = _keyboardType, keyboardAppearance = _keyboardAppearance, returnKeyType = _returnKeyType,
    enablesReturnKeyAutomatically = _enablesReturnKeyAutomatically, secureTextEntry = _secureTextEntry, textContentType = _textContentType,
    smartQuotesType = _smartQuotesType, smartDashesType = _smartDashesType, smartInsertDeleteType = _smartInsertDeleteType,
    inlinePredictionType = _inlinePredictionType, passwordRules = _passwordRules;
- (instancetype)initWithFrame:(CGRect)f {
    if ((self = [super initWithFrame:f])) {
        _storage = @""; _font = [UIFont systemFontOfSize:17]; _textColor = UIColor.labelColor;
        _textAlignment = NSTextAlignmentNatural; _autocapitalizationType = UITextAutocapitalizationTypeSentences;
        [self setContentHuggingPriority:250 forAxis:UILayoutConstraintAxisHorizontal];
        [self setContentHuggingPriority:251 forAxis:UILayoutConstraintAxisVertical];
        isim_ui_text_install(self);
    }
    return self;
}
- (NSString *)text { return _storage; }
- (void)setText:(NSString *)t {
    t = t ?: @"";
    if ([t isEqualToString:_storage]) return;
    isim_ti_clear_undo(self);
    _storage = [t copy]; _sel = NSMakeRange(_storage.length, 0);
    isim_ui_set_marked_range(self, NSMakeRange(NSNotFound, 0));
    [self _changed];
}
- (void)setTextAlignment:(NSTextAlignment)alignment {
    if (_textAlignment == alignment) return;
    _textAlignment = alignment;
    isim_ui_set_needs_display();
}
- (void)setClearButtonMode:(UITextFieldViewMode)mode {
    if (_clearButtonMode == mode) return;
    _clearButtonMode = mode;
    [self _changed];                           /* the right view and clear button share a slot */
}
- (void)setFont:(UIFont *)f { _font = f ?: [UIFont systemFontOfSize:17]; [self _changed]; }
- (void)setTextColor:(UIColor *)c { _textColor = c ?: UIColor.labelColor; isim_ui_set_needs_display(); }
- (void)setBorderStyle:(UITextBorderStyle)b { _borderStyle = b; [self _changed]; }
- (void)_changed { [self invalidateIntrinsicContentSize]; [self setNeedsLayout]; isim_ui_set_needs_display(); }

/* ---- attributed text, backgrounds (stored outside the instance: apps' subclasses keep their size) ---- */
static char kAttrPlaceholder, kAllowsAttrs, kTyping, kBackground, kDisabledBackground, kParagraph;
static id tf_get(id o, const void *k) { return objc_getAssociatedObject(o, k); }
static void tf_put(id o, const void *k, id v) { objc_setAssociatedObject(o, k, v, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
- (NSDictionary *)defaultTextAttributes {
    NSMutableDictionary *d = [NSMutableDictionary dictionaryWithObjectsAndKeys:_font, NSFontAttributeName, _textColor, NSForegroundColorAttributeName, nil];
    NSMutableParagraphStyle *ps = [tf_get(self, &kParagraph) mutableCopy] ?: [NSMutableParagraphStyle new];
    ps.alignment = _textAlignment;
    d[NSParagraphStyleAttributeName] = ps;
    return d;
}
- (void)setDefaultTextAttributes:(NSDictionary *)a {
    if ([a[NSFontAttributeName] isKindOfClass:[UIFont class]]) _font = a[NSFontAttributeName];
    if ([a[NSForegroundColorAttributeName] isKindOfClass:[UIColor class]]) _textColor = a[NSForegroundColorAttributeName];
    NSParagraphStyle *ps = a[NSParagraphStyleAttributeName];
    if ([ps isKindOfClass:[NSParagraphStyle class]]) { _textAlignment = ps.alignment; tf_put(self, &kParagraph, [ps copy]); }
    [self _changed];
}
- (NSAttributedString *)attributedText { return [[NSAttributedString alloc] initWithString:_storage attributes:self.defaultTextAttributes]; }
- (void)setAttributedText:(NSAttributedString *)t {
    isim_ti_clear_undo(self);
    if (t.length) {                                     /* one style: the first character's */
        NSMutableDictionary *a = [self.defaultTextAttributes mutableCopy];
        [a addEntriesFromDictionary:[t attributesAtIndex:0 effectiveRange:NULL]];
        self.defaultTextAttributes = a;
    }
    self.text = t.string;
}
- (void)setPlaceholder:(NSString *)p {
    tf_put(self, &kAttrPlaceholder, nil);       /* the new plain string replaces any earlier attributed one */
    _placeholder = [p copy];
    [self _changed];
}
- (NSAttributedString *)attributedPlaceholder {
    NSAttributedString *a = tf_get(self, &kAttrPlaceholder);
    if (a) return a;
    return _placeholder ? [[NSAttributedString alloc] initWithString:_placeholder attributes:@{ NSFontAttributeName: _font, NSForegroundColorAttributeName: UIColor.placeholderTextColor }] : nil;
}
- (void)setAttributedPlaceholder:(NSAttributedString *)a { tf_put(self, &kAttrPlaceholder, [a copy]); _placeholder = [a.string copy]; [self _changed]; }
- (BOOL)allowsEditingTextAttributes { return [tf_get(self, &kAllowsAttrs) boolValue]; }
- (void)setAllowsEditingTextAttributes:(BOOL)b { tf_put(self, &kAllowsAttrs, @(b)); }
- (NSDictionary *)typingAttributes { return _editing ? (tf_get(self, &kTyping) ?: self.defaultTextAttributes) : nil; }
- (void)setTypingAttributes:(NSDictionary *)a { tf_put(self, &kTyping, [a copy]); }
- (UIImage *)background { return tf_get(self, &kBackground); }
- (void)setBackground:(UIImage *)i { tf_put(self, &kBackground, i); isim_ui_set_needs_display(); }
- (UIImage *)disabledBackground { return tf_get(self, &kDisabledBackground); }
- (void)setDisabledBackground:(UIImage *)i { tf_put(self, &kDisabledBackground, i); isim_ui_set_needs_display(); }

/* ---- overlay views ---- */
- (BOOL)_shows:(UITextFieldViewMode)m {
    switch (m) {
    case UITextFieldViewModeAlways: return YES;
    case UITextFieldViewModeWhileEditing: return _editing;
    case UITextFieldViewModeUnlessEditing: return !_editing;
    default: return NO;
    }
}
- (BOOL)_showsLeft { return _leftView && [self _shows:_leftViewMode]; }
- (BOOL)_showsRight { return _rightView && [self _shows:_rightViewMode] && ![self _showsClear]; }   /* the clear button wins */
- (void)setLeftView:(UIView *)v { if (_leftView != v) { [_leftView removeFromSuperview]; _leftView = v; } [self _changed]; }
- (void)setRightView:(UIView *)v { if (_rightView != v) { [_rightView removeFromSuperview]; _rightView = v; } [self _changed]; }
- (void)setLeftViewMode:(UITextFieldViewMode)m { _leftViewMode = m; [self _changed]; }
- (void)setRightViewMode:(UITextFieldViewMode)m { _rightViewMode = m; [self _changed]; }
static CGSize overlay_size(UIView *v) {
    CGSize s = v.bounds.size;
    if (s.width <= 0 || s.height <= 0) { CGSize i = v.intrinsicContentSize; s = CGSizeMake(fmax(i.width, 0), fmax(i.height, 0)); }
    return s;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    CGRect b = self.bounds;
    if ([self _showsLeft]) { if (_leftView.superview != self) [self addSubview:_leftView]; _leftView.frame = [self leftViewRectForBounds:b]; }
    else [_leftView removeFromSuperview];
    if ([self _showsRight]) { if (_rightView.superview != self) [self addSubview:_rightView]; _rightView.frame = [self rightViewRectForBounds:b]; }
    else [_rightView removeFromSuperview];
}

/* ---- the layout rects (subclasses may change them) ----
   Right to left, the left view is on the right, and the right view and the clear button are on the left (each is leading or
   trailing). A rect here is mirrored within the bounds then; done twice, it is itself again. */
- (CGRect)_isim_mirror:(CGRect)r in:(CGRect)b {
    if ([self _isim_isRTL]) r.origin.x = CGRectGetMinX(b) + CGRectGetMaxX(b) - CGRectGetMaxX(r);
    return r;
}
- (CGRect)borderRectForBounds:(CGRect)b { return b; }
- (CGRect)leftViewRectForBounds:(CGRect)b {
    if (!_leftView) return CGRectZero;
    CGSize s = overlay_size(_leftView);
    return [self _isim_mirror:CGRectMake(b.origin.x, b.origin.y + floor((b.size.height - s.height) / 2), s.width, s.height) in:b];
}
- (CGRect)rightViewRectForBounds:(CGRect)b {
    if (!_rightView) return CGRectZero;
    CGSize s = overlay_size(_rightView);
    return [self _isim_mirror:CGRectMake(CGRectGetMaxX(b) - s.width, b.origin.y + floor((b.size.height - s.height) / 2), s.width, s.height) in:b];
}
- (CGRect)clearButtonRectForBounds:(CGRect)b {
    UIEdgeInsets in = [self _insets];
    return [self _isim_mirror:CGRectMake(CGRectGetMaxX(b) - in.right - 19, b.origin.y + floor((b.size.height - 19) / 2), 19, 19) in:b];
}
- (CGRect)textRectForBounds:(CGRect)b {
    CGRect r = UIEdgeInsetsInsetRect(b, [self _insets]);
    if ([self _showsLeft]) { CGFloat x = CGRectGetMaxX([self _isim_mirror:[self leftViewRectForBounds:b] in:b]); if (x > r.origin.x) { r.size.width -= x - r.origin.x; r.origin.x = x; } }
    if ([self _showsClear]) r.size.width = fmin(r.size.width, CGRectGetMinX([self _isim_mirror:[self clearButtonRectForBounds:b] in:b]) - 7 - r.origin.x);
    else if ([self _showsRight]) r.size.width = fmin(r.size.width, CGRectGetMinX([self _isim_mirror:[self rightViewRectForBounds:b] in:b]) - r.origin.x);
    r.size.width = fmax(r.size.width, 0);
    return [self _isim_mirror:r in:b];
}
- (CGRect)editingRectForBounds:(CGRect)b { return [self textRectForBounds:b]; }
- (CGRect)placeholderRectForBounds:(CGRect)b { return [self textRectForBounds:b]; }
- (BOOL)isEditing { return _editing; }
- (BOOL)hasText { return _storage.length > 0; }
- (BOOL)canBecomeFirstResponder { return self.enabled; }
- (NSString *)_isim_dumpText {
    NSString *t = [NSString stringWithFormat:@"\"%@\"%@", _storage, self.isFirstResponder ? @" (editing)" : @""];
    if (self.isFirstResponder && (_sel.length || _sel.location != _storage.length)) t = [t stringByAppendingFormat:@" selection %lu+%lu", (unsigned long)_sel.location, (unsigned long)_sel.length];
    NSRange m = isim_ui_marked_range(self);
    if (m.location != NSNotFound) t = [t stringByAppendingFormat:@" marked %lu+%lu", (unsigned long)m.location, (unsigned long)m.length];
    if (!_storage.length && self.placeholder.length) t = [t stringByAppendingFormat:@" placeholder=\"%@\"", self.placeholder];
    if (self.textContentType.length) t = [t stringByAppendingFormat:@" contentType=%@", self.textContentType];
    return t;
}

/* multi-line (private, SwiftUI) */
- (BOOL)_multiline { return _isim_multi && _isim_maxLines != 1; }

/* ---- editing ---- */
- (BOOL)becomeFirstResponder {
    if (self.isFirstResponder) return YES;
    id<UITextFieldDelegate> d = _delegate;
    if ([d respondsToSelector:@selector(textFieldShouldBeginEditing:)] && ![d textFieldShouldBeginEditing:self]) return NO;
    if (![super becomeFirstResponder]) return NO;
    _editing = YES; [self setNeedsLayout];
    if (_clearsOnBeginEditing) _storage = @"";
    _sel = NSMakeRange(_storage.length, 0);
    if ([d respondsToSelector:@selector(textFieldDidBeginEditing:)]) [d textFieldDidBeginEditing:self];
    [self _isim_sendEvents:UIControlEventEditingDidBegin withEvent:nil];
    [NSNotificationCenter.defaultCenter postNotificationName:UITextFieldTextDidBeginEditingNotification object:self];
    isim_ui_set_needs_display();
    return YES;
}
- (BOOL)resignFirstResponder {
    if (!self.isFirstResponder) return YES;
    id<UITextFieldDelegate> d = _delegate;
    if ([d respondsToSelector:@selector(textFieldShouldEndEditing:)] && ![d textFieldShouldEndEditing:self]) return NO;
    [super resignFirstResponder];
    _editing = NO; [self setNeedsLayout];
    isim_ui_text_did_end_editing(self);
    _sel = NSMakeRange(_storage.length, 0); _scrollX = 0;
    if ([d respondsToSelector:@selector(textFieldDidEndEditing:reason:)]) [d textFieldDidEndEditing:self reason:UITextFieldDidEndEditingReasonCommitted];
    else if ([d respondsToSelector:@selector(textFieldDidEndEditing:)]) [d textFieldDidEndEditing:self];
    [self _isim_sendEvents:UIControlEventEditingDidEnd withEvent:nil];
    [NSNotificationCenter.defaultCenter postNotificationName:UITextFieldTextDidEndEditingNotification object:self userInfo:@{ UITextFieldDidEndEditingReasonKey: @(UITextFieldDidEndEditingReasonCommitted) }];
    isim_ui_set_needs_display();
    return YES;
}
/* IsimEditableText */
- (NSString *)_isim_plainText { return _storage; }
- (NSRange)_isim_selectedRange { return _sel; }
- (BOOL)_isim_isEditable { return self.enabled; }
- (void)_isim_setSelectedRange:(NSRange)r {
    _sel = r;
    id<UITextFieldDelegate> d = _delegate;
    if ([d respondsToSelector:@selector(textFieldDidChangeSelection:)]) [d textFieldDidChangeSelection:self];
    isim_ui_set_needs_display();
}
- (void)_isim_replaceRange:(NSRange)r withText:(NSString *)s {
    id<UITextFieldDelegate> d = _delegate;
    BOOL composing = isim_ui_marked_range(self).location != NSNotFound;
    if (!composing && [d respondsToSelector:@selector(textField:shouldChangeCharactersInRanges:replacementString:)]) {
        if (![d textField:self shouldChangeCharactersInRanges:@[[NSValue valueWithRange:r]] replacementString:s]) return;
    } else if (!composing && [d respondsToSelector:@selector(textField:shouldChangeCharactersInRange:replacementString:)] &&
        ![d textField:self shouldChangeCharactersInRange:r replacementString:s]) return;
    NSString *old = [_storage substringWithRange:r];
    _storage = [_storage stringByReplacingCharactersInRange:r withString:s];
    _sel = NSMakeRange(r.location + s.length, 0);
    if (!composing) isim_ti_did_replace(self, r, old, s);
    [self _changed];
    [self _isim_sendEvents:UIControlEventEditingChanged withEvent:nil];
    [NSNotificationCenter.defaultCenter postNotificationName:UITextFieldTextDidChangeNotification object:self];
    if ([d respondsToSelector:@selector(textFieldDidChangeSelection:)]) [d textFieldDidChangeSelection:self];
    isim_ui_text_selection_changed(self);
}
- (void)insertText:(NSString *)t {
    if ([t isEqualToString:@"\n"] && ![self _multiline]) {
        isim_ti_unmark(self);
        id<UITextFieldDelegate> d = _delegate;
        BOOL ret = [d respondsToSelector:@selector(textFieldShouldReturn:)] ? [d textFieldShouldReturn:self] : YES;
        if (ret) [self _isim_sendEvents:UIControlEventEditingDidEndOnExit withEvent:nil];
        return;
    }
    isim_ti_insert(self, t);
}
- (void)deleteBackward { isim_ti_delete_backward(self); }
ISIM_TEXT_INPUT_METHODS
/* a password form leaving the screen (submitted): AutoFill may offer to save the password (UITextServices.m) */
- (void)willMoveToWindow:(UIWindow *)w {
    [super willMoveToWindow:w];
    if (!w && self.window) isim_ui_autofill_field_leaving(self);
}
/* on the clear button (the text recognizer leaves such a tap to touchesEnded) */
- (BOOL)_isim_clearsAt:(CGPoint)p {
    CGRect b = self.bounds;
    return [self _showsClear] && [self _isim_mirror:CGRectMake(p.x, 0, 0, 0) in:b].origin.x > CGRectGetMinX([self _isim_mirror:[self clearButtonRectForBounds:b] in:b]) - 8;
}
- (void)touchesEnded:(NSSet *)touches withEvent:(UIEvent *)e {
    [super touchesEnded:touches withEvent:e];
    UITouch *t = touches.anyObject;
    CGPoint p = [t locationInView:self];
    if (!self.enabled || !CGRectContainsPoint(self.bounds, p)) return;
    if ([self _isim_clearsAt:p]) {                   /* before editing begins: the keyboard may move the field */
        id<UITextFieldDelegate> d = _delegate;
        if (![d respondsToSelector:@selector(textFieldShouldClear:)] || [d textFieldShouldClear:self]) [self _isim_replaceRange:NSMakeRange(0, _storage.length) withText:@""];
    }
    [self becomeFirstResponder];
}

/* ---- geometry ---- */
- (UIEdgeInsets)_insets {
    switch (_borderStyle) {
    case UITextBorderStyleRoundedRect: return isim_ui_glass() ? UIEdgeInsetsMake(7, 7, 7, 7) : UIEdgeInsetsMake(7, 8, 7, 8);
    case UITextBorderStyleLine: if (isim_ui_glass()) return UIEdgeInsetsMake(2, 2, 2, 2);
    case UITextBorderStyleBezel: return UIEdgeInsetsMake(4, 4, 4, 4);
    default: return UIEdgeInsetsZero;
    }
}
- (UIColor *)_isim_clearColor { return UIColor.tertiaryLabelColor; }
- (BOOL)_showsClear {
    switch (_clearButtonMode) {
    case UITextFieldViewModeAlways: return _storage.length > 0;
    case UITextFieldViewModeWhileEditing: return _editing && _storage.length > 0;
    case UITextFieldViewModeUnlessEditing: return !_editing && _storage.length > 0;
    default: return NO;
    }
}
- (NSString *)_shown {
    if (!_secureTextEntry) return _storage;
    NSMutableString *m = [NSMutableString string];
    for (NSUInteger i = 0; i < _storage.length; i++) [m appendString:@"•"];
    return m;
}
- (CGFloat)_lineHeight { return ceil(_font.lineHeight); }
- (CGSize)_textSizeForWidth:(CGFloat)w {
    NSString *s = _storage.length ? [self _shown] : (_placeholder ?: @"");
    if (![self _multiline]) return isim_ui_measure(s.length ? s : @" ", _font, 0, 1);
    CGSize m = isim_ui_measure(s.length ? s : @" ", _font, w, _isim_maxLines);
    NSInteger minL = MAX(1, _isim_minLines);
    m.height = MAX(m.height, minL * [self _lineHeight]);
    return m;
}
- (CGSize)intrinsicContentSize {
    UIEdgeInsets in = [self _insets];
    CGFloat w = self.bounds.size.width > 0 ? self.bounds.size.width - in.left - in.right : 0;
    CGSize s = [self _textSizeForWidth:w];
    if (isim_ui_glass() && _borderStyle == UITextBorderStyleRoundedRect && ![self _multiline]) {      /* iOS 26: 34 points at 17, with room for the longer of text and placeholder */
        double px = fmax(1, isim_ui_device()->scale);
        CGFloat other = _storage.length && _placeholder.length ? isim_ui_measure(_placeholder, _font, 0, 1).width : 0;
        return CGSizeMake(ceil(fmax(s.width, other) * px - .02) / px + in.left + in.right + 14, floor(_font.lineHeight) + in.top + in.bottom);
    }
    return CGSizeMake(ceil(s.width) + in.left + in.right + 2, ceil(MAX(s.height, [self _lineHeight])) + in.top + in.bottom);
}
- (CGSize)_isim_intrinsicSizeForWidth:(CGFloat)w {
    if (![self _multiline] || w <= 0) return [self intrinsicContentSize];
    UIEdgeInsets in = [self _insets];
    CGSize s = [self _textSizeForWidth:w - in.left - in.right];
    return CGSizeMake(ceil(s.width) + in.left + in.right + 2, ceil(s.height) + in.top + in.bottom);
}
- (CGSize)sizeThatFits:(CGSize)size { return [self _isim_intrinsicSizeForWidth:size.width]; }

/* text layout: the text area, and where character index i sits (top-left of its caret) */
- (CGRect)_textArea { return _editing ? [self editingRectForBounds:self.bounds] : [self textRectForBounds:self.bounds]; }
static CGFloat field_line_y(CGRect area, CGFloat height) {
    return area.origin.y + (isim_ui_glass() ? isim_ui_centered(area.size.height, height) : floor((area.size.height - height) / 2));
}
- (CGFloat)_lineTop {          /* single line: vertically centred */
    CGRect r = [self _textArea];
    CGSize ts = isim_ui_measure(@" ", _font, 0, 1);
    return field_line_y(r, ts.height);
}
- (CGFloat)_alignOffset:(CGFloat)textW area:(CGFloat)w {
    if (textW >= w) return 0;
    NSTextAlignment al = [self _isim_alignment];
    return al == NSTextAlignmentCenter ? (w - textW) / 2 : al == NSTextAlignmentRight ? w - textW : 0;
}
- (CGPoint)_caretPointFor:(NSUInteger)i {
    NSString *s = [self _shown];
    CGRect r = [self _textArea];
    i = MIN(i, s.length);
    if ([self _multiline]) {
        if (!i) return r.origin;
        if (i < s.length) i = [s rangeOfComposedCharacterSequenceAtIndex:i].location;  /* A partial cluster can wrap before its full form. */
        NSString *prefix = [s substringToIndex:i];
        CGPoint p = isim_ui_text_end_point(prefix, _font, r.size.width);
        if ([prefix hasSuffix:@"\n"] && p.x > 0.5) p = CGPointMake(0, p.y + [self _lineHeight]);
        return CGPointMake(r.origin.x + p.x, r.origin.y + p.y);
    }
    CGFloat full = s.length ? isim_ui_measure(s, _font, 0, 1).width : 0;
    CGFloat x = i ? isim_ui_measure([s substringToIndex:i], _font, 0, 1).width : 0;
    return CGPointMake(r.origin.x + [self _alignOffset:full area:r.size.width - 2] + x - _scrollX, [self _lineTop]);
}
- (CGRect)_isim_caretRectForIndex:(NSUInteger)i {
    CGPoint p = [self _caretPointFor:i];
    return CGRectMake(p.x, p.y + 1, 2, [self _lineHeight] - 2);
}
- (NSUInteger)_isim_indexAtPoint:(CGPoint)p {
    NSString *s = [self _shown];
    NSUInteger lo = 0, hi = s.length;
    BOOL multi = [self _multiline];
    CGFloat rowCutoff = 0, rowEnd = 0;
    if (multi) {
        if (p.y < [self _textArea].origin.y || !hi) return 0;
        /* Find an insertion point on the tapped row. Fitted line advances
           can differ from the rounded caret height and vary by script. */
        while (lo < hi) {
            NSUInteger mid = lo + (hi - lo + 1) / 2;
            if ([self _caretPointFor:mid].y <= p.y) lo = mid; else hi = mid - 1;
        }
        /* Different ascenders can shift a prefix within a row on older systems. */
        CGFloat rowY = [self _caretPointFor:hi].y, lh = [self _lineHeight];
        if (hi == s.length && p.y >= rowY + lh) return hi;
        rowCutoff = rowY - lh / 2;
        rowEnd = rowY + lh / 2;
        hi = s.length;
        lo = 0;
    }
    while (lo < hi) {
        NSUInteger mid = (lo + hi) / 2;
        CGPoint c = [self _caretPointFor:mid];
        if ((multi && c.y < rowCutoff) || ((!multi || c.y < rowEnd) && c.x < p.x)) lo = mid + 1; else hi = mid;
    }
    if (lo > 0) {
        CGPoint a = [self _caretPointFor:lo - 1], b = [self _caretPointFor:lo];
        if ((multi && b.y >= rowEnd) || ((!multi || a.y >= rowCutoff) && fabs(a.x - p.x) < fabs(b.x - p.x))) lo--;
    }
    if (lo < _storage.length) lo = [_storage rangeOfComposedCharacterSequenceAtIndex:lo].location;
    return MIN(lo, _storage.length);
}
- (NSArray<NSValue *> *)_isim_selectionRectsForRange:(NSRange)r {
    NSMutableArray *out = [NSMutableArray array];
    if (NSMaxRange(r) > _storage.length) return out;
    CGPoint a = [self _caretPointFor:r.location], b = [self _caretPointFor:NSMaxRange(r)];
    CGFloat lh = [self _lineHeight];
    if (fabs(a.y - b.y) < 1) { [out addObject:[NSValue valueWithCGRect:CGRectMake(a.x, a.y, b.x - a.x, lh)]]; return out; }
    CGRect area = [self _textArea];
    [out addObject:[NSValue valueWithCGRect:CGRectMake(a.x, a.y, CGRectGetMaxX(area) - a.x, lh)]];
    for (CGFloat y = a.y + lh; y < b.y - 0.5; y += lh) [out addObject:[NSValue valueWithCGRect:CGRectMake(area.origin.x, y, area.size.width, lh)]];
    [out addObject:[NSValue valueWithCGRect:CGRectMake(area.origin.x, b.y, b.x - area.origin.x, lh)]];
    return out;
}
/* single line: scroll so the caret (the moving end of the selection) stays inside the field */
- (void)_keepCaretVisible {
    if ([self _multiline] || !_editing) { _scrollX = 0; return; }
    CGRect r = [self _textArea];
    NSString *s = [self _shown];
    CGFloat full = s.length ? isim_ui_measure(s, _font, 0, 1).width : 0;
    if (full <= r.size.width - 2) { _scrollX = 0; return; }
    CGFloat x = NSMaxRange(_sel) ? isim_ui_measure([s substringToIndex:MIN(NSMaxRange(_sel), s.length)], _font, 0, 1).width : 0;
    if (x - _scrollX > r.size.width - 2) _scrollX = x - r.size.width + 2;
    if (x - _scrollX < 0) _scrollX = x;
    _scrollX = fmax(0, fmin(_scrollX, full - r.size.width + 2));
}

/* ---- drawing ---- */
- (void)_isim_drawContent {
    CGRect b = self.bounds;
    UIImage *bgImage = _borderStyle == UITextBorderStyleRoundedRect ? nil : (!self.enabled && self.disabledBackground ? self.disabledBackground : self.background);
    if (bgImage) [bgImage drawInRect:[self borderRectForBounds:b]];
    else if (_borderStyle == UITextBorderStyleRoundedRect) {
        double bg[4], line[4];
        isim_ui_rgba(self.backgroundColor ? UIColor.clearColor : UIColor.systemBackgroundColor, bg);
        CGFloat inset = .25, width = .5;
        if (isim_ui_glass()) {
            inset = 0;
            width = 1.0 / MAX(1, UIScreen.mainScreen.scale);
            BOOL dark = isim_ui_style() == UIUserInterfaceStyleDark;
            CGFloat alpha = UIAccessibilityIsDarkerSystemColorsEnabled() ? .45 : self.enabled ? .20 : .17;
            isim_ui_rgba([UIColor colorWithWhite:dark ? 1 : 0 alpha:alpha], line);
            if (!self.enabled && bg[3] > 0) bg[0] = bg[1] = bg[2] = dark ? .02 : .98;
        } else isim_ui_rgba(UIColor.separatorColor, line);
        if (bg[3] > 0) isim_gfx_fill_rounded(0, 0, b.size.width, b.size.height, 5, bg);
        isim_gfx_stroke_rounded(inset, inset, b.size.width - 2 * inset, b.size.height - 2 * inset, 5, width, line);
    } else if (_borderStyle == UITextBorderStyleLine || _borderStyle == UITextBorderStyleBezel) {
        double line[4]; isim_ui_rgba(UIColor.labelColor, line);
        isim_gfx_stroke_rounded(0, 0, b.size.width, b.size.height, 0, 1, line);        /* inside the edge */
    }
    if (isim_ui_autofill_strong(self)) {                 /* an AutoFill strong password: the field turns yellow */
        double y[4]; isim_ui_rgba([UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *t) {
            return t.userInterfaceStyle == UIUserInterfaceStyleDark ? [UIColor colorWithRed:0.36 green:0.33 blue:0.08 alpha:1] : [UIColor colorWithRed:1 green:0.96 blue:0.66 alpha:1]; }], y);
        isim_gfx_fill_rounded(0, 0, b.size.width, b.size.height, _borderStyle == UITextBorderStyleRoundedRect ? 5 : 0, y);
    }
    [self _keepCaretVisible];
    CGRect r = [self _textArea];
    BOOL multi = [self _multiline];
    NSString *shown = [self _shown];
    BOOL placeholder = shown.length == 0;
    NSString *text = placeholder ? (_placeholder ?: @"") : shown;
    isim_gfx_save();
    isim_gfx_clip_rounded(r.origin.x - 1, 0, r.size.width + 3, b.size.height, 0);
    if (!placeholder) isim_ui_text_draw_selection_rects(self);
    if (text.length) {
        if (placeholder) [self drawPlaceholderInRect:[self placeholderRectForBounds:b]];
        else [self drawTextInRect:r];
    }
    if (_editing) {
        if (placeholder) {
            CGSize ts = isim_ui_measure(text.length ? text : @" ", _font, 0, 1);
            CGFloat cx = multi ? r.origin.x : r.origin.x + ([self _isim_alignment] == NSTextAlignmentCenter ? (r.size.width - (text.length ? ts.width : 0)) / 2 : [self _isim_alignment] == NSTextAlignmentRight ? r.size.width - 2 : 0);
            double tint[4]; isim_ui_rgba(self.tintColor, tint);
            isim_gfx_fill_rounded(cx, (multi ? r.origin.y : [self _lineTop]) + 1, 2, [self _lineHeight] - 2, 1, tint);
        } else {
            isim_ui_text_draw_spelling(self);
            isim_ui_text_draw_selection(self);
        }
    }
    isim_gfx_restore();
    if ([self _showsClear]) [self _isim_drawClearIn:[self clearButtonRectForBounds:b]];
}
- (void)_isim_drawClearIn:(CGRect)cr { [self _isim_drawClearAt:CGPointMake(CGRectGetMidX(cr), CGRectGetMidY(cr)) radius:cr.size.width / 2]; }
/* the symbol xmark.circle.fill: what is under it shows in its cross, whose ends are round */
- (void)_isim_drawClearAt:(CGPoint)at radius:(CGFloat)radius {
    static const double none[4];
    double c[4], x = at.x, y = at.y, arm = .3296 * radius; isim_ui_rgba([self _isim_clearColor], c);
    isim_gfx_push_group();
    isim_gfx_fill_ellipse(x - radius, y - radius, 2 * radius, 2 * radius, c);
    isim_path_begin(); isim_path_move(x - arm, y - arm); isim_path_line(x + arm, y + arm); isim_path_move(x + arm, y - arm); isim_path_line(x - arm, y + arm);
    isim_gfx_save(); isim_gfx_set_blend(5); isim_path_set_line_style(1, 1, 10, NULL, 0, 0); isim_path_stroke(.184 * radius, none); isim_gfx_restore();
    isim_gfx_pop_group(1);
}
/* the text (scrolled to the caret) and the placeholder in their rects; subclasses may draw them differently */
- (void)drawTextInRect:(CGRect)r {
    NSString *text = [self _shown];
    BOOL multi = [self _multiline];
    CGRect dr = r;
    if (!multi) {
        CGSize ts = isim_ui_measure(text, _font, 0, 1);
        dr = CGRectMake([self _caretPointFor:0].x, [self _lineTop], MAX(ts.width, r.size.width) + 4, ts.height);
    }
    isim_ui_draw_text(text, _font, _textColor, dr, multi ? [self _isim_alignment] : NSTextAlignmentLeft, multi ? _isim_maxLines : 1, self.enabled || isim_ui_glass() ? 1 : 0.5);
}
- (UIColor *)_isim_placeholderColor { return UIColor.placeholderTextColor; }
- (void)drawPlaceholderInRect:(CGRect)r {
    NSAttributedString *ap = tf_get(self, &kAttrPlaceholder);
    if (!ap.length) ap = nil;
    BOOL multi = [self _multiline];
    UIFont *f = [ap attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL] ?: _font;
    UIColor *c = [ap attribute:NSForegroundColorAttributeName atIndex:0 effectiveRange:NULL] ?: [self _isim_placeholderColor];
    NSString *text = _placeholder ?: @"";
    CGSize ts = isim_ui_measure(text, f, 0, 1);
    /* The placeholder's label spans the text area. Align the actual line in that
       box, before its glyph positions are snapped, rather than translating a
       left-aligned bitmap by half the difference of two rounded widths. */
    CGRect dr = multi ? r : CGRectMake(r.origin.x, field_line_y(r, ts.height), r.size.width, ts.height);
    BOOL dim = !self.enabled && (ap || _borderStyle != UITextBorderStyleRoundedRect || !isim_ui_glass());
    isim_ui_draw_text(text, f, c, dr, [self _isim_alignment], multi ? _isim_maxLines : 1, dim ? 0.5 : 1);
}
@end

/* iOS 18: whether the input accepts adaptive image glyphs (stored; isim's keyboard offers none) */
@implementation UITextField (IsimAdaptiveImageGlyph)
static char kSupportsAdaptiveImageGlyphUITextField;
- (BOOL)supportsAdaptiveImageGlyph { return [objc_getAssociatedObject(self, &kSupportsAdaptiveImageGlyphUITextField) boolValue]; }
- (void)setSupportsAdaptiveImageGlyph:(BOOL)b { objc_setAssociatedObject(self, &kSupportsAdaptiveImageGlyphUITextField, @(b), OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
@end
