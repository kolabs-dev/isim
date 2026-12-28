// isim SwiftUI: gradients (linear, radial, angular/conic, elliptical, Color.gradient) and image paint.
// Each is a ShapeStyle (fill, stroke, foregroundStyle, background) and a View (fills its frame).
// Geometry is relative to the frame of the shape or view being painted, like SwiftUI. Stop colors and
// gradient geometry animate. Text painted with a gradient uses its first color.
import UIKit

// Model each half of an opaque ramp in a gamma-2.2 response space.
// Preserve the Oklab midpoint. The matrix is an approximation calibrated
// on opaque ramps, with unit row sums to keep grays neutral. Use the
// inverse before extended sRGB encoding so glass can still see excess light.
private struct _OpaqueRamp {
    private let first, middle, last: SIMD3<Double>
    private var strength = 1.0
    private static func encode(_ c: [Double]) -> SIMD3<Double> {
        let r = _gradientLinear(c[0]), g = _gradientLinear(c[1]), b = _gradientLinear(c[2])
        let x = 0.42655 * r + 0.55685 * g + 0.01660 * b
        let y = 0.22521 * r + 0.71514 * g + 0.05965 * b
        let z = 0.08898 * r + 0.27998 * g + 0.63104 * b
        return SIMD3(pow(max(0, x), 1 / 2.2), pow(max(0, y), 1 / 2.2), pow(max(0, z), 1 / 2.2))
    }

    // An animating stop can cross alpha 1 or leave sRGB. Taper the
    // opaque approximation to the ordinary premultiplied curve over
    // the last eighth of opacity or a sixteenth outside the gamut.
    static func support(_ a: [Double], _ b: [Double]) -> Double {
        var outside = 0.0
        for i in 0..<3 {
            outside = max(outside, -a[i], a[i] - 1, -b[i], b[i] - 1)
        }
        let edge = max(0, 1 - min(a[3], b[3]))
        let t = max(0, 1 - max(outside * 16, edge * 8))
        return t * t * (3 - 2 * t)
    }

    init?(_ a: [Double], _ b: [Double], _ oa: [Double], _ ob: [Double], support: Double) {
        guard support > 0 else { return nil }
        first = Self.encode(a)
        let midpoint = (0..<4).map { (oa[$0] + ob[$0]) / 2 }
        middle = Self.encode(_fromOklab(midpoint, wide: true))
        last = Self.encode(b)

        // Compare the two curves across the same 16 spans as the
        // adaptive sampler. Near black the difference is mostly a
        // brightness change along a single hue. Fade the chroma test
        // through the linear segment of the sRGB transfer curve so
        // the result tends continuously to the black-endpoint rule.
        let black = min(max(a[0], a[1], a[2]), max(b[0], b[1], b[2]))
        let toe = max(0, min(1, black / 0.04045))
        let hueWeight = toe * toe * (3 - 2 * toe)
        var risk = 0.0
        for i in 1..<16 where i != 8 {
            let t = Double(i) / 16
            let ref = _fromOklab((0..<4).map { oa[$0] + (ob[$0] - oa[$0]) * t }, wide: true)
            let alt = sample(t)
            var low = alt[0] - ref[0], high = low
            for j in 0..<3 {
                let excursion = max(0, -ref[j], ref[j] - 1)
                let change = max(-alt[j], alt[j] - 1) - excursion
                risk = max(risk, change * 255)
                low = min(low, alt[j] - ref[j])
                high = max(high, alt[j] - ref[j])
            }
            risk = max(risk, ((high - low) * 64 - 1) * hueWeight)
            if risk >= 1 { return nil }
        }
        strength = support * (1 - risk * risk) * (1 - risk * risk)
    }

    // Check the actual sample as well. The excursion of a weak
    // component can peak between the guard samples. After half the
    // distance to a gamut limit, approach the limit smoothly, keeping
    // the reference curve's signed light if already outside the gamut.
    func adjusted(_ t: Double, from ref: [Double]) -> [Double] {
        let alt = sample(t)
        var result = ref
        for j in 0..<3 {
            let d = strength * (alt[j] - ref[j])
            let room = max(0, d > 0 ? 1 - ref[j] : ref[j])
            if abs(d) > room / 2 {
                let limited = room * (1 - 0.25 * room / abs(d))
                result[j] += d < 0 ? -limited : limited
            } else {
                result[j] += d
            }
        }
        return result
    }

