// isim SwiftUI: rich Text — `Text + Text`, live date and timer text (`Text(date, style:)`, `Text(timerInterval:)`),
// formatter text, Markdown in localized string literals (bold, italic, code, strikethrough, links), decorations
// (underline, strikethrough, kerning/tracking, baseline offset, monospaced), `textCase`, `truncationMode`,
// `minimumScaleFactor`, `allowsTightening`, and the SF Symbol modifiers (`imageScale`, `symbolVariant`,
// `symbolRenderingMode`).
//
// Mixed styles are laid out word by word inside a container UILabel for hit testing.
// Modern labels draw adjacent runs together to preserve fractional advances.
// Older styles can draw a word at a time and shear an upright face for italics.
import UIKit

// MARK: - Text attributes

/// Per-Text extras (concatenation, live content, decorations). Unset values inherit from the enclosing Text / view.
struct _TextExtras {
    var parts: [Text]? = nil
    var live: _LiveText? = nil
    var underline: _TextLine? = nil
    var strike: _TextLine? = nil
    var kerning: CGFloat? = nil
    var baseline: CGFloat? = nil
    var design: Font.Design? = nil
    var width: Font.Width? = nil
    var tabularDigits = false
    var link: URL? = nil
    var markdown = true
    var image: Image? = nil          // Text(Image(...)): an inline image (SF Symbols scale with the font)
    var paint: AnyShapeStyle? = nil  // Text.foregroundStyle(gradient / image paint): drawn through the text's glyphs
    var axHeading: AccessibilityHeadingLevel? = nil   // Text.accessibilityHeading (Accessibility+More.swift)
    var custom: [ObjectIdentifier: AnyHashable] = [:]   // Text.customAttribute (TextRenderer.swift)
}
struct _TextLine { let active: Bool; let color: Color? }

/// Text whose content depends on the time (relative dates, timers): re-rendered every second.
final class _LiveText {
    let make: (Date) -> String
    let ticks: Bool
    init(ticks: Bool, _ make: @escaping (Date) -> String) { self.make = make; self.ticks = ticks }
}

/// Text styling that view modifiers put in the environment (applies to every Text inside).
struct _TextEnvStyle {
    var weight: Font.Weight? = nil
    var italic = false
    var tabularDigits = false
    var underline: _TextLine? = nil
    var strike: _TextLine? = nil
    var kerning: CGFloat? = nil
    var baseline: CGFloat? = nil
    var design: Font.Design? = nil
    var width: Font.Width? = nil
    var textCase: Text.Case? = nil
    var truncation: Text.TruncationMode = .tail
    var minimumScale: CGFloat = 1
    var tightening = false
}
struct _TextEnvKey: EnvironmentKey { static var defaultValue: _TextEnvStyle { _TextEnvStyle() } }
extension EnvironmentValues {
    var _textStyle: _TextEnvStyle { get { self[_TextEnvKey.self] } set { self[_TextEnvKey.self] = newValue } }
    public var textCase: Text.Case? { get { _textStyle.textCase } set { _textStyle.textCase = newValue } }
    public var truncationMode: Text.TruncationMode { get { _textStyle.truncation } set { _textStyle.truncation = newValue } }
    public var minimumScaleFactor: CGFloat { get { _textStyle.minimumScale } set { _textStyle.minimumScale = newValue } }
    public var allowsTightening: Bool { get { _textStyle.tightening } set { _textStyle.tightening = newValue } }
}

extension Text {
    /// An image inside text (`Text(Image(systemName: "star")) + Text(" Favorites")`): symbols take the text's font
    /// size, weight and colour.
    public init(_ image: Image) { self.init(verbatim: ""); _x.image = image }
}

extension Text {
    public enum Case: Hashable, Sendable { case uppercase, lowercase }
    public enum TruncationMode: Hashable, Sendable { case head, tail, middle }
    public struct LineStyle: Hashable, Sendable {
        public struct Pattern: Hashable, Sendable {
            let id: Int
            public static let solid = Pattern(id: 0), dot = Pattern(id: 1), dash = Pattern(id: 2), dashDot = Pattern(id: 3), dashDotDot = Pattern(id: 4)
        }
        let pattern: Pattern, color: Color?
        public init(pattern: Pattern = .solid, color: Color? = nil) { self.pattern = pattern; self.color = color }
        public static let single = LineStyle()
    }

    /// `Text("a") + Text("b").bold()`: the parts keep their own styles; modifiers on the sum apply to all parts.
    public static func + (lhs: Text, rhs: Text) -> Text {
        var t = Text(verbatim: "")
        t._x.parts = lhs._flatParts + rhs._flatParts
        return t
    }
    var _flatParts: [Text] {
        // a plain sum (no styling of its own) splices its parts; a styled one stays a group
        if let p = _x.parts, font == nil, color == nil, weight == nil, !italicFlag, _x.underline == nil, _x.strike == nil,
           _x.kerning == nil, _x.baseline == nil, _x.design == nil, _x.width == nil, !_x.tabularDigits { return p }
        return [self]
    }

    public func underline(_ isActive: Bool = true, color: Color? = nil) -> Text { var t = self; t._x.underline = _TextLine(active: isActive, color: color); return t }
    public func underline(_ isActive: Bool = true, pattern: LineStyle.Pattern, color: Color? = nil) -> Text { underline(isActive, color: color) }
    public func strikethrough(_ isActive: Bool = true, color: Color? = nil) -> Text { var t = self; t._x.strike = _TextLine(active: isActive, color: color); return t }
    public func strikethrough(_ isActive: Bool = true, pattern: LineStyle.Pattern, color: Color? = nil) -> Text { strikethrough(isActive, color: color) }
    public func kerning(_ kerning: CGFloat) -> Text { var t = self; t._x.kerning = kerning; return t }
    public func tracking(_ tracking: CGFloat) -> Text { var t = self; t._x.kerning = tracking; return t }
    public func baselineOffset(_ offset: CGFloat) -> Text { var t = self; t._x.baseline = offset; return t }
    public func monospaced(_ isActive: Bool = true) -> Text { var t = self; t._x.design = isActive ? .monospaced : .default; return t }
    public func monospacedDigit() -> Text { var t = self; t._x.tabularDigits = true; return t }
    public func fontDesign(_ design: Font.Design?) -> Text { var t = self; t._x.design = design; return t }
    public func fontWidth(_ width: Font.Width?) -> Text { var t = self; t._x.width = width; return t }
    public func textScale(_ scale: Text.Scale, isEnabled: Bool = true) -> Text { self }
    public struct Scale: Hashable, Sendable { let id: Int; public static let `default` = Scale(id: 0), secondary = Scale(id: 1) }
}

// MARK: - Dates, timers, formatters

