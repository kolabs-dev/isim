/* isim's TextKit engine (UITextKitPrivate.h): a string laid out paragraph by paragraph with Pango. */
#import "UITextKitPrivate.h"
#include <math.h>
#include <stdlib.h>

@implementation __IsimTextLine
@end
@implementation __IsimTextAttachmentSlot
@end
@implementation __IsimTextPara {
@public
    BOOL negativeSpacing;
}
- (void)dealloc { isim_tl_free(tl); }
/* the UTF-8 byte offset of a UTF-16 index of this paragraph's content */
- (int)_byteFor:(NSUInteger)i {
    const int *m = (const int *)u2b.bytes; NSUInteger n = u2b.length / sizeof(int);
    return m[MIN(i, n - 1)];
}
/* the UTF-16 index of a byte offset */
- (NSUInteger)_indexForByte:(int)b {
    const int *m = (const int *)u2b.bytes; NSUInteger n = u2b.length / sizeof(int), lo = 0, hi = n - 1;
    while (lo < hi) { NSUInteger mid = (lo + hi + 1) / 2; if (m[mid] <= b) lo = mid; else hi = mid - 1; }
    return lo && m[lo - 1] == m[lo] ? lo - 1 : lo;   /* start of a surrogate pair */
}
@end

CGRect isim_ui_attachment_bounds(NSTextAttachment *a) {
    CGRect b = a.bounds;
    if (b.size.width > 0 || b.size.height > 0) return b;
    CGSize s = a.image.size;
    return CGRectMake(b.origin.x, b.origin.y, s.width, s.height);
}

/* ---- exclusion paths ---- */
typedef struct { CGFloat y0, y1, lo, hi; CGPoint start, last; BOOL open; } band_scan;
/* an edge's part inside the band widens the excluded extent */
static void band_edge(band_scan *b, CGPoint p, CGPoint q) {
    if ((p.y < b->y0 && q.y < b->y0) || (p.y > b->y1 && q.y > b->y1)) return;
    CGPoint e[2] = { p, q };
    for (int k = 0; k < 2; k++) {
        CGFloat y = fmin(fmax(e[k].y, b->y0), b->y1);
        CGFloat x = q.y == p.y ? e[k].x : p.x + (q.x - p.x) * (y - p.y) / (q.y - p.y);
        b->lo = fmin(b->lo, x); b->hi = fmax(b->hi, x);
    }
}
static void band_apply(void *info, const CGPathElement *el) {
    band_scan *b = info;
    CGPoint *pts = el->points;
    switch (el->type) {
    case kCGPathElementMoveToPoint:
        if (b->open) band_edge(b, b->last, b->start);
        b->start = b->last = pts[0]; b->open = YES; break;
    case kCGPathElementAddLineToPoint: band_edge(b, b->last, pts[0]); b->last = pts[0]; break;
    case kCGPathElementAddQuadCurveToPoint:
    case kCGPathElementAddCurveToPoint: {                       /* flattened: 16 segments */
        BOOL quad = el->type == kCGPathElementAddQuadCurveToPoint;
        CGPoint p0 = b->last, prev = p0;
        for (int i = 1; i <= 16; i++) {
            CGFloat t = i / 16.0, u = 1 - t; CGPoint q;
            if (quad) q = CGPointMake(u * u * p0.x + 2 * u * t * pts[0].x + t * t * pts[1].x, u * u * p0.y + 2 * u * t * pts[0].y + t * t * pts[1].y);
            else q = CGPointMake(u * u * u * p0.x + 3 * u * u * t * pts[0].x + 3 * u * t * t * pts[1].x + t * t * t * pts[2].x,
                                 u * u * u * p0.y + 3 * u * u * t * pts[0].y + 3 * u * t * t * pts[1].y + t * t * t * pts[2].y);
            band_edge(b, prev, q); prev = q;
        }
        b->last = prev; break;
    }
    case kCGPathElementCloseSubpath: band_edge(b, b->last, b->start); b->last = b->start; b->open = NO; break;
    }
}
int isim_text_free_spans(NSArray<UIBezierPath *> *paths, CGFloat x0, CGFloat x1, CGFloat y0, CGFloat y1, CGFloat *out, int max) {
    CGFloat span[64][2]; int n = 0;
    if (x1 > x0) { span[0][0] = x0; span[0][1] = x1; n = 1; }
    for (UIBezierPath *path in paths) {
        if (![path isKindOfClass:[UIBezierPath class]]) continue;
        CGRect bb = path.bounds;
        if (CGRectGetMaxY(bb) < y0 || CGRectGetMinY(bb) > y1) continue;
        band_scan b = { y0, y1, CGFLOAT_MAX, -CGFLOAT_MAX, CGPointZero, CGPointZero, NO };
        CGPathApply(path.CGPath, &b, band_apply);
        if (b.open) band_edge(&b, b.last, b.start);
        if (b.hi < b.lo) continue;
        /* cut [lo, hi] out of every span */
        CGFloat next[64][2]; int m = 0;
        for (int i = 0; i < n && m < 63; i++) {
            if (b.hi <= span[i][0] || b.lo >= span[i][1]) { next[m][0] = span[i][0]; next[m][1] = span[i][1]; m++; continue; }
            if (b.lo > span[i][0]) { next[m][0] = span[i][0]; next[m][1] = b.lo; m++; }
            if (b.hi < span[i][1]) { next[m][0] = b.hi; next[m][1] = span[i][1]; m++; }
        }
        memcpy(span, next, sizeof next); n = m;
    }
    int k = 0;
    for (int i = 0; i < n && k < max; i++) { out[2 * k] = span[i][0]; out[2 * k + 1] = span[i][1]; k++; }
    return k;
}