    private func sample(_ t: Double) -> [Double] {
        let start = t < 0.5 ? first : middle, end = t < 0.5 ? middle : last
        let p = start + (end - start) * (t < 0.5 ? 2 * t : 2 * t - 1)
        let r = pow(p.x, 2.2), g = pow(p.y, 2.2), b = pow(p.z, 2.2)
        return [Color._encodeSRGB(3.9804476451 * r - 3.1759503159 * g + 0.1955026709 * b),
                Color._encodeSRGB(-1.2530698224 * r + 2.4518738895 * g - 0.1988040670 * b),
                Color._encodeSRGB(-0.0053019501 * r - 0.6400221736 * g + 1.6453241237 * b), 1]
    }
}

public struct Gradient: Hashable, @unchecked Sendable {
    public struct Stop: Hashable, @unchecked Sendable {
        public var color: Color
        public var location: CGFloat
        public init(color: Color, location: CGFloat) { self.color = color; self.location = location }
    }
    public var stops: [Stop]
    /// nil: the system's choice (see _stops)
    var space: ColorSpace?
    public init(stops: [Stop]) { self.stops = stops }
    public init(colors: [Color]) {
        stops = colors.enumerated().map { Stop(color: $0.element, location: colors.count > 1 ? CGFloat($0.offset) / CGFloat(colors.count - 1) : 0) }
    }
    @MainActor var _stops: [_Stop] { _stops(in: nil) }