extension Text {
    /// How `Text(_:style:)` shows a date. `.relative`, `.offset` and `.timer` update every second.
    public struct DateStyle: Hashable, Sendable {
        let id: Int
        public static let time = DateStyle(id: 0), date = DateStyle(id: 1), relative = DateStyle(id: 2), offset = DateStyle(id: 3), timer = DateStyle(id: 4)
    }
    public init(_ date: Date, style: DateStyle) {
        self.init(verbatim: "")
        _x.live = _LiveText(ticks: style.id >= 2) { now in _dateText(date, style, now: now) }
    }
    /// A date range, e.g. "10:00 AM – 11:30 AM" (same day) or "Oct 6, 2026 – Oct 8, 2026".
    public init(_ dates: ClosedRange<Date>) {
        self.init(verbatim: _rangeText(dates.lowerBound, dates.upperBound))
    }
    public init(_ interval: DateInterval) { self.init(interval.start...interval.end) }
    /// A live timer: the time left in (countsDown) or elapsed since the start of the interval, e.g. "4:59".
    public init(timerInterval: ClosedRange<Date>, pauseTime: Date? = nil, countsDown: Bool = true, showsHours: Bool = true) {
        self.init(verbatim: "")
        _x.live = _LiveText(ticks: pauseTime == nil) { now in
            let t = min(max(pauseTime ?? now, timerInterval.lowerBound), timerInterval.upperBound)
            let secs = countsDown ? timerInterval.upperBound.timeIntervalSince(t) : t.timeIntervalSince(timerInterval.lowerBound)
            return _clock(countsDown ? secs.rounded(.up) : secs.rounded(.down), showsHours: showsHours)
        }
    }
    /// Formatter text: `Text(price as NSNumber, formatter: currency)`.
    public init<Subject: NSObject>(_ subject: Subject, formatter: Formatter) {
        self.init(verbatim: formatter.string(for: subject) ?? "")
    }
    @_disfavoredOverload public init<Subject>(_ subject: Subject, formatter: Formatter) {      // Date, Int, ... (bridged)
        self.init(verbatim: formatter.string(for: subject as AnyObject) ?? "")
    }
}

@MainActor let _shortTime: DateFormatter = { let f = DateFormatter(); f.dateStyle = .none; f.timeStyle = .short; return f }()
@MainActor let _longDate: DateFormatter = { let f = DateFormatter(); f.dateStyle = .long; f.timeStyle = .none; return f }()
@MainActor let _mediumDate: DateFormatter = { let f = DateFormatter(); f.dateStyle = .medium; f.timeStyle = .none; return f }()

func _clock(_ seconds: Double, showsHours: Bool = true) -> String {
    let s = Int(max(0, seconds))
    let h = s / 3600, m = (s % 3600) / 60, sec = s % 60
    func two(_ v: Int) -> String { v < 10 ? "0\(v)" : "\(v)" }
    if showsHours && h > 0 { return "\(h):\(two(m)):\(two(sec))" }
    return "\(showsHours ? m : m + h * 60):\(two(sec))"
}
/// "2 hr, 5 min" — the two largest units, like SwiftUI's relative style.
func _relative(_ seconds: Double) -> String {
    var s = Int(abs(seconds).rounded())
    let units: [(Int, String, String)] = [(86400 * 365, "yr", "yr"), (86400 * 30, "mth", "mth"), (86400 * 7, "wk", "wk"), (86400, "day", "days"), (3600, "hr", "hr"), (60, "min", "min"), (1, "sec", "sec")]
    var out: [String] = []
    for (size, one, many) in units where out.count < 2 {
        let n = s / size
        if n > 0 || (out.isEmpty && size == 1) { out.append("\(n) \(n == 1 ? one : many)"); s -= n * size }
        else if !out.isEmpty { break }
    }
    return out.joined(separator: ", ")
}
@MainActor func _dateText(_ date: Date, _ style: Text.DateStyle, now: Date) -> String {
    switch style.id {
    case 0: return _shortTime.string(from: date)
    case 1: return _longDate.string(from: date)
    case 2: return _relative(date.timeIntervalSince(now))
    case 3: let d = date.timeIntervalSince(now); return (d < 0 ? "-" : "+") + _relative(d)
    default: return _clock(abs(now.timeIntervalSince(date)))
    }
}
@MainActor func _rangeText(_ a: Date, _ b: Date) -> String {
    if Calendar.current.isDate(a, inSameDayAs: b) { return _shortTime.string(from: a) + " – " + _shortTime.string(from: b) }
    return _mediumDate.string(from: a) + " – " + _mediumDate.string(from: b)
}

extension LocalizedStringKey.StringInterpolation {
    public mutating func appendInterpolation(_ date: Date, style: Text.DateStyle) {
        let s = MainActor.assumeIsolated { _dateText(date, style, now: Date()) }
        key += "%@"; arguments.append(s)
    }
    public mutating func appendInterpolation<Subject: NSObject>(_ subject: Subject, formatter: Formatter) {
        key += "%@"; arguments.append(formatter.string(for: subject) ?? "")
    }
    public mutating func appendInterpolation(_ text: Text) { key += "%@"; texts[arguments.count] = _KeyText(text); arguments.append(text.string) }
    public mutating func appendInterpolation(_ image: Image) { appendInterpolation(Text(image)) }
}

/// Re-renders the graph every second while a live text is shown (released with the text's position).
final class _TextTicker: _AnyStorage {
    var timer: Timer?
    init(_ g: _Graph) {
        super.init()
        timer = Timer._isimScheduledTimer(withTimeInterval: 1, repeats: true) { [weak g] _ in
            MainActor.assumeIsolated { g?.invalidate() }
        }
    }
    deinit { timer?.invalidate() }
}

// MARK: - Markdown (CommonMark inline subset, as SwiftUI applies to string literals)

struct _MDStyle: Equatable { var bold = false, italic = false, strike = false, code = false; var link: URL? = nil }

/// Parses `**bold**`, `*italic*` / `_italic_`, `***both***`, `~~strike~~`, `` `code` ``, `[text](url)` and `\` escapes.
/// Returns nil when the string has no markup (the common case).
func _parseMarkdown(_ s: String) -> [(String, _MDStyle)]? {
    let chars = Array(s)
    guard chars.contains(where: { "*_~`[\\".contains($0) }) else { return nil }
    var out: [(String, _MDStyle)] = []
    func emit(_ t: String, _ st: _MDStyle) {
        if t.isEmpty { return }
        if let last = out.last, last.1 == st { out[out.count - 1].0 += t } else { out.append((t, st)) }
    }
    func isWord(_ c: Character?) -> Bool { c.map { $0.isLetter || $0.isNumber } ?? false }
    func find(_ delim: [Character], from: Int, end: Int) -> Int? {
        var j = from
        while j + delim.count <= end {
            if chars[j] == "\\" { j += 2; continue }
            if chars[j] == "`" {                               // code spans are opaque
                if let c = (j + 1..<end).first(where: { chars[$0] == "`" }) { j = c + 1; continue }
            }
            if chars[j] == delim[0] {
                var m = 0
                while j + m < end, chars[j + m] == delim[0] { m += 1 }
                let after: Character? = j + m < chars.count ? chars[j + m] : nil
                if m == delim.count, j > from, !chars[j - 1].isWhitespace, !(delim[0] == "_" && isWord(after)) { return j }
                j += m; continue
            }
            j += 1
        }
        return nil
    }
    func parse(_ start: Int, _ end: Int, _ st: _MDStyle) {
        var i = start, text = ""
        while i < end {
            let c = chars[i]
            if c == "\\", i + 1 < end, chars[i + 1].isPunctuation || chars[i + 1].isSymbol { text.append(chars[i + 1]); i += 2; continue }
            if c == "`", let close = (i + 1..<end).first(where: { chars[$0] == "`" }) {
                emit(text, st); text = ""
                var cs = st; cs.code = true
                emit(String(chars[i + 1..<close]), cs); i = close + 1; continue
            }
            if c == "[", let mid = (i + 1..<end).first(where: { chars[$0] == "]" }), mid + 1 < end, chars[mid + 1] == "(",
               let close = (mid + 2..<end).first(where: { chars[$0] == ")" }) {
                let url = URL(string: String(chars[mid + 2..<close]).trimmingCharacters(in: .whitespaces))
                emit(text, st); text = ""
                var ls = st; ls.link = url
                parse(i + 1, mid, ls); i = close + 1; continue
            }
            if c == "*" || c == "_" || c == "~" {
                var n = 0
                while i + n < end, chars[i + n] == c { n += 1 }
                let prev: Character? = i > 0 ? chars[i - 1] : nil
                let next: Character? = i + n < end ? chars[i + n] : nil
                let opens = (next.map { !$0.isWhitespace } ?? false) && !(c == "_" && isWord(prev))
                var matched = false
                if opens {
                    let lens: [Int] = c == "~" ? (n == 2 ? [2] : []) : Array(stride(from: min(n, 3), through: 1, by: -1))
                    for len in lens {
                        guard let close = find(Array(repeating: c, count: len), from: i + n, end: end) else { continue }
                        text += String(repeating: c, count: n - len)        // unmatched extra delimiters stay literal
                        emit(text, st); text = ""
                        var inner = st
                        if c == "~" { inner.strike = true } else { if len >= 2 { inner.bold = true }; if len != 2 { inner.italic = true } }
                        parse(i + n, close, inner)
                        i = close + len; matched = true; break
                    }
                }
                if !matched { text += String(repeating: c, count: n); i += n }
                continue
            }
            text.append(c); i += 1
        }
        emit(text, st)
    }
    parse(0, chars.count, _MDStyle())
    if out.count == 1 && out[0].1 == _MDStyle() && out[0].0 == s { return nil }
    return out
}

