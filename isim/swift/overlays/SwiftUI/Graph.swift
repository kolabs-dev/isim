// isim SwiftUI: evaluation graph, layout nodes and UIKit rendering.
import UIKit

// MARK: - Proposals

struct _Proposal {
    var width: CGFloat?
    var height: CGFloat?
    static let unspecified = _Proposal(width: nil, height: nil)
    func inset(_ e: EdgeInsets) -> _Proposal {
        _Proposal(width: width.map { max(0, $0 - e.leading - e.trailing) }, height: height.map { max(0, $0 - e.top - e.bottom) })
    }
    subscript(axis: Axis) -> CGFloat? { axis == .horizontal ? width : height }
}
extension CGSize { subscript(axis: Axis) -> CGFloat { axis == .horizontal ? width : height } }

// MARK: - Graph

@MainActor final class _Graph {
    var storage: [String: AnyObject] = [:]
    var usedKeys: Set<String> = []
    // Retain new representables for the next fitting query or mount. A series
    // of queries with changing identities must not grow the mounted storage.
    private var fittingRepresentables: [String: _AnyStorage] = [:]
    func representableState<S: _AnyStorage>(_ key: String, make: () -> S) -> S {
        usedKeys.insert(key)
        if let s = storage[key] as? S { return s }
        if let s = fittingRepresentables[key] as? S {
            if !measuring { storage[key] = s }
            return s
        }
        let s = make()
        if measuring { fittingRepresentables[key] = s } else { storage[key] = s }
        return s
    }
    var views: [String: UIView] = [:]
    var mountedKeys: Set<String> = []
    weak var hostView: UIView?
    let root: () -> any View
    var evaluations = 0
    var safeArea = UIEdgeInsets.zero
    var keyboardHeight: CGFloat = 0
    var dismissals: [() -> Void] = []
    var postRender: [() -> Void] = []
    var changeValues: [String: Any] = [:]
    var measuring = false                                         // measure(): resolving without lasting effects
    var usedChanges: Set<String> = []
    var tasks: [String: Task<Void, Never>] = [:]
    var usedTasks: Set<String> = []
    var appeared: Set<String> = []
    var usedAppear: Set<String> = []
    var disappearActions: [String: () -> Void] = [:]
    var rendering = false, pending = false
    /// called when the tree's state changes (ImageRenderer's objectWillChange)
    var onInvalidate: (() -> Void)?
    let axRotorTargets = _AXRotorTargets()
    var urlHandlers: [String: (URL) -> Void] = [:]
    /// Every view is gone (the presentation hosting them was dismissed): disappear actions run, tasks are cancelled.
    func disappearAll() {
        let actions = disappearActions
        disappearActions = [:]; appeared = []
        for (_, t) in tasks { t.cancel() }
        tasks = [:]
        for a in actions.values { a() }
    }
    var urlObserver: NSObjectProtocol?
    var pendingURLs: [URL] = []
    func installURLObserver() {
        if urlObserver == nil {
            urlObserver = NotificationCenter.default.addObserver(forName: NSNotification.Name("_IsimOpenURL"), object: nil, queue: nil, using: { [weak self] (n: NSNotification) in
                guard let url = n.object as? NSURL else { return }
                let u = url as URL
                MainActor.assumeIsolated {
                    guard let self = self else { return }
                    if self.urlHandlers.isEmpty { self.pendingURLs.append(u) } else { for h in self.urlHandlers.values { h(u) } }
                }
            })
        }
    }
    /// onContinueUserActivity handlers (universal links: NSUserActivityTypeBrowsingWeb; with none, onOpenURL gets the URL)
    var activityHandlers: [String: (type: String, h: (NSUserActivity) -> Void)] = [:]
    var activityObserver: NSObjectProtocol?
    func installActivityObserver() {
        if activityObserver == nil {
            activityObserver = NotificationCenter.default.addObserver(forName: NSNotification.Name("_IsimContinueUserActivity"), object: nil, queue: nil, using: { [weak self] (n: NSNotification) in
                guard let act = n.object as? NSUserActivity else { return }
                MainActor.assumeIsolated {
                    guard let self = self else { return }
                    let hs = self.activityHandlers.values.filter { $0.type == act.activityType }
                    if !hs.isEmpty { for e in hs { e.h(act) } }
                    else if let u = act.webpageURL, !self.urlHandlers.isEmpty { for h in self.urlHandlers.values { h(u) } }
                    else { self.pendingActivities.append(act) }     /* e.g. a launch from Spotlight or an App Clip invocation: the handler registers when the view renders */
                }
            })
        }
    }
    var pendingActivities: [NSUserActivity] = []
    func registerActivityHandler(_ path: String, _ type: String, _ h: @escaping (NSUserActivity) -> Void) {
        activityHandlers[path] = (type, h)
        let now = pendingActivities.filter { $0.activityType == type }
        if !now.isEmpty { pendingActivities.removeAll { $0.activityType == type }; postRender.append { for a in now { h(a) } } }
    }
    func registerURLHandler(_ path: String, _ h: @escaping (URL) -> Void) {
        urlHandlers[path] = h
        // web activities (universal links) that arrived before any handler: after the render (when every handler is
        // registered) onOpenURL gets those no onContinueUserActivity handler of their type took
        if pendingActivities.contains(where: { $0.webpageURL != nil }) {
            postRender.append { [weak self] in
                guard let self else { return }
                let web = self.pendingActivities.filter { a in a.webpageURL != nil && !self.activityHandlers.values.contains { $0.type == a.activityType } }
                self.pendingActivities.removeAll { a in web.contains { $0 === a } }
                for a in web { for h in self.urlHandlers.values { h(a.webpageURL!) } }
            }
        }
        if !pendingURLs.isEmpty { let urls = pendingURLs; pendingURLs = []; postRender.append { for u in urls { h(u) } } }
    }
    var subscriptions: [String: (id: ObjectIdentifier, c: AnyCancellable)] = [:]
    var usedSubscriptions: Set<String> = []
    var receiveActions: [String: AnyObject] = [:]
    var idViews: [String: UIView] = [:]
    var appObservers: [NSObjectProtocol] = []
    deinit { for observer in appObservers { NotificationCenter.default.removeObserver(observer) } }
    func installAppObservers() {
        // Reduce Transparency changes material ink without changing the
        // view's traits. Refresh mounted foregrounds both ways.
        appObservers.append(NotificationCenter.default.addObserver(
            forName: UIAccessibility.reduceTransparencyStatusDidChangeNotification,
            object: nil, queue: nil) { [weak self] _ in self?.invalidate() })
        // scenePhase follows the application state
        let names = [UIApplication.didBecomeActiveNotification, UIApplication.willResignActiveNotification,
                     UIApplication.didEnterBackgroundNotification, UIApplication.willEnterForegroundNotification]
        for n in names {
            appObservers.append(NotificationCenter.default.addObserver(forName: n, object: nil, queue: nil, using: { [weak self] (_: NSNotification) in
                // entering inactive renders at once: willResignActive and didEnterBackground (willEnterForeground and
                // didBecomeActive) come one after the other, and each phase is seen, as on iOS
                MainActor.assumeIsolated {
                    switch n {
                    case UIApplication.willResignActiveNotification, UIApplication.willEnterForegroundNotification:
                        _scenePhaseOverride = .inactive
                        self?.invalidate(); self?.hostView?.layoutIfNeeded()   // seen before the next notification
                    default:
                        _scenePhaseOverride = nil                       // active / background: the application's state
                        self?.invalidate()
                    }
                }
            }))
        }
    }
    // animation bookkeeping (Animation.swift)
    var transitions: [String: AnyTransition] = [:]         // view key -> its .transition (for removal)
    var fresh: Set<ObjectIdentifier> = []                   // views created during this render
    var mountedViews: Set<ObjectIdentifier> = []
    var matchedFrames: [String: CGRect] = [:]               // matchedGeometryEffect id -> frame in the host view (last render)
    var newMatched: [String: CGRect] = [:]
    /// in an animated update: how far each moved view (with its ancestors) starts from where it ends, in window
    /// points — inserted views start shifted by their parent's so they appear where they belong, not riding along
    var originShift: [ObjectIdentifier: CGPoint] = [:]
    var oldSizes: [ObjectIdentifier: CGSize] = [:]
    var matchedKeys: [String: String] = [:]                 // view key -> matched id
    var appStorageObserver: NSObjectProtocol?                 // @AppStorage: re-render when a key changes
    var focusLinks: [(String, _FocusLink)] = []
    var submitActions: [String: () -> Void] = [:]
    /// innermost .focused() applied at or above a path
    func focusLink(for path: String) -> _FocusLink? {
        focusLinks.filter { path.hasPrefix($0.0) }.max { $0.0.count < $1.0.count }?.1
    }
    func submitAction(for path: String) -> (() -> Void)? {
        submitActions.filter { path.hasPrefix($0.key) }.max { $0.key.count < $1.key.count }?.value
    }