    // Where the ramp lands in the texture, before padding.
    @MainActor fileprivate func _stops(in range: ClosedRange<Double>?, padded: Bool = true) -> [_Stop] {
        let sorted = stops.enumerated().sorted { ($0.element.location, $0.offset) < ($1.element.location, $1.offset) }.map(\.element)
        var plain = sorted.map { _Stop(color: $0.color.uiColor, location: Double($0.location)) }
        // iOS 26 blends the colors in Oklab unless the gradient asks for .device; the renderer blends in sRGB, so
        // follow the curve with extra stops
        guard (space ?? (_isimDesignMajor >= 26 ? .perceptual : .device)) == .perceptual else { return plain }
        let original = plain
        // Approximate the perceptual ramp with 256 centred samples. At a
        // hard stop the two adjacent samples straddle the discontinuity.
        // Interpolate across that interval only, keeping the neighbouring
        // slopes. Leave endpoints, tight clusters and alpha cuts untouched.
        if plain.count >= 4 {
            for i in 1..<(plain.count - 2) where plain[i].location == plain[i + 1].location {
                let edge = plain[i].location
                let right = (ceil(edge * 256 - 0.5) + 0.5) / 256, left = right - 1 / 256
                guard left > plain[i - 1].location, right < plain[i + 2].location,
                      left > 0, right < 1 else { continue }
                let c = plain[(i - 1)...(i + 2)].map { _rgbaOf($0.color) }
                guard c[1] != c[2], c.allSatisfy({ $0[3] > 0 }) else { continue }
                func sample(_ index: Int, _ t: Double) -> _Stop {
                    let j = i - 1 + index, start = plain[j].location
                    let u = (t - start) / (plain[j + 1].location - start)
                    let a = c[index], b = c[index + 1]
                    let alpha = a[3] + (b[3] - a[3]) * u
                    let v = _mixRGBA(a, b, u * b[3] / alpha, perceptual: true, wide: true)
                    return _Stop(color: UIColor(red: v[0], green: v[1], blue: v[2], alpha: alpha), location: t)
                }
                plain[i] = sample(0, left)
                plain[i + 1] = sample(2, right)
            }
        }
        var out = Array(plain.prefix(1))
        for (a, b) in zip(plain, plain.dropFirst()) {
            let ca = _rgbaOf(a.color), cb = _rgbaOf(b.color)
            // A fully transparent end has no visible color to blend perceptually with.
            guard b.location > a.location, ca[0..<3] != cb[0..<3], ca[3] > 0, cb[3] > 0 else { out.append(b); continue }
            let oa = _oklab(ca), ob = _oklab(cb)
            let fromBlack = ca[0] == 0 && ca[1] == 0 && ca[2] == 0
            let toBlack = cb[0] == 0 && cb[1] == 0 && cb[2] == 0
            let support = _isimDesignMajor >= 26 ? _OpaqueRamp.support(ca, cb) : 1
            let ramp = _isimDesignMajor >= 26 && !fromBlack && !toBlack
                ? _OpaqueRamp(ca, cb, oa, ob, support: support) : nil
            // Alpha rises evenly and each color counts by how opaque it is, as with premultiplied stops: a nearly
            // transparent end leaves the other color's hue alone, like a fully transparent one.
            func mix(_ t: Double) -> [Double] {
                let alpha = ca[3] + (cb[3] - ca[3]) * t
                let u = cb[3] * t / alpha
                func perceptual(_ position: Double) -> [Double] {
                    func c(_ k: Int) -> Double { oa[k] + (ob[k] - oa[k]) * position }
                    return _fromOklab([c(0), c(1), c(2), alpha], wide: true)
                }
                if support > 0 && (fromBlack || toBlack) {
                    // A fade from black stays on one ray in Oklab. Adapt the two
                    // spans either side of its perceptual midpoint in gamma 2.2.
                    // Linear light scales as the cube of distance from the origin.
                    let x = fromBlack ? u : 1 - u
                    let midpoint = pow(0.5, 3.0 / 2.2)
                    let encoded = x < 0.5 ? x * 2 * midpoint : midpoint + (2 * x - 1) * (1 - midpoint)
                    let distance = pow(max(0, encoded), 2.2 / 3.0)
                    let ray = perceptual(fromBlack ? distance : 1 - distance)
                    if support == 1 { return ray }
                    var ref = perceptual(u)
                    for k in 0..<3 { ref[k] += support * (ray[k] - ref[k]) }
                    return ref
                }
                let ref = perceptual(u)
                return ramp?.adjusted(u, from: ref) ?? ref
            }
            // Channels can bend sharply even just inside sRGB. Refine where the premultiplied
            // midpoint misses by over a quarter of a byte level, both on screen and under glass.
            func clipped(_ x: Double) -> Double { min(1, max(0, x)) }
            func bend(_ t0: Double, _ c0: [Double], _ t1: Double, _ c1: [Double], _ depth: Int) {
                guard depth < 11 else { return }
                let t = (t0 + t1) / 2, m = mix(t)
                func misses(_ x: Double, _ y: Double, _ z: Double) -> Bool {
                    abs((x * c0[3] + z * c1[3]) / 2 - y * m[3]) > 0.25 / 255
                }
                // Start with 16 spans so a single midpoint cannot hide an inflection.
                guard depth < 4 || (0..<3).contains(where: { k in
                    misses(c0[k], m[k], c1[k]) || misses(clipped(c0[k]), clipped(m[k]), clipped(c1[k]))
                }) else { return }
                bend(t0, c0, t, m, depth + 1)
                out.append(_Stop(color: UIColor(red: m[0], green: m[1], blue: m[2], alpha: m[3]), location: a.location + (b.location - a.location) * t))
                bend(t, m, t1, c1, depth + 1)
            }
            bend(0, ca, 1, cb, 0)
            out.append(b)
        }
        guard let range, _isimDesignMajor >= 26, out.count > 1,
              range.lowerBound >= 0, range.upperBound <= 1,
              plain.first?.location == 0, plain.last?.location == 1 else { return out }
        // Perceptual gradients sample a 256-texel texture. Keep the
        // adaptive colours between stops. When a texel pair straddles
        // a change of slope, interpolate across that pair only.
        let origin = range.lowerBound * 256, width = range.upperBound * 256 - origin
        guard width >= 2 else { return out }
        func sample(_ left: _Stop, _ right: _Stop, at x: Double) -> _Stop {
            let a = _rgbaOf(left.color), b = _rgbaOf(right.color)
            let t = (x - left.location) / (right.location - left.location)
            let alpha = a[3] + t * (b[3] - a[3])
            let u = alpha > 0 ? t * b[3] / alpha : t
            func channel(_ i: Int) -> Double { a[i] + u * (b[i] - a[i]) }
            let color = UIColor(red: channel(0), green: channel(1), blue: channel(2), alpha: alpha)
            return _Stop(color: color, location: x)
        }
        if plain.count >= 3, plain.allSatisfy({ _rgbaOf($0.color)[3] > 0 }) {
            var result: [_Stop] = []
            var j = 0
            for i in 1..<(plain.count - 1) {
                let u = origin + width * plain[i].location - 0.5
                guard u != floor(u) else { continue }
                let l = (floor(u) + 0.5 - origin) / width, r = (floor(u) + 1.5 - origin) / width
                // Keep hard stops even if remapping the radius or angular
                // span moved their centres off the original texel grid.
                guard sorted[i - 1].location < sorted[i].location,
                      sorted[i].location < sorted[i + 1].location,
                      plain[i - 1].location < l, r < plain[i + 1].location else { continue }
                while j < out.count && out[j].location < l { result.append(out[j]); j += 1 }
                guard j > 0, j < out.count else { break }
                // Adjacent pairs may share their middle texel.
                if result.last?.location != l { result.append(sample(out[j - 1], out[j], at: l)) }
                while j < out.count && out[j].location <= r { j += 1 }
                guard j < out.count else { break }
                result.append(sample(out[j - 1], out[j], at: r))
            }
            if !result.isEmpty { result.append(contentsOf: out[j...]); out = result }
        }
        // Padding repeats the outer texel. A radial gradient's start
        // radius can already occupy the first texels. Angular gradients
        // instead wrap around the turn, handled by the host.
        // Tag the ramp once, on the first stop. Repeated user colors
        // in UIKit and device-space gradients do not imply texture padding.
        out[0].perceptualTexture = true
        // Keep the original locations for the device texture. The adaptive
        // approximation above is still needed for short ramps, alpha and
        // clipped or repeating stops. Preserve hard stops before smoothing.
        if sorted.count <= 128, sorted.count > 1,
           zip(original, original.dropFirst()).allSatisfy({ a, b in
               a.location == b.location || (b.location - a.location) * width >= 2
           }),
           original.allSatisfy({ _rgbaOf($0.color)[3] > 0.875 }) {
            out[0].sourceStops = original
        }
        // A held endpoint gets a different display conversion from
        // the interior. Interpolate that difference across one texel,
        // independent of the adaptive spacing on the span next to it.
        func neighbor(_ end: _Stop, _ inner: _Stop, _ step: Double, at insert: Int) {
            let t = end.location + (inner.location > end.location ? step : -step)
            guard min(end.location, inner.location) < t, t < max(end.location, inner.location),
                  _rgbaOf(end.color)[3] == 1, _rgbaOf(inner.color)[3] == 1 else { return }
            out.insert(sample(end, inner, at: t), at: insert)
        }
        guard padded else {
            // Only a partial sweep has held ends. Its endpoint filter in
            // the renderer works in normalized sweep coordinates.
            if width < 256 {
                neighbor(out[out.count - 1], out[out.count - 2], 1.0 / 256, at: out.count - 1)
                neighbor(out[0], out[1], 1.0 / 256, at: 1)
            }
            return out
        }
        func pad(_ index: Int, _ next: Int, _ location: Double) {
            let end = out[index], inner = out[next]
            guard min(end.location, inner.location) < location, location < max(end.location, inner.location) else { return }
            let a = _rgbaOf(end.color), b = _rgbaOf(inner.color)
            guard a[3] > 0, b[3] > 0, a != b else { return }
            let s = sample(end, inner, at: location)
            out[index].color = s.color
            out.insert(s, at: min(index, next) + 1)
            neighbor(s, inner, 1 / width, at: index == 0 ? 2 : index)
        }
        pad(out.count - 1, out.count - 2, (255.5 - origin) / width)
        pad(0, 1, (0.5 - origin) / width)
        return out
    }

