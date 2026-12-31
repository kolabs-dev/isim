// isim SwiftUI: modal presentations — sheet, fullScreenCover, alert, confirmationDialog — on UIKit
// (page sheets with swipe-to-dismiss, full-screen covers, UIAlertController alerts and action sheets).
// Sheet content gets the presenter's environment (environment objects, tint, ...) and a `dismiss` that
// closes it. It updates when the presenter's state changes.
import UIKit

/// Hosts presented SwiftUI content; tells the presenter when UIKit dismissed it (swipe down).
final class _SUIPresentedHostingController: UIHostingController<AnyView> {
    var onUIKitDismiss: (() -> Void)?
    override func viewDidDisappear(_ animated: Bool) {
        super.viewDidDisappear(animated)
        if presentingViewController == nil {
            let f = onUIKitDismiss; onUIKitDismiss = nil; f?()
            graph.disappearAll()                                       // its views are gone: onDisappear, tasks cancelled
        }
    }
}

@MainActor final class _PresentationState {
    var controller: UIViewController?
    var popoverDelegate: _PopoverAdaptation?
    var zoomSource: CGRect?
    var transition = _PresentationTransition()
    var sheetConfig = _SheetConfig()          // presentationDetents & co (Navigation+More.swift)
    var lastContentID: AnyHashable?

    /// Before new content is presented: what the previous content asked for (detents, a zoom, ...) is not the new
    /// content's. New objects, as the previous content can still render, into its own, while it leaves.
    func reset() { transition = _PresentationTransition(); sheetConfig = _SheetConfig(); zoomSource = nil }

    // Modifiers resolve inside out. Close an outgoing sheet or alert before another
    // modifier can attach its new controller to the one that's about to disappear.
    func schedule(in graph: _Graph, showing: Bool, replacing: Bool = false, _ action: @escaping () -> Void) {
        guard !graph.measuring else { return }
        // After dismissals, replace existing items before a new alert can land on the outgoing item.
        if !showing {
            if controller != nil { graph.dismissals.insert(action, at: 0) }
        } else if replacing { graph.postRender.insert(action, at: 0) }
        else { graph.postRender.append(action) }
    }
}

@MainActor func _topController(from view: UIView?) -> UIViewController? {
    let window = view?.window ?? UIApplication.shared.connectedScenes.compactMap { ($0 as? UIWindowScene)?.windows.first(where: \.isKeyWindow) }.first
    var top = window?.rootViewController
    while let p = top?.presentedViewController { top = p }
    return top
}

private extension _SheetConfig {
    // Only the floating card uses the system material. UIKit resolves the detent on
    // every drag and resize, including custom detents that reach the full width.
    var usesMaterial: Bool {
        guard let sheet = phoneSheet, background == nil, !UIAccessibility.isReduceTransparencyEnabled else { return false }
        return sheet.frameOfPresentedViewInContainerView.minX > 0
    }
}

/// Environment carried into presented content.
struct _PresentedContent<Content: View>: View, _PrimitiveView {
    let environment: EnvironmentValues
    let dismiss: () -> Void
    let content: Content
    var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        var env = environment
        env.dismiss = DismissAction(action: dismiss)
        env.isPresented = true
        env._inToolbar = false
        env[_ToolbarDefaults.self]?.restore(in: &env)
        env.colorScheme = ctx.environment.colorScheme
        let top = ctx.graph.safeArea.top
        defer { ctx.graph.safeArea.top = top }
        if let sheet = env._sheetConfig, sheet.phoneSheet != nil {
            // Bars start below a visible handle. The root's ordinary safe-area layout stays centred.
            let grabber = sheet.showsGrabber, locked = sheet.dismissDisabled, material = sheet.usesMaterial
            env.backgroundMaterial = material ? .regular : nil
            if grabber { ctx.graph.safeArea.top = max(16, top) }
            if ctx.graph.measuring {
                env._sheetConfig = nil
            } else {
                // A different branch can remove a modifier entirely. Collect this pass's
                // preferences from defaults, retaining UIKit's unbound detent selection.
                sheet.detents = nil; sheet.selection = nil; sheet.indicator = .automatic
                sheet.background = nil; sheet.cornerRadius = nil; sheet.dismissDisabled = false
                sheet.backgroundInteraction = false; sheet.undimmedUpThrough = nil
                ctx.graph.postRender.append { [weak sheet, weak graph = ctx.graph] in
                    guard let sheet else { return }
                    if locked && !sheet.dismissDisabled { sheet.phoneSheet?.presentedViewController.isModalInPresentation = false }
                    sheet.updatePhoneSheet()
                    if grabber != sheet.showsGrabber || material != sheet.usesMaterial { graph?.invalidate() }
                }
            }
        }
        return _resolve(content, _Context(graph: ctx.graph, path: ctx.path, environment: env, nav: nil))
    }
}

