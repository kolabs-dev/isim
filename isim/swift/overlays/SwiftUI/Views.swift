// isim SwiftUI: primitive views and value types.
import UIKit
import CoreText

// MARK: - Geometry types

public enum Axis: Int8, CaseIterable, Sendable {
    case horizontal, vertical
    public struct Set: OptionSet, Sendable {
        public let rawValue: Int8
        public init(rawValue: Int8) { self.rawValue = rawValue }
        public static let horizontal = Set(rawValue: 1), vertical = Set(rawValue: 2)
    }
}
public enum Edge: Int8, CaseIterable, Sendable {
    case top, leading, bottom, trailing
    public struct Set: OptionSet, Sendable {
        public let rawValue: Int8
        public init(rawValue: Int8) { self.rawValue = rawValue }
        public init(_ e: Edge) { self.rawValue = 1 << e.rawValue }
        public static let top = Set(.top), leading = Set(.leading), bottom = Set(.bottom), trailing = Set(.trailing)
        public static let all: Set = [.top, .leading, .bottom, .trailing]
        public static let horizontal: Set = [.leading, .trailing], vertical: Set = [.top, .bottom]
    }
}
public struct EdgeInsets: Equatable, Sendable {
    public var top, leading, bottom, trailing: CGFloat
    public init(top: CGFloat = 0, leading: CGFloat = 0, bottom: CGFloat = 0, trailing: CGFloat = 0) {
        self.top = top; self.leading = leading; self.bottom = bottom; self.trailing = trailing
    }
}
public struct HorizontalAlignment: Equatable, Sendable {
    let id: Int
    public static let leading = HorizontalAlignment(id: 0), center = HorizontalAlignment(id: 1), trailing = HorizontalAlignment(id: 2)
    public static let listRowSeparatorLeading = HorizontalAlignment(id: 3), listRowSeparatorTrailing = HorizontalAlignment(id: 4)
}
public struct VerticalAlignment: Equatable, Sendable {
    let id: Int
    public static let top = VerticalAlignment(id: 0), center = VerticalAlignment(id: 1), bottom = VerticalAlignment(id: 2)
    public static let firstTextBaseline = VerticalAlignment(id: 3), lastTextBaseline = VerticalAlignment(id: 4)
}
public struct Alignment: Equatable, Sendable {
    public var horizontal: HorizontalAlignment
    public var vertical: VerticalAlignment
    public init(horizontal: HorizontalAlignment, vertical: VerticalAlignment) { self.horizontal = horizontal; self.vertical = vertical }
    public static let center = Alignment(horizontal: .center, vertical: .center)
    public static let leading = Alignment(horizontal: .leading, vertical: .center)
    public static let trailing = Alignment(horizontal: .trailing, vertical: .center)
    public static let top = Alignment(horizontal: .center, vertical: .top)
    public static let bottom = Alignment(horizontal: .center, vertical: .bottom)
    public static let topLeading = Alignment(horizontal: .leading, vertical: .top)
    public static let topTrailing = Alignment(horizontal: .trailing, vertical: .top)
    public static let bottomLeading = Alignment(horizontal: .leading, vertical: .bottom)
    public static let bottomTrailing = Alignment(horizontal: .trailing, vertical: .bottom)
}
public enum TextAlignment: Hashable, CaseIterable, Sendable { case leading, center, trailing }

// MARK: - Color & styles

public protocol ShapeStyle {}

/// Like Apple's, Color is Sendable and not main-actor isolated (its View conformance is in an extension), so apps can
/// keep colours in nonisolated statics such as `static let accent = Color(...)`.
extension Color: View, _PrimitiveView {
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node { _ColorNode(path: ctx.path, color: self) }
}
public struct Color: ShapeStyle, Hashable, CustomStringConvertible, @unchecked Sendable {
    let provider: _ColorProvider
    final class _ColorProvider: Hashable {
        let make: () -> UIColor; let name: String
        init(_ name: String, _ make: @escaping () -> UIColor) { self.name = name; self.make = make }
        static func == (a: _ColorProvider, b: _ColorProvider) -> Bool { a === b || a.name == b.name }
        func hash(into h: inout Hasher) { h.combine(name) }
    }
    init(_ name: String, _ make: @escaping () -> UIColor) { provider = _ColorProvider(name, make) }
    public init(uiColor: UIColor) { provider = _ColorProvider("\(ObjectIdentifier(uiColor))") { uiColor } }
    /// (disfavored: `Color(.name)` picks the generated `ColorResource` over a generated `UIColor` of the same name)
    @_disfavoredOverload public init(_ uiColor: UIColor) { self.init(uiColor: uiColor) }
    public init(_ name: String, bundle: Bundle? = nil) {
        provider = _ColorProvider("named:" + name) { UIColor(named: name, in: bundle, compatibleWith: nil) ?? .systemPink }
    }
    /// An asset catalog color (Xcode's generated `ColorResource` symbols): its light, dark and high-contrast variants.
    public init(_ resource: ColorResource) {
        provider = _ColorProvider("resource:\(resource._isimBundle.bundlePath)/\(resource._isimName)") { UIColor(resource: resource) }
    }
    public init(red: Double, green: Double, blue: Double, opacity: Double = 1) {
        provider = _ColorProvider("rgb\(red),\(green),\(blue),\(opacity)") { UIColor(red: red, green: green, blue: blue, alpha: opacity) }
    }
    public init(white: Double, opacity: Double = 1) { provider = _ColorProvider("w\(white),\(opacity)") { UIColor(white: white, alpha: opacity) } }
    public enum RGBColorSpace: Hashable, Sendable { case sRGB, sRGBLinear, displayP3 }
    // Color and Resolved store extended sRGB. Keep negative channels when
    // encoding linear values, and share UIKit's P3 conversion without clipping.
    static func _encodeSRGB(_ v: Double) -> Double {
        if abs(v) <= 0.0031308 { return v * 12.92 }
        let x = 1.055 * Foundation.pow(abs(v), 1 / 2.4) - 0.055
        return v < 0 ? -x : x
    }
    static func _extendedSRGB(_ space: RGBColorSpace, _ red: Double, _ green: Double, _ blue: Double) -> (Double, Double, Double) {
        switch space {
        case .sRGB: return (red, green, blue)
        case .sRGBLinear: return (_encodeSRGB(red), _encodeSRGB(green), _encodeSRGB(blue))
        case .displayP3:
            let c = UIColor(displayP3Red: red, green: green, blue: blue, alpha: 1)
            var r: CGFloat = 0, g: CGFloat = 0, b: CGFloat = 0
            c.getRed(&r, green: &g, blue: &b, alpha: nil)
            return (Double(r), Double(g), Double(b))
        }
    }
    public init(_ space: RGBColorSpace, red: Double, green: Double, blue: Double, opacity: Double = 1) {
        let (r, g, b) = Self._extendedSRGB(space, red, green, blue)
        self.init(red: r, green: g, blue: b, opacity: opacity)
    }
    public init(_ space: RGBColorSpace, white: Double, opacity: Double = 1) {
        self.init(white: space == .sRGBLinear ? Self._encodeSRGB(white) : white, opacity: opacity)
    }
    public init(hue: Double, saturation: Double, brightness: Double, opacity: Double = 1) {
        provider = _ColorProvider("hsb\(hue),\(saturation),\(brightness),\(opacity)") { UIColor(hue: hue, saturation: saturation, brightness: brightness, alpha: opacity) }
    }
    public init(cgColor: CGColor) { self.init(uiColor: UIColor(cgColor: cgColor)) }
    public var uiColor: UIColor { provider.make() }
    public var description: String { provider.name }
    /// SwiftUI scales the existing alpha. A semantic colour can change both its RGB and alpha with the view's traits.
    public func opacity(_ o: Double) -> Color {
        Color("\(provider.name)@\(o)") {
            let base = self.uiColor
            return UIColor { traits in
                let resolved = base.resolvedColor(with: traits)
                var alpha: CGFloat = 1
                resolved.getRed(nil, green: nil, blue: nil, alpha: &alpha)
                return resolved.withAlphaComponent(alpha * o)
            }
        }
    }

    public static let red = Color("red") { .systemRed }
    public static let orange = Color("orange") { .systemOrange }
    public static let yellow = Color("yellow") { .systemYellow }
    public static let green = Color("green") { .systemGreen }
    public static let mint = Color("mint") { .systemMint }
    public static let teal = Color("teal") { .systemTeal }
    public static let cyan = Color("cyan") { .systemCyan }
    public static let blue = Color("blue") { .systemBlue }
    public static let indigo = Color("indigo") { .systemIndigo }
    public static let purple = Color("purple") { .systemPurple }
    public static let pink = Color("pink") { .systemPink }
    public static let brown = Color("brown") { .systemBrown }
    public static let white = Color("white") { .white }
    public static let gray = Color("gray") { .systemGray }
    public static let black = Color("black") { .black }
    public static let clear = Color("clear") { .clear }
    public static let primary = Color("primary") { .label }
    public static let secondary = Color("secondary") { .secondaryLabel }
    public static var accentColor: Color { Color("accent") { MainActor.assumeIsolated { _accentUIColor() } } }
}
extension UIColor {
    public convenience init(_ color: Color) {
        let base = color.uiColor
        self.init(dynamicProvider: { base.resolvedColor(with: $0) })
    }
}
@MainActor func _accentUIColor() -> UIColor {
    if let name = Bundle.main.object(forInfoDictionaryKey: "ISIMGlobalAccentColorName") as? String, let c = UIColor(named: name) { return c }
    if let c = UIColor(named: "AccentColor") { return c }
    return .systemBlue
}