    // GeometryReader / onGeometryChange frames measured from the views (Geometry+Spaces.swift)
    var geometryReads: [String: (String, CoordinateSpace)] = [:]
    var geometryCache: [String: CGRect] = [:]
    var geometryPasses = 0, geometryPass = false
    var scrollGeometryObserver: NSObjectProtocol?

    init(root: @escaping () -> any View, observesApplication: Bool = true) {
        self.root = root
        if observesApplication { installURLObserver(); installActivityObserver(); installAppObservers() }
    }

    /// Callable from any context (bindings, UIKit callbacks); state changes happen on the main thread.
    nonisolated func invalidate() {
        guard Thread.isMainThread else {
            Task { @MainActor [weak self] in self?.invalidate() }    // state changed off the main thread
            return
        }
        MainActor.assumeIsolated {
            onInvalidate?()
            if rendering || measuring { pending = true; return }
            hostView?.setNeedsLayout()
        }
    }

    var renderCount = 0                                           // renders so far (the animation ticker waits for one)

    func render(bounds: CGRect, safeArea: UIEdgeInsets, traits: UITraitCollection) {
        renderCount += 1
        rendering = true
        defer { rendering = false }
        self.safeArea = safeArea
        usedKeys = []; mountedKeys = []; usedChanges = []; usedTasks = []; usedAppear = []; postRender = []; focusLinks = []; submitActions = [:]; urlHandlers = [:]
        usedSubscriptions = []; idViews = [:]; geometryReads = [:]
        if !geometryPass { geometryPasses = 0 }
        geometryPass = false
        var env = EnvironmentValues()
        env.colorScheme = traits.userInterfaceStyle == .dark ? .dark : .light
        _systemEnvironment(&env, traits: traits)
        _rootEnvironment(&env, self)                              // edit mode (Lists+Editing.swift)
        let animation = hostView?.window != nil ? _AnimationContext.take() : nil
        env._transaction = _AnimationContext.takeTransaction(animation)       // (Transaction.swift)
        let ctx = _Context(graph: self, path: "root", environment: env, nav: nil)
        // @Observable: properties read while the views evaluate are tracked; a change re-renders
        var resolved: _Node?
        withObservationTracking { resolved = _resolve(root(), ctx) } onChange: { [weak self] in self?.invalidate() }
        let node = resolved!
        // layout: content that does not manage the safe area itself stays inside it
        // A root image negotiates its aspect ratio in the safe area before
        // expanding, just like the same view inside a ZStack.
        let managesInsets = node.ignoresSafeArea && !((node as? _IgnoreSafeAreaNode)?.child is _AspectNode)
        let area = managesInsets ? bounds : bounds.inset(by: safeArea)
        _containerSizes = [bounds.inset(by: safeArea).size]          // containerRelativeFrame (CustomLayout.swift)
        let size = _sizeIn(area.size, node)
        // (content larger than the safe area is centered on it too)
        let origin = managesInsets ? CGPoint(x: area.minX + max(0, area.width - size.width) / 2, y: area.minY)
            : CGPoint(x: area.minX + (area.width - size.width) / 2, y: area.minY + (area.height - size.height) / 2)
        node.place(CGRect(origin: origin, size: managesInsets ? area.size : size))
        _containerSizes = []
        extendIntoSafeArea(node, offset: .zero, safe: bounds.inset(by: safeArea), bounds: bounds)
        matchTargets(node)
        mirrorRTL(node, rtl: false, width: bounds.width)
        if _isimGlassLook { snapToPixels(node, exact: .zero, placed: .zero) }
        fresh = []; mountedViews = []; newMatched = [:]; originShift = [:]; oldSizes = [:]
        let oldTransitions = transitions, oldMatchedKeys = matchedKeys
        transitions = [:]; matchedKeys = [:]
        let update = {
            if let host = self.hostView { self.mount(node, in: host, order: 0) }
            self.unmountGone(oldTransitions, oldMatchedKeys)
        }
        if let anim = animation { anim._run(update) } else { update() }
        matchedFrames = newMatched
        fittingRepresentables = [:]
        storage = storage.filter { usedKeys.contains($0.key) }
        changeValues = changeValues.filter { usedChanges.contains($0.key) }
        for (k, t) in tasks where !usedTasks.contains(k) { t.cancel(); tasks[k] = nil }
        for k in subscriptions.keys where !usedSubscriptions.contains(k) { subscriptions[k] = nil; receiveActions[k] = nil }
        for k in appeared where !usedAppear.contains(k) { appeared.remove(k); disappearActions.removeValue(forKey: k)?() }
        let work = dismissals + postRender
        dismissals = []; postRender = []
        for w in work { w() }
        verifyGeometry()
        if pending { pending = false; hostView?.setNeedsLayout() }
    }

    /// Lays out the root for a proposal without mounting it (UIHostingController.sizeThatFits(in:)).
    func measure(_ size: CGSize, traits: UITraitCollection) -> CGSize {
        // A representable's updateUIView can ask its hosting view for a fitting size.
        // Do not resolve another tree and recursively update the same UIView.
        guard !rendering, !measuring else { return size }
        var env = EnvironmentValues()
        env.colorScheme = traits.userInterfaceStyle == .dark ? .dark : .light
        _systemEnvironment(&env, traits: traits)
        _rootEnvironment(&env, self)
        // a measurement has no lasting effects: onAppear, task, onChange and the rest see the next render as before
        let saved = (postRender, usedKeys, appeared, disappearActions, tasks, changeValues)
        measuring = true
        usedKeys = []
        defer {
            if !fittingRepresentables.isEmpty {
                fittingRepresentables = fittingRepresentables.filter { usedKeys.contains($0.key) }
            }
            postRender = saved.0; usedKeys = saved.1; appeared = saved.2; disappearActions = saved.3; tasks = saved.4; changeValues = saved.5
            measuring = false
            if pending { pending = false; hostView?.setNeedsLayout() }
        }
        let node = _resolve(root(), _Context(graph: self, path: "root", environment: env, nav: nil))
        func dim(_ v: CGFloat) -> CGFloat? { v.isFinite && v > 0 && v < 1e6 ? v : nil }
        let s = node.sizeThatFits(_Proposal(width: dim(size.width), height: dim(size.height)))
        return CGSize(width: min(s.width, 1e6), height: min(s.height, 1e6))
    }

    /// The hosting view's intrinsicContentSize: the content's ideal size, with UIView.noIntrinsicMetric along an axis
    /// where it is flexible (it takes more room when offered: Color, Spacer, .frame(maxWidth: .infinity)); nil while
    /// rendering.
    func intrinsicSize(traits: UITraitCollection) -> CGSize? {
        guard !rendering, !measuring else { return nil }
        let ideal = measure(.zero, traits: traits), roomy = measure(CGSize(width: 100_000, height: 100_000), traits: traits)
        return CGSize(width: roomy.width > ideal.width + 0.5 ? UIView.noIntrinsicMetric : ideal.width,
                      height: roomy.height > ideal.height + 0.5 ? UIView.noIntrinsicMetric : ideal.height)
    }