    @MainActor func _vector() -> [Double] { stops.flatMap { _rgbaOf($0.color.uiColor) + [Double($0.location)] } }
    @MainActor func _with(_ v: ArraySlice<Double>) -> Gradient? {
        guard v.count == stops.count * 5 else { return nil }
        let a = Array(v)
        var g = self
        g.stops = (0..<stops.count).map { i in
            Stop(color: Color(red: a[i * 5], green: a[i * 5 + 1], blue: a[i * 5 + 2], opacity: a[i * 5 + 3]), location: a[i * 5 + 4])
        }
        return g
    }
    /// The color space the stops are blended in: sRGB (.device) or Oklab (.perceptual).
    public enum ColorSpace: Hashable, Sendable { case device, perceptual }
    public func colorSpace(_ space: ColorSpace) -> AnyGradient { var g = self; g.space = space; return AnyGradient(g) }
}

func _unit(_ u: UnitPoint, _ r: CGRect) -> CGPoint { CGPoint(x: r.minX + u.x * r.width, y: r.minY + u.y * r.height) }

/// A gradient used as a shape style: top to bottom over the shape (also what Color.gradient gives).
public struct AnyGradient: ShapeStyle, Hashable, @unchecked Sendable, _PaintStyle, _ColorFallback, _AnimatableStyle {
    let gradient: Gradient
    public init(_ gradient: Gradient) { self.gradient = gradient }
    func _paint(in rect: CGRect, _ env: EnvironmentValues) -> _Paint { .linear(gradient._stops(in: 0...1), _unit(.top, rect), _unit(.bottom, rect), extend: 1) }
    func _fallbackColor(_ env: EnvironmentValues) -> Color { gradient.stops.first?.color ?? .clear }
    func _vector() -> [Double] { gradient._vector() }
    func _with(_ v: [Double]) -> AnyGradient? { gradient._with(v[...]).map(AnyGradient.init) }
}
extension Gradient: ShapeStyle, _PaintStyle, _ColorFallback {
    func _paint(in rect: CGRect, _ env: EnvironmentValues) -> _Paint { AnyGradient(self)._paint(in: rect, env) }
    func _fallbackColor(_ env: EnvironmentValues) -> Color { stops.first?.color ?? .clear }
}
extension Color {
    /// A subtle top-to-bottom gradient of the color (a little lighter at the top).
    public var gradient: AnyGradient {
        let base = self
        let top = Color("\(provider.name).gradientTop") {
            let c = _rgbaOf(base.uiColor)
            return UIColor(red: c[0] + (1 - c[0]) * 0.18, green: c[1] + (1 - c[1]) * 0.18, blue: c[2] + (1 - c[2]) * 0.18, alpha: c[3])
        }
        return AnyGradient(Gradient(colors: [top, base]))
    }
}

