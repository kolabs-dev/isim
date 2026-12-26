// isim SwiftUI: scenes beyond one WindowGroup, and the app's integration with the system.
//  - several scenes in App.body (WindowGroups by id; the first is shown at launch), scene modifiers
//  - @UIApplicationDelegateAdaptor (the delegate gets every UIApplicationDelegate call SwiftUI does not handle)
//  - (.onContinueUserActivity / .userActivity: UserActivity.swift)
//  - .backgroundTask(.appRefresh(id)) (BackgroundTasks launches: script `bgtask BUNDLE ID`), .backgroundTask(.urlSession(id))
//    (a background URLSession's events: the action runs where a UIKit app's handleEventsForBackgroundURLSession would)
//  - openWindow / dismissWindow: on iPad with UIApplicationSupportsMultipleScenes each window is a UIKit scene session
//    (a new window shares the screen in split view; dismissWindow destroys it); on iPhone they do nothing, like iOS.
import UIKit

// MARK: - scene collection

@MainActor final class _SceneCollector {
    var groups: [(id: String?, make: () -> AnyView)] = []
    var backgroundTasks: [(id: String, kind: String, run: @Sendable () async -> Void)] = []
    /// .commands (Commands.swift)
    var commands: [_CommandEntry] = []
    /// a scene hosted by its own view controller (DocumentGroup), when it is the first scene
    var rootController: (@MainActor () -> UIViewController)?
}
protocol _SceneNode { @MainActor func _collect(_ c: _SceneCollector) }

public struct _TupleScene<each S: Scene>: Scene, _SceneNode {
    let scenes: (repeat each S)
    public var body: Never { fatalError() }
    @MainActor func _collect(_ c: _SceneCollector) {
        for s in repeat each scenes { (s as? _SceneNode)?._collect(c) }
    }
}
extension SceneBuilder {
    public static func buildBlock<each S: Scene>(_ s: repeat each S) -> _TupleScene<repeat each S> { _TupleScene(scenes: (repeat each s)) }
    public static func buildIf<S: Scene>(_ s: S?) -> _OptionalScene<S> { _OptionalScene(scene: s) }
}
extension SceneBuilder {
    public static func buildEither<T: Scene, F: Scene>(first s: T) -> _ConditionalScene<T, F> { _ConditionalScene(first: s, second: nil) }
    public static func buildEither<T: Scene, F: Scene>(second s: F) -> _ConditionalScene<T, F> { _ConditionalScene(first: nil, second: s) }
}
extension SceneBuilder {
    /// `if #available` in App.body: the scene, type-erased
    public static func buildLimitedAvailability(_ s: any Scene) -> _AnyScene { _AnyScene(scene: s) }
}
public struct _AnyScene: Scene, _SceneNode {
    let scene: any Scene
    public var body: Never { fatalError() }
    @MainActor func _collect(_ c: _SceneCollector) {
        if let n = scene as? _SceneNode { n._collect(c) } else if let r = scene as? _SceneRoot { c.groups.append((nil, { r._rootView })) }
    }
}
/// `if` / `else` in App.body: the branch taken.
public struct _ConditionalScene<T: Scene, F: Scene>: Scene, _SceneNode {
    let first: T?, second: F?
    public var body: Never { fatalError() }
    @MainActor func _collect(_ c: _SceneCollector) {
        let s: Any? = first ?? second
        if let n = s as? _SceneNode { n._collect(c) } else if let r = s as? _SceneRoot { c.groups.append((nil, { r._rootView })) }
    }
}
public struct _OptionalScene<S: Scene>: Scene, _SceneNode {
    let scene: S?
    public var body: Never { fatalError() }
    @MainActor func _collect(_ c: _SceneCollector) { if let s = scene { (s as? _SceneNode)?._collect(c) } }
}

/* scene modifiers: _ModifiedScene (SceneModifiers.swift) */

@MainActor func _collectScenes<A: App>(_ app: A) -> _SceneCollector {
    let c = _SceneCollector()
    _evaluatingAppBody = true
    let body = app.body
    _evaluatingAppBody = false
    if let n = body as? _SceneNode { n._collect(c) } else if let r = body as? _SceneRoot { c.groups.append((nil, { r._rootView })) }
    return c
}

// MARK: - scene modifiers

