// isim SwiftUI: observable objects, more environment values, visual effects, GeometryReader,
// ScrollView/ScrollViewReader, LazyVGrid, overlay/offset/zIndex, gestures, button styles,
// UIViewRepresentable. Animations and transitions: see Animation.swift.
import UIKit
import isim_host
import Combine

// MARK: - Observable objects

/// Re-renders the graph when an object will change; one subscription per property position.
@MainActor func _observe<O: ObservableObject>(_ object: O, _ ctx: _Context, key: String) {
    let g = ctx.graph
    g.usedSubscriptions.insert(key)
    let id = ObjectIdentifier(object)
    if let s = g.subscriptions[key], s.id == id { return }
    let c = object.objectWillChange.sink { [weak g] _ in g?.invalidate() }
    g.subscriptions[key] = (id, AnyCancellable(c))
}

@propertyWrapper
public struct ObservedObject<ObjectType: ObservableObject>: DynamicProperty, _DynamicProperty {
    @dynamicMemberLookup
    public struct Wrapper {
        let root: ObjectType
        public subscript<Subject>(dynamicMember keyPath: ReferenceWritableKeyPath<ObjectType, Subject>) -> Binding<Subject> {
            let r = root
            return Binding(get: { r[keyPath: keyPath] }, set: { r[keyPath: keyPath] = $0 })
        }
    }
    public var wrappedValue: ObjectType
    public init(wrappedValue: ObjectType) { self.wrappedValue = wrappedValue }
    public init(initialValue: ObjectType) { wrappedValue = initialValue }
    public var projectedValue: Wrapper { Wrapper(root: wrappedValue) }
    func _install(_ ctx: _Context, label: String) { _observe(wrappedValue, ctx, key: ctx.path + "#" + label) }
}

@propertyWrapper
public struct StateObject<ObjectType: ObservableObject>: DynamicProperty, _DynamicProperty {
    final class Box { let make: () -> ObjectType; var storage: _StateStorage<ObjectType>?; var temp: ObjectType?; init(_ m: @escaping () -> ObjectType) { make = m } }
    let box: Box
    public init(wrappedValue thunk: @autoclosure @escaping () -> ObjectType) { box = Box(thunk) }
    public var wrappedValue: ObjectType {
        if let s = box.storage { return s.value }
        // read before the view was installed in the graph (SwiftUI warns about this): a temporary object
        if let t = box.temp { return t }
        let t = box.make(); box.temp = t; return t
    }
    public var projectedValue: ObservedObject<ObjectType>.Wrapper { ObservedObject.Wrapper(root: wrappedValue) }
    func _install(_ ctx: _Context, label: String) {
        let key = ctx.path + "#" + label
        if let s = ctx.graph.storage[key] as? _StateStorage<ObjectType> { box.storage = s }
        else { let s = _StateStorage(box.temp ?? box.make()); ctx.graph.storage[key] = s; box.storage = s }
        box.temp = nil
        ctx.graph.usedKeys.insert(key)
        _observe(box.storage!.value, ctx, key: key)
    }
}

@propertyWrapper
public struct EnvironmentObject<ObjectType: ObservableObject>: DynamicProperty, _DynamicProperty {
    @dynamicMemberLookup
    public struct Wrapper {
        let root: ObjectType
        public subscript<Subject>(dynamicMember keyPath: ReferenceWritableKeyPath<ObjectType, Subject>) -> Binding<Subject> {
            let r = root
            return Binding(get: { r[keyPath: keyPath] }, set: { r[keyPath: keyPath] = $0 })
        }
    }
    final class Box { var object: ObjectType? }
    let box = Box()
    public init() {}
    public var wrappedValue: ObjectType {
        guard let o = box.object else {
            fatalError("No ObservableObject of type \(ObjectType.self) found. A View.environmentObject(_:) for \(ObjectType.self) may be missing as an ancestor of this view.")
        }
        return o
    }
    public var projectedValue: Wrapper { Wrapper(root: wrappedValue) }
    func _install(_ ctx: _Context, label: String) {
        box.object = ctx.environment._objects[ObjectIdentifier(ObjectType.self)] as? ObjectType
        if let o = box.object { _observe(o, ctx, key: ctx.path + "#" + label) }
    }
}

struct _ObjectsKey: EnvironmentKey { static var defaultValue: [ObjectIdentifier: AnyObject] { [:] } }
extension EnvironmentValues {
    var _objects: [ObjectIdentifier: AnyObject] { get { self[_ObjectsKey.self] } set { self[_ObjectsKey.self] = newValue } }
}

extension View {
    public func environmentObject<T: ObservableObject>(_ object: T) -> some View {
        _env { $0._objects[ObjectIdentifier(T.self)] = object }
    }
    /// Calls action with each value the publisher emits (on the main thread).
    public func onReceive<P: Publisher>(_ publisher: P, perform action: @escaping (P.Output) -> Void) -> some View where P.Failure == Never {
        _modify { ctx, c in
            let g = ctx.graph, key = ctx.path + "#receive"
            g.usedSubscriptions.insert(key)
            let box: _ActionBox<P.Output>
            if let b = g.receiveActions[key] as? _ActionBox<P.Output> { box = b } else {
                box = _ActionBox<P.Output>()
                g.receiveActions[key] = box
                let sub = publisher.sink { v in
                    if Thread.isMainThread { MainActor.assumeIsolated { box.action?(v) } }
                    else { DispatchQueue.main.async { MainActor.assumeIsolated { box.action?(v) } } }
                }
                g.subscriptions[key] = (ObjectIdentifier(box), AnyCancellable(sub))
            }
            box.action = action
            return _resolve(c, ctx.child("rcv"))
        }
    }
}
final class _ActionBox<T> { var action: ((T) -> Void)? }

// MARK: - More environment values

public enum ScenePhase: Comparable, Hashable, Sendable { case background, inactive, active }
public enum UserInterfaceSizeClass: Hashable, Sendable { case compact, regular }
public enum LayoutDirection: Hashable, CaseIterable, Sendable { case leftToRight, rightToLeft }

struct _ScenePhaseKey: EnvironmentKey { static var defaultValue: ScenePhase { .active } }
struct _HSizeClassKey: EnvironmentKey { static var defaultValue: UserInterfaceSizeClass? { .compact } }
struct _VSizeClassKey: EnvironmentKey { static var defaultValue: UserInterfaceSizeClass? { .regular } }
struct _LayoutDirectionKey: EnvironmentKey { static var defaultValue: LayoutDirection { .leftToRight } }
struct _DisplayScaleKey: EnvironmentKey { static var defaultValue: CGFloat { 2 } }
struct _ButtonStyleKey: EnvironmentKey { static var defaultValue: _AnyButtonStyle? { nil } }
struct _InterpolationKey: EnvironmentKey { static var defaultValue: Image.Interpolation? { nil } }

extension EnvironmentValues {
    public var scenePhase: ScenePhase { get { self[_ScenePhaseKey.self] } set { self[_ScenePhaseKey.self] = newValue } }
    public var horizontalSizeClass: UserInterfaceSizeClass? { get { self[_HSizeClassKey.self] } set { self[_HSizeClassKey.self] = newValue } }
    public var verticalSizeClass: UserInterfaceSizeClass? { get { self[_VSizeClassKey.self] } set { self[_VSizeClassKey.self] = newValue } }
    public var layoutDirection: LayoutDirection { get { self[_LayoutDirectionKey.self] } set { self[_LayoutDirectionKey.self] = newValue } }
    public var displayScale: CGFloat { get { self[_DisplayScaleKey.self] } set { self[_DisplayScaleKey.self] = newValue } }
    var _buttonStyle: _AnyButtonStyle? { get { self[_ButtonStyleKey.self] } set { self[_ButtonStyleKey.self] = newValue } }
}