public struct LinearGradient: ShapeStyle, View, _PaintStyle, _ColorFallback, _AnimatableStyle, @unchecked Sendable {
    var gradient: Gradient, startPoint: UnitPoint, endPoint: UnitPoint
    public init(gradient: Gradient, startPoint: UnitPoint, endPoint: UnitPoint) { self.gradient = gradient; self.startPoint = startPoint; self.endPoint = endPoint }
    public init(colors: [Color], startPoint: UnitPoint, endPoint: UnitPoint) { self.init(gradient: Gradient(colors: colors), startPoint: startPoint, endPoint: endPoint) }
    public init(stops: [Gradient.Stop], startPoint: UnitPoint, endPoint: UnitPoint) { self.init(gradient: Gradient(stops: stops), startPoint: startPoint, endPoint: endPoint) }
    public var body: _ShapeView<Rectangle, LinearGradient> { _ShapeView(shape: Rectangle(), style: self) }
    func _paint(in rect: CGRect, _ env: EnvironmentValues) -> _Paint { .linear(gradient._stops(in: 0...1), _unit(startPoint, rect), _unit(endPoint, rect), extend: 1) }
    func _fallbackColor(_ env: EnvironmentValues) -> Color { gradient.stops.first?.color ?? .clear }
    func _vector() -> [Double] { gradient._vector() + [startPoint.x, startPoint.y, endPoint.x, endPoint.y] }
    func _with(_ v: [Double]) -> LinearGradient? {
        guard v.count >= 4, let g = gradient._with(v.dropLast(4)) else { return nil }
        let n = v.count
        return LinearGradient(gradient: g, startPoint: UnitPoint(x: v[n - 4], y: v[n - 3]), endPoint: UnitPoint(x: v[n - 2], y: v[n - 1]))
    }
}

public struct RadialGradient: ShapeStyle, View, _PaintStyle, _ColorFallback, _AnimatableStyle, @unchecked Sendable {
    var gradient: Gradient, center: UnitPoint, startRadius: CGFloat, endRadius: CGFloat
    public init(gradient: Gradient, center: UnitPoint, startRadius: CGFloat, endRadius: CGFloat) {
        self.gradient = gradient; self.center = center; self.startRadius = startRadius; self.endRadius = endRadius
    }
    public init(colors: [Color], center: UnitPoint, startRadius: CGFloat, endRadius: CGFloat) { self.init(gradient: Gradient(colors: colors), center: center, startRadius: startRadius, endRadius: endRadius) }
    public init(stops: [Gradient.Stop], center: UnitPoint, startRadius: CGFloat, endRadius: CGFloat) { self.init(gradient: Gradient(stops: stops), center: center, startRadius: startRadius, endRadius: endRadius) }
    public var body: _ShapeView<Rectangle, RadialGradient> { _ShapeView(shape: Rectangle(), style: self) }
    func _paint(in rect: CGRect, _ env: EnvironmentValues) -> _Paint {
        let span = startRadius >= 0 && startRadius < endRadius ? (startRadius / endRadius)...1 : nil
        return .radial(gradient._stops(in: span), _unit(center, rect), startRadius, endRadius, matrix: nil, extend: 1)
    }
    func _fallbackColor(_ env: EnvironmentValues) -> Color { gradient.stops.first?.color ?? .clear }
    func _vector() -> [Double] { gradient._vector() + [center.x, center.y, startRadius, endRadius] }
    func _with(_ v: [Double]) -> RadialGradient? {
        guard v.count >= 4, let g = gradient._with(v.dropLast(4)) else { return nil }
        let n = v.count
        return RadialGradient(gradient: g, center: UnitPoint(x: v[n - 4], y: v[n - 3]), startRadius: v[n - 2], endRadius: v[n - 1])
    }
}