// MARK: - Resolution into runs

struct _TextRun {
    var text: String
    var image: UIImage? = nil        // an inline image run (Text(Image)); laid out like a word
    var font: UIFont
    var color: UIColor
    var italic = false
    var underline: UIColor? = nil
    var strike: UIColor? = nil
    var kerning: CGFloat = 0
    var baseline: CGFloat = 0
    var link: URL? = nil
    var code = false
    var custom: [ObjectIdentifier: AnyHashable] = [:]
    func sameStyle(_ o: _TextRun) -> Bool {
        // A future Dynamic Type cap does not change the current line. withSize
        // copies the face without scaling metadata, so compare leading separately.
        let sameFont = font == o.font || (font.pointSize == o.font.pointSize && font.leading == o.font.leading &&
            font.withSize(font.pointSize) == o.font.withSize(o.font.pointSize))
        return sameFont && color == o.color && italic == o.italic && underline == o.underline && strike == o.strike
            && kerning == o.kerning && baseline == o.baseline && link == o.link && code == o.code && image === o.image && custom == o.custom
    }
    var plain: Bool { image == nil && !italic && underline == nil && strike == nil && kerning == 0 && baseline == 0 && link == nil && !code && custom.isEmpty }
}

/// Inherited text attributes (outer Text, then the view environment).
struct _TextInherit {
    var font: Font?, color: Color?, weight: Font.Weight?, italic = false
    var underline: _TextLine?, strike: _TextLine?, kerning: CGFloat?, baseline: CGFloat?, design: Font.Design?, width: Font.Width?, tabularDigits = false
    var custom: [ObjectIdentifier: AnyHashable] = [:]
    func merged(with t: Text) -> _TextInherit {
        var m = self
        m.custom.merge(t._x.custom) { $1 }
        if let f = t.font { m.font = f }
        if let c = t.color { m.color = c }
        if let w = t.weight { m.weight = w }
        if t.italicFlag { m.italic = true }
        if let u = t._x.underline { m.underline = u }
        if let s = t._x.strike { m.strike = s }
        if let k = t._x.kerning { m.kerning = k }
        if let b = t._x.baseline { m.baseline = b }
        if let d = t._x.design { m.design = d }
        if let w = t._x.width { m.width = w }
        if t._x.tabularDigits { m.tabularDigits = true }
        return m
    }
}

extension Text {
    /// The text's content as plain characters (live text at the current time).
    var _plain: String {
        if let p = _x.parts { return p.map(\._plain).joined() }
        if _x.image != nil { return "" }
        if let l = _x.live { return MainActor.assumeIsolated { l.make(Date()) } }
        switch storage {
        case .verbatim(let s): return s
        case .localized(let k, let b, let t):
            let s = k.resolved(b, table: t)
            return _parseMarkdown(s).map { $0.map(\.0).joined() } ?? s
        case .resource(let r):
            let s = String(localized: r)
            return _parseMarkdown(s).map { $0.map(\.0).joined() } ?? s
        }
    }
    var _hasLive: Bool {
        if case .localized(let k, _, _) = storage, k.texts.values.contains(where: { $0.text._hasLive }) { return true }
        return _x.live?.ticks == true || (_x.parts?.contains { $0._hasLive } ?? false)
    }
}

/// iOS 26: `.secondary` text in a list row is the row's own label colour at half strength, not secondaryLabel.
private let _listSecondary = Color("list-secondary") { UIColor { UIColor(white: $0.userInterfaceStyle == .dark ? 1 : 0, alpha: 0.5) } }
@MainActor private func _rowColor(_ c: Color, _ env: EnvironmentValues) -> Color {
    _isimGlassLook && env._inList && c == HierarchicalShapeStyle.secondaryStyle ? _listSecondary : c
}
@MainActor func _textRuns(_ t: Text, _ inherit: _TextInherit, _ env: EnvironmentValues) -> [_TextRun] {
    let a = inherit.merged(with: t)
    if let parts = t._x.parts { return parts.flatMap { _textRuns($0, a, env) } }
    if let img = t._x.image {
        var f = a.font ?? env.font ?? .body
        if let w = a.weight ?? env._textStyle.weight { f = f.weight(w) }
        var e = env; e.font = f
        if let c = a.color { e._foreground = c }
        let color = a.color ?? env._ink
        var run = _TextRun(text: "", font: f.uiFont(env.dynamicTypeSize), color: color.uiColor)
        run.image = _uiImage(img, e)
        run.baseline = a.baseline ?? env._textStyle.baseline ?? 0
        run.custom = a.custom
        return [run]
    }
    if t._x.live == nil, case .localized(let k, let b, let table) = t.storage, !k.texts.isEmpty {
        // the words around the Text go through the same path as a text of their own
        let s = k.marked(b, table: table)
        let segments = (t._x.markdown ? _parseMarkdown(s) : nil) ?? [(s, _MDStyle())]
        return segments.flatMap { text, md in
            _splitMarks(text).flatMap { piece, number -> [_TextRun] in
                guard let number else { return _styledRuns([(piece, md)], t, a, env) }
                guard let inner = k.texts[number]?.text else { return [] }
                var around = a
                if md.bold { around.weight = .bold }
                if md.italic { around.italic = true }
                return _textRuns(inner, around, env)
            }
        }
    }
    var segments: [(String, _MDStyle)]
    if let l = t._x.live { segments = [(l.make(Date()), _MDStyle())] }
    else {
        switch t.storage {
        case .verbatim(let s): segments = [(s, _MDStyle())]
        case .localized(let k, let b, let table):
            let s = k.resolved(b, table: table)
            segments = (t._x.markdown ? _parseMarkdown(s) : nil) ?? [(s, _MDStyle())]
        case .resource(let r):
            let s = String(localized: r)
            segments = (t._x.markdown ? _parseMarkdown(s) : nil) ?? [(s, _MDStyle())]
        }
    }
    return _styledRuns(segments, t, a, env)
}
@MainActor func _styledRuns(_ segments: [(String, _MDStyle)], _ t: Text, _ a: _TextInherit, _ env: EnvironmentValues) -> [_TextRun] {
    let tint = env._tint ?? .accentColor
    return segments.map { text, md in
        var f = a.font ?? env.font ?? .body
        if let w = a.weight ?? env._textStyle.weight { f = f.weight(w) }
        if md.bold { f = f.weight(f.weight.value >= Font.Weight.bold.value ? .heavy : .emphasized) }
        if let d = a.design ?? env._textStyle.design { f.design = d }
        if let width = a.width ?? env._textStyle.width { f = f.width(width) }
        if md.code { f.design = .monospaced }
        if a.tabularDigits || env._textStyle.tabularDigits { f.tabularDigits = true }
        let italic = a.italic || f.isItalic || env._textStyle.italic || md.italic
        // from iOS 26 the italic face draws the text; the older look slants the upright one
        let italicFace = italic && _isimGlassLook && f.platform == nil && f.customName == nil && f.design != .monospaced
        if italicFace { f.isItalic = true }
        let link = md.link ?? t._x.link
        let color = link != nil ? tint : _rowColor(a.color ?? env._ink, env)
        var run = _TextRun(text: text, font: f.uiFont(env.dynamicTypeSize), color: color.uiColor)
        run.italic = italic && !italicFace
        if _isimGlassLook, env.lineSpacing > 0 { run.font = run.font._isim_font(withExtraLeading: env.lineSpacing) }
        func line(_ l: _TextLine?) -> UIColor? { l.flatMap { $0.active ? ($0.color ?? color).uiColor : nil } }
        run.underline = line(a.underline ?? env._textStyle.underline)
        run.strike = md.strike ? color.uiColor : line(a.strike ?? env._textStyle.strike)
        run.kerning = a.kerning ?? env._textStyle.kerning ?? 0
        run.baseline = a.baseline ?? env._textStyle.baseline ?? 0
        run.link = link
        run.code = md.code
        run.custom = a.custom
        return run
    }
}

