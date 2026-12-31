// isim SwiftUI: app lifecycle and UIKit hosting.
import UIKit

// MARK: - App & Scene

@MainActor @preconcurrency
public protocol App {
    associatedtype Body: Scene
    @SceneBuilder @MainActor @preconcurrency var body: Self.Body { get }
    @MainActor @preconcurrency init()
}
@MainActor @preconcurrency
public protocol Scene {
    associatedtype Body: Scene
    @SceneBuilder @MainActor @preconcurrency var body: Self.Body { get }
}
extension Never: Scene {}
protocol _SceneRoot { @MainActor var _rootView: AnyView { get } }

public struct WindowGroup<Content: View>: Scene, _SceneRoot, _SceneNode {
    let content: () -> Content
    var id: String?
    public init(@ViewBuilder content: @escaping () -> Content) { self.content = content }
    public init(_ title: LocalizedStringKey, @ViewBuilder content: @escaping () -> Content) { self.content = content }
    public init(id: String, @ViewBuilder content: @escaping () -> Content) { self.content = content; self.id = id }
    public init(_ title: LocalizedStringKey, id: String, @ViewBuilder content: @escaping () -> Content) { self.content = content; self.id = id }
    /// a window for a value (openWindow(value:)); isim shows it with a nil value
    public init<D: Codable & Hashable>(for type: D.Type, @ViewBuilder content: @escaping (Binding<D?>) -> Content) {
        self.content = { content(_WindowGroupValue.binding(D.self)) }
        id = _SUIWindows.typeID(D.self)
    }
    /// a window for a value with an id (openWindow(id:value:))
    public init<D: Codable & Hashable>(id: String, for type: D.Type, @ViewBuilder content: @escaping (Binding<D?>) -> Content) {
        self.content = { content(_WindowGroupValue.binding(D.self)) }
        self.id = id
    }
    public var body: Never { fatalError() }
    var _rootView: AnyView { AnyView(content()) }
    @MainActor func _collect(_ c: _SceneCollector) { let make = content; c.groups.append((id, { AnyView(make()) })) }
}
/// The value of the window being made (openWindow(value:)), as a binding its content can change.
enum _WindowGroupValue {
    @MainActor static func binding<D: Codable>(_ t: D.Type) -> Binding<D?> {
        let box = _SUIWindows.currentBox
        return Binding(get: { box?.data.flatMap { try? JSONDecoder().decode(D.self, from: $0) } },
                       set: { box?.data = $0.flatMap { try? JSONEncoder().encode($0) }; box?.changed?() })
    }
}
@resultBuilder
public struct SceneBuilder {
    public static func buildBlock<S: Scene>(_ s: S) -> S { s }
    public static func buildExpression<S: Scene>(_ s: S) -> S { s }
}

/// the first WindowGroup of App.body (Scenes.swift collects every scene)
@MainActor func _rootView<A: App>(_ app: A) -> AnyView {
    _SUIAppState.install(app)
    let c = _SUIAppState.collectScenes(app)
    _SUIWindows.groups = c.groups
    _SUIWindows.collectedState = _currentScenePhase()
    _SUIWindows.recollect = { _SUIAppState.collectScenes(app).groups }
    _SUIWindows.stack = [c.groups.first?.id ?? nil]
    return c.groups.first?.make() ?? AnyView(EmptyView())
}

/// The App struct's own dynamic properties (@State, @StateObject, @AppStorage, ...). They belong to the app, not to a
/// window, so they live in a graph of their own that is never rendered: a change re-reads App.body and re-renders
/// every window.
@MainActor enum _SUIAppState {
    static var graph: _Graph?
    /// Once, when the first scene connects; values set before (App.init, a background launch) are kept.
    static func install<A: App>(_ app: A) {
        guard graph == nil else { return }
        let g = _Graph(root: { EmptyView() }, observesApplication: false)
        g.onInvalidate = { _SUIWindows.appStateChanged() }
        graph = g
        let ctx = _Context(graph: g, path: "app", environment: EnvironmentValues(), nav: nil)
        for child in Mirror(reflecting: app).children {
            // @Environment stays uninstalled: it reads the current system values (_uninstalledEnvironment)
            if let d = child.value as? _DynamicProperty, !(d is _EnvironmentProperty) { d._install(ctx, label: child.label ?? "?") }
        }
    }
    /// App.body's scenes; a change of an @Observable property it reads counts as a change of the app's state.
    static func collectScenes<A: App>(_ app: A) -> _SceneCollector {
        withObservationTracking { _collectScenes(app) } onChange: { [weak graph] in graph?.invalidate() }
    }
}