static int pango_align_for(NSTextAlignment a) {
    if (a == NSTextAlignmentNatural) a = isim_ui_drawing_rtl ? NSTextAlignmentRight : NSTextAlignmentLeft;
    return a == NSTextAlignmentCenter ? 1 : a == NSTextAlignmentRight ? 2 : 0;
}
static BOOL is_separator(unichar c) { return c == '\n' || c == '\r' || c == 0x2029 || c == 0x2028 || c == 0x85; }

@implementation __IsimTextEngine {
    NSAttributedString *_string;
    NSMutableArray<__IsimTextPara *> *_paras;
    NSMutableArray<__IsimTextLine *> *_lines;
    NSMutableArray<__IsimTextAttachmentSlot *> *_slots;
    CGFloat _width, _padding, _height;
    CGRect _used, _extra, _extraUsed;
    NSUInteger _laid;
    UIFont *_font; UIColor *_color;
    BOOL _extraLineWanted;
    NSArray<UIBezierPath *> *_exclusions;
}
- (instancetype)initWithString:(NSAttributedString *)string width:(CGFloat)width padding:(CGFloat)padding font:(UIFont *)font color:(UIColor *)color maxLines:(NSUInteger)maxLines {
    return [self initWithString:string width:width padding:padding font:font color:color maxLines:maxLines extraLine:YES];
}
- (instancetype)initWithString:(NSAttributedString *)string width:(CGFloat)width padding:(CGFloat)padding font:(UIFont *)font color:(UIColor *)color
                      maxLines:(NSUInteger)maxLines extraLine:(BOOL)extraLine {
    return [self initWithString:string width:width padding:padding font:font color:color maxLines:maxLines extraLine:extraLine exclusionPaths:nil];
}
- (instancetype)initWithString:(NSAttributedString *)string width:(CGFloat)width padding:(CGFloat)padding font:(UIFont *)font color:(UIColor *)color
                      maxLines:(NSUInteger)maxLines extraLine:(BOOL)extraLine exclusionPaths:(NSArray<UIBezierPath *> *)exclusionPaths {
    if ((self = [super init])) {
        _extraLineWanted = extraLine;
        _exclusions = exclusionPaths.count ? [exclusionPaths copy] : nil;
        _string = [string copy] ?: [NSAttributedString new];
        _width = width; _padding = padding;
        _font = font ?: [UIFont systemFontOfSize:12]; _color = color ?: UIColor.labelColor;
        _paras = [NSMutableArray array]; _lines = [NSMutableArray array]; _slots = [NSMutableArray array];
        _used = CGRectNull; _extra = CGRectZero; _extraUsed = CGRectZero;
        [self _layout:maxLines];
    }
    return self;
}
- (NSAttributedString *)string { return _string; }
- (NSArray<__IsimTextPara *> *)paragraphs { return _paras; }
- (NSArray<__IsimTextLine *> *)lines { return _lines; }
- (NSArray<__IsimTextAttachmentSlot *> *)attachments { return _slots; }
- (CGRect)usedRect { return CGRectIsNull(_used) ? CGRectZero : _used; }
- (CGFloat)height { return _height; }
- (CGRect)extraLineRect { return _extra; }
- (CGRect)extraLineUsedRect { return _extraUsed; }
- (NSUInteger)laidLength { return _laid; }
- (CGFloat)width { return _width; }
- (CGFloat)padding { return _padding; }
- (BOOL)_wraps { return _width > 0 && _width < 1e6; }

/* tab stops (from the line fragment's leading edge; the layout starts at the head indent): the paragraph's stops, then
   every defaultTabInterval (none: Pango spaces them like the last two). A right-aligned stop with column terminators
   is a decimal tab. */
static void set_tabs(void *tl, NSParagraphStyle *ps, CGFloat head) {
    NSArray<NSTextTab *> *tabs = ps.tabStops;
    double pos[64]; int align[64], n = 0;
    for (NSTextTab *t in tabs) {
        if (n >= 48) break;
        if (t.location - head <= 0) continue;
        pos[n] = t.location - head;
        align[n] = t.options[NSTabColumnTerminatorsAttributeName] && t.alignment == NSTextAlignmentRight ? 3
                 : t.alignment == NSTextAlignmentRight ? 1 : t.alignment == NSTextAlignmentCenter ? 2 : 0;
        n++;
    }
    CGFloat interval = ps.defaultTabInterval;
    if (interval > 0) {
        CGFloat x = n ? pos[n - 1] + head : 0;
        x = (floor(x / interval) + 1) * interval;
        for (; n < 64; x += interval) { if (x - head <= 0) continue; pos[n] = x - head; align[n] = 0; n++; }
    }
    if (n) isim_tl_set_tabs(tl, n, pos, align);
}

