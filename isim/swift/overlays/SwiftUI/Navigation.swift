// isim SwiftUI: lists, forms, navigation and toolbars.
import UIKit

// MARK: - Section, Form, List

public struct Section<Parent: View, Content: View, Footer: View>: View, _PrimitiveView {
    let header: Parent?, content: Content, footer: Footer?
    var isExpanded: Binding<Bool>? = nil          // Section(isExpanded:) (Lists+Styles.swift)
    init(header: Parent?, content: Content, footer: Footer?, isExpanded: Binding<Bool>? = nil) {
        self.header = header; self.content = content; self.footer = footer; self.isExpanded = isExpanded
    }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        let env = ctx.environment, look = env._listLook
        // header look: classic grouped lists use uppercase footnote text; plain lists bold text on a grey band; sidebars a large
        // bold title; from iOS 26 every style has a grey headline; .headerProminence(.increased) a title3 header
        let prominent = env.headerProminence == .increased, inList = env._inList
        let h = header.map { _resolve($0, ctx.child("header").with { e in
            e._inList = false
            if !inList { return }                       // in a stack or grid the header is drawn as it is
            if look.sidebar { e.font = e.font ?? .system(size: 20, weight: .bold); e._foreground = e._foreground ?? .primary }
            else if prominent { e.font = e.font ?? .title3.bold(); e._foreground = e._foreground ?? .primary }
            else if look.plainLike && !look.glassGrouped { e.font = e.font ?? .system(size: 15, weight: .semibold); e._foreground = e._foreground ?? .primary }
            else if look.glassGrouped {
                e.font = e.font ?? .headline
                e._foreground = e._foreground ?? .secondary
            }
            else { e.font = e.font ?? .footnote; e._foreground = e._foreground ?? .secondary; e._sectionHeader = true }
        }) }
        let f = footer.map { _resolve($0, ctx.child("footer").with { e in
            e._inList = false
            if inList { e.font = e.font ?? .footnote.leading(.tight); e._foreground = e._foreground ?? .secondary }
        }) }
        let expanded = isExpanded?.wrappedValue ?? true
        let rows = expanded ? _flatten([_resolve(content, ctx.child("rows"))]) : []
        let s = _SectionNode(path: ctx.path, header: h, footer: f, rows: rows)
        s.spacing = env._sectionSpacing
        s.expansion = isExpanded
        return s
    }
}
extension Section where Parent == EmptyView, Footer == EmptyView {
    public init(@ViewBuilder content: () -> Content) { header = nil; self.content = content(); footer = nil }
}
extension Section where Parent == Text, Footer == EmptyView {
    public init(_ titleKey: LocalizedStringKey, @ViewBuilder content: () -> Content) { header = Text(titleKey); self.content = content(); footer = nil }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, @ViewBuilder content: () -> Content) { header = Text(title); self.content = content(); footer = nil }
}
extension Section {
    public init(@ViewBuilder content: () -> Content, @ViewBuilder header: () -> Parent, @ViewBuilder footer: () -> Footer) {
        self.header = header(); self.content = content(); self.footer = footer()
    }
}
extension Section where Footer == EmptyView {
    public init(@ViewBuilder content: () -> Content, @ViewBuilder header: () -> Parent) { self.header = header(); self.content = content(); footer = nil }
}
extension Section where Parent == EmptyView {
    public init(@ViewBuilder content: () -> Content, @ViewBuilder footer: () -> Footer) { header = nil; self.content = content(); self.footer = footer() }
}

/// A section: in a List its header, rows and footer; in a stack (LazyVStack, ...) its views follow one another like a
/// group's (the header can stay pinned: Lazy+Pinned.swift).
final class _SectionNode: _Node {
    var header: _Node?, footer: _Node?
    var rows: [_Node]
    var disabled = false
    var spacing: CGFloat?                      // listSectionSpacing set on the section
    var expansion: Binding<Bool>?
    var topSeparatorHidden = false, bottomSeparatorHidden = false, separatorTint: Color?
    var containerValues: [_ContainerValueApply] = []      // Subviews.swift
    var placed = false                         // on its own, not spliced into a stack, grid or list
    init(path: String, header: _Node?, footer: _Node?, rows: [_Node]) {
        self.header = header; self.footer = footer; self.rows = rows
        super.init(path: path, children: rows)
    }
    /// header, rows and footer, as a stack sees them
    var spliced: [_Node] { [header].compactMap { $0 } + _flatten(rows) + [footer].compactMap { $0 } }
    // on its own (outside a List or a stack): like a VStack of its views
    override func sizeThatFits(_ p: _Proposal) -> CGSize { _stackSize(spliced, axis: .vertical, spacing: 8, p) }
    override func place(_ rect: CGRect) { frame = rect; placed = true; _stackPlace(spliced, axis: .vertical, spacing: 8, alignment: .center, in: rect, relative: true) }
    override func mountChildren(_ g: _Graph, in view: UIView) { for (i, c) in spliced.enumerated() { g.mount(c, in: view, order: i) } }
}

public struct Form<Content: View>: View, _PrimitiveView {
    let content: Content
    public init(@ViewBuilder content: () -> Content) { self.content = content() }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node { _makeList(content, ctx) }
}
public struct List<SelectionValue: Hashable, Content: View>: View, _PrimitiveView {
    let content: Content
    var _selection: _ListSelection? = nil          // List(selection:) (Lists+Editing.swift)
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node { _makeList(content, ctx.with { $0._listSelection = _selection }) }
}
extension List where SelectionValue == Never {
    public init(@ViewBuilder content: () -> Content) { self.content = content() }
}
public enum Visibility: Hashable, CaseIterable, Sendable { case automatic, visible, hidden }
public enum Prominence: Hashable, Sendable { case standard, increased }
public enum VerticalEdge: Int8, Sendable {
    case top, bottom
    public struct Set: OptionSet, Sendable {
        public let rawValue: Int8
        public init(rawValue: Int8) { self.rawValue = rawValue }
        public static let top = Set(rawValue: 1), bottom = Set(rawValue: 2)
        public static let all = Set(rawValue: 3)
    }
}
// list styles and row / section modifiers: Lists+Styles.swift

@MainActor func _makeList<C: View>(_ content: C, _ ctx: _Context) -> _Node {
    var look = ctx.environment._listLook
    let spacing = ctx.environment._sectionSpacing
    if look.glassGrouped { look.bodyLine = _bodyLine(min(ctx.environment.dynamicTypeSize, .xxxLarge)) }
    let inner = ctx.child("list").with { $0._inList = true; $0._listSelection = nil; $0._sectionSpacing = nil }
    let nodes = _flattenGroups([_resolve(content, inner)])
    // rows outside sections form implicit sections
    var sections: [_SectionNode] = []
    var loose: [_Node] = []
    func flush() { if !loose.isEmpty { sections.append(_SectionNode(path: ctx.path + "/implicit\(sections.count)", header: nil, footer: nil, rows: loose)); loose = [] } }
    for n in nodes { if let s = n as? _SectionNode { flush(); sections.append(s) } else { loose.append(n) } }
    flush()
    let level = ctx.nav
    level?.contentIsList = true
    level?.listColor = look.hidesBackground ? nil : look.background
    let node = _ListNode(path: ctx.path, sections: sections, level: level, graph: ctx.graph)
    node.look = look; node.listSpacing = spacing
    node.keyboardDismiss = ctx.environment._scrollOptions.keyboard
    node.extras = _listExtras(ctx)             // editing, selection, refresh (Lists+Editing.swift)
    return node
}

extension EnvironmentValues {
    var _sectionHeader: Bool { get { self[_SectionHeaderKey.self] } set { self[_SectionHeaderKey.self] = newValue } }
}
struct _SectionHeaderKey: EnvironmentKey { static var defaultValue: Bool { false } }