/// Environment values that come from the device / app state, set by the graph at each render.
/// iOS 17: an environment key bridged to a UIKit trait. A hosting controller's views read it from the hosting view's
/// traits until a view sets it in the environment (isim: UIKit to SwiftUI only; `write(to:value:)` is not called)
public protocol UITraitBridgedEnvironmentKey: EnvironmentKey {
    static func read(from traitCollection: UITraitCollection) -> Self.Value
    static func write(to mutableTraits: inout any UIMutableTraits, value: Self.Value)
}
func _bridgedTraitValue<K: EnvironmentKey>(_ key: K.Type, _ traits: AnyObject?) -> K.Value? {
    guard let t = traits as? UITraitCollection, let b = key as? any UITraitBridgedEnvironmentKey.Type else { return nil }
    return b._isimRead(t) as? K.Value
}
extension UITraitBridgedEnvironmentKey {
    static func _isimRead(_ t: UITraitCollection) -> Any { read(from: t) }
}

/// The scene phase: from the application's state, and between the lifecycle notifications (Graph.swift sets
/// `_scenePhaseOverride`) the inactive step UIKit passes through: active -> inactive -> background on the way out,
/// background -> inactive -> active on the way back, as SwiftUI reports on iOS.
@MainActor var _scenePhaseOverride: ScenePhase?
@MainActor func _currentScenePhase() -> ScenePhase {
    if let p = _scenePhaseOverride { return p }
    switch UIApplication.shared.applicationState {
    case .active: return .active
    case .inactive: return .inactive
    default: return .background
    }
}
@MainActor func _systemEnvironment(_ env: inout EnvironmentValues, traits: UITraitCollection) {
    env._traits = traits
    env.horizontalSizeClass = traits.horizontalSizeClass == .regular ? .regular : .compact
    env.verticalSizeClass = traits.verticalSizeClass == .compact ? .compact : .regular
    env.displayScale = UIScreen.main.scale
    env.scenePhase = _currentScenePhase()
    // the app's direction (its localization, Xcode's right-to-left pseudolanguage, ISIM_LAYOUT_DIRECTION), like UIKit's
    env.layoutDirection = UIApplication.shared.userInterfaceLayoutDirection == .rightToLeft ? .rightToLeft : .leftToRight
}

public struct UnitPoint: Hashable, Sendable {
    public var x: CGFloat, y: CGFloat
    public init(x: CGFloat, y: CGFloat) { self.x = x; self.y = y }
    public init() { x = 0; y = 0 }
    public static let zero = UnitPoint(x: 0, y: 0), center = UnitPoint(x: 0.5, y: 0.5)
    public static let leading = UnitPoint(x: 0, y: 0.5), trailing = UnitPoint(x: 1, y: 0.5)
    public static let top = UnitPoint(x: 0.5, y: 0), bottom = UnitPoint(x: 0.5, y: 1)
    public static let topLeading = UnitPoint(x: 0, y: 0), topTrailing = UnitPoint(x: 1, y: 0)
    public static let bottomLeading = UnitPoint(x: 0, y: 1), bottomTrailing = UnitPoint(x: 1, y: 1)
}

public struct Angle: Hashable, Comparable, Sendable {
    public var radians: Double
    public var degrees: Double { get { radians * 180 / .pi } set { radians = newValue * .pi / 180 } }
    public init() { radians = 0 }
    public init(radians: Double) { self.radians = radians }
    public init(degrees: Double) { radians = degrees * .pi / 180 }
    public static func radians(_ r: Double) -> Angle { Angle(radians: r) }
    public static func degrees(_ d: Double) -> Angle { Angle(degrees: d) }
    public static let zero = Angle()
    public static func < (a: Angle, b: Angle) -> Bool { a.radians < b.radians }
    public static func + (a: Angle, b: Angle) -> Angle { Angle(radians: a.radians + b.radians) }
    public static func - (a: Angle, b: Angle) -> Angle { Angle(radians: a.radians - b.radians) }
    public static prefix func - (a: Angle) -> Angle { Angle(radians: -a.radians) }
}

@propertyWrapper
/// A namespace for matched geometry: the same ID on every update of the view that declares it (kept in its state).
public struct Namespace: DynamicProperty, Sendable, _DynamicProperty {
    public struct ID: Hashable, Sendable { let value: Int }
    nonisolated(unsafe) static var next = 0
    final class Box: @unchecked Sendable { var id: ID; init(_ id: ID) { self.id = id } }
    let id: ID
    let box: Box
    public init() { Namespace.next += 1; id = ID(value: Namespace.next); box = Box(id) }
    public var wrappedValue: ID { box.id }
    func _install(_ ctx: _Context, label: String) {
        let key = ctx.path + "#" + label
        ctx.graph.usedKeys.insert(key)
        if let kept = ctx.graph.storage[key] as? Box { box.id = kept.id } else { ctx.graph.storage[key] = Box(box.id) }
    }
}