/* a paragraph's Pango layout: its text (or a zero-width space for an empty paragraph, in the attributes there) */
- (void)_layoutParagraph:(__IsimTextPara *)p style:(NSParagraphStyle *)ps attrs:(NSDictionary *)emptyAttrs {
    NSAttributedString *s = p.string;
    BOOL empty = s.length == 0;
    if (empty) s = [[NSAttributedString alloc] initWithString:@"​" attributes:emptyAttrs];
    /* UTF-16 -> UTF-8 offsets */
    NSString *str = s.string; NSUInteger n = str.length;
    NSMutableData *map = [NSMutableData dataWithLength:(n + 1) * sizeof(int)];
    int *m = (int *)map.mutableBytes, b = 0;
    for (NSUInteger i = 0; i < n; i++) {
        m[i] = b;
        unichar c = [str characterAtIndex:i];
        if (c < 0x80) b += 1; else if (c < 0x800) b += 2;
        else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < n) { m[++i] = b; b += 4; }
        else b += 3;
    }
    m[n] = b;
    p->u2b = empty ? [NSData dataWithBytes:(int[]){ 0, 0 } length:2 * sizeof(int)] : map;
    /* geometry: indents, wrapping width */
    CGFloat head = ps.headIndent, first = ps.firstLineHeadIndent, tail = ps.tailIndent;
    CGFloat avail = [self _wraps] ? _width - 2 * _padding : 0;
    CGFloat textW = 0;
    if (avail > 0) {
        CGFloat right = tail > 0 ? tail : avail + tail;            /* tail: from the leading edge, or (<= 0) from the trailing edge */
        textW = fmax(1, right - head);
    }
    CGFloat indent = first - head;
    if (p->flowW) { textW = fmax(0, p->flowW); head = p->flowX - _padding; indent = 0; }   /* a piece: its own text box (< 0: unwrapped) */
    NSTextAlignment al = ps ? ps.alignment : NSTextAlignmentNatural; CGFloat spacing = ps.lineSpacing;
    NSString *mk = isim_ui_markup(s, _font, _color, &al, &spacing);
    /* attachments: inline boxes at their characters */
    NSMutableArray *slots = [NSMutableArray array];
    NSMutableData *bytes = [NSMutableData data], *boxes = [NSMutableData data];
    if (!empty) [s enumerateAttributesInRange:NSMakeRange(0, s.length) options:0 usingBlock:^(NSDictionary *attrs, NSRange r, BOOL *stop) {
        if ([(attrs[NSKernAttributeName] ?: attrs[NSTrackingAttributeName]) doubleValue] < 0) p->negativeSpacing = YES;
        id a = attrs[NSAttachmentAttributeName];
        if (![a isKindOfClass:[NSTextAttachment class]]) return;
        for (NSUInteger i = r.location; i < NSMaxRange(r); i++) {
            if ([str characterAtIndex:i] != NSAttachmentCharacter) continue;
            CGRect bb = isim_ui_attachment_bounds(a);
            int off = m[i]; double box[4] = { 0, -(bb.origin.y + bb.size.height), bb.size.width, bb.size.height };
            [bytes appendBytes:&off length:sizeof off]; [boxes appendBytes:box length:sizeof box];
            __IsimTextAttachmentSlot *sl = [__IsimTextAttachmentSlot new]; sl->index = p->content.location + i; sl.attachment = a;
            [slots addObject:sl];
        }
    }];
    p->tl = isim_tl_create(mk.UTF8String, textW, pango_align_for(al), spacing, indent, (int)slots.count, bytes.bytes, boxes.bytes);
    if (!empty && [str rangeOfString:@"\t"].location != NSNotFound) {
        p->tlTabs = ps ?: [NSParagraphStyle defaultParagraphStyle]; p->tlHead = head;
        set_tabs(p->tl, p->tlTabs, head);
    }
    p->tlWidth = textW; p->tlAlign = pango_align_for(al); p->tlSpacing = spacing; p->tlIndent = indent;
    p->tlBytes = bytes; p->tlBoxes = boxes; p->tlFont = _font; p->tlColor = _color;
    p->textX = _padding + head;
    p.attachments = slots;
}
/* a laid out paragraph (or piece): its lines and attachments join the layout */
- (void)_addParagraph:(__IsimTextPara *)p {
    [_lines addObjectsFromArray:p.lines];
    for (__IsimTextAttachmentSlot *sl in p.attachments) {
        CGRect cr = [self _charRectIn:p index:sl->index];
        CGRect bb = isim_ui_attachment_bounds(sl.attachment);
        __IsimTextLine *ln = [self lineForIndex:sl->index];
        CGFloat baseY = ln ? ln->rect.origin.y + ln->baseline : cr.origin.y;
        sl->frame = CGRectMake(cr.origin.x, baseY - bb.origin.y - bb.size.height, bb.size.width, bb.size.height);
        if (ln) [_slots addObject:sl];
    }
    [_paras addObject:p];
}
/* a piece of paragraph whole: its characters from..to, in a text box at x, w wide (-1: one unwrapped line) */
- (__IsimTextPara *)_piece:(__IsimTextPara *)whole from:(NSUInteger)from to:(NSUInteger)to x:(CGFloat)x width:(CGFloat)w
                     style:(NSParagraphStyle *)ps attrs:(NSDictionary *)attrs {
    __IsimTextPara *q = [__IsimTextPara new];
    q->range = q->content = NSMakeRange(from, to - from);
    q.string = [_string attributedSubstringFromRange:q->content];
    q->flowX = x; q->flowW = w;
    q->continued = from > whole->content.location;
    [self _layoutParagraph:q style:ps attrs:attrs];
    return q;
}
/* a paragraph around the exclusion paths: band by band (a line's height), each band's free spans filled left to
   right, one line per span; each line is a piece (__IsimTextPara) of its own. Returns the y below it. */
