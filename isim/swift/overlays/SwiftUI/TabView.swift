// isim SwiftUI: TabView — the iOS tab bar (material background, SF Symbol icons, titles, badges) or the
// page style (swipe between pages, page dots). Tabs are chosen by .tag / Tab(value:) (or by position).
// Every tab stays mounted (hidden when not selected), so scroll positions and text fields keep their state.
// The bar follows the emulated iOS version (isim --os): iOS 17/18 the material bar (iPad iOS 18: a capsule at the
// top with titles); iOS 26+ a floating Liquid Glass capsule (search/prominent role tabs on their own glass circle;
// a selected search tab turns the bar into the other tabs' circle and its `.searchable` field; prominent: tinted).
import UIKit
import isim_host

public protocol TabViewStyle {}
public struct DefaultTabViewStyle: TabViewStyle { public init() {} }
public struct PageTabViewStyle: TabViewStyle {
    public struct IndexDisplayMode: Sendable { let show: Bool; public static let automatic = IndexDisplayMode(show: true), always = IndexDisplayMode(show: true), never = IndexDisplayMode(show: false) }
    let mode: IndexDisplayMode
    public init(indexDisplayMode: IndexDisplayMode = .automatic) { mode = indexDisplayMode }
}
@available(iOS 18.0, *)
public struct SidebarAdaptableTabViewStyle: TabViewStyle { public init() {} }
@available(iOS 18.0, *)
public struct TabBarOnlyTabViewStyle: TabViewStyle { public init() {} }
extension TabViewStyle where Self == DefaultTabViewStyle { public static var automatic: DefaultTabViewStyle { .init() } }
extension TabViewStyle where Self == PageTabViewStyle {
    public static var page: PageTabViewStyle { .init() }
    public static func page(indexDisplayMode: PageTabViewStyle.IndexDisplayMode) -> PageTabViewStyle { .init(indexDisplayMode: indexDisplayMode) }
}
@available(iOS 18.0, *)
extension TabViewStyle where Self == SidebarAdaptableTabViewStyle { public static var sidebarAdaptable: SidebarAdaptableTabViewStyle { .init() } }
@available(iOS 18.0, *)
extension TabViewStyle where Self == TabBarOnlyTabViewStyle { public static var tabBarOnly: TabBarOnlyTabViewStyle { .init() } }

enum _TabStyle { case bar, page(showDots: Bool) }
struct _TabStyleKey: EnvironmentKey { static var defaultValue: _TabStyle { .bar } }
extension EnvironmentValues { var _tabStyle: _TabStyle { get { self[_TabStyleKey.self] } set { self[_TabStyleKey.self] = newValue } } }

extension View {
    public func tabViewStyle<S: TabViewStyle>(_ style: S) -> some View {
        let k: _TabStyle = (style as? PageTabViewStyle).map { .page(showDots: $0.mode.show) } ?? .bar
        let sidebar = "\(S.self)" == "SidebarAdaptableTabViewStyle"
        return _env { $0._tabStyle = k; $0._tabSidebarAdaptable = sidebar }
    }
    public func tabItem<V: View>(@ViewBuilder _ label: () -> V) -> some View {
        let l = label()
        return _modify { ctx, c in
            let n = _resolve(c, ctx)
            n.tabItem = _resolve(l, _tabItemContext(ctx.child("tabItem")))
            return n
        }
    }
    public func badge(_ count: Int) -> some View {
        _modify { ctx, c in let n = _resolve(c, ctx); n.badge = count == 0 ? nil : "\(count)"; n.badgeProminence = ctx.environment._badgeProminence; return n }
    }
    @_disfavoredOverload public func badge<S: StringProtocol>(_ label: S?) -> some View {
        _modify { ctx, c in let n = _resolve(c, ctx); n.badge = label.map { String($0) }; n.badgeProminence = ctx.environment._badgeProminence; return n }
    }
    public func badge(_ label: Text?) -> some View {
        _modify { ctx, c in let n = _resolve(c, ctx); n.badge = label?.string; n.badgeProminence = ctx.environment._badgeProminence; return n }
    }
    // toolbar(_:for:), toolbarBackground: Navigation+More.swift
}
public struct ToolbarPlacement: Sendable {
    let id: Int
    public static let automatic = ToolbarPlacement(id: 0), navigationBar = ToolbarPlacement(id: 1), tabBar = ToolbarPlacement(id: 2), bottomBar = ToolbarPlacement(id: 3)
}

/// iOS 18 tabs: `Tab("Title", systemImage: "house", value: .home) { ... }`
@available(iOS 18.0, *)
public struct Tab<Value: Hashable, Content: View, Label: View>: View, _PrimitiveView {
    let value: Value?, content: Content, label: Label
    var _role = 0                                   // TabRole id (Glass.swift)
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        // (a search tab's `.searchable` puts its field in the iOS 26 tab bar: TabSearch below)
        let n = _resolve(content, ctx.child("c").with { $0._inSearchTab = _role == 1 })
        n.tabItem = _resolve(label, _tabItemContext(ctx.child("label")))
        n.tabRole = _role
        if let value { n.tag = AnyHashable(value) }
        return n
    }
}
@available(iOS 18.0, *)
extension Tab where Label == SwiftUI.Label<Text, Image> {
    public init(_ titleKey: LocalizedStringKey, systemImage: String, value: Value, @ViewBuilder content: () -> Content) {
        self.value = value; self.content = content(); label = SwiftUI.Label(titleKey, systemImage: systemImage)
    }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, systemImage: String, value: Value, @ViewBuilder content: () -> Content) {
        self.value = value; self.content = content(); label = SwiftUI.Label(title, systemImage: systemImage)
    }
}
@available(iOS 18.0, *)
extension Tab where Value == Never, Label == SwiftUI.Label<Text, Image> {
    public init(_ titleKey: LocalizedStringKey, systemImage: String, @ViewBuilder content: () -> Content) {
        value = nil; self.content = content(); label = SwiftUI.Label(titleKey, systemImage: systemImage)
    }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, systemImage: String, @ViewBuilder content: () -> Content) {
        value = nil; self.content = content(); label = SwiftUI.Label(title, systemImage: systemImage)
    }
}