public struct HierarchicalShapeStyle: ShapeStyle, Sendable {
    let level: Int
    public static let primary = HierarchicalShapeStyle(level: 0), secondary = HierarchicalShapeStyle(level: 1)
    public static let tertiary = HierarchicalShapeStyle(level: 2), quaternary = HierarchicalShapeStyle(level: 3)
    /// (its own name: `.secondary` as a style, unlike Color.secondary, follows the list row it is in)
    static let secondaryStyle = Color("secondary-style") { .secondaryLabel }
    var color: Color { [Color.primary, Self.secondaryStyle, Color("tertiary") { .tertiaryLabel }, Color("quaternary") { .quaternaryLabel }][level] }
}
public struct TintShapeStyle: ShapeStyle, Sendable { public init() {} }
extension Color {
    static let _primaryOnMaterial = Color("primary-on-material") { UIColor.label.withAlphaComponent(0.963) }
    static let _onBarGlass = Color("on-bar-glass") { _barInk }
}
extension _Context {
    /// for what is drawn over a background of `style`
    func _over(_ style: any ShapeStyle) -> _Context {
        guard let m = style as? Material else { return self }
        return with { $0.backgroundMaterial = m }
    }
}
/// A type-erased shape style.
public struct AnyShapeStyle: ShapeStyle {
    let base: any ShapeStyle
    public init<S: ShapeStyle>(_ style: S) { base = style }
}
extension ShapeStyle where Self == Color {
    public static var red: Color { Color.red }
    public static var orange: Color { Color.orange }
    public static var yellow: Color { Color.yellow }
    public static var green: Color { Color.green }
    public static var blue: Color { Color.blue }
    public static var purple: Color { Color.purple }
    public static var pink: Color { Color.pink }
    public static var gray: Color { Color.gray }
    public static var white: Color { Color.white }
    public static var black: Color { Color.black }
    public static var clear: Color { Color.clear }
    public static var accentColor: Color { Color.accentColor }
}
extension ShapeStyle where Self == HierarchicalShapeStyle {
    public static var primary: HierarchicalShapeStyle { HierarchicalShapeStyle.primary }
    public static var secondary: HierarchicalShapeStyle { HierarchicalShapeStyle.secondary }
    public static var tertiary: HierarchicalShapeStyle { HierarchicalShapeStyle.tertiary }
    public static var quaternary: HierarchicalShapeStyle { HierarchicalShapeStyle.quaternary }
}
extension ShapeStyle where Self == TintShapeStyle {
    public static var tint: TintShapeStyle { TintShapeStyle() }
}
@MainActor func _color(of style: any ShapeStyle, _ env: EnvironmentValues) -> Color {
    switch style {
    case let c as Color: return c
    case let h as HierarchicalShapeStyle:
        if h.level == 0 { return env._ink }
        return h.color
    case is TintShapeStyle: return env._tint ?? .accentColor
    case let a as AnyShapeStyle: return _color(of: a.base, env)
    case let f as _ColorFallback: return f._fallbackColor(env)
    case is ForegroundStyle: return env._ink
    default: return .primary
    }
}

// MARK: - Font

public struct Font: Hashable, Sendable {
    public enum TextStyle: CaseIterable, Sendable { case largeTitle, title, title2, title3, headline, subheadline, body, callout, footnote, caption, caption2 }
    public struct Weight: Hashable, Sendable {
        let value: CGFloat
        public static let ultraLight = Weight(value: -0.8), thin = Weight(value: -0.6), light = Weight(value: -0.4), regular = Weight(value: 0)
        public static let medium = Weight(value: 0.23), semibold = Weight(value: 0.3), bold = Weight(value: 0.4), heavy = Weight(value: 0.56), black = Weight(value: 0.62)
        /// What bold() asks for: a text style's emphasised weight, bold for other fonts.
        static let emphasized = Weight(value: 0.4001)
    }
    public enum Design: Hashable, Sendable { case `default`, serif, rounded, monospaced }
    var size: CGFloat
    var weight: Weight { didSet { if weight == .emphasized { weight = emphasizedWeight } } }
    /// Apple's type specifications: bold large titles and titles, semibold smaller styles.
    var emphasizedWeight: Weight {
        guard _isimGlassLook else { return .bold }
        switch textStyle { case nil, .largeTitle, .title, .title2: return .bold; default: return .semibold }
    }
    var design: Design = .default
    var isItalic = false
    var tabularDigits = false
    var lineLeading = Leading.standard
    var customName: String?
    var weightSet = false
    var textStyle: TextStyle?          /* text styles follow Dynamic Type (Settings > Accessibility > Larger Text) */
    var relativeStyle: TextStyle?      /* custom(_:size:relativeTo:): scales with Dynamic Type like that style */
    var widthValue: CGFloat?          /* nil keeps a platform font's own width */
    var platform: _PlatformFont?       /* Font(UIFont), Font(CTFont) */
    static func style(_ s: TextStyle) -> Font { var f = _style(s); f.textStyle = s; return f }
    static func _style(_ s: TextStyle) -> Font {
        switch s {
        case .largeTitle: return Font(size: 34, weight: .regular)
        case .title: return Font(size: 28, weight: .regular)
        case .title2: return Font(size: 22, weight: .regular)
        case .title3: return Font(size: 20, weight: .regular)
        case .headline: return Font(size: 17, weight: .semibold)
        case .subheadline: return Font(size: 15, weight: .regular)
        case .body: return Font(size: 17, weight: .regular)
        case .callout: return Font(size: 16, weight: .regular)
        case .footnote: return Font(size: 13, weight: .regular)
        case .caption: return Font(size: 12, weight: .regular)
        case .caption2: return Font(size: 11, weight: .regular)
        }
    }
    public static let largeTitle = style(.largeTitle), title = style(.title), title2 = style(.title2), title3 = style(.title3)
    public static let headline = style(.headline), subheadline = style(.subheadline), body = style(.body), callout = style(.callout)
    public static let footnote = style(.footnote), caption = style(.caption), caption2 = style(.caption2)
    public static func system(_ style: TextStyle, design: Design? = nil, weight: Weight? = nil) -> Font {
        var f = Font.style(style); if let d = design { f.design = d }; if let w = weight { f.weight = w }; return f
    }
    public static func system(size: CGFloat, weight: Weight? = nil, design: Design? = nil) -> Font {
        Font(size: size, weight: weight ?? .regular, design: design ?? .default)
    }
    public func bold() -> Font { var f = self; f.weight = .emphasized; f.weightSet = true; return f }
    public func weight(_ w: Weight) -> Font { var f = self; f.weight = w; f.weightSet = true; return f }
    /// A font by PostScript or family name (bundled with UIAppFonts or installed); falls back to the system font.
    public static func custom(_ name: String, size: CGFloat) -> Font { var f = Font(size: size, weight: .regular); f.customName = name; return f }
    public static func custom(_ name: String, size: CGFloat, relativeTo style: TextStyle) -> Font { var f = custom(name, size: size); f.relativeStyle = style; return f }
    public static func custom(_ name: String, fixedSize: CGFloat) -> Font { custom(name, size: fixedSize) }
    public func monospacedDigit() -> Font { var f = self; f.tabularDigits = true; return f }
    public func leading(_ l: Leading) -> Font { var f = self; f.lineLeading = l; return f }
    public enum Leading: Sendable { case standard, tight, loose }
    /// The width of the system face, adapted by UIKit on the bundled font.
    public func width(_ w: Width) -> Font { var f = self; f.widthValue = w.value; return f }
    public struct Width: Hashable, Sendable {
        public var value: CGFloat
        public init(_ value: CGFloat) { self.value = value }
        public static let compressed = Width(-0.3), condensed = Width(-0.2), standard = Width(0), expanded = Width(0.2)
    }
    public func italic() -> Font { var f = self; f.isItalic = true; return f }
    public func monospaced() -> Font { var f = self; f.design = .monospaced; return f }
    static let weightNames: [(CGFloat, String)] = [(-0.8, "Thin"), (-0.6, "ExtraLight"), (-0.4, "Light"), (0, "Regular"), (0.23, "Medium"),
                                                   (0.3, "SemiBold"), (0.4, "Bold"), (0.56, "ExtraBold"), (0.62, "Black")]
    var uiFont: UIFont { uiFont(nil) }
    /// The font at a Dynamic Type size (nil: the system's), as the dynamicTypeSize environment value asks for.
    func uiFont(_ dynamicType: DynamicTypeSize?) -> UIFont {
        let f = faceFont(dynamicType)
        guard _isimGlassLook, platform == nil, customName == nil else { return f }
        // design, italics and digit widths keep the font's size, weight and text style
        var d = f.fontDescriptor, changed = false
        if design == .serif || design == .rounded, let designed = d.withDesign(design == .serif ? .serif : .rounded) { d = designed; changed = true }
        if isItalic, let slanted = d.withSymbolicTraits(d.symbolicTraits.union(.traitItalic)) { d = slanted; changed = true }
        if lineLeading != .standard, let spaced = d.withSymbolicTraits(d.symbolicTraits.union(lineLeading == .tight ? .traitTightLeading : .traitLooseLeading)) {
            d = spaced; changed = true
        }
        if tabularDigits && design != .monospaced {
            d = d.addingAttributes([.featureSettings: [[UIFontDescriptor.FeatureKey.type: 6, UIFontDescriptor.FeatureKey.selector: 0]]]); changed = true
        }
        return changed ? UIFont(descriptor: d, size: f.pointSize) : f
    }
    private func faceFont(_ dynamicType: DynamicTypeSize?) -> UIFont {
        if let p = platform?.font {
            var descriptor = p.fontDescriptor
            var traits = descriptor.symbolicTraits
            if weightSet, weight.value >= Weight.semibold.value { traits.insert(.traitBold) }
            if isItalic { traits.insert(.traitItalic) }
            if design == .monospaced { traits.insert(.traitMonoSpace) }
            let applyWidth = widthValue != nil && design == .default && p.fontName.hasPrefix(".SFUI-")
            if traits == descriptor.symbolicTraits && !applyWidth { return p }
            if traits != descriptor.symbolicTraits { descriptor = descriptor.withSymbolicTraits(traits) ?? descriptor }
            if let widthValue, applyWidth {
                var values = descriptor.fontAttributes[.traits] as? [UIFontDescriptor.TraitKey: Any] ?? [:]
                values[.width] = widthValue
                descriptor = descriptor.addingAttributes([.traits: values])
            }
            return UIFont(descriptor: descriptor, size: p.pointSize)
        }
        let traits = dynamicType.map { UITraitCollection(preferredContentSizeCategory: $0._uiCategory) }
        let preferred = textStyle.map { UIFont.preferredFont(forTextStyle: $0.uikit, compatibleWith: traits) }
        let size = relativeStyle.map { UIFontMetrics(forTextStyle: $0.uikit).scaledValue(for: self.size, compatibleWith: traits).rounded() }
            ?? preferred?.pointSize ?? self.size
        if let name = customName {
            if weightSet, weight.value != 0, let wn = Font.weightNames.first(where: { $0.0 == weight.value })?.1 {
                let base = name.split(separator: "-").first.map(String.init) ?? name
                if let f = UIFont(name: "\(base)-\(wn)", size: size) { return f }
            }
            if let f = UIFont(name: name, size: size) { return f }
        }
        if design == .monospaced { return UIFont.monospacedSystemFont(ofSize: size, weight: UIFont.Weight(rawValue: weight.value)) }
        let width = design == .default ? (widthValue ?? 0) : 0
        if let preferred, let textStyle {
            // Keep the text style and its leading when changing either trait.
            var traits: [UIFontDescriptor.TraitKey: CGFloat] = [:]
            if weight != Font._style(textStyle).weight { traits[.weight] = weight.value }
            if width != 0 { traits[.width] = width }
            if traits.isEmpty { return preferred }
            return UIFont(descriptor: preferred.fontDescriptor.addingAttributes([.traits: traits]), size: size)
        }
        if width != 0 { return UIFont.systemFont(ofSize: size, weight: UIFont.Weight(rawValue: weight.value), width: UIFont.Width(rawValue: width)) }
        return UIFont.systemFont(ofSize: size, weight: UIFont.Weight(rawValue: weight.value))
    }
}
extension Font {
    /// A font from a UIKit font: its face and size, without Dynamic Type (as SwiftUI does).
    public init(_ font: UIFont) { self.init(size: font.pointSize, weight: .regular); platform = _PlatformFont(font) }
    /// A font from a Core Text font: the face with that PostScript name, at its size.
    public init(_ font: CTFont) {
        let name = CTFontCopyPostScriptName(font) as String, size = CTFontGetSize(font)
        self.init(UIFont(name: name, size: size) ?? .systemFont(ofSize: size))
    }
}
/// A UIKit font held by a Font (UIFont is immutable, so it is safe to share).
struct _PlatformFont: Hashable, @unchecked Sendable {
    let font: UIFont
    init(_ font: UIFont) { self.font = font }
}
extension Font.TextStyle {
    var uikit: UIFont.TextStyle {
        switch self {
        case .largeTitle: return .largeTitle
        case .title: return .title1
        case .title2: return .title2
        case .title3: return .title3
        case .headline: return .headline
        case .subheadline: return .subheadline
        case .body: return .body
        case .callout: return .callout
        case .footnote: return .footnote
        case .caption: return .caption1
        case .caption2: return .caption2
        }
    }
}