- (CGFloat)_flowParagraph:(__IsimTextPara *)p style:(NSParagraphStyle *)ps attrs:(NSDictionary *)attrs y:(CGFloat)y last:(BOOL)last
                 maxLines:(NSUInteger)maxLines lineCount:(NSUInteger *)nlines stopped:(BOOL *)stopped {
    NSUInteger cur = p->content.location, end = NSMaxRange(p->content);
    CGFloat avail = _width - 2 * _padding, head = ps.headIndent, tail = ps.tailIndent;
    CGFloat right = _padding + (tail > 0 ? tail : avail + tail);
    CGFloat by = y + (_paras.count ? ps.paragraphSpacingBefore : 0), bottom = by;
    UIFont *font = attrs[NSFontAttributeName] ?: _font;
    CGFloat minW = fmax(12, font.pointSize * 2);               /* narrower spans are skipped */
    BOOL first = YES;
    while (1) {
        if (maxLines && *nlines >= maxLines) { *stopped = YES; break; }
        CGFloat left = _padding + (first ? ps.firstLineHeadIndent : head);
        /* the band: the next line's height at the full width */
        __IsimTextPara *trial = [self _piece:p from:cur to:end x:left width:fmax(1, right - left) style:ps attrs:attrs];
        int bs, bl; double r[4], base;
        isim_tl_line(trial->tl, 0, &bs, &bl, r, &base);
        CGFloat h = fmax(1, r[3]);
        CGFloat sp[32];
        int n = isim_text_free_spans(_exclusions, 0, _width, by, by + h, sp, 16);
        BOOL clear = n == 1 && sp[0] <= 0 && sp[1] >= _width;       /* nothing excluded in this band */
        BOOL placed = NO;
        for (int i = 0; i < n && (cur < end || !placed); i++) {
            CGFloat x0 = fmax(sp[2 * i] + _padding, left), x1 = fmin(sp[2 * i + 1] - _padding, right);
            if (!clear && x1 - x0 < minW) continue;
            CGFloat w = fmax(1, x1 - x0);
            __IsimTextPara *q = [self _piece:p from:cur to:end x:x0 width:w style:ps attrs:attrs];
            isim_tl_line(q->tl, 0, &bs, &bl, r, &base);
            NSUInteger k = q->content.length ? [q _indexForByte:bs + bl] : 0;
            if (!clear && (r[0] + r[2] > w + 1 || (k == 0 && cur < end))) continue;   /* its first word does not fit */
            if (cur + k < end) {                                        /* only that line's characters */
                q = [self _piece:p from:cur to:cur + k x:x0 width:w style:ps attrs:attrs];
                if (isim_tl_line_count(q->tl) > 1) q = [self _piece:p from:cur to:cur + k x:x0 width:-1 style:ps attrs:attrs];
                isim_tl_line(q->tl, 0, &bs, &bl, r, &base);
            }
            if (cur + k >= end) q->range.length = NSMaxRange(p->range) - q->range.location;   /* the separator: on the last piece */
            q->y = q->textY = by;
            __IsimTextLine *l = [__IsimTextLine new];
            l->range = q->range;
            l->rect = CGRectMake(sp[2 * i], by, sp[2 * i + 1] - sp[2 * i], h);
            l->used = CGRectMake(q->textX + r[0] - _padding, by + r[1], (q->content.length ? r[2] : 0) + 2 * _padding, r[3]);
            l->baseline = base - r[1];
            q.lines = @[ l ];
            q->height = h;
            _used = CGRectUnion(_used, l->used);
            _laid = NSMaxRange(l->range);
            [self _addParagraph:q];
            (*nlines)++;
            cur += k; placed = YES; first = NO;
            bottom = by + h;
            if (maxLines && *nlines >= maxLines) break;
        }
        if (placed && cur >= end) break;
        if (by > y + 100000) break;                                       /* (never: a clear band takes any text) */
        by += placed ? h + ps.lineSpacing : fmax(1, h / 4);
    }
    CGFloat after = !last ? ps.paragraphSpacing : 0;
    __IsimTextPara *lastPiece = _paras.lastObject;
    if (lastPiece) lastPiece->height = bottom + after - lastPiece->y;
    return bottom + after;
}
- (void)_layout:(NSUInteger)maxLines {
    NSString *str = _string.string;
    NSUInteger len = str.length, start = 0, nlines = 0;
    CGFloat y = 0;
    NSDictionary *typing = @{ NSFontAttributeName: _font, NSForegroundColorAttributeName: _color };
    BOOL stopped = NO;
    while (start < len && !stopped) {
        NSUInteger end = start; while (end < len && !is_separator([str characterAtIndex:end])) end++;
        NSUInteger sepEnd = end < len ? end + 1 : end;
        if (end < len && [str characterAtIndex:end] == '\r' && sepEnd < len && [str characterAtIndex:sepEnd] == '\n') sepEnd++;
        __IsimTextPara *p = [__IsimTextPara new];
        p->range = NSMakeRange(start, sepEnd - start); p->content = NSMakeRange(start, end - start);
        p.string = [_string attributedSubstringFromRange:p->content];
        NSDictionary *at = [_string attributesAtIndex:start effectiveRange:NULL];
        NSParagraphStyle *ps = at[NSParagraphStyleAttributeName];
        NSMutableDictionary *emptyAttrs = [typing mutableCopy]; [emptyAttrs addEntriesFromDictionary:at];
        if (_exclusions && [self _wraps]) {                     /* around exclusion paths: line by line */
            y = [self _flowParagraph:p style:ps attrs:emptyAttrs y:y last:end >= len maxLines:maxLines lineCount:&nlines stopped:&stopped];
            start = sepEnd;
            continue;
        }
        [self _layoutParagraph:p style:ps attrs:emptyAttrs];
        CGFloat before = _paras.count ? ps.paragraphSpacingBefore : 0;
        p->y = y; p->textY = y + before;
        NSMutableArray *lines = [NSMutableArray array];
        int count = isim_tl_line_count(p->tl);
        CGFloat bottom = p->textY;
        for (int i = 0; i < count; i++) {
            if (maxLines && nlines >= maxLines) { stopped = YES; break; }
            int bs, bl; double r[4], base;
            isim_tl_line(p->tl, i, &bs, &bl, r, &base);
            __IsimTextLine *l = [__IsimTextLine new];
            NSUInteger a = p->content.location + (p->content.length ? [p _indexForByte:bs] : 0);
            NSUInteger b = p->content.location + (p->content.length ? [p _indexForByte:bs + bl] : 0);
            if (i == count - 1) b = NSMaxRange(p->range);               /* the separator belongs to the last line */
            l->range = NSMakeRange(a, b - a);
            CGFloat ux = p->textX + r[0] - _padding;
            l->used = CGRectMake(ux, p->textY + r[1], r[2] + 2 * _padding, r[3]);
            l->rect = CGRectMake(0, p->textY + r[1], [self _wraps] ? _width : CGRectGetMaxX(l->used), r[3]);
            if (!p->content.length) l->used.size.width = 2 * _padding;
            l->baseline = base - r[1];
            [lines addObject:l]; nlines++;
            bottom = CGRectGetMaxY(l->rect);
            _used = CGRectUnion(_used, l->used);
            _laid = NSMaxRange(l->range);
        }
        p.lines = lines;
        CGFloat after = end < len ? ps.paragraphSpacing : 0;
        p->height = bottom + after - p->y;
        y = p->y + p->height;
        [self _addParagraph:p];
        start = sepEnd;
    }
    /* the extra line fragment: an empty text, or one ending with a paragraph separator */
    if (_extraLineWanted && !stopped && (len == 0 || is_separator([str characterAtIndex:len - 1])) && !(maxLines && nlines >= maxLines)) {
        NSDictionary *at = len ? [_string attributesAtIndex:len - 1 effectiveRange:NULL] : @{};
        NSMutableDictionary *attrs = [typing mutableCopy]; [attrs addEntriesFromDictionary:at];
        __IsimTextPara *p = [__IsimTextPara new];
        p->range = NSMakeRange(len, 0); p->content = NSMakeRange(len, 0);
        p.string = [NSAttributedString new];
        NSParagraphStyle *ps = attrs[NSParagraphStyleAttributeName];
        [self _layoutParagraph:p style:ps attrs:attrs];
        int bs, bl; double r[4], base;
        isim_tl_line(p->tl, 0, &bs, &bl, r, &base);
        CGFloat before = _paras.count ? ps.paragraphSpacingBefore : 0;
        p->y = y; p->textY = y + before;
        _extra = CGRectMake(0, p->textY, [self _wraps] ? _width : 2 * _padding, r[3]);
        _extraUsed = CGRectMake(p->textX + r[0] - _padding, p->textY, 2 * _padding, r[3]);
        p->height = CGRectGetMaxY(_extra) - p->y;
        p.lines = @[];
        [_paras addObject:p];
        _used = CGRectUnion(_used, _extraUsed);
        y = CGRectGetMaxY(_extra);
    } else if (_paras.count) y = CGRectGetMaxY(_lines.lastObject ? _lines.lastObject->rect : CGRectZero);
    _height = y;
}