extension View {
    /// The system gestures from these edges (the home swipe from the bottom) need a second swipe while this view is
    /// shown; the first goes to the app (adapted: isim's device shell).
    public func defersSystemGestures(on edges: Edge.Set) -> some View {
        let bits = Int32(edges.rawValue)          // Edge.Set bits match UIRectEdge (top 1, leading 2, bottom 4, trailing 8)
        return _modify { ctx, c in
            _systemOverlayToken(ctx, "#defer") { isim_set_deferred_system_edges(bits) } reset: { isim_set_deferred_system_edges(0) }
            return _resolve(c, ctx.child("dsg"))
        }
    }
    /// `.hidden`: the home indicator fades out 2 s after the last touch and comes back when the screen is touched.
    public func persistentSystemOverlays(_ visibility: Visibility) -> some View {
        let hide: Int32 = visibility == .hidden ? 1 : 0
        return _modify { ctx, c in
            _systemOverlayToken(ctx, "#overlays") { isim_set_home_indicator_autohide(hide) } reset: { isim_set_home_indicator_autohide(0) }
            return _resolve(c, ctx.child("pso"))
        }
    }
    public func statusBarHidden(_ hidden: Bool = true) -> some View {
        _modify { ctx, c in
            ctx.graph.postRender.append { UIApplication.shared._isim_setStatusBarHidden(hidden) }
            return _resolve(c, ctx.child("sb"))
        }
    }
    public func monospacedDigit() -> some View { _env { $0._textStyle.tabularDigits = true } }
    /// Plays haptic feedback when `trigger` changes (adapted: like the iOS Simulator there are no haptics; UIKit's
    /// feedback generators run and log "isim: haptic …").
    public func sensoryFeedback<T: Equatable>(_ feedback: SensoryFeedback, trigger: T) -> some View {
        onChange(of: trigger) { (_: T, _: T) in feedback._play() }
    }
    public func sensoryFeedback<T: Equatable>(_ feedback: SensoryFeedback, trigger: T, condition: @escaping (T, T) -> Bool) -> some View {
        onChange(of: trigger) { (old: T, new: T) in if condition(old, new) { feedback._play() } }
    }
    public func sensoryFeedback<T: Equatable>(trigger: T, _ feedback: @escaping (T, T) -> SensoryFeedback?) -> some View {
        onChange(of: trigger) { (old: T, new: T) in feedback(old, new)?._play() }
    }
    /// How changed text (and symbols) animate in an animated update: `.numericText()` rolls the text up (down when
    /// counting down), `.opacity` / `.interpolate` cross-fade, `.symbolEffect` scales symbols in (adapted).
    public func contentTransition(_ t: ContentTransition) -> some View { _env { $0._contentTransition = t } }
}
/// Applies a system setting while the view is shown; resets it when the view goes away (the token leaves the storage).
final class _SystemSettingToken: _AnyStorage {
    var reset: (() -> Void)?
    deinit { reset?() }
}
@MainActor func _systemOverlayToken(_ ctx: _Context, _ suffix: String, apply: @escaping () -> Void, reset: @escaping () -> Void) {
    let key = ctx.path + suffix
    let t = ctx.graph.storage[key] as? _SystemSettingToken ?? _SystemSettingToken()
    t.reset = reset
    ctx.graph.storage[key] = t
    ctx.graph.usedKeys.insert(key)
    ctx.graph.postRender.append { apply() }
}
public struct MatchedGeometryProperties: OptionSet, Sendable {
    public let rawValue: UInt32
    public init(rawValue: UInt32) { self.rawValue = rawValue }
    public static let position = MatchedGeometryProperties(rawValue: 1), size = MatchedGeometryProperties(rawValue: 2), frame = MatchedGeometryProperties(rawValue: 3)
}
public struct SensoryFeedback: Equatable, Sendable {
    let id: Int
    var weight = 1, intensity = 1.0
    init(id: Int) { self.id = id }
    public static let success = SensoryFeedback(id: 1), warning = SensoryFeedback(id: 2), error = SensoryFeedback(id: 3)
    public static let selection = SensoryFeedback(id: 4), impact = SensoryFeedback(id: 5)
    public static let increase = SensoryFeedback(id: 6), decrease = SensoryFeedback(id: 7), start = SensoryFeedback(id: 8), stop = SensoryFeedback(id: 9)
    public static let alignment = SensoryFeedback(id: 10), levelChange = SensoryFeedback(id: 11)
    @available(iOS 17.5, *) public static let pathComplete = SensoryFeedback(id: 12)
    public static func impact(weight: Weight = .medium, intensity: Double = 1.0) -> SensoryFeedback { var f = SensoryFeedback(id: 5); f.weight = weight.id; f.intensity = intensity; return f }
    public static func impact(flexibility: Flexibility, intensity: Double = 1.0) -> SensoryFeedback { var f = SensoryFeedback(id: 5); f.weight = flexibility.id; f.intensity = intensity; return f }
    public struct Weight: Equatable, Sendable { let id: Int; public static let light = Weight(id: 0), medium = Weight(id: 1), heavy = Weight(id: 2) }
    public struct Flexibility: Equatable, Sendable { let id: Int; public static let rigid = Flexibility(id: 4), solid = Flexibility(id: 1), soft = Flexibility(id: 3) }
    /// The matching UIKit feedback generator (logged by isim's UIKit).
    @MainActor func _play() {
        switch id {
        case 1: UINotificationFeedbackGenerator().notificationOccurred(.success)
        case 2: UINotificationFeedbackGenerator().notificationOccurred(.warning)
        case 3: UINotificationFeedbackGenerator().notificationOccurred(.error)
        case 4, 6, 7, 10, 11: UISelectionFeedbackGenerator().selectionChanged()
        default:
            let style: UIImpactFeedbackGenerator.FeedbackStyle = weight == 0 ? .light : weight == 2 ? .heavy : weight == 3 ? .soft : weight == 4 ? .rigid : .medium
            UIImpactFeedbackGenerator(style: style).impactOccurred(intensity: CGFloat(intensity))
        }
    }
}
public struct ContentTransition: Equatable, Sendable {
    let id: Int
    var countsDown = false
    init(id: Int) { self.id = id }
    public static let identity = ContentTransition(id: 0), opacity = ContentTransition(id: 1), interpolate = ContentTransition(id: 2)
    public static func numericText(countsDown: Bool = false) -> ContentTransition { var t = ContentTransition(id: 3); t.countsDown = countsDown; return t }
    /// iOS 17: the direction follows the value (up when it grows).
    public static func numericText(value: Double) -> ContentTransition { var t = ContentTransition(id: 3); t.value = value; return t }
    var value: Double?
    public static var symbolEffect: ContentTransition { ContentTransition(id: 4) }
}
struct _ContentTransitionKey: EnvironmentKey { static var defaultValue: ContentTransition? { nil } }
extension EnvironmentValues { var _contentTransition: ContentTransition? { get { self[_ContentTransitionKey.self] } set { self[_ContentTransitionKey.self] = newValue } } }
/// Plays a content transition from the view's current look (a snapshot) to its new content; true if it did.
@MainActor func _playContentTransition(_ v: UIView, _ t: ContentTransition, down: Bool) {
    guard v.window != nil, UIView.inheritedAnimationDuration > 0, t.id != 0, let sup = v.superview,
          let snap = v.snapshotView(afterScreenUpdates: false) else { return }
    snap.frame = v.frame; snap.isUserInteractionEnabled = false
    sup.insertSubview(snap, aboveSubview: v)
    let h = v.bounds.height / 2
    let alpha = v.alpha, transform = v.transform
    UIView.performWithoutAnimation {
        switch t.id {
        case 3: v.transform = transform.translatedBy(x: 0, y: down ? -h : h); v.alpha = 0
        case 4: v.transform = transform.scaledBy(x: 0.4, y: 0.4); v.alpha = 0
        default: v.alpha = 0
        }
    }
    v.transform = transform; v.alpha = alpha
    snap.alpha = 0
    if t.id == 3 { snap.transform = CGAffineTransform(translationX: 0, y: down ? h : -h) }
    if t.id == 4 { snap.transform = CGAffineTransform(scaleX: 0.4, y: 0.4) }
    DispatchQueue.main.asyncAfter(deadline: .now() + UIView.inheritedAnimationDuration + 0.05) { snap.removeFromSuperview() }
}

// MARK: - Visual effects (transforms on the view)

/// Scale/rotation/offset/flip of a child, applied as a view transform (layout is unaffected, as in SwiftUI).
final class _EffectNode: _WrapperNode {
    var scale = CGSize(width: 1, height: 1), scaleAnchor = UnitPoint.center
    var rotation = 0.0, rotationAnchor = UnitPoint.center
    var hitTesting = true
    var shadow: (UIColor, CGFloat, CGFloat, CGFloat)?
    override var layoutPriority: Double { child.layoutPriority }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { child.sizeThatFits(p) }
    override func place(_ rect: CGRect) { frame = rect; child.place(CGRect(origin: .zero, size: rect.size)) }
    var transform: CGAffineTransform {
        // transforms about an anchor, expressed about the view's center (UIKit's transform origin)
        let s = frame.size
        func about(_ a: UnitPoint, _ m: CGAffineTransform) -> CGAffineTransform {
            let dx = (a.x - 0.5) * s.width, dy = (a.y - 0.5) * s.height
            return CGAffineTransform(translationX: -dx, y: -dy).concatenating(m).concatenating(CGAffineTransform(translationX: dx, y: dy))
        }
        var t = CGAffineTransform.identity
        if scale != CGSize(width: 1, height: 1) { t = t.concatenating(about(scaleAnchor, CGAffineTransform(scaleX: scale.width, y: scale.height))) }
        if rotation != 0 { t = t.concatenating(about(rotationAnchor, CGAffineTransform(rotationAngle: rotation))) }
        return t
    }
    override func mountView(_ g: _Graph) -> UIView {
        let v = g.view(viewKey) { _PassthroughView() }
        v.transform = transform
        v.isUserInteractionEnabled = hitTesting
        if let (c, r, x, y) = shadow {
            v.layer.shadowColor = c.cgColor; v.layer.shadowOpacity = 1; v.layer.shadowRadius = r; v.layer.shadowOffset = CGSize(width: x, height: y)
        }
        return v
    }
}