public struct BackgroundTask<Request, Response>: Sendable {
    let identifier: String
    let kind: String
    public static func appRefresh(_ identifier: String) -> BackgroundTask<Void, Void> where Request == Void, Response == Void { .init(identifier: identifier, kind: "appRefresh") }
    public static func urlSession(_ identifier: String) -> BackgroundTask<Void, Void> where Request == Void, Response == Void { .init(identifier: identifier, kind: "urlSession") }
}
extension Scene {
    /// Runs `action` when the system launches the app for this background task (a BGAppRefreshTaskRequest submitted
    /// with the same identifier; isim: script `bgtask BUNDLE-ID ID`), or, for `.urlSession(id)`, when the background
    /// URLSession with that identifier has events for the app (its delegate events follow; the system may suspend
    /// the app once the action returns).
    public func backgroundTask(_ task: BackgroundTask<Void, Void>, action: @escaping @Sendable () async -> Void) -> some Scene {
        _ModifiedScene(base: self, transform: { $0 }, apply: { c in c.backgroundTasks.append((task.identifier, task.kind, action)) })
    }
    public func handlesExternalEvents(matching conditions: Set<String>) -> some Scene { _ModifiedScene(base: self, transform: { $0 }) }
    /// (kept for apps built with isim before Commands; commands(content:) with Commands: Commands.swift)
    @_disfavoredOverload public func commands<C>(@_SceneCommandsBuilder content: () -> C) -> some Scene { _ModifiedScene(base: self, transform: { $0 }) }
    public func defaultSize(width: CGFloat, height: CGFloat) -> some Scene { _ModifiedScene(base: self, transform: { $0 }) }
    public func defaultSize(_ size: CGSize) -> some Scene { _ModifiedScene(base: self, transform: { $0 }) }
}
@resultBuilder public struct _SceneCommandsBuilder {
    public static func buildBlock<each C>(_ c: repeat each C) -> Int { 0 }
}

/// SwiftUI runs its .backgroundTask actions when UIKit launches a pending task (works without BGTaskScheduler
/// registration); BackgroundTasks asks whether SwiftUI claims an identifier before reporting a missing handler.
@MainActor final class _SUIBackgroundTasks {
    static var tasks: [(id: String, kind: String, run: @Sendable () async -> Void)] = []
    static var observers: [NSObjectProtocol] = []
    static func install(_ t: [(id: String, kind: String, run: @Sendable () async -> Void)]) {
        tasks = t
        guard observers.isEmpty, !t.isEmpty else { return }
        observers.append(NotificationCenter.default.addObserver(forName: NSNotification.Name("_IsimSwiftUIBackgroundTask"), object: nil, queue: nil) { n in
            guard let box = n.object as? NSMutableDictionary, let ident = box["identifier"] as? String else { return }
            MainActor.assumeIsolated { if _SUIBackgroundTasks.tasks.contains(where: { $0.id == ident && $0.kind != "urlSession" }) { box.setObject(true, forKey: "handled" as NSString) } }
        })
        observers.append(NotificationCenter.default.addObserver(forName: NSNotification.Name("_IsimBackgroundTaskLaunch"), object: nil, queue: nil) { n in
            guard let ident = n.object as? String else { return }
            MainActor.assumeIsolated {
                guard let t = _SUIBackgroundTasks.tasks.first(where: { $0.id == ident && $0.kind != "urlSession" }) else { return }
                NSLog("isim SwiftUI: background task %@ (.backgroundTask)", ident)
                let run = t.run
                let bg = UIApplication.shared.beginBackgroundTask(withName: ident, expirationHandler: nil)
                Task.detached { await run(); NSLog("isim SwiftUI: background task %@ finished", ident); await MainActor.run { UIApplication.shared.endBackgroundTask(bg) } }
            }
        })
        // a background URLSession's events (UIKit; the box carries the completion that lets the app be suspended)
        observers.append(NotificationCenter.default.addObserver(forName: NSNotification.Name("_IsimSwiftUIBackgroundURLSession"), object: nil, queue: nil) { n in
            guard let box = n.object as? NSMutableDictionary, let ident = box["identifier"] as? String else { return }
            nonisolated(unsafe) let done = box["completion"] as AnyObject?
            MainActor.assumeIsolated {
                guard let t = _SUIBackgroundTasks.tasks.first(where: { $0.id == ident && $0.kind == "urlSession" }) else { return }
                box.setObject(true, forKey: "handled" as NSString)
                NSLog("isim SwiftUI: background URL session %@ (.backgroundTask(.urlSession))", ident)
                let run = t.run
                Task.detached {
                    await run()
                    NSLog("isim SwiftUI: background URL session task %@ finished", ident)
                    if let done { unsafeBitCast(done, to: (@convention(block) () -> Void).self)() }
                }
            }
        })
    }
}