// MARK: - Localized strings

public struct LocalizedStringKey: Equatable, ExpressibleByStringInterpolation, Sendable {
    let key: String
    let arguments: [String]
    var texts: [Int: _KeyText] = [:]            // the arguments that are Text, with their own style
    public init(_ value: String) { key = value; arguments = [] }
    public init(stringLiteral value: String) { key = value; arguments = [] }
    public init(stringInterpolation: StringInterpolation) { key = stringInterpolation.key; arguments = stringInterpolation.arguments; texts = stringInterpolation.texts }
    public struct StringInterpolation: StringInterpolationProtocol {
        var key = "", arguments: [String] = [], texts: [Int: _KeyText] = [:]
        public init(literalCapacity: Int, interpolationCount: Int) {}
        public mutating func appendLiteral(_ s: String) { key += s.replacingOccurrences(of: "%", with: "%%") }
        public mutating func appendInterpolation(_ s: String) { key += "%@"; arguments.append(s) }
        public mutating func appendInterpolation<T: BinaryInteger>(_ v: T) { key += "%lld"; arguments.append(String(v)) }
        public mutating func appendInterpolation<T>(_ v: T) { key += "%@"; arguments.append(String(describing: v)) }
    }
    func resolved(_ bundle: Bundle? = nil, table: String? = nil) -> String {
        let format = (bundle ?? .main).localizedString(forKey: key, value: nil, table: table)
        return arguments.isEmpty ? format : _format(format, arguments)
    }
    /// The same with a mark, a private character and the argument's number, where a Text goes (_splitMarks).
    func marked(_ bundle: Bundle?, table: String?) -> String {
        let format = (bundle ?? .main).localizedString(forKey: key, value: nil, table: table)
        return _format(format, arguments.enumerated().map { texts[$0.offset] == nil ? $0.element : "\u{F8FE}\($0.offset)\u{F8FE}" })
    }
}
final class _KeyText: Equatable, @unchecked Sendable {
    let text: Text
    init(_ text: Text) { self.text = text }
    static func == (a: _KeyText, b: _KeyText) -> Bool { a.text == b.text }
}
/// A string with marks as its pieces: characters, or the number of the Text that goes there.
func _splitMarks(_ s: String) -> [(String, Int?)] {
    s.split(separator: "\u{F8FE}", omittingEmptySubsequences: false).enumerated().compactMap { i, part in
        i % 2 == 1 ? ("", Int(part)) : part.isEmpty ? nil : (String(part), nil)
    }
}
func _format(_ format: String, _ args: [String]) -> String {
    var out = "", argIndex = 0
    var i = format.startIndex
    while i < format.endIndex {
        let c = format[i]
        if c == "%", format.index(after: i) < format.endIndex {
            var j = format.index(after: i)
            if format[j] == "%" { out += "%"; i = format.index(after: j); continue }
            var digits = ""
            while j < format.endIndex, format[j].isNumber { digits.append(format[j]); j = format.index(after: j) }
            var position: Int? = nil
            if j < format.endIndex, format[j] == "$" { position = Int(digits).map { $0 - 1 }; j = format.index(after: j) }
            while j < format.endIndex, "lhqzt".contains(format[j]) { j = format.index(after: j) }
            if j < format.endIndex {
                let idx = position ?? argIndex
                if position == nil { argIndex += 1 }
                out += idx < args.count ? args[idx] : ""
                i = format.index(after: j); continue
            }
        }
        out.append(c); i = format.index(after: i)
    }
    return out
}

// MARK: - Text

public struct Text: View, Equatable, _PrimitiveView {
    enum Storage: Equatable { case verbatim(String), localized(LocalizedStringKey, Bundle?, String?), resource(LocalizedStringResource) }
    let storage: Storage
    var font: Font?
    var color: Color?
    var weight: Font.Weight?
    var italicFlag = false
    var _x = _TextExtras()          // concatenation, live text, decorations (Text+Formatting.swift)
    public init(verbatim content: String) { storage = .verbatim(content) }
    @_disfavoredOverload public init<S: StringProtocol>(_ content: S) { storage = .verbatim(String(content)) }
    public init(_ key: LocalizedStringKey, tableName: String? = nil, bundle: Bundle? = nil, comment: StaticString? = nil) { storage = .localized(key, bundle, tableName) }
    /// A localized string resource: its key in its table and bundle, resolved like String(localized:).
    public init(_ resource: LocalizedStringResource) { storage = .resource(resource) }
    public static func == (a: Text, b: Text) -> Bool {
        guard a.storage == b.storage, a.font == b.font, a.color == b.color, a._x.width == b._x.width else { return false }
        // Inline images have empty verbatim storage, including inside a LocalizedStringKey.
        let x = a._x.image, y = b._x.image
        return x?.source == y?.source && x?.variableValue == y?.variableValue && x?.a11y == y?.a11y
            && x?.isResizable == y?.isResizable && x?.renderingMode == y?.renderingMode
            && x?.interpolationMode == y?.interpolationMode && x?.symbolMode == y?.symbolMode
    }
    var string: String { _plain }
    public func font(_ f: Font?) -> Text { var t = self; t.font = f; return t }
    public func foregroundColor(_ c: Color?) -> Text { var t = self; t.color = c; return t }
    public func foregroundStyle<S: ShapeStyle>(_ s: S) -> Text {
        var t = self
        t.color = s as? Color ?? (s as? HierarchicalShapeStyle)?.color ?? (s as? _ColorFallback)?._fallbackColor(EnvironmentValues())
        var base: any ShapeStyle = s
        while let a = base as? AnyShapeStyle { base = a.base }
        t._x.paint = base is _PaintStyle ? AnyShapeStyle(s) : nil         // a gradient fills the glyphs (Text+Formatting.swift)
        return t
    }
    public func bold(_ active: Bool = true) -> Text { var t = self; if active { t.weight = .emphasized }; return t }
    public func fontWeight(_ w: Font.Weight?) -> Text { var t = self; t.weight = w; return t }
    public func italic(_ active: Bool = true) -> Text { var t = self; t.italicFlag = active; return t }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        if let tint = ctx.environment[_ListButtonTitleTint.self], ctx.environment._foreground == nil {
            return _makeTextNode(self, ctx.with { $0._foreground = tint })
        }
        return _makeTextNode(self, ctx)
    }
}