final class _OffsetNode: _WrapperNode {
    let dx: CGFloat, dy: CGFloat
    init(path: String, dx: CGFloat, dy: CGFloat, child: _Node) { self.dx = dx; self.dy = dy; super.init(path: path, child: child) }
    override var layoutPriority: Double { child.layoutPriority }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { child.sizeThatFits(p) }
    // The offset moves this node's own view, so the content is drawn and hit-tested at the new position.
    private var origin = CGPoint.zero
    override func place(_ rect: CGRect) {
        origin = rect.origin
        frame = rect.offsetBy(dx: dx, dy: dy)
        child.place(CGRect(origin: .zero, size: rect.size))
    }
    // Apply the offset after placing the view on screen. At half pixels, adding
    // it in local coordinates can round the other way. Respect any later placement
    // (such as right-to-left mirroring) on the affected axis.
    func screenOrigin(in parent: CGPoint) -> CGPoint {
        CGPoint(x: frame.minX == origin.x + dx ? (parent.x + origin.x) + dx : parent.x + frame.minX,
                y: frame.minY == origin.y + dy ? (parent.y + origin.y) + dy : parent.y + frame.minY)
    }
}

extension View {
    public func scaleEffect(_ s: CGFloat, anchor: UnitPoint = .center) -> some View { scaleEffect(x: s, y: s, anchor: anchor) }
    public func scaleEffect(_ s: CGSize, anchor: UnitPoint = .center) -> some View { scaleEffect(x: s.width, y: s.height, anchor: anchor) }
    public func scaleEffect(x: CGFloat = 1, y: CGFloat = 1, anchor: UnitPoint = .center) -> some View {
        _modify { ctx, c in let e = _EffectNode(path: ctx.path, child: _resolve(c, ctx.child("fx"))); e.scale = CGSize(width: x, height: y); e.scaleAnchor = anchor; return e }
    }
    public func rotationEffect(_ a: Angle, anchor: UnitPoint = .center) -> some View {
        _modify { ctx, c in let e = _EffectNode(path: ctx.path, child: _resolve(c, ctx.child("fx"))); e.rotation = a.radians; e.rotationAnchor = anchor; return e }
    }
    public func offset(x: CGFloat = 0, y: CGFloat = 0) -> some View {
        _modify { ctx, c in _OffsetNode(path: ctx.path, dx: x, dy: y, child: _resolve(c, ctx.child("off"))) }
    }
    public func offset(_ s: CGSize) -> some View { offset(x: s.width, y: s.height) }
    public func allowsHitTesting(_ enabled: Bool) -> some View {
        _modify { ctx, c in let e = _EffectNode(path: ctx.path, child: _resolve(c, ctx.child("hit"))); e.hitTesting = enabled; return e }
    }
    public func zIndex(_ value: Double) -> some View {
        _modify { ctx, c in
            // A trait on a Group or ForEach applies to each sibling. Wrapping the
            // group in a new view would turn its contents into a separate layout.
            let node = _resolve(c, ctx.child("z"))
            for item in _flatten([node]) { item.stackingOrder = value.isNaN ? 0 : value }
            return node
        }
    }
    // shadow, blur and colour filters: VisualEffects.swift
    public func flipsForRightToLeftLayoutDirection(_ enabled: Bool) -> some View {
        _modify { ctx, c in
            let e = _EffectNode(path: ctx.path, child: _resolve(c, ctx.child("flip")))
            if enabled && ctx.environment.layoutDirection == .rightToLeft { e.scale = CGSize(width: -1, height: 1) }
            return e
        }
    }
}
public enum BlendMode: Sendable { case normal, multiply, screen, overlay, darken, lighten, colorDodge, colorBurn, softLight, hardLight, difference, exclusion, hue, saturation, color, luminosity, sourceAtop, destinationOver, destinationOut, plusDarker, plusLighter }

// MARK: - Overlay

final class _OverlayNode: _WrapperNode {
    let overlay: _Node, alignment: Alignment
    init(path: String, child: _Node, overlay: _Node, alignment: Alignment) {
        self.overlay = overlay; self.alignment = alignment
        super.init(path: path, child: child)
        children.append(overlay)
    }
    override var layoutPriority: Double { child.layoutPriority }
    override func textHeight(fitting height: CGFloat) -> CGFloat? { child.textHeight(fitting: height) }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { child.sizeThatFits(p) }
    override func place(_ rect: CGRect) {
        frame = rect
        child.place(CGRect(origin: .zero, size: rect.size))
        overlay.place(_align(_sizeIn(rect.size, overlay), in: CGRect(origin: .zero, size: rect.size), alignment))
    }
    override func mountChildren(_ g: _Graph, in view: UIView) { g.mount(child, in: view, order: 0); g.mount(overlay, in: view, order: 1) }
}

extension View {
    public func overlay<V: View>(alignment: Alignment = .center, @ViewBuilder content: () -> V) -> some View {
        let o = content()
        return _modify { ctx, c in _OverlayNode(path: ctx.path, child: _resolve(c, ctx.child("ov")), overlay: _resolve(o, ctx.child("ovc")), alignment: alignment) }
    }
    /// deprecated on Apple; disfavored so `overlay(Color.x)` picks the ShapeStyle variant, as on iOS
    @_disfavoredOverload public func overlay<V: View>(_ overlay: V, alignment: Alignment = .center) -> some View { self.overlay(alignment: alignment) { overlay } }
    public func overlay<S: ShapeStyle>(_ style: S, ignoresSafeAreaEdges edges: Edge.Set = .all) -> some View { overlay { Rectangle().fill(style) } }
    public func background<S: ShapeStyle, T: Shape>(_ style: S, in shape: T, fillStyle: FillStyle = FillStyle()) -> some View {
        let kind = (shape as? _ShapeInfo)?._kind ?? .rect
        return _modify { ctx, c in
            let bg: _Node = (style as? Material).map { _MaterialNode(path: ctx.path + "/bgs", kind: kind, material: $0) }
                ?? _styleBackgroundNode(style, shape: shape, ctx, fillStyle: fillStyle)
                ?? _ShapeNode(path: ctx.path + "/bgs", kind: kind, color: _color(of: style, ctx.environment))
            return _BackgroundNode(path: ctx.path, color: nil, cornerRadius: 0, background: bg, child: _resolve(c, ctx.child("b")._over(style)))
        }
    }
    @_disfavoredOverload public func background<V: View>(_ v: V, alignment: Alignment = .center) -> some View { background(alignment: alignment) { v } }
    // mask: VisualEffects.swift
}
func _innerShape(_ v: Any) -> _ShapeKind? {
    if let s = v as? _ShapeInfo { return s._kind }
    let m = Mirror(reflecting: v)
    for c in m.children { if let k = _innerShape(c.value) { return k } }
    return nil
}
public struct FillStyle: Equatable, Sendable {
    public var isEOFilled: Bool, isAntialiased: Bool
    public init(eoFill: Bool = false, antialiased: Bool = true) { isEOFilled = eoFill; isAntialiased = antialiased }
}