// MARK: - @UIApplicationDelegateAdaptor

@MainActor @propertyWrapper
public struct UIApplicationDelegateAdaptor<DelegateType: NSObject & UIApplicationDelegate>: DynamicProperty {
    public let wrappedValue: DelegateType
    public init(_ delegateType: DelegateType.Type = DelegateType.self) {
        if let d = _SUIAppRoot.adaptor as? DelegateType { wrappedValue = d; return }
        let d = delegateType.init()
        _SUIAppRoot.adaptor = d
        wrappedValue = d
    }
    public var projectedValue: DelegateType { wrappedValue }
}

// MARK: - windows

public struct OpenWindowAction {
    @MainActor public func callAsFunction(id: String) { _SUIWindows.open(id, value: nil) }
    @MainActor public func callAsFunction<D: Codable & Hashable>(value: D) { _SUIWindows.open(_SUIWindows.typeID(D.self), value: try? JSONEncoder().encode(value)) }
    @MainActor public func callAsFunction<D: Codable & Hashable>(id: String, value: D) { _SUIWindows.open(id, value: try? JSONEncoder().encode(value)) }
}
public struct DismissWindowAction {
    /// the scene the view is in
    var session: _WeakSession? = nil
    @MainActor public func callAsFunction() { _SUIWindows.dismiss(session?.session) }
    @MainActor public func callAsFunction(id: String) { _SUIWindows.dismiss(id: id, value: nil) }
    @MainActor public func callAsFunction<D: Codable & Hashable>(value: D) { _SUIWindows.dismiss(id: _SUIWindows.typeID(D.self), value: try? JSONEncoder().encode(value)) }
    @MainActor public func callAsFunction<D: Codable & Hashable>(id: String, value: D) { _SUIWindows.dismiss(id: id, value: try? JSONEncoder().encode(value)) }
}
final class _WeakSession: @unchecked Sendable { weak var session: UISceneSession?; init(_ s: UISceneSession?) { session = s } }
struct _OpenWindowKey: EnvironmentKey { static var defaultValue: OpenWindowAction { OpenWindowAction() } }
struct _DismissWindowKey: EnvironmentKey { static var defaultValue: DismissWindowAction { DismissWindowAction() } }
extension EnvironmentValues {
    public var openWindow: OpenWindowAction { self[_OpenWindowKey.self] }
    public var dismissWindow: DismissWindowAction { self[_DismissWindowKey.self] }
    var _dismissWindow: DismissWindowAction { get { self[_DismissWindowKey.self] } set { self[_DismissWindowKey.self] = newValue } }
    /// iPad apps with UIApplicationSupportsMultipleScenes; false on iPhone.
    @MainActor public var supportsMultipleWindows: Bool { _SUIWindows.supported }
}

/// A presented value window's value (WindowGroup(for:)), JSON-encoded, shared by its content's binding.
final class _WindowValueBox { var data: Data?; var changed: (() -> Void)?; init(_ d: Data?) { data = d } }