/// A label that breaks long words as SwiftUI's text does, with hyphens.
@MainActor func _textLabel() -> UILabel { let l = UILabel(); l.setValue(true, forKey: "_isimHyphenates"); return l }
@MainActor let _measureLabel = _textLabel()
@MainActor var _pixels: CGFloat { max(1, UIScreen.main.scale) }
/// A size that is a whole number of pixels, as SwiftUI has it: the number times a pixel. The last bit decides which way
/// a view goes that ends up on half a pixel (snapToPixels).
@MainActor func _wholePixels(_ v: CGFloat) -> CGFloat { let n = (v * _pixels).rounded(); return abs(n - v * _pixels) < 1e-6 ? n * (1 / _pixels) : v }
/// How many lines fit in `height`, at least one. Leading goes between lines only.
func _linesFitting(_ height: CGFloat, _ line: CGFloat, _ leading: CGFloat) -> CGFloat {
    guard line + leading > 0, height > line else { return 1 }
    return 1 + floor((height - line + 0.01) / (line + leading))
}
/// A single line too narrow for its ellipsis clips the start of the string instead.
@MainActor func _tailMode(_ width: CGFloat, _ font: UIFont) -> NSLineBreakMode {
    guard width < font.pointSize else { return .byTruncatingTail }
    let dots = ("\u{2026}" as NSString).size(withAttributes: [.font: font]).width
    return width < dots ? .byClipping : .byTruncatingTail
}
final class _TextNode: _Node {
    override func textHeight(fitting height: CGFloat) -> CGFloat? {
        guard _isimGlassLook, minimumScale == 1 else { return max(font.lineHeight, height) }
        let lines = _linesFitting(height, font.lineHeight, font.leading)
        return _wholePixels(lines * font.lineHeight + (lines - 1) * font.leading)
    }
    var vibrancy: [Double]?
    let text: String, font: UIFont, color: UIColor, minLines: Int?, maxLines: Int?, alignment: TextAlignment
    var truncation = Text.TruncationMode.tail, minimumScale: CGFloat = 1, tightening = false
    var contentTransition: ContentTransition?
    init(path: String, text: String, font: UIFont, color: UIColor, minLines: Int?, maxLines: Int?, alignment: TextAlignment) {
        self.text = text; self.font = font; self.color = color; self.minLines = minLines; self.maxLines = maxLines; self.alignment = alignment
        super.init(path: path, children: [])
    }
    // Measure a single line at its fitted size. A constrained label at the
    // original size would report the width of an already truncated string.
    private struct Line {
        let proposal: CGFloat, font: UIFont, text: _FittedText, size: CGSize
    }
    private var lastLine: Line?
    private func fittedLine(_ width: CGFloat) -> Line? {
        guard maxLines == 1, minimumScale < 1 || truncation != .tail, _isimGlassLook,
              width > 0, width < 1e6, !text.isEmpty else { return nil }
        // Placement and baseline queries use either the proposal or the resulting
        // width. A different proposal must start with the original font and text.
        if let line = lastLine, width == line.proposal || abs(width - line.size.width) < 1e-6 { return line }
        let l = _measureLabel
        l.text = text; l.numberOfLines = 1
        func measure(_ f: UIFont) -> CGSize {
            l.font = f
            return l.sizeThatFits(CGSize(width: 0, height: 1e6))
        }
        let room = width + 0.01      // tolerate roundoff in a stack's proposal
        var f = font, shown = _FittedText(string: text), size = measure(font)
        let units = font.pointSize * 4
        if minimumScale < 1, size.width > room, units.isFinite, units >= 1 {
            // SwiftUI fits a fraction of the requested size. Search whole
            // percentages, then measure the actual quarter-point face at each
            // step. Optical sizing makes the advance non-proportional. Keep
            // the exact minimum even when it falls between representable steps.
            let factor = minimumScale > 0 ? minimumScale : 0.5
            let minimum = max(1, units * factor)
            var lo = Int(floor(100 * factor)), hi = 100
            var best = minimum
            while hi - lo > 1 {
                let mid = (lo + hi) / 2
                let trial = min(units, max(minimum, (units * (CGFloat(mid) / 100)).rounded()))
                if measure(font.withSize(trial / 4)).width <= room {
                    lo = mid
                    best = trial
                } else { hi = mid }
            }
            f = font.withSize(best / 4)
            size = measure(f)
        }
        if size.width > room {
            if truncation != .tail, _tailMode(width, f) != .byClipping {
                shown = _truncate(text, font: f, width: width, mode: truncation)
                shown.apply(to: l)
            }
            size = l.sizeThatFits(CGSize(width: width, height: 1e6))
        }
        let line = Line(proposal: width, font: f, text: shown, size: size)
        lastLine = line
        return line
    }
    func fontForBaseline(_ width: CGFloat) -> UIFont { fittedLine(width)?.font ?? font }
    override func sizeThatFits(_ p: _Proposal) -> CGSize {
        let w = p.width ?? 1e6
        if let line = fittedLine(w) {
            return CGSize(width: _wholePixels(line.size.width), height: _wholePixels(line.size.height))
        }
        let l = _measureLabel
        l.text = text; l.font = font; l.numberOfLines = maxLines ?? 0
        var s = l.sizeThatFits(CGSize(width: w >= 1e6 ? 0 : max(1, w), height: 1e6))
        if w < 1e6 && !(maxLines == 1 && w >= 1 && _isimGlassLook) {
            let natural = l.sizeThatFits(CGSize(width: 0, height: 1e6))
            // fits unwrapped: its ideal size (a stack offered its ideal width fits exactly; Auto Layout's arithmetic can
            // offer a hair less, 142.99999999999997 for 143)
            if natural.width <= w + 0.01 { s = natural }
            else {
                // the label is drawn at its own (measured) width: make that width wrap exactly like the measurement
                s.width = min(w, _isimGlassLook ? s.width : ceil(s.width) + 1)
                let again = l.sizeThatFits(CGSize(width: s.width, height: 1e6))
                s.height = max(s.height, again.height)
            }
        }
        if let mn = minLines { s.height = max(s.height, _isimGlassLook ? ((CGFloat(mn) * font.lineHeight + CGFloat(mn - 1) * font.leading) * _pixels - 0.02).rounded(.up) / _pixels : CGFloat(mn) * ceil(font.lineHeight)) }
        return _isimGlassLook ? CGSize(width: _wholePixels(s.width), height: _wholePixels(s.height)) : CGSize(width: ceil(s.width), height: ceil(s.height))
    }
    override func mountView(_ g: _Graph) -> UIView {
        let l = g.view(viewKey) { _textLabel() }
        let line = fittedLine(frame.width)
        let font = line?.font ?? self.font
        let display: _FittedText
        if let line { display = line.text }
        else if maxLines == 1, truncation != .tail { display = _truncate(text, font: font, width: frame.width, mode: truncation) }
        else { display = _FittedText(string: text) }
        let shown = display.string
        if let t = contentTransition, let old = l.text, old != shown {        // .contentTransition (Extended.swift)
            let down = t.countsDown || (Double(old.filter { $0.isNumber || $0 == "." || $0 == "-" }).flatMap { o in Double(shown.filter { $0.isNumber || $0 == "." || $0 == "-" }).map { $0 < o } } ?? false)
            _playContentTransition(l, t, down: down)
        }
        display.apply(to: l)
        l.font = font; l.textColor = color; l.numberOfLines = maxLines ?? 0
        _setVFX(l, vibrancy)
        if _isimGlassLook { l.accessibilityLabel = shown == text ? nil : text }
        l.adjustsFontSizeToFitWidth = line == nil && minimumScale < 1; l.minimumScaleFactor = minimumScale
        l.allowsDefaultTighteningForTruncation = tightening          // allowsTightening
        l.lineBreakMode = maxLines == 1 && (truncation == .tail || line != nil) ? _tailMode(frame.width, font) : .byTruncatingTail
        l.clipsToBounds = frame.width <= 0                           // squeezed out by a higher priority: UILabel would draw it all
        l.textAlignment = alignment == .center ? .center : (alignment == .trailing) != isRTL ? .right : .left
        return l
    }
}

// MARK: - Image