// MARK: - GeometryReader

public struct GeometryProxy {
    public let size: CGSize
    let _safe: EdgeInsets
    let globalFrame: CGRect
    /// live frames from the view (visualEffect / scrollTransition, Geometry+Spaces.swift); nil: from `globalFrame`
    var _space: ((CoordinateSpace) -> CGRect?)? = nil
    init(size: CGSize, safeAreaInsets: EdgeInsets, globalFrame: CGRect, _space: ((CoordinateSpace) -> CGRect?)? = nil) {
        self.size = size; _safe = safeAreaInsets; self.globalFrame = globalFrame; self._space = _space
    }
    public func frame(in space: CoordinateSpace) -> CGRect {
        if let f = _space, let r = f(space) { return r }
        switch space { case .local: return CGRect(origin: .zero, size: size); default: return globalFrame }
    }
    /// How far the view reaches into the window's unsafe area (0 for views inside the safe area).
    public var safeAreaInsets: EdgeInsets {
        guard let f = _space?(.global), let s = MainActor.assumeIsolated({ _windowSafeRect() }) else { return _safe }
        return EdgeInsets(top: max(0, min(f.height, s.minY - f.minY)), leading: max(0, min(f.width, s.minX - f.minX)),
                          bottom: max(0, min(f.height, f.maxY - s.maxY)), trailing: max(0, min(f.width, f.maxX - s.maxX)))
    }
}
/// The key window's safe area, in window coordinates.
@MainActor func _windowSafeRect() -> CGRect? {
    guard let w = UIApplication.shared.windows.first(where: { $0.isKeyWindow }) ?? UIApplication.shared.windows.first else { return nil }
    return w.bounds.inset(by: w.safeAreaInsets)
}
public enum CoordinateSpace: Hashable, @unchecked Sendable {     /* (AnyHashable is not Sendable) */
    case global, local
    case named(AnyHashable)
}
// coordinateSpace(name:): Geometry+Spaces.swift

public struct GeometryReader<Content: View>: View, _PrimitiveView {
    let content: (GeometryProxy) -> Content
    public init(@ViewBuilder content: @escaping (GeometryProxy) -> Content) { self.content = content }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        let make = content
        return _GeometryNode(path: ctx.path, ctx: ctx.child("geo")) { proxy, cctx in _resolve(make(proxy), cctx) }
    }
}
/// Takes all proposed space; resolves its content when it is placed (the size is known then).
final class _GeometryNode: _Node {
    let ctx: _Context
    let build: (GeometryProxy, _Context) -> _Node
    init(path: String, ctx: _Context, build: @escaping (GeometryProxy, _Context) -> _Node) {
        self.ctx = ctx; self.build = build
        super.init(path: path, children: [])
    }
    override var transparent: Bool { false }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { CGSize(width: min(p.width ?? 10, 1e6), height: min(p.height ?? 10, 1e6)) }
    override func place(_ rect: CGRect) {
        frame = rect
        let g = ctx.graph, key = viewKey, local = CGRect(origin: .zero, size: rect.size)
        let proxy = GeometryProxy(size: rect.size, safeAreaInsets: EdgeInsets(), globalFrame: rect,
                                  _space: { [weak g] s in g?.geometryFrame(key, s, fallback: { if case .local = s { return local }; return rect }()) })
        let node = build(proxy, ctx)
        children = [node]
        // content is placed at the top-leading corner, like SwiftUI's GeometryReader
        node.place(CGRect(origin: .zero, size: _sizeIn(rect.size, node)))
    }
}

// MARK: - ScrollView & ScrollViewReader

public struct ScrollView<Content: View>: View, _PrimitiveView {
    let axes: Axis.Set, showsIndicators: Bool, content: Content
    public init(_ axes: Axis.Set = .vertical, showsIndicators: Bool = true, @ViewBuilder content: () -> Content) {
        self.axes = axes; self.showsIndicators = showsIndicators; self.content = content()
    }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        // content margins and scroll behaviours: Scroll+Paging.swift
        _makeScrollNode(axes: axes, indicators: showsIndicators, ctx) { _resolve(content, $0) }
    }
}
final class _ScrollNode: _WrapperNode {
    let axes: Axis.Set, indicators: Bool
    var contentSize = CGSize.zero
    /// content insets from an enclosing safeAreaInset / safeAreaPadding, indicator insets from contentMargins
    var extraInsets = UIEdgeInsets.zero, indicatorMargins = UIEdgeInsets.zero
    /// from the bars it runs under (_runUnderBars)
    var barInsets = UIEdgeInsets.zero
    var tracksTitle = false
    init(path: String, axes: Axis.Set, indicators: Bool, child: _Node) {
        self.axes = axes; self.indicators = indicators
        super.init(path: path, child: child)
        stackingOrder = 0                         // scroll content belongs to its own container
    }
    func contentProposal(_ p: _Proposal) -> _Proposal {
        _Proposal(width: axes.contains(.horizontal) ? nil : p.width, height: axes.contains(.vertical) ? nil : p.height)
    }
    var options = _ScrollOptions()
    override func sizeThatFits(_ p: _Proposal) -> CGSize {
        _containerSizes.append(CGSize(width: min(p.width ?? 1e6, 1e6), height: min(p.height ?? 1e6, 1e6)))
        defer { _containerSizes.removeLast() }
        let c = child.sizeThatFits(contentProposal(p))
        // like SwiftUI: a scroll view takes the proposed space (content narrower than it is centered)
        return CGSize(width: min(p.width ?? c.width, 1e6), height: min(p.height ?? c.height, 1e6))
    }
    override func place(_ rect: CGRect) {
        frame = rect
        _containerSizes.append(rect.size)
        defer { _containerSizes.removeLast() }
        var s = child.sizeThatFits(contentProposal(_Proposal(width: rect.width, height: rect.height)))
        let natural = s
        if !axes.contains(.horizontal) { s.width = rect.width }
        if !axes.contains(.vertical) { s.height = rect.height }
        s.width = max(s.width, axes.contains(.horizontal) ? 0 : rect.width)
        // defaultScrollAnchor(for: .alignment): content smaller than the scroll view sits at the anchor
        var origin = CGPoint.zero, size = s, placed = s
        if let a = options.anchor.alignment {
            if natural.width < rect.width { origin.x = (rect.width - natural.width) * a.x; placed.width = natural.width; size.width = rect.width }
            if natural.height < rect.height { origin.y = (rect.height - natural.height) * a.y; placed.height = natural.height; size.height = rect.height }
        }
        contentSize = size
        child.place(CGRect(origin: origin, size: placed))
    }
    override func mountView(_ g: _Graph) -> UIView {
        let v = g.view(viewKey) { _SUIScrollView(frame: .zero) }
        // Children register their current pins on mount. The scroll view may no longer run under the title.
        v.pinGroups.removeAll(keepingCapacity: true)
        if !tracksTitle, v.titleExtent > 0 {
            v.titleExtent = 0
            v._setBarStops(nil, title: 0)
        }
        v.showsVerticalScrollIndicator = indicators
        v.showsHorizontalScrollIndicator = indicators
        v.alwaysBounceVertical = axes.contains(.vertical)
        v.alwaysBounceHorizontal = axes.contains(.horizontal)
        if v.contentSize != contentSize { v.contentSize = contentSize }
        v.barInsets = barInsets
        var ci = extraInsets.adding(barInsets)
        if v.behavior?.refresher?.refreshing == true { ci.top += 50 }          // (the pull-to-refresh spinner's room)
        v._setInsets(ci)
        let ind = indicatorMargins.adding(extraInsets).adding(barInsets)
        if v.verticalScrollIndicatorInsets != ind { v.verticalScrollIndicatorInsets = ind; v.horizontalScrollIndicatorInsets = ind }
        _applyScrollOptions(self, v, g)
        return v
    }
}
final class _SUIScrollView: UIScrollView {
    var behavior: _ScrollBehavior?           // paging / view-aligned snapping, scroll position (Scroll+Paging.swift)
    /// defaultScrollAnchor and scrollIndicatorsFlash (Scroll+Position.swift): the content size last anchored, the last
    /// flash trigger value, whether the appearance flash happened
    var anchoredSize: CGSize?
    /// the height of the large title that scrolls away with the content
    var titleExtent: CGFloat = 0
    var barInsets = UIEdgeInsets.zero
    var flashValue: Any?
    var flashedOnAppear = false
    /// pinned section headers / footers of the lazy stacks and grids inside (Lazy+Pinned.swift)
    var pinGroups: [ObjectIdentifier: _PinGroup] = [:]
    override var bounds: CGRect { didSet { if !pinGroups.isEmpty && bounds.origin != oldValue.origin { applyPins() } } }
    override init(frame: CGRect) { super.init(frame: frame); backgroundColor = .clear; contentInsetAdjustmentBehavior = .never }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
}