public struct TabView<SelectionValue: Hashable, Content: View>: View, _PrimitiveView {
    let selection: Binding<SelectionValue>?, content: Content
    public init(selection: Binding<SelectionValue>?, @ViewBuilder content: () -> Content) { self.selection = selection; self.content = content() }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        let g = ctx.graph
        let style = ctx.environment._tabStyle
        // tab content sits above the tab bar: no bottom safe area inside
        let saved = g.safeArea
        if case .bar = style { g.safeArea.bottom = 0 }
        // iPhone iOS 26: a search tab's .searchable field goes in the tab bar (registered with this host)
        let hostKey = ctx.path + "#tabsearch"
        g.usedKeys.insert(hostKey)
        let host = (g.storage[hostKey] as? _TabSearchHost) ?? { let h = _TabSearchHost(); g.storage[hostKey] = h; return h }()
        host.config = nil
        host.activateOnSelection = ctx.environment._tabSearchActivate
        var children = _flatten([_resolve(content, ctx.child("tabs").with { $0._tabStyle = .bar; $0._tabSearchHost = _tabBarMode() == 1 ? host : nil })])
        g.safeArea = saved
        var items = children.map { c -> _TabItemInfo in
            var x: _Node? = c, item: _Node?, badge: String?, role = 0, section: String?, cid: String?, sid: String?, beh = 0
            var dbar = false, dside = false
            while let n = x {
                if item == nil { item = n.tabItem }; if badge == nil { badge = n.badge }; if role == 0 { role = n.tabRole }; if section == nil { section = n.tabSection }
                if cid == nil { cid = n.tabCustomID }; if sid == nil { sid = n.tabSectionID }; if beh == 0 { beh = n.tabBehavior }
                dbar = dbar || n.tabDefaultHidden.bar; dside = dside || n.tabDefaultHidden.sidebar
                x = n.children.count == 1 ? n.children[0] : nil
            }
            var info = _TabItemInfo(tag: _tagged(c), path: c.path, title: item.map { _collectText($0).joined(separator: " ") } ?? "", image: item.flatMap { _firstImage($0) }, badge: badge, role: role)
            info.section = section; info.customID = cid; info.sectionID = sid; info.behavior = beh
            info.hiddenBar = dbar; info.hiddenSidebar = dside
            return info
        }
        // tabViewCustomization: the order of each section's tabs, and the tabs a person hid
        let custom = ctx.environment._tabCustomization
        if #available(iOS 18.0, *), let c = (custom as? Binding<TabViewCustomization>)?.wrappedValue {
            var order = Array(children.indices), i = 0
            while i < items.count {
                var j = i
                while j < items.count && items[j].section == items[i].section { j += 1 }
                if let sid = items[i].sectionID, let to = c[sectionID: sid] {
                    let rank = { (k: Int) in items[k].customID.flatMap { to.firstIndex(of: $0) } ?? Int.max }
                    order.replaceSubrange(i..<j, with: (i..<j).sorted { rank($0) != rank($1) ? rank($0) < rank($1) : $0 < $1 })
                }
                i = j
            }
            children = order.map { children[$0] }; items = order.map { items[$0] }
            for k in items.indices {
                guard let id = items[k].customID else { continue }
                let t = c[tab: id]
                if t.sidebarVisibility != .automatic { items[k].hiddenSidebar = t.sidebarVisibility == .hidden }
                if t.tabBarVisibility != .automatic { items[k].hiddenBar = t.tabBarVisibility == .hidden }
            }
        }
        let tags = items.enumerated().map { i, item in item.tag ?? AnyHashable(i) }
        let key = ctx.path + "#tab"
        g.usedKeys.insert(key)
        let stored = (g.storage[key] as? _StateStorage<AnyHashable>) ?? { let s = _StateStorage<AnyHashable>(tags.first ?? AnyHashable(0)); g.storage[key] = s; return s }()
        let current = selection.map { AnyHashable($0.wrappedValue) } ?? stored.value
        let index = tags.firstIndex(of: current) ?? 0
        let sel = selection
        let select: (Int) -> Void = { [weak g] i in
            guard i >= 0, i < tags.count else { return }
            if let sel {
                if let v = tags[i].base as? SelectionValue { sel.wrappedValue = v }
                // Even a binding that ignores the write must settle the dragged pages at its actual selection.
                if case .page = style { g?.invalidate() }
            } else { stored.value = tags[i]; g?.invalidate() }
        }
        let node = _TabViewNode(path: ctx.path, tabs: children, items: items, selected: index, select: select, style: style,
                                tint: (ctx.environment._tint ?? .accentColor).uiColor)
        // the tab to go back to from the search tab (the last other tab selected)
        if index < items.count, items[index].role != 1 { host.lastRegular = index }
        node.searchHost = host
        node.enabled = ctx.environment.isEnabled
        node.reduceMotion = ctx.environment.accessibilityReduceMotion
        if #available(iOS 18.0, *), let b = custom as? Binding<TabViewCustomization> {
            node.setHidden = { id, hidden in
                var c = b.wrappedValue
                c[tab: id].sidebarVisibility = hidden ? .hidden : .visible
                c[tab: id].tabBarVisibility = hidden ? .hidden : .visible
                b.wrappedValue = c
            }
            node.setOrder = { sid, order in var c = b.wrappedValue; c[sectionID: sid] = order; b.wrappedValue = c }
        }
        node.safeTop = saved.top; node.safeBottom = saved.bottom
        if index < children.count { node.barHidden = _tabBarHidden(children[index]) }   // .toolbar(.hidden, for: .tabBar)
        if index < children.count, node.barHidden, case .bar = style {     // nothing stands between a stack in the tab and the home indicator
            var n: _Node? = children[index]
            while let x = n, !(x is _NavStackNode) { n = x.children.count == 1 ? x.children[0] : nil }
            (n as? _NavStackNode)?.safeBottom = saved.bottom
        }
        _tabExtras(node, ctx)                      // bottom accessory, minimizing, sidebar (TabView+More.swift)
        return node
    }
}
extension TabView where SelectionValue == Int {
    public init(@ViewBuilder content: () -> Content) { selection = nil; self.content = content() }
}

/// Match UIKit's isim_ui_glass_ink. Extended white marks bar ink for the glass compositor.
nonisolated var _barInk: UIColor {
    UIColor { traits in
        let dark = traits.userInterfaceStyle == .dark
        return UIColor(white: dark ? 2 : -1, alpha: dark ? 0.973 : 0.935)
    }
}
/// The iPhone tab bar shows the filled variants of symbols (from iOS 26's look on here).
@MainActor func _tabItemContext(_ c: _Context) -> _Context { _tabBarMode() == 1 ? c.with { $0.symbolVariants = .fill } : c }
struct _TabItemInfo {
    let tag: AnyHashable?, path: String
    let title: String, image: UIImage?, badge: String?; var role = 0; var section: String? = nil
    /// tab customization: identifiers, behavior (0 automatic, 1 disabled, 2 reorderable), hidden where
    var customID: String? = nil, sectionID: String? = nil, behavior = 0
    var hiddenBar = false, hiddenSidebar = false
}
/// 0 bottom material bar, 1 floating glass capsule (iPhone, iOS 26+), 2 top capsule (iPad, iOS 18), 3 top glass (iPad, iOS 26+)
@MainActor func _tabBarMode() -> Int {
    let os = _isimDesignMajor
    if _isimPad && os >= 18 { return os >= 26 ? 3 : 2 }
    return os >= 26 ? 1 : 0
}