final class _SUIAppRoot {
    nonisolated(unsafe) static var makeRoot: (@MainActor () -> AnyView)?
    nonisolated(unsafe) static var makeRootController: (@MainActor () -> UIViewController)?    /* DocumentGroup */
    nonisolated(unsafe) static var adaptor: NSObject?            /* @UIApplicationDelegateAdaptor */
}

extension App {
    /// Entry point used by `@main`: runs UIApplicationMain with a delegate that hosts the first WindowGroup.
    @MainActor public static func main() {
        let app = Self()
        let scenes = _collectScenes(app)
        _SUIBackgroundTasks.install(scenes.backgroundTasks)     /* before launch: background launches have no UI */
        _SUICommands.entries = scenes.commands                     /* the main menu (Commands.swift) */
        _SUIAppRoot.makeRootController = scenes.rootController
        _SUIAppRoot.makeRoot = { _rootView(app) }
        _ = UIApplicationMain(CommandLine.argc, CommandLine.unsafeArgv, nil, NSStringFromClass(_SUIAppDelegate.self))
    }
}

@objc(_SUIAppDelegate) final class _SUIAppDelegate: UIResponder, UIApplicationDelegate {
    var adaptor: UIApplicationDelegate? { _SUIAppRoot.adaptor as? UIApplicationDelegate }
    func application(_ application: UIApplication, willFinishLaunchingWithOptions launchOptions: [UIApplication.LaunchOptionsKey: Any]?) -> Bool {
        adaptor?.application?(application, willFinishLaunchingWithOptions: launchOptions) ?? true
    }
    func application(_ application: UIApplication, didFinishLaunchingWithOptions launchOptions: [UIApplication.LaunchOptionsKey: Any]?) -> Bool {
        adaptor?.application?(application, didFinishLaunchingWithOptions: launchOptions) ?? true
    }
    /// Like SwiftUI on iOS: the WindowGroup lives in a UIWindowScene. A delegate adaptor's configuration may name
    /// its own scene delegate class: it gets the scene callbacks SwiftUI's does not handle.
    func application(_ application: UIApplication, configurationForConnecting session: UISceneSession, options: UIScene.ConnectionOptions) -> UISceneConfiguration {
        if let custom = adaptor?.application?(application, configurationForConnecting: session, options: options), let cls = custom.delegateClass as? NSObject.Type {
            _SUISceneDelegate.forwardClass = cls
        }
        let c = UISceneConfiguration(name: "Default Configuration", sessionRole: session.role)
        c.delegateClass = _SUISceneDelegate.self
        return c
    }
    /// every other UIApplicationDelegate method goes to the @UIApplicationDelegateAdaptor delegate
    override func responds(to sel: Selector) -> Bool { super.responds(to: sel) || (_SUIAppRoot.adaptor?.responds(to: sel) ?? false) }
    override func forwardingTarget(for sel: Selector) -> Any? {
        if let a = _SUIAppRoot.adaptor, a.responds(to: sel) { return a }
        return super.forwardingTarget(for: sel)
    }
}