public struct ScrollViewProxy {
    weak var graph: _Graph?
    public func scrollTo<ID: Hashable>(_ id: ID, anchor: UnitPoint? = nil) {
        MainActor.assumeIsolated {
            guard let v = graph?.idViews["\(id)"] else { NSLog("isim SwiftUI: scrollTo(%@): no view with that id", "\(id)"); return }
            var s: UIView? = v.superview
            while let x = s, !(x is UIScrollView) { s = x.superview }
            guard let sv = s as? UIScrollView else { return }
            let r = v.convert(v.bounds, to: sv)
            // A layout correction preserves momentum. An explicit scrollTo
            // must stop the previous flick at the requested anchor.
            sv.setContentOffset(sv._offset(placing: r, at: anchor ?? .center), animated: false)
        }
    }
}
public struct ScrollViewReader<Content: View>: View, _PrimitiveView {
    let content: (ScrollViewProxy) -> Content
    public init(@ViewBuilder content: @escaping (ScrollViewProxy) -> Content) { self.content = content }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node { _resolve(content(ScrollViewProxy(graph: ctx.graph)), ctx.child("reader")) }
}
extension View {
    // scrollIndicators, scrollDisabled, scrollBounceBehavior: Scroll+Paging.swift
}
public struct ScrollIndicatorVisibility: Sendable { let id: Int; public static let automatic = Self(id: 0), visible = Self(id: 1), hidden = Self(id: 2), never = Self(id: 3) }
public struct ScrollBounceBehavior: Sendable { let id: Int; public static let automatic = Self(id: 0), always = Self(id: 1), basedOnSize = Self(id: 2) }

/// Records the view for an explicit .id(...) (ScrollViewReader looks views up by id).
final class _IDNode: _WrapperNode {
    let idTag: String
    init(path: String, tag: String, child: _Node) { self.idTag = tag; super.init(path: path, child: child) }
    override var layoutPriority: Double { child.layoutPriority }
    override var isSpacer: Bool { child.isSpacer }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { child.sizeThatFits(p) }
    override func place(_ rect: CGRect) { frame = rect; child.place(CGRect(origin: .zero, size: rect.size)) }
    override func mountView(_ g: _Graph) -> UIView { let v = g.view(viewKey) { _PassthroughView() }; g.idViews[idTag] = v; return v }
}

// MARK: - Grids

public struct GridItem: Sendable {
    public enum Size: Sendable {
        case fixed(CGFloat)
        case flexible(minimum: CGFloat = 10, maximum: CGFloat = .infinity)
        case adaptive(minimum: CGFloat, maximum: CGFloat = .infinity)
    }
    public var size: Size
    public var spacing: CGFloat?
    public var alignment: Alignment?
    public init(_ size: Size = .flexible(), spacing: CGFloat? = nil, alignment: Alignment? = nil) {
        self.size = size; self.spacing = spacing; self.alignment = alignment
    }
}

// LazyVGrid, LazyVStack, LazyHStack: Lazy+Pinned.swift

// ProgressView: see Controls+More.swift

// MARK: - Gestures: Gestures.swift

// MARK: - Button styles

public struct ButtonStyleConfiguration {
    public struct Label: View, _PrimitiveView {
        let make: @MainActor (_Context) -> _Node
        public var body: Never { fatalError() }
        func _makeNode(_ ctx: _Context) -> _Node { make(ctx) }
    }
    public let role: ButtonRole?
    public let label: Label
    public let isPressed: Bool
}
@MainActor @preconcurrency public protocol ButtonStyle {
    associatedtype Body: View
    typealias Configuration = ButtonStyleConfiguration
    @ViewBuilder @MainActor func makeBody(configuration: Configuration) -> Body
}
struct _AnyButtonStyle {
    let make: @MainActor (ButtonStyleConfiguration) -> any View
    var contentOnly = false             // takes touches only where the label is (_takesTouch): plain buttons and an app's own style
    var centers = true                  // the lines of the label's text; plain buttons and an app's own style leave them alone
    var tintsLabel = false              // a borderless button takes its tint even without a border
}
extension View {
    public func buttonStyle<S: ButtonStyle>(_ style: S) -> some View {
        _env { $0._primitiveButtonStyle = nil; $0._buttonStyle = _AnyButtonStyle(make: { style.makeBody(configuration: $0) }, contentOnly: true, centers: !_isimGlassLook) }
    }
}
/// The built-in styles are primitive styles, as on iOS. Applied with `.buttonStyle(_:)` they draw through the
/// ButtonStyle path (`_look`), so the button keeps its pressed state; called directly (`makeBody(configuration:)`,
/// from an app's own PrimitiveButtonStyle) they build a Button that draws the same way.
protocol _BuiltinButtonStyle { var _look: _AnyButtonStyle? { get } }
extension _BuiltinButtonStyle {
    func _button(_ c: PrimitiveButtonStyleConfiguration) -> _LookButton { _LookButton(configuration: c, look: _look) }
}
struct _LookButton: View {
    let configuration: PrimitiveButtonStyleConfiguration, look: _AnyButtonStyle?
    var body: some View {
        let c = configuration, look = look
        Button(role: c.role, action: c.trigger) { c.label }._env { $0._buttonStyle = look }   // nil: the default button
    }
}
/// The plain and borderless look: the label, dimmed while pressed.
@MainActor func _dimmedLabel(_ c: ButtonStyleConfiguration) -> some View { c.label.opacity(c.isPressed ? 0.25 : 1) }
public struct PlainButtonStyle: PrimitiveButtonStyle, _BuiltinButtonStyle {
    public init() {}
    public func makeBody(configuration: Configuration) -> some View { _button(configuration) }
    var _look: _AnyButtonStyle? { _AnyButtonStyle(make: { _dimmedLabel($0) }, contentOnly: true, centers: !_isimGlassLook) }
}
public struct BorderlessButtonStyle: PrimitiveButtonStyle, _BuiltinButtonStyle {
    public init() {}
    public func makeBody(configuration: Configuration) -> some View { _button(configuration) }
    var _look: _AnyButtonStyle? { _AnyButtonStyle(make: { _dimmedLabel($0) }, tintsLabel: true) }
}
public struct DefaultButtonStyle: PrimitiveButtonStyle, _BuiltinButtonStyle {
    public init() {}
    public func makeBody(configuration: Configuration) -> some View { _button(configuration) }
    var _look: _AnyButtonStyle? { nil }
}
public struct BorderedButtonStyle: PrimitiveButtonStyle, _BuiltinButtonStyle {
    public init() {}
    public func makeBody(configuration: Configuration) -> some View { _button(configuration) }
    var _look: _AnyButtonStyle? { _AnyButtonStyle(make: { _BorderedButtonBody(configuration: $0, prominent: false) }) }
}
public struct BorderedProminentButtonStyle: PrimitiveButtonStyle, _BuiltinButtonStyle {
    public init() {}
    public func makeBody(configuration: Configuration) -> some View { _button(configuration) }
    var _look: _AnyButtonStyle? { _AnyButtonStyle(make: { _BorderedButtonBody(configuration: $0, prominent: true) }) }
}
extension PrimitiveButtonStyle where Self == PlainButtonStyle { public static var plain: PlainButtonStyle { PlainButtonStyle() } }
extension PrimitiveButtonStyle where Self == BorderlessButtonStyle { public static var borderless: BorderlessButtonStyle { BorderlessButtonStyle() } }
extension PrimitiveButtonStyle where Self == DefaultButtonStyle { public static var automatic: DefaultButtonStyle { DefaultButtonStyle() } }
extension PrimitiveButtonStyle where Self == BorderedButtonStyle { public static var bordered: BorderedButtonStyle { BorderedButtonStyle() } }
extension PrimitiveButtonStyle where Self == BorderedProminentButtonStyle { public static var borderedProminent: BorderedProminentButtonStyle { BorderedProminentButtonStyle() } }

