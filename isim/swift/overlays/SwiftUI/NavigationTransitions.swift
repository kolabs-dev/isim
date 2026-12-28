// isim SwiftUI: navigation stack transitions and chrome.
// - Push / pop slide like UINavigationController (the new level comes in from the trailing edge, the old one moves a
//   third of the way out); a swipe from the leading screen edge drags the top level back (pop when released past a
//   third or flicked). Adapted: a pop animates a picture of the leaving level.
// - iOS 18 navigationTransition(.zoom(sourceID:in:)) grows the pushed level out of the view marked with
//   matchedTransitionSource(id:in:) and shrinks it back into it on pop; iOS 27 .crossFade fades.
// - navigationBarBackButtonHidden, toolbarRole(.editor) (back button without title), toolbarTitleMenu, bottom bars
//   (.bottomBar / .status), the keyboard bar (.keyboard) and toolbar(.hidden, for: .bottomBar).
import UIKit

enum _NavTransition: Equatable { case push, zoom(AnyHashable), crossFade }

/// The view of a NavigationStack: animates level changes and drives the edge-swipe back gesture.
final class _SUINavStackView: _PassthroughViewBase {
    var shownTop = -1
    var levelViews: [Int: UIView] = [:]
    var transitions: [Int: _NavTransition] = [:]
    var animating: Set<Int> = []
    var canPop = false
    var pop: (() -> Void)?
    weak var bar: _SUINavBar?
    /// toolbarMinimizationBehavior (iOS 27): the bottom bar slides away while the content scrolls (2 down, 3 up)
    weak var bottomBar: UIView?
    var minimizeBottom = 0, minimizeTop = 0
    private var lastScroll: [ObjectIdentifier: CGFloat] = [:]
    private var scrollObserver: NSObjectProtocol?
    private var edge: UIScreenEdgePanGestureRecognizer?
    /// right to left: levels come in from the left, the back swipe starts at the right edge
    var rtl = false { didSet { if rtl != oldValue { edge?.edges = rtl ? .right : .left } } }
    private var dragOffset: CGFloat?
    private var draggingTop: Int?
    private var slidingTo: Int?
    private var pickupOffset: CGFloat = 0
    private var generation: UInt = 0
    override init(frame: CGRect) {
        super.init(frame: frame)
        let e = UIScreenEdgePanGestureRecognizer(target: self, action: #selector(edgePanned(_:)))
        e.edges = .left
        e.maximumNumberOfTouches = 1
        e._isim_setExclusive(true)
        addGestureRecognizer(e); edge = e
        scrollObserver = NotificationCenter.default.addObserver(forName: NSNotification.Name("_IsimScrollViewDidScroll"), object: nil, queue: nil, using: { [weak self] (n: NSNotification) in
            MainActor.assumeIsolated {
                guard let self, let sv = n.object as? UIScrollView, sv.isDescendant(of: self) else { return }
                self.scrolled(sv)
            }
        })
    }
    deinit { if let o = scrollObserver { NotificationCenter.default.removeObserver(o) } }
    /// the large title over a scroll view under the bar (lists scroll their own): it moves with the content
    weak var titleScroll: UIScrollView?
    var titleViews: [UIView] = []
    var titleExtent: CGFloat = 0               // how far they reach below the bar
    weak var titleBackground: UIView?
    var titleTop: CGFloat = 0                  // the bar's lower edge
    weak var level: _NavLevel?
    /// y: how far the title is scrolled. The fill keeps its top at the bar and gets shorter, or longer in a pull.
    func sizeTitleBackground(_ y: CGFloat) {
        titleBackground?.frame = CGRect(x: 0, y: titleTop, width: bounds.width, height: max(0, titleExtent - y))
    }
    func syncLargeTitle() {
        guard let s = titleScroll else { return }
        let offset = s._scrolledY, gone = level?.search?.collapsed(offset) ?? 0         // a search field under the title goes first
        let y = offset - gone, past = y > (titleViews.isEmpty ? 1 : (level?.largeTitle.extent ?? titleExtent) - 8)
        level?.drawer?.scrolled(offset, gone: gone, from: titleExtent + 1, title: titleExtent)
        for v in titleViews { v.transform = CGAffineTransform(translationX: 0, y: -y); v.alpha = past ? 0 : 1 }
        sizeTitleBackground(y)
        bar?.setTitleOffset(y)
        if let bar, bar.scrolled != past { bar.scrolled = past; bar.update() }
    }
    func scrolled(_ sv: UIScrollView) {
        if sv === titleScroll { syncLargeTitle() }
        guard minimizeBottom >= 2 || minimizeTop >= 2 else { return }
        let id = ObjectIdentifier(sv), y = sv.contentOffset.y
        let dy = y - (lastScroll[id] ?? y)
        lastScroll[id] = y
        guard abs(dy) > 0.5, sv.isDragging || sv.isTracking else { return }
        if minimizeBottom >= 2, let bb = bottomBar {
            let hide = (minimizeBottom == 2) == (dy > 0) && sv._scrolledY > 10
            let target = hide ? CGAffineTransform(translationX: 0, y: bb.bounds.height) : .identity
            if bb.transform != target { UIView.animate(withDuration: 0.25) { bb.transform = target } }
        }
        if minimizeTop >= 2, let b = bar {
            let hide = (minimizeTop == 2) == (dy > 0) && sv._scrolledY > 10
            if (b.alpha < 0.5) != hide { UIView.animate(withDuration: 0.25) { b.alpha = hide ? 0 : 1 } }
        }
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    override func gestureRecognizerShouldBegin(_ g: UIGestureRecognizer) -> Bool {
        guard g === edge, let edge else { return true }
        let intent = edge.translation(in: self)
        // A back swipe can take over a slide while it is still settling.
        // Fades, zooms and an outgoing pop have no such pair of levels.
        let ready = animating.isEmpty || slidingTo == shownTop
        return canPop && shownTop > 0 && ready && (rtl ? -intent.x : intent.x) > abs(intent.y)
    }
    /// touches at the leading edge reach the edge-swipe recognizer even over empty content
    override func hitTest(_ point: CGPoint, with event: UIEvent?) -> UIView? {
        let v = super.hitTest(point, with: event)
        if v == nil, canPop, shownTop > 0, rtl ? point.x >= bounds.width - 20 : point.x <= 20, point.y > (bar?.frame.maxY ?? 0), !isHidden, isUserInteractionEnabled { return self }
        return v
    }

    static let duration = 0.35
    /// A new stack takes ownership of its levels before mounting. An old completion cannot hide a reused level.
    func prepareTransition(to newTop: Int, leaving: Bool, canPop: Bool) {
        if newTop != shownTop {
            generation &+= 1
            draggingTop = nil
            slidingTo = nil
            animating.removeAll()
            if !leaving { dragOffset = nil }
        } else if dragOffset != nil || (draggingTop != nil && !canPop) {
            // A path binding can decline the write, or the back gesture may be disabled while dragging.
            cancelDrag(shownTop)
        }
    }
    func animatePush(from old: Int, to new: Int, _ kind: _NavTransition) {
        guard let nv = levelViews[new], let ov = levelViews[old] else { return }
        let token = generation
        let W = rtl ? -bounds.width : bounds.width
        animating = [old, new]
        if case .push = kind, new == old + 1 { slidingTo = new }
        UIView.performWithoutAnimation {
            ov.isHidden = false; nv.isHidden = false
            switch kind {
            case .push: nv.transform = CGAffineTransform(translationX: W, y: 0)
            case .crossFade: nv.alpha = 0
            case .zoom(let key):
                let src = _ZoomSources.frame(key, in: self) ?? CGRect(x: bounds.midX - 40, y: bounds.midY - 40, width: 80, height: 80)
                nv.transform = _zoomTransform(from: bounds, to: src); nv.layer.cornerRadius = 40; nv.clipsToBounds = true; nv.alpha = 0.4
            }
        }
        UIView.animate(withDuration: Self.duration, delay: 0, options: [.curveEaseOut], animations: {
            switch kind {
            case .push: nv.transform = .identity; ov.transform = CGAffineTransform(translationX: -W * 0.3, y: 0)
            case .crossFade: nv.alpha = 1
            case .zoom: nv.transform = .identity; nv.layer.cornerRadius = 0; nv.alpha = 1; ov.alpha = 0.6
            }
        }, completion: { [weak self] _ in
            guard let self, self.generation == token else { return }
            ov.transform = .identity; ov.alpha = 1
            nv.clipsToBounds = false
            if self.shownTop != old { ov.isHidden = true }
            self.slidingTo = nil
            self.animating.subtract([old, new])
        })
    }
    func animatePop(_ snap: UIView, to new: Int, _ kind: _NavTransition) {
        guard let nv = levelViews[new] else { return }
        let token = generation
        let W = rtl ? -bounds.width : bounds.width
        if let b = bar { insertSubview(snap, belowSubview: b) } else { addSubview(snap) }
        snap.isUserInteractionEnabled = false
        animating.insert(new)
        let dragged = dragOffset
        dragOffset = nil
        let kind: _NavTransition = dragged == nil ? kind : .push    // a dragged level leaves sideways
        UIView.performWithoutAnimation {
            nv.isHidden = false
            if case .push = kind { nv.transform = CGAffineTransform(translationX: dragged.map { -W * 0.3 + 0.3 * $0 } ?? -W * 0.3, y: 0) }
        }
        UIView.animate(withDuration: dragged != nil ? 0.22 : Self.duration, delay: 0, options: [.curveEaseOut], animations: {
            switch kind {
            case .push: snap.frame.origin.x = W; nv.transform = .identity
            case .crossFade: snap.alpha = 0
            case .zoom(let key):
                let src = _ZoomSources.frame(key, in: self) ?? CGRect(x: self.bounds.midX - 40, y: self.bounds.midY - 40, width: 80, height: 80)
                snap.transform = _zoomTransform(from: snap.frame, to: src); snap.alpha = 0
            }
        }, completion: { [weak self] _ in
            snap.removeFromSuperview()
            if self?.generation == token { self?.animating.remove(new) }
        })
    }
    private func cancelDrag(_ top: Int) {
        dragOffset = nil; draggingTop = nil
        guard let tv = levelViews[top], let bv = levelViews[top - 1] else { animating.removeAll(); return }
        let token = generation, width = rtl ? -bounds.width : bounds.width
        animating = [top, top - 1]
        UIView.animate(withDuration: 0.25, animations: {
            tv.transform = .identity; bv.transform = CGAffineTransform(translationX: -width * 0.3, y: 0)
        }, completion: { [weak self] _ in
            guard let self, self.generation == token else { return }
            bv.isHidden = true; bv.transform = .identity
            self.animating.removeAll()
        })
    }
    @objc func edgePanned(_ g: UIScreenEdgePanGestureRecognizer) {
        let top = shownTop
        guard canPop, top > 0, g.state == .began || draggingTop == top,
              let tv = levelViews[top], let bv = levelViews[top - 1] else { return }
        // distances towards the trailing edge
        let side: CGFloat = rtl ? -1 : 1, W = side * bounds.width
        let distance = side * g.translation(in: self).x
        if g.state == .began {
            pickupOffset = 0
            if slidingTo == top {
                // Start at the position currently visible on screen.
                // Invalidate its completion before removing either transform.
                let visible = tv.layer.presentation()?.frame.minX ?? tv.frame.minX
                generation &+= 1
                slidingTo = nil
                pickupOffset = max(0, side * visible - distance)
                tv.layer.removeAllAnimations()
                bv.layer.removeAllAnimations()
            }
            draggingTop = top
            animating = [top, top - 1]
        }
        let dx = side * max(0, min(bounds.width, distance + pickupOffset))
        switch g.state {
        case .began, .changed:
            UIView.performWithoutAnimation {
                bv.isHidden = false
                tv.transform = CGAffineTransform(translationX: dx, y: 0)
                bv.transform = CGAffineTransform(translationX: -W * 0.3 + 0.3 * dx, y: 0)
            }
        case .ended, .cancelled:
            let speed = side * g.velocity(in: self).x
            // Only the finger's travel counts toward a committed dismissal.
            if g.state == .ended && (abs(speed) > 500 ? speed > 0 : distance > bounds.width / 3) {
                draggingTop = nil
                dragOffset = dx
                animating = [top - 1]
                pop?()
            } else {
                cancelDrag(top)
            }
        default: break
        }
    }
}

/// The transform that shows a view of frame `a` (in its superview) at frame `b`.
func _zoomTransform(from a: CGRect, to b: CGRect) -> CGAffineTransform {
    guard a.width > 0, a.height > 0 else { return .identity }
    let s = max(b.width / a.width, b.height / a.height)
    return CGAffineTransform(translationX: b.midX - a.midX, y: b.midY - a.midY).scaledBy(x: s, y: s)
}

/// matchedTransitionSource views by namespace + id (the zoom transitions' source frames).
@MainActor enum _ZoomSources {
    final class Ref { weak var view: UIView? }
    static var views: [AnyHashable: Ref] = [:]
    nonisolated static func key(_ id: AnyHashable, _ ns: Namespace.ID) -> AnyHashable { AnyHashable("\(ns.value)|\(id)") }
    static func frame(_ key: AnyHashable, in v: UIView) -> CGRect? {
        guard let s = views[key]?.view, s.window != nil, s.window === v.window else { return nil }
        return s.convert(s.bounds, to: v)
    }
}
final class _ZoomSourceNode: _WrapperNode {
    let key: AnyHashable
    init(path: String, key: AnyHashable, child: _Node) { self.key = key; super.init(path: path, child: child) }
    override var layoutPriority: Double { child.layoutPriority }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { child.sizeThatFits(p) }
    override func place(_ rect: CGRect) { frame = rect; child.place(CGRect(origin: .zero, size: rect.size)) }
    override func mountView(_ g: _Graph) -> UIView {
        let v = g.view(viewKey) { _PassthroughView() }
        let r = _ZoomSources.views[key] ?? _ZoomSources.Ref()
        r.view = v; _ZoomSources.views[key] = r
        return v
    }
}

// MARK: - Bottom bar, keyboard bar

/// The bottom toolbar (.bottomBar / .status items): material with a hairline (iOS 26+: nothing, or the soft scroll-edge
/// fade when asked for).
final class _SUIBottomBar: UIToolbar {
    @objc var _isim_hostsBarContent: Bool { true }
    let backdrop = UIVisualEffectView(effect: UIBlurEffect(style: .systemChromeMaterial))
    let hairline = UIView(), fade = _SUIEdgeFadeView(frame: .zero)
    override init(frame: CGRect) {
        super.init(frame: frame)
        addSubview(backdrop); addSubview(fade); addSubview(hairline)
        hairline.backgroundColor = .separator
        fade.fromBottom = true
        accessibilityIdentifier = "isim-bottom-bar"
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    /// edge: scrollEdgeEffectStyle for the bottom edge (1 hard: an opaque bar, 2 soft, 3 hidden)
    func configure(background: UIColor?, edge: Int = 0) {
        backdrop.frame = bounds; fade.frame = bounds
        hairline.frame = CGRect(x: 0, y: 0, width: bounds.width, height: 0.5)
        let glass = _isimGlassLook && background == nil && edge != 1
        backdrop.isHidden = glass || background != nil; hairline.isHidden = glass; fade.isHidden = !glass || edge != 2
        backgroundColor = background
        fade.setNeedsDisplay()
    }
    override func hitTest(_ point: CGPoint, with event: UIEvent?) -> UIView? {
        guard !isHidden, isUserInteractionEnabled, alpha > 0.01, self.point(inside: point, with: event) else { return nil }
        if let hit = super.hitTest(point, with: event), hit !== self { return hit }
        return glassControl(at: point, with: event) ?? self        // the bar takes the touches over it
    }
    /// Resolve the nearest item before hit testing so disabled neighbours keep their part of the capsule.
    private func glassControl(at p: CGPoint, with event: UIEvent?) -> UIControl? {
        guard let glass = subviews.first(where: { $0 is _SUIGlassView && !$0.isHidden && $0.frame.contains(p) })?.frame else { return nil }
        var nearest: _PassthroughView?, distance = CGFloat.infinity
        for case let host as _PassthroughView in subviews where !host.isHidden && glass.contains(host.center) {
            let d = max(host.frame.minX - p.x, p.x - host.frame.maxX, 0)
            if d < distance { nearest = host; distance = d }
        }
        // A ToolbarItemGroup shares a host. Extend its controls vertically without redirecting a tap to the
        // middle button, and respect a hit the content already rejected inside the host (e.g. a contentShape).
        guard let host = nearest, !host.frame.contains(p) else { return nil }
        let b = host.bounds, x = max(b.minX, min(host.convert(p, from: self).x, b.maxX.nextDown))
        guard let control = host.hitTest(CGPoint(x: x, y: b.midY), with: event) as? UIControl, control.isEnabled else { return nil }
        return control
    }
}
/// The keyboard toolbar (.keyboard items): a bar sitting on the keyboard while it is shown.
final class _SUIKeyboardBar: _PassthroughViewBase {
    let backdrop = UIVisualEffectView(effect: UIBlurEffect(style: .systemChromeMaterial)), hairline = UIView()
    private var observer: NSObjectProtocol?
    static var keyboardTop: CGFloat?                  // window y of the keyboard's top (nil: no keyboard)
    override init(frame: CGRect) {
        super.init(frame: frame)
        addSubview(backdrop); addSubview(hairline); hairline.backgroundColor = .separator
        accessibilityIdentifier = "isim-keyboard-bar"
        observer = NotificationCenter.default.addObserver(forName: UIResponder.keyboardWillChangeFrameNotification, object: nil, queue: nil, using: { [weak self] (n: NSNotification) in
            let end = (n.userInfo?[UIResponder.keyboardFrameEndUserInfoKey] as? NSValue)?.cgRectValue ?? .zero
            MainActor.assumeIsolated {
                _SUIKeyboardBar.keyboardTop = end.isEmpty || end.minY >= UIScreen.main.bounds.height ? nil : end.minY
                self?.place()
            }
        })
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    deinit { if let o = observer { NotificationCenter.default.removeObserver(o) } }
    func place() {
        guard let sup = superview else { return }
        guard let top = Self.keyboardTop else { isHidden = true; return }
        isHidden = false
        let y = sup.convert(CGPoint(x: 0, y: top), from: nil).y
        frame = CGRect(x: 0, y: y - 44, width: sup.bounds.width, height: 44)
        backdrop.frame = bounds; hairline.frame = CGRect(x: 0, y: 0, width: bounds.width, height: 0.5)
    }
    override func hitTest(_ point: CGPoint, with event: UIEvent?) -> UIView? {
        guard !isHidden, self.point(inside: point, with: event) else { return nil }
        return super.hitTest(point, with: event) ?? self
    }
}

// MARK: - Modifiers

extension View {
    /// Hides the back button (and the edge swipe back), e.g. for a custom one.
    public func navigationBarBackButtonHidden(_ hidden: Bool = true) -> some View {
        _modify { ctx, c in if hidden { ctx.nav?.backHidden = true }; return _resolve(c, ctx.child("bbh")) }
    }
    /// A menu from the navigation title (a chevron after the title; tap to open).
    public func toolbarTitleMenu<C: View>(@ViewBuilder content: () -> C) -> some View {
        let items = content()
        return _modify { ctx, c in
            if let lv = ctx.nav {
                let node = _resolve(items, ctx.child("titlemenu").with { $0._inList = false })
                lv.titleMenu = { UIMenu(title: "", children: _menuElements(node)) }
            }
            return _resolve(c, ctx.child("ttm"))
        }
    }
    /// `.editor` / `.browser`: the back button shows only the chevron (iPhone).
    public func toolbarRole(_ role: ToolbarRole) -> some View {
        _modify { ctx, c in ctx.nav?.role = role.id; return _resolve(c, ctx.child("trole")) }
    }
    /// How this view comes in when pushed (or presented): `.zoom(sourceID:in:)` grows it out of the matching
    /// matchedTransitionSource view, `.crossFade` fades it in; `.automatic` slides.
    @available(iOS 18.0, *)
    public func navigationTransition<T: NavigationTransition>(_ style: T) -> some View {
        var kind: _NavTransition = (style as? ZoomNavigationTransition).flatMap { $0.key.map { .zoom($0) } } ?? .push
        if #available(iOS 27.0, *), style is CrossFadeNavigationTransition { kind = .crossFade }
        return _modify { ctx, c in
            if let lv = ctx.nav { lv.transition = kind } else { ctx.environment._presentationTransition?.kind = kind }
            return _resolve(c, ctx.child("ntr"))
        }
    }
    /// Marks the view a zoom transition with the same id grows out of (and shrinks back into).
    @available(iOS 18.0, *)
    public func matchedTransitionSource<ID: Hashable>(id: ID, in namespace: Namespace.ID) -> some View {
        let key = _ZoomSources.key(AnyHashable(id), namespace)
        return _modify { ctx, c in _ZoomSourceNode(path: ctx.path, key: key, child: _resolve(c, ctx.child("mts"))) }
    }
    @available(iOS 18.0, *)
    public func matchedTransitionSource<ID: Hashable>(id: ID, in namespace: Namespace.ID, configuration: (EmptyMatchedTransitionSourceConfiguration) -> some MatchedTransitionSourceConfiguration) -> some View {
        matchedTransitionSource(id: id, in: namespace)
    }
}
@available(iOS 18.0, *)
public protocol MatchedTransitionSourceConfiguration: Sendable {}
@available(iOS 18.0, *)
public struct EmptyMatchedTransitionSourceConfiguration: MatchedTransitionSourceConfiguration {
    public init() {}
    public func background(_ style: some ShapeStyle) -> EmptyMatchedTransitionSourceConfiguration { self }
    public func clipShape(_ shape: RoundedRectangle) -> EmptyMatchedTransitionSourceConfiguration { self }
    public func shadow(color: Color = .black, radius: CGFloat, x: CGFloat = 0, y: CGFloat = 0) -> EmptyMatchedTransitionSourceConfiguration { self }
}

/// The presented content's transition (sheets / full-screen covers): set by navigationTransition inside it.
@MainActor final class _PresentationTransition { var kind: _NavTransition = .push }
struct _PresentationTransitionKey: EnvironmentKey { static var defaultValue: _PresentationTransition? { nil } }
extension EnvironmentValues {
    var _presentationTransition: _PresentationTransition? { get { self[_PresentationTransitionKey.self] } set { self[_PresentationTransitionKey.self] = newValue } }
}