/// An angular (conic) gradient: angle 0 points to the trailing edge and angles grow clockwise.
public struct AngularGradient: ShapeStyle, View, _PaintStyle, _ColorFallback, _AnimatableStyle, @unchecked Sendable {
    var gradient: Gradient, center: UnitPoint, startAngle: Angle, endAngle: Angle
    public init(gradient: Gradient, center: UnitPoint, startAngle: Angle = .zero, endAngle: Angle = .zero) {
        self.gradient = gradient; self.center = center; self.startAngle = startAngle; self.endAngle = endAngle
    }
    public init(colors: [Color], center: UnitPoint, startAngle: Angle, endAngle: Angle) { self.init(gradient: Gradient(colors: colors), center: center, startAngle: startAngle, endAngle: endAngle) }
    public init(stops: [Gradient.Stop], center: UnitPoint, startAngle: Angle, endAngle: Angle) { self.init(gradient: Gradient(stops: stops), center: center, startAngle: startAngle, endAngle: endAngle) }
    /// A full turn starting at `angle`.
    public init(gradient: Gradient, center: UnitPoint, angle: Angle = .zero) { self.init(gradient: gradient, center: center, startAngle: angle, endAngle: angle + .degrees(360)) }
    public init(colors: [Color], center: UnitPoint, angle: Angle = .zero) { self.init(gradient: Gradient(colors: colors), center: center, angle: angle) }
    public init(stops: [Gradient.Stop], center: UnitPoint, angle: Angle = .zero) { self.init(gradient: Gradient(stops: stops), center: center, angle: angle) }
    public var body: _ShapeView<Rectangle, AngularGradient> { _ShapeView(shape: Rectangle(), style: self) }
    func _paint(in rect: CGRect, _ env: EnvironmentValues) -> _Paint {
        var end = endAngle.radians
        if end <= startAngle.radians { end = startAngle.radians + 2 * .pi }
        // the angles are those of the unit square, stretched to the frame
        let stretch = _isimGlassLook && rect.width > 0 && rect.height > 0 ? rect.height / rect.width : 1
        let turns = (end - startAngle.radians) / (2 * .pi)
        let span = turns > 0 && turns <= 1 ? 0...turns : nil
        return .conic(gradient._stops(in: span, padded: false), _unit(center, rect), startAngle.radians, end, stretch: stretch)
    }
    func _fallbackColor(_ env: EnvironmentValues) -> Color { gradient.stops.first?.color ?? .clear }
    func _vector() -> [Double] { gradient._vector() + [center.x, center.y, startAngle.radians, endAngle.radians] }
    func _with(_ v: [Double]) -> AngularGradient? {
        guard v.count >= 4, let g = gradient._with(v.dropLast(4)) else { return nil }
        let n = v.count
        return AngularGradient(gradient: g, center: UnitPoint(x: v[n - 4], y: v[n - 3]), startAngle: .radians(v[n - 2]), endAngle: .radians(v[n - 1]))
    }
}