public struct Image: View, _PrimitiveView {
    enum Source: Equatable { case system(String), named(String, Bundle?), ui(UIImage) }
    let source: Source
    var variableValue: Double?                       /* Image(systemName:variableValue:) */
    var a11y: _ImageAccessibility = .unset            /* Image(_:bundle:label:), Image(decorative:bundle:) */
    var isResizable = false
    var renderingMode: TemplateRenderingMode?
    var interpolationMode: Interpolation?
    var symbolMode: SymbolRenderingMode?             // Image.symbolRenderingMode(_:) (Text+Formatting.swift)
    public enum TemplateRenderingMode: Sendable { case template, original }
    public enum Scale: Sendable { case small, medium, large }
    public init(systemName: String) { source = .system(systemName) }
    public init(_ name: String, bundle: Bundle? = nil) { source = .named(name, bundle) }
    nonisolated public init(uiImage: UIImage) { source = .ui(uiImage) }
    /// A symbol whose variable layers show `variableValue` (0 ... 1): isim lights the levels of wifi, cellularbars
    /// and speaker.wave.* (adapted); other symbols draw as without a value, as on iOS.
    public init(systemName: String, variableValue: Double?) { source = .system(systemName); self.variableValue = variableValue }
    /// An image that accessibility ignores (no label, not an element).
    public init(decorative name: String, bundle: Bundle? = nil) { source = .named(name, bundle); a11y = .decorative }
    /// An asset catalog image (Xcode's generated `ImageResource` symbols).
    public init(_ resource: ImageResource) { source = .named(resource._isimName, resource._isimBundle) }
    /// An image with that accessibility label.
    public init(_ name: String, bundle: Bundle? = nil, label: Text) { source = .named(name, bundle); a11y = .label(label.string) }
    public init(_ name: String, variableValue: Double?, bundle: Bundle? = nil) { source = .named(name, bundle); self.variableValue = variableValue }
    public init(_ name: String, variableValue: Double?, bundle: Bundle? = nil, label: Text) {
        source = .named(name, bundle); self.variableValue = variableValue; a11y = .label(label.string)
    }
    public init(decorative name: String, variableValue: Double?, bundle: Bundle? = nil) {
        source = .named(name, bundle); self.variableValue = variableValue; a11y = .decorative
    }
    /// A Core Graphics image: `scale` pixels per point, drawn turned / mirrored by `orientation`.
    public init(_ cgImage: CGImage, scale: CGFloat, orientation: Orientation = .up, label: Text) {
        source = .ui(UIImage(cgImage: cgImage, scale: scale, orientation: orientation.uikit)); a11y = .label(label.string)
    }
    public init(decorative cgImage: CGImage, scale: CGFloat, orientation: Orientation = .up) {
        source = .ui(UIImage(cgImage: cgImage, scale: scale, orientation: orientation.uikit)); a11y = .decorative
    }
    public enum Orientation: UInt8, CaseIterable, Hashable, Sendable {
        case up, upMirrored, down, downMirrored, left, leftMirrored, right, rightMirrored
        var uikit: UIImage.Orientation {
            switch self {
            case .up: return .up
            case .upMirrored: return .upMirrored
            case .down: return .down
            case .downMirrored: return .downMirrored
            case .left: return .left
            case .leftMirrored: return .leftMirrored
            case .right: return .right
            case .rightMirrored: return .rightMirrored
            }
        }
    }
    public func resizable() -> Image { var i = self; i.isResizable = true; return i }
    public func renderingMode(_ m: TemplateRenderingMode?) -> Image { var i = self; i.renderingMode = m; return i }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        var style = ctx.environment.font ?? .body
        if let w = ctx.environment._textStyle.weight { style = style.weight(w) }        // fontWeight and bold reach symbols too
        let font = style.uiFont(ctx.environment.dynamicTypeSize)
        var img: UIImage?
        var template = false
        switch source {
        case .system(let n):
            // UIKit's layer colours take precedence over the foreground tint when available.
            let (cfg, coloured) = _symbolRendering(_symbolConfig(font, ctx.environment), symbolMode ?? ctx.environment.symbolRenderingMode, ctx.environment)
            if let v = variableValue { img = UIImage(systemName: _symbolName(n, ctx.environment), variableValue: v, configuration: cfg) }
            else { img = UIImage(systemName: _symbolName(n, ctx.environment), withConfiguration: cfg) }
            template = !coloured
        case .named(let n, let b): img = UIImage(named: n, in: b, with: nil)
        case .ui(let u): img = u
        }
        if renderingMode == .template { template = true } else if renderingMode == .original { template = false }
        let color = (ctx.environment._ink).uiColor
        let node = _ImageNode(path: ctx.path, image: img, tint: template ? color : nil, resizable: isResizable)
        node.inList = ctx.environment._inList
        node.hasExplicitForeground = _isimGlassLook && template && ctx.environment._hasExplicitForeground
        node.vibrancy = _secondaryVibrancy(node.tint, ctx.environment)
        node.nearest = interpolationMode == Interpolation.none
        node.contentTransition = ctx.environment._contentTransition
        if case .system(let n) = source { node.symbolName = n; node.symbolFont = font; node.symbolScale = ctx.environment.imageScale }
        switch a11y {
        case .unset: break
        case .decorative: node.accessibilityApply.append { v in v.isAccessibilityElement = false; v.accessibilityLabel = nil; v.accessibilityElementsHidden = true }
        case .label(let l): node.accessibilityApply.append { v in v.isAccessibilityElement = true; v.accessibilityLabel = l; v.accessibilityTraits.insert(.image) }
        }
        if ctx.environment._redactsContent { return _RedactedTextNode(path: ctx.path + "/redacted", child: node) }   // a grey box (Styles.swift)
        return node
    }
}
enum _ImageAccessibility: Equatable { case unset, decorative, label(String) }
/// An image view that remembers its SF Symbol (content transitions, symbol effects).
final class _SUIImageView: UIImageView {
    var symbolName: String?
    // UIImageView uses this selector to snap SwiftUI image origins to pixels.
    @objc func _isimRoomBelow() -> CGFloat { 0 }
}
// Use the layout box for hit testing. A passthrough container would also
// offer gestures the scaled image's transparent font bearings outside it.
private final class _SUISymbolBox: UIView {}
final class _ImageNode: _Node {
    let image: UIImage?, resizable: Bool
    var tint: UIColor?
    var nearest = false, hasExplicitForeground = false
    var contentTransition: ContentTransition?
    var symbolName: String?, symbolFont: UIFont?, symbolScale = Image.Scale.medium
    var inList = false
    var labelAscent: CGFloat?
    var vibrancy: [Double]?
    init(path: String, image: UIImage?, tint: UIColor?, resizable: Bool) {
        self.image = image; self.tint = tint; self.resizable = resizable; super.init(path: path, children: [])
    }
    // Adapted: resizable symbols scale the artwork. A fixed symbol retains the font bearings.
    // Use the same whole-pixel margins as host_symbols.inc for measured glyphs. A
    // square box uses equal margins, other symbols generally have 1/8 em side bearings.
    private var artworkSize: CGSize? {
        guard resizable, _isimGlassLook, let image, image.isSymbolImage else { return nil }
        let s = image.size
        guard s.width > 0, s.height > 0 else { return nil }
        guard let font = symbolFont, image._isim_hasSymbolMetrics else { return s }
        let y = symbolMargin(font) / _pixels
        let sideRate: CGFloat = symbolScale == .small ? 3.0 / 32 : symbolScale == .large ? 0.16 : 0.125
        let x = s.width == s.height ? y : (sideRate * font.pointSize * _pixels).rounded(.toNearestOrEven) / _pixels
        guard s.width > 2 * x, s.height > 2 * y else { return s }
        return CGSize(width: s.width - 2 * x, height: s.height - 2 * y)
    }
    // A fixed symbol aligns on its text advance. UIKit's image includes
    // the columns beyond that advance for a badge or other overhang.
    private lazy var symbolAdvance: CGFloat = {
        guard let image else { return 0 }
        let edges = image.alignmentRectInsets
        return max(0, image.size.width - edges.left - edges.right)
    }()
    private func symbolMargin(_ font: UIFont) -> CGFloat {
        let rate: CGFloat = symbolScale == .small ? 0.0684 : symbolScale == .large ? 0.11 : 0.087
        return (rate * font.pointSize * _pixels).rounded()
    }
    override func sizeThatFits(_ p: _Proposal) -> CGSize {
        let s = artworkSize ?? image?.size ?? .zero
        if resizable { return CGSize(width: p.width ?? s.width, height: p.height ?? s.height) }
        if _isimGlassLook, let font = symbolFont {
            // Fixed symbols generally keep UIKit's rounded box. A list measures
            // its row content by summing the ink and two bearings in points and
            // rounding up to the pixel grid. The order matters at fractional scales.
            var height = _wholePixels(s.height)
            if inList {
                let margin = symbolMargin(font), pixel = 1 / _pixels
                let ink = (s.height * _pixels).rounded() - 2 * margin
                if ink > 0 { height = ((margin * pixel + ink * pixel + margin * pixel) / pixel).rounded(.up) * pixel }
            }
            return CGSize(width: _wholePixels(symbolAdvance), height: height)
        }
        return s
    }
    func baseline(in size: CGSize) -> CGFloat? {
        guard let image else { return nil }
        if let font = symbolFont, !_isimGlassLook || !image._isim_hasSymbolMetrics {
            return (size.height + font.capHeight) / 2
        }
        guard let offset = image.baselineOffsetFromBottom else { return nil }
        let height = artworkSize?.height ?? image.size.height
        let scale = resizable && height > 0 ? size.height / height : 1
        let guide = size.height / 2 + (image.size.height / 2 - offset) * scale
        // A Label icon whose first line coincides with the title's uses the actual
        // ascent of that line until placement. A raised or lowered symbol carries
        // its own pixel baseline and must keep that offset, including at larger sizes.
        if !resizable, let ascent = labelAscent, (guide * _pixels).rounded() == (ascent * _pixels).rounded() {
            return ascent
        }
        return guide
    }
    override func mountView(_ g: _Graph) -> UIView {
        let v: _SUIImageView, outer: UIView
        if let ink = artworkSize, let image {
            // UIImageView preserves a symbol's aspect even with scaleToFill.
            // Scale its natural drawing inside the SwiftUI layout box instead.
            // The aspect modifier, when present, has already chosen that box.
            let box = g.view(viewKey) { _SUISymbolBox() }
            v = g.view(viewKey + "/symbol") { _SUIImageView() }
            if v.superview !== box { box.addSubview(v) }
            outer = box
            // Graph sets the box's direction. The inner image view resolves
            // directional artwork itself and otherwise uses the app direction.
            v._setDirection(rtl: isRTL)
            v.isHidden = frame.width <= 0 || frame.height <= 0
            if !v.isHidden {
                v.bounds = CGRect(origin: .zero, size: image.size)
                v.center = CGPoint(x: frame.width / 2, y: frame.height / 2)
                v.transform = CGAffineTransform(scaleX: frame.width / ink.width, y: frame.height / ink.height)
            }
        } else {
            v = g.view(viewKey) { _SUIImageView() }
            outer = v
        }
        if let t = contentTransition, v.image != nil, symbolName != nil, symbolName != v.symbolName { _playContentTransition(outer, t.id == 3 ? .symbolEffect : t, down: false) }
        v.symbolName = symbolName
        v.image = tint != nil ? image?.withRenderingMode(.alwaysTemplate) : image?.withRenderingMode(.alwaysOriginal)
        // The sheet already darkens the whole presenter. Only control tints should
        // turn gray as well. Reset the mode on reuse when the foreground changes.
        v.tintAdjustmentMode = hasExplicitForeground ? .normal : .automatic
        if let t = tint { v.tintColor = t }
        _setVFX(v, vibrancy)
        v.contentMode = resizable && outer === v ? .scaleToFill : .center
        v.layer.magnificationFilter = nearest ? .nearest : .linear
        return outer
    }
}