    /// .ignoresSafeArea(): a view that reaches a safe-area edge grows to the screen edge (like SwiftUI).
    /// `nav`: the navigation level around the node, until its first scroll view takes over the large title.
    func extendIntoSafeArea(_ n: _Node, offset: CGPoint, safe: CGRect, bounds: CGRect, nav: _NavLevel? = nil, nested: Bool = false, inScroll: Bool = false) {
        let abs = n.frame.offsetBy(dx: offset.x, dy: offset.y)
        if !inScroll { _runUnderBars(n, abs, safe: safe, bounds: bounds, nav: nav) }
        if let i = n as? _IgnoreSafeAreaNode {
            var f = abs
            let e = i.edges, eps: CGFloat = 0.5
            if e.contains(.top), f.minY <= safe.minY + eps, f.minY > bounds.minY { f.size.height += f.minY - bounds.minY; f.origin.y = bounds.minY }
            if e.contains(.bottom), f.maxY >= safe.maxY - eps, f.maxY < bounds.maxY { f.size.height = bounds.maxY - f.minY }
            if e.contains(.leading), f.minX <= safe.minX + eps, f.minX > bounds.minX { f.size.width += f.minX - bounds.minX; f.origin.x = bounds.minX }
            if e.contains(.trailing), f.maxX >= safe.maxX - eps, f.maxX < bounds.maxX { f.size.width = bounds.maxX - f.minX }
            if f != abs {
                n.frame = f.offsetBy(dx: -offset.x, dy: -offset.y)
                i.fill(f.size, extending: true)
            }
            // nothing in it extends any further, but bars inside still have content under them
            if _isimGlassLook { for c in n.children { extendIntoSafeArea(c, offset: f.origin, safe: f, bounds: f, nested: true) } }
            return
        }
        // stacks and other containers splice group children with container-relative frames
        let base = n.transparent ? offset : CGPoint(x: abs.minX, y: abs.minY)
        func clamp(_ r: CGRect, minX: CGFloat? = nil, maxX: CGFloat? = nil, minY: CGFloat? = nil, maxY: CGFloat? = nil) -> CGRect {
            let x0 = minX.map { max(r.minX, $0) } ?? r.minX, x1 = maxX.map { min(r.maxX, $0) } ?? r.maxX
            let y0 = minY.map { max(r.minY, $0) } ?? r.minY, y1 = maxY.map { min(r.maxY, $0) } ?? r.maxY
            return CGRect(x: x0, y: y0, width: max(0, x1 - x0), height: max(0, y1 - y0))
        }
        if let tab = n as? _TabViewNode, case .bar = tab.style {
            let tabSafe = clamp(safe, minX: abs.minX + tab.sidebarWidth, maxY: abs.maxY - tab.barHeight)
            let tabBounds = tab.sidebarWidth > 0 ? clamp(bounds, minX: abs.minX + tab.sidebarWidth) : bounds
            for c in tab.children { extendIntoSafeArea(c, offset: base, safe: tabSafe, bounds: tabBounds, nested: nested) }
            return
        }
        if let nav = n as? _NavStackNode {
            let bounds = nested ? bounds.intersection(abs) : bounds      // (in a sheet card: its own edges)
            for (level, content) in zip(nav.levels, nav.nodes) {
                let topInset = nav.safeTop + (level.barHidden ? 0 : nav.barHeight) + (!content.ignoresSafeArea ? level.titleRoom : 0)
                let bottomInset = nav.safeBottom + level.bottomRoom(nav.safeBottom)
                let navSafe = clamp(safe, minY: abs.minY + topInset, maxY: abs.maxY - bottomInset)
                extendIntoSafeArea(content, offset: base, safe: navSafe, bounds: bounds, nav: level)
            }
            return
        }
        // Scroll content lies in its own coordinate space. An inner list can be far beyond the window.
        // Keep walking for explicit ignoresSafeArea and for any navigation bars of its own.
        let scrolling = inScroll || n is _ListNode || (n as? _ScrollNode)?.axes.contains(.vertical) == true
        for c in n.children { extendIntoSafeArea(c, offset: base, safe: safe, bounds: bounds, nav: nav, nested: nested, inScroll: scrolling) }
        // a gesture on a view that ignores the safe area covers all of that view
        if n is _GestureNode || (n as? _ButtonNode)?.accessibilityButton == false, let c = n.children.first as? _IgnoreSafeAreaNode {
            n.frame = c.frame.offsetBy(dx: n.frame.minX, dy: n.frame.minY); c.frame.origin = .zero
        }
        if let b = (n as? _BackgroundNode)?.background { extendIntoSafeArea(b, offset: base, safe: safe, bounds: bounds, inScroll: inScroll) }
    }

    // Both layout passes visit every node. Most have no views outside children.
    private func forEachExtraNode(of n: _Node, _ visit: (_Node) -> Void) {
        switch n {
        case let section as _SectionNode:
            if let header = section.header { visit(header) }
            if let footer = section.footer { visit(footer) }
        case let host as _BackgroundNode:
            if let background = host.background { visit(background) }
        case let masked as _AlphaMaskNode: visit(masked.mask)
        case let painted as _PaintedTextNode: visit(painted.text)
        default: break
        }
    }

    /// Right to left: SwiftUI lays out in the leading-to-trailing direction, so in a right-to-left environment each
    /// container's children are mirrored within it (stacks run right to left, leading alignment and padding are on
    /// the right, offsets mirror); content drawn by a view (text, images, shapes) is not mirrored.
    func mirrorRTL(_ n: _Node, rtl parentRTL: Bool, width: CGFloat) {
        if n.direction == nil { n.direction = parentRTL ? .rightToLeft : .leftToRight }
        if parentRTL {
            let overhang = (n as? _LabeledControlNode)?.overhang ?? (n as? _RepresentedSymbol)?.symbolMirrorOffset ?? 0
            n.frame.origin.x = width - n.frame.maxX + overhang
        }
        // the container of a group or section places its views: they mirror in it, as it does
        let section = n as? _SectionNode, spliced = n.transparent || section?.placed == false
        let rtl = spliced ? parentRTL : n.isRTL, w = spliced ? width : n.frame.width
        for c in n.children { mirrorRTL(c, rtl: rtl, width: w) }
        // what is not among its children
        forEachExtraNode(of: n) { mirrorRTL($0, rtl: rtl, width: w) }
        if let list = n as? _ListNode {
            for r in list.rows { mirrorRTL(r.node, rtl: rtl, width: r.rect.width) }
            for h in list.headers { mirrorRTL(h.node, rtl: rtl, width: list.banded(list.sections[h.section]) ? h.band.width : w) }
            for f in list.footers { mirrorRTL(f.0, rtl: rtl, width: w) }
            if let scopes = list.level?.search?.scopeNode { mirrorRTL(scopes, rtl: rtl, width: w) }
        }
        if let nav = n as? _NavStackNode {
            for c in nav.nodes.dropLast() { mirrorRTL(c, rtl: rtl, width: w) }
            for (_, item) in nav.top.toolbar { mirrorRTL(item, rtl: rtl, width: item.frame.width) }     // (the bar places them)
        }
    }

    // A centred symbol can also carry its own padding, frame or overlaid
    // stroke. A baseline stack shares its vertical edges with the symbol
    // only when that symbol spans the full height of the line.
    private func centredSymbol(_ node: _Node) -> Bool {
        var content = node
        while let wrapper = content as? _WrapperNode,
              wrapper is _PaddingNode || wrapper is _FrameNode || wrapper is _OverlayNode || wrapper is _BackgroundNode {
            content = wrapper.child
        }
        if let image = content as? _ImageNode { return image.symbolName != nil && !image.resizable }
        guard let stack = content as? _StackNode, stack.axis == .horizontal,
              stack.alignment.vertical == .firstTextBaseline || stack.alignment.vertical == .lastTextBaseline else { return false }
        return _flatten(stack.children).contains { child in
            guard let image = child as? _ImageNode, image.symbolName != nil, !image.resizable else { return false }
            return abs(image.frame.minY) < 1e-6 && abs(image.frame.height - stack.frame.height) < 1e-6
        }
    }