/// A list in one of UITableView's looks (inset grouped by default; `listStyle`: Lists+Styles.swift), rendered in a
/// UIScrollView: section cards of rows, headers and footers, separators.
final class _ListNode: _Node {
    let sections: [_SectionNode]
    weak var level: _NavLevel?
    weak var graph: _Graph?
    var look = _ListLook()
    var listSpacing: CGFloat?
    // layout results
    struct RowLayout { let node: _Node; let rect: CGRect; let contentRect: CGRect; let separatorLeading: CGFloat?; let section: Int; let card: Int; let options: _ListRowOptions; let last: Bool }
    var rows: [RowLayout] = []
    var cards: [CGRect] = []
    /// headers: the node and the band it sits in (plain lists: a full-width band that sticks to the top while its
    /// section scrolls by; sidebars: the tappable header row), and where the section ends
    var headers: [(node: _Node, band: CGRect, section: Int, end: CGFloat)] = []
    var footers: [(_Node, CGRect)] = []
    var largeTitleRect: CGRect?
    var searchRect: CGRect?
    var extras = _ListExtras()
    var contentHeight: CGFloat = 0
    var extraInsets = UIEdgeInsets.zero                     // from an enclosing safeAreaInset / safeAreaPadding
    var barInsets: UIEdgeInsets?                            // from the bars it runs under (_runUnderBars)
    var keyboardDismiss = 0                                 // scrollDismissesKeyboard (Scroll+Paging.swift)
    init(path: String, sections: [_SectionNode], level: _NavLevel?, graph: _Graph) {
        self.sections = sections; self.level = level; self.graph = graph
        super.init(path: path, children: [])
    }
    override var ignoresSafeArea: Bool { true }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { CGSize(width: p.width ?? 320, height: p.height ?? 480) }
    static let rowInset: CGFloat = 20
    var rowInset: CGFloat { look.sidebar ? 12 : look.glassWide ? _barMargin(frame.width) : _ListNode.rowInset }
    /// headers in a band of their own: plain lists pin it, sidebars toggle their section with it
    func banded(_ sec: _SectionNode) -> Bool { look.plainLike || look.sidebar || (look.sidebarCards && sec.expansion != nil) }
    override func place(_ rect: CGRect) { _inContainer(rect.size) { placeList(rect) } }
    func placeList(_ rect: CGRect) {
        frame = rect
        rows = []; cards = []; headers = []; footers = []; largeTitleRect = nil; searchRect = nil
        let W = rect.width, cardX = look.margin(W), cardW = W - 2 * cardX, titleX = _barMargin(W)
        let sectionGap: CGFloat = 35
        var y: CGFloat = 0
        if let lv = level, lv.showsLargeTitle {
            largeTitleRect = CGRect(x: titleX, y: lv.largeTitle.y + (_isimGlassLook && lv.subtitle != nil ? 3 : 0), width: W - 2 * titleX, height: lv.largeTitle.height)
            y = lv.expandedExtent + (!_isimGlassLook && lv.subtitle != nil ? 22 : 0)
        } else if look.glassGrouped, let level, look.grouped || look.sidebarCards {
            // Under an inline phone bar a headerless card gets the usual section gap. A section header
            // provides its own spacing. Both start below any search field and scopes added next.
            if sections.first?.header != nil { y = 0 }
            else { y = !_isimPad && !level.barHidden && !level.isLarge ? sectionGap : 18 }
        } else { y = look.plainLike ? 0 : 18 }
        if let search = level?.search {
            if !search.atBottom {                               // .searchable: the field under the title (_NavStackNode mounts it)
                let top = largeTitleRect == nil ? 0 : y
                searchRect = CGRect(x: 16, y: top + 1, width: W - 32, height: 36)
                y += _SearchConfig.room
            }
            if let sc = search.scopeNode {                      // searchScopes: the scope bar under it
                let mx = _isimGlassLook ? titleX : 16, s = sc.sizeThatFits(_Proposal(width: W - 2 * mx, height: nil))
                sc.place(CGRect(x: mx, y: y - 4, width: W - 2 * mx, height: s.height))
                y += s.height + 8
            }
        }
        // From iOS 26 rows start on whole pixels, their distance from the top of the first section rounded; `y` is that
        // distance, not rounded, and `top` where it is measured from.
        let top = look.glassGrouped ? y : 0
        if look.glassGrouped { y = 0 }
        let rowInset = self.rowInset, scale = look.glassGrouped ? _pixels : 1
        // On iOS 26 the disclosure indicator reserves 12 pt at the trailing edge plus a 10 pt gap to the label.
        let disclosureWidth: CGFloat = look.glassGrouped ? 22 : 20
        // whole pixels; a height that is some already stays as it is, to the last bit
        func onPixels(_ v: CGFloat) -> CGFloat { abs(v * scale - (v * scale).rounded()) < 1e-9 ? v : (v * scale - 1e-6).rounded(.up) / scale }
        func snapped(_ v: CGFloat) -> CGFloat { look.glassGrouped ? top + (v * scale + 0.5).rounded(.down) / scale : v }
        for (si, sec) in sections.enumerated() {
            // the gap before a section: listSectionSpacing (of the section before, or the list), else the style's
            if si > 0 {
                if let custom = sections[si - 1].spacing ?? listSpacing { y += custom }
                else if look.sidebar { y += 10 }
                else if look.plainLike && look.glassGrouped { y += sec.header == nil ? sectionGap : 22 }
                else if !look.plainLike { y += sec.header == nil ? sectionGap : (look.glassGrouped ? 27.5 : 22) }
            } else if sec.header != nil && (look.grouped || look.sidebarCards) {
                if look.glassGrouped && level != nil { y += look.plainLike ? 0 : 10 } else { y += 4 }
            }
            var headerIndex: Int?
            if let h = sec.header {
                let textW = cardW - 2 * rowInset - (sec.expansion != nil ? 24 : 0)
                var hs = h.sizeThatFits(_Proposal(width: textW, height: nil))
                if look.glassGrouped { hs.height = onPixels(hs.height) }
                if look.plainLike && look.glassGrouped {
                    let below: CGFloat = 10, band = CGRect(x: 0, y: top + y, width: W, height: max(hs.height + 10 + below, look.minHeaderHeight ?? 0))
                    h.place(CGRect(x: cardX + rowInset, y: band.height - below - hs.height, width: min(hs.width, textW), height: hs.height))
                    headerIndex = headers.count
                    headers.append((h, band, si, 0)); y += band.height
                } else if look.sidebarCards && sec.expansion != nil {
                    let band = CGRect(x: cardX, y: top + y, width: cardW, height: hs.height + (si == 0 ? 10 : 9))
                    h.place(CGRect(x: rowInset, y: 0, width: min(hs.width, textW), height: hs.height))
                    headers.append((h, band, si, 0)); y += band.height
                } else if look.plainLike || look.sidebar {
                    // a band the width of the list (plain) or of the rows (sidebar), the text inside it
                    let bandH = max(hs.height + (look.sidebar ? 16 : 12), look.minHeaderHeight ?? 0)
                    let band = CGRect(x: look.sidebar ? cardX : 0, y: y, width: look.sidebar ? cardW : W, height: bandH)
                    h.place(CGRect(x: look.sidebar ? rowInset : cardX + rowInset, y: (bandH - hs.height) / 2, width: min(hs.width, textW), height: hs.height))
                    headerIndex = headers.count
                    headers.append((h, band, si, 0)); y += bandH + (look.sidebar ? 2 : 0)
                } else {
                    let r = CGRect(x: cardX + rowInset, y: top + y, width: textW, height: max(hs.height, (look.minHeaderHeight ?? 0) - 7))
                    h.place(CGRect(x: r.minX, y: r.minY + r.height - hs.height, width: min(hs.width, r.width), height: hs.height))
                    headers.append((h, r, si, 0)); y += r.height; y += look.glassGrouped ? 10 : 7
                }
            }
            var cardTop = snapped(y)
            for (ri, row) in sec.rows.enumerated() {
                let opts = _listRowOptions(row)
                if let rs = look.rowSpacing, ri > 0 {            // listRowSpacing: every row is a card of its own
                    cards.append(CGRect(x: cardX, y: cardTop, width: cardW, height: snapped(y) - cardTop))
                    y += rs; cardTop = snapped(y)
                }
                let (lead, trail) = _rowEditInsets(row, extras)
                let li = opts.insets?.leading ?? rowInset, ti = opts.insets?.trailing ?? rowInset
                let vt = opts.insets?.top ?? look.rowPadding, vb = opts.insets?.bottom ?? look.rowPadding
                let contentW = max(0, cardW - li - ti - lead - trail)
                let labelW = row.rowAccessory == nil ? contentW : max(0, contentW - disclosureWidth)
                let s = row.sizeThatFits(_Proposal(width: labelW, height: nil))
                var h = max(look.minRowHeight, s.height + vt + vb)
                let filled = h == s.height + vt + vb
                if look.glassGrouped { h = onPixels(h) }
                let rr = CGRect(x: cardX, y: snapped(y), width: cardW, height: h)
                let middle = filled ? 0 : (h - vt - vb - s.height) / 2
                let cr = CGRect(x: li + lead, y: vt + middle, width: min(s.width, contentW), height: s.height)
                row.place(cr)
                rows.append(RowLayout(node: row, rect: rr, contentRect: cr, separatorLeading: _separatorLeading(row).map { $0 - _ListNode.rowInset + li },
                                      section: si, card: cards.count, options: opts, last: ri == sec.rows.count - 1))
                // (added one by one: cards often start on half a pixel, and what the sum loses then decides, as on the phone)
                if look.glassGrouped {
                    let content = onPixels(s.height)
                    y += vt; y += content; y += vb
                    if !filled { y += (h - vt - vb) - content }
                } else { y += h }
            }
            if !sec.rows.isEmpty { cards.append(CGRect(x: cardX, y: cardTop, width: cardW, height: snapped(y) - cardTop)) }
            if let f = sec.footer {
                y += look.plainLike ? 6 : look.glassGrouped ? 8 : 7
                let fs = f.sizeThatFits(_Proposal(width: cardW - 2 * rowInset, height: nil))
                let r = CGRect(x: cardX + rowInset, y: top + y, width: cardW - 2 * rowInset, height: fs.height)
                f.place(CGRect(x: r.minX, y: r.minY, width: min(fs.width, r.width), height: fs.height))
                footers.append((f, r)); y += fs.height + (look.plainLike ? 6 : 0)
            }
            if let hi = headerIndex { headers[hi].end = top + y }
        }
        contentHeight = top + y + (look.plainLike ? 0 : sectionGap)
    }
    override func mountView(_ g: _Graph) -> UIView {
        let sv = g.view(viewKey) { _SUIListScroll(frame: .zero) }
        sv.backgroundColor = look.background
        let drawerWasHidden = sv.level?.drawer?.bar?.isHidden == true
        sv.level = level
        let insets = extraInsets.adding(barInsets ?? .zero)
        // A short list still needs the full distance between the two search drawer stops.
        let drawer = largeTitleRect != nil && searchRect != nil && level?.search?.startsCollapsed == true
        let minimum = drawer ? frame.height - insets.top - insets.bottom + _SearchConfig.room : 0
        sv.contentSize = CGSize(width: frame.width, height: max(minimum, contentHeight))
        sv.contentInsetAdjustmentBehavior = barInsets == nil ? .automatic : .never
        sv.barInsets = barInsets ?? .zero
        sv.extraInsets = insets
        if drawer, let search = level?.search {
            if search.searching.wrappedValue || search.focus?.get() == true {
                if drawerWasHidden && sv._scrolledY > 0 { sv.contentOffset.y = -sv.adjustedContentInset.top }
            } else if g.fresh.contains(ObjectIdentifier(sv)), search.text.wrappedValue.isEmpty {
                sv.contentOffset.y = search.collapsed(_SearchConfig.room) - sv.adjustedContentInset.top
            }
        }
        sv.keyboardDismissMode = _keyboardDismissMode(keyboardDismiss)
        return sv
    }
    override func mountChildren(_ g: _Graph, in view: UIView) {
        guard let sv = view as? _SUIListScroll else { return }
        if let lt = largeTitleRect, let level, let title = level.title {
            let l = g.view(path + "|largeTitle") { UILabel() }
            l.text = title; l.font = level.largeTitle.font; l.textColor = .label
            l._setDirection(rtl: isRTL)
            if l.superview !== sv { sv.addSubview(l) }
            l.transform = .identity
            _fitBarLabel(l, lt, rtl: isRTL)
            sv.largeTitleBackground = level.mountTitleBackground(g, path, in: sv)
            sv.largeTitleBottom = level.expandedExtent; sv.largeTitle = l
        } else { sv.largeTitleBottom = 0; sv.largeTitle = nil; sv.largeTitleBackground?.removeFromSuperview() }
        sv.largeSubtitle = level?.mountSubtitle(g, path, in: sv, under: largeTitleRect, bar: 0, rtl: isRTL)
        sv.searchY = searchRect.map { $0.minY }
        sv._setBarStops(level, title: sv.largeTitleBottom)
        sv.syncTitle()
        let rowInset = self.rowInset, scale = _pixels, hair = 1 / scale
        // In a modern grouped list each row paints its own backing. Row origins
        // and heights snap independently, so a separator can straddle the list
        // background. The containing card supplies the common corner clip.
        let rowFill = look.glassGrouped && !look.plainLike ? look.cardColor : nil
        var firstRow = 0
        for (i, c) in cards.enumerated() {
            let card = g.view(path + "|card\(i)") { UIView() }
            card.backgroundColor = rowFill == nil ? look.cardColor : nil
            card.layer.cornerRadius = look.cornerRadius
            // Cards and rows are in the same order, even with a separate card per spaced row.
            var end = firstRow
            while end < rows.count, rows[end].card == i { end += 1 }
            let own = rows[firstRow..<end]
            firstRow = end
            card.isUserInteractionEnabled = own.first.map { !sections[$0.section].disabled } ?? true
            if _isimGlassLook {
                card.layer.cornerCurve = .continuous
                // every row has corners of its own: the card's have half the first and half the last row along the sides
                let rooms = [own.first, own.last].map { NSNumber(value: Double($0?.rect.height ?? 0) / 2) }
                card.layer.perform(NSSelectorFromString("_isim_setCornerRooms:"), with: rooms as NSArray)
            }
            card.clipsToBounds = true
            if card.superview !== sv { sv.addSubview(card) }
            card.frame = c
            // grouped lists: hairlines along the top and bottom of each section
            for (k, edge) in ["top", "bottom"].enumerated() {
                let key = path + "|card\(i)" + edge
                if look.kind == 2 && look.rowSpacing == nil {
                    let line = g.view(key) { UIView() }
                    line.backgroundColor = look.glassGrouped ? _glassSeparator : .separator
                    if line.superview !== sv { sv.addSubview(line) }
                    let thick = look.glassGrouped ? 1 : hair
                    line.frame = CGRect(x: 0, y: k == 0 ? c.minY : c.maxY - thick, width: c.width, height: thick)
                } else { g.views[key]?.removeFromSuperview(); g.views[key] = nil }
            }
        }
        var pins: [(UIView, CGFloat, CGFloat)] = []
        for (i, h) in headers.enumerated() {
            if banded(sections[h.section]) {
                let sec = sections[h.section]
                let band = g.view(path + "|hband\(i)") { _SUIControl(frame: .zero) }
                band.backgroundColor = look.plainLike && !_isimGlassLook ? .secondarySystemBackground : .clear
                band.pinnedColor = look.plainLike && _isimGlassLook && !look.hidesBackground ? look.background.withAlphaComponent(0.9) : nil
                band.isUserInteractionEnabled = !sec.disabled
                band.onPressed = { _ in }                       // no dimming
                band.accessibilityIdentifier = "list-header-\(h.section)"
                if band.superview !== sv { sv.addSubview(band) }
                band.frame = h.band
                g.mount(h.node, in: band, order: 0)
                // Section(isExpanded:): a chevron, the header toggles the section
                let chevKey = path + "|hchev\(i)"
                if let exp = sec.expansion {
                    band.action = { withAnimation(.easeInOut(duration: 0.25)) { exp.wrappedValue.toggle() } }
                    let iv = g.view(chevKey) { UIImageView() }
                    iv.image = UIImage(systemName: exp.wrappedValue ? "chevron.down" : "chevron.right", withConfiguration: UIImage.SymbolConfiguration(pointSize: 14, weight: .semibold))?._directed(isRTL)
                    iv.tintColor = look.sidebar || look.sidebarCards ? _accentUIColor() : .tertiaryLabel
                    if iv.superview !== band { band.addSubview(iv) }
                    let s = iv.image?.size ?? CGSize(width: 12, height: 12)
                    iv.frame = CGRect(x: h.band.width - rowInset - s.width - (look.plainLike ? look.margin(h.band.width) : 0), y: (h.band.height - s.height) / 2, width: s.width, height: s.height)._mirrored(isRTL, in: h.band.width)
                } else { band.action = nil; g.views[chevKey]?.removeFromSuperview(); g.views[chevKey] = nil }
                if look.plainLike { pins.append((band, h.band.minY, h.end)) }
            } else { g.mount(h.node, in: sv, order: 0) }
        }
        for (f, _) in footers { g.mount(f, in: sv, order: 0) }
        for (i, r) in rows.enumerated() {
            guard let card = g.views[path + "|card\(r.card)"] else { continue }
            let cardRect = cards[r.card]
            let rowView = g.view(path + "|row\(i)|" + r.node.path) { _SUIListRow(frame: .zero) }
            rowView.action = r.node.rowAction
            rowView.restingBackground = rowFill
            rowView.frame = CGRect(x: 0, y: r.rect.minY - cardRect.minY, width: r.rect.width, height: r.rect.height)
            rowView.layer.cornerRadius = look.sidebar ? 10 : 0
            if rowView.superview !== card { card.addSubview(rowView) }
            if let bg = r.options.background {                  // listRowBackground: behind the row's content
                bg.place(CGRect(origin: .zero, size: r.rect.size))
                g.mirrorRTL(bg, rtl: isRTL, width: r.rect.width)
                g.mount(bg, in: rowView, order: 0)
            }
            g.mount(r.node, in: rowView, order: 1)
            if let acc = r.node.rowAccessory, !extras.editing {
                let iv = g.view(path + "|acc\(i)") { UIImageView() }
                iv.image = UIImage(systemName: acc, withConfiguration: look.glassGrouped ? UIImage.SymbolConfiguration(pointSize: 17, weight: .semibold, scale: .small) : UIImage.SymbolConfiguration(pointSize: 14, weight: .semibold))?._directed(isRTL && acc == "chevron.right")
                iv.tintColor = .tertiaryLabel
                if iv.superview !== rowView { rowView.addSubview(iv) }
                let s = iv.image?.size ?? .zero
                // iOS 26 has a small semibold image 5/3 pt inside the row's content, on whole pixels, halves up (measured)
                iv.frame = CGRect(x: r.rect.width - (look.glassGrouped ? rowInset + 5 / 3 : 16) - s.width, y: look.glassGrouped ? ((r.rect.height - s.height) / 2 * scale - 0.51).rounded(.up) / scale : (r.rect.height - s.height) / 2, width: s.width, height: s.height)._mirrored(isRTL, in: r.rect.width)
            }
            _configureListRow(rowView, r.node, index: i, rowHeight: r.rect.height, list: self, g)
            if extras.editing, r.node.rowAccessory != nil { g.views[path + "|acc\(i)"]?.removeFromSuperview(); g.views[path + "|acc\(i)"] = nil }
            // the separator under this row: between rows of a section, and under each section's last row in plain lists;
            // none in sidebars or between spaced rows. listRowSeparator / listSectionSeparator hide it, their tints colour it
            let sepKey = path + "|sep\(i)"
            let next = i + 1 < rows.count && rows[i + 1].section == r.section ? rows[i + 1] : nil
            let sec = sections[r.section]
            var shown = !look.sidebar && look.rowSpacing == nil && (next != nil || (look.plainLike && (look.glassGrouped || i + 1 < rows.count)))
            if r.options.bottomSeparator == true || next?.options.topSeparator == true { shown = false }
            if r.options.bottomSeparator == false && !look.sidebar { shown = true }
            if next == nil && sec.bottomSeparatorHidden { shown = false }
            if shown {
                let sep = g.view(sepKey) { UIView() }
                sep.backgroundColor = (r.options.bottomTint ?? next?.options.topTint ?? sec.separatorTint)?.uiColor ?? (look.glassGrouped ? _glassSeparator : .separator)
                if sep.superview !== card { card.addSubview(sep) }
                func separatorX(_ guide: HorizontalAlignment) -> CGFloat? {
                    // Only measure explicit guides. Normal rows already have a text inset.
                    guard _containsGuide(r.node, horizontal: true, guide.id),
                          let x = _explicitGuide(r.node, r.contentRect.size, horizontal: true, guide.id),
                          x.isFinite else { return nil }
                    return min(r.rect.width, max(0, r.contentRect.minX + x))
                }
                let lead = separatorX(.listRowSeparatorLeading) ?? r.separatorLeading ?? r.options.insets?.leading ?? rowInset
                let line = look.glassGrouped ? 1 : hair, trail = look.glassGrouped ? r.options.insets?.trailing ?? rowInset : 0
                let end = separatorX(.listRowSeparatorTrailing) ?? (r.rect.width - trail)
                let bottom = look.glassGrouped && next?.card == r.card ? next!.rect.minY : r.rect.maxY      // rows start on whole pixels
                sep.frame = CGRect(x: lead, y: bottom - cardRect.minY - line, width: max(0, end - lead), height: line)._mirrored(isRTL, in: r.rect.width)
                card.bringSubviewToFront(sep)
            } else { g.views[sepKey]?.removeFromSuperview(); g.views[sepKey] = nil }
        }
        if let sc = level?.search?.scopeNode { g.mount(sc, in: sv, order: 0) }
        if extras.refresh != nil || sv.refresher != nil {                    // .refreshable
            let rd = sv.refresher ?? _RefreshDriver(); sv.refresher = rd; rd.attach(sv, extras.refresh)
        }
        sv.pins = pins.map { (v, top, end) in _PinnedView(view: v, host: sv, natural: top, size: v.bounds.height, start: top, end: end, rest: CGPoint(x: v.frame.minX, y: top)) }
        sv.scrollViewDidScroll(sv)
    }
}