// MARK: - Stacks, Spacer, Divider

public struct VStack<Content: View>: View, _PrimitiveView {
    let alignment: HorizontalAlignment, spacing: CGFloat?, content: Content
    public init(alignment: HorizontalAlignment = .center, spacing: CGFloat? = nil, @ViewBuilder content: () -> Content) {
        self.alignment = alignment; self.spacing = spacing; self.content = content()
    }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        _StackNode(path: ctx.path, axis: .vertical, spacing: spacing, alignment: Alignment(horizontal: alignment, vertical: .center), children: [_resolve(content, ctx.child("c"))])
    }
}
public struct HStack<Content: View>: View, _PrimitiveView {
    let alignment: VerticalAlignment, spacing: CGFloat?, content: Content
    public init(alignment: VerticalAlignment = .center, spacing: CGFloat? = nil, @ViewBuilder content: () -> Content) {
        self.alignment = alignment; self.spacing = spacing; self.content = content()
    }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        _StackNode(path: ctx.path, axis: .horizontal, spacing: spacing, alignment: Alignment(horizontal: .center, vertical: alignment), children: [_resolve(content, ctx.child("c"))])
    }
}
public struct ZStack<Content: View>: View, _PrimitiveView {
    let alignment: Alignment, content: Content
    public init(alignment: Alignment = .center, @ViewBuilder content: () -> Content) { self.alignment = alignment; self.content = content() }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node { _ZStackNode(path: ctx.path, alignment: alignment, children: [_resolve(content, ctx.child("c"))]) }
}
public struct Spacer: View, _PrimitiveView {
    let minLength: CGFloat?
    public init(minLength: CGFloat? = nil) { self.minLength = minLength }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node { _SpacerNode(path: ctx.path, minLength: minLength) }
}
public struct Divider: View, _PrimitiveView {
    public init() {}
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        let node = _DividerNode(path: ctx.path, children: [])
        node.vibrancy = _materialVibrancy(ctx.environment, divider: true)
        return node
    }
}

// MARK: - Label

/// From one line of body text to the next at a text size.
@MainActor func _bodyLine(_ size: DynamicTypeSize) -> CGFloat {
    let f = Font.body.uiFont(size)
    return ((f.lineHeight + f.leading) * _pixels).rounded() / _pixels
}
public struct Label<Title: View, Icon: View>: View, _PrimitiveView {
    let title: Title, icon: Icon
    public init(@ViewBuilder title: () -> Title, @ViewBuilder icon: () -> Icon) { self.title = title(); self.icon = icon() }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        // in lists the icon is tinted and sits in a fixed-width column (UIKit list cell layout)
        if let styled = _styledLabel(title, icon, ctx) { return styled }        // .labelStyle (Styles.swift)
        let inList = ctx.environment._inList
        if ctx.environment._verticalLabel {          // ContentUnavailableView: big icon above a bold title
            let icon = _resolve(icon, ctx.child("icon").with { $0._verticalLabel = false; $0.font = .system(size: 48); $0._foreground = $0._foreground ?? .secondary })
            let title = _resolve(title, ctx.child("title").with { $0._verticalLabel = false; $0.font = .title2.bold() })
            return _StackNode(path: ctx.path, axis: .vertical, spacing: 12, alignment: .center, children: [icon, title])
        }
        let iconCtx = inList ? ctx.child("icon").with { if _isimGlassLook { $0.imageScale = .large }; if $0._foreground == nil { $0._foreground = $0._tint ?? .accentColor } } : ctx.child("icon")
        let iconNode = _resolve(icon, iconCtx)
        let titleNode = _resolve(title, ctx.child("title").with { $0._buttonText = false })
        let column: _Node
        if inList {
            let f = _FrameNode(path: ctx.path + "/iconframe", child: iconNode)
            f.width = _isimGlassLook ? (24 * _bodyLine(ctx.environment.dynamicTypeSize) / _bodyLine(.large) * _pixels).rounded() * (1 / _pixels) : 28    // iOS 26: grows with the text
            // iOS 26: a symbol stands in a line of text; it may be taller, but does not stretch the row
            if _isimGlassLook, let s = iconNode as? _ImageNode, s.symbolName != nil, let font = s.symbolFont { f.height = font.lineHeight; f.symbolColumn = true }
            column = f
        } else {
            if _isimGlassLook, let text = titleNode as? _TextNode, text.minimumScale == 1 {
                (iconNode as? _ImageNode)?.labelAscent = text.font.ascender
            }
            column = iconNode
        }
        let spacing = ctx.environment._labelIconSpacing ?? (inList ? (_isimGlassLook ? 16 : 14) : 8)            // labelIconToTitleSpacing (iOS 26)
        // iOS 26: outside lists, the icon's baseline is the title's
        let line = _isimGlassLook && !inList ? Alignment(horizontal: .center, vertical: .firstTextBaseline) : .center
        return _StackNode(path: ctx.path, axis: .horizontal, spacing: spacing, alignment: line, children: [column, titleNode])
    }
}
extension Label where Title == Text, Icon == Image {
    public init(_ titleKey: LocalizedStringKey, systemImage name: String) { self.init(title: { Text(titleKey) }, icon: { Image(systemName: name) }) }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, systemImage name: String) { self.init(title: { Text(title) }, icon: { Image(systemName: name) }) }
    public init(_ titleKey: LocalizedStringKey, image name: String) { self.init(title: { Text(titleKey) }, icon: { Image(name) }) }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, image name: String) { self.init(title: { Text(title) }, icon: { Image(name) }) }
}

// MARK: - Button & Link

public struct ButtonRole: Equatable, Sendable {
    let id: Int
    public static let destructive = ButtonRole(id: 1), cancel = ButtonRole(id: 2)
}

// In a modern list the automatic action tints its title, not every view
// in its label. A standalone template inherits the row foreground, while
// Label supplies its own icon tint and .foregroundStyle(.tint) still works.
private struct _ListButtonTitleTint: EnvironmentKey { static var defaultValue: Color? { nil } }