    /// Like SwiftUI, views are laid out exactly, but shown with every edge on the nearest whole pixel of the screen (halves
    /// go right and down). Rows and scrolled content start on whole pixels. Whether something is on half a pixel depends on
    /// the last bits, so this adds and rounds in the order that gives a phone's results: a stack counts on from its own place
    /// on the screen, view by view (`at`).
    func snapToPixels(_ n: _Node, exact: CGPoint, placed: CGPoint, at: [ObjectIdentifier: CGPoint] = [:],
                      inRow: Bool = false, glassSize: CGSize? = nil) {
        func origin(_ child: _Node, in parent: CGPoint) -> CGPoint {
            if let offset = child as? _OffsetNode { return offset.screenOrigin(in: parent) }
            return CGPoint(x: child.frame.minX + parent.x, y: child.frame.minY + parent.y)
        }
        let f = CGRect(origin: at[ObjectIdentifier(n)] ?? origin(n, in: exact), size: n.frame.size)
        let scale = _pixels, pixel = 1 / scale
        let symbol = (n as? _RepresentedSymbol)?.symbolMirrorOffset != nil
        // A fixed system image and the background attached directly to it
        // share the same pixel-sized box. Place the pair as one unit.
        let artwork = ((n as? _BackgroundNode)?.child ?? n) as? _ImageNode
        let fixedSymbol = _isimGlassLook && artwork?.symbolName != nil && artwork?.resizable == false
        func near(_ v: CGFloat) -> CGFloat {
            guard v.isFinite else { return v }
            // UIKit's symbol bearings are already in pixels. Perform the
            // addition in that space. Accumulating stack offsets in points
            // can leave a centred image a few ulps short of a half-pixel.
            if fixedSymbol { return (v * scale + 0.5 + 1e-6).rounded(.down) / scale }
            if symbol { return (v * scale + 0.5).nextUp.rounded(.down) / scale }
            return ((v + pixel / 2) / pixel).rounded(.down) / scale
        }
        // The far edge of a hosted UIKit view, and of a rounded shape: add the origin and the size in pixels, where whole
        // and half sizes are exact. Their sum in points can lose its last bit and put an edge that is on half a pixel on
        // the other side of it. A phone does round the sum in points for a plain colour, even behind a hosted view of the
        // same frame, and in a list row, which has a grid of its own.
        let exactEnd: Bool
        switch n {
        case let shape as _ShapeNode: if case .rect = shape.kind { exactEnd = false } else { exactEnd = true }
        case is _RepresentedSymbol, is _ProgressNode: exactEnd = true
        default: exactEnd = false
        }
        func far(_ origin: CGFloat, _ length: CGFloat) -> CGFloat {
            guard _isimGlassLook, exactEnd, !inRow, !symbol, origin.isFinite, length.isFinite else { return near(origin + length) }
            // A size that is a whole number of half pixels can itself be a bit off. The origin's last bits do count.
            let size = length * scale, halves = (size * 2).rounded() / 2
            return (origin * scale + (abs(size - halves) < 1e-6 ? halves : size) + 0.5).rounded(.down) / scale
        }
        // An image flush against its container (for example, a button's
        // label) must stay flush when the container has already snapped.
        let flush = fixedSymbol && n is _ImageNode
        let x = flush && f.minX == exact.x ? placed.x : near(f.minX)
        let y = flush && f.minY == exact.y ? placed.y : near(f.minY)
        if !n.transparent {
            // Keep integral text and image sizes to avoid clipping. Preserve a circle's
            // integral diameter too. Rounding the far edges can lose a pixel on one axis.
            let circle: Bool
            if case .circle? = (n as? _ShapeNode)?.kind { circle = f.width == f.height } else { circle = false }
            let fixed = circle || symbol || fixedSymbol || n is _TextNode || n is _RichTextNode || (n as? _ImageNode)?.resizable == false
            func whole(_ v: CGFloat) -> Bool { fixed && abs(v * scale - (v * scale).rounded()) < 1e-6 }
            n.frame = CGRect(x: x - placed.x, y: y - placed.y,
                             width: whole(f.width) ? f.width : glassSize?.width ?? (far(f.minX, f.width) - x),
                             height: whole(f.height) ? f.height : glassSize?.height ?? (far(f.minY, f.height) - y))
        }
        let own = n is _ListNode || n is _ScrollNode
        // what is on glass is a layer of its own: it counts from the glass's edges on the screen
        let glass = (n as? _BackgroundNode)?.background is _GlassNode
        let to = n.transparent ? placed : own || glass ? .zero : CGPoint(x: x, y: y)
        let from = n.transparent ? exact : own || glass ? .zero : fixedSymbol ? to : f.origin
        var at = n.transparent ? at : [:]
        if let stack = n as? _StackNode, !n.transparent {
            var next: CGFloat?
            for (i, c) in _flatten(stack.children).enumerated() where i < stack.steps.count {
                var p = origin(c, in: from)
                if stack.axis == .vertical { if let v = next, abs(v - p.y) < 1e-6 { p.y = v }; next = (p.y + c.frame.height) + stack.steps[i] }
                else { if let v = next, abs(v - p.x) < 1e-6 { p.x = v }; next = (p.x + c.frame.width) + stack.steps[i] }
                // On a list row's own grid, a centered HStack child is placed from the middle of the stack. Adding its
                // local offset instead can put a half-pixel edge on the other side of the rounding boundary.
                // A labelled control places its own fixed-size view within the space assigned by the stack.
                if inRow, stack.axis == .horizontal, stack.alignment.vertical == .center,
                   !(c is _LabeledControlNode), c.frame.midY == f.height / 2 {
                    p.y = f.midY - c.frame.height / 2
                }
                at[ObjectIdentifier(c)] = p
            }
        }
        if let stack = n as? _ZStackNode, !inRow, _isimGlassLook, stack.alignment == .center {
            // Place a whole-pixel symbol box by its centre. Work in
            // half pixels until both edges have been located. Adding a
            // local offset in points can lose a bit at a half-pixel tie
            // and either shift the line or shrink the attached artwork.
            func centred(_ value: CGFloat, _ length: CGFloat, _ middle: CGFloat) -> CGFloat {
                let size = length * scale, whole = size.rounded()
                let start = ((2 * middle * scale).rounded() - whole) / 2
                guard abs(size - whole) < 1e-6, abs(value * scale - start) < 1e-6 else { return value }
                let point = start / scale
                // The nearest representable point can fall just below
                // the tie at 3x. Use the next one only when converting
                // back would round to a different pixel.
                let first = (start + 0.5).rounded(.down) / scale
                return near(point) < first ? point.nextUp : point
            }
            for child in _flatten(stack.children) where centredSymbol(child) {
                var p = origin(child, in: from)
                p.x = centred(p.x, child.frame.width, f.midX)
                p.y = centred(p.y, child.frame.height, f.midY)
                at[ObjectIdentifier(child)] = p
            }
        }
        // Carry the pane's snapped size through full-size wrappers to the fill.
        // Inset content still rounds on the glass's local grid.
        let carriesFill = (glass || glassSize != nil) && !own
        func fillSize(_ c: _Node) -> CGSize? {
            guard c.frame.origin == .zero, c.frame.size == f.size else { return nil }
            return n.transparent ? glassSize : n.frame.size
        }
        if carriesFill {
            for c in n.children {
                snapToPixels(c, exact: from, placed: to, at: at, inRow: inRow, glassSize: fillSize(c))
            }
        } else {
            for c in n.children { snapToPixels(c, exact: from, placed: to, at: at, inRow: inRow) }
        }
        forEachExtraNode(of: n) { c in
            // A glass pane follows the snapped bounds of its host. Rounding
            // its original size again at zero can move the rim by a pixel.
            if c is _GlassNode { c.place(CGRect(origin: .zero, size: n.frame.size)) }
            else { snapToPixels(c, exact: from, placed: to, inRow: inRow, glassSize: carriesFill ? fillSize(c) : nil) }
        }
        if let list = n as? _ListNode {                      // its rows, which are not its children
            for row in list.rows { snapToPixels(row.node, exact: .zero, placed: .zero, inRow: true) }
            for footer in list.footers { snapToPixels(footer.0, exact: .zero, placed: .zero, inRow: true) }
            for h in list.headers where !list.banded(list.sections[h.section]) { snapToPixels(h.node, exact: CGPoint(x: 0, y: 0.01), placed: .zero, inRow: true) }
        }
    }

    /// matchedGeometryEffect(isSource: false): such views take their source's geometry (both laid out in the host's
    /// coordinates; scroll offsets are not counted) and lay their content out again at the new size.
    func matchTargets(_ root: _Node) {
        var sources: [String: CGRect] = [:], targets: [(_MatchedNode, CGPoint)] = []
        func walk(_ n: _Node, _ offset: CGPoint) {
            let abs = n.frame.offsetBy(dx: offset.x, dy: offset.y)
            if let m = n as? _MatchedNode {
                if m.isSource { if sources[m.matchKey] == nil { sources[m.matchKey] = abs } } else { targets.append((m, offset)) }
            }
            let base = n.transparent ? offset : abs.origin
            for c in n.children { walk(c, base) }
            if let b = (n as? _BackgroundNode)?.background { walk(b, base) }
        }
        walk(root, .zero)
        for (m, offset) in targets {
            guard let src = sources[m.matchKey] else { continue }
            let f = m.matched(m.frame, to: src.offsetBy(dx: -offset.x, dy: -offset.y))
            if f.size != m.frame.size { m.child.place(CGRect(origin: .zero, size: f.size)) }
            m.frame = f
        }
    }

    /// Reuses the UIKit view for a node position (same class), or creates it.
    func view<T: UIView>(_ key: String, _ make: () -> T) -> T {
        mountedKeys.insert(key)
        if let v = views[key] as? T { return v }
        views[key]?.removeFromSuperview()
        let v = make()
        views[key] = v
        fresh.insert(ObjectIdentifier(v))
        return v
    }