/// Builds the node for a Text: a plain label when the whole text has one style, else a rich (word-laid-out) text;
/// a gradient (or other paint) foreground style fills the glyphs.
@MainActor func _makeTextNode(_ t: Text, _ ctx: _Context) -> _Node {
    let node = _makeTextNode0(t, ctx)
    if let h = t._x.axHeading { node.accessibilityApply.append(_headingApply(h)) }
    let env = ctx.environment
    var paint: (any ShapeStyle)? = t._x.parts == nil ? t._x.paint?.base : nil
    if paint == nil, t.color == nil, let b = env._foregroundPaint, b.fallback == env._foreground { paint = b.style }
    guard let p = paint, _unwrapStyle(p, env) is _PaintStyle else { return node }
    let fill = _resolve(Rectangle().fill(AnyShapeStyle(p)), ctx.child("textpaint"))
    return _PaintedTextNode(path: ctx.path + "/painted", text: node, fill: fill)
}
/// Text drawn with a paint: the paint fills the text's frame, masked by the glyphs.
final class _PaintedTextNode: _Node {
    let text: _Node, fill: _Node
    init(path: String, text: _Node, fill: _Node) { self.text = text; self.fill = fill; super.init(path: path, children: [fill]) }
    override var layoutPriority: Double { text.layoutPriority }
    override func textHeight(fitting height: CGFloat) -> CGFloat? { text.textHeight(fitting: height) }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { text.sizeThatFits(p) }
    override func place(_ rect: CGRect) {
        frame = rect
        fill.place(CGRect(origin: .zero, size: rect.size))
        text.place(CGRect(origin: .zero, size: rect.size))
    }
    override func mountChildren(_ g: _Graph, in view: UIView) {
        g.mount(fill, in: view, order: 0)
        let holder = g.view(path + "|glyphs") { _PassthroughView() }
        holder.frame = CGRect(origin: .zero, size: frame.size)
        g.mount(text, in: holder, order: 0)
        if view.mask !== holder { view.mask = holder }
    }
}
@MainActor func _makeTextNode0(_ t: Text, _ ctx: _Context) -> _Node {
    let env = ctx.environment
    if t._hasLive {
        let key = ctx.path + "#tick"
        if ctx.graph.storage[key] == nil { ctx.graph.storage[key] = _TextTicker(ctx.graph) }
        ctx.graph.usedKeys.insert(key)
    }
    var runs = _textRuns(t, _TextInherit(), env)
    let textCase: Text.Case? = env._textStyle.textCase ?? (env._sectionHeader ? .uppercase : nil)
    if let c = textCase { for i in runs.indices { runs[i].text = c == .uppercase ? runs[i].text.uppercased() : runs[i].text.lowercased() } }
    let lines = env._lineRange
    let style = env._textStyle
    if runs.count > 1 {                                     // an empty part has no say in how the rest is drawn
        let filled = runs.filter { !$0.text.isEmpty || $0.image != nil }
        runs = filled.isEmpty ? [runs[0]] : filled
    }
    if env._redactsContent, let first = runs.first {       // .redacted(reason: .placeholder) (Styles.swift)
        let n = _TextNode(path: ctx.path + "/redacted", text: runs.map(\.text).joined(), font: first.font, color: first.color, minLines: lines.0, maxLines: lines.1,
                          alignment: env.multilineTextAlignment)
        return _RedactedTextNode(path: ctx.path, child: n)
    }
    if let r = env._textRenderer, !runs.isEmpty {        // drawn by a TextRenderer (TextRenderer.swift)
        let open = env.openURL
        let rich = _RichTextNode(path: ctx.path + "/layout", runs: runs, maxLines: lines.1, minLines: lines.0, alignment: env.multilineTextAlignment, open: { open($0) })
        return _RenderedTextNode(path: ctx.path, rich: rich, renderer: r, env: env)
    }
    if let first = runs.first, runs.allSatisfy({ $0.plain && $0.sameStyle(first) }) {
        let n = _TextNode(path: ctx.path, text: runs.map(\.text).joined(), font: first.font, color: first.color, minLines: lines.0, maxLines: lines.1,
                          alignment: env.multilineTextAlignment)
        n.truncation = style.truncation; n.minimumScale = style.minimumScale; n.tightening = style.tightening
        n.vibrancy = _secondaryVibrancy(first.color, env)
        n.contentTransition = env._contentTransition
        return n
    }
    if runs.isEmpty { return _TextNode(path: ctx.path, text: "", font: (env.font ?? .body).uiFont(env.dynamicTypeSize), color: UIColor.label, minLines: lines.0, maxLines: lines.1, alignment: env.multilineTextAlignment) }
    let open = env.openURL
    return _RichTextNode(path: ctx.path, runs: runs, maxLines: lines.1, minLines: lines.0, alignment: env.multilineTextAlignment, open: { open($0) })
}

/// In middle truncation the two surviving runs are shaped independently of
/// the inserted ellipsis. Keep its UTF-16 offset so literal ellipses still kern.
struct _FittedText {
    let string: String
    var middleEllipsis: Int? = nil
    @MainActor func apply(to label: UILabel) {
        guard let middleEllipsis else { label.text = string; return }
        let marked = NSMutableAttributedString(string: string)
        marked.addAttribute(.kern, value: 0, range: NSRange(location: middleEllipsis, length: 1))
        label.attributedText = marked
    }
}