public struct Button<Label: View>: View, _PrimitiveView {
    let label: Label, action: () -> Void, role: ButtonRole?
    public init(action: @escaping () -> Void, @ViewBuilder label: () -> Label) { self.action = action; self.label = label(); self.role = nil }
    public init(role: ButtonRole?, action: @escaping () -> Void, @ViewBuilder label: () -> Label) { self.action = action; self.label = label(); self.role = role }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        _registerShortcut(ctx, action)
        if let p = _primitiveButton(label, role: role, action: action, ctx) {
            if ctx.environment._buttonRepeat == 1 { _firstButton(p)?.repeats = true }
            return p
        }
        let env = ctx.environment
        let tint: Color = role == .destructive ? .red : (env._tint ?? env._plainAccent)
        // In a List only the automatic style promotes the button to a row action.
        // An explicit style still draws its own label and handles its own presses.
        if let style = env._buttonStyle {
            // custom ButtonStyle: the style draws the label; the pressed state lives in the graph
            let key = ctx.path + "#pressed"
            let g = ctx.graph
            let st = (g.storage[key] as? _StateStorage<Bool>) ?? { let x = _StateStorage(false); g.storage[key] = x; return x }()
            g.usedKeys.insert(key)
            // the label resolves where the style places it (so the style's foreground/font apply to it)
            let lbl = label
            let body = style.make(ButtonStyleConfiguration(role: role, label: .init(make: { c in _resolve(lbl, c.with { $0._buttonStyle = nil }) }), isPressed: st.value))
            let styleCtx = ctx.child("style").with {
                $0._buttonStyle = nil
                $0._buttonText = style.centers
                if style.tintsLabel && $0._foreground == nil { $0._foreground = tint }
            }
            let bnode = _ButtonNode(path: ctx.path, child: _resolve(body, styleCtx), action: action, inList: false, enabled: env.isEnabled)
            bnode.role = role
            if env._inList { bnode.rowAction = nil }
            bnode.contentOnly = style.contentOnly
            bnode.repeats = env._buttonRepeat == 1
            bnode.onPressed = { [weak g] p in if st.value != p { st.value = p; g?.invalidate() } }
            return bnode
        }
        let labelCtx = ctx.child("label").with {
            $0._buttonText = !$0._inList
            if _isimGlassLook && $0._inList && !$0._inToolbar && role != .destructive {
                $0[_ListButtonTitleTint.self] = tint
            } else {
                $0._foreground = $0._foreground ?? tint
            }
        }
        let node = _resolve(label, labelCtx)
        let b = _ButtonNode(path: ctx.path, child: node, action: action, inList: env._inList, enabled: env.isEnabled)
        b.role = role
        b.inToolbar = env._inToolbar
        // A disabled automatic template button uses a semantic neutral tint.
        // Let the tint supply its own alpha, including at increased contrast.
        // Preserve custom label paint, original images and toolbar styles.
        if _isimGlassLook && !env.isEnabled && !env._inToolbar && env._foreground == nil,
           let icon = node as? _ImageNode, icon.tint != nil, !icon.hasExplicitForeground {
            icon.tint = .tertiaryLabel
            b.usesDisabledTint = true
        }
        b.repeats = env._buttonRepeat == 1
        return b
    }
}
extension Button where Label == Text {
    public init(_ titleKey: LocalizedStringKey, action: @escaping () -> Void) { self.init(action: action) { Text(titleKey) } }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, action: @escaping () -> Void) { self.init(action: action) { Text(title) } }
    public init(_ titleKey: LocalizedStringKey, role: ButtonRole?, action: @escaping () -> Void) { self.init(role: role, action: action) { Text(titleKey) } }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, role: ButtonRole?, action: @escaping () -> Void) { self.init(role: role, action: action) { Text(title) } }
}
extension Button where Label == SwiftUI.Label<Text, Image> {
    public init(_ titleKey: LocalizedStringKey, systemImage: String, action: @escaping () -> Void) {
        self.init(action: action) { SwiftUI.Label(titleKey, systemImage: systemImage) }
    }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, systemImage: String, action: @escaping () -> Void) {
        self.init(action: action) { SwiftUI.Label(title, systemImage: systemImage) }
    }
    public init(_ titleKey: LocalizedStringKey, systemImage: String, role: ButtonRole?, action: @escaping () -> Void) {
        self.init(role: role, action: action) { SwiftUI.Label(titleKey, systemImage: systemImage) }
    }
}

final class _ButtonNode: _WrapperNode {
    let action: () -> Void, inList: Bool, enabled: Bool
    var role: ButtonRole?
    /// buttonRepeatBehavior(.enabled): the action repeats while the button is held
    var repeats = false
    var onPressed: ((Bool) -> Void)?
    var accessibilityButton = true
    var inToolbar = false
    var toolbarButton = false
    var usesDisabledTint = false
    var contentOnly = false
    init(path: String, child: _Node, action: @escaping () -> Void, inList: Bool, enabled: Bool) {
        self.action = action; self.inList = inList; self.enabled = enabled
        super.init(path: path, child: child)
        rowAction = enabled ? action : nil
    }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { child.sizeThatFits(p) }
    override func place(_ rect: CGRect) { frame = rect; child.place(CGRect(origin: .zero, size: rect.size)) }
    override func mountView(_ g: _Graph) -> UIView {
        if toolbarButton, accessibilityButton, !repeats, !contentOnly, onPressed == nil {
            let button = g.view(viewKey) { _SUIToolbarButton(frame: .zero) }
            button.action = action
            button.isEnabled = enabled
            button.alpha = enabled ? 1 : 0.4
            button.accessibilityLabel = accessibilityLabel ?? _accessibilityTexts(child).joined(separator: ", ")
            return button
        }
        // a button that is a whole list row is handled by the row (full-width highlight); nested ones are controls
        let c = g.view(viewKey) { _SUIControl(frame: .zero) }
        c.action = action
        c.repeats = repeats
        c.contentOnly = contentOnly
        c.isEnabled = enabled
        c.onPressed = onPressed
        // Wrapped toolbar labels use this control, not the standalone symbol button.
        if inToolbar && onPressed == nil {
            c.onPressed = { [weak c] pressed in c?.layer.opacity = pressed ? 0.25 : 1 }
        }
        c.alpha = enabled || onPressed != nil || usesDisabledTint ? 1 : 0.4
        // VoiceOver reads the button's text, as SwiftUI's buttons do (accessibilityLabel replaces it)
        if accessibilityLabel == nil {
            let text = _accessibilityTexts(child).joined(separator: ", ")
            c.accessibilityLabel = text.isEmpty ? nil : text
        }
        // (onTapGesture's control is not a button for VoiceOver, as on iOS)
        if accessibilityButton { c.accessibilityTraits.insert(.button) } else { c.accessibilityTraits.remove(.button) }
        return c
    }
}

/// Tappable container: dims while pressed, fires on touch up inside (or, repeating, on touch down and then every
/// 0.1 s after a 0.5 s hold).
final class _SUIControl: UIControl {
    /// a plain list's header: its backdrop while it is pinned (_applyPins)
    var pinnedColor: UIColor?
    var action: (() -> Void)?
    var repeats = false
    /// takes touches only where its content is, not in the gaps (Gestures.swift, _takesTouch)
    var contentOnly = false
    private var repeatTimer: Timer?, repeated = false
    /// set for custom button styles: they show the pressed state themselves
    var onPressed: ((Bool) -> Void)?
    override init(frame: CGRect) {
        super.init(frame: frame)
        addTarget(self, action: #selector(fire), for: .touchUpInside)
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    @objc func fire() { if !(repeats && repeated) { action?() }; repeated = false }
    override var isHighlighted: Bool {
        didSet {
            if repeats, isHighlighted != oldValue { isHighlighted ? startRepeating() : stopRepeating() }
            if let p = onPressed { if isHighlighted != oldValue { p(isHighlighted) } }
            else { for s in subviews { s.alpha = isHighlighted ? 0.25 : 1 } }
        }
    }
    private func startRepeating() {
        repeated = true
        action?()
        repeatTimer = Timer.scheduledTimer(withTimeInterval: 0.5, repeats: false) { [weak self] _ in
            MainActor.assumeIsolated {
                guard let self, self.isHighlighted else { return }
                self.action?()
                self.repeatTimer = Timer.scheduledTimer(withTimeInterval: 0.1, repeats: true) { [weak self] t in
                    MainActor.assumeIsolated { if let self, self.isHighlighted { self.action?() } else { t.invalidate() } }
                }
            }
        }
    }
    private func stopRepeating() { repeatTimer?.invalidate(); repeatTimer = nil }
    override func hitTest(_ point: CGPoint, with event: UIEvent?) -> UIView? {
        guard !isHidden, alpha > 0.01, isUserInteractionEnabled, self.point(inside: point, with: event) else { return nil }
        if _contentShapeRejects(self, point) { return nil }          // .contentShape (VisualEffects.swift)
        // a control inside (a button or `onTapGesture` view in this one's content) takes its own touches
        for s in subviews.reversed() {
            guard let h = s.hitTest(s.convert(point, from: self), with: event) else { continue }
            var x: UIView? = h
            while let c = x, c !== self { if c is UIControl { return h }; x = c.superview }
            break
        }
        return !contentOnly || subviews.contains { _takesTouch($0, $0.convert(point, from: self)) } ? self : nil
    }
}

public struct Link<Label: View>: View, _PrimitiveView {
    let destination: URL, label: Label
    public init(destination: URL, @ViewBuilder label: () -> Label) { self.destination = destination; self.label = label() }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        let open = ctx.environment.openURL, url = destination
        let button = Button(action: { open(url) }, label: { label })
        return button._makeNode(ctx)
    }
}
extension Link where Label == Text {
    public init(_ titleKey: LocalizedStringKey, destination: URL) { self.init(destination: destination) { Text(titleKey) } }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, destination: URL) { self.init(destination: destination) { Text(title) } }
}

// MARK: - TextField

public struct TextInputAutocapitalization: Equatable, Sendable {
    let value: UITextAutocapitalizationType
    public static let never = TextInputAutocapitalization(value: .none), words = TextInputAutocapitalization(value: .words)
    public static let sentences = TextInputAutocapitalization(value: .sentences), characters = TextInputAutocapitalization(value: .allCharacters)
}
public struct SubmitLabel: Equatable, Sendable {
    let value: UIReturnKeyType
    public static let done = SubmitLabel(value: .done), go = SubmitLabel(value: .go), send = SubmitLabel(value: .send)
    public static let join = SubmitLabel(value: .join), route = SubmitLabel(value: .route), search = SubmitLabel(value: .search)
    public static let `return` = SubmitLabel(value: .default), next = SubmitLabel(value: .next), `continue` = SubmitLabel(value: .continue)
}