/// The switch of a Toggle or the buttons of a Stepper, next to its label.
class _LabeledControlNode: _Node {
    /// the size it takes in a layout, and that of its view
    var layoutSize: CGSize { .zero }
    var viewSize: CGSize { layoutSize }
    /// how far the view reaches past the right of its place in the layout, mirrored or not (Graph.mirrorRTL)
    var overhang: CGFloat { viewSize.width - layoutSize.width }
    private var rowLabel: [_Node]?
    private var measuredLabel: (container: CGSize?, height: CGFloat)?
    /// From iOS 26, a labelled control in list content contributes the height of its label.
    /// Resolve the pair here so enclosing stacks can measure it even deep inside a row.
    /// The switch or stepper itself stays full size, centred over the label.
    func labeled(_ label: _Node, in ctx: _Context) -> _Node {
        if ctx.environment._inList, ctx.environment._listLook.glassGrouped { rowLabel = _flatten([label]) }
        return _StackNode(path: ctx.path, axis: .horizontal, spacing: nil, alignment: .center,
                          children: [label, _SpacerNode(path: ctx.path + "/sp", minLength: 8), self])
    }
    override func sizeThatFits(_ p: _Proposal) -> CGSize {
        guard let label = rowLabel else { return layoutSize }
        // The stack probes several widths. Its unwrapped label can still depend on an enclosing scroll view.
        let container = _containerSizes.last
        let height: CGFloat
        if let cached = measuredLabel, cached.container == container { height = cached.height }
        else {
            height = label.lazy.map { $0.sizeThatFits(.unspecified).height }.max() ?? 0
            measuredLabel = (container, height)
        }
        return CGSize(width: layoutSize.width, height: min(layoutSize.height, height))
    }
    override func place(_ rect: CGRect) {
        frame = rect
        if rowLabel != nil {                           // centred (snapToPixels puts it on a pixel)
            frame.size.height = layoutSize.height
            frame.origin.y += (rect.height - layoutSize.height) / 2
        }
        frame.size.width += overhang
    }
}
/// Where a placed row's first text starts, from the row's own leading edge.
@MainActor func _textLeading(_ n: _Node) -> CGFloat? {
    if n is _TextNode || n is _RichTextNode { return 0 }
    guard n is _StackNode || n.children.count == 1 else { return nil }
    for c in _flatten(n.children) { if let x = _textLeading(c) { return c.frame.minX + x } }
    return nil
}
/// Separator leading edge: from iOS 26's look on, the row's first text; before, the title of rows that start with a Label.
@MainActor func _separatorLeading(_ n: _Node) -> CGFloat? {
    if _isimGlassLook { return _textLeading(n).map { _ListNode.rowInset + $0 } }
    var node = n
    while true {
        if let s = node as? _StackNode, s.axis == .horizontal, let first = _flatten(s.children).first as? _FrameNode, first.width == 28 {
            return _ListNode.rowInset + 28 + s.spacing
        }
        if node.children.count == 1 { node = node.children[0] } else { return nil }
    }
}