extension View {
    // MARK: sheet / fullScreenCover
    public func sheet<Content: View>(isPresented: Binding<Bool>, onDismiss: (() -> Void)? = nil, @ViewBuilder content: @escaping () -> Content) -> some View {
        _present(key: "sheet", isPresented: isPresented.wrappedValue, id: nil, fullScreen: false,
                 setPresented: { isPresented.wrappedValue = $0 }, onDismiss: onDismiss, content: { AnyView(content()) })
    }
    public func sheet<Item: Identifiable, Content: View>(item: Binding<Item?>, onDismiss: (() -> Void)? = nil, @ViewBuilder content: @escaping (Item) -> Content) -> some View {
        let it = item.wrappedValue
        return _present(key: "sheet", isPresented: it != nil, id: it.map { AnyHashable($0.id) }, fullScreen: false,
                        setPresented: { if !$0 { item.wrappedValue = nil } }, onDismiss: onDismiss, content: { it.map { AnyView(content($0)) } ?? AnyView(EmptyView()) })
    }
    public func fullScreenCover<Content: View>(isPresented: Binding<Bool>, onDismiss: (() -> Void)? = nil, @ViewBuilder content: @escaping () -> Content) -> some View {
        _present(key: "cover", isPresented: isPresented.wrappedValue, id: nil, fullScreen: true,
                 setPresented: { isPresented.wrappedValue = $0 }, onDismiss: onDismiss, content: { AnyView(content()) })
    }
    public func fullScreenCover<Item: Identifiable, Content: View>(item: Binding<Item?>, onDismiss: (() -> Void)? = nil, @ViewBuilder content: @escaping (Item) -> Content) -> some View {
        let it = item.wrappedValue
        return _present(key: "cover", isPresented: it != nil, id: it.map { AnyHashable($0.id) }, fullScreen: true,
                        setPresented: { if !$0 { item.wrappedValue = nil } }, onDismiss: onDismiss, content: { it.map { AnyView(content($0)) } ?? AnyView(EmptyView()) })
    }
    /// A popover anchored to this view with an arrow (iPad); on iPhone a sheet, unless the content asks for
    /// `presentationCompactAdaptation(.popover)` / `(.none)`.
    public func popover<Content: View>(isPresented: Binding<Bool>, attachmentAnchor: PopoverAttachmentAnchor = .rect(.bounds), arrowEdge: Edge = .top,
                                       @ViewBuilder content: @escaping () -> Content) -> some View {
        _present(key: "popover", isPresented: isPresented.wrappedValue, id: nil, fullScreen: false,
                 setPresented: { isPresented.wrappedValue = $0 }, onDismiss: nil, content: { AnyView(content()) }, popover: _PopoverAnchor(anchor: attachmentAnchor, edge: arrowEdge))
    }
    public func popover<Item: Identifiable, Content: View>(item: Binding<Item?>, attachmentAnchor: PopoverAttachmentAnchor = .rect(.bounds), arrowEdge: Edge = .top,
                                                          @ViewBuilder content: @escaping (Item) -> Content) -> some View {
        let it = item.wrappedValue
        return _present(key: "popover", isPresented: it != nil, id: it.map { AnyHashable($0.id) }, fullScreen: false,
                        setPresented: { if !$0 { item.wrappedValue = nil } }, onDismiss: nil, content: { it.map { AnyView(content($0)) } ?? AnyView(EmptyView()) },
                        popover: _PopoverAnchor(anchor: attachmentAnchor, edge: arrowEdge))
    }
    // presentationDetents, presentationDragIndicator, presentationCornerRadius, presentationBackground: Navigation+More.swift
    public func interactiveDismissDisabled(_ isDisabled: Bool = true) -> some View {
        _modify { ctx, c in
            let node = _resolve(c, ctx.child("idd"))
            ctx.environment._sheetConfig?.dismissDisabled = isDisabled
            ctx.graph.postRender.append { [weak g = ctx.graph] in
                var r: UIResponder? = g?.hostView
                while let x = r, !(x is UIViewController) { r = x.next }
                if let vc = r as? UIViewController { vc.isModalInPresentation = isDisabled }
                else if let h = g?.hostView, let top = _topController(from: h), top.view === h { top.isModalInPresentation = isDisabled }
            }
            return node
        }
    }