/// Shortens a one-line string to fit `width` with an ellipsis at the head, middle or tail.
@MainActor func _truncate(_ s: String, font: UIFont, width: CGFloat, mode: Text.TruncationMode) -> _FittedText {
    let l = _measureLabel
    l.font = font; l.numberOfLines = 1
    func w(_ x: String) -> CGFloat { l.text = x; return l.sizeThatFits(CGSize(width: 0, height: 1e6)).width }
    let modern = _isimGlassLook, room = width + (modern ? 0.01 : 0.5)
    if width <= 0 || w(s) <= room { return _FittedText(string: s) }
    func fits(_ value: _FittedText) -> Bool {
        value.apply(to: l)
        return l.sizeThatFits(CGSize(width: 0, height: 1e6)).width <= room
    }
    let chars = Array(s)
    func candidate(_ keep: Int) -> _FittedText {
        switch mode {
        case .head: return _FittedText(string: "…" + String(chars.suffix(keep)))
        case .tail: return _FittedText(string: String(chars.prefix(keep)) + "…")
        case .middle:
            var left = (keep + 1) / 2
            if modern {
                // Merge the two ends by cumulative advance, breaking ties in
                // favour of the prefix. The split depends only on the count, so
                // fitting again at the measured width keeps the same text.
                var lo = 0, hi = keep
                while lo < hi {
                    let mid = (lo + hi) / 2
                    if w(String(chars.prefix(mid + 1))) <= w(String(chars.suffix(keep - mid))) { lo = mid + 1 }
                    else { hi = mid }
                }
                left = lo
            }
            let prefix = String(chars.prefix(left))
            return _FittedText(string: prefix + "…" + String(chars.suffix(keep - left)),
                               middleEllipsis: modern && left > 0 && left < keep ? prefix.utf16.count : nil)
        }
    }
    var lo = 0, hi = chars.count, best = _FittedText(string: "…")
    if mode == .middle && modern {
        // Bound the extra measurements by the visible text in a long string.
        hi = min(1, chars.count)
        while hi < chars.count && fits(candidate(hi)) { lo = hi; hi = min(2 * hi, chars.count) }
    }
    while lo <= hi {
        let keep = (lo + hi) / 2, cand = candidate(keep)
        if fits(cand) { best = cand; lo = keep + 1 } else { hi = keep - 1 }
    }
    return best
}

// MARK: - Rich text layout

final class _RichTextNode: _Node {
    let runs: [_TextRun], maxLines: Int?, minLines: Int?, alignment: TextAlignment, open: (URL) -> Void
    struct Piece { let run: Int; let text: String; let width: CGFloat; let hasBreak: Bool; let trailingSpace: CGFloat; var start = 0 }
    struct Placed { let run: Int; let text: String; let frame: CGRect; var start = 0 }
    /// a placed line: its pieces in `placed`, its baseline (y) and its ascent / descent
    struct PlacedLine { let pieces: Range<Int>; let baseline: CGFloat; let ascent: CGFloat; let descent: CGFloat }
    var pieces: [Piece] = []
    var placed: [Placed] = []
    var placedLines: [PlacedLine] = []
    var hidden: ArraySlice<Piece> = []         // pieces after the last visible line, for truncation
    var truncated: Bool { !hidden.isEmpty }
    var plain: String { runs.map(\.text).joined() }
    init(path: String, runs: [_TextRun], maxLines: Int?, minLines: Int?, alignment: TextAlignment, open: @escaping (URL) -> Void) {
        self.runs = runs; self.maxLines = maxLines; self.minLines = minLines; self.alignment = alignment; self.open = open
        super.init(path: path, children: [])
        pieces = makePieces()
    }
    static func width(_ s: String, _ r: _TextRun) -> CGFloat {
        if s.isEmpty { return 0 }
        let l = _measureLabel
        if _isimGlassLook, r.code || r.font.familyName.hasPrefix(".") { return r.font._isim_advance(ofText: s) + r.kerning * CGFloat(s.count) }
        l.font = r.font; l.numberOfLines = 1; l.text = s
        return l.sizeThatFits(CGSize(width: 0, height: 1e6)).width + r.kerning * CGFloat(s.count)
    }
    func makePieces() -> [Piece] {
        // words keep their trailing spaces (measured separately so a line can end without them)
        var out: [Piece] = []
        var offset = 0, wordStart = 0           // (character offsets in the whole text)
        for (ri, r) in runs.enumerated() {
            if let im = r.image { out.append(Piece(run: ri, text: "\u{FFFC}", width: ceil(im.size.width), hasBreak: false, trailingSpace: 0, start: offset)); continue }
            var word = "", spaces = ""
            wordStart = offset
            func flush(_ brk: Bool) {
                if !word.isEmpty || !spaces.isEmpty || brk {
                    out.append(Piece(run: ri, text: word, width: _RichTextNode.width(word, r), hasBreak: brk,
                                     trailingSpace: spaces.isEmpty ? 0 : _RichTextNode.width("x" + spaces, r) - _RichTextNode.width("x", r), start: wordStart))
                }
                word = ""; spaces = ""
            }
            for c in r.text {
                if c == "\n" { flush(true); wordStart = offset + 1 }
                else if c == " " || c == "\t" { spaces.append(" ") }
                else { if !spaces.isEmpty { flush(false) }; if word.isEmpty { wordStart = offset }; word.append(c) }
                offset += 1
            }
            flush(false)
        }
        return out
    }
    override func textHeight(fitting height: CGFloat) -> CGFloat? {
        guard let line = runs.map(lineHeight).max() else { return nil }
        guard _isimGlassLook else { return max(height, line) }
        let n = _linesFitting(height, line, leading)
        return Self.up(n * line + (n - 1) * leading)
    }
    func lineHeight(_ r: _TextRun) -> CGFloat { _isimGlassLook ? r.font.lineHeight : ceil(r.font.lineHeight) }
    /// the space between two lines: the text style's leading and lineSpacing
    var leading: CGFloat { _isimGlassLook ? runs.map(\.font.leading).max() ?? 0 : 0 }
    static func up(_ v: CGFloat) -> CGFloat { _isimGlassLook ? (v * _pixels - 0.02).rounded(.up) * (1 / _pixels) : ceil(v) }
    /// A word wider than a whole line must itself wrap. Keep the source pieces intact:
    /// a stack can try several widths before placing the text. Split only at Character
    /// boundaries, measuring each prefix as a unit so it keeps its shaping and tracking.
    private func pieces(fitting width: CGFloat?) -> [Piece] {
        guard _isimGlassLook, let width, width > 0,
              pieces.contains(where: { $0.width > width + 0.5 }) else { return pieces }
        // Double up to the first prefix that doesn't fit, then bisect. Always advance
        // by at least one character, even if a single glyph is wider than the line.
        func prefixLength(_ chars: ArraySlice<Character>, _ run: _TextRun) -> Int {
            func fits(_ n: Int) -> Bool { Self.width(String(chars.prefix(n)), run) <= width + 0.5 }
            var lo = 1, hi = min(2, chars.count)
            while hi < chars.count, fits(hi) { lo = hi; hi = min(2 * hi, chars.count) }
            while lo < hi {
                let n = (lo + hi + 1) / 2
                if fits(n) { lo = n } else { hi = n - 1 }
            }
            return lo
        }
        var out: [Piece] = []
        let limit = maxLines ?? 0
        var breaks = 0
        for p in pieces {
            guard p.width > width + 0.5, runs[p.run].image == nil else { out.append(p); continue }
            var chars = ArraySlice(p.text)
            while !chars.isEmpty {
                // Leave a hidden suffix whole for the truncating label.
                let n = limit > 0 && breaks >= limit ? chars.count : prefixLength(chars, runs[p.run])
                let text = String(chars.prefix(n)), last = n == chars.count
                out.append(Piece(run: p.run, text: text, width: Self.width(text, runs[p.run]), hasBreak: !last || p.hasBreak,
                                 trailingSpace: last ? p.trailingSpace : 0, start: p.start + chars.startIndex))
                if !last { breaks += 1 }
                chars = chars.dropFirst(n)
            }
        }
        return out
    }
    /// Breaks the pieces into lines no wider than `maxWidth`.
    func layout(_ maxWidth: CGFloat?) -> (pieces: [Piece], lines: [[Int]], widths: [CGFloat], heights: [CGFloat]) {
        let pieces = pieces(fitting: maxWidth)
        var lines: [[Int]] = [[]], widths: [CGFloat] = [0], ends: [CGFloat] = [0]
        for (i, p) in pieces.enumerated() {
            let cur = lines.count - 1
            if let mw = maxWidth, !lines[cur].isEmpty, ends[cur] + p.width > mw + 0.5 {
                lines.append([]); widths.append(0); ends.append(0)
            }
            let k = lines.count - 1
            lines[k].append(i)
            widths[k] = ends[k] + p.width
            ends[k] = widths[k] + p.trailingSpace
            if p.hasBreak { lines.append([]); widths.append(0); ends.append(0) }
        }
        if lines.count > 1, lines.last!.isEmpty, !(pieces.last?.hasBreak ?? false) { lines.removeLast(); widths.removeLast() }
        if let m = maxLines, m > 0, lines.count > m { lines = Array(lines.prefix(m)); widths = Array(widths.prefix(m)) }
        let heights = lines.map { l in l.map { lineHeight(runs[pieces[$0].run]) }.max() ?? (runs.first.map { lineHeight($0) } ?? 20) }
        return (pieces, lines, widths, heights)
    }
    override func sizeThatFits(_ p: _Proposal) -> CGSize {
        let mw = p.width.flatMap { $0 >= 1e6 ? nil : $0 }
        let (pieces, lines, widths, heights) = layout(mw)
        var h = heights.reduce(0, +)
        if let mn = minLines, heights.count < mn { h += CGFloat(mn - heights.count) * (heights.last ?? 20) }
        h += leading * CGFloat(max(0, max(heights.count, minLines ?? 0) - 1))
        // text that ends in an ellipsis takes all of the width, as in a label
        let w = _isimGlassLook && mw != nil && lines.reduce(0, { $0 + $1.count }) < pieces.count ? mw! : Self.up(widths.max() ?? 0)
        return CGSize(width: mw.map { min(w, $0) } ?? w, height: Self.up(h))
    }
    override func place(_ rect: CGRect) {
        frame = rect
        var (pieces, lines, widths, heights) = layout(rect.width)
        // like a label, only the lines there is room for, at least one
        var fits = 1, bottom = heights[0]
        let gap = leading
        while fits < lines.count, bottom + gap + heights[fits] <= rect.height + 0.5 {
            bottom += gap + heights[fits]
            fits += 1
        }
        lines.removeSubrange(fits...); widths.removeSubrange(fits...); heights.removeSubrange(fits...)
        placed = []
        hidden = pieces.dropFirst(lines.reduce(0) { $0 + $1.count })
        placedLines = []
        var y: CGFloat = 0
        for (li, line) in lines.enumerated() {
            // a line cut short fills the width up to its ellipsis; a word wider than the line starts where the line does
            let cut = truncated && li == lines.count - 1
            let lw = cut ? rect.width : min(widths[li], rect.width)
            var x: CGFloat = alignment == .center ? (rect.width - lw) / 2 : (alignment == .trailing) != isRTL ? rect.width - lw : 0
            let asc = line.map { runs[pieces[$0].run].font.ascender }.max() ?? (runs.first?.font.ascender ?? 0)
            let desc = line.map { -runs[pieces[$0].run].font.descender }.max() ?? 0
            let first = placed.count
            for (k, pi) in line.enumerated() {
                let p = pieces[pi], r = runs[p.run]
                let lh = lineHeight(r)
                let top = y + (asc - r.font.ascender) - r.baseline
                placed.append(Placed(run: p.run, text: p.text, frame: CGRect(x: x, y: top, width: Self.up(p.width), height: Self.up(lh)), start: p.start))
                x += p.width + (k == line.count - 1 ? 0 : p.trailingSpace)
            }
            placedLines.append(PlacedLine(pieces: first..<placed.count, baseline: y + asc, ascent: asc, descent: desc))
            y += heights[li] + leading
        }
    }
    override func mountView(_ g: _Graph) -> UIView {
        let v = g.view(viewKey) { _SUIRichLabel(frame: .zero) }
        v.text = plain
        v.node = self
        v.isUserInteractionEnabled = runs.contains { $0.link != nil }
        v.rebuild(placed, runs)
        // Even one indivisible character can be too wide for a squeezed label.
        v.clipsToBounds = frame.width <= 0 || (_isimGlassLook && placed.contains { $0.frame.width > frame.width + 0.5 })
        return v
    }
}