/// A list row: highlights while pressed and runs the row action (Button / NavigationLink / Link rows).
class _SUIRowControl: UIControl {
    var action: (() -> Void)?
    var restingBackground: UIColor?
    override init(frame: CGRect) {
        super.init(frame: frame)
        // This control only expands the hit area. VoiceOver visits the content of the row.
        isAccessibilityElement = false
        addTarget(self, action: #selector(fire), for: .touchUpInside)
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    @objc func fire() { action?() }
    override var isHighlighted: Bool { didSet { backgroundColor = isHighlighted && action != nil ? .systemGray4 : restingBackground } }
    override func hitTest(_ point: CGPoint, with event: UIEvent?) -> UIView? {
        guard !isHidden, isUserInteractionEnabled, self.point(inside: point, with: event) else { return nil }
        // interactive content (text fields, controls) inside the row gets the touch; otherwise the row does
        if let inner = super.hitTest(point, with: event), inner !== self, inner is UITextField || inner is UISwitch || (inner is UIControl && action == nil) { return inner }
        return action != nil ? self : super.hitTest(point, with: event)
    }
}

/// The list's scroll view: keeps the focused field above the keyboard and reports scrolling
/// to the navigation bar (large title -> inline title).
final class _SUIListScroll: UIScrollView, UIScrollViewDelegate {
    var level: _NavLevel?
    var refresher: _RefreshDriver?
    func scrollViewDidEndDragging(_ s: UIScrollView, willDecelerate d: Bool) { refresher?.endDragging(s) }
    /// horizontal drags on swipeable rows and reorder drags go to the rows (Lists+Editing.swift)
    override func gestureRecognizerShouldBegin(_ g: UIGestureRecognizer) -> Bool { g === panGestureRecognizer ? _listShouldBeginPan(self, g) : true }
    var largeTitleBottom: CGFloat = 0
    weak var largeTitle: UIView?
    weak var largeTitleBackground: UIView?
    weak var largeSubtitle: UIView?
    var searchY: CGFloat?                       // where the search field stands under the bar
    var barInsets = UIEdgeInsets.zero
    var keyboardOverlap: CGFloat = 0
    /// safeAreaInset / safeAreaPadding around the list: its rows scroll out from under them
    var extraInsets = UIEdgeInsets.zero { didSet { if extraInsets != oldValue { applyInsets() } } }
    func applyInsets() {
        let i = UIEdgeInsets(top: extraInsets.top + (refresher?.refreshing == true ? 50 : 0), left: extraInsets.left,
                             bottom: max(extraInsets.bottom, keyboardOverlap), right: extraInsets.right)
        _setInsets(i)
        verticalScrollIndicatorInsets = extraInsets
    }
    private var observers: [NSObjectProtocol] = []
    override init(frame: CGRect) {
        super.init(frame: frame)
        delegate = self
        alwaysBounceVertical = true
        let nc = NotificationCenter.default
        let token = nc.addObserver(forName: UIResponder.keyboardWillChangeFrameNotification, object: nil, queue: nil, using: { [weak self] (n: NSNotification) in
            let info = n.userInfo
            let value = info?[UIResponder.keyboardFrameEndUserInfoKey] as? NSValue
            let end: CGRect = value?.cgRectValue ?? CGRect.zero
            MainActor.assumeIsolated { self?.keyboardChanged(end) }
        })
        observers.append(token)
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    func keyboardChanged(_ end: CGRect) {
        guard let w = window else { return }
        let mine = convert(bounds, to: nil)
        let overlap = end.isEmpty || end.minY >= UIScreen.main.bounds.height ? 0 : max(0, mine.maxY + w.frame.minY - end.minY)
        keyboardOverlap = overlap
        applyInsets()
        if overlap > 0, let field = firstResponderField(in: self) {
            let r = field.convert(field.bounds, to: self).insetBy(dx: 0, dy: -12)
            scrollRectToVisible(r, animated: false)
        }
        layoutIfNeeded()
    }
    func firstResponderField(in v: UIView) -> UIView? {
        if v.isFirstResponder { return v }
        for s in v.subviews { if let f = firstResponderField(in: s) { return f } }
        return nil
    }
    /// plain lists: section headers that stick to the top while their section scrolls by
    var pins: [_PinnedView] = []
    func scrollViewDidScroll(_ s: UIScrollView) {
        refresher?.scrolled(s)
        _applyPins(pins, in: s, horizontal: false)
        syncTitle()
    }
    /// the bar's inline title (and its background) follow this list's offset: shown once the large title is under the
    /// bar. Also on mounting, so a list that replaced another (rebuilt by `.id`, at its top) does not keep the old
    /// one's scrolled state (#776)
    func syncTitle() {
        let offset = contentOffset.y + adjustedContentInset.top
        // a search field under the title goes first; the title stays where it is meanwhile
        let gone = level?.search?.collapsed(offset) ?? 0, past = offset - gone > (largeTitleBottom > 0 ? (level?.largeTitle.extent ?? largeTitleBottom) - 8 : 1)
        level?.scrolledPastTitle = past
        for v in [largeTitle, largeSubtitle] {
            v?.transform = CGAffineTransform(translationX: 0, y: gone)
            v?.alpha = barInsets.top > 0 && past ? 0 : 1         // (it would show through the glass bar)
        }
        // the fill always starts at the bar's lower edge, also while pulled down or refreshing, and never lies under the bar
        let top = contentOffset.y + barInsets.top
        largeTitleBackground?.frame = CGRect(x: 0, y: top, width: bounds.width, height: max(0, gone + largeTitleBottom - top))
        if let searchY { level?.drawer?.scrolled(offset, gone: gone, from: searchY, title: largeTitleBottom) }
        level?.bar?.setTitleOffset(offset - gone)
        if let bar = level?.bar, bar.scrolled != past { bar.scrolled = past; bar.update() }
    }
}

// MARK: - LabeledContent, Toggle

public struct LabeledContent<Label: View, Content: View>: View, _PrimitiveView {
    let label: Label, content: Content
    public init(@ViewBuilder content: () -> Content, @ViewBuilder label: () -> Label) { self.label = label(); self.content = content() }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        // labeledContentStyle: the style's body with the label and content (Styles+Containers.swift)
        if let style = ctx.environment._labeledContentStyle {
            let label = self.label, content = self.content
            let config = LabeledContentStyleConfiguration(label: .init(make: { _resolve(label, $0) }), content: .init(make: { _resolve(content, $0) }))
            return _resolve(style.make(config), ctx.child("lcstyle").with { $0._labeledContentStyle = nil })
        }
        let l = _resolve(label, ctx.child("label"))
        let c = _resolve(content, ctx.child("content").with { $0._foreground = $0._foreground ?? .secondary })
        return _StackNode(path: ctx.path, axis: .horizontal, spacing: nil, alignment: .center,
                          children: [l, _SpacerNode(path: ctx.path + "/spacer", minLength: 8), c])
    }
}
extension LabeledContent where Label == Text {
    public init(_ titleKey: LocalizedStringKey, @ViewBuilder content: () -> Content) {
        self.init(content: content) { Text(titleKey) }
    }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, @ViewBuilder content: () -> Content) {
        self.init(content: content) { Text(title) }
    }
}
extension LabeledContent where Label == Text, Content == Text {
    public init<S: StringProtocol>(_ titleKey: LocalizedStringKey, value: S) { self.label = Text(titleKey); self.content = Text(value) }
    @_disfavoredOverload public init<S1: StringProtocol, S2: StringProtocol>(_ title: S1, value: S2) { self.label = Text(title); self.content = Text(value) }
}

public struct Toggle<Label: View>: View, _PrimitiveView {
    let isOn: Binding<Bool>, label: Label
    public init(isOn: Binding<Bool>, @ViewBuilder label: () -> Label) { self.isOn = isOn; self.label = label() }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        if let styled = _styledToggle(label, isOn, ctx) { return styled }      // .toggleStyle (Styles.swift)
        let sw = _SwitchNode(path: ctx.path + "/switch", isOn: isOn, tint: ctx.environment._tint, enabled: ctx.environment.isEnabled)
        if ctx.environment._labelsHidden { return sw }
        let l = _resolve(label, ctx.child("label"))
        let name = _accessibilityTexts(l).joined(separator: ", ")
        if !name.isEmpty {
            sw.accessibilityLabel = name
            // Keep specifically identified or interactive labels as independent elements.
            if l is _TextNode, l.accessibilityIdentifier == nil, l.accessibilityApply.isEmpty {
                l.accessibilityApply.append { $0.isAccessibilityElement = false }
            }
        }
        return sw.labeled(l, in: ctx)
    }
}
extension Toggle where Label == Text {
    public init(_ titleKey: LocalizedStringKey, isOn: Binding<Bool>) { self.init(isOn: isOn) { Text(titleKey) } }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, isOn: Binding<Bool>) { self.init(isOn: isOn) { Text(title) } }
}
final class _SwitchNode: _LabeledControlNode {
    let isOn: Binding<Bool>, tint: Color?, enabled: Bool
    init(path: String, isOn: Binding<Bool>, tint: Color?, enabled: Bool = true) { self.isOn = isOn; self.tint = tint; self.enabled = enabled; super.init(path: path, children: []) }
    override var layoutSize: CGSize { _isimGlassLook ? CGSize(width: 61, height: 28) : CGSize(width: 51, height: 31) }
    override var viewSize: CGSize { _isimGlassLook ? CGSize(width: 63, height: 28) : layoutSize }     // (the iOS 26 switch reaches 2 pt past its layout width)
    override func mountView(_ g: _Graph) -> UIView {
        let s = g.view(viewKey) { _SUISwitch(frame: .zero) }
        s.binding = isOn
        if s.isOn != isOn.wrappedValue { s.isOn = isOn.wrappedValue }
        if let t = tint { s.onTintColor = t.uiColor }
        if s.isEnabled != enabled { s.isEnabled = enabled }
        s.transform = isRTL ? CGAffineTransform(scaleX: -1, y: 1) : .identity      // on is on the left (UISwitch draws one direction)
        return s
    }
}
final class _SUISwitch: UISwitch {
    var binding: Binding<Bool>?
    override init(frame: CGRect) { super.init(frame: frame); addTarget(self, action: #selector(changed), for: .valueChanged) }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    @objc func changed() { binding?.wrappedValue = isOn }
}

// MARK: - Navigation

public enum NavigationBarItem {
    public enum TitleDisplayMode: Sendable { case automatic, inline, large }
}

/// Per navigation level: title, display mode, toolbar items (filled in while the level's content evaluates).
@MainActor final class _NavLevel {
    var title: String?
    /// navigationSubtitle (iOS 26): under the large title, and under the inline title in the bar
    var subtitle: String?
    var displayMode: NavigationBarItem.TitleDisplayMode = .automatic
    var toolbar: [(ToolbarItemPlacement, _Node)] = []
    var contentIsList = false
    var listColor: UIColor?                  // the list's background (listStyle, scrollContentBackground)
    var scrolledPastTitle = false
    var scrollKey: String?                   // the scroll view under the bar (_runUnderBars)
    // Navigation+More.swift / Search.swift
    var destinations: [_NavDestination] = []
    var barVisibility = Visibility.automatic
    var barHidden: Bool {
        if barVisibility != .automatic { return barVisibility == .hidden }
        // An empty root has no navigation bar to reserve space for; items at the bottom or above the keyboard are not in it.
        return _isimGlassLook && index == 0 && title == nil && subtitle == nil && toolbar.allSatisfy { $0.0.isBottom || $0.0 == .keyboard } &&
            search == nil && titleMenu == nil && barBackground == nil && barBackgroundVisibility != .visible
    }
    var barBackground: Color?
    var barBackgroundVisibility: Visibility = .automatic
    func barFill(scrolled: Bool) -> UIColor? {
        guard barBackgroundVisibility != .hidden else { return nil }
        // With glass, specifying a style alone leaves the bar clear at the scroll edge.
        guard barBackgroundVisibility == .visible || scrolled || !_isimGlassLook && barBackground != nil else { return nil }
        return barBackground?.uiColor ?? UIColor.systemBackground.withAlphaComponent(0.94)
    }
    var barScheme: ColorScheme?
    var search: _SearchConfig?
    weak var drawer: _SearchDrawer?
    /// what the large title and a search field under it take of content that is not a list
    var titleRoom: CGFloat { (showsLargeTitle ? expandedExtent : 0) + (search?.atBottom == false ? _SearchConfig.room : 0) }
    /// the search field at the bottom, alone or among the items there: how much it takes above the safe area
    func bottomRoom(_ safe: CGFloat) -> CGFloat { hasBottomBar ? 49 : search?.atBottom == true ? (safe > 0 ? 52 : 49) : 0 }
    // NavigationTransitions.swift: back button, title menu, toolbar role, bottom bar, push transition
    var backHidden = false
    var titleMenu: (() -> UIMenu)?
    var role = 0
    var bottomBarHidden = false
    var bottomBarBackground: Color?
    var transition: _NavTransition = .push
    var edgeTop = 0, edgeBottom = 0          // scrollEdgeEffectStyle: 0 automatic, 1 hard, 2 soft, 3 hidden
    var minimizeBottom = 0                   // toolbarMinimizationBehavior for the bottom bar: 2 on scroll down, 3 on scroll up
    var minimizeTop = 0                      //   … and for the navigation bar
    var hasBottomBar: Bool { !bottomBarHidden && toolbar.contains { $0.0.isBottom } }
    var hasPrincipal: Bool { toolbar.contains { $0.0.id == 1 } }
    let index: Int
    weak var bar: _SUINavBar?
    var registry: _NavRegistry?
    var linkDestinations: [String: AnyView] = [:]
    var pushValue: ((AnyHashable) -> Void)?
    let push: (String, AnyView) -> Void
    init(index: Int, push: @escaping (String, AnyView) -> Void) { self.index = index; self.push = push }
    var isLarge: Bool { displayMode == .large || (displayMode == .automatic && index == 0) }
    var titleSize = DynamicTypeSize.large    // the stack's text size, which its bar follows
    lazy var largeTitle = _LargeTitle(titleSize)
    var showsLargeTitle: Bool { isLarge && title != nil && !barHidden }
    /// how far the large title, with its subtitle on glass, reaches below the bar
    var expandedExtent: CGFloat { largeTitle.extent + (_isimGlassLook && subtitle != nil ? 19 + 1.0 / 3 : 0) }

    /// A forced background extends behind the expanded title, in a view of its own: the bar's buttons, hit testing and
    /// the search field keep their frames. It is sized with the scroll offset (syncTitle, sizeTitleBackground).
    func mountTitleBackground(_ g: _Graph, _ path: String, in host: UIView) -> UIView? {
        let key = path + "|largeTitleBackground"
        guard _isimGlassLook, barBackgroundVisibility == .visible else { g.views[key]?.removeFromSuperview(); return nil }
        let fill = g.view(key) { UIView() }
        fill.isUserInteractionEnabled = false
        fill.backgroundColor = barFill(scrolled: false)
        if fill.superview !== host { host.insertSubview(fill, at: 0) }
        return fill
    }
    /// The subtitle under the large title, which takes the rect `title` of `host` below the bar's lower edge at `bar`.
    func mountSubtitle(_ g: _Graph, _ path: String, in host: UIView, under title: CGRect?, bar: CGFloat, rtl: Bool) -> UIView? {
        let key = path + "|largeSubtitle"
        guard let title, let subtitle else { g.views[key]?.removeFromSuperview(); g.views[key] = nil; return nil }
        let l = g.view(key) { UILabel() }
        l.text = subtitle; l.font = _isimGlassLook ? .systemFont(ofSize: 11, weight: .medium) : .systemFont(ofSize: 15); l.textColor = .secondaryLabel
        l.accessibilityIdentifier = "isim-nav-subtitle"
        l._setDirection(rtl: rtl)
        if l.superview !== host { host.addSubview(l) }
        l.transform = .identity                                  // (it may be mounted again while scrolled)
        let y = bar + largeTitle.extent
        let band = _isimGlassLook ? CGRect(x: title.minX, y: y - 7 + (_isimPad ? 2 : 0), width: title.width, height: 40.0 / 3) : CGRect(x: title.minX, y: y - 4, width: title.width, height: 20)
        _fitBarLabel(l, band, rtl: rtl)
        return l
    }
}

/// A pushed NavigationLink destination: keeps the link's structural path so later renders refresh it from the
/// re-evaluated source level, while retaining the last resolved view if the link leaves the tree.
@MainActor final class _NavLinkEntry {
    let sourcePath: String
    let sourceLevel: Int
    var view: AnyView
    init(sourcePath: String, sourceLevel: Int, view: AnyView) {
        self.sourcePath = sourcePath
        self.sourceLevel = sourceLevel
        self.view = view
    }
}
enum _NavEntry { case view(_NavLinkEntry), value(AnyHashable) }
@MainActor final class _NavState: _AnyStorage { var stack: [_NavEntry] = [] }
/// navigationDestination(for:) builders, per stack (registered while the root level evaluates)
@MainActor final class _NavRegistry { var builders: [ObjectIdentifier: (Any) -> AnyView] = [:] }

public struct NavigationPath: Equatable {
    var elements: [AnyHashable] = []
    public init() {}
    public init<S: Sequence>(_ elements: S) where S.Element: Hashable { self.elements = elements.map { AnyHashable($0) } }
    public var count: Int { elements.count }
    public var isEmpty: Bool { elements.isEmpty }
    public mutating func append<V: Hashable>(_ value: V) { elements.append(AnyHashable(value)) }
    public mutating func removeLast(_ k: Int = 1) { elements.removeLast(k) }
}

public struct NavigationStack<Root: View>: View, _PrimitiveView {
    let root: Root
    let pathGet: (() -> [AnyHashable])?
    let pathSet: (([AnyHashable]) -> Void)?
    public init(@ViewBuilder root: () -> Root) { self.root = root(); pathGet = nil; pathSet = nil }
    public init<D: Hashable>(path: Binding<[D]>, @ViewBuilder root: () -> Root) {
        self.root = root()
        pathGet = { path.wrappedValue.map { AnyHashable($0) } }
        pathSet = { v in path.wrappedValue = v.compactMap { $0.base as? D } }
    }
    public init(path: Binding<NavigationPath>, @ViewBuilder root: () -> Root) {
        self.root = root()
        pathGet = { path.wrappedValue.elements }
        pathSet = { v in var p = NavigationPath(); p.elements = v; path.wrappedValue = p }
    }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        let key = ctx.path + "#nav"
        let state = ctx.graph.storage[key] as? _NavState ?? _NavState()
        ctx.graph.storage[key] = state
        ctx.graph.usedKeys.insert(key)
        let g = ctx.graph
        let registry = _NavRegistry()
        // entries: values from the bound path (if any), then views pushed by NavigationLink(destination:)
        let pathSet = self.pathSet, pathGet = self.pathGet
        let bound = pathGet?() ?? []
        let hasPath = pathGet != nil
        let entries: [_NavEntry] = bound.map { .value($0) } + state.stack.filter { if case .view = $0 { return true }; return !hasPath }
        func push(_ e: _NavEntry) {
            if case .value(let v) = e, let set = pathSet, let get = pathGet { set(get() + [v]) }
            else { state.stack.append(e) }
            g.invalidate()
        }
        func popTo(_ count: Int) {           /* keep `count` entries */
            var remaining = count
            if let set = pathSet, let get = pathGet {
                let values = get()
                if remaining <= values.count { set(Array(values.prefix(remaining))); state.stack.removeAll { if case .view = $0 { return true }; return false } }
                else { remaining -= values.count; let views = state.stack; state.stack = Array(views.prefix(remaining)) }
            } else { state.stack = Array(state.stack.prefix(remaining)) }
            g.invalidate()
        }
        var levels: [_NavLevel] = []
        var nodes: [_Node] = []
        // levels: the root, then path / pushed entries; a level with a presented navigationDestination(isPresented:)
        // or (item:) is followed by that destination (Navigation+More.swift)
        var i = 0, consumed = 0
        var pending: _NavDestination? = nil
        var popActions: [Int: () -> Void] = [:]
        while true {
            let levelIndex = i
            let level = _NavLevel(index: levelIndex) { source, v in
                push(.view(_NavLinkEntry(sourcePath: source, sourceLevel: levelIndex, view: v)))
            }
            level.registry = registry
            level.titleSize = ctx.environment.dynamicTypeSize
            level.pushValue = { v in push(.value(v)) }
            if i > 0, let prev = levels.last, prev.displayMode == .large, level.displayMode == .automatic { level.displayMode = .large }
            let lctx = _Context(graph: g, path: ctx.path + "/L\(i)", environment: ctx.environment, nav: level)
            lctx.environment.isPresented = i > 0
            let node: _Node
            if i == 0, let outer = ctx.environment._outerSearch { outer.taken = true; level.search = outer.config }
            lctx.environment._outerSearch = nil
            if i == 0 { node = _resolve(root, lctx) }
            else if let d = pending {
                pending = nil
                // A binding can decline the write. Re-evaluate even if
                // no state changed so a completed swipe can settle back.
                let close = { [weak g, pop = d.pop] in
                    pop()
                    g?.invalidate()
                }
                popActions[i] = close
                lctx.environment.dismiss = DismissAction(action: close)
                node = _resolve(d.view, lctx)
            } else {
                let keep = consumed
                popActions[i] = { popTo(keep) }
                lctx.environment.dismiss = DismissAction { popTo(keep) }
                switch entries[consumed] {
                case .view(let entry):
                    let view: AnyView
                    if entry.sourceLevel < levels.count, let fresh = levels[entry.sourceLevel].linkDestinations[entry.sourcePath] {
                        view = fresh
                        if !g.measuring { entry.view = fresh }
                    } else {
                        view = entry.view
                    }
                    node = _resolve(view, lctx)
                case .value(let v):
                    if let b = registry.builders[ObjectIdentifier(type(of: v.base))] { node = _resolve(b(v.base), lctx) }
                    else { print("isim SwiftUI: no navigationDestination for \(type(of: v.base))"); node = _resolve(EmptyView(), lctx) }
                }
                consumed += 1
            }
            // An empty subtitle clears an inner modifier but takes no space in either title mode.
            // Resolve the whole level first so the inner modifier cannot supply it again.
            if level.subtitle?.isEmpty == true { level.subtitle = nil }
            levels.append(level); nodes.append(node)
            if let d = level.destinations.first(where: { $0.isPresented }) { pending = d; i += 1; continue }
            if consumed < entries.count { i += 1; continue }
            break
        }
        for level in levels { level.linkDestinations.removeAll() }
        let topIndex = levels.count - 1
        let node = _NavStackNode(path: ctx.path, levels: levels, nodes: nodes, pop: { popActions[topIndex]?() })
        node.safeTop = g.safeArea.top; node.safeBottom = g.safeArea.bottom
        return node
    }
}
extension View {
    public func navigationDestination<D: Hashable, C: View>(for data: D.Type, @ViewBuilder destination: @escaping (D) -> C) -> some View {
        _modify { ctx, c in
            ctx.nav?.registry?.builders[ObjectIdentifier(D.self)] = { any in AnyView(destination(any as! D)) }
            return _resolve(c, ctx.child("nd"))
        }
    }
}
extension NavigationLink where Destination == Never {
    public init<P: Hashable>(value: P?, @ViewBuilder label: () -> Label) { self.label = label(); self.destination = nil; self.value = value.map { AnyHashable($0) } }
}
extension NavigationLink where Destination == Never, Label == Text {
    public init<P: Hashable>(_ titleKey: LocalizedStringKey, value: P?) { self.init(value: value) { Text(titleKey) } }
    @_disfavoredOverload public init<S: StringProtocol, P: Hashable>(_ title: S, value: P?) { self.init(value: value) { Text(title) } }
}
/// NavigationView: same as a NavigationStack on iPhone.
public struct NavigationView<Content: View>: View, _PrimitiveView {
    let content: Content
    public init(@ViewBuilder content: () -> Content) { self.content = content() }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node { NavigationStack { content }._makeNode(ctx) }
}

/// On glass the large title and subtitle occupy their own line boxes, aligned to the leading margin.
@MainActor func _fitBarLabel(_ l: UILabel, _ r: CGRect, rtl: Bool) {
    guard _isimGlassLook else { l.frame = r; return }
    let w = l.sizeThatFits(CGSize(width: CGFloat.greatestFiniteMagnitude, height: r.height)).width
    l.textAlignment = w <= r.width ? .left : .natural
    l.frame = w <= r.width ? CGRect(x: rtl ? r.maxX - w : r.minX, y: r.minY, width: w, height: r.height) : r
}
extension UIScrollView {
    /// a drag never leaves a large title halfway under the bar (UIScrollView.m)
    /// or a search field above it halfway through leaving
    func _setBarStops(_ level: _NavLevel?, title: CGFloat) {
        let search = level?.search?.collapsed(.greatestFiniteMagnitude) ?? 0
        let stops = [search, search + title].filter { $0 > 0 }.map { NSNumber(value: Double($0)) }
        _ = perform(NSSelectorFromString("_isim_setBarStops:"), with: stops as NSArray)
    }
}
/// The leading and trailing margin of large titles and inset grouped lists.
@MainActor func _barMargin(_ width: CGFloat) -> CGFloat { _isimGlassLook && !_isimPad && width < 414 ? 16 : 20 }
/// iOS 26 draws the large title a little higher in its 52 points.
@MainActor var _largeTitleShift: CGFloat { _isimGlassLook && !_isimPad ? -2 : 0 }
/// A large title's font and its place under the bar's buttons. On an iPhone with iOS 26 it follows the text size: the
/// baseline stands 36 points down, or as far as the ascender needs, and the bar ends 16 points below it.
@MainActor struct _LargeTitle {
    var font = UIFont.systemFont(ofSize: 34, weight: .bold)
    var y = _largeTitleShift, height: CGFloat = 52, extent: CGFloat = 52
    init(_ size: DynamicTypeSize) {
        guard _isimGlassLook, !_isimPad else { return }
        font = .systemFont(ofSize: Font.largeTitle.uiFont(size).pointSize, weight: .bold)
        let baseline = max(36, font.ascender)
        func snapped(_ v: CGFloat) -> CGFloat { (v * _pixels).rounded() / _pixels }
        height = _RichTextNode.up(font.lineHeight)
        y = snapped(baseline - font.ascender)
        extent = snapped(baseline + 16)
    }
}

/// A search field under the title of a navigation level: it loses its height as the content starts to scroll, before the
/// title moves, or stays under the bar with displayMode: .always.
@MainActor final class _SearchDrawer: _AnyStorage {
    weak var bar: _SUISearchBar?
    weak var level: _NavLevel?
    var config: _SearchConfig?
    var top: CGFloat = 0, width: CGFloat = 0
    var last: (CGFloat, CGFloat, CGFloat) = (0, 0, 0)
    let fade = _SUIEdgeFadeView(frame: .zero)
    /// y: how far the content is scrolled, gone: how much of the drawer that took, from: the field's place under the bar
    func scrolled(_ y: CGFloat, gone: CGFloat, from: CGFloat, title: CGFloat) {
        last = (y, from, title)
        guard let bar, let config else { return }
        let height = max(0, 36 - gone), moved = config.always ? min(y, title) : y - gone
        bar.frame = CGRect(x: 16, y: top + from - moved, width: width - 32, height: height)
        bar.shrink(to: height)
        edge()
    }
    /// the bar's fade goes on behind a field that stays
    func edge() {
        guard let bar, let host = bar.superview, let level, config?.always == true, _isimGlassLook else { fade.removeFromSuperview(); return }
        if fade.superview !== host { host.insertSubview(fade, belowSubview: bar) }
        let f = CGRect(x: 0, y: 0, width: width, height: top + _SearchConfig.room)
        if fade.frame != f { fade.frame = f; fade.setNeedsDisplay() }
        fade.color = level.contentIsList ? level.listColor ?? .systemBackground : .systemBackground
        fade.isHidden = !(level.bar?.scrolled ?? false) || level.edgeTop == 3
    }
}

final class _NavStackNode: _Node {
    let levels: [_NavLevel], nodes: [_Node], pop: () -> Void
    init(path: String, levels: [_NavLevel], nodes: [_Node], pop: @escaping () -> Void) {
        self.levels = levels; self.nodes = nodes; self.pop = pop
        super.init(path: path, children: [nodes.last!])
    }
    override var ignoresSafeArea: Bool { true }
    var top: _NavLevel { levels.last! }
    /// the bar's title and buttons take its first 44 points; from iOS 26 it is taller on iPhone
    static let itemHeight: CGFloat = 44
    var barHeight: CGFloat { _isimGlassLook && !_isimPad ? 54 : _NavStackNode.itemHeight }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { CGSize(width: p.width ?? 320, height: p.height ?? 480) }
    var safeTop: CGFloat = 0, safeBottom: CGFloat = 0
    override func place(_ rect: CGRect) {
        frame = rect
        for (i, content) in nodes.enumerated() { placeLevel(content, levels[i], rect) }
        for (placement, item) in self.top.toolbar {
            let wide = placement.isBottom || placement == .keyboard
            let s = item.sizeThatFits(_Proposal(width: wide ? rect.width - 32 : 200, height: _NavStackNode.itemHeight))
            item.place(CGRect(origin: .zero, size: CGSize(width: min(s.width, wide ? rect.width - 32 : 1e6), height: s.height)))
        }
    }
    func placeLevel(_ content: _Node, _ level: _NavLevel, _ rect: CGRect) {
        let top = safeTop + (level.barHidden ? 0 : barHeight)
        let room = level.bottomRoom(safeBottom), bottomBar: CGFloat = room > 0 ? room + safeBottom : 0         // .toolbar { ToolbarItem(placement: .bottomBar) }, .searchable
        // the stack's content area is the container of containerRelativeFrame
        _inContainer(CGSize(width: rect.width, height: rect.height - top - max(safeBottom, bottomBar))) { placeContent(content, level, rect, top: top, bottomBar: bottomBar) }
    }
    func placeContent(_ content: _Node, _ level: _NavLevel, _ rect: CGRect, top: CGFloat, bottomBar: CGFloat) {
        if content.ignoresSafeArea {
            content.place(CGRect(x: 0, y: top, width: rect.width, height: rect.height - top - bottomBar))
        } else {
            // non-list content: large title above it, the rest inside the safe area
            let titleH = level.titleRoom
            let area = CGRect(x: 0, y: top + titleH, width: rect.width, height: rect.height - top - titleH - max(safeBottom, bottomBar))
            // like SwiftUI: the content is centered in the space below the bar (and large title), also when it is larger
            content.place(_align(_sizeIn(area.size, content), in: area, .center))
        }
    }
    override func mountView(_ g: _Graph) -> UIView {
        let v = g.view(viewKey) { _SUINavStackView(frame: .zero) }
        v.backgroundColor = .systemBackground
        return v
    }
    override func mountChildren(_ g: _Graph, in view: UIView) {
        let sv = view as? _SUINavStackView
        let newTop = nodes.count - 1, oldTop = sv?.shownTop ?? -1
        // a pop: a picture of the leaving level slides out (its views go away with this render)
        var leaving: (UIView, _NavTransition)?
        if let sv, oldTop > newTop, view.window != nil, let old = sv.levelViews[oldTop], old.superview === view, !old.isHidden,
           let snap = old.snapshotView(afterScreenUpdates: false) {
            snap.frame = old.frame             // UIView.frame already includes the edge drag's translation
            leaving = (snap, sv.transitions[oldTop] ?? .push)
        }
        sv?.prepareTransition(to: newTop, leaving: leaving != nil, canPop: newTop > 0 && !top.backHidden)
        // every level stays mounted (scroll positions, text fields keep their state); only the top one shows
        for (i, node) in nodes.enumerated() {
            let container = g.view(path + "|level\(i)") { _PassthroughView() }
            if container.superview !== view { view.addSubview(container) } else { view.bringSubviewToFront(container) }
            if !(sv?.animating.contains(i) ?? false) {
                container.transform = .identity; container.alpha = 1; container.layer.cornerRadius = 0; container.clipsToBounds = false
                container.frame = view.bounds
                container.isHidden = i != nodes.count - 1
            }
            container.backgroundColor = levels[i].contentIsList ? levels[i].listColor ?? .systemGroupedBackground : .systemBackground
            sv?.levelViews[i] = container
            g.mount(node, in: container, order: 0)
            mountSearch(g, i, container)
        }
        if let sv { for k in Array(sv.levelViews.keys) where k > newTop { sv.levelViews[k] = nil; sv.transitions[k] = nil } }
        let content = nodes.last!
        var titleViews: [UIView] = [], titleBackground: UIView?, largeTitleFrame: CGRect?
        if !content.ignoresSafeArea, top.showsLargeTitle, let title = top.title {
            titleBackground = top.mountTitleBackground(g, path, in: view)
            if let titleBackground { view.bringSubviewToFront(titleBackground) }
            let l = g.view(path + "|largeTitle") { UILabel() }
            l.text = title; l.font = top.largeTitle.font; l.textColor = .label
            l._setDirection(rtl: isRTL)
            if l.superview !== view { view.addSubview(l) } else { view.bringSubviewToFront(l) }
            l.transform = .identity
            let place = CGRect(x: _barMargin(view.bounds.width), y: safeTop + barHeight + top.largeTitle.y + (_isimGlassLook && top.subtitle != nil ? 3 : 0), width: view.bounds.width - 2 * _barMargin(view.bounds.width), height: top.largeTitle.height)
            _fitBarLabel(l, place, rtl: isRTL)
            largeTitleFrame = place
            titleViews.append(l)
        } else {                                                 // (at once: an animated pop would fade them over the new level)
            for key in ["|largeTitle", "|largeTitleBackground"] { g.views[path + key]?.removeFromSuperview() }
        }
        if let l = top.mountSubtitle(g, path, in: view, under: largeTitleFrame, bar: safeTop + barHeight, rtl: isRTL) {
            view.bringSubviewToFront(l)
            titleViews.append(l)
        }
        let bar = g.view(path + "|bar") { _SUINavBar(frame: .zero) }
        if bar.superview !== view { view.addSubview(bar) } else { view.bringSubviewToFront(bar) }
        bar.frame = CGRect(x: 0, y: safeTop, width: view.bounds.width, height: barHeight)
        let canPop = levels.count > 1 && !top.backHidden
        bar.rtl = isRTL; sv?.rtl = isRTL
        bar.configure(levels: levels, safeTop: safeTop, rowHeight: barHeight, pop: canPop ? pop : nil)
        bar.isHidden = top.barHidden                                 // .toolbar(.hidden, for: .navigationBar)
        top.bar = bar
        if bar.levelIndex != top.index { bar.scrolled = false; bar.levelIndex = top.index }
        let scroll = top.scrollKey.flatMap { g.views[$0] as? UIScrollView }
        if top.contentIsList, let list = _innerList(content) { (g.views[list.viewKey] as? _SUIListScroll)?.syncTitle() }
        if top.contentIsList { bar.scrolled = top.scrolledPastTitle }   /* the list, just mounted, knows its offset (#776) */
        else if scroll == nil { bar.scrolled = false }                  // a non-scrolling replacement starts at its top
        mountToolbars(g, view, bar)
        bar.update()
        guard let sv else { return }
        sv.titleScroll = top.contentIsList ? nil : scroll
        sv.titleViews = titleViews
        // (a search field that stays under the bar is not scrolled away)
        (sv.titleScroll as? _SUIScrollView)?.titleExtent = (top.showsLargeTitle ? top.expandedExtent : 0) + (top.search?.collapsed(.greatestFiniteMagnitude) ?? 0)
        sv.titleExtent = titleViews.isEmpty ? 0 : top.expandedExtent
        sv.titleBackground = titleBackground; sv.titleTop = safeTop + barHeight
        sv.level = top
        sv.titleScroll?._setBarStops(top, title: sv.titleExtent)
        if sv.titleScroll == nil, !top.contentIsList { top.drawer?.scrolled(0, gone: 0, from: sv.titleExtent + 1, title: 0) }
        if sv.titleScroll == nil { for v in titleViews { v.transform = .identity; v.alpha = 1 }; sv.sizeTitleBackground(0) } else { sv.syncLargeTitle() }
        sv.canPop = canPop; sv.pop = pop; sv.bar = bar; sv.minimizeTop = top.minimizeTop
        if top.minimizeTop == 0 { bar.alpha = 1 }
        // push / pop transitions (NavigationTransitions.swift)
        if newTop > oldTop, oldTop >= 0, view.window != nil { sv.transitions[newTop] = top.transition; sv.animatePush(from: oldTop, to: newTop, top.transition) }
        else if let (snap, kind) = leaving { sv.animatePop(snap, to: newTop, kind) }
        sv.shownTop = newTop
    }
    /// The field of a searchable: under the title, where it goes as the content scrolls, or at the bottom of the screen.
    func mountSearch(_ g: _Graph, _ i: Int, _ container: UIView) {
        let key = path + "|search\(i)", level = levels[i]
        guard let cfg = level.search else {
            g.views[key]?.removeFromSuperview(); g.views[key] = nil; g.storage[key] = nil
            return
        }
        let bar = g.view(key) { _SUISearchBar(frame: .zero) }
        bar.rtl = isRTL
        bar.configure(cfg)
        // (above the bottom bar's items, which take the touches over all of the bar)
        let host = cfg.atBottom && level.hasBottomBar && i == nodes.count - 1 ? container.superview ?? container : container
        if bar.superview !== host { host.addSubview(bar) } else { host.bringSubviewToFront(bar) }
        let W = frame.width
        if cfg.atBottom {
            level.drawer = nil; g.storage[key] = nil
            bar.shrink(to: 36)
            let lone = !level.hasBottomBar && safeBottom > 0
            if level.hasBottomBar {                              // after the items there, or where DefaultToolbarItem has it
                let items = level.toolbar.filter { $0.0.id == 5 && $0.1.toolbarSpacer == nil }, at = items.firstIndex { $0.1.isDefaultSearch } ?? items.count
                func taken(_ part: ArraySlice<(ToolbarItemPlacement, _Node)>) -> CGFloat { part.reduce(0) { $1.1.isDefaultSearch ? $0 : $0 + Self.glassWidth([$1.1]) + 8 } }
                let left = 16 + taken(items[..<at]), right = 16 + taken(items[at...])
                bar.rest = CGRect(x: left, y: frame.height - safeBottom - 49 + 2.5, width: max(44, W - left - right), height: 44)._mirrored(isRTL, in: W)
            } else if lone { bar.rest = CGRect(x: 28, y: frame.height - 28 - 48, width: W - 56, height: 48) }
            else { let m: CGFloat = W > 400 ? 20 : 16; bar.rest = CGRect(x: m, y: frame.height - safeBottom - 49, width: W - 2 * m, height: 44) }
            if lone {                                            // content fades out under the field, as under a bottom bar
                let fade = g.view(key + "fade") { _SUIEdgeFadeView(frame: .zero) }
                fade.fromBottom = true
                fade.color = level.contentIsList ? level.listColor ?? .systemBackground : .systemBackground
                container.insertSubview(fade, belowSubview: bar)
                fade.frame = CGRect(x: 0, y: frame.height - safeBottom - 52, width: W, height: 52 + safeBottom)
                fade.isHidden = level.edgeBottom != 2                          // as in UIKit, only when asked for
                fade.setNeedsDisplay()
            }
            bar.watchKeyboard()
            bar.float()
        } else {
            let d = g.storage[key] as? _SearchDrawer ?? _SearchDrawer()
            g.storage[key] = d; g.usedKeys.insert(key)
            d.bar = bar; d.top = safeTop + (level.barHidden ? 0 : barHeight); d.width = W; d.config = cfg; d.level = level
            level.drawer = d
            d.fade.removeFromSuperview()                                 // (mounting brought the content to the front)
            d.scrolled(d.last.0, gone: cfg.collapsed(d.last.0), from: d.last.1 > 0 ? d.last.1 : (level.showsLargeTitle ? level.expandedExtent : 0) + 1, title: d.last.2)
        }
    }
    static func symbol(_ node: _Node, plain: Bool = false) -> _ImageNode? {
        var n = node
        while !(plain && n is _SymbolEffectNode), n is _WrapperNode || n is _GroupNode, n.children.count == 1 { n = n.children[0] }
        return n as? _ImageNode
    }
    /// The glass of neighbouring items: one symbol sits in a circle, titles and several items in a capsule.
    static func glassWidth(_ items: [_Node]) -> CGFloat {
        guard let first = items.first else { return 0 }
        let inner = items.reduce(12 * CGFloat(items.count - 1)) { $0 + $1.frame.width }
        return max(44, inner + (items.count > 1 ? 22 : symbol(first) != nil ? 8 : 32))
    }
    /// Toolbar items: leading / trailing groups in the bar (one glass capsule each from iOS 26), the principal item in
    /// the middle, bottom-bar items in a bar at the bottom, keyboard items above the keyboard.
    func mountToolbars(_ g: _Graph, _ view: UIView, _ bar: _SUINavBar) {
        let W = view.bounds.width, glass = _isimGlassLook
        let leadStart: CGFloat = levels.count > 1 && !top.backHidden ? (glass ? 72 : 110) : 16
        // (a search field at the bottom takes the place of its toolbar item)
        let entries = Array(top.toolbar.enumerated()).filter { !($0.element.1.isDefaultSearch && $0.element.0.isBottom && top.search?.atBottom == true) }
        var bottomItems: [(Int, _Node, Bool)] = [], keyboardItems: [(Int, _Node)] = []
        var principalView: UIView?, overflowButton: UIView?
        var leading: [(Int, _Node)] = [], trailing: [(Int, _Node)] = [], pinned: [(Int, _Node)] = [], overflowContent: [_Node] = []
        func host(_ i: Int, in parent: UIView) -> UIView {
            let h = g.view(path + "|tb\(i)") { _PassthroughView() }
            if h.superview !== parent { parent.addSubview(h) }
            return h
        }
        func capsule(_ key: String, _ frame: CGRect) {
            let gl = g.view(path + "|tbglass" + key) { _SUIGlassView(frame: .zero) }
            if gl.superview !== bar { bar.insertSubview(gl, aboveSubview: bar.fade) }
            gl.frame = frame._mirrored(isRTL, in: W); gl.radius = frame.height / 2
        }
        func mountItem(_ item: _Node, _ h: UIView) {
            g.mount(item, in: h, order: 0)
            if let v = g.views[item.viewKey] { v.frame = CGRect(origin: .zero, size: item.frame.size) }
        }
        // A transparent group mounts its children directly in the item's host.
        // Keep a sole child's identity and enabled state. For several roots, the
        // existing host represents the whole item. Empty groups have no content.
        func barView(_ item: _Node) -> UIView? {
            guard item.toolbarSpacer == nil else { return nil }
            let roots = _flattenGroups([item])
            guard let key = roots.first?.viewKey, g.mountedKeys.contains(key), let v = g.views[key] else { return nil }
            return roots.count == 1 ? v : v.superview
        }
        for (i, (placement, item)) in entries {
            let s = item.frame.size
            if placement.isBottom { bottomItems.append((i, item, placement.id == 7)); continue }
            if placement == .keyboard { keyboardItems.append((i, item)); continue }
            if placement.id == 1 {                                     // .principal: in the middle of the bar
                let h = host(i, in: bar)
                h.frame = CGRect(x: (W - s.width) / 2, y: (_NavStackNode.itemHeight - s.height) / 2, width: s.width, height: s.height)
                mountItem(item, h)
                principalView = barView(item)
                continue
            }
            if placement.id == 11 { overflowContent.append(item); continue }     // ToolbarOverflowMenu content
            if placement.isLeading { leading.append((i, item)) } else if placement.id == 10 { pinned.append((i, item)) } else if placement.isTrailing { trailing.append((i, item)) }
        }
        // a run of items: groups split by ToolbarSpacer; from iOS 26 each group shares one glass capsule
        func symbol(_ node: _Node, plain: Bool = false) -> _ImageNode? { _NavStackNode.symbol(node, plain: plain) }
        /// Where an item stands in the bar: from iOS 26 on whole pixels, a symbol with its line of text in the middle, one with
        /// an effect (which the bar does not take as its own) with its picture.
        func itemY(_ item: _Node) -> CGFloat {
            let y = (_NavStackNode.itemHeight - item.frame.height) / 2
            guard glass else { return y }
            let lower = symbol(item, plain: true)?.image.map { $0.isSymbolImage ? $0.size.height / 2 - $0._isim_middle : 0 } ?? 0
            return ((y + lower) * _pixels + 0.51).rounded(.down) / _pixels
        }
        func run(_ items: [(Int, _Node)], from x0: CGFloat, mount: Bool) -> CGFloat {
            var groups: [[(Int, _Node)]] = [[]]
            for it in items { if it.1.toolbarSpacer != nil { groups.append([]) } else { groups[groups.count - 1].append(it) } }
            var x = x0
            for group in groups where !group.isEmpty {
                let widths = group.map { $0.1.frame.width }
                let inner = widths.reduce(0, +) + (glass ? 12 : 16) * CGFloat(group.count - 1)
                let cw = glass ? _NavStackNode.glassWidth(group.map { $0.1 }) : inner
                if mount {
                    if glass { capsule("\(group[0].0)", CGRect(x: x, y: 0, width: cw, height: 44)) }
                    var ix = x + (cw - inner) / 2
                    for (k, (i, item)) in group.enumerated() {
                        let s = item.frame.size, h = host(i, in: bar)
                        // A standalone bar symbol sits inside a 32-point-wide button.
                        // Centre the image in the button's own pixel grid, not the whole bar.
                        let image = (item as? _ButtonNode)?.child as? _ImageNode
                        let solo = glass && group.count == 1 && image?.resizable == false && image?.image?.isSymbolImage == true
                        (item as? _ButtonNode)?.toolbarButton = solo
                        let buttonWidth = solo ? max(32, s.width) : s.width
                        let inset = (buttonWidth - s.width) / 2
                        h.frame = CGRect(x: ix - inset, y: itemY(item), width: buttonWidth, height: s.height)._mirrored(isRTL, in: W)
                        mountItem(item, h)
                        if let b = g.views[item.viewKey] as? _SUIToolbarButton, let image, let picture = g.views[image.viewKey] {
                            b.frame = h.bounds
                            // Use the intrinsic dimensions: the layout frame may already have been rounded.
                            let width = image.image?.size.width ?? s.width
                            picture.frame.origin.x = ((buttonWidth - width) / 2 * _pixels).rounded(.down) / _pixels
                        }
                        ix += widths[k] + (glass ? 12 : 16)
                    }
                }
                x += cw + (glass ? 8 : 16)
            }
            return x > x0 ? x - x0 - (glass ? 8 : 16) : 0
        }
        let leadWidth = run(leading, from: leadStart, mount: true)
        // trailing: items, the overflow button, pinned items (at the edge). Items that do not fit move to the overflow
        // menu, lowest visibilityPriority first (iOS 27)
        let titleW: CGFloat = top.hasPrincipal ? 120 : top.title.map { t -> CGFloat in
            let l = UILabel(); l.font = .systemFont(ofSize: 17, weight: .semibold); l.text = t
            return min(l.sizeThatFits(CGSize(width: W, height: 44)).width, W / 2) } ?? 0
        let room = (W - titleW) / 2 - 8
        let ovW: CGFloat = glass ? 44 : 28, gap: CGFloat = glass ? 8 : 16
        var kept = trailing, overflowed: [(Int, _Node)] = []
        func needed() -> CGFloat {
            let p = run(pinned, from: 0, mount: false), k = run(kept, from: 0, mount: false)
            let ov = overflowed.isEmpty && overflowContent.isEmpty ? 0 : ovW
            return 16 + p + k + ov + gap * CGFloat([p, k, ov].filter { $0 > 0 }.count - 1)
        }
        while needed() > room {
            let real = kept.indices.filter { kept[$0].1.toolbarSpacer == nil }
            guard real.count > (pinned.isEmpty && overflowContent.isEmpty ? 1 : 0),
                  let low = real.min(by: { (kept[$0].1.toolbarPriority, $0) < (kept[$1].1.toolbarPriority, $1) }) else { break }
            overflowed.append(kept.remove(at: low))
        }
        var x = W - 16
        let pw = run(pinned, from: 0, mount: false)
        if pw > 0 { _ = run(pinned, from: x - pw, mount: true); x -= pw + gap }
        let menuNodes = overflowed.sorted { $0.0 < $1.0 }.map(\.1) + overflowContent
        if !menuNodes.isEmpty {
            let b = g.view(path + "|tboverflow") { _SUIControl(frame: .zero) }
            if b.superview !== bar { bar.addSubview(b) }
            let iv = g.view(path + "|tboverflowicon") { UIImageView() }
            if iv.superview !== b { b.addSubview(iv) }
            iv.image = UIImage(systemName: glass ? "ellipsis" : "ellipsis.circle", withConfiguration: UIImage.SymbolConfiguration(pointSize: 17, weight: .medium))
            iv.tintColor = glass ? _barInk : _accentUIColor()
            let ovFrame = CGRect(x: x - ovW, y: 0, width: ovW, height: 44)
            b.frame = ovFrame._mirrored(isRTL, in: W)
            let isz = iv.image?.size ?? CGSize(width: 22, height: 22)
            iv.frame = CGRect(x: (ovW - isz.width) / 2, y: (44 - isz.height) / 2, width: isz.width, height: isz.height)
            if glass { capsule("overflow", ovFrame) }
            b.accessibilityIdentifier = "toolbar-overflow"
            overflowButton = b
            b.action = { [weak b] in
                guard let b else { return }
                b._isim_present(UIMenu(title: "", children: menuNodes.flatMap { _menuElements($0) }), from: b.bounds)
            }
            x -= ovW + gap
        }
        let kw = run(kept, from: 0, mount: false)
        if kw > 0 { _ = run(kept, from: x - kw, mount: true) }
        // The top item's public UIKit model follows the visible groups and their custom views.
        // UIKit orders trailing buttons from the outside in.
        if let item = bar.topItem {
            let left = leading.compactMap { barView($0.1) }
            var right = pinned.reversed().compactMap { barView($0.1) }
            if let overflowButton { right.append(overflowButton) }
            right += kept.reversed().compactMap { barView($0.1) }
            let l = _barItems(left, reusing: item.leftBarButtonItems)
            let r = _barItems(right, reusing: item.rightBarButtonItems)
            if l != (item.leftBarButtonItems ?? []) { item.leftBarButtonItems = l }
            if r != (item.rightBarButtonItems ?? []) { item.rightBarButtonItems = r }
            if item.titleView !== principalView { item.titleView = principalView }
        }
        bar.principal = top.hasPrincipal
        bar.fitInlineTitle(left: leadStart + leadWidth + (leadWidth > 0 ? gap : 0), right: x - kw - (kw > 0 ? gap : 0))
        // bottom bar: items spread from the leading to the trailing edge; .status items in the middle
        if top.hasBottomBar {
            let bb = g.view(path + "|bottombar") { _SUIBottomBar(frame: .zero) }
            if bb.superview !== view { view.addSubview(bb) } else { view.bringSubviewToFront(bb) }
            bb.frame = CGRect(x: 0, y: view.bounds.height - 49 - safeBottom, width: W, height: 49 + safeBottom)
            bb.configure(background: top.bottomBarBackground?.uiColor, edge: top.edgeBottom)
            (view as? _SUINavStackView)?.bottomBar = bb; (view as? _SUINavStackView)?.minimizeBottom = top.minimizeBottom
            let main = bottomItems.filter { !$0.2 && $0.1.toolbarSpacer == nil }, status = bottomItems.filter { $0.2 }
            let widths = main.map { $0.1.frame.width }
            if glass, top.bottomBarBackground == nil {
                // iOS 26: on glass. Neighbours share it where ToolbarSpacers part the items, else each has its own.
                let parted = bottomItems.contains { !$0.2 && $0.1.toolbarSpacer != nil }
                var groups: [[(Int, _Node)]] = [[]], spaces: [CGFloat] = []              // (0: flexible)
                for (i, item, isStatus) in bottomItems where !isStatus {
                    if let s = item.toolbarSpacer { spaces.append(s); groups.append([]); continue }
                    if !parted, !groups[groups.count - 1].isEmpty { spaces.append(0); groups.append([]) }
                    groups[groups.count - 1].append((i, item))
                }
                func size(_ g: [(Int, _Node)]) -> CGFloat { _NavStackNode.glassWidth(g.map { $0.1 }) }
                // a search field takes what the items leave: they stand before it and after it
                let search = top.search?.atBottom == true ? top.search?.bar?.rest._mirrored(isRTL, in: W) : nil
                let used = groups.reduce(0) { $0 + size($1) } + spaces.reduce(0) { $0 + max(8, $1) }
                let share = max(0, W - 32 - used) / CGFloat(max(1, spaces.filter { $0 == 0 }.count))
                var x: CGFloat = 16
                for (k, group) in groups.enumerated() {
                    let w = size(group)
                    if let search, x < search.maxX, x + w > search.minX { x = search.maxX + 8 }
                    if let first = group.first {
                        let gl = g.view(path + "|bbglass\(first.0)") { _SUIGlassView(frame: .zero) }
                        if gl.superview !== bb { bb.insertSubview(gl, aboveSubview: bb.hairline) }
                        gl.frame = CGRect(x: x, y: 2.5, width: w, height: 44)._mirrored(isRTL, in: W); gl.radius = 22
                        var at = x + (w - group.reduce(12 * CGFloat(group.count - 1)) { $0 + $1.1.frame.width }) / 2
                        for (i, item) in group {
                            let s = item.frame.size, h = host(i, in: bb)
                            h.frame = CGRect(x: at, y: 2.5 + itemY(item), width: s.width, height: s.height)._mirrored(isRTL, in: W)
                            at += s.width + 12
                            mountItem(item, h)
                        }
                    }
                    if k < spaces.count { x += w + (search != nil ? (w > 0 ? 8 : 0) : max(8, spaces[k]) + (spaces[k] == 0 ? share : 0)) }
                }
            } else {
                let gap = main.count > 1 ? max(8, (W - 32 - widths.reduce(0, +)) / CGFloat(main.count - 1)) : 0
                var x: CGFloat = 16
                for (k, (i, item, _)) in main.enumerated() {
                    let s = item.frame.size
                    let h = host(i, in: bb)
                    h.frame = CGRect(x: x, y: (49 - s.height) / 2, width: s.width, height: s.height)._mirrored(isRTL, in: W)
                    x += widths[k] + gap
                    mountItem(item, h)
                }
            }
            for (i, item, _) in status {
                let s = item.frame.size
                let h = host(i, in: bb)
                h.frame = CGRect(x: (W - s.width) / 2, y: (49 - s.height) / 2, width: s.width, height: s.height)
                mountItem(item, h)
            }
            let views = bottomItems.compactMap { barView($0.1) }
            let items = _barItems(views, reusing: bb.items)
            if items != (bb.items ?? []) { bb.items = items }
        }
        if let field = top.search?.bar, field.superview === view { view.bringSubviewToFront(field) }
        // keyboard items: a bar above the keyboard while it is up
        if !keyboardItems.isEmpty {
            let kb = g.view(path + "|keyboardbar") { _SUIKeyboardBar(frame: .zero) }
            if kb.superview !== view { view.addSubview(kb) } else { view.bringSubviewToFront(kb) }
            kb.place()
            var x: CGFloat = 16
            let widths = keyboardItems.map { $0.1.frame.width }
            let gap = keyboardItems.count > 1 ? max(8, (W - 32 - widths.reduce(0, +)) / CGFloat(keyboardItems.count - 1)) : 0
            for (k, (i, item)) in keyboardItems.enumerated() {
                let s = item.frame.size
                let h = host(i, in: kb)
                h.frame = CGRect(x: keyboardItems.count == 1 ? W - 16 - s.width : x, y: (44 - s.height) / 2, width: s.width, height: s.height)._mirrored(isRTL, in: W)
                x += widths[k] + gap
                mountItem(item, h)
            }
        }
    }
}


/// A symbol button has a compact layout rectangle and the surrounding glass as its touch target.
/// The SwiftUI image remains a child so its rendering mode, symbol effects and tint follow the graph.
final class _SUIToolbarButton: UIButton {
    var action: (() -> Void)?
    override init(frame: CGRect) {
        super.init(frame: frame)
        addTarget(self, action: #selector(fire), for: .touchUpInside)
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    @objc func fire() { action?() }
    override var isHighlighted: Bool {
        // Compose the press with the image's own alpha, even if it changes while held.
        didSet { if isHighlighted != oldValue { layer.opacity = isHighlighted ? 0.25 : 1 } }
    }
    override func point(inside p: CGPoint, with event: UIEvent?) -> Bool {
        bounds.insetBy(dx: min(0, (bounds.width - 44) / 2), dy: min(0, (bounds.height - 44) / 2)).contains(p)
    }
}

@MainActor private func _barItems(_ views: [UIView], reusing old: [UIBarButtonItem]?) -> [UIBarButtonItem] {
    views.map { view in
        let item = old?.first(where: { $0.customView === view }) ?? UIBarButtonItem(customView: view)
        let enabled = (view as? UIControl)?.isEnabled ?? view.isUserInteractionEnabled
        if item.isEnabled != enabled { item.isEnabled = enabled }
        return item
    }
}

/// Navigation bar: back button, title (inline, or shown when the large title scrolls away), toolbar items.
final class _SUINavBar: UINavigationBar {
    @objc var _isim_hostsBarContent: Bool { true }
    private let fill = UIView()
    private var rowHeight: CGFloat = 44
    let titleLabel = UILabel()
    let subtitleLabel = UILabel()
    let back = _SUIControl(frame: .zero)
    let backLabel = UILabel()
    let backChevron = UIImageView()
    let hairline = UIView()
    let backGlass = _SUIGlassView(frame: .zero), fade = _SUIEdgeFadeView(frame: .zero)
    var level: _NavLevel?
    var scrolled = false
    var levelIndex = -1
    var principal = false, rtl = false
    let titleMenuButton = _SUIControl(frame: .zero), titleChevron = UIImageView()
    override init(frame: CGRect) {
        super.init(frame: frame)
        titleLabel.font = .systemFont(ofSize: 17, weight: .semibold)
        titleLabel.textAlignment = .center
        addSubview(titleLabel)
        subtitleLabel.font = .systemFont(ofSize: 12); subtitleLabel.textColor = .secondaryLabel; subtitleLabel.textAlignment = .center
        subtitleLabel.accessibilityIdentifier = "isim-nav-inline-subtitle"
        addSubview(subtitleLabel)
        hairline.backgroundColor = .separator
        addSubview(hairline)
        fill.isUserInteractionEnabled = false
        insertSubview(fill, at: 0)
        insertSubview(fade, aboveSubview: fill)
        back.addSubview(backGlass); back.addSubview(backChevron); back.addSubview(backLabel)
        back.accessibilityIdentifier = "isim-nav-back"
        addSubview(back)
        titleMenuButton.addSubview(titleChevron); titleMenuButton.accessibilityIdentifier = "isim-nav-title-menu"
        addSubview(titleMenuButton)
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }
    /// The status area belongs to the background. The expanded title belongs to the navigation
    /// bar's public frame, but scrolls with the content and must continue to accept drags there.
    override func point(inside point: CGPoint, with event: UIEvent?) -> Bool {
        point.y < rowHeight && (bounds.contains(point) || fill.frame.contains(point))
    }
    func setTitleOffset(_ y: CGFloat) {
        let extra = level.flatMap { $0.showsLargeTitle ? $0.expandedExtent : nil } ?? 0
        let height = rowHeight + max(0, extra - max(0, y))
        if frame.height != height { frame.size.height = height }
    }
    func fitInlineTitle(left: CGFloat, right: CGFloat) {
        guard _isimGlassLook, !principal, level?.subtitle == nil, level?.titleMenu == nil else { return }
        let room = max(0, right - left)
        let size = titleLabel.sizeThatFits(CGSize(width: bounds.width, height: 44))
        guard room > 0, size.width > 0, size.height > 0 else { return }
        let width = min(room, size.width)
        let x = max(left, min((bounds.width - width) / 2, right - width))
        let inset = max(0, ((44 - size.height) / 2 * _pixels).rounded(.down) / _pixels)
        titleLabel.frame = CGRect(x: (x * _pixels + 1e-6).rounded(.down) / _pixels, y: inset,
                                  width: width, height: 44 - 2 * inset)._mirrored(rtl, in: bounds.width)
        titleLabel.textAlignment = size.width <= room ? .left : .center
    }
    func configure(levels: [_NavLevel], safeTop: CGFloat, rowHeight: CGFloat, pop: (() -> Void)?) {
        guard let level = levels.last else { return }
        self.level = level
        self.rowHeight = rowHeight
        let old = items ?? []
        let stack = levels.enumerated().map { i, l -> UINavigationItem in
            let item = i < old.count ? old[i] : UINavigationItem(title: l.title ?? "")
            if item.title != l.title { item.title = l.title }
            if #available(iOS 26.0, *), item.subtitle != l.subtitle { item.subtitle = l.subtitle }
            if item.largeTitleDisplayMode != (l.isLarge ? .always : .never) { item.largeTitleDisplayMode = l.isLarge ? .always : .never }
            return item
        }
        if old != stack { items = stack }
        let prefers = levels.contains { $0.isLarge }
        if prefersLargeTitles != prefers { prefersLargeTitles = prefers }
        setTitleOffset(0)
        titleLabel.text = topItem?.title
        titleLabel.textAlignment = .center
        titleLabel.frame = CGRect(x: 100, y: 0, width: max(0, bounds.width - 200), height: 44)
        // navigationSubtitle: the inline title moves up, the subtitle under it
        subtitleLabel.text = level.subtitle
        if level.subtitle != nil {
            titleLabel.frame = CGRect(x: 100, y: 3, width: max(0, bounds.width - 200), height: 22)
            subtitleLabel.frame = CGRect(x: 100, y: 24, width: max(0, bounds.width - 200), height: 16)
        }
        hairline.frame = CGRect(x: 0, y: rowHeight - 0.5, width: bounds.width, height: 0.5)
        back.isHidden = pop == nil
        back.action = pop
        let tint = _accentUIColor()
        backChevron.image = UIImage(systemName: "chevron.left", withConfiguration: _isimGlassLook ? UIImage.SymbolConfiguration(pointSize: 17, weight: .semibold, scale: .large) : UIImage.SymbolConfiguration(pointSize: 19, weight: .semibold))?._directed(rtl)
        backChevron.tintColor = tint
        backLabel.text = backItem?.title ?? "Back"
        if level.role == 3 || level.role == 2 { backLabel.text = "" }              // .toolbarRole(.editor): the back button shows no title
        backLabel.textColor = tint
        backLabel.font = .systemFont(ofSize: 17)
        let cs = backChevron.image?.size ?? CGSize(width: 12, height: 20)
        // like iOS: a back title that would run into the centered title becomes "Back", then just the chevron
        let titleStart = (bounds.width - titleLabel.sizeThatFits(CGSize(width: bounds.width, height: 44)).width) / 2
        for fallback in ["Back", ""] where 8 + cs.width + 6 + backLabel.sizeThatFits(CGSize(width: 120, height: 44)).width + 8 > titleStart {
            backLabel.text = fallback
        }
        let ls = backLabel.sizeThatFits(CGSize(width: 120, height: 44))
        back.frame = CGRect(x: 8, y: 0, width: min(cs.width + 6 + ls.width, 140), height: 44)
        backChevron.frame = CGRect(x: 0, y: (44 - cs.height) / 2, width: cs.width, height: cs.height)
        backLabel.frame = CGRect(x: cs.width + 6, y: (44 - ls.height) / 2, width: min(ls.width, 140 - cs.width - 6), height: ls.height)
        backGlass.isHidden = !_isimGlassLook; backLabel.isHidden = _isimGlassLook
        fill.frame = CGRect(x: 0, y: -safeTop, width: bounds.width, height: rowHeight + safeTop)
        fade.frame = fill.frame
        if _isimGlassLook {                                 // iOS 26+: a glass circle with the chevron, no title
            back.frame = CGRect(x: 16, y: 0, width: 44, height: 44)
            backGlass.frame = back.bounds; backGlass.radius = 22
            backChevron.tintColor = _barInk
            let px = max(1, traitCollection.displayScale)
            backChevron.frame = CGRect(x: ((44 - cs.width) / 2 * px).rounded(.down) / px, y: ((44 - cs.height) / 2 * px).rounded(.up) / px, width: cs.width, height: cs.height)
        }
        if rtl {
            for v in [backChevron, backLabel] { v.frame = v.frame._mirrored(true, in: back.bounds.width) }
            back.frame = back.frame._mirrored(true, in: bounds.width)
        }
    }
    func update() {
        guard let l = level else { return }
        let inline = !l.isLarge || scrolled || !l.contentIsList && !l.showsLargeTitle
        titleLabel.alpha = inline ? 1 : 0
        titleLabel.isHidden = principal                          // a .principal toolbar item replaces the title
        subtitleLabel.alpha = titleLabel.alpha; subtitleLabel.isHidden = principal || l.subtitle == nil
        // .toolbarTitleMenu: the title opens a menu (a chevron after it)
        titleMenuButton.isHidden = l.titleMenu == nil || principal || !inline
        if let build = l.titleMenu, !titleMenuButton.isHidden {
            titleLabel.frame = CGRect(x: 100, y: titleLabel.frame.minY, width: bounds.width - 200, height: 44)
            let ts = titleLabel.sizeThatFits(CGSize(width: bounds.width - 200, height: 44))
            titleChevron.image = UIImage(systemName: "chevron.down.circle.fill", withConfiguration: UIImage.SymbolConfiguration(pointSize: 13, weight: .semibold))
            titleChevron.tintColor = .secondaryLabel
            let cs = titleChevron.image?.size ?? CGSize(width: 14, height: 14)
            let total = ts.width + 4 + cs.width, x0 = (bounds.width - total) / 2
            titleLabel.frame = CGRect(x: x0, y: titleLabel.frame.minY, width: ts.width, height: 44)._mirrored(rtl, in: bounds.width)
            titleMenuButton.frame = CGRect(x: x0, y: titleLabel.frame.minY, width: total, height: 44)
            titleChevron.frame = CGRect(x: ts.width + 4, y: (44 - cs.height) / 2, width: cs.width, height: cs.height)._mirrored(rtl, in: total)
            titleMenuButton.action = { [weak self] in guard let self else { return }; self.titleMenuButton._isim_present(build(), from: self.titleMenuButton.bounds) }
        }
        let solid = scrolled
        level?.drawer?.edge()
        fade.color = l.contentIsList ? l.listColor ?? .systemBackground : .systemBackground
        // .toolbarBackground / .toolbarColorScheme (Navigation+More.swift)
        fill.backgroundColor = l.barFill(scrolled: scrolled) ?? .clear
        overrideUserInterfaceStyle = l.barScheme == .dark ? .dark : l.barScheme == .light ? .light : .unspecified
        hairline.isHidden = !solid || l.barBackgroundVisibility == .hidden
        fade.isHidden = true
        if _isimGlassLook && l.barBackgroundVisibility != .visible && (l.barBackgroundVisibility == .hidden || l.barBackground == nil) {
            if solid { fill.backgroundColor = .clear }        // iOS 26+: a scroll-edge fade instead of the bar background
            fade.isHidden = !solid || l.search?.always == true && l.drawer != nil; hairline.isHidden = true      // (or the drawer's)
            fade.setNeedsDisplay()
            if solid && l.edgeTop == 1 {                                // scrollEdgeEffectStyle(.hard): an opaque edge with a divider
                fill.backgroundColor = UIColor.systemBackground.withAlphaComponent(0.97); fade.isHidden = true; hairline.isHidden = false
            }
            if l.edgeTop == 3 { fade.isHidden = true }                  // scrollEdgeEffectHidden
        }
    }
}

public struct NavigationLink<Label: View, Destination: View>: View, _PrimitiveView {
    let label: Label, destination: Destination?
    var value: AnyHashable? = nil
    public init(@ViewBuilder destination: () -> Destination, @ViewBuilder label: () -> Label) { self.destination = destination(); self.label = label() }
    public init(destination: Destination, @ViewBuilder label: () -> Label) { self.destination = destination; self.label = label() }
    public var body: Never { fatalError() }
    func _makeNode(_ ctx: _Context) -> _Node {
        let nav = ctx.nav, value = self.value, source = ctx.path
        let dest = destination.map { AnyView($0) }
        if let d = dest { nav?.linkDestinations[source] = d }
        let push: () -> Void = {
            if let d = dest { nav?.push(source, d) } else if let val = value { nav?.pushValue?(val) }
        }
        let inList = ctx.environment._inList
        let labelNode = _resolve(label, ctx.child("label").with { if !inList { $0._foreground = $0._foreground ?? $0._tint ?? $0._plainAccent } })
        let node = _ButtonNode(path: ctx.path, child: labelNode, action: push, inList: inList, enabled: ctx.environment.isEnabled)
        // navigationLinkIndicatorVisibility(.hidden): no chevron
        let chevron = inList && ctx.environment._navigationLinkIndicator != .hidden
        return chevron ? _AccessoryNode(path: ctx.path + "/acc", child: node, accessory: "chevron.right") : node
    }
}
extension NavigationLink where Label == Text {
    public init(_ titleKey: LocalizedStringKey, @ViewBuilder destination: () -> Destination) { self.init(destination: destination) { Text(titleKey) } }
    @_disfavoredOverload public init<S: StringProtocol>(_ title: S, @ViewBuilder destination: () -> Destination) { self.init(destination: destination) { Text(title) } }
    public init(_ titleKey: LocalizedStringKey, destination: Destination) { self.init(destination: destination) { Text(titleKey) } }
}
final class _AccessoryNode: _WrapperNode {
    let accessory: String
    init(path: String, child: _Node, accessory: String) { self.accessory = accessory; super.init(path: path, child: child) }
    override var rowAccessory: String? { accessory }
    override func sizeThatFits(_ p: _Proposal) -> CGSize { child.sizeThatFits(p) }
    override func place(_ rect: CGRect) { frame = rect; child.place(CGRect(origin: .zero, size: rect.size)) }
}

extension View {
    public func navigationTitle(_ titleKey: LocalizedStringKey) -> some View { _navTitle { titleKey.resolved() } }
    @_disfavoredOverload public func navigationTitle<S: StringProtocol>(_ title: S) -> some View { let t = String(title); return _navTitle { t } }
    public func navigationTitle(_ title: Text) -> some View { _navTitle { title.string } }
    /// A subtitle under the navigation title (iOS 26).
    @available(iOS 26.0, *)
    public func navigationSubtitle(_ subtitle: Text) -> some View { _navSubtitle { subtitle.string } }
    @available(iOS 26.0, *)
    public func navigationSubtitle(_ subtitleKey: LocalizedStringKey) -> some View { _navSubtitle { subtitleKey.resolved() } }
    @available(iOS 26.0, *)
    @_disfavoredOverload public func navigationSubtitle<S: StringProtocol>(_ subtitle: S) -> some View { let s = String(subtitle); return _navSubtitle { s } }
    func _navSubtitle(_ subtitle: @escaping () -> String) -> some View {
        _modify { ctx, c in
            if let lv = ctx.nav, lv.subtitle == nil { lv.subtitle = subtitle() }
            return _resolve(c, ctx.child("nst"))
        }
    }
    func _navTitle(_ title: @escaping () -> String) -> some View {
        _modify { ctx, c in
            if let lv = ctx.nav, lv.title == nil { lv.title = title() }
            return _resolve(c, ctx.child("nt"))
        }
    }
    public func navigationBarTitleDisplayMode(_ mode: NavigationBarItem.TitleDisplayMode) -> some View {
        _modify { ctx, c in ctx.nav?.displayMode = mode; return _resolve(c, ctx.child("nm")) }
    }
    public func toolbar<Content: ToolbarContent>(@ToolbarContentBuilder content: () -> Content) -> some View {
        var items = content()._items
        // .secondaryAction items go into a trailing "More" menu, like iOS on iPhone
        let secondary = items.filter { $0.placement.id == 8 }
        if !secondary.isEmpty {
            let views = secondary.map(\.view)
            items.removeAll { $0.placement.id == 8 }
            items.append(_ToolbarEntry(placement: .secondaryAction, view: AnyView(Menu {
                ForEach(0..<views.count, id: \.self) { views[$0] }
            } label: { Image(systemName: "ellipsis.circle") }.accessibilityIdentifier("toolbar-more"))))
        }
        // ToolbarTitleMenu content: the navigation title's menu
        let titleMenus = items.filter { $0.placement.id == 9 }.map(\.view)
        items.removeAll { $0.placement.id == 9 }
        return _modify { ctx, c in
            if let lv = ctx.nav, !titleMenus.isEmpty {
                let node = _resolve(AnyView(ForEach(0..<titleMenus.count, id: \.self) { titleMenus[$0] }), ctx.child("titlemenu").with { $0._inList = false })
                lv.titleMenu = { UIMenu(title: "", children: _menuElements(node)) }
            }
            if let lv = ctx.nav {
                for (i, item) in items.enumerated() {
                    // a Label in a bar shows its icon only, as on iOS (unless the app chose a label style)
                    var env = ctx.environment
                    let defaults = _ToolbarDefaults(env)
                    if defaults.iconOnly { env._labelStyle = { $0.icon }; env._labelStyleKind = 2 }
                    if _isimGlassLook {
                        env.imageScale = .large                          // iOS 26 bars draw larger symbols
                        env.dynamicTypeSize = .large                     // and keep their size with larger text
                    }
                    env[_ToolbarDefaults.self] = defaults
                    env._inToolbar = true
                    let ictx = _Context(graph: ctx.graph, path: ctx.path + "/toolbar\(i)", environment: env, nav: nil)
                    let view = item.defaultSearch
                        ? AnyView(Button { [weak lv] in lv?.search?.bar?.begin(); _ = lv?.search?.bar?.field.becomeFirstResponder() } label: {
                            Image(systemName: "magnifyingglass") }.accessibilityIdentifier("toolbar-search"))
                        : item.view
                    let n = _resolve(view, ictx)
                    n.toolbarPriority = item.priority; n.toolbarSpacer = item.spacer; n.isDefaultSearch = item.defaultSearch
                    lv.toolbar.append((item.placement, n))
                }
            }
            return _resolve(c, ctx.child("tb"))
        }
    }
    @_disfavoredOverload
    public func toolbar<Content: View>(@ViewBuilder content: () -> Content) -> some View {
        let v = AnyView(content())
        return toolbar { ToolbarItem(placement: .automatic) { v } }
    }
}

// Values injected by a toolbar belong to its controls, not a sheet
// presented from one of them. Remember only what the bar overrides.
// An explicit modifier on the item supersedes the corresponding default.
struct _ToolbarDefaults: EnvironmentKey {
    static var defaultValue: _ToolbarDefaults? { nil }
    var iconOnly: Bool
    var imageScale: Image.Scale?
    var textSize: DynamicTypeSize?

    @MainActor init(_ env: EnvironmentValues) {
        iconOnly = env._labelStyle == nil && env._labelStyleKind == 0
        if _isimGlassLook { imageScale = env.imageScale; textSize = env.dynamicTypeSize }
    }
    func restore(in env: inout EnvironmentValues) {
        env[_ToolbarDefaults.self] = nil
        if iconOnly { env._labelStyle = nil; env._labelStyleKind = 0 }
        if let imageScale { env.imageScale = imageScale }
        if let textSize { env.dynamicTypeSize = textSize }
    }
}

// MARK: - Toolbar content

public struct ToolbarItemPlacement: Equatable, Sendable {
    let id: Int
    public static let automatic = ToolbarItemPlacement(id: 0), principal = ToolbarItemPlacement(id: 1)
    public static let topBarLeading = ToolbarItemPlacement(id: 2), topBarTrailing = ToolbarItemPlacement(id: 3)
    public static let navigationBarLeading = ToolbarItemPlacement(id: 2), navigationBarTrailing = ToolbarItemPlacement(id: 3)
    public static let primaryAction = ToolbarItemPlacement(id: 3), confirmationAction = ToolbarItemPlacement(id: 3)
    public static let cancellationAction = ToolbarItemPlacement(id: 2), destructiveAction = ToolbarItemPlacement(id: 3)
    public static let bottomBar = ToolbarItemPlacement(id: 5), keyboard = ToolbarItemPlacement(id: 6), status = ToolbarItemPlacement(id: 7)
    /// iOS 16: actions in the bar's trailing "More" menu
    public static let secondaryAction = ToolbarItemPlacement(id: 8)
    public static let navigation = ToolbarItemPlacement(id: 2)
    var isLeading: Bool { id == 2 }
    var isBottom: Bool { id == 5 || id == 7 }
    /// trailing items: .automatic, .primaryAction, .topBarTrailing, confirmation / destructive actions (and the menu
    /// collecting .secondaryAction items)
    var isTrailing: Bool { id == 0 || id == 3 || id == 8 || id == 10 }
}
public struct _ToolbarEntry {
    let placement: ToolbarItemPlacement; let view: AnyView
    var priority = 0                 // visibilityPriority (iOS 27)
    var spacer: CGFloat? = nil       // ToolbarSpacer (iOS 26): 8 fixed, 0 flexible
    /// DefaultToolbarItem(kind: .search) (iOS26+Bars.swift): a button that starts the stack's search
    var defaultSearch = false
}
public protocol ToolbarContent { var _items: [_ToolbarEntry] { get } }
public struct ToolbarItem<ID, Content: View>: ToolbarContent {
    let placement: ToolbarItemPlacement, content: Content
    public var _items: [_ToolbarEntry] { [_ToolbarEntry(placement: placement, view: AnyView(content))] }
}
extension ToolbarItem where ID == () {
    public init(placement: ToolbarItemPlacement = .automatic, @ViewBuilder content: () -> Content) { self.placement = placement; self.content = content() }
}
extension ToolbarItem where ID == String {
    /// A customizable item (its identifier is kept; isim's bars are not customizable).
    public init(id: String, placement: ToolbarItemPlacement = .automatic, @ViewBuilder content: () -> Content) { self.placement = placement; self.content = content() }
}
public struct ToolbarItemGroup<Content: View>: ToolbarContent {
    let placement: ToolbarItemPlacement, content: Content
    public init(placement: ToolbarItemPlacement = .automatic, @ViewBuilder content: () -> Content) { self.placement = placement; self.content = content() }
    public var _items: [_ToolbarEntry] { [_ToolbarEntry(placement: placement, view: AnyView(HStack(spacing: 16) { content }))] }
}
public struct _ToolbarList: ToolbarContent { public let _items: [_ToolbarEntry] }
/// A menu from the navigation title (iOS 16), as toolbar content.
public struct ToolbarTitleMenu<Content: View>: ToolbarContent {
    let content: Content
    public init(@ViewBuilder content: () -> Content) { self.content = content() }
    public var _items: [_ToolbarEntry] { [_ToolbarEntry(placement: ToolbarItemPlacement(id: 9), view: AnyView(content))] }
}
@resultBuilder
public struct ToolbarContentBuilder {
    public static func buildExpression<C: ToolbarContent>(_ c: C) -> _ToolbarList { _ToolbarList(_items: c._items) }
    public static func buildBlock(_ parts: _ToolbarList...) -> _ToolbarList { _ToolbarList(_items: parts.flatMap { $0._items }) }
    public static func buildOptional(_ c: _ToolbarList?) -> _ToolbarList { c ?? _ToolbarList(_items: []) }
    public static func buildEither(first c: _ToolbarList) -> _ToolbarList { c }
    public static func buildEither(second c: _ToolbarList) -> _ToolbarList { c }
    public static func buildLimitedAvailability(_ c: _ToolbarList) -> _ToolbarList { c }
}