@objc(_SUISceneDelegate) final class _SUISceneDelegate: UIResponder, UIWindowSceneDelegate {
    var window: UIWindow?
    nonisolated(unsafe) static var forwardClass: NSObject.Type?
    var forward: NSObject?
    override func responds(to sel: Selector) -> Bool { super.responds(to: sel) || (forward?.responds(to: sel) ?? false) }
    override func forwardingTarget(for sel: Selector) -> Any? {
        if let f = forward, f.responds(to: sel) { return f }
        return super.forwardingTarget(for: sel)
    }
    /// @SceneStorage values are saved with the scene's state restoration activity
    func stateRestorationActivity(for scene: UIScene) -> NSUserActivity? { _SUISceneState.activity() }
    func scene(_ scene: UIScene, willConnectTo session: UISceneSession, options connectionOptions: UIScene.ConnectionOptions) {
        if let cls = _SUISceneDelegate.forwardClass { forward = cls.init() }
        _SUISceneState.restore(session.stateRestorationActivity)
        if let f = forward as? UISceneDelegate { f.scene?(scene, willConnectTo: session, options: connectionOptions) }
        guard let ws = scene as? UIWindowScene else { return }
        let w = UIWindow(windowScene: ws)
        _ = _SUIAppRoot.makeRoot?()                               // (collects the scenes of App.body)
        // the window's WindowGroup: an openWindow request, or the one it showed before (relaunch), else the first
        let opened = connectionOptions.userActivities.first { $0.activityType == _SUIWindows.activityType }
        var target = _SUIWindows.sessionInfo(session)
        if let info = opened?.userInfo {
            let id = info["id"] as? String
            target = (id?.isEmpty == false ? id : nil, info["value"] as? Data)
            var u = session.userInfo ?? [:]
            var record: [String: Any] = ["id": id ?? ""]
            if let v = info["value"] { record["value"] = v }
            u["isim.window"] = record
            session.userInfo = u
        }
        let root = _SUIWindows.root(id: target?.id, value: target?.value, session: session)
        if target == nil, let rc = _SUIAppRoot.makeRootController { w.rootViewController = rc() }
        else {
            let make = root.make, h = _SUIHostingController(root: { make() })
            let box = root.box
            root.box.changed = { [weak h, weak session] in
                // the window is now the one for the new value (openWindow(value:) finds it by it)
                if let session, var record = session.userInfo?["isim.window"] as? [String: Any] {
                    record["value"] = box.data
                    var u = session.userInfo ?? [:]; u["isim.window"] = record; session.userInfo = u
                }
                h?.graph.invalidate()
            }
            w.rootViewController = h
        }
        w.tintColor = _accentUIColor()
        window = w
        _SUIWindows.window = w
        w.makeKeyAndVisible()
    }
}

// MARK: - Hosting