    func _present(key: String, isPresented: Bool, id: AnyHashable?, fullScreen: Bool, setPresented: @escaping (Bool) -> Void,
                  onDismiss: (() -> Void)?, content: @escaping () -> AnyView, popover: _PopoverAnchor? = nil) -> some View {
        _modify { ctx, c in
            let skey = ctx.path + "#" + key
            let g = ctx.graph
            g.usedKeys.insert(skey)
            let state = (g.storage[skey] as? _PresentationStateBox)?.state ?? _PresentationState()
            g.storage[skey] = _PresentationStateBox(state)
            let environment = ctx.environment
            var node = _resolve(c, ctx.child("pr"))
            if popover != nil { node = _PresentationAnchorNode(path: ctx.path + "/anchor", child: node) }   // the popover's source view
            let anchorKey = node.viewKey
            let replacing = state.controller != nil && state.lastContentID != id
            state.schedule(in: g, showing: isPresented, replacing: replacing) { [weak g] in
                let shown = state.lastContentID == id ? state.controller as? _SUIPresentedHostingController : nil
                if isPresented, shown == nil { state.reset() }
                let config = state.sheetConfig, transition = state.transition
                // content that was replaced can no longer close what took its place
                let close = { [weak state] in if state?.sheetConfig === config { setPresented(false) } }
                let wrapped = {
                    var env = environment
                    env._sheetConfig = fullScreen ? nil : config
                    env._presentationTransition = transition
                    return AnyView(_PresentedContent(environment: env, dismiss: close, content: content()))
                }
                if isPresented {
                    if let hc = shown {
                        // presenter state changed: refresh the content
                        hc.rootView = config.custom ? AnyView(_DetentSheet(config: config, content: { wrapped() }, dismiss: close)) : wrapped()
                    } else {
                        if let old = state.controller {
                            // Replacing the item must not clear the replacement's binding or leave its predecessor underneath.
                            (old as? _SUIPresentedHostingController)?.onUIKitDismiss = nil
                            old.presentingViewController?.dismiss(animated: false, completion: nil)
                        }
                        let hc = _SUIPresentedHostingController(rootView: wrapped())
                        hc.modalPresentationStyle = fullScreen ? .fullScreen : .pageSheet
                        if let pop = popover, let source = g?.views[anchorKey] {      // popover: anchored, sized to its content
                            _preparePopover(hc, state, pop, source: source, from: g?.hostView)
                        } else if !fullScreen {        // page sheet or custom detent card (Navigation+More.swift)
                            if !_prepareDetentSheet(hc, config, from: g?.hostView, content: { wrapped() }, dismiss: close) {
                                _applySizing(hc, config)          // presentationSizing (iPad)
                            }
                        } else { _prepareZoomCover(hc, state, from: g?.hostView) }
                        hc.onUIKitDismiss = { [weak state, weak hc] in
                            guard let state, let hc, state.controller === hc else { return }
                            state.controller = nil
                            setPresented(false); onDismiss?()
                        }
                        state.controller = hc; state.lastContentID = id
                        let zoom = state.zoomSource
                        _topController(from: g?.hostView)?.present(hc, animated: zoom == nil, completion: nil)
                        if let src = zoom { _zoomIn(hc.view, from: src) }           // navigationTransition(.zoom) on a cover
                    }
                } else if let hc = state.controller {
                    state.controller = nil
                    (hc as? _SUIPresentedHostingController)?.onUIKitDismiss = nil
                    if state.zoomSource != nil, case .zoom(let key) = state.transition.kind, let src = _ZoomSources.views[key]?.view, src.window != nil {
                        _zoomOut(hc, to: src.convert(src.bounds, to: nil))
                    } else { hc.presentingViewController?.dismiss(animated: true, completion: nil) }   // this level, even if a child is leaving
                    state.zoomSource = nil
                    onDismiss?()
                }
            }
            return node
        }
    }