// MARK: - UIViewRepresentable

@MainActor public protocol UIViewRepresentable: View where Body == Never {
    associatedtype UIViewType: UIView
    associatedtype Coordinator = Void
    func makeUIView(context: Context) -> UIViewType
    func updateUIView(_ uiView: UIViewType, context: Context)
    static func dismantleUIView(_ uiView: UIViewType, coordinator: Coordinator)
    func makeCoordinator() -> Coordinator
    /// iOS 16: the representable's own size for a proposal; nil = the default sizing
    func sizeThatFits(_ proposal: ProposedViewSize, uiView: UIViewType, context: Context) -> CGSize?
    typealias Context = UIViewRepresentableContext<Self>
}
extension UIViewRepresentable where Coordinator == Void {
    public func makeCoordinator() -> Coordinator { () }
}
extension UIViewRepresentable {
    public static func dismantleUIView(_ uiView: UIViewType, coordinator: Coordinator) {}
    public func sizeThatFits(_ proposal: ProposedViewSize, uiView: UIViewType, context: Context) -> CGSize? { nil }
    public var body: Never { fatalError("UIViewRepresentable has no body") }
}
public struct UIViewRepresentableContext<Representable: UIViewRepresentable> {
    public let coordinator: Representable.Coordinator
    public var environment: EnvironmentValues
    public var transaction = Transaction()
}
// Transaction: Transaction.swift

final class _RepresentableState<R: UIViewRepresentable>: _AnyStorage {
    let view: R.UIViewType
    let coordinator: R.Coordinator
    init(view: R.UIViewType, coordinator: R.Coordinator) { self.view = view; self.coordinator = coordinator }
    deinit {
        // The storage lifetime spans fitting, mounting and subsequent updates.
        // A graph can also be released off the main thread.
        let view = view, coordinator = coordinator
        if Thread.isMainThread { MainActor.assumeIsolated { R.dismantleUIView(view, coordinator: coordinator) } }
        else { DispatchQueue.main.async { R.dismantleUIView(view, coordinator: coordinator) } }
    }
}
final class _RepresentableNode<R: UIViewRepresentable>: _Node {
    let rep: R, env: EnvironmentValues, key: String
    unowned let graph: _Graph
    init(path: String, rep: R, env: EnvironmentValues, graph: _Graph) {
        self.rep = rep; self.env = env; self.graph = graph; key = path + "#uiview"
        super.init(path: path, children: [])
    }
    var state: _RepresentableState<R> {
        graph.representableState(key) {
            let coord = rep.makeCoordinator()
            let v = rep.makeUIView(context: UIViewRepresentableContext(coordinator: coord, environment: env, transaction: env._transaction))
            return _RepresentableState<R>(view: v, coordinator: coord)
        }
    }
    // The represented view can acquire its intrinsic content size in updateUIView
    // (for example when it is given an image). Proposals can repeat during a layout.
    // Update once on this node, including when it is mounted without measurement.
    private var didUpdate = false
    private func updatedState() -> _RepresentableState<R> {
        let s = state
        if !didUpdate {
            didUpdate = true
            rep.updateUIView(s.view, context: UIViewRepresentableContext(coordinator: s.coordinator, environment: env,
                                                                       transaction: env._transaction))
        }
        return s
    }
    override func sizeThatFits(_ p: _Proposal) -> CGSize {
        let s = updatedState(), v = s.view
        if let own = rep.sizeThatFits(ProposedViewSize(width: p.width, height: p.height), uiView: v,
                                      context: UIViewRepresentableContext(coordinator: s.coordinator, environment: env,
                                                                         transaction: env._transaction)) { return own }
        var i = v.intrinsicContentSize
        // UIImageView reports its full image size. Compare the proposal and the
        // intrinsic size in alignment coordinates, undoing frame(for:) below.
        if _isimGlassLook, let insets = _SymbolPlacement(v)?.image.alignmentRectInsets {
            if i.width > 0 { i.width -= insets.left + insets.right }
            if i.height > 0 { i.height -= insets.top + insets.bottom }
        }
        // A proposal can stretch an ordinary image but cannot compress it below
        // its intrinsic size. Respect the view's priorities independently per axis.
        func fit(_ proposed: CGFloat?, _ natural: CGFloat, horizontal: Bool) -> CGFloat {
            guard let proposed else { return natural > 0 ? natural : 10 }
            let offer = min(proposed, 1e6)
            guard _isimGlassLook, natural > 0, natural.isFinite else { return offer }
            let priority = (UILayoutPriority.defaultLow.rawValue + UILayoutPriority.defaultHigh.rawValue) / 2
            if offer < natural && v.contentCompressionResistancePriority(for: horizontal ? .horizontal : .vertical).rawValue > priority { return natural }
            if offer > natural && v.contentHuggingPriority(for: horizontal ? .horizontal : .vertical).rawValue > priority { return natural }
            return offer
        }
        return CGSize(width: fit(p.width, i.width, horizontal: true), height: fit(p.height, i.height, horizontal: false))
    }
    private(set) var symbolMirrorOffset: CGFloat?
    override func place(_ rect: CGRect) {
        let symbol = _SymbolPlacement(updatedState().view)
        frame = symbol?.frame(for: rect) ?? rect
        // Mirror the alignment rect, keeping the image's physical left and right
        // bearings. Use the actual overhangs even if the frame shrank to zero.
        symbolMirrorOffset = symbol == nil ? nil : (frame.maxX - rect.maxX) - (rect.minX - frame.minX)
    }
    override func mountView(_ g: _Graph) -> UIView {
        let s = updatedState()
        g.mountedKeys.insert(viewKey)
        if g.views[viewKey] !== s.view { g.views[viewKey]?.removeFromSuperview(); g.views[viewKey] = s.view }
        return s.view
    }
}