/// The container: a UILabel carrying the whole string (for dump / taptext / accessibility) that draws nothing
/// itself; its word labels and decoration lines are subviews.
final class _SUIRichLabel: UILabel {
    var node: _RichTextNode?
    override func drawText(in rect: CGRect) {}
    func rebuild(_ placed: [_RichTextNode.Placed], _ runs: [_TextRun]) {
        for s in subviews { s.removeFromSuperview() }
        let hair = 1 / max(1, UIScreen.main.scale)
        // iOS draws the line as a whole: its letters go to whole pixels from where the line starts, not from each word
        var strings: [(text: NSMutableAttributedString, first: _RichTextNode.Placed, last: _RichTextNode.Placed, end: Int)] = []
        var apart = true                    // a separately drawn piece came after the last of them
        for p in placed where !p.text.isEmpty {
            let r = runs[p.run]
            if let im = r.image {
                let iv = UIImageView(frame: CGRect(x: p.frame.minX, y: p.frame.midY - im.size.height / 2, width: im.size.width, height: im.size.height))
                iv.image = im
                addSubview(iv)
                apart = true
                continue
            }
            var f = p.frame
            if r.code { f = f.insetBy(dx: -2, dy: 0) }
            if r.code {
                let bg = UIView(frame: f)
                bg.backgroundColor = .tertiarySystemFill; bg.layer.cornerRadius = 3
                addSubview(bg)
                apart = true
            }
            if r.italic { apart = true }
            if _isimGlassLook, !r.code, !r.italic {
                // drawn along with the words before it (see below)
                if !apart, let last = strings.indices.last, joins(strings[last].last, p, runs) {
                    appendGap(p.start - strings[last].end, between: strings[last].last.run...p.run, runs, to: strings[last].text)
                    strings[last].text.append(NSAttributedString(string: p.text, attributes: attributes(r)))
                    strings[last].last = p; strings[last].end = p.start + p.text.count
                } else {
                    strings.append((NSMutableAttributedString(string: p.text, attributes: attributes(r)), p, p, p.start + p.text.count))
                }
                apart = false
            } else if r.kerning != 0 {
                // characters one by one, spaced by the kerning
                var x = p.frame.minX
                for ch in p.text {
                    let s = String(ch)
                    let l = UILabel(frame: CGRect(x: x, y: p.frame.minY, width: ceil(_RichTextNode.width(s, r) - r.kerning) + 1, height: p.frame.height))
                    l.text = s; l.font = r.font; l.textColor = r.color
                    if r.italic { l.transform = CGAffineTransform(a: 1, b: 0, c: -0.2, d: 1, tx: 0, ty: 0) }
                    addSubview(l)
                    x += _RichTextNode.width(s, r)
                }
            } else {
                let l = UILabel(frame: p.frame)
                l.text = p.text; l.font = r.font; l.textColor = r.color
                if r.italic { l.transform = CGAffineTransform(a: 1, b: 0, c: -0.2, d: 1, tx: 0, ty: 0) }
                addSubview(l)
            }
            let baseY = p.frame.minY + r.font.ascender
            if let c = r.underline {
                let u = UIView(frame: CGRect(x: p.frame.minX, y: baseY + 2, width: p.frame.width, height: max(1, hair)))
                u.backgroundColor = c; addSubview(u)
            }
            if let c = r.strike {
                let s = UIView(frame: CGRect(x: p.frame.minX, y: baseY - r.font.xHeight / 2, width: p.frame.width, height: max(1, hair)))
                s.backgroundColor = c; addSubview(s)
            }
            if let url = r.link {
                // a tappable area per link word (a control, so taps work inside scroll views and lists)
                let c = _SUIControl(frame: p.frame.insetBy(dx: -2, dy: -4))
                c.action = { [weak self] in self?.node?.open(url) }
                addSubview(c)
            }
        }
        for (i, s) in strings.enumerated() {
            let l = UILabel(frame: CGRect(x: s.first.frame.minX, y: s.first.frame.minY, width: s.last.frame.maxX - s.first.frame.minX + 1, height: s.first.frame.height))
            l.font = runs[s.first.run].font; l.textColor = runs[s.first.run].color
            l.lineBreakMode = .byClipping
            if i == strings.count - 1, !apart, let node, node.truncated {       // the rest of the text, for the ellipsis
                var end = s.end, previous = s.last.run
                for p in node.hidden where !p.text.isEmpty && runs[p.run].image == nil {
                    appendGap(p.start - end, between: previous...p.run, runs, to: s.text)
                    s.text.append(NSAttributedString(string: p.text, attributes: attributes(runs[p.run])))
                    end = p.start + p.text.count
                    previous = p.run
                }
                l.frame.size.width = node.frame.width - s.first.frame.minX
                l.lineBreakMode = _tailMode(l.frame.width, l.font)
            }
            l.attributedText = s.text
            insertSubview(l, at: i)
        }
    }
    private func attributes(_ r: _TextRun) -> [NSAttributedString.Key: Any] {
        r.kerning == 0 ? [.font: r.font, .foregroundColor: r.color] : [.font: r.font, .foregroundColor: r.color, .kern: r.kerning]
    }
    // A gap can span a trailing space, a whitespace-only run and a leading
    // space. Use the same face and kerning for each as when measuring it.
    private func appendGap(_ count: Int, between range: ClosedRange<Int>, _ runs: [_TextRun], to text: NSMutableAttributedString) {
        var left = count
        for i in range {
            if left <= 0 { break }
            let run = runs[i]
            let n = i == range.upperBound ? left : min(left, run.text.reversed().prefix { $0 == " " || $0 == "\t" }.count)
            if n > 0 { text.append(NSAttributedString(string: String(repeating: " ", count: n), attributes: attributes(run))) }
            left -= n
        }
    }
    /// Whether two placed words are next to each other on a line with the same baseline and height.
    private func joins(_ a: _RichTextNode.Placed, _ b: _RichTextNode.Placed, _ runs: [_TextRun]) -> Bool {
        a.frame.minY == b.frame.minY && a.frame.height == b.frame.height && b.frame.minX >= a.frame.minX && b.start >= a.start + a.text.count
            && runs[a.run].baseline == runs[b.run].baseline
    }
}