    // MARK: alert / confirmationDialog
    public func alert<A: View>(_ titleKey: LocalizedStringKey, isPresented: Binding<Bool>, @ViewBuilder actions: () -> A) -> some View {
        _alert(Text(titleKey), isPresented: isPresented, style: .alert, actions: actions(), message: nil as EmptyView?)
    }
    @_disfavoredOverload public func alert<S: StringProtocol, A: View>(_ title: S, isPresented: Binding<Bool>, @ViewBuilder actions: () -> A) -> some View {
        _alert(Text(title), isPresented: isPresented, style: .alert, actions: actions(), message: nil as EmptyView?)
    }
    public func alert<A: View>(_ title: Text, isPresented: Binding<Bool>, @ViewBuilder actions: () -> A) -> some View {
        _alert(title, isPresented: isPresented, style: .alert, actions: actions(), message: nil as EmptyView?)
    }
    public func alert<A: View, M: View>(_ titleKey: LocalizedStringKey, isPresented: Binding<Bool>, @ViewBuilder actions: () -> A, @ViewBuilder message: () -> M) -> some View {
        _alert(Text(titleKey), isPresented: isPresented, style: .alert, actions: actions(), message: message())
    }
    @_disfavoredOverload public func alert<S: StringProtocol, A: View, M: View>(_ title: S, isPresented: Binding<Bool>, @ViewBuilder actions: () -> A, @ViewBuilder message: () -> M) -> some View {
        _alert(Text(title), isPresented: isPresented, style: .alert, actions: actions(), message: message())
    }
    public func alert<A: View, M: View>(_ title: Text, isPresented: Binding<Bool>, @ViewBuilder actions: () -> A, @ViewBuilder message: () -> M) -> some View {
        _alert(title, isPresented: isPresented, style: .alert, actions: actions(), message: message())
    }
    public func alert<A: View, M: View, T>(_ titleKey: LocalizedStringKey, isPresented: Binding<Bool>, presenting data: T?,
                                           @ViewBuilder actions: (T) -> A, @ViewBuilder message: (T) -> M) -> some View {
        _alert(Text(titleKey), isPresented: isPresented, style: .alert, actions: data.map(actions), message: data.map(message))
    }
    @_disfavoredOverload public func alert<S: StringProtocol, A: View, M: View, T>(_ title: S, isPresented: Binding<Bool>, presenting data: T?,
                                           @ViewBuilder actions: (T) -> A, @ViewBuilder message: (T) -> M) -> some View {
        _alert(Text(title), isPresented: isPresented, style: .alert, actions: data.map(actions), message: data.map(message))
    }
    public func alert<A: View, T>(_ titleKey: LocalizedStringKey, isPresented: Binding<Bool>, presenting data: T?, @ViewBuilder actions: (T) -> A) -> some View {
        _alert(Text(titleKey), isPresented: isPresented, style: .alert, actions: data.map(actions), message: nil as EmptyView?)
    }
    public func confirmationDialog<A: View>(_ titleKey: LocalizedStringKey, isPresented: Binding<Bool>, titleVisibility: Visibility = .automatic,
                                            @ViewBuilder actions: () -> A) -> some View {
        _alert(titleVisibility == .visible ? Text(titleKey) : nil, isPresented: isPresented, style: .actionSheet, actions: actions(), message: nil as EmptyView?)
    }
    @_disfavoredOverload public func confirmationDialog<S: StringProtocol, A: View>(_ title: S, isPresented: Binding<Bool>, titleVisibility: Visibility = .automatic,
                                            @ViewBuilder actions: () -> A) -> some View {
        _alert(titleVisibility == .visible ? Text(title) : nil, isPresented: isPresented, style: .actionSheet, actions: actions(), message: nil as EmptyView?)
    }
    public func confirmationDialog<A: View, M: View>(_ titleKey: LocalizedStringKey, isPresented: Binding<Bool>, titleVisibility: Visibility = .automatic,
                                                     @ViewBuilder actions: () -> A, @ViewBuilder message: () -> M) -> some View {
        _alert(titleVisibility == .visible ? Text(titleKey) : nil, isPresented: isPresented, style: .actionSheet, actions: actions(), message: message())
    }
    @_disfavoredOverload public func confirmationDialog<S: StringProtocol, A: View, M: View>(_ title: S, isPresented: Binding<Bool>, titleVisibility: Visibility = .automatic,
                                                     @ViewBuilder actions: () -> A, @ViewBuilder message: () -> M) -> some View {
        _alert(titleVisibility == .visible ? Text(title) : nil, isPresented: isPresented, style: .actionSheet, actions: actions(), message: message())
    }