/// A radial gradient stretched to the frame: radius fractions are relative to the frame's size (0.5 reaches the edges).
public struct EllipticalGradient: ShapeStyle, View, _PaintStyle, _ColorFallback, _AnimatableStyle, @unchecked Sendable {
    var gradient: Gradient, center: UnitPoint, startRadiusFraction: CGFloat, endRadiusFraction: CGFloat
    public init(gradient: Gradient, center: UnitPoint = .center, startRadiusFraction: CGFloat = 0, endRadiusFraction: CGFloat = 0.5) {
        self.gradient = gradient; self.center = center; self.startRadiusFraction = startRadiusFraction; self.endRadiusFraction = endRadiusFraction
    }
    public init(colors: [Color], center: UnitPoint = .center, startRadiusFraction: CGFloat = 0, endRadiusFraction: CGFloat = 0.5) {
        self.init(gradient: Gradient(colors: colors), center: center, startRadiusFraction: startRadiusFraction, endRadiusFraction: endRadiusFraction)
    }
    public init(stops: [Gradient.Stop], center: UnitPoint = .center, startRadiusFraction: CGFloat = 0, endRadiusFraction: CGFloat = 0.5) {
        self.init(gradient: Gradient(stops: stops), center: center, startRadiusFraction: startRadiusFraction, endRadiusFraction: endRadiusFraction)
    }
    public var body: _ShapeView<Rectangle, EllipticalGradient> { _ShapeView(shape: Rectangle(), style: self) }
    func _paint(in rect: CGRect, _ env: EnvironmentValues) -> _Paint {
        let m = CGAffineTransform(a: max(rect.width, 0.001), b: 0, c: 0, d: max(rect.height, 0.001), tx: rect.minX, ty: rect.minY)
        let span = startRadiusFraction >= 0 && startRadiusFraction < endRadiusFraction ? (startRadiusFraction / endRadiusFraction)...1 : nil
        return .radial(gradient._stops(in: span), CGPoint(x: center.x, y: center.y), startRadiusFraction, endRadiusFraction, matrix: m, extend: 1)
    }
    func _fallbackColor(_ env: EnvironmentValues) -> Color { gradient.stops.first?.color ?? .clear }
    func _vector() -> [Double] { gradient._vector() + [center.x, center.y, startRadiusFraction, endRadiusFraction] }
    func _with(_ v: [Double]) -> EllipticalGradient? {
        guard v.count >= 4, let g = gradient._with(v.dropLast(4)) else { return nil }
        let n = v.count
        return EllipticalGradient(gradient: g, center: UnitPoint(x: v[n - 4], y: v[n - 3]), startRadiusFraction: v[n - 2], endRadiusFraction: v[n - 1])
    }
}

extension ShapeStyle where Self == LinearGradient {
    public static func linearGradient(_ gradient: Gradient, startPoint: UnitPoint, endPoint: UnitPoint) -> LinearGradient { LinearGradient(gradient: gradient, startPoint: startPoint, endPoint: endPoint) }
    public static func linearGradient(colors: [Color], startPoint: UnitPoint, endPoint: UnitPoint) -> LinearGradient { LinearGradient(colors: colors, startPoint: startPoint, endPoint: endPoint) }
    public static func linearGradient(stops: [Gradient.Stop], startPoint: UnitPoint, endPoint: UnitPoint) -> LinearGradient { LinearGradient(stops: stops, startPoint: startPoint, endPoint: endPoint) }
    public static func linearGradient(_ gradient: AnyGradient, startPoint: UnitPoint, endPoint: UnitPoint) -> LinearGradient { LinearGradient(gradient: gradient.gradient, startPoint: startPoint, endPoint: endPoint) }
}
extension ShapeStyle where Self == RadialGradient {
    public static func radialGradient(_ gradient: Gradient, center: UnitPoint, startRadius: CGFloat, endRadius: CGFloat) -> RadialGradient { RadialGradient(gradient: gradient, center: center, startRadius: startRadius, endRadius: endRadius) }
    public static func radialGradient(colors: [Color], center: UnitPoint, startRadius: CGFloat, endRadius: CGFloat) -> RadialGradient { RadialGradient(colors: colors, center: center, startRadius: startRadius, endRadius: endRadius) }
    public static func radialGradient(stops: [Gradient.Stop], center: UnitPoint, startRadius: CGFloat, endRadius: CGFloat) -> RadialGradient { RadialGradient(stops: stops, center: center, startRadius: startRadius, endRadius: endRadius) }
    public static func radialGradient(_ gradient: AnyGradient, center: UnitPoint = .center, startRadius: CGFloat = 0, endRadius: CGFloat) -> RadialGradient { RadialGradient(gradient: gradient.gradient, center: center, startRadius: startRadius, endRadius: endRadius) }
}
extension ShapeStyle where Self == AngularGradient {
    public static func angularGradient(_ gradient: Gradient, center: UnitPoint, startAngle: Angle, endAngle: Angle) -> AngularGradient { AngularGradient(gradient: gradient, center: center, startAngle: startAngle, endAngle: endAngle) }
    public static func angularGradient(colors: [Color], center: UnitPoint, startAngle: Angle, endAngle: Angle) -> AngularGradient { AngularGradient(colors: colors, center: center, startAngle: startAngle, endAngle: endAngle) }
    public static func angularGradient(stops: [Gradient.Stop], center: UnitPoint, startAngle: Angle, endAngle: Angle) -> AngularGradient { AngularGradient(stops: stops, center: center, startAngle: startAngle, endAngle: endAngle) }
    public static func conicGradient(_ gradient: Gradient, center: UnitPoint, angle: Angle = .zero) -> AngularGradient { AngularGradient(gradient: gradient, center: center, angle: angle) }
    public static func conicGradient(colors: [Color], center: UnitPoint, angle: Angle = .zero) -> AngularGradient { AngularGradient(colors: colors, center: center, angle: angle) }
    public static func conicGradient(stops: [Gradient.Stop], center: UnitPoint, angle: Angle = .zero) -> AngularGradient { AngularGradient(stops: stops, center: center, angle: angle) }
}
extension ShapeStyle where Self == EllipticalGradient {
    public static func ellipticalGradient(_ gradient: Gradient, center: UnitPoint = .center, startRadiusFraction: CGFloat = 0, endRadiusFraction: CGFloat = 0.5) -> EllipticalGradient {
        EllipticalGradient(gradient: gradient, center: center, startRadiusFraction: startRadiusFraction, endRadiusFraction: endRadiusFraction)
    }
    public static func ellipticalGradient(colors: [Color], center: UnitPoint = .center, startRadiusFraction: CGFloat = 0, endRadiusFraction: CGFloat = 0.5) -> EllipticalGradient {
        EllipticalGradient(colors: colors, center: center, startRadiusFraction: startRadiusFraction, endRadiusFraction: endRadiusFraction)
    }
    public static func ellipticalGradient(stops: [Gradient.Stop], center: UnitPoint = .center, startRadiusFraction: CGFloat = 0, endRadiusFraction: CGFloat = 0.5) -> EllipticalGradient {
        EllipticalGradient(stops: stops, center: center, startRadiusFraction: startRadiusFraction, endRadiusFraction: endRadiusFraction)
    }
}