public struct TextField<Label: View>: View, _PrimitiveView {
    let placeholder: String, text: Binding<String>, axis: Axis, secure: Bool
    var _commit: _ValueText? = nil          // TextField(value:formatter:/format:) (Controls+More.swift)
    var _selection: _AnySelection? = nil    // TextField(_:text:selection:) (TextSelection.swift)
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        let env = ctx.environment
        let style = env.font ?? .body
        let n = _TextFieldNode(path: ctx.path, placeholder: placeholder, text: text, axis: axis, secure: secure,
                              font: style.uiFont(env.dynamicTypeSize), traits: env._textTraits, lines: env._lineRange,
                              focus: ctx.graph.focusLink(for: ctx.path), inList: env._inList, graph: ctx.graph)
        if _isimGlassLook, axis == .horizontal, !secure, !n.traits.roundedBorder, style.customName == nil, style.platform == nil {
            // Adapted: a plain field keeps one point above and below the editable line.
            // SwiftUI reserves equal pixel halves around the centre. The hosted field can be one pixel shorter.
            let scale = _pixels, linePixels = (n.font.lineHeight * scale).rounded(.down)
            n.plainHeight = (layout: 2 * (linePixels / 2).rounded(.up) / scale + 2, field: linePixels / scale + 2)
        }
        n.commit = _commit
        n.selection = _selection
        return n
    }
}
extension TextField where Label == Text {
    public init(_ titleKey: LocalizedStringKey, text: Binding<String>) { self.placeholder = titleKey.resolved(); self.text = text; self.axis = .horizontal; self.secure = false }
    public init(_ titleKey: LocalizedStringKey, text: Binding<String>, axis: Axis) { self.placeholder = titleKey.resolved(); self.text = text; self.axis = axis; self.secure = false }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, text: Binding<String>) { self.placeholder = String(title); self.text = text; self.axis = .horizontal; self.secure = false }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, text: Binding<String>, axis: Axis) { self.placeholder = String(title); self.text = text; self.axis = axis; self.secure = false }
    // the prompt, when given, is the placeholder (iOS shows the prompt in place of the title)
    public init(_ titleKey: LocalizedStringKey, text: Binding<String>, prompt: Text?) {
        self.init(placeholder: prompt?.string ?? titleKey.resolved(), text: text, axis: .horizontal, secure: false)
    }
    public init(_ titleKey: LocalizedStringKey, text: Binding<String>, prompt: Text?, axis: Axis) {
        self.init(placeholder: prompt?.string ?? titleKey.resolved(), text: text, axis: axis, secure: false)
    }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, text: Binding<String>, prompt: Text?) {
        self.init(placeholder: prompt?.string ?? String(title), text: text, axis: .horizontal, secure: false)
    }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, text: Binding<String>, prompt: Text?, axis: Axis) {
        self.init(placeholder: prompt?.string ?? String(title), text: text, axis: axis, secure: false)
    }
}
extension TextField {
    /// A field labelled by a view: on iOS the label is not drawn (it names the field), the prompt is the placeholder.
    public init(text: Binding<String>, prompt: Text? = nil, @ViewBuilder label: () -> Label) {
        self.init(placeholder: prompt?.string ?? "", text: text, axis: .horizontal, secure: false)
    }
    public init(text: Binding<String>, prompt: Text? = nil, axis: Axis, @ViewBuilder label: () -> Label) {
        self.init(placeholder: prompt?.string ?? "", text: text, axis: axis, secure: false)
    }
}
public struct SecureField<Label: View>: View, _PrimitiveView {
    let field: TextField<Label>
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node { field._makeNode(ctx) }
}
extension SecureField where Label == Text {
    public init(_ titleKey: LocalizedStringKey, text: Binding<String>) { field = TextField(placeholder: titleKey.resolved(), text: text, axis: .horizontal, secure: true) }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, text: Binding<String>) { field = TextField(placeholder: String(title), text: text, axis: .horizontal, secure: true) }
    public init(_ titleKey: LocalizedStringKey, text: Binding<String>, prompt: Text?) {
        field = TextField(placeholder: prompt?.string ?? titleKey.resolved(), text: text, axis: .horizontal, secure: true)
    }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, text: Binding<String>, prompt: Text?) {
        field = TextField(placeholder: prompt?.string ?? String(title), text: text, axis: .horizontal, secure: true)
    }
}
extension SecureField {
    public init(text: Binding<String>, prompt: Text? = nil, @ViewBuilder label: () -> Label) {
        field = TextField(placeholder: prompt?.string ?? "", text: text, axis: .horizontal, secure: true)
    }
}

/// Connects a TextField position to a @FocusState binding (set by .focused()).
final class _FocusLink {
    let get: () -> Bool, set: (Bool) -> Void
    init(get: @escaping () -> Bool, set: @escaping (Bool) -> Void) { self.get = get; self.set = set }
}

final class _TextFieldNode: _Node {
    let placeholder: String, text: Binding<String>, axis: Axis, secure: Bool, font: UIFont, traits: _TextTraits
    let lines: (Int?, Int?), focus: _FocusLink?, inList: Bool
    var plainHeight: (layout: CGFloat, field: CGFloat)?
    var commit: _ValueText?
    var selection: _AnySelection?
    weak var graph: _Graph?
    init(path: String, placeholder: String, text: Binding<String>, axis: Axis, secure: Bool, font: UIFont, traits: _TextTraits,
         lines: (Int?, Int?), focus: _FocusLink?, inList: Bool, graph: _Graph) {
        self.placeholder = placeholder; self.text = text; self.axis = axis; self.secure = secure; self.font = font; self.traits = traits
        self.lines = lines; self.focus = focus; self.inList = inList; self.graph = graph
        super.init(path: path, children: [])
    }
    var minLines: Int { axis == .vertical ? (lines.0 ?? 1) : 1 }
    var maxLines: Int { axis == .vertical ? (lines.1 ?? 0) : 1 }
    override func sizeThatFits(_ p: _Proposal) -> CGSize {
        let w = min(p.width ?? 200, 1e6)
        if let plainHeight { return CGSize(width: w, height: plainHeight.layout) }
        let line = ceil(font.lineHeight)
        var h = line * CGFloat(minLines)
        if traits.roundedBorder && axis != .vertical { h += 14 }           // .textFieldStyle(.roundedBorder)
        if axis == .vertical {
            let l = _measureLabel
            l.text = text.wrappedValue.isEmpty ? placeholder : text.wrappedValue; l.font = font; l.numberOfLines = maxLines
            h = max(h, ceil(l.sizeThatFits(CGSize(width: w, height: 1e6)).height))
        }
        return CGSize(width: w, height: h)
    }
    override func place(_ rect: CGRect) {
        super.place(rect)
        // Adding and removing padding can change a fractional line box by an ulp.
        if let plainHeight, abs(rect.height - plainHeight.layout) < 1e-6 { frame.size.height = plainHeight.field }
    }
    override func mountView(_ g: _Graph) -> UIView {
        let f = g.view(viewKey) { _SUITextField(frame: .zero) }
        f.node = self
        if f.text != text.wrappedValue && !(commit != nil && f.isFirstResponder) { f.text = text.wrappedValue }
        f.placeholder = placeholder
        f.font = font
        f.isSecureTextEntry = secure
        f.keyboardType = traits.keyboardType
        f.autocorrectionType = traits.autocorrectionDisabled ? UITextAutocorrectionType.no : UITextAutocorrectionType.default
        if let a = traits.autocapitalization { f.autocapitalizationType = a.value }
        f.returnKeyType = traits.submitLabel
        f.textContentType = traits.contentType
        f.borderStyle = traits.roundedBorder ? .roundedRect : .none
        if axis == .vertical { f._isim_setLineLimitMin(minLines, max: maxLines) }
        _syncFieldSelection(f, selection, text: text.wrappedValue)
        if let focus = focus {
            let want = focus.get()
            g.postRender.append { [weak f] in
                guard let f = f else { return }
                if want && !f.isFirstResponder { _ = f.becomeFirstResponder() }
                else if !want && f.isFirstResponder { _ = f.resignFirstResponder() }
            }
        }
        return f
    }
}

final class _SUITextField: UITextField, UITextFieldDelegate {
    var node: _TextFieldNode?
    override init(frame: CGRect) {
        super.init(frame: frame)
        delegate = self
        addTarget(self, action: #selector(changed), for: .editingChanged)
        addTarget(self, action: #selector(began), for: .editingDidBegin)
        addTarget(self, action: #selector(ended), for: .editingDidEnd)
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    @objc func changed() { node?.text.wrappedValue = text ?? "" }
    func textFieldDidChangeSelection(_ f: UITextField) { _fieldSelectionChanged(f, node?.selection) }
    /// Return in a single-line field ends editing, as on iOS (with or without `.onSubmit`), then submits: a formatted
    /// value commits first. A vertical field takes the newline.
    override func insertText(_ t: String) {
        if t == "\n", let n = node, n.axis != .vertical {
            _ = resignFirstResponder()
            n.graph?.submitAction(for: n.path)?()
            return
        }
        super.insertText(t)
    }
    @objc func began() { if let f = node?.focus, !f.get() { f.set(true) }; _FocusEngine.changed() }
    @objc func ended() {
        if let c = node?.commit, !c.commit(text ?? "") { text = c.display() }     // unparseable: back to the value
        if let f = node?.focus, f.get() { f.set(false) }
        _FocusEngine.changed()
    }
}