    public func confirmationDialog<A: View, T>(_ titleKey: LocalizedStringKey, isPresented: Binding<Bool>, titleVisibility: Visibility = .automatic,
                                               presenting data: T?, @ViewBuilder actions: (T) -> A) -> some View {
        _alert(titleVisibility == .visible ? Text(titleKey) : nil, isPresented: isPresented, style: .actionSheet, actions: data.map(actions), message: nil as EmptyView?)
    }
    @_disfavoredOverload public func confirmationDialog<S: StringProtocol, A: View, T>(_ title: S, isPresented: Binding<Bool>, titleVisibility: Visibility = .automatic,
                                               presenting data: T?, @ViewBuilder actions: (T) -> A) -> some View {
        _alert(titleVisibility == .visible ? Text(title) : nil, isPresented: isPresented, style: .actionSheet, actions: data.map(actions), message: nil as EmptyView?)
    }
    public func confirmationDialog<A: View, M: View, T>(_ titleKey: LocalizedStringKey, isPresented: Binding<Bool>, titleVisibility: Visibility = .automatic,
                                               presenting data: T?, @ViewBuilder actions: (T) -> A, @ViewBuilder message: (T) -> M) -> some View {
        _alert(titleVisibility == .visible ? Text(titleKey) : nil, isPresented: isPresented, style: .actionSheet, actions: data.map(actions), message: data.map(message))
    }
    @_disfavoredOverload public func confirmationDialog<S: StringProtocol, A: View, M: View, T>(_ title: S, isPresented: Binding<Bool>, titleVisibility: Visibility = .automatic,
                                               presenting data: T?, @ViewBuilder actions: (T) -> A, @ViewBuilder message: (T) -> M) -> some View {
        _alert(titleVisibility == .visible ? Text(title) : nil, isPresented: isPresented, style: .actionSheet, actions: data.map(actions), message: data.map(message))
    }