// SwiftUI proposes the alignment rectangle. A represented UIImageView draws the
// configured image in a frame that extends to its bearings, which may be negative.
@MainActor protocol _RepresentedSymbol {
    var symbolMirrorOffset: CGFloat? { get }
    func symbolBaseline(in size: CGSize) -> CGFloat?
}
extension _RepresentableNode: _RepresentedSymbol {
    func symbolBaseline(in size: CGSize) -> CGFloat? { _SymbolPlacement(updatedState().view)?.baseline(in: size) }
}
@MainActor private struct _SymbolPlacement {
    let view: UIImageView, image: UIImage
    init?(_ represented: UIView) {
        guard let view = represented as? UIImageView else { return nil }
        guard var image = (view.isHighlighted ? view.highlightedImage : nil) ?? view.image, image.isSymbolImage else { return nil }
        if let config = view.preferredSymbolConfiguration { image = image.applyingSymbolConfiguration(config) ?? image }
        self.view = view; self.image = image
    }
    func frame(for rect: CGRect) -> CGRect {
        let i = image.alignmentRectInsets
        return CGRect(x: rect.minX - i.left, y: rect.minY - i.top,
                      width: max(0, rect.width + i.left + i.right), height: max(0, rect.height + i.top + i.bottom))
    }
    func baseline(in size: CGSize) -> CGFloat? {
        guard let offset = image.baselineOffsetFromBottom, image.size.width > 0, image.size.height > 0 else { return nil }
        let r = frame(for: CGRect(origin: .zero, size: size))
        let y = image.size.height / 2 - offset
        switch view.contentMode {
        case .top, .topLeft, .topRight: return r.minY + image.size.height - offset
        case .bottom, .bottomLeft, .bottomRight: return r.maxY - offset
        case .scaleAspectFit, .scaleToFill: return r.midY + y * min(r.width / image.size.width, r.height / image.size.height)
        case .scaleAspectFill: return r.midY + y * max(r.width / image.size.width, r.height / image.size.height)
        case .redraw: return r.maxY - offset * r.height / image.size.height
        default: return r.midY + y
        }
    }
}

@MainActor public protocol UIViewControllerRepresentable: View where Body == Never {
    associatedtype UIViewControllerType: UIViewController
    associatedtype Coordinator = Void
    func makeUIViewController(context: Context) -> UIViewControllerType
    func updateUIViewController(_ vc: UIViewControllerType, context: Context)
    func makeCoordinator() -> Coordinator
    func sizeThatFits(_ proposal: ProposedViewSize, uiViewController: UIViewControllerType, context: Context) -> CGSize?
    typealias Context = UIViewControllerRepresentableContext<Self>
}
extension UIViewControllerRepresentable where Coordinator == Void { public func makeCoordinator() -> Coordinator { () } }
extension UIViewControllerRepresentable {
    public var body: Never { fatalError("UIViewControllerRepresentable has no body") }
    public func sizeThatFits(_ proposal: ProposedViewSize, uiViewController: UIViewControllerType, context: Context) -> CGSize? { nil }
}
public struct UIViewControllerRepresentableContext<Representable: UIViewControllerRepresentable> {
    public let coordinator: Representable.Coordinator
    public var environment: EnvironmentValues
}
final class _VCRepresentableNode<R: UIViewControllerRepresentable>: _Node {
    let rep: R, env: EnvironmentValues, key: String
    unowned let graph: _Graph
    init(path: String, rep: R, env: EnvironmentValues, graph: _Graph) { self.rep = rep; self.env = env; self.graph = graph; key = path + "#uivc"; super.init(path: path, children: []) }
    final class State: _AnyStorage { let vc: R.UIViewControllerType; let coord: R.Coordinator; init(_ v: R.UIViewControllerType, _ c: R.Coordinator) { vc = v; coord = c } }
    var state: State {
        graph.representableState(key) {
            let c = rep.makeCoordinator()
            return State(rep.makeUIViewController(context: UIViewControllerRepresentableContext(coordinator: c, environment: env)), c)
        }
    }
    override func sizeThatFits(_ p: _Proposal) -> CGSize {
        let s = state
        if let own = rep.sizeThatFits(ProposedViewSize(width: p.width, height: p.height), uiViewController: s.vc,
                                      context: UIViewControllerRepresentableContext(coordinator: s.coord, environment: env)) { return own }
        return CGSize(width: min(p.width ?? 10, 1e6), height: min(p.height ?? 10, 1e6))
    }
    override func mountView(_ g: _Graph) -> UIView {
        let s = state
        g.mountedKeys.insert(viewKey)
        if g.views[viewKey] !== s.vc.view { g.views[viewKey]?.removeFromSuperview(); g.views[viewKey] = s.vc.view }
        rep.updateUIViewController(s.vc, context: UIViewControllerRepresentableContext(coordinator: s.coord, environment: env))
        return s.vc.view
    }
}

// MARK: - Image interpolation, aspect ratio

extension Image {
    public enum Interpolation: Hashable, Sendable { case none, low, medium, high }
    public func interpolation(_ i: Interpolation) -> Image { var c = self; c.interpolationMode = i; return c }
    public func antialiased(_ on: Bool) -> Image { self }
}

/// Fits or fills the child's ideal aspect ratio into the proposal (aspectRatio/scaledToFit/scaledToFill).
final class _AspectNode: _WrapperNode {
    let ratio: CGFloat?, fill: Bool
    init(path: String, ratio: CGFloat?, fill: Bool, child: _Node) { self.ratio = ratio; self.fill = fill; super.init(path: path, child: child) }
    override func sizeThatFits(_ p: _Proposal) -> CGSize {
        guard p.width != nil || p.height != nil else { return child.sizeThatFits(.unspecified) }
        let r: CGFloat
        if let ratio { r = ratio }
        else {
            let ideal = child.sizeThatFits(.unspecified)
            guard ideal.height > 0 else { return child.sizeThatFits(p) }
            r = ideal.width / ideal.height
        }
        guard r > 0, r.isFinite else { return child.sizeThatFits(p) }
        let pw = p.width.map { max(0, min($0, 1e6)) }, ph = p.height.map { max(0, min($0, 1e6)) }
        // An aspect modifier proposes a size. A fixed image can decline it,
        // while a resizable one accepts even a fill larger than the parent.
        let size: CGSize
        switch (pw, ph) {
        case let (w?, h?):
            let useWidth = fill ? w >= h * r : w <= h * r
            size = useWidth ? CGSize(width: w, height: w / r) : CGSize(width: h * r, height: h)
        case let (w?, nil): size = CGSize(width: w, height: w / r)
        case let (nil, h?): size = CGSize(width: h * r, height: h)
        default: return child.sizeThatFits(.unspecified)
        }
        guard size.width.isFinite, size.height.isFinite else { return child.sizeThatFits(p) }
        return child.sizeThatFits(_Proposal(width: size.width, height: size.height))
    }
    override func place(_ rect: CGRect) { frame = rect; child.place(CGRect(origin: .zero, size: rect.size)) }
}