/* ---- queries ---- */
- (__IsimTextPara *)paragraphForIndex:(NSUInteger)i {
    for (__IsimTextPara *p in _paras) if (i < NSMaxRange(p->range) || (p->range.length == 0 && i == p->range.location)) return p;
    return _paras.lastObject;
}
- (__IsimTextLine *)lineForIndex:(NSUInteger)i {
    __IsimTextLine *last = nil;
    for (__IsimTextLine *l in _lines) { if (i >= l->range.location && i < NSMaxRange(l->range)) return l; last = l; }
    return i >= _string.length ? last : nil;
}
- (CGRect)_charRectIn:(__IsimTextPara *)p index:(NSUInteger)i {
    NSUInteger rel = i > p->content.location ? i - p->content.location : 0;
    rel = MIN(rel, p->content.length);
    double r[4]; isim_tl_index_rect(p->tl, p->content.length ? [p _byteFor:rel] : 0, r);
    return CGRectMake(p->textX + r[0], p->textY + r[1], r[2], r[3]);
}
- (CGRect)caretRectForIndex:(NSUInteger)i {
    NSUInteger len = _string.length;
    if (i > len) i = len;
    __IsimTextPara *p = [self paragraphForIndex:i];
    if (!p) return CGRectMake(_padding, 0, 0, ceil(_font.lineHeight));
    if (i == len && !CGRectIsEmpty(_extra) && p->range.length == 0) {      /* on the extra line */
        CGRect r = [self _charRectIn:p index:i];
        return CGRectMake(r.origin.x, _extra.origin.y, 0, _extra.size.height);
    }
    __IsimTextLine *l = [self lineForIndex:i];
    /* Pango's end position is the visual right edge. Use the signed advance
       of the last character to reach its logical trailing edge instead. */
    NSUInteger end = NSMaxRange(p->content);
    BOOL trailing = p->content.length && i >= end;
    CGRect r = [self _charRectIn:p index:trailing ? end - 1 : i];
    if (trailing) r.origin.x += r.size.width;
    if (l) { r.origin.y = l->rect.origin.y; r.size.height = l->rect.size.height; }
    return CGRectMake(r.origin.x, r.origin.y, 0, r.size.height);
}
- (CGRect)rectForCharacterAtIndex:(NSUInteger)i {
    __IsimTextPara *p = [self paragraphForIndex:i];
    if (!p) return CGRectZero;
    if (i >= NSMaxRange(p->content)) {                                        /* a separator: a zero-width box at the line end */
        CGRect c = [self caretRectForIndex:i];
        return CGRectMake(c.origin.x, c.origin.y, 0, c.size.height);
    }
    CGRect r = [self _charRectIn:p index:i];
    __IsimTextLine *l = [self lineForIndex:i];
    if (l) { r.origin.y = l->rect.origin.y; r.size.height = l->rect.size.height; }
    if (r.size.width < 0) { r.origin.x += r.size.width; r.size.width = -r.size.width; }
    return r;
}
- (NSUInteger)characterIndexForPoint:(CGPoint)pt fraction:(CGFloat *)fraction {
    if (fraction) *fraction = 0;
    if (!_lines.count) return 0;
    __IsimTextLine *line = _lines.firstObject;
    for (__IsimTextLine *l in _lines) { line = l; if (pt.y < CGRectGetMaxY(l->rect)) break; }
    if (_exclusions) {                                  /* lines side by side (around exclusion paths): the one nearest in x */
        CGFloat best = CGFLOAT_MAX;
        for (__IsimTextLine *l in _lines) {
            if (l->rect.origin.y != line->rect.origin.y) continue;
            CGFloat d = pt.x < CGRectGetMinX(l->rect) ? CGRectGetMinX(l->rect) - pt.x : pt.x > CGRectGetMaxX(l->rect) ? pt.x - CGRectGetMaxX(l->rect) : 0;
            if (d < best) { best = d; line = l; }
        }
    }
    __IsimTextPara *p = [self paragraphForIndex:line->range.location];
    double ly = line->rect.origin.y - p->textY + line->rect.size.height / 2;
    int tr = 0, b = isim_tl_index_at(p->tl, pt.x - p->textX, ly, &tr);
    NSUInteger i = p->content.length ? p->content.location + [p _indexForByte:b] : p->content.location;
    if (i >= NSMaxRange(line->range)) i = NSMaxRange(line->range) ? NSMaxRange(line->range) - 1 : 0;
    if (i < line->range.location) i = line->range.location;
    if (fraction && i < _string.length) {
        CGRect r = [self _charRectIn:p index:i];
        *fraction = r.size.width != 0 ? fmax(0, fmin(1, (pt.x - r.origin.x) / r.size.width)) : 0;
    }
    return MIN(i, _string.length);
}
- (NSUInteger)insertionIndexForPoint:(CGPoint)pt {
    NSUInteger len = _string.length;
    if (!CGRectIsEmpty(_extra) && pt.y >= _extra.origin.y) return len;
    if (!_lines.count) return 0;
    CGFloat f; NSUInteger i = [self characterIndexForPoint:pt fraction:&f];
    __IsimTextLine *l = [self lineForIndex:i];
    __IsimTextPara *p = [self paragraphForIndex:i];
    if (i >= NSMaxRange(p->content)) return MIN(NSMaxRange(p->content), len);   /* past the line's text: before the separator */
    if (f > 0.5) {
        NSRange cs = [_string.string rangeOfComposedCharacterSequenceAtIndex:i];
        i = NSMaxRange(cs);
        if (l && i == NSMaxRange(l->range) && i < NSMaxRange(p->content) && l != _lines.lastObject) return i;   /* a wrapped line's end */
    }
    if (i < len) { NSRange cs = [_string.string rangeOfComposedCharacterSequenceAtIndex:i]; i = cs.location; }
    return MIN(i, len);
}
/* A selection can have disjoint visual spans on the same line. */
static void add_span(NSMutableArray<NSValue *> *out, CGRect line, CGFloat lo, CGFloat hi) {
    if (out.count) {
        CGRect last = out.lastObject.CGRectValue;
        if (last.origin.y == line.origin.y && lo <= CGRectGetMaxX(last) && hi >= CGRectGetMinX(last)) {
            lo = fmin(lo, CGRectGetMinX(last)); hi = fmax(hi, CGRectGetMaxX(last));
            [out removeLastObject];
        }
    }
    [out addObject:[NSValue valueWithCGRect:CGRectMake(lo, line.origin.y, hi - lo, line.size.height)]];
}
- (NSArray<NSValue *> *)rectsForRange:(NSRange)r {
    NSMutableArray *out = [NSMutableArray array];
    for (__IsimTextPara *p in _paras) for (int i = 0; i < (int)p.lines.count; i++) {
        __IsimTextLine *l = p.lines[i];
        NSRange in = NSIntersectionRange(l->range, r);
        if (!in.length && !(r.length == 0 && r.location == l->range.location)) continue;
        if (!r.length) {
            CGFloat x = [self caretRectForIndex:r.location].origin.x;
            add_span(out, l->rect, x, x);
            continue;
        }
        NSUInteger textEnd = MIN(NSMaxRange(l->range), NSMaxRange(p->content));
        NSUInteger from = in.location, to = MIN(NSMaxRange(in), textEnd);
        CGFloat left = CGRectGetMinX(l->used) + _padding, right = CGRectGetMaxX(l->used) - _padding;
        BOOL full = !p->negativeSpacing && from == l->range.location && to == textEnd;
        BOOL past = NSMaxRange(r) > textEnd, extend = [self _wraps] && NSMaxRange(r) > NSMaxRange(l->range);
        int rtl = 0, n = 0;
        double local[8], *spans = local;
        if (!full && from < to) {
            int a = [p _byteFor:from - p->content.location], b = [p _byteFor:to - 1 - p->content.location];
            n = p->negativeSpacing ? isim_tl_tight_range(p->tl, i, a, b, &rtl, spans)
                                   : isim_tl_ranges(p->tl, i, a, b, &rtl, spans, 4);
            if (n > 4) {
                int capacity = n;
                spans = malloc(2 * (size_t)capacity * sizeof(double));
                if (spans) {
                    n = isim_tl_ranges(p->tl, i, a, b, &rtl, spans, capacity);
                    if (n > capacity) n = capacity;  /* a font refresh can reflow the line */
                } else { spans = local; n = 4; }
            }
        } else if (past) isim_tl_ranges(p->tl, i, 0, 0, &rtl, local, 0);
        /* Add a separator or continuation on the resolved trailing side, in visual order. */
        if (past && rtl) add_span(out, l->rect, extend ? fmin(left, CGRectGetMinX(l->rect) + _padding) : left - _padding, left);
        if (full) add_span(out, l->rect, left, right);
        if (n < 0) {
            for (NSUInteger k = from; k < to; k++) {
                CGRect c = [self _charRectIn:p index:k];
                CGFloat a = c.origin.x, b = a + c.size.width;
                add_span(out, l->rect, fmin(a, b), fmax(a, b));
            }
        }
        for (int j = 0; j < n; j++)
            add_span(out, l->rect, p->textX + spans[2*j], p->textX + spans[2*j+1]);
        if (spans != local) free(spans);
        if (past && !rtl) add_span(out, l->rect, right, extend ? fmax(right, CGRectGetMaxX(l->rect) - _padding) : right + _padding);
    }
    return out;
}
- (CGRect)boundingRectForRange:(NSRange)r {
    CGRect u = CGRectNull;
    for (NSValue *v in [self rectsForRange:r]) u = CGRectUnion(u, v.CGRectValue);
    return CGRectIsNull(u) ? CGRectZero : u;
}