/// Windows of a SwiftUI app: each WindowGroup window is a UIKit scene session (iPad with
/// UIApplicationSupportsMultipleScenes: openWindow activates a session beside the current one, split view;
/// dismissWindow destroys it); the session's userInfo names its group and value, so windows come back on relaunch.
@MainActor final class _SUIWindows {
    static var groups: [(id: String?, make: () -> AnyView)] = []
    static var stack: [String?] = []
    static weak var window: UIWindow?
    static let activityType = "dev.isim.swiftui.window"
    static var supported: Bool {
        let multi = (Bundle.main.object(forInfoDictionaryKey: "UIApplicationSceneManifest") as? [String: Any])?["UIApplicationSupportsMultipleScenes"] as? Bool ?? false
        return UIDevice.current.userInterfaceIdiom == .pad && multi
    }
    /// the implicit id of a `WindowGroup(for:)` without one
    nonisolated static func typeID<D>(_ t: D.Type) -> String { "#type:\(String(reflecting: t))" }
    /// the value box of the window whose content is being made (WindowGroup(for:) reads it)
    static var currentBox: _WindowValueBox?
    /// The root view of a window: its group (by id; else the first) with its value.
    static func root(id: String?, value: Data?, session: UISceneSession?) -> (make: () -> AnyView, box: _WindowValueBox) {
        func group(_ gs: [(id: String?, make: () -> AnyView)]) -> (() -> AnyView)? { (gs.first(where: { $0.id == id && id != nil }) ?? gs.first)?.make }
        let box = _WindowValueBox(value), weak = _WeakSession(session)
        return ({
            let saved = currentBox
            currentBox = box
            defer { currentBox = saved }
            let make = group(currentGroups()) ?? { AnyView(EmptyView()) }
            return AnyView(make().environment(\._dismissWindow, DismissWindowAction(session: weak)))
        }, box)
    }
    /// App.body again (`recollect`) when the app's state changed since it was last read: what App.body reads from
    /// the environment (`@Environment(\.scenePhase)` in the App, for `Scene.onChange(of: phase)`) is current, as on
    /// iOS, where App.body is re-evaluated when what it reads changes.
    static var recollect: (() -> [(id: String?, make: () -> AnyView)])?
    static var collectedState: ScenePhase?
    /// the App's own state changed since App.body was last read (_SUIAppState)
    static var appStateStale = false
    static func appStateChanged() {
        appStateStale = true
        for scene in UIApplication.shared.connectedScenes {
            let host = (scene.delegate as? _SUISceneDelegate)?.window?.rootViewController as? _SUIHostingController
            host?.graph.invalidate()
        }
    }
    static func currentGroups() -> [(id: String?, make: () -> AnyView)] {
        let state = _currentScenePhase()
        if let recollect, let last = collectedState, last != state || appStateStale {
            collectedState = state
            appStateStale = false
            groups = recollect()
        } else if collectedState == nil {
            collectedState = state
        }
        return groups
    }
    static func sessionInfo(_ s: UISceneSession) -> (id: String?, value: Data?)? {
        guard let info = s.userInfo?["isim.window"] as? [String: Any] else { return nil }
        return (info["id"] as? String, info["value"] as? Data)
    }
    static func open(_ id: String?, value: Data?) {
        guard supported else { NSLog("isim SwiftUI: openWindow(id: %@) ignored (multiple windows need an iPad and UIApplicationSupportsMultipleScenes)", id ?? "nil"); return }
        guard groups.contains(where: { $0.id == id }) else { NSLog("isim SwiftUI: openWindow: no WindowGroup with id %@", id ?? "nil"); return }
        // a window for the same group and value comes back instead of a new one
        if let existing = UIApplication.shared.openSessions.first(where: { s in sessionInfo(s).map { $0.id == id && $0.value == value } ?? false }) {
            NSLog("isim SwiftUI: openWindow(id: %@): the existing window", id ?? "nil")
            UIApplication.shared.requestSceneSessionActivation(existing, userActivity: nil, options: nil, errorHandler: nil)
            return
        }
        let a = NSUserActivity(activityType: activityType)
        var info: [String: Any] = ["id": id ?? ""]
        if let value { info["value"] = value }
        a.userInfo = info
        NSLog("isim SwiftUI: openWindow(id: %@): a new window", id ?? "nil")
        UIApplication.shared.requestSceneSessionActivation(nil, userActivity: a, options: nil) { e in NSLog("isim SwiftUI: openWindow failed: %@", "\(e)") }
    }
    static func dismiss(_ session: UISceneSession?) {
        guard supported, let session, UIApplication.shared.openSessions.count > 1 else { NSLog("isim SwiftUI: dismissWindow ignored"); return }
        NSLog("isim SwiftUI: dismissWindow %@", sessionInfo(session)?.id ?? "main")
        UIApplication.shared.requestSceneSessionDestruction(session, options: nil, errorHandler: nil)
    }
    static func dismiss(id: String, value: Data?) {
        for s in UIApplication.shared.openSessions where sessionInfo(s).map({ $0.id == id && (value == nil || $0.value == value) }) ?? false { dismiss(s) }
    }
}

// MARK: - @SceneStorage persistence (state restoration)

@MainActor enum _SUISceneState {
    static func activity() -> NSUserActivity {
        let a = NSUserActivity(activityType: "isim.swiftui.scenestorage")
        var vals: [String: Any] = [:]
        for (k, v) in _sceneValues {
            if v is String || v is Int || v is Double || v is Bool { vals[k] = v }
        }
        a.addUserInfoEntries(from: ["_IsimSceneStorage": vals])
        return a
    }
    static func restore(_ a: NSUserActivity?) {
        guard let vals = a?.userInfo?["_IsimSceneStorage"] as? [String: Any] else { return }
        for (k, v) in vals where _sceneValues[k] == nil { _sceneValues[k] = v }
        NSLog("isim SwiftUI: restored %ld @SceneStorage value(s)", vals.count)
    }
}