    /// Views of nodes that went away. In an animated update the outermost ones play their removal
    /// transition (default: fade out) and leave afterwards, together with their subviews.
    func unmountGone(_ oldTransitions: [String: AnyTransition], _ oldMatchedKeys: [String: String]) {
        let gone = views.filter { !mountedKeys.contains($0.key) }
        for k in gone.keys { views[k] = nil }
        let animating = UIView.inheritedAnimationDuration > 0
        var leaving: [UIView] = []
        for (k, v) in gone {
            guard let sup = v.superview, mountedViews.contains(ObjectIdentifier(sup)) || sup === hostView else { continue }
            if let m = oldMatchedKeys[k], let to = newMatched[m] {
                // its match took over: it moves to the new frame as it fades (the new one moves from its frame)
                guard animating else { continue }
                v.isUserInteractionEnabled = false
                let shift = originShift[ObjectIdentifier(sup)] ?? .zero
                let r = sup.convert(to, from: hostView).offsetBy(dx: shift.x, dy: shift.y), b = v.bounds.size
                v.center = CGPoint(x: r.midX, y: r.midY)
                v.transform = v.transform.concatenating(CGAffineTransform(scaleX: max(0.01, r.width / max(1, b.width)), y: max(0.01, r.height / max(1, b.height))))
                v.alpha = 0
                let d = UIView.inheritedAnimationDuration
                DispatchQueue.main.asyncAfter(deadline: .now() + d + 0.05) { v.removeFromSuperview() }
                leaving.append(v)
                continue
            }
            let t = oldTransitions[k]
            guard animating || t?.animation != nil else { continue }
            if case .identity? = t?.kind { continue }
            v.isUserInteractionEnabled = false
            let container = CGRect(origin: sup.bounds.origin, size: oldSizes[ObjectIdentifier(sup)] ?? sup.bounds.size)   // (its size before the update)
            // (shifted by its container's move, so it leaves from where it was rather than riding along)
            let shift = originShift[ObjectIdentifier(sup)] ?? .zero
            let d = t?.animation.map { ($0.duration + $0.delayTime) / $0.speedFactor } ?? UIView.inheritedAnimationDuration
            let out = { v._setFrameKeepingTransform(AnyTransition.apply(t?.kind ?? .opacity, insertion: false, to: v, frame: v._untransformedFrame, container: container, duration: d).offsetBy(dx: shift.x, dy: shift.y)) }
            if let a = t?.animation { a._run(out, completion: { v.removeFromSuperview() }) }
            else {
                out()
                let d = UIView.inheritedAnimationDuration
                DispatchQueue.main.asyncAfter(deadline: .now() + d + 0.05) { v.removeFromSuperview() }
            }
            leaving.append(v)
        }
        for (_, v) in gone where !leaving.contains(where: { v === $0 || v.isDescendant(of: $0) }) { v.removeFromSuperview() }
    }

    /// Place and measure siblings in source order. Only their stacking and hit testing use zIndex.
    /// Swift's stable sort keeps the later child in front at an equal depth.
    func mountSiblings(_ nodes: [_Node], in view: UIView) {
        if nodes.count > 1, nodes.contains(where: { $0.stackingOrder != 0 }) {
            for i in nodes.indices.sorted(by: { nodes[$0].stackingOrder < nodes[$1].stackingOrder }) {
                mount(nodes[i], in: view, order: i)
            }
        } else {
            for (i, c) in nodes.enumerated() { mount(c, in: view, order: i) }
        }
    }

    /// Mounts a node (and its subtree) as a subview of `parent` at `frame` (node.frame is parent-relative).
    func mount(_ node: _Node, in parent: UIView, order: Int) {
        if node is _GroupNode && !(node.children.isEmpty) && node.transparent {
            for c in node.children { mount(c, in: parent, order: order) }
            return
        }
        let v = node.mountView(self)
        mountedViews.insert(ObjectIdentifier(v))
        if v.superview !== parent { parent.addSubview(v) } else { parent.bringSubviewToFront(v) }
        let shift = originShift[ObjectIdentifier(parent)] ?? .zero
        if fresh.contains(ObjectIdentifier(v)) {
            // a new view: no animation from its initial (zero) state; the outermost new view plays its transition
            v._isim_removeAllAnimations()
            let matched = (node as? _MatchedNode).flatMap { matchedFrames[$0.matchKey] }.map { parent.convert($0, from: hostView).offsetBy(dx: shift.x, dy: shift.y) }
            let t = (node as? _TransitionNode)?.transition
            // (a matched view moves from its match even inside a view inserted with it, which fades in around it)
            if !fresh.contains(ObjectIdentifier(parent)) || matched != nil, UIView.inheritedAnimationDuration > 0 || t?.animation != nil {
                let alpha = v.alpha, transform = v.transform
                let d = t?.animation.map { ($0.duration + $0.delayTime) / $0.speedFactor } ?? UIView.inheritedAnimationDuration
                var skip = false
                UIView.performWithoutAnimation {
                    if let matched {
                        // from the match's frame: its own size scaled to it (the content keeps its layout)
                        v.frame = node.frame
                        v.center = CGPoint(x: matched.midX, y: matched.midY)
                        v.transform = transform.concatenating(CGAffineTransform(scaleX: max(0.01, matched.width / max(1, node.frame.width)),
                                                                                y: max(0.01, matched.height / max(1, node.frame.height))))
                    }
                    else if case .identity? = t?.kind { v.frame = node.frame; skip = true }
                    else {
                        let f = AnyTransition.apply(t?.kind ?? .opacity, insertion: true, to: v, frame: node.frame, container: parent.bounds, duration: d)
                        v._setFrameKeepingTransform(f.offsetBy(dx: -shift.x, dy: -shift.y))
                    }
                }
                if !skip {
                    let settle = { v.alpha = alpha; v.transform = transform; v.frame = node.frame }
                    if let a = t?.animation { a._run(settle) } else { settle() }
                }
            } else {
                UIView.performWithoutAnimation { v.frame = node.frame }
            }
        } else if v.frame != node.frame {
            if UIView.inheritedAnimationDuration > 0 {
                let old = v.frame
                originShift[ObjectIdentifier(v)] = CGPoint(x: shift.x + old.minX - node.frame.minX, y: shift.y + old.minY - node.frame.minY)
                oldSizes[ObjectIdentifier(v)] = old.size
            }
            v.frame = node.frame
        } else if shift != .zero { originShift[ObjectIdentifier(v)] = shift }
        if let m = node as? _MatchedNode, m.isSource {
            matchedKeys[m.viewKey] = m.matchKey
            newMatched[m.matchKey] = parent.convert(node.frame, to: hostView)
        }
        v._setDirection(rtl: node.isRTL)                           // UIKit controls inside follow
        if v._usesSwiftUIControlElement || node.accessibilityIdentifier != nil {
            v._setSwiftUIIdentifier(node.accessibilityIdentifier)
        }
        if let label = node.accessibilityLabel { v.accessibilityLabel = label }
        for apply in node.accessibilityApply { apply(v) }          // accessibility modifiers (Accessibility.swift)
        // rotor entries find their elements by ForEach id or .id(_:) (Accessibility+More.swift)
        if let t = node.tag { axRotorTargets.views[t] = _AXRotorTargets.WeakBox(v) }
        if let i = node as? _IDNode { axRotorTargets.views[AnyHashable(i.idTag)] = _AXRotorTargets.WeakBox(v) }
        node.mountChildren(self, in: v)
    }
}

extension CGRect {
    /// The frame at the same distance from the other side of a container, when that is laid out right to left.
    func _mirrored(_ rtl: Bool, in width: CGFloat) -> CGRect { rtl ? CGRect(x: width - maxX, y: minY, width: self.width, height: height) : self }
}
extension UIImage {
    /// Chevrons and the like point the other way right to left.
    func _directed(_ rtl: Bool) -> UIImage { rtl ? withHorizontallyFlippedOrientation() : self }
}
extension UIView {
    /// A Button (including NavigationLink) or Toggle has its own accessibility identity.
    /// Views supplied by UIViewRepresentable retain their UIKit identifiers.
    var _usesSwiftUIControlElement: Bool {
        self is _SUIControl || self is _SUISwitch || self is _SUIToolbarButton
    }
    func _setSwiftUIIdentifier(_ identifier: String?) {
        if _usesSwiftUIControlElement {
            let hook = NSSelectorFromString("_isim_setSwiftUIAccessibilityIdentifier:")
            if responds(to: hook) {
                perform(hook, with: identifier as NSString?)
                return
            }
        }
        accessibilityIdentifier = identifier
    }
    /// The view's own direction, where it differs from the app's.
    func _setDirection(rtl: Bool) {
        if rtl != (UIApplication.shared.userInterfaceLayoutDirection == .rightToLeft) {
            semanticContentAttribute = rtl ? .forceRightToLeft : .forceLeftToRight
        } else if semanticContentAttribute == .forceRightToLeft || semanticContentAttribute == .forceLeftToRight {
            semanticContentAttribute = .unspecified
        }
    }
    /// The frame the view has without its transform (its center and bounds size).
    var _untransformedFrame: CGRect { CGRect(x: center.x - bounds.width / 2, y: center.y - bounds.height / 2, width: bounds.width, height: bounds.height) }
    /// Moves and sizes the view through its center and bounds, so a transform (a scale transition) stays about it.
    func _setFrameKeepingTransform(_ f: CGRect) {
        bounds = CGRect(origin: bounds.origin, size: f.size)
        center = CGPoint(x: f.midX, y: f.midY)
    }
}

// MARK: - Nodes