final class _TabViewNode: _Node {
    let tabs: [_Node], items: [_TabItemInfo], selected: Int, select: (Int) -> Void, style: _TabStyle, tint: UIColor
    var safeTop: CGFloat = 0, safeBottom: CGFloat = 0
    var barHidden = false, enabled = true, reduceMotion = false
    // Page order follows the layout direction. Finger translation stays in screen coordinates.
    var pageStep: Int { isRTL ? -1 : 1 }
    // TabView+More.swift: iOS 26 bottom accessory and minimizing, iPad sidebar (sidebarAdaptable)
    var accessory: _Node?
    var minimized = false, minimizeBehavior = 0
    var setMinimized: ((Bool) -> Void)?
    var sidebarAdaptable = false, sidebarShown = false
    var toggleSidebar: (() -> Void)?
    var sidebarWidth: CGFloat { sidebarAdaptable && sidebarShown && _tabBarMode() >= 2 ? 280 : 0 }
    var searchHost: _TabSearchHost?
    /// the iPad sidebar's Edit mode changes the tab view customization (nil without tabViewCustomization):
    /// hide or show a tab (by customization ID), set a section's tab order
    var setHidden: ((String, Bool) -> Void)?
    var setOrder: ((String, [String]) -> Void)?
    init(path: String, tabs: [_Node], items: [_TabItemInfo], selected: Int, select: @escaping (Int) -> Void, style: _TabStyle, tint: UIColor) {
        self.tabs = tabs; self.items = items; self.selected = selected; self.select = select; self.style = style; self.tint = tint
        super.init(path: path, children: tabs)
    }
    override var ignoresSafeArea: Bool { if case .bar = style { return true }; return false }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { CGSize(width: p.width ?? 320, height: p.height ?? 480) }
    var barHeight: CGFloat {
        if barHidden || _tabBarMode() >= 2 { return 0 }
        return _tabBarMode() == 1 ? max(70, 49 + safeBottom) : 49 + safeBottom
    }
    override func place(_ rect: CGRect) {
        frame = rect
        var area: CGRect
        if case .bar = style { area = CGRect(x: 0, y: 0, width: rect.width, height: rect.height - barHeight) }
        else { area = CGRect(origin: .zero, size: rect.size) }
        if sidebarWidth > 0 { area.origin.x = sidebarWidth; area.size.width -= sidebarWidth }
        for t in tabs {
            var r = area
            if case .bar = style, !t.ignoresSafeArea { r = CGRect(x: area.minX, y: safeTop, width: area.width, height: area.height - safeTop) }
            _inContainer(r.size) {                    // the tab's content area: containerRelativeFrame's container
                if t.ignoresSafeArea { t.place(r) }
                else {
                    let s = t.sizeThatFits(_Proposal(width: r.width, height: r.height))
                    t.place(CGRect(x: r.minX + (r.width - min(s.width, r.width)) / 2, y: r.minY + (r.height - min(s.height, r.height)) / 2,
                                   width: min(s.width, r.width), height: min(s.height, r.height)))
                }
            }
        }
    }
    override func mountView(_ g: _Graph) -> UIView {
        let v = g.view(viewKey) { _SUIPager(frame: .zero) }
        v.clipsToBounds = true
        v.node = self
        return v
    }
    override func mountChildren(_ g: _Graph, in view: UIView) {
        let isPage: Bool = { if case .page = style { return true }; return false }()
        for (i, t) in tabs.enumerated() {
            let container = g.view(path + "|tab\(i)") { _PassthroughView() }
            if container.superview !== view { view.addSubview(container) }
            // The swipe moves the page containers. Lay out their contents in local coordinates.
            let x = isPage ? CGFloat((i - selected) * pageStep) * view.bounds.width : 0
            container.frame = view.bounds.offsetBy(dx: x, dy: 0)
            container.isHidden = !isPage && i != selected
            g.mount(t, in: container, order: 0)
        }
        (view as? _SUIPager)?.selectedContainer = g.views[path + "|tab\(selected)"]
        if case .page(let dots) = style {
            let pc = g.view(path + "|dots") { UIPageControl() }
            if pc.superview !== view { view.addSubview(pc) } else { view.bringSubviewToFront(pc) }
            pc._setDirection(rtl: isRTL)
            pc.numberOfPages = tabs.count; pc.currentPage = selected
            pc.isHidden = !dots || tabs.count < 2
            pc.currentPageIndicatorTintColor = .label; pc.pageIndicatorTintColor = .tertiaryLabel
            let s = pc.sizeThatFits(.zero)
            pc.frame = CGRect(x: (view.bounds.width - s.width) / 2, y: view.bounds.height - safeBottom - s.height - 8, width: s.width, height: s.height)
            pc.isUserInteractionEnabled = false
        } else {
            let bar = g.view(path + "|bar") { _SUITabBar(frame: .zero) }
            if bar.superview !== view { view.addSubview(bar) } else { view.bringSubviewToFront(bar) }
            if _tabBarMode() >= 2 {                // iPad iOS 18+: a capsule centered at the top
                let n = CGFloat(max(1, min(items.count, 5))), w = min(view.bounds.width - 240, 8 + n * 112)
                bar.frame = CGRect(x: ((view.bounds.width - w) / 2).rounded(), y: safeTop + 3, width: w, height: 44)
            } else {
                bar.frame = CGRect(x: 0, y: view.bounds.height - barHeight, width: view.bounds.width, height: barHeight)
            }
            bar.minimized = minimized && _tabBarMode() == 1
            bar.hasAccessory = accessory != nil
            let sm = setMinimized; bar.expand = { sm?(false) }
            // iOS 26 search tab selected: the other tabs collapse into a circle, the search field fills the bar
            bar.search = selected < items.count && items[selected].role == 1 && _tabBarMode() == 1 ? searchHost : nil
            // tabs a person hid stay out of the tab bar (unless selected)
            let shown = items.indices.filter { !items[$0].hiddenBar || $0 == selected }
            let sel = select
            bar.update(items: shown.map { items[$0] }, selected: shown.firstIndex(of: selected) ?? 0, tint: tint, select: { sel(shown[$0]) })
            // Tab fields have queued their @FocusState requests. Give them a direct
            // keyboard handoff before dismissing an otherwise orphaned search field.
            if !bar.searchShown, bar.searchField.isFirstResponder {
                g.postRender.append { [weak bar] in
                    guard let bar, !bar.searchShown, bar.searchField.isFirstResponder else { return }
                    _ = bar.searchField.resignFirstResponder()
                }
            }
            for button in bar.buttons where button.isEnabled != enabled {
                if !enabled && button.isTracking { button.touchesCancelled([], with: nil) }
                button.isEnabled = enabled
            }
            for item in bar.items ?? [] where item.isEnabled != enabled { item.isEnabled = enabled }
            bar.isHidden = barHidden || sidebarWidth > 0
            _mountTabExtras(self, g, view, bar)
        }
    }
}