// MARK: - View-level text modifiers

extension View {
    public func textCase(_ textCase: Text.Case?) -> some View { _env { $0._textStyle.textCase = textCase } }
    public func truncationMode(_ mode: Text.TruncationMode) -> some View { _env { $0._textStyle.truncation = mode } }
    public func minimumScaleFactor(_ factor: CGFloat) -> some View { _env { $0._textStyle.minimumScale = factor } }
    public func allowsTightening(_ flag: Bool) -> some View { _env { $0._textStyle.tightening = flag } }
    public func bold(_ isActive: Bool = true) -> some View { _env { if isActive { $0._textStyle.weight = .emphasized } } }
    public func italic(_ isActive: Bool = true) -> some View { _env { if isActive { $0._textStyle.italic = true } } }
    public func fontWeight(_ weight: Font.Weight?) -> some View { _env { $0._textStyle.weight = weight } }
    public func fontDesign(_ design: Font.Design?) -> some View { _env { $0._textStyle.design = design } }
    public func fontWidth(_ width: Font.Width?) -> some View { _env { $0._textStyle.width = width } }
    public func monospaced(_ isActive: Bool = true) -> some View { _env { $0._textStyle.design = isActive ? .monospaced : nil } }
    public func underline(_ isActive: Bool = true, pattern: Text.LineStyle.Pattern = .solid, color: Color? = nil) -> some View {
        _env { $0._textStyle.underline = _TextLine(active: isActive, color: color) }
    }
    public func strikethrough(_ isActive: Bool = true, pattern: Text.LineStyle.Pattern = .solid, color: Color? = nil) -> some View {
        _env { $0._textStyle.strike = _TextLine(active: isActive, color: color) }
    }
    public func kerning(_ kerning: CGFloat) -> some View { _env { $0._textStyle.kerning = kerning } }
    public func tracking(_ tracking: CGFloat) -> some View { _env { $0._textStyle.kerning = tracking } }
    public func baselineOffset(_ offset: CGFloat) -> some View { _env { $0._textStyle.baseline = offset } }
    public func lineSpacing(_ spacing: CGFloat) -> some View { environment(\.lineSpacing, spacing) }
    /// adapted: accepted; isim draws no selection handles or copy menu on Text
    public func textSelection<S: TextSelectability>(_ selectability: S) -> some View { self }
    /// the unconstrained form earlier releases exported, kept for apps built with them (ABI only: source uses the one above)
    @_disfavoredOverload @usableFromInline func textSelection<S>(_ selectability: S) -> some View { self }
    public func dynamicTypeSize(_ size: DynamicTypeSize) -> some View { _env { $0.dynamicTypeSize = size } }
    public func dynamicTypeSize<T: RangeExpression>(_ range: T) -> some View where T.Bound == DynamicTypeSize { self }
}

// MARK: - Text selectability

public protocol TextSelectability {
    static var allowsSelection: Bool { get }
}
public struct EnabledTextSelectability: TextSelectability {
    public static var allowsSelection: Bool { true }
}
public struct DisabledTextSelectability: TextSelectability {
    public static var allowsSelection: Bool { false }
}
extension TextSelectability where Self == EnabledTextSelectability {
    public static var enabled: EnabledTextSelectability { EnabledTextSelectability() }
}
extension TextSelectability where Self == DisabledTextSelectability {
    public static var disabled: DisabledTextSelectability { DisabledTextSelectability() }
}

// MARK: - SF Symbol modifiers