@MainActor class _Node {
    let path: String
    var children: [_Node]
    /// the view this node was resolved from, and where (a Subview resolves it again under another environment)
    var source: (view: any View, path: String)?
    var frame: CGRect = .zero
    /// in a right-to-left environment: its children are mirrored, leading text aligns right
    var isRTL: Bool { direction == .rightToLeft }
    /// nil until resolved; nodes a control makes for itself (a Toggle's switch) take their parent's (Graph.mirrorRTL)
    var direction: LayoutDirection?
    var accessibilityIdentifier: String?
    var accessibilityLabel: String?
    var accessibilityApply: [(UIView) -> Void] = []
    /// .tag(_:) (or ForEach's id): the value Picker and TabView select by
    var tag: AnyHashable?
    /// .tabItem { } content and .badge
    var tabItem: _Node?
    var badge: String?
    /// deleteDisabled / moveDisabled / selectionDisabled (List rows; nil when not set)
    var rowDisabled: (delete: Bool?, move: Bool?, selection: Bool?) = (nil, nil, nil)
    /// badgeProminence where the badge was set: 0 standard, 1 increased, 2 decreased
    var badgeProminence = 0
    /// Tab(role:): 0 none, 1 search, 2 prominent
    var tabRole = 0
    /// TabSection title (TabView sidebar), toolbar item priority (visibilityPriority) and spacer width (ToolbarSpacer)
    var tabSection: String?
    /// tab customization (TabView+More.swift): the tab's and its section's customizationID, default visibilities
    /// (tab bar, sidebar), customization behavior (0 automatic, 1 disabled, 2 reorderable)
    var tabCustomID: String?, tabSectionID: String?
    var tabDefaultHidden = (bar: false, sidebar: false)
    var tabBehavior = 0
    /// ArrangementView sizing preferences (Arrangement.swift)
    var arrangementSizing: _ArrangementSizing?
    var toolbarPriority = 0
    var isDefaultSearch = false
    var toolbarSpacer: CGFloat?
    /// action when this node is a whole list row (Button, NavigationLink, Link)
    var rowAction: (() -> Void)?
    var rowAccessory: String? { children.count == 1 ? children[0].rowAccessory : nil }
    var transparent: Bool { false }
    var ignoresSafeArea: Bool { children.count == 1 ? children[0].ignoresSafeArea : false }
    /// Height of the lines that fit, including modifiers. Only text can shrink to fit a smaller proposal.
    func textHeight(fitting height: CGFloat) -> CGFloat? { children.count == 1 ? children[0].textHeight(fitting: height) : nil }
    /// A container starts a new stacking context, even when it has just one child.
    var stackingOrder = 0.0
    /// Spacer-like flexibility along a stack axis
    var isSpacer: Bool { false }
    var layoutPriority: Double { children.count == 1 ? children[0].layoutPriority : 0 }

    init(path: String, children: [_Node]) {
        self.path = path; self.children = children
        if children.count == 1 { rowAction = children[0].rowAction }
    }
    /// Default: a container sized like its (single) content; children overlap.
    func sizeThatFits(_ p: _Proposal) -> CGSize {
        var s = CGSize.zero
        for c in children { let cs = c.sizeThatFits(p); s.width = max(s.width, cs.width); s.height = max(s.height, cs.height) }
        return s
    }
    func place(_ rect: CGRect) {
        frame = rect
        for c in children {
            let cs = c.sizeThatFits(_Proposal(width: rect.width, height: rect.height))
            c.place(CGRect(x: (rect.width - cs.width) / 2, y: (rect.height - cs.height) / 2, width: cs.width, height: cs.height))
        }
    }
    var viewKey: String { path + "|" + String(describing: type(of: self)) }
    func mountView(_ g: _Graph) -> UIView { g.view(viewKey) { _PassthroughView() } }
    func mountChildren(_ g: _Graph, in view: UIView) {
        for (i, c) in children.enumerated() { g.mount(c, in: view, order: i) }
    }
}

/// A plain container that does not intercept touches outside its children.
final class _PassthroughView: UIView {
    var hovers: Bool { gestureRecognizers?.contains { $0 is UIHoverGestureRecognizer || $0 is _SUIGlassPressRecognizer } ?? false }   // hover, interactive glass
    override func hitTest(_ point: CGPoint, with event: UIEvent?) -> UIView? {
        let v = super.hitTest(point, with: event)
        // (drag/drop interactions and hover recognizers make it a target)
        if v != nil || clipsToBounds || isHidden || !isUserInteractionEnabled || alpha <= 0.01 { return v === self && interactions.isEmpty && !hovers ? nil : v }
        // like SwiftUI, content outside a container's frame (offset, overflowing) still takes touches
        for s in subviews.reversed() { if let h = s.hitTest(s.convert(point, from: self), with: event) { return h } }
        return nil
    }
}

/// Several views without a container of their own (TupleView, Group, ForEach, conditionals).
/// Stacks splice their children in; elsewhere they lay out like a VStack.
final class _GroupNode: _Node {
    override var transparent: Bool { true }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { _stackSize(children, axis: .vertical, spacing: 8, p) }
    override func place(_ rect: CGRect) {
        frame = rect
        _stackPlace(children, axis: .vertical, spacing: 8, alignment: .center, in: CGRect(origin: rect.origin, size: rect.size), relative: false)
    }
    override func mountView(_ g: _Graph) -> UIView { g.view(viewKey) { _PassthroughView() } }
}

/// The views of a container: groups (TupleView, ForEach, ...) and sections (outside a List: header, rows, footer)
/// are spliced in.
@MainActor func _flatten(_ nodes: [_Node]) -> [_Node] {
    var out: [_Node] = []
    for n in nodes {
        if n is _GroupNode { out += _flatten(n.children) }
        else if let s = n as? _SectionNode { out += s.spliced }
        else { out.append(n) }
    }
    return out
}
/// Like _flatten, but sections stay whole (List and Form content).
@MainActor func _flattenGroups(_ nodes: [_Node]) -> [_Node] {
    var out: [_Node] = []
    for n in nodes { if n is _GroupNode { out += _flattenGroups(n.children) } else { out.append(n) } }
    return out
}

// MARK: - Stack layout (proposal-based, flexibility-ordered like SwiftUI)

/// The size of a node in a room that does not limit it (a frame, an overlay, a background): it may be larger, but
/// text is cut to the lines that fit, at least one.
@MainActor func _sizeIn(_ room: CGSize, _ n: _Node) -> CGSize {
    var s = n.sizeThatFits(_Proposal(width: room.width, height: room.height))
    if s.height > room.height, let fit = n.textHeight(fitting: room.height) { s.height = min(s.height, fit) }
    return s
}