/// The page-style container: horizontal swipes move between pages.
final class _SUIPager: UIView {
    var node: _TabViewNode?
    var pan: UIPanGestureRecognizer?
    weak var selectedContainer: UIView?
    private var scrollObserver: NSObjectProtocol?
    private var lastScroll: [ObjectIdentifier: CGFloat] = [:]
    override init(frame: CGRect) {
        super.init(frame: frame)
        // tabBarMinimizeBehavior (iOS 26): scrolling in the selected tab minimizes / expands the bar
        scrollObserver = NotificationCenter.default.addObserver(forName: NSNotification.Name("_IsimScrollViewDidScroll"), object: nil, queue: nil, using: { [weak self] (n: NSNotification) in
            MainActor.assumeIsolated {
                guard let self, let sv = n.object as? UIScrollView, let c = self.selectedContainer, sv.isDescendant(of: c), let node = self.node else { return }
                let id = ObjectIdentifier(sv), y = sv.contentOffset.y, dy = y - (self.lastScroll[id] ?? y)
                self.lastScroll[id] = y
                // the user's scrolling (a drag) minimizes or expands; momentum after an explicit expand does not
                guard node.minimizeBehavior == 2 || node.minimizeBehavior == 3, abs(dy) > 0.5, sv.isDragging || sv.isTracking else { return }
                let want = (node.minimizeBehavior == 2) == (dy > 0) && sv._scrolledY > 10
                if want != node.minimized { node.setMinimized?(want) }
            }
        })
    }
    deinit { if let o = scrollObserver { NotificationCenter.default.removeObserver(o) } }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    override func didMoveToWindow() {
        super.didMoveToWindow()
        if pan == nil { let p = UIPanGestureRecognizer(target: self, action: #selector(panned(_:))); addGestureRecognizer(p); pan = p }
    }
    override func hitTest(_ point: CGPoint, with event: UIEvent?) -> UIView? {
        let v = super.hitTest(point, with: event)
        if v === self, let n = node, case .page = n.style { return self }        // pages take swipes
        return v === self ? nil : v
    }
    /// only the page style pages: a tab-bar TabView's pan must not take drags from its content (list row swipes)
    override func gestureRecognizerShouldBegin(_ g: UIGestureRecognizer) -> Bool {
        guard g === pan, let pan else { return super.gestureRecognizerShouldBegin(g) }
        guard let node, node.enabled, case .page = node.style, node.tabs.count > 1 else { return false }
        let d = pan.translation(in: self)
        return abs(d.x) > abs(d.y)
    }
    @objc func panned(_ g: UIPanGestureRecognizer) {
        guard let n = node, case .page = n.style else { return }
        let dx = g.translation(in: self).x
        let step = n.pageStep
        let pages = subviews.filter { !($0 is UIPageControl) }
        switch g.state {
        case .changed:
            UIView.performWithoutAnimation {
                for (i, p) in pages.enumerated() { p.frame.origin.x = CGFloat((i - n.selected) * step) * bounds.width + dx }
            }
        case .ended, .cancelled:
            var target = n.selected
            if g.state == .ended, n.enabled, !isHidden, window != nil {
                // A flick uses the release direction, even when the drag reversed.
                let vx = g.velocity(in: self).x
                if abs(vx) > 500 { target += vx < 0 ? step : -step }
                else if abs(dx) > bounds.width / 4 { target += dx < 0 ? step : -step }
            }
            if target != n.selected, n.tabs.indices.contains(target) {
                withAnimation(n.reduceMotion ? nil : .spring(response: 0.4, dampingFraction: 0.9)) { n.select(target) }
            } else {
                // No state change. Settle the views without leaving an animation for the next render.
                let restore = {
                    for (i, p) in pages.enumerated() { p.frame.origin.x = CGFloat((i - n.selected) * step) * self.bounds.width }
                }
                if n.reduceMotion { UIView.performWithoutAnimation(restore) }
                else { UIView.animate(withDuration: 0.3, animations: restore) }
            }
        default: break
        }
    }
}
/// The iOS tab bar: material background, hairline, icon + title items, badges.
final class _SUITabBar: UITabBar {
    @objc var _isim_hostsBarContent: Bool { true }
    let backdrop = UIVisualEffectView(effect: UIBlurEffect(style: .systemChromeMaterial))
    let hairline = UIView()
    let glass = _SUIGlassView(frame: .zero), roleGlass = _SUIGlassView(frame: .zero)
    var buttons: [_SUITabButton] = []
    /// iOS 26 minimized bar (tabBarMinimizeBehavior): only the selected tab, on a glass circle at the leading edge
    var minimized = false, hasAccessory = false
    /// iOS 26 search tab selected: its search field (and the tab to go back to)
    var search: _TabSearchHost?
    let searchField = _SUITabSearchField(frame: .zero)
    /// the search field showed at the last layout (to focus it when the search tab becomes selected)
    var searchShown = false
    var keyboardLift: CGFloat = 0
    private var keyboardObserver: NSObjectProtocol?
    var expand: (() -> Void)?
    /// iPhone, iOS 26: the tabs a drag from the selected one can choose (all but the role tab; none while minimized or
    /// searching), the selected one if it is among them, and the finger of such a drag (nil: no drag, or off the bar)
    private var slideTabs: [_SUITabButton] = [], onTab: _SUITabButton?
    private var scrub: UIPanGestureRecognizer?
    private var scrubOrigin: AnyHashable?
    private var sliding = false, slideX: CGFloat?
    /// never in a window: its frame and alpha animate the held selection's lens and lift
    private let lens = UIView()
    private let lensPill = _SUITabLensView(pill: true), lensGlass = _SUITabLensView(pill: false)
    override init(frame: CGRect) {
        super.init(frame: frame)
        addSubview(backdrop)
        hairline.backgroundColor = .separator
        addSubview(hairline)
        addSubview(glass); addSubview(roleGlass); addSubview(searchField)
        lens.isHidden = true
        for v in [lensPill, lensGlass] { v.lens = lens; addSubview(v) }
        if _tabBarMode() == 1 {
            let p = UIPanGestureRecognizer(target: self, action: #selector(scrubbed(_:)))
            p.maximumNumberOfTouches = 1
            addGestureRecognizer(p); scrub = p
        }
        accessibilityIdentifier = "isim-tabbar"
        // the search field rides above the keyboard
        keyboardObserver = NotificationCenter.default.addObserver(forName: UIResponder.keyboardWillChangeFrameNotification, object: nil, queue: nil) { [weak self] n in
            let end = (n.userInfo?[UIResponder.keyboardFrameEndUserInfoKey] as? NSValue)?.cgRectValue ?? .zero
            MainActor.assumeIsolated {
                guard let self, let w = self.window else { return }
                let screen = UIScreen.main.bounds.height
                let height = end.isEmpty || end.minY >= screen ? 0 : screen - end.minY
                let bottomInset = w.safeAreaInsets.bottom
                self.keyboardLift = height > 0 && self.searchField.isFirstResponder ? height - bottomInset + 8 : 0
                self.transform = self.placement(lift: self.lens.isHidden ? 0 : self.lens.alpha)
            }
        }
    }
    deinit { if let o = keyboardObserver { NotificationCenter.default.removeObserver(o) } }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    func update(items: [_TabItemInfo], selected: Int, tint: UIColor, select: @escaping (Int) -> Void) {
        let mode = _tabBarMode()
        slideTabs = []; onTab = nil
        lensPill.frame = bounds; lensGlass.frame = bounds
        defer { updateLens() }
        backdrop.frame = bounds
        hairline.frame = CGRect(x: 0, y: 0, width: bounds.width, height: 0.5)
        backdrop.isHidden = mode != 0 && mode != 2; hairline.isHidden = mode != 0
        if mode == 2 { backdrop.effect = UIBlurEffect(style: .systemThickMaterial); backdrop.layer.cornerRadius = bounds.height / 2; backdrop.clipsToBounds = true }
        while buttons.count < items.count { let b = _SUITabButton(frame: .zero); addSubview(b); buttons.append(b) }
        while buttons.count > items.count {
            let button = buttons.removeLast()
            button.pill.removeFromSuperview()      // The floating bar hosts this below the buttons.
            button.removeFromSuperview()
        }
        // Keep UIKit's item model current as SwiftUI reuses, hides and reorders the buttons.
        // Use the real item for selection. A tab's appearance can change without a new identity.
        let old = self.items ?? []
        let model = items.enumerated().map { i, tab -> UITabBarItem in
            let item: UITabBarItem
            if i < old.count && buttons[i].tabID == (tab.tag ?? AnyHashable(tab.path)) {
                item = old[i]
                if item.title != tab.title { item.title = tab.title }
                if item.image != tab.image { item.image = tab.image }
            } else {
                item = UITabBarItem(title: tab.title, image: tab.image, tag: (tab.tag?.base as? Int) ?? i)
            }
            if item.badgeValue != tab.badge { item.badgeValue = tab.badge }
            return item
        }
        if old != model { self.items = model }
        let current = model.indices.contains(selected) ? model[selected] : nil
        if selectedItem !== current { selectedItem = current }
        // iOS 26+: search / prominent role tabs sit apart at the trailing end on their own glass circle
        let roleIndex = mode == 1 ? items.lastIndex(where: { $0.role != 0 }) : nil
        var area = bounds
        if mode == 1 { let inset: CGFloat = bounds.width > 600 ? (bounds.width - 560) / 2 : 21; area = CGRect(x: inset, y: 0, width: bounds.width - 2 * inset, height: 62) }
        let compact = mode == 1 && !minimized && !hasAccessory && roleIndex == nil && (1...3).contains(items.count)
        if compact {
            // With up to three tabs: a 94 pt pill, 86 pt between centres and 4 pt of glass
            // at each end. Wider titles keep 24 pt to the outer edge. Accessories use the full width.
            let ideal = items.reduce(CGFloat(16)) { $0 + max(86, Self.width($1.title) + 32) }
            let width = min(area.width, ideal)
            let scale = max(1, traitCollection.displayScale)
            let left = ((bounds.midX - width / 2) * scale).rounded() / scale
            area = CGRect(x: left, y: area.minY, width: width, height: area.height)
        }
        if let _ = roleIndex { area.size.width -= 62 + 8 }
        let full = area
        if minimized { area.size.width = 62 }
        glass.isHidden = mode != 1 && mode != 3; roleGlass.isHidden = roleIndex == nil
        glass.frame = area; glass.radius = area.height / 2
        if let _ = roleIndex { roleGlass.frame = CGRect(x: full.maxX + 8, y: area.minY, width: 62, height: 62); roleGlass.radius = 31 }
        // TabRole.prominent: its glass circle is tinted (the icon white), like a prominent glass button
        let prominent = roleIndex.map { items[$0].role == 2 } ?? false
        roleGlass.glassTint = prominent ? tint : nil
        let wasShown = searchShown
        searchShown = false
        if let host = search, let ri = roleIndex, items[ri].role == 1 {
            searchShown = true
            if host.activateOnSelection, !wasShown {
                DispatchQueue.main.async { [weak self] in
                    guard let self, self.searchShown else { return }
                    _ = self.searchField.becomeFirstResponder()
                }
            }
            // search tab selected: the tab to go back to on a glass circle, then the search field across the bar
            let back = host.lastRegular < items.count && host.lastRegular != ri ? host.lastRegular : (items.indices.first { $0 != ri } ?? 0)
            let side = full.minX + 7, high: CGFloat = 48
            let circle = CGRect(x: side, y: area.minY + 7, width: high, height: high)
            glass.frame = circle; glass.radius = high / 2
            roleGlass.isHidden = true
            searchField.isHidden = false
            let start = circle.maxX + 12
            searchField.frame = CGRect(x: start, y: circle.minY, width: max(0, bounds.maxX - side - start), height: high)
            searchField.configure(host.config, tint: tint)
            for (i, it) in items.enumerated() {
                let b = buttons[i]
                b.mode = mode
                b.isHidden = i != back
                b.compact = true
                if i == back { b.frame = circle }
                bringSubviewToFront(b)
                b.configure(it, selected: false, tint: tint)
                b.action = { select(back) }
                b.accessibilityIdentifier = "tab-" + (it.title.isEmpty ? "\(i)" : it.title)
            }
            bringSubviewToFront(searchField)
            return
        }
        searchField.isHidden = true
        // A handoff between inputs of equal height sends no keyboard frame change.
        if keyboardLift != 0 {
            keyboardLift = 0
            transform = placement(lift: 0)
        }
        // the selected tab's pill reaches past its button, so the outer ones start further in
        let regular = items.indices.filter { $0 != roleIndex }
        var overhang: CGFloat = 0
        if mode == 1, !minimized, regular.count > 1 {
            let scale = max(1, traitCollection.displayScale)
            overhang = compact ? 4 : (Self.overhang(area.width - 8, regular.map { items[$0].title }) * scale).rounded() / scale
        }
        let inner = mode == 0 ? area : area.insetBy(dx: 4 + overhang, dy: 4)
        let count = minimized ? 1 : CGFloat(max(1, regular.count))
        let w = inner.width / count
        let widths = mode == 1 && !minimized && regular.count > 1 ? _SUITabBar.fit(regular.map { items[$0].title }, in: inner.width) : []
        var slot = 0, x = inner.minX
        for (i, it) in items.enumerated() {
            let b = buttons[i]
            b.mode = mode
            b.isHidden = minimized && i != selected && i != roleIndex
            b.compact = minimized && i == selected
            if i == roleIndex { b.frame = roleGlass.frame.insetBy(dx: 4, dy: 4) }
            else if minimized { if i == selected { b.frame = inner } }
            else if mode == 0 { b.frame = CGRect(x: CGFloat(slot) * w, y: 0, width: w, height: 49); slot += 1 }
            else {
                let bw = widths.isEmpty ? w : widths[slot]
                b.frame = CGRect(x: x, y: inner.minY, width: bw, height: inner.height); slot += 1; x += bw
            }
            b.pillBleed = widths.isEmpty || i == roleIndex ? 0 : overhang
            bringSubviewToFront(b)
            b.configure(it, selected: i == selected, tint: tint, prominent: i == roleIndex && prominent)
            b.action = minimized && i == selected && expand != nil ? { [weak self] in self?.expand?() } : { select(i) }   // a minimized bar expands
            b.accessibilityIdentifier = "tab-" + (it.title.isEmpty ? "\(i)" : it.title)
        }
        // the pills go under every icon and title
        for b in buttons.reversed() where b.pillBleed > 0 { insertSubview(b.pill, aboveSubview: glass) }
        guard mode == 1, !minimized else { return }
        slideTabs = regular.map { buttons[$0] }
        onTab = regular.contains(selected) ? buttons[selected] : nil
        insertSubview(lensPill, aboveSubview: glass); bringSubviewToFront(lensGlass)
    }
    /// Tabs of equal width, except that a title that needs more gets it, and the others share the rest equally; without
    /// room for all, short titles only keep what they need (like UITabBar).
    static func fit(_ titles: [String], in width: CGFloat) -> [CGFloat] {
        let w = width / CGFloat(titles.count)
        guard w > 44 else { return titles.map { _ in w } }
        let want = titles.map { max(44, Self.width($0) + (_isimGlassLook ? 64 / 3 : 24)) }.map { $0 - w < 0.5 ? min($0, w) : $0 }     // (so little is not made up for)
        let slack = want.reduce(0) { $0 + max(0, w - $1) }, needed = want.reduce(0) { $0 + max(0, $1 - w) }
        guard slack > 0, needed > 0 else { return titles.map { _ in w } }
        if needed <= slack {
            var share = w
            while true {
                let long = want.filter { $0 > share }, next = (width - long.reduce(0, +)) / CGFloat(max(1, want.count - long.count))
                if next >= share - 0.001 { return want.map { max($0, share) } }
                share = next
            }
        }
        return want.map { $0 < w ? $0 : w + slack / needed * ($0 - w) }
    }
    /// The slide tab under a point of the glass, its round ends included (like UITabBar).
    private func contains(_ p: CGPoint, in c: CGRect) -> Bool {
        let r = c.height / 2, x = max(c.minX + r, min(p.x, c.maxX - r))
        return hypot(x - p.x, c.midY - p.y) <= r
    }
    private func slideTab(at p: CGPoint) -> _SUITabButton? {
        guard !isHidden, contains(p, in: glass.frame) else { return nil }
        return slideTabs.first { p.x < $0.frame.maxX } ?? slideTabs.last
    }
    override func gestureRecognizerShouldBegin(_ g: UIGestureRecognizer) -> Bool {
        guard g === scrub, let d = scrub?.translation(in: self) else { return super.gestureRecognizerShouldBegin(g) }
        // The lift scales the bar after touch-down. Use the actual hit, before the pan cancels the button.
        guard !isHidden, let on = onTab, on.isEnabled, on.isTracking else { return false }
        return abs(d.x) > abs(d.y)
    }
    /// A horizontal drag from the selected tab previews the tab under the finger; only lifting it there selects.
    @objc func scrubbed(_ g: UIPanGestureRecognizer) {
        // Buttons are reused by position. A replacement at the same index cannot finish this drag.
        if g.state == .began { scrubOrigin = onTab?.tabID }
        guard let origin = scrubOrigin, let onTab, onTab.isEnabled, !onTab.isHidden,
              onTab.tabID == origin, !isHidden, window != nil else {
            scrubOrigin = nil; slideX = nil; sliding = false
            updateLens()
            return
        }
        let p = g.location(in: self), tab = slideTab(at: p)
        let follows = slideX != nil && tab != nil                // already under the finger: stay there
        sliding = g.state == .began || g.state == .changed
        slideX = sliding && tab != nil ? p.x : nil
        if !sliding { scrubOrigin = nil }
        if g.state == .ended, let tab, tab !== onTab { tab.fire() }
        updateLens(animated: !(sliding && follows))
    }
    /// The bar's transform: above the keyboard while searching; around a held tab it grows a little (a role tab's circle
    /// beside it leaves no room for that).
    private func placement(lift: CGFloat) -> CGAffineTransform {
        let k = roleGlass.isHidden ? 1 + 0.04 * lift : 1
        return CGAffineTransform(a: k, b: 0, c: 0, d: k, tx: 0, ty: (1 - k) * (glass.frame.midY - bounds.height / 2) - keyboardLift)
    }
    /// The width of a selected tab's title.
    static func width(_ title: String) -> CGFloat {
        let l = UILabel()
        l.font = .systemFont(ofSize: 10, weight: _isimGlassLook ? .semibold : .medium); l.text = title
        return l.sizeThatFits(CGSize(width: 1000, height: 20)).width
    }
    /// How far the pill reaches past its tab (UITabBar's tab_overhang explains it).
    static func overhang(_ width: CGFloat, _ titles: [String]) -> CGFloat {
        let n = CGFloat(titles.count)
        if n < 4 { return max(1, min(10, (width - n * (width - 41.1) / (n - 1 / 3)) / 2)) }
        let title = max(68 / 3, titles.map(Self.width).max()!)
        let pill = max((2 * width - (n - 1) * (title + 26.75)) / (n + 1), title + 124 / 3)
        return max(1, min(10, (n * pill - width) / (n - 1) / 2))
    }
    /// While a finger holds the selected tab, its pill lifts into a clear lens above the labels that follows the finger
    /// along the tabs. Off the bar, where lifting it selects nothing, and when let go it returns to the selected tab.
    /// Reduce Motion keeps the flat pill, on the tab under the finger. (UITabBar's -_isim_updateLens: does the same.)
    func updateLens(animated: Bool = true) {
        // The pan cancels the highlight just before scrubbed(_:). Don't start a spring back in between.
        if scrub?.state == .began && !sliding { return }
        let on = onTab, lift = on != nil && (sliding || on!.isHighlighted) && !UIAccessibility.isReduceMotionEnabled
        for b in buttons { b.lifted = lift && b === on }
        guard let on, let first = slideTabs.first, let last = slideTabs.last else {
            lens.isHidden = true
            transform = placement(lift: 0)
            return
        }
        if !lift, lens.isHidden {
            on.pill.isHidden = false
            if on.pillBleed > 0 {
                let under = slideX.flatMap { x in slideTabs.first { x < $0.frame.maxX } ?? last } ?? on
                on.pill.frame = under.frame.insetBy(dx: -under.pillBleed, dy: 0)
            }
            return
        }
        var f = on.frame.insetBy(dx: -on.pillBleed, dy: 0)
        if lens.isHidden { UIView.performWithoutAnimation { lens.frame = f; lens.alpha = 0; lens.isHidden = false } }
        lensPill.fill = on.pill.fill
        on.pill.isHidden = true                                    // lensPill draws it while it lifts or settles
        if lift, let x = slideX { f.origin.x = max(first.frame.midX, min(x, last.frame.midX)) - f.width / 2 }
        if lift { f = f.insetBy(dx: -8, dy: -8) }
        let a: CGFloat = lift ? 1 : 0, t = placement(lift: a)
        if lens.frame == f, lens.alpha == a, transform == t { return }      // there, or on its way
        let move = { self.lens.frame = f; self.lens.alpha = a; self.transform = t }
        if !animated { UIView.performWithoutAnimation(move); return }
        UIView.animate(withDuration: 0.3, delay: 0, usingSpringWithDamping: 0.85, initialSpringVelocity: 0, options: [], animations: move) { [weak self] done in
            guard done, let self, self.lens.alpha == 0, !self.lens.isHidden else { return }
            self.lens.isHidden = true
            self.updateLens()
        }
    }
    /// Use the same boundaries for taps and slides, including the margins inside the glass.
    override func hitTest(_ point: CGPoint, with event: UIEvent?) -> UIView? {
        let v = super.hitTest(point, with: event)
        guard _tabBarMode() == 1, v === self || v is _SUITabButton else { return v }
        if !roleGlass.isHidden, contains(point, in: roleGlass.frame) {
            return buttons.first { !$0.isHidden && roleGlass.frame.contains($0.center) } ?? v
        }
        guard contains(point, in: glass.frame) else { return nil }
        if v !== self { return v }
        if let tab = slideTab(at: point) { return tab }
        // Only one button remains when minimized or showing the search field.
        return buttons.first { !$0.isHidden && glass.frame.contains($0.center) } ?? v
    }
}
/// Draws the held selection of the iOS 26 tab bar where the bar's `lens` is this frame: its pill under the icons and
/// titles, which fades as it lifts, or the clear lens over them.
final class _SUITabLensView: UIView {
    let pill: Bool
    weak var lens: UIView?
    var fill: UIColor?
    init(pill: Bool) {
        self.pill = pill
        super.init(frame: .zero)
        backgroundColor = .clear; isUserInteractionEnabled = false
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    override func draw(_ rect: CGRect) {
        guard let lens, !lens.isHidden else { return }
        var lift: CGFloat = 0
        let r = lens._isim_presentedFrame(&lift, radius: nil)
        lift = max(0, min(1, lift))
        let q = [Double(r.minX), Double(r.minY), Double(r.width), Double(r.height), Double(r.height / 2)]
        if pill {
            guard lift < 1 else { return }
            _SUITabPill.draw(fill, traitCollection, q, 1 - lift)
        } else if lift > 0 {                                       // flags: 2 clear, 16 a lens (its lift for the spacing)
            isim_gfx_glass_shapes(1, q, nil, nil, Double(lift), 2 | 16 | (traitCollection.userInterfaceStyle == .dark ? 1 : 0))
        }
    }
}
/// The selected tab's pill: on glass without a fill it is of the glass (isim_gfx_glass_shapes, flag 32).
final class _SUITabPill: UIView {
    var fill: UIColor? { didSet { if fill != oldValue { setNeedsDisplay() } } }
    var radius: CGFloat = 0 { didSet { if radius != oldValue { setNeedsDisplay() } } }
    override func draw(_ rect: CGRect) {
        _SUITabPill.draw(fill, traitCollection, [0, 0, Double(bounds.width), Double(bounds.height), Double(radius)], 1)
    }
    static func draw(_ fill: UIColor?, _ traits: UITraitCollection, _ q: [Double], _ part: CGFloat) {
        guard let fill else {
            isim_gfx_glass_shapes(1, q, nil, nil, Double(part), traits.userInterfaceStyle == .dark ? 33 : 32)
            return
        }
        var c: (CGFloat, CGFloat, CGFloat, CGFloat) = (0, 0, 0, 0)
        fill.resolvedColor(with: traits).getRed(&c.0, green: &c.1, blue: &c.2, alpha: &c.3)
        isim_gfx_fill_rounded(q[0], q[1], q[2], q[3], q[4], [Double(c.0), Double(c.1), Double(c.2), Double(c.3 * part)])
    }
}
final class _SUITabButton: UIControl {
    let icon = UIImageView(), title = UILabel(), badge = UILabel()
    let pill = _SUITabPill()
    var mode = 0
    var compact = false
    var tabID: AnyHashable?
    /// held under the bar's lens, which shows the press instead of dimming
    var lifted = false
    /// how far the selection pill reaches past the button on each side (drawn in the bar, under all the tabs)
    var pillBleed: CGFloat = 0
    var action: (() -> Void)?
    override init(frame: CGRect) {
        super.init(frame: frame)
        icon.contentMode = .scaleAspectFit
        title.font = .systemFont(ofSize: 10, weight: .medium); title.textAlignment = .center
        badge.textColor = .white; badge.textAlignment = .center
        badge.backgroundColor = .systemRed; badge.clipsToBounds = true
        pill.backgroundColor = .clear
        for v in [pill, icon, title, badge] as [UIView] { v.isUserInteractionEnabled = false; addSubview(v) }
        addTarget(self, action: #selector(fire), for: .touchUpInside)
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    @objc func fire() {
        // Both a tap and a slide can outlive the button that received the press.
        guard isEnabled, !isHidden, window != nil, let bar = superview as? _SUITabBar, !bar.isHidden else { return }
        action?()
    }
    func configure(_ it: _TabItemInfo, selected: Bool, tint: UIColor, prominent: Bool = false) {
        // A press may still be tracking when a different tab takes this button's place.
        let id = it.tag ?? AnyHashable(it.path)
        if isTracking && (tabID != id || isHidden) { touchesCancelled([], with: nil) }
        tabID = id
        accessibilityLabel = it.title
        accessibilityValue = it.badge
        accessibilityTraits = selected ? [.button, .selected] : .button
        var color = selected ? tint : UIColor.systemGray
        let w = bounds.width
        pill.isHidden = !selected || mode == 0
        if pillBleed == 0, pill.superview !== self { insertSubview(pill, at: 0) }
        pill.frame = pillBleed > 0 ? frame.insetBy(dx: -pillBleed, dy: 0) : bounds
        pill.radius = bounds.height / 2
        pill.fill = mode == 2 ? UIColor { $0.userInterfaceStyle == .dark ? UIColor(white: 0.36, alpha: 1) : .white } : nil
        if mode >= 2 {                                  // iPad top bar: titles only
            icon.isHidden = true
            title.text = it.title; title.textColor = selected ? tint : .label
            title.font = .systemFont(ofSize: 15, weight: selected ? .semibold : .medium)
            title.frame = CGRect(x: 4, y: (bounds.height - 18) / 2, width: w - 8, height: 18)
            badge.isHidden = true
            return
        }
        icon.isHidden = false
        title.font = .systemFont(ofSize: 10, weight: mode == 1 && selected ? .semibold : .medium)
        if mode == 1 && !selected {                      // iOS 26: unselected tabs are monochrome, and let a little of the glass through
            color = _barInk
        }
        if prominent { color = .white }                  // on the tinted glass of a prominent tab
        icon.image = it.image?.withRenderingMode(.alwaysTemplate)
        if mode == 1, let i = icon.image, i.isSymbolImage {      // iOS 26: large 18 pt symbols, a search tab's a little larger
            icon.image = i.applyingSymbolConfiguration(UIImage.SymbolConfiguration(pointSize: it.role == 1 ? 18.3 : 18, weight: .medium, scale: .large))
        }
        icon.tintColor = color
        let s = icon.image?.size ?? .zero, round = mode == 1 && (it.role != 0 || compact) && bounds.height == bounds.width
        let k = mode == 1 && icon.image?.isSymbolImage == true ? 1 : (mode == 1 && !round ? 28 : 24) / max(1, max(s.width, s.height))      // symbols scale cleanly
        let cy: CGFloat = mode != 1 ? 19.5 : round ? bounds.height / 2 : 19 + 2.0 / 3
        icon.frame = CGRect(x: (w - s.width * k) / 2, y: cy - s.height * k / 2, width: s.width * k, height: s.height * k)
        let line = mode == 1 && !round && icon.image?.isSymbolImage == true      // a symbol's line of text is centred, not its picture
        if line, let i = icon.image { icon.frame.origin.y = 20 - i._isim_middle }
        if mode == 1 {                                   // on whole pixels of the tab across and of the bar down, in a circle halves go right and up
            let px = max(1, traitCollection.displayScale), half = round || line ? 0.51 : 0.49
            icon.frame.origin.x = (icon.frame.minX * px + 0.5).rounded(.down) / px
            icon.frame.origin.y = (icon.frame.minY * px + (line ? half : 1 - half)).rounded(.down) / px - (compact && it.role == 0 ? 1 / px : 0)
        }
        title.text = it.title; title.textColor = color
        title.isHidden = round
        title.frame = CGRect(x: 2, y: mode == 1 ? 35 : 33, width: w - 4, height: mode == 1 ? 12 : 13)
        let fit = title.sizeThatFits(.zero).width, px = max(1, traitCollection.displayScale)
        if mode == 1, fit > 0, fit <= w - 4 {            // iOS 26: as wide as its text, from a whole pixel of the tab
            title.frame = CGRect(x: ((w - fit) / 2 * px).rounded() / px, y: 35, width: fit, height: 12)
        }
        badge.isHidden = it.badge == nil
        if let b = it.badge {
            badge.text = b
            let font = UIFont.systemFont(ofSize: _isimGlassLook ? 12 : 13, weight: mode == 1 ? .medium : .regular)
            badge.font = font
            let width = badge.sizeThatFits(CGSize(width: 100, height: 18)).width + 10
            if mode == 1 {
                // Place the badge on the bar's pixel grid, overlapping a wide icon by at
                // most five points. Narrow icons keep the minimum offset from the tab centre.
                let left = max(w / 2 + 8 + 1.0 / 3, icon.frame.maxX - 5)
                let x = ((frame.minX + left) * px).rounded() / px - frame.minX
                let h = (font.lineHeight * px).rounded(.up) / px + 4
                badge.frame = CGRect(x: x, y: 2, width: max(h, (width * px).rounded() / px), height: h)
            } else {
                badge.frame = CGRect(x: w / 2 + 6, y: 3, width: max(18, width), height: 18)
            }
            badge.layer.cornerRadius = badge.bounds.height / 2
        }
    }
    override var isHighlighted: Bool {
        didSet { (superview as? _SUITabBar)?.updateLens(); alpha = isHighlighted && !lifted ? 0.5 : 1 }
    }
}

// MARK: - iOS 26 tab bar search field

/// The `.searchable` of a TabView's search tab (iPhone, iOS 26): its field shows in the tab bar.
@MainActor final class _TabSearchHost: _AnyStorage {
    var config: _SearchConfig?
    var lastRegular = 0
    /// tabViewSearchActivation(.searchTabSelection): selecting the search tab focuses its field
    var activateOnSelection = false
}
struct _InSearchTabKey: EnvironmentKey { static var defaultValue: Bool { false } }
struct _TabSearchHostKey: EnvironmentKey { nonisolated(unsafe) static var defaultValue: _TabSearchHost? { nil } }
extension EnvironmentValues {
    var _inSearchTab: Bool { get { self[_InSearchTabKey.self] } set { self[_InSearchTabKey.self] = newValue } }
    var _tabSearchHost: _TabSearchHost? { get { self[_TabSearchHostKey.self] } set { self[_TabSearchHostKey.self] = newValue } }
}
/// The whole search capsule is the field, including its magnifier and trailing padding.
/// Use the same glass layout, text insets and clear button as SwiftUI's bottom search bar.
final class _SUITabSearchField: UISearchTextField, UITextFieldDelegate {
    weak var config: _SearchConfig?
    override init(frame: CGRect) {
        super.init(frame: frame)
        _ = perform(NSSelectorFromString("_isim_setOnGlass:"), with: NSNumber(value: true))
        clearButtonMode = .whileEditing
        delegate = self
        accessibilityIdentifier = "tab-search-field"
        addTarget(self, action: #selector(changed), for: .editingChanged)
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    func configure(_ c: _SearchConfig?, tint: UIColor) {
        config = c
        // The light tab bar retains the hue of secondaryLabel. Otherwise use the glass field's ink.
        let prompt = c?.prompt ?? "Search"
        if traitCollection.userInterfaceStyle == .light && !UIAccessibility.isDarkerSystemColorsEnabled {
            attributedPlaceholder = NSAttributedString(string: prompt, attributes: [.foregroundColor: UIColor.secondaryLabel.withAlphaComponent(0.53)])
        } else {
            attributedPlaceholder = nil
            placeholder = prompt
        }
        if let t = c?.text.wrappedValue, text != t, !isFirstResponder { text = t }
        tintColor = tint
    }
    @objc func changed() { config?.text.wrappedValue = text ?? "" }
    func textFieldDidBeginEditing(_ textField: UITextField) { config?.searching.wrappedValue = true }
    func textFieldShouldReturn(_ textField: UITextField) -> Bool { config?.submit(); textField.resignFirstResponder(); return false }
    func textFieldDidEndEditing(_ textField: UITextField) { if (textField.text ?? "").isEmpty { config?.searching.wrappedValue = false } }
}