    func _alert<A: View, M: View>(_ title: Text?, isPresented: Binding<Bool>, style: UIAlertController.Style, actions: A?, message: M?) -> some View {
        _modify { ctx, c in
            let skey = ctx.path + "#alert"
            let g = ctx.graph
            g.usedKeys.insert(skey)
            let state = (g.storage[skey] as? _PresentationStateBox)?.state ?? _PresentationState()
            g.storage[skey] = _PresentationStateBox(state)
            let node = _resolve(c, ctx.child("al"))
            let want = isPresented.wrappedValue && actions != nil
            // buttons and message text, evaluated like any view content (localized, with the environment)
            var buttons: [(String, ButtonRole?, () -> Void)] = []
            var fields: [_TextFieldNode] = []
            var messageText: String?
            if want {
                if let actions {
                    let an = _resolve(actions, ctx.child("alert-actions"))
                    buttons = _collectButtons(an); fields = style == .alert ? _collectFields(an) : []
                }
                if let message { messageText = _collectText(_resolve(message, ctx.child("alert-message"))).joined(separator: "\n") }
            }
            let titleString = title.map { $0.string }
            // Only recover an alert detached by this update (e.g. replacing its host item).
            // A leaving sheet can still render after its own alert was dismissed with it.
            let wasPresented = state.controller?.presentingViewController != nil
            state.schedule(in: g, showing: want) { [weak g] in
                if want, state.controller == nil || (wasPresented && state.controller?.presentingViewController == nil) {
                    let ac = UIAlertController(title: titleString, message: messageText, preferredStyle: style)
                    for f in fields {                  // TextField / SecureField in the actions: the alert's text fields
                        ac.addTextField { tf in
                            tf.placeholder = f.placeholder; tf.text = f.text.wrappedValue; tf.isSecureTextEntry = f.secure
                            tf.keyboardType = f.traits.keyboardType
                        }
                    }
                    if buttons.isEmpty { buttons = [("OK", nil, {})] }
                    if style == .actionSheet, !buttons.contains(where: { $0.1 == .cancel }) { buttons.append(("Cancel", .cancel, {})) }
                    for (label, role, action) in buttons {
                        let st: UIAlertAction.Style = role == .destructive ? .destructive : role == .cancel ? .cancel : .default
                        ac.addAction(UIAlertAction(title: label, style: st) { [weak state, weak ac] _ in
                            for (f, tf) in zip(fields, ac?.textFields ?? []) { f.text.wrappedValue = tf.text ?? "" }    // typed text, before the action
                            state?.controller = nil
                            isPresented.wrappedValue = false
                            action()
                        })
                    }
                    state.controller = ac
                    _topController(from: g?.hostView)?.present(ac, animated: true, completion: nil)
                } else if !want, let ac = state.controller {
                    state.controller = nil
                    if ac.presentingViewController != nil { ac.dismiss(animated: true, completion: nil) }
                }
            }
            return node
        }
    }
}

final class _PresentationStateBox { let state: _PresentationState; init(_ s: _PresentationState) { state = s } }

@MainActor func _collectButtons(_ n: _Node) -> [(String, ButtonRole?, () -> Void)] {
    if let b = n as? _ButtonNode { return [(_collectText(b).joined(separator: " "), b.role, b.action)] }
    return n.children.flatMap { _collectButtons($0) }
}
@MainActor func _collectFields(_ n: _Node) -> [_TextFieldNode] {
    if let f = n as? _TextFieldNode { return [f] }
    return n.children.flatMap { _collectFields($0) }
}
@MainActor func _collectText(_ n: _Node) -> [String] {
    if let t = n as? _TextNode { return [t.text] }
    if let r = n as? _RichTextNode { return [r.plain] }
    return n.children.flatMap { _collectText($0) }
}

public struct PresentationDetent: Hashable, Sendable {
    let id: String
    public static let large = PresentationDetent(id: "large"), medium = PresentationDetent(id: "medium")
    public static func fraction(_ f: CGFloat) -> PresentationDetent { PresentationDetent(id: "f\(f)") }
    public static func height(_ h: CGFloat) -> PresentationDetent { PresentationDetent(id: "h\(h)") }
}
public enum PopoverAttachmentAnchor: Sendable {
    case rect(Anchor<CGRect>.Source), point(UnitPoint)
}
// Anchor: Preferences.swift