@MainActor func _stackSizes(_ nodes: [_Node], axis: Axis, gaps: [CGFloat], _ p: _Proposal) -> [CGSize] {
    let n = nodes.count
    if n == 0 { return [] }
    // spacers take space only along the stack axis
    func spacerSize(_ s: _SpacerNode, _ main: CGFloat?) -> CGSize {
        let m = max(s.minLength, main ?? s.minLength)
        return axis == .vertical ? CGSize(width: 0, height: m) : CGSize(width: m, height: 0)
    }
    func measure(_ node: _Node, _ q: _Proposal) -> CGSize {
        if let sp = node as? _SpacerNode { return spacerSize(sp, q[axis]) }
        return node.sizeThatFits(q)
    }
    guard let total = p[axis] else {
        return nodes.map { measure($0, axis == .vertical ? _Proposal(width: p.width, height: nil) : _Proposal(width: nil, height: p.height)) }
    }
    // flexibility = max - min along the axis; least flexible first, higher layout priority first
    func prop(_ v: CGFloat) -> _Proposal { axis == .vertical ? _Proposal(width: p.width, height: v) : _Proposal(width: v, height: p.height) }
    var order: [Int] = []
    order.reserveCapacity(n)
    for i in nodes.indices where !nodes[i].isSpacer { order.append(i) }
    // Keep one record per child, but preserve the separate minimum and flexibility probe passes.
    struct Metrics {
        let priority: Double
        var minimum: CGFloat = 0
        var flex: CGFloat = .infinity
    }
    var metrics = nodes.map { Metrics(priority: $0.layoutPriority.isNaN ? 0 : $0.layoutPriority) }
    // A squeezed label can be narrower than its ellipsis. The sibling with
    // higher priority gets the first offer and may leave only part of a glyph.
    for i in nodes.indices { metrics[i].minimum = nodes[i].sizeThatFits(prop(0))[axis] }
    for i in nodes.indices where !nodes[i].isSpacer {
        metrics[i].flex = min(nodes[i].sizeThatFits(prop(1e6))[axis], 1e6) - metrics[i].minimum
    }
    // like SwiftUI: spacers reserve their minimum length and take what the other views leave;
    // the other views are offered an equal share of the rest, least flexible first
    var spacerIdx = (0..<n).filter { nodes[$0].isSpacer }
    let spacerMin = spacerIdx.reduce(CGFloat(0)) { $0 + metrics[$1].minimum }
    // Fit the largest minima first so an earlier spacer cannot spend a later one's minimum.
    // Sizes are stored by index, preserving the original placement order.
    if spacerIdx.count > 1 { spacerIdx.sort { metrics[$0].minimum > metrics[$1].minimum } }
    if order.count > 1 {
        order.sort { (metrics[$0].priority, -metrics[$0].flex) > (metrics[$1].priority, -metrics[$1].flex) }
    }
    var remaining = max(0, total - gaps.reduce(0, +) - spacerMin)
    var sizes = [CGSize](repeating: .zero, count: n)
    // Each priority shares what is left after the minimum lengths of the lower ones, so a view of a higher
    // priority shrinks only once they are at theirs.
    // With a single priority the whole order shares the offer, with no lower minima to reserve.
    var end = order.count
    var held: CGFloat = 0
    var reserved: [CGFloat] = []
    if let first = order.first, let last = order.last, metrics[first].priority != metrics[last].priority {
        end = 0
        reserved = [CGFloat](repeating: 0, count: order.count + 1)
        for k in order.indices.reversed() { reserved[k] = reserved[k + 1] + metrics[order[k]].minimum }
    }
    for k in order.indices {
        if k == end {
            repeat { end += 1 } while end < order.count && metrics[order[end]].priority == metrics[order[k]].priority
            held = reserved[end]
        }
        let i = order[k], s = measure(nodes[i], prop(max(0, remaining - held) / CGFloat(end - k)))
        sizes[i] = s
        remaining = max(0, remaining - s[axis])
    }
    remaining += spacerMin
    for (k, i) in spacerIdx.enumerated() {
        let share = remaining / CGFloat(spacerIdx.count - k)
        let s = measure(nodes[i], prop(share))
        sizes[i] = s
        remaining = max(0, remaining - s[axis])
    }
    return sizes
}
/// The gaps after each of a stack's views but the last.
@MainActor func _stackGaps(_ nodes: [_Node], _ axis: Axis, _ spacing: CGFloat, _ automatic: Bool) -> [CGFloat] {
    nodes.count < 2 ? [] : (0..<nodes.count - 1).map { automatic ? _stackGap(nodes[$0], nodes[$0 + 1], axis) : spacing }
}
@MainActor func _stackSize(_ children: [_Node], axis: Axis, spacing: CGFloat, automatic: Bool = false, _ p: _Proposal, alignment: Alignment? = nil) -> CGSize {
    let nodes = _flatten(children)
    let gaps = _stackGaps(nodes, axis, spacing, automatic)
    let sizes = _stackSizes(nodes, axis: axis, gaps: gaps, p)
    let main = sizes.reduce(0) { $0 + $1[axis] } + gaps.reduce(0, +)
    var cross = sizes.map { $0[axis == .vertical ? .horizontal : .vertical] }.max() ?? 0
    // alignment guides (CustomLayout.swift) can widen the stack across its axis
    if let a = alignment, let g = _guidedAxis(nodes, sizes, horizontal: axis == .vertical, axis == .vertical ? a.horizontal.id : a.vertical.id) { cross = g.extent }
    return axis == .vertical ? CGSize(width: cross, height: main) : CGSize(width: main, height: cross)
}
/// Places children inside `rect`; with relative = true frames are relative to rect's origin.
/// Returns the space after each view.
@discardableResult
@MainActor func _stackPlace(_ children: [_Node], axis: Axis, spacing: CGFloat, automatic: Bool = false, alignment: Alignment, in rect: CGRect, relative: Bool) -> [CGFloat] {
    let nodes = _flatten(children)
    let gaps = _stackGaps(nodes, axis, spacing, automatic)
    // (a lone text is cut to the stack's room, which _sizeIn may have cut for it)
    let sizes = nodes.count == 1 && !nodes[0].isSpacer ? [_sizeIn(rect.size, nodes[0])]
        : _stackSizes(nodes, axis: axis, gaps: gaps, _Proposal(width: rect.width, height: rect.height))
    var pos: CGFloat = 0
    let base = relative ? CGPoint.zero : rect.origin
    let guided = _guidedAxis(nodes, sizes, horizontal: axis == .vertical, axis == .vertical ? alignment.horizontal.id : alignment.vertical.id)
    let guidedStart = guided.map { max(0, ((axis == .vertical ? rect.width : rect.height) - $0.extent) / 2) } ?? 0
    for (i, node) in nodes.enumerated() {
        let s = sizes[i]
        var f: CGRect
        if axis == .vertical {
            var x: CGFloat = (rect.width - s.width) / 2
            if alignment.horizontal == .leading { x = 0 } else if alignment.horizontal == .trailing { x = rect.width - s.width }
            if let g = guided { x = guidedStart + g.offsets[i] }
            f = CGRect(x: base.x + x, y: base.y + pos, width: s.width, height: s.height)
        } else {
            var y: CGFloat = (rect.height - s.height) / 2
            if alignment.vertical == .top { y = 0 } else if alignment.vertical == .bottom { y = rect.height - s.height }
            if let g = guided { y = guidedStart + g.offsets[i] }
            f = CGRect(x: base.x + pos, y: base.y + y, width: s.width, height: s.height)
        }
        node.place(f)
        pos += s[axis] + (i < gaps.count ? gaps[i] : 0)
    }
    return nodes.indices.map { $0 < gaps.count ? gaps[$0] : 0 }
}

final class _StackNode: _Node {
    let axis: Axis, spacing: CGFloat, automatic: Bool, alignment: Alignment
    var steps: [CGFloat] = []                       // the space after each view, as placed (snapToPixels)
    var pinned: PinnedScrollableViews = []          // LazyVStack / LazyHStack (Lazy+Pinned.swift)
    var lazy = false
    init(path: String, axis: Axis, spacing: CGFloat?, alignment: Alignment, children: [_Node]) {
        self.axis = axis; self.alignment = alignment
        self.spacing = spacing ?? 8; automatic = spacing == nil
        super.init(path: path, children: children)
        rowAction = nil
    }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { _stackSize(children, axis: axis, spacing: spacing, automatic: automatic, p, alignment: alignment) }
    override func place(_ rect: CGRect) {
        frame = rect
        steps = _stackPlace(children, axis: axis, spacing: spacing, automatic: automatic, alignment: alignment, in: rect, relative: true)
    }
    override func mountChildren(_ g: _Graph, in view: UIView) {
        g.mountSiblings(_flatten(children), in: view)
        if !pinned.isEmpty { _registerPins(_sectionPins(children, pinned, axis: axis, host: view, g), from: view, horizontal: axis == .horizontal, g) }
    }
}

final class _ZStackNode: _Node {
    let alignment: Alignment
    init(path: String, alignment: Alignment, children: [_Node]) { self.alignment = alignment; super.init(path: path, children: children); rowAction = nil }
    override func sizeThatFits(_ p: _Proposal) -> CGSize {
        var s = CGSize.zero
        let nodes = _flatten(children)
        let sizes = nodes.map { $0.sizeThatFits(p) }
        for cs in sizes { s.width = max(s.width, cs.width); s.height = max(s.height, cs.height) }
        // alignment guides (CustomLayout.swift)
        if let g = _guidedAxis(nodes, sizes, horizontal: true, alignment.horizontal.id) { s.width = g.extent }
        if let g = _guidedAxis(nodes, sizes, horizontal: false, alignment.vertical.id) { s.height = g.extent }
        return s
    }
    override func place(_ rect: CGRect) {
        frame = rect
        let nodes = _flatten(children)
        let sizes = nodes.map { _sizeIn(rect.size, $0) }
        let hg = _guidedAxis(nodes, sizes, horizontal: true, alignment.horizontal.id), vg = _guidedAxis(nodes, sizes, horizontal: false, alignment.vertical.id)
        for (i, c) in nodes.enumerated() {
            var f = _align(sizes[i], in: CGRect(origin: .zero, size: rect.size), alignment)
            if let g = hg { f.origin.x = _align(CGSize(width: g.extent, height: 0), in: CGRect(origin: .zero, size: rect.size), alignment).minX + g.offsets[i] }
            if let g = vg { f.origin.y = _align(CGSize(width: 0, height: g.extent), in: CGRect(origin: .zero, size: rect.size), alignment).minY + g.offsets[i] }
            c.place(f)
        }
    }
    override func mountChildren(_ g: _Graph, in view: UIView) {
        g.mountSiblings(_flatten(children), in: view)
    }
}

/// A single view on a text baseline goes to the top (first) or the bottom (last); _guidedAxis lines up several.
func _align(_ s: CGSize, in r: CGRect, _ a: Alignment) -> CGRect {
    var x: CGFloat = r.minX + (r.width - s.width) / 2, y: CGFloat = r.minY + (r.height - s.height) / 2
    if a.horizontal == .leading { x = r.minX } else if a.horizontal == .trailing { x = r.maxX - s.width }
    if a.vertical == .top || a.vertical == .firstTextBaseline { y = r.minY } else if a.vertical == .bottom || a.vertical == .lastTextBaseline { y = r.maxY - s.height }
    return CGRect(x: x, y: y, width: s.width, height: s.height)
}