// MARK: - ImagePaint

/// Tiles an image (or a unit-coordinate part of it) over the shape.
public struct ImagePaint: ShapeStyle, _PaintStyle, @unchecked Sendable {
    public var image: Image
    public var sourceRect: CGRect
    public var scale: CGFloat
    public init(image: Image, sourceRect: CGRect = CGRect(x: 0, y: 0, width: 1, height: 1), scale: CGFloat = 1) {
        self.image = image; self.sourceRect = sourceRect; self.scale = scale
    }
    func _paint(in rect: CGRect, _ env: EnvironmentValues) -> _Paint {
        guard let img = _uiImage(image, env) else { return .color(.clear) }
        return .image(img, origin: rect.origin, source: sourceRect, scale: scale)
    }
}
extension ShapeStyle where Self == ImagePaint {
    public static func image(_ image: Image, sourceRect: CGRect = CGRect(x: 0, y: 0, width: 1, height: 1), scale: CGFloat = 1) -> ImagePaint {
        ImagePaint(image: image, sourceRect: sourceRect, scale: scale)
    }
}
/// The UIImage an Image shows (symbols at the environment's font size, tinted with the foreground color).
@MainActor func _uiImage(_ image: Image, _ env: EnvironmentValues) -> UIImage? {
    let font = (env.font ?? .body).uiFont(env.dynamicTypeSize)
    switch image.source {
    case .system(let n):
        let color = (image.renderingMode == .original ? nil : _styleColor(ForegroundStyle(), env).uiColor)
        // Text attachments and Canvas resolve the same symbol colours and variable
        // steps as Image, keeping the enclosing text's font configuration.
        let base = UIImage.SymbolConfiguration(font: font)
        let config = _isimGlassLook ? _symbolRendering(base, image.symbolMode ?? env.symbolRenderingMode, env).0 : base
        let img: UIImage?
        if _isimGlassLook, let value = image.variableValue {
            img = UIImage(systemName: n, variableValue: value, configuration: config)
        } else {
            img = UIImage(systemName: n, withConfiguration: config)
        }
        return color.flatMap { img?.withTintColor($0) } ?? img
    case .named(let n, _):
        let img = UIImage(named: n)
        if image.renderingMode == .template { return img?.withTintColor(_styleColor(ForegroundStyle(), env).uiColor) }
        return img
    case .ui(let u): return u
    }
}