/* ---- drawing ---- */
/* a list paragraph's marker (NSParagraphStyle.textLists: its innermost list), right-aligned before the first line's
   text on its baseline; items count the paragraphs before it in the same list (nested items do not count) */
- (void)_drawListMarker:(__IsimTextPara *)p at:(CGPoint)o {
    NSDictionary *at = [_string attributesAtIndex:p->content.location effectiveRange:NULL];
    NSParagraphStyle *ps = at[NSParagraphStyleAttributeName];
    NSTextList *list = ps.textLists.lastObject;
    __IsimTextLine *first = p.lines.firstObject;
    if (!list || !first || p->continued) return;
    /* the TextKit 1 format already has the marker in the text ("\t1.\t", HTML and RTF import) */
    NSString *head = [_string.string substringWithRange:NSMakeRange(p->content.location, MIN(p->content.length, (NSUInteger)16))];
    if ([head hasPrefix:@"\t"] && [head rangeOfString:@"\t" options:0 range:NSMakeRange(1, head.length - 1)].location != NSNotFound) return;
    NSInteger n = list.startingItemNumber;
    NSUInteger i = [_paras indexOfObjectIdenticalTo:p];
    while (i-- > 0) {
        __IsimTextPara *q = _paras[i];
        if (q->continued) continue;
        NSParagraphStyle *qs = q->content.length ? [_string attribute:NSParagraphStyleAttributeName atIndex:q->content.location effectiveRange:NULL] : nil;
        if ([qs.textLists indexOfObjectIdenticalTo:list] == NSNotFound) break;
        if (qs.textLists.lastObject == list) n++;
    }
    UIFont *font = at[NSFontAttributeName] ?: _font ?: [UIFont systemFontOfSize:12];
    NSDictionary *ma = @{ NSFontAttributeName: font, NSForegroundColorAttributeName: at[NSForegroundColorAttributeName] ?: _color ?: [UIColor blackColor] };
    NSString *marker = [list markerForItemNumber:n];
    CGSize sz = [marker sizeWithAttributes:ma];
    CGFloat right = o.x + _padding + ps.firstLineHeadIndent - 8;
    CGFloat baseline = o.y + first->rect.origin.y + first->baseline;
    [marker drawAtPoint:CGPointMake(right - sz.width, baseline - font.ascender) withAttributes:ma];
}
- (void)drawRange:(NSRange)range atPoint:(CGPoint)o skipAttachmentViews:(BOOL)skip {
    double black[4] = { 0, 0, 0, 1 };
    for (__IsimTextPara *p in _paras) {
        if (!p->content.length || !p.lines.count) continue;
        if (NSMaxRange(p->range) <= range.location || p->range.location >= NSMaxRange(range)) continue;
        __IsimTextLine *last = p.lines.lastObject;
        BOOL clip = NSMaxRange(last->range) < NSMaxRange(p->range) || (range.location > p->range.location || NSMaxRange(range) < NSMaxRange(p->range));
        if (clip) {                                     /* only its laid out lines (and those in the range) */
            isim_gfx_save();
            isim_path_begin();
            for (__IsimTextLine *l in p.lines)
                if (NSIntersectionRange(l->range, range).length) isim_path_rect(o.x - 10000, o.y + l->rect.origin.y, 20000 + l->rect.size.width, l->rect.size.height, 0);
            isim_gfx_clip_path();
        }
        for (NSShadow *sh in isim_ui_shadows(p.string)) {     /* NSShadow: a pass with the same layout, under the text */
            void *tl = isim_tl_create(isim_ui_shadow_markup(p.string, p->tlFont, p->tlColor, sh).UTF8String, p->tlWidth, p->tlAlign, p->tlSpacing,
                                      p->tlIndent, (int)(p->tlBytes.length / sizeof(int)), p->tlBytes.bytes, p->tlBoxes.bytes);
            if (p->tlTabs) set_tabs(tl, p->tlTabs, p->tlHead);
            isim_ui_shadow_begin();
            isim_tl_draw(tl, o.x + p->textX, o.y + p->textY, black);
            isim_ui_shadow_end(sh, 1);
            isim_tl_free(tl);
        }
        isim_tl_draw(p->tl, o.x + p->textX, o.y + p->textY, black);
        [self _drawListMarker:p at:o];
        for (__IsimTextAttachmentSlot *sl in p.attachments) {
            if (skip && sl.attachment.usesTextAttachmentView) continue;
            CGRect f = CGRectOffset(sl->frame, o.x, o.y);
            UIImage *img = [sl.attachment imageForBounds:CGRectMake(0, 0, f.size.width, f.size.height) textContainer:nil characterIndex:sl->index];
            [img drawInRect:f];
        }
        if (clip) isim_gfx_restore();
    }
}
@end