final class _SpacerNode: _Node {
    let minLength: CGFloat
    init(path: String, minLength: CGFloat?) { self.minLength = minLength ?? 8; super.init(path: path, children: []) }
    override var isSpacer: Bool { true }
    override func sizeThatFits(_ p: _Proposal) -> CGSize {
        // the enclosing stack proposes the space along its axis; take it (at least minLength)
        CGSize(width: max(minLength, min(p.width ?? minLength, 1e6)) , height: max(minLength, min(p.height ?? minLength, 1e6)))
    }
}

// MARK: - Single-child wrappers

class _WrapperNode: _Node {
    var child: _Node { children[0] }
    /// modifiers (overlay, background, ...) lay out like the content they wrap
    override var ignoresSafeArea: Bool { child.ignoresSafeArea }
    init(path: String, child: _Node) {
        super.init(path: path, children: [child])
        stackingOrder = child.stackingOrder        // modifiers stay in the same container
    }
}

final class _PaddingNode: _WrapperNode {
    let insets: EdgeInsets
    init(path: String, insets: EdgeInsets, child: _Node) { self.insets = insets; super.init(path: path, child: child) }
    override func textHeight(fitting height: CGFloat) -> CGFloat? { child.textHeight(fitting: height - insets.top - insets.bottom).map { $0 + insets.top + insets.bottom } }
    override func sizeThatFits(_ p: _Proposal) -> CGSize {
        let s = child.sizeThatFits(p.inset(insets))
        return CGSize(width: s.width + insets.leading + insets.trailing, height: s.height + insets.top + insets.bottom)
    }
    func childFrame(in size: CGSize) -> CGRect {
        CGRect(x: insets.leading, y: insets.top, width: max(0, size.width - insets.leading - insets.trailing), height: max(0, size.height - insets.top - insets.bottom))
    }
    override func place(_ rect: CGRect) {
        frame = rect
        child.place(childFrame(in: rect.size))
    }
}

final class _FrameNode: _WrapperNode {
    var width: CGFloat?, height: CGFloat?
    var minWidth: CGFloat?, maxWidth: CGFloat?, minHeight: CGFloat?, maxHeight: CGFloat?
    var idealWidth: CGFloat?, idealHeight: CGFloat?
    var alignment: Alignment = .center
    override func textHeight(fitting height: CGFloat) -> CGFloat? {
        guard self.height == nil else { return nil }
        // A flexible frame fills its proposal even when its text only uses part of the last line.
        let room = min(height, maxHeight ?? .infinity)
        return child.textHeight(fitting: room).map { max($0, minHeight ?? 0, maxHeight == nil ? 0 : room) }
    }
    var symbolColumn = false                        // a list label's icon column: a symbol beside a line of text
    override func sizeThatFits(_ p: _Proposal) -> CGSize {
        let p0 = p
        var p = p
        if p.width == nil { p.width = idealWidth }
        if p.height == nil { p.height = idealHeight }
        var proposal = p
        if let w = width { proposal.width = w } else if let pw = p.width { proposal.width = min(max(pw, minWidth ?? 0), maxWidth ?? .infinity) }
        if let h = height { proposal.height = h } else if let ph = p.height { proposal.height = min(max(ph, minHeight ?? 0), maxHeight ?? .infinity) }
        let cs = child.sizeThatFits(proposal)
        var w = width ?? cs.width, h = height ?? cs.height
        if width == nil {
            if let mn = minWidth, let mx = maxWidth, let pw = p.width { w = max(mn, min(pw, mx)) }      // both: whatever the content
            else if minWidth == nil, maxWidth == nil, let i = idealWidth, p0.width == nil { w = i }
            else if let mx = maxWidth, mx == .infinity, let pw = p.width { w = max(cs.width, pw) }
            else if let mx = maxWidth { w = min(max(cs.width, p.width.map { min($0, mx) } ?? cs.width), mx) }
            if let mn = minWidth { w = max(w, mn) }
        }
        if height == nil {
            if let mn = minHeight, let mx = maxHeight, let ph = p.height { h = max(mn, min(ph, mx)) }
            else if minHeight == nil, maxHeight == nil, let i = idealHeight, p0.height == nil { h = i }
            else if let mx = maxHeight, mx == .infinity, let ph = p.height { h = max(cs.height, ph) }
            else if let mx = maxHeight { h = min(max(cs.height, p.height.map { min($0, mx) } ?? cs.height), mx) }
            if let mn = minHeight { h = max(h, mn) }
        }
        return CGSize(width: w, height: h)
    }
    func childFrame(in size: CGSize) -> CGRect {
        // A frame constrains itself, not its contents: they keep their size and overflow it, aligned.
        // A list symbol column is an internal line box, not a user frame.
        var inner = _sizeIn(size, child)
        if symbolColumn { inner = CGSize(width: min(inner.width, size.width), height: min(inner.height, size.height)) }
        return _align(inner, in: CGRect(origin: .zero, size: size), alignment)
    }
    override func place(_ rect: CGRect) {
        frame = rect
        child.place(childFrame(in: rect.size))
    }
}

final class _BackgroundNode: _WrapperNode {
    let color: Color?, cornerRadius: CGFloat
    let background: _Node?
    /// of a background made of views, which keep their own size; nil: a style, which fills the view
    var alignment: Alignment?
    init(path: String, color: Color?, cornerRadius: CGFloat, background: _Node?, child: _Node) {
        self.color = color; self.cornerRadius = cornerRadius; self.background = background
        super.init(path: path, child: child)
    }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { child.sizeThatFits(p) }
    override func place(_ rect: CGRect) {
        frame = rect
        if let b = background, let a = alignment {
            b.place(_align(_sizeIn(rect.size, b), in: CGRect(origin: .zero, size: rect.size), a))
        } else { background?.place(CGRect(origin: .zero, size: rect.size)) }
        child.place(CGRect(origin: .zero, size: rect.size))
    }
    override func mountView(_ g: _Graph) -> UIView {
        let v = g.view(viewKey) { _PassthroughView() }
        v.backgroundColor = color?.uiColor
        v.layer.cornerRadius = cornerRadius
        v.clipsToBounds = cornerRadius > 0                         /* .cornerRadius clips its content, like SwiftUI */
        return v
    }
    override func mountChildren(_ g: _Graph, in view: UIView) {
        if let b = background { g.mount(b, in: view, order: 0) }
        g.mount(child, in: view, order: 1)
    }
}

/// Visual-only modifiers applied to the child's container view (opacity, hidden, tint).
final class _ViewPropsNode: _WrapperNode {
    var alpha: CGFloat = 1
    var hidden = false
    var disabled = false
    override func sizeThatFits(_ p: _Proposal) -> CGSize { child.sizeThatFits(p) }
    override func place(_ rect: CGRect) { frame = rect; child.place(CGRect(origin: .zero, size: rect.size)) }
    override func mountView(_ g: _Graph) -> UIView {
        let v = g.view(viewKey) { _PassthroughView() }
        v.alpha = hidden ? 0 : alpha
        v.isUserInteractionEnabled = !disabled && !hidden
        return v
    }
}

/// Takes no touches where it is clear (_takesTouch).
final class _SUIColorView: UIView {}
/// Fills the proposed space with a color.
final class _ColorNode: _Node {
    let color: Color
    init(path: String, color: Color) { self.color = color; super.init(path: path, children: []) }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { CGSize(width: p.width ?? 10, height: p.height ?? 10) }
    override func mountView(_ g: _Graph) -> UIView {
        let v = g.view(viewKey) { _SUIColorView() }
        v.backgroundColor = color.uiColor
        v.isUserInteractionEnabled = false
        return v
    }
}

@MainActor private let _dividerColor = UIColor { t in
    t.userInterfaceStyle == .dark ? UIColor(red: 84 / 255, green: 84 / 255, blue: 88 / 255, alpha: 0.6)
        : UIColor(red: 60 / 255, green: 60 / 255, blue: 67 / 255, alpha: 0.29)
}
final class _DividerNode: _Node {
    var vibrancy: [Double]?
    override func sizeThatFits(_ p: _Proposal) -> CGSize { CGSize(width: p.width ?? 10, height: 1 / max(1, UIScreen.main.scale)) }
    override func mountView(_ g: _Graph) -> UIView {
        let v = g.view(viewKey) { UIView() }
        // iOS 26 made UIKit's separator colour lighter, but not SwiftUI's dividers
        v.backgroundColor = _isimGlassLook ? _dividerColor : .separator
        _setVFX(v, vibrancy)
        return v
    }
}