public struct SymbolRenderingMode: Hashable, Sendable {
    let id: Int
    public static let monochrome = SymbolRenderingMode(id: 0), multicolor = SymbolRenderingMode(id: 1)
    public static let hierarchical = SymbolRenderingMode(id: 2), palette = SymbolRenderingMode(id: 3)
}
public struct SymbolVariants: Hashable, Sendable {
    let suffixes: [String]
    public static let none = SymbolVariants(suffixes: [])
    public static let fill = SymbolVariants(suffixes: ["fill"]), circle = SymbolVariants(suffixes: ["circle"])
    public static let square = SymbolVariants(suffixes: ["square"]), rectangle = SymbolVariants(suffixes: ["rectangle"])
    public static let slash = SymbolVariants(suffixes: ["slash"])
    public var fill: SymbolVariants { SymbolVariants(suffixes: suffixes + ["fill"]) }
    public var circle: SymbolVariants { SymbolVariants(suffixes: ["circle"] + suffixes) }
    public var square: SymbolVariants { SymbolVariants(suffixes: ["square"] + suffixes) }
    public var slash: SymbolVariants { SymbolVariants(suffixes: ["slash"] + suffixes) }
    public func contains(_ other: SymbolVariants) -> Bool { other.suffixes.allSatisfy(suffixes.contains) }
}
struct _ImageScaleKey: EnvironmentKey { static var defaultValue: Image.Scale { .medium } }
struct _SymbolVariantsKey: EnvironmentKey { static var defaultValue: SymbolVariants { .none } }
struct _SymbolRenderingKey: EnvironmentKey { static var defaultValue: SymbolRenderingMode? { nil } }
extension EnvironmentValues {
    public var imageScale: Image.Scale {
        get { self[_ImageScaleKey.self] }
        set {
            if _inToolbar { self[_ToolbarDefaults.self]?.imageScale = nil }
            self[_ImageScaleKey.self] = newValue
        }
    }
    public var symbolVariants: SymbolVariants { get { self[_SymbolVariantsKey.self] } set { self[_SymbolVariantsKey.self] = newValue } }
    public var symbolRenderingMode: SymbolRenderingMode? { get { self[_SymbolRenderingKey.self] } set { self[_SymbolRenderingKey.self] = newValue } }
}
extension View {
    public func imageScale(_ scale: Image.Scale) -> some View { _env { $0.imageScale = scale } }
    public func symbolVariant(_ variant: SymbolVariants) -> some View { _env { $0.symbolVariants = variant } }
    public func symbolRenderingMode(_ mode: SymbolRenderingMode?) -> some View { _env { $0.symbolRenderingMode = mode } }
}
extension Image {
    public func symbolRenderingMode(_ mode: SymbolRenderingMode?) -> Image { var i = self; i.symbolMode = mode; return i }
}
struct _PaletteKey: EnvironmentKey { static var defaultValue: [Color]? { nil } }
extension EnvironmentValues { var _palette: [Color]? { get { self[_PaletteKey.self] } set { self[_PaletteKey.self] = newValue } } }
extension View {
    /// Primary and secondary styles: the palette of `.palette` symbols (and the primary foreground).
    public func foregroundStyle<S1: ShapeStyle, S2: ShapeStyle>(_ primary: S1, _ secondary: S2) -> some View {
        _modify { ctx, c in
            let env = ctx.environment
            let colors = [_color(of: primary, env), _color(of: secondary, env)]
            return _resolve(c, ctx.child("e").with { $0._foreground = colors[0]; $0._palette = colors })
        }
    }
    public func foregroundStyle<S1: ShapeStyle, S2: ShapeStyle, S3: ShapeStyle>(_ primary: S1, _ secondary: S2, _ tertiary: S3) -> some View {
        _modify { ctx, c in
            let env = ctx.environment
            let colors = [_color(of: primary, env), _color(of: secondary, env), _color(of: tertiary, env)]
            return _resolve(c, ctx.child("e").with { $0._foreground = colors[0]; $0._palette = colors })
        }
    }
}
/// A symbol configuration and whether it supplies all colours without a foreground tint.
@MainActor func _symbolRendering(_ base: UIImage.SymbolConfiguration, _ mode: SymbolRenderingMode?, _ env: EnvironmentValues) -> (UIImage.SymbolConfiguration, Bool) {
    let fg = (env._ink).uiColor
    // Multiple foreground styles imply palette rendering unless an explicit mode wins.
    // An inner foreground colour can override a palette inherited from a container.
    let palette = env._palette.flatMap { !_isimGlassLook || $0.first == env._foreground ? $0 : nil }
    let effective = mode ?? (_isimGlassLook && palette != nil ? .palette : nil)
    switch effective?.id {
    // An explicit monochrome choice suppresses an automatic background layer.
    case 0: return (base.applying(UIImage.SymbolConfiguration.preferringMonochrome()), false)
    // UIKit uses the foreground tint when the symbol has no multicolor variant.
    case 1: return (base.applying(UIImage.SymbolConfiguration.preferringMulticolor()), false)
    case 2: return (base.applying(UIImage.SymbolConfiguration(hierarchicalColor: fg)), true)
    case 3:
        // palette: the foreground styles' colours (one style: its colour for every layer)
        let colors = palette?.map(\.uiColor) ?? [fg]
        return (base.applying(UIImage.SymbolConfiguration(paletteColors: colors)), true)
    default: return (base, false)
    }
}
let _unfilledSymbols: Set<String> = ["calendar", "gear", "magnifyingglass", "plus", "minus", "xmark", "checkmark", "ellipsis", "waveform",
                                     "list.bullet", "list.dash", "sidebar.left", "sidebar.right", "line.3.horizontal", "arrow.clockwise", "arrow.counterclockwise"]
/// The symbol name with the environment's variants ("heart" + .fill -> "heart.fill") when such a symbol exists.
@MainActor func _symbolName(_ name: String, _ env: EnvironmentValues) -> String {
    let v = env.symbolVariants.suffixes
    // symbols that SF Symbols has no filled drawing of stay as they are
    if v.isEmpty || (_isimGlassLook && v == ["fill"] && _unfilledSymbols.contains(name)) { return name }
    let full = ([name] + v.filter { !name.split(separator: ".").contains(Substring($0)) }).joined(separator: ".")
    return UIImage(systemName: full) != nil ? full : name
}
@MainActor func _symbolConfig(_ font: UIFont, _ env: EnvironmentValues) -> UIImage.SymbolConfiguration {
    var base = UIImage.SymbolConfiguration(font: font)
    if _isimGlassLook && env._inToolbar { base = UIImage.SymbolConfiguration(weight: .medium).applying(base) }      // iOS 26 bars draw heavier symbols
    switch env.imageScale {
    case .small: return base.applying(UIImage.SymbolConfiguration(scale: .small))
    case .large: return base.applying(UIImage.SymbolConfiguration(scale: .large))
    default: return base
    }
}

// MARK: - Dynamic type & other environment values

public enum DynamicTypeSize: Hashable, Comparable, CaseIterable, Sendable {
    case xSmall, small, medium, large, xLarge, xxLarge, xxxLarge, accessibility1, accessibility2, accessibility3, accessibility4, accessibility5
    public var isAccessibilitySize: Bool { self >= .accessibility1 }
}
public enum ColorSchemeContrast: Hashable, CaseIterable, Sendable { case standard, increased }
struct _DynamicTypeKey: EnvironmentKey { static var defaultValue: DynamicTypeSize { MainActor.assumeIsolated { _systemDynamicTypeSize() } } }
struct _CalendarKey: EnvironmentKey { static var defaultValue: Calendar { Calendar.current } }
struct _TimeZoneKey: EnvironmentKey { static var defaultValue: TimeZone { TimeZone.current } }
struct _ContrastKey: EnvironmentKey { static var defaultValue: ColorSchemeContrast { UIAccessibility.isDarkerSystemColorsEnabled ? .increased : .standard } }
extension EnvironmentValues {
    public var dynamicTypeSize: DynamicTypeSize {
        get { self[_DynamicTypeKey.self] }
        set {
            if _inToolbar { self[_ToolbarDefaults.self]?.textSize = nil }
            self[_DynamicTypeKey.self] = newValue
        }
    }
    public var calendar: Calendar { get { self[_CalendarKey.self] } set { self[_CalendarKey.self] = newValue } }
    public var timeZone: TimeZone { get { self[_TimeZoneKey.self] } set { self[_TimeZoneKey.self] = newValue } }
    public var colorSchemeContrast: ColorSchemeContrast { get { self[_ContrastKey.self] } set { self[_ContrastKey.self] = newValue } }
}