final class _SUIHostView: UIView {
    let graph: _Graph
    /// a presented sheet whose background stays interactive: touches outside the content go to the presenter
    var passthrough = false
    @objc var _isim_passesTouchesOutsideContent: Bool { passthrough }
    override func hitTest(_ point: CGPoint, with event: UIEvent?) -> UIView? {
        let v = super.hitTest(point, with: event)
        return passthrough && v === self ? nil : v
    }
    init(graph: _Graph) {
        self.graph = graph
        super.init(frame: .zero)
        graph.hostView = self
        backgroundColor = .systemBackground
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    override func layoutSubviews() {
        super.layoutSubviews()
        // updateUIView may force layoutIfNeeded() even during a fitting query.
        // Keep this pass's state and run the requested layout after it unwinds.
        if graph.rendering || graph.measuring { graph.pending = true; return }
        graph.render(bounds: bounds, safeArea: safeAreaInsets, traits: traitCollection)
        if intrinsicAsked {                                     // the content may have a new ideal size
            let old = intrinsicBeforeReplacement ?? intrinsic
            intrinsicBeforeReplacement = nil
            intrinsic = nil
            // Notify Auto Layout without discarding the size we just measured.
            if autoInvalidatesIntrinsicSize, old != intrinsicContentSize { super.invalidateIntrinsicContentSize() }
        }
        afterRender?()
    }
    override func traitCollectionDidChange(_ previous: UITraitCollection?) { setNeedsLayout() }

    // sizing: the content's ideal size, like iOS's hosting view (Auto Layout, UIStackView, sizeToFit)
    private var intrinsic: CGSize?
    private var intrinsicAsked = false
    private var intrinsicBeforeReplacement: CGSize?
    fileprivate func rootViewDidChange() {
        // A caller can read the new size before layout. Keep the old size for
        // the next automatic comparison, even across multiple replacements.
        if intrinsicBeforeReplacement == nil { intrinsicBeforeReplacement = intrinsic }
        intrinsic = nil
    }
    /// UIHostingController.sizingOptions contains .intrinsicContentSize: a new ideal size invalidates it
    var autoInvalidatesIntrinsicSize = false
    /// after each render (UIHostingController.sizingOptions .preferredContentSize)
    var afterRender: (() -> Void)?
    override func invalidateIntrinsicContentSize() {
        intrinsicAsked = false
        intrinsicBeforeReplacement = nil
        intrinsic = nil
        super.invalidateIntrinsicContentSize()
    }
    override var intrinsicContentSize: CGSize {
        intrinsicAsked = true
        if let s = intrinsic { return s }
        guard let s = graph.intrinsicSize(traits: traitCollection) else { return CGSize(width: UIView.noIntrinsicMetric, height: UIView.noIntrinsicMetric) }
        intrinsic = s
        return s
    }
    override func sizeThatFits(_ size: CGSize) -> CGSize { graph.measure(size, traits: traitCollection) }
}

extension _SUIHostingController: _IsimSizing {
    func _isimFittingSize(in size: CGSize) -> CGSize { graph.measure(CGSize(width: size.width, height: 0), traits: traitCollection) }
}
class _SUIHostingController: UIViewController {
    let graph: _Graph
    init(root: @escaping () -> any View) {
        graph = _Graph(root: root)
        super.init(nibName: nil, bundle: nil)
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    override func loadView() { view = _SUIHostView(graph: graph) }
    override var keyCommands: [UIKeyCommand]? { _suiKeyCommands(graph, target: #selector(_isimSwiftUIShortcut(_:))) }
    @objc func _isimSwiftUIShortcut(_ c: UIKeyCommand) { _suiPerformShortcut(graph, c) }
    override func pressesBegan(_ presses: Set<UIPress>, with event: UIPressesEvent?) { if !_suiHandlePresses(graph, presses, up: false) { super.pressesBegan(presses, with: event) } }
    override func pressesEnded(_ presses: Set<UIPress>, with event: UIPressesEvent?) { if !_suiHandlePresses(graph, presses, up: true) { super.pressesEnded(presses, with: event) } }
}

/// the hosting controller's root view, held for its graph: the view (and its graph) can outlive the controller
final class _RootBox<C> { var value: C?; init(_ v: C) { value = v } }

/// Which sizes a UIHostingController keeps up to date from its content (UIHostingController.sizingOptions).
@available(iOS 16.0, *)
public struct UIHostingControllerSizingOptions: OptionSet, Sendable {
    public let rawValue: Int
    public init(rawValue: Int) { self.rawValue = rawValue }
    /// preferredContentSize follows the content's ideal size
    public static let preferredContentSize = UIHostingControllerSizingOptions(rawValue: 1 << 0)
    /// the view's intrinsicContentSize is invalidated when the content's ideal size changes
    public static let intrinsicContentSize = UIHostingControllerSizingOptions(rawValue: 1 << 1)
}

/// UIKit integration: hosts a SwiftUI view hierarchy in a view controller.
open class UIHostingController<Content: View>: UIViewController {
    let graph: _Graph
    public var rootView: Content {
        didSet {
            box.value = rootView
            (graph.hostView as? _SUIHostView)?.rootViewDidChange()
            graph.invalidate()
        }
    }
    let box: _RootBox<Content>
    /// What the controller keeps up to date from its content's ideal size: preferredContentSize (a popover or a
    /// child's container sizes to it) and its view's intrinsicContentSize (invalidated when the content changes).
    @available(iOS 16.0, *)
    public var sizingOptions: UIHostingControllerSizingOptions {
        get { UIHostingControllerSizingOptions(rawValue: _sizingOptions) }
        set { _sizingOptions = newValue.rawValue; applySizingOptions() }
    }
    var _sizingOptions = 0
    public init(rootView: Content) {
        self.rootView = rootView
        let box = _RootBox(rootView)
        self.box = box
        graph = _Graph(root: { () -> any View in box.value ?? EmptyView() })
        super.init(nibName: nil, bundle: nil)
    }
    public required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    open override func loadView() {
        let v = _SUIHostView(graph: graph)
        view = v
        applySizingOptions()
    }
    func applySizingOptions() {
        guard isViewLoaded, let v = view as? _SUIHostView else { return }
        v.autoInvalidatesIntrinsicSize = _sizingOptions & 2 != 0
        v.afterRender = _sizingOptions & 1 == 0 ? nil : { [weak self] in
            guard let self else { return }
            let s = self.sizeThatFits(in: .zero)                          // the ideal size
            if self.preferredContentSize != s { self.preferredContentSize = s }
        }
        v.setNeedsLayout()
    }
    /// The content's size for a proposal (its ideal size along infinite or zero dimensions).
    public func sizeThatFits(in size: CGSize) -> CGSize { graph.measure(size, traits: traitCollection) }
    open override var keyCommands: [UIKeyCommand]? { _suiKeyCommands(graph, target: #selector(_isimSwiftUIShortcut(_:))) }
    @objc func _isimSwiftUIShortcut(_ c: UIKeyCommand) { _suiPerformShortcut(graph, c) }
    open override func pressesBegan(_ presses: Set<UIPress>, with event: UIPressesEvent?) { if !_suiHandlePresses(graph, presses, up: false) { super.pressesBegan(presses, with: event) } }
    open override func pressesEnded(_ presses: Set<UIPress>, with event: UIPressesEvent?) { if !_suiHandlePresses(graph, presses, up: true) { super.pressesEnded(presses, with: event) } }
}
