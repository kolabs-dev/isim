// SwiftUI layout and touches for test_swiftui_layout.py. "-page NAME" picks the page. In "layout" each case stands in a
// box (id box-CASE), its views have ids of their own; in "touch" the views print what was tapped.
import SwiftUI

@main struct SwiftUILayoutTestApp: App {
    var body: some Scene {
        WindowGroup {
            switch UserDefaults.standard.string(forKey: "page") ?? "layout" {
            case "hosted-pixels": HostedPixels()
            case "symbol-cards": SymbolCards()
            case "mixed-spacing":
                VStack(alignment: .leading, spacing: 16) {
                    (Text("A").italic() + Text(" ") + Text("B").foregroundColor(.red)).accessibilityIdentifier("plain-gap")
                    (Text("A").italic() + Text(" ").kerning(8) + Text("B").foregroundColor(.red)).accessibilityIdentifier("wide-gap")
                }.font(.system(size: 24, design: .serif)).background(Color.white)
            case "glass-snap":
                if #available(iOS 26.0, *) {
                    Color.red.accessibilityIdentifier("glass-fill").frame(width: 81.3, height: 40.7)
                        .glassEffect().accessibilityIdentifier("glass-host")
                }
            case "pixel-ties": PixelTies()
            case "swipe-competition": SwipeCompetition()
            case "decline-flag": DeclinedPop(byItem: false)
            case "decline-item": DeclinedPop(byItem: true)
            case "from-toolbar": FromToolbar()
            case "explicit-style": ExplicitBarStyle(explicit: true)
            case "inherited-style": ExplicitBarStyle(explicit: false)
            case "hosted-row":
                List {
                    HStack(spacing: 18) {
                        Color.red.frame(width: 32, height: 61 / UIScreen.main.scale)
                        SolidPane(name: "row-solid").frame(width: 32, height: 61 / UIScreen.main.scale)
                    }
                }
            case "represented-sizes": RepresentedSizes()
            case "represented-centres": RepresentedCentres()
            case "measure-reentry": Color.clear.onAppear { MeasureProbe.check() }
            case "sheet-surface": SheetSurface()
            case "sheet-delegate": DelegateSheet()
            case "nav-destination-live": NavDestinationLive()
            case "symbol-touch":
                ZStack {
                    Color.blue.frame(width: 200, height: 140).onTapGesture { print("hit gap") }
                    Image(systemName: "chevron.down").resizable().font(.system(size: 22))
                        .frame(width: 140, height: 80).accessibilityIdentifier("icon")
                        .padding(30).onTapGesture { print("hit icon") }
                }
            case "circle-frame":
                VStack(spacing: 8) {
                    Color.clear.frame(width: 96, height: 24).background(Color.red, in: Circle()).accessibilityIdentifier("back")
                    Circle().fill(Color.red).frame(width: 96, height: 24).accessibilityIdentifier("fill")
                    Color.red.frame(width: 96, height: 24).clipShape(Circle()).accessibilityIdentifier("clip")
                    Capsule().fill(Color.red).frame(width: 96, height: 24).accessibilityIdentifier("capsule")
                    Circle().fill(Color.red).frame(width: 24, height: 96).accessibilityIdentifier("tall")
                    if #available(iOS 26.0, *) {
                        Color.clear.frame(width: 96, height: 24)
                            .glassEffect(.regular.tint(.red), in: Circle()).accessibilityIdentifier("glass")
                        Color.clear.frame(width: 96, height: 24)
                            .glassEffect(.regular.tint(.red), in: Capsule()).accessibilityIdentifier("glass-pill")
                        Color.clear.frame(width: 96, height: 24)
                            .glassEffect(.regular.tint(.red), in: AnyShape(Circle())).accessibilityIdentifier("erased")
                        GlassEffectContainer {
                            Color.clear.frame(width: 24, height: 96)
                                .glassEffect(.regular.tint(.red), in: Circle()).accessibilityIdentifier("grouped")
                        }
                    }
                }.background(Color.white)
            case "list-button-ink": ListButtonInk()
            case "styled-list":
                List {
                    Button("Automatic") { print("hit automatic") }.accessibilityIdentifier("auto")
                    Button("Plain") { print("hit plain") }.buttonStyle(.plain).accessibilityIdentifier("plain")
                    Button("Borderless") { print("hit borderless") }.buttonStyle(.borderless).accessibilityIdentifier("borderless")
                    Button("Bordered") { print("hit bordered") }.buttonStyle(.borderedProminent).accessibilityIdentifier("bordered")
                    Button("Custom") { print("hit custom") }.buttonStyle(TriggerStyle()).accessibilityIdentifier("custom")
                }.tint(.blue)
            case "touch": TouchPage()
            case "cost": CostPage()
            case "baselines": Baselines()
            case "symbol-rows":
                List {
                    ForEach([19, 28, 40], id: \.self) { points in
                        HStack {
                            Image(systemName: "tram.fill")
                            Spacer()
                        }.font(.system(size: CGFloat(points)))
                            .background { Color.blue.id("row-\(points)") }
                    }
                }
            case "images": ImageLayout()
            case "symbol-direction":
                VStack {
                    Image(systemName: "chevron.forward").resizable().frame(width: 48, height: 60)
                        .environment(\.layoutDirection, .leftToRight).accessibilityIdentifier("forward-ltr")
                    Image(systemName: "chevron.forward").resizable().frame(width: 48, height: 60)
                        .environment(\.layoutDirection, .rightToLeft).accessibilityIdentifier("forward-rtl")
                    Image(systemName: "chevron.right").resizable().frame(width: 48, height: 60)
                        .environment(\.layoutDirection, .rightToLeft).accessibilityIdentifier("right-rtl")
                }.foregroundStyle(.red)
            case "wrapped-guides": WrappedGuides()
            case "tracked-word": TrackedWord()
            case "fitted-lines": FittedLines()
            case "fractional-fitting": FractionalFitting()
            case "disabled-section": DisabledSection()
            case "font-widths": FontWidths()
            case "field-sizes": FieldSizes()
            case "stack-order": StackOrder()
            case "row-backing":
                List {
                    ForEach(0..<6) { i in
                        Button("Row \(i)") { print("row pressed", i) }
                            .frame(height: 25.07)
                            .listRowInsets(EdgeInsets(top: 16.08, leading: 20, bottom: 16.08, trailing: 20))
                            .listRowBackground(Color.clear.id("back-\(i)"))
                            .listRowSeparator(.hidden)
                    }
                }
            case "list-controls": ListControls()
            case "nested-toggle":
                List {
                    ScrollView {
                        Toggle(isOn: .constant(false)) {
                            Color.blue.id("label").containerRelativeFrame(.vertical, count: 5, spacing: 0)
                        }
                        .background { Color.red.id("toggle") }
                    }
                    .frame(height: 100)
                }
            case "link-width":
                NavigationStack {
                    List {
                        Color.blue.id("ordinary-row")
                        NavigationLink { EmptyView() } label: { Color.blue.id("link-label") }
                        NavigationLink { EmptyView() } label: { Color.blue.id("hidden-label") }
                            .navigationLinkIndicatorVisibility(.hidden)
                    }.listStyle(.plain)
                }
            case "grid-height":
                VStack(spacing: 0) {
                    ForEach(2...3, id: \.self) { rows in
                        LazyVGrid(columns: [GridItem(.adaptive(minimum: 40), spacing: 4)], spacing: 5) {
                            ForEach(0..<(2 * rows - 1), id: \.self) { i in
                                Color.blue.id("cell-\(rows)-\(i)").frame(height: 49.0 / 3)
                            }
                        }.background { Color.red.id("grid-\(rows)") }
                    }
                }.frame(width: 100).frame(maxHeight: .infinity, alignment: .top)
            case "row-centers":
                List {
                    HStack {
                        Color.red.id("tall").frame(width: 20, height: 167 * (1.0 / 3))
                        Color.blue.id("short").frame(width: 20, height: 48)
                    }
                    HStack {
                        Color.red.id("large").frame(width: 20, height: 80 * (1.0 / 3))
                        Color.blue.id("small").frame(width: 20, height: 23)
                    }
                }
            case "cover": Cover()
            case "cover-stack": NavigationStack { Cover() }
            case "cover-tab": TabView { Cover().tabItem { Label("One", systemImage: "circle") } }
            case "cover-background": Text("Centre").accessibilityIdentifier("title").frame(maxWidth: .infinity, maxHeight: .infinity)
                    .background { photo.accessibilityIdentifier("photo").scaledToFill().ignoresSafeArea() }
            case "tall-text": Text(String(repeating: "Many words. ", count: 400)).accessibilityIdentifier("tall-text")
            case "tall-pushed": NavigationStack { Color.red.accessibilityIdentifier("tall-child").frame(width: 100, height: 1000) }
            case "pages-both":
                if #available(iOS 18.0, *) {
                    ScrollView([.horizontal, .vertical]) {
                        Color.blue.frame(width: 1600, height: 3000).accessibilityIdentifier("pages")
                    }
                    .scrollTargetBehavior(.paging)
                    .onScrollGeometryChange(for: CGFloat.self, of: { $0.contentOffset.x }) { _, x in print("page-x", x) }
                }
            case "changing-pins": NavigationStack { ChangingPins() }
            case "pinned-title":
                if #available(iOS 18.0, *) { NavigationStack { PinnedTitle() } }
            case "pinned-drawer":
                if #available(iOS 18.0, *) {
                    NavigationStack { PinnedTitle().searchable(text: .constant(""), placement: .navigationBarDrawer(displayMode: .always)) }
                }
            case "list-drawer":
                NavigationStack {
                    List {
                        Section { Text("Apple") } header: { Text("Fruit").accessibilityIdentifier("fruit-header") }
                    }
                    .navigationTitle("Search").navigationBarTitleDisplayMode(.inline)
                    .searchable(text: .constant(""), placement: .navigationBarDrawer(displayMode: .always))
                }
            case "mixed-glass":
                if #available(iOS 26.0, *) { MixedGlass() }
            case "glass-buttons":
                if #available(iOS 26.0, *) {
                    VStack(spacing: 16) {
                        Button {} label: { Text("OK").accessibilityIdentifier("regular-label") }
                            .buttonStyle(.glassProminent).accessibilityIdentifier("regular")
                        Button {} label: { Text("Continue").accessibilityIdentifier("large-label") }
                            .buttonStyle(.glassProminent).controlSize(.large).accessibilityIdentifier("large")
                        Button {} label: { Label("Share", systemImage: "square.and.arrow.up").accessibilityIdentifier("share-label") }
                            .buttonStyle(.glass).controlSize(.large).accessibilityIdentifier("share")
                    }
                }
            case "bar-grouped": GroupedBar()
            case "bar-background": BarBackground()
            case "bar-subtitle":
                if #available(iOS 26.0, *) { BarSubtitle() }
            case "toolbar-model": ToolbarModel()
            case "toolbar-press": ToolbarPress()
            case "bar-touches":
                NavigationStack {
                    Top().toolbar {
                        ToolbarItemGroup(placement: .bottomBar) {
                            Button("Off") { print("bar off") }.disabled(true).accessibilityIdentifier("bar-off")
                            Button("Rename") { print("bar rename") }.accessibilityIdentifier("bar-rename")
                            Text("Info").accessibilityIdentifier("bar-info")
                            Button("Go") { print("bar go") }.accessibilityIdentifier("bar-go")
                        }
                        ToolbarItem(placement: .bottomBar) {
                            Button { print("bar done") } label: { Text("Done").contentShape(Circle()) }.accessibilityIdentifier("bar-done")
                        }
                    }
                }
            case "bar-none": NavigationStack { Top() }
            case "bar-keyboard": NavigationStack { Top().toolbar { ToolbarItem(placement: .keyboard) { Text("Done") } } }
            case "bar-bottom": NavigationStack { Top().toolbar { ToolbarItem(placement: .bottomBar) { Text("Edit") } } }
            case "bar-item": NavigationStack { Top().toolbar { ToolbarItem(placement: .topBarTrailing) { Text("Edit") } } }
            case "tab-short": TabView { Text("Page").tabItem { Label("One", systemImage: "circle") } }
            case "tab-sidebar": if #available(iOS 18.0, *) { DisabledSidebar() }
            case "fixed-page":
                TabView(selection: Binding(get: { 0 }, set: { print("rejected page", $0) })) {
                    Color.red.tag(0)
                    Color.blue.tag(1)
                }.tabViewStyle(.page)
            case "tab-disabled":
                TabView {
                    Text("First").tabItem { Text("One") }
                    Text("Second").tabItem { Text("Two") }
                }.environment(\.isEnabled, false)
            case "tab-long": TabView { Text("Page").tabItem { Label("Recommendations", systemImage: "circle") } }
            case "tab-minimized": if #available(iOS 26.0, *) { MinimizedTab() }
            case "tall": Color.red.accessibilityIdentifier("tall-child").frame(width: 100, height: 1000)
            case "color-spaces": ColorSpaces()
            case "material-lines": MaterialLineProbe()
            case "material-ink": MaterialInkProbe()
            case "display-fill": SurfaceProbe()
            case "solid-fills": SolidFills()
            case "color-opacity": ColorOpacity()
            case "foreground": ForegroundPage()
            case "padded-ramp":
                let a = Color(red: 0.17, green: 0.25, blue: 0.84)
                let b = Color(red: 0.11, green: 0.84, blue: 0.58)
                let c = Color(red: 0.94, green: 0.92, blue: 0.05)
                let left = UnitPoint(x: 0.25, y: 0.5), right = UnitPoint(x: 0.75, y: 0.5)
                VStack {
                    LinearGradient(colors: [a, b, c], startPoint: left, endPoint: right)
                        .frame(width: 288, height: 56).accessibilityIdentifier("forward-ramp")
                    LinearGradient(colors: [a, b, c], startPoint: right, endPoint: left)
                        .frame(width: 288, height: 56).accessibilityIdentifier("reversed-ramp")
                    RadialGradient(colors: [a, b, c], center: .center, startRadius: 24, endRadius: 92)
                        .frame(width: 288, height: 56).accessibilityIdentifier("radial-ramp")
                }
            case "sharp-ramp":
                let edge = Gradient(stops: [.init(color: .red, location: 0), .init(color: .red, location: 0.5),
                                            .init(color: .blue, location: 0.5), .init(color: .blue, location: 1)])
                HStack {
                    Rectangle().fill(edge.colorSpace(.perceptual)).frame(width: 40, height: 513).accessibilityIdentifier("sampled")
                    Rectangle().fill(edge.colorSpace(.device)).frame(width: 40, height: 513).accessibilityIdentifier("hard")
                }
            case "dark-ramp":
                HStack {
                    Rectangle().fill(Gradient(colors: [.black, .white]).colorSpace(.perceptual))
                        .frame(width: 60, height: 240).accessibilityIdentifier("from-black")
                    Rectangle().fill(Gradient(colors: [Color(red: 1, green: 0.5, blue: 0), .black]).colorSpace(.perceptual))
                        .frame(width: 60, height: 240).accessibilityIdentifier("to-black")
                    Rectangle().fill(Gradient(colors: [.white, .black]).colorSpace(.device))
                        .frame(width: 60, height: 240).accessibilityIdentifier("device-fade")
                }
            case "color-boundary":
                RampBoundary()
            case "black-limit":
                let red = Color(red: 1, green: 0, blue: 0)
                let dim = Color(red: 1e-12, green: 0, blue: 0)
                let plum = Color(red: 64 / 255, green: 0, blue: 1)
                let mint = Color(red: 9 / 255, green: 1, blue: 152 / 255)
                HStack {
                    LinearGradient(colors: [.black, red], startPoint: .top, endPoint: .bottom)
                        .frame(width: 52, height: 401).accessibilityIdentifier("black-red")
                    LinearGradient(colors: [dim, red], startPoint: .top, endPoint: .bottom)
                        .frame(width: 52, height: 401).accessibilityIdentifier("dim-red")
                    LinearGradient(colors: [red, dim], startPoint: .top, endPoint: .bottom)
                        .frame(width: 52, height: 401).accessibilityIdentifier("red-dim")
                    LinearGradient(colors: [plum, mint], startPoint: .top, endPoint: .bottom)
                        .frame(width: 52, height: 401).accessibilityIdentifier("plum-mint")
                    LinearGradient(colors: [mint, plum], startPoint: .top, endPoint: .bottom)
                        .frame(width: 52, height: 401).accessibilityIdentifier("mint-plum")
                }
            case "tone-ramp":
                let black = Color(white: 0.015), white = Color(white: 0.815)
                let berry = Color(red: 0.99, green: 0.01, blue: 0.30)
                let deep = Color(red: 0.02, green: 0.14, blue: 0.96)
                let violet = Color(red: 16 / 255, green: 0, blue: 1)
                let lemon = Color(red: 1, green: 1, blue: 32 / 255)
                HStack {
                    Rectangle().fill(Gradient(colors: [black, white]).colorSpace(.perceptual))
                        .frame(width: 56, height: 401).accessibilityIdentifier("neutral-curve")
                    Rectangle().fill(Gradient(colors: [black, white]).colorSpace(.device))
                        .frame(width: 56, height: 401).accessibilityIdentifier("neutral-device")
                    LinearGradient(colors: [berry, deep], startPoint: .top, endPoint: .bottom)
                        .frame(width: 56, height: 401).accessibilityIdentifier("saturated-curve")
                    LinearGradient(colors: [deep, berry], startPoint: .top, endPoint: .bottom)
                        .frame(width: 56, height: 401).accessibilityIdentifier("saturated-return")
                    LinearGradient(colors: [violet, lemon], startPoint: .top, endPoint: .bottom)
                        .frame(width: 56, height: 401).accessibilityIdentifier("opposing-colors")
                }
            case "wide-mesh":
                if #available(iOS 18.0, *) {
                    MeshGradient(width: 2, height: 2, points: [[0, 0], [1, 0], [0, 1], [1, 1]],
                                 colors: [.clear, .clear, .clear, .clear],
                                 background: Color(.displayP3, red: 1, green: 0, blue: 0, opacity: 0.5))
                        .frame(width: 40, height: 40).background(Color.black).accessibilityIdentifier("wide-mesh")
                }
            case "wide-gradient":
                HStack {
                    Rectangle().fill(Gradient(colors: [Color(red: -0.5, green: 1, blue: 0), .white]).colorSpace(.perceptual))
                        .frame(width: 80, height: 200).accessibilityIdentifier("wide-gradient")
                    Rectangle().fill(Gradient(colors: [
                        Color(red: 1, green: 0, blue: 0, opacity: 0.001), Color(red: 0, green: 0, blue: 1)
                    ]).colorSpace(.device))
                        .frame(width: 80, height: 200).background(Color.black).accessibilityIdentifier("alpha-gradient")
                }
            default: LayoutPage()
            }
        }
    }
}

private struct MeasureProbe: UIViewRepresentable {
    let inspect: () -> Void
    func makeUIView(context: Context) -> UIView { UIView() }
    func updateUIView(_ view: UIView, context: Context) { inspect(); view.tag = 37 }
    func sizeThatFits(_ proposal: ProposedViewSize, uiView: UIView, context: Context) -> CGSize? {
        CGSize(width: CGFloat(uiView.tag), height: 16)
    }
    static func check() {
        weak var host: UIView?
        var updates = 0
        let controller = UIHostingController(rootView: MeasureProbe {
            updates += 1
            // Bound recursion even if a sizing query re-enters this update.
            if updates == 1 {
                _ = host?.sizeThatFits(CGSize(width: 40, height: 20))
                _ = host?.intrinsicContentSize
            }
        })
        host = controller.view
        updates = 0
        let size = controller.sizeThatFits(in: .zero)
        print("measure updates \(updates) width \(Int(size.width))")
    }
}

private struct SheetSurfaceLabel: View {
    @Environment(\.backgroundMaterial) private var material
    var body: some View {
        Text(material == nil ? "Solid" : "Material").accessibilityIdentifier("surface")
    }
}

private struct SheetSurface: View {
    @State private var shown = false
    @State private var custom = false
    @State private var size: PresentationDetent = .height(200)
    var body: some View {
        ZStack {
            Color.white.overlay(alignment: .leading) {
                HStack(spacing: 50) {
                    Color.black.frame(width: 14)
                    Color.black.frame(width: 14)
                }.padding(.leading, 9)
            }
            Button("Open") { shown = true }.accessibilityIdentifier("open")
        }
        .sheet(isPresented: $shown) {
            Group {
                if custom { content.presentationBackground(Color.red) }
                else { content }
            }
            .presentationDetents([.height(200), .large], selection: $size)
            .presentationDragIndicator(.visible)
        }
    }
    var content: some View {
        VStack(spacing: 14) {
            SheetSurfaceLabel()
            Button("Background") { custom.toggle() }.accessibilityIdentifier("background")
            Button("Size") { size = size == .large ? .height(200) : .large }.accessibilityIdentifier("size")
        }
    }
}

private struct LockedScroll: UIViewRepresentable {
    final class Scroll: UIScrollView {
        override var isScrollEnabled: Bool {
            didSet { accessibilityIdentifier = isScrollEnabled ? "scroll-enabled" : "scroll-locked" }
        }
    }
    func makeUIView(context: Context) -> Scroll {
        let view = Scroll()
        view.isScrollEnabled = false
        return view
    }
    func updateUIView(_ view: Scroll, context: Context) {}
}

private final class SheetDelegate: NSObject, UISheetPresentationControllerDelegate {}
private struct DelegateSheet: View {
    @State private var shown = false
    @State private var useDefaults = false
    private let replacement = SheetDelegate()
    var body: some View {
        Button("Open") { shown = true }.accessibilityIdentifier("open")
            .sheet(isPresented: $shown) {
                if useDefaults {
                    Text("Default").accessibilityIdentifier("default-sheet")
                } else {
                    VStack {
                        LockedScroll().frame(width: 180, height: 80)
                        Button("Replace delegate") {
                            let window = UIApplication.shared.connectedScenes.compactMap { ($0 as? UIWindowScene)?.windows.first(where: \.isKeyWindow) }.first
                            guard let sheet = window?.rootViewController?.presentedViewController?.sheetPresentationController else { return }
                            sheet.delegate = replacement
                            sheet.selectedDetentIdentifier = .large
                        }.accessibilityIdentifier("replace")
                        Button("Reset") { useDefaults = true }.accessibilityIdentifier("reset")
                    }
                    .presentationDetents([.medium, .large])
                    .presentationBackground(Color.red)
                    .interactiveDismissDisabled()
                }
            }
    }
}

@MainActor private func descendants(_ view: UIView) -> [UIView] {
    [view] + view.subviews.flatMap(descendants)
}

@MainActor private var windowViews: [UIView] {
    UIApplication.shared.connectedScenes.compactMap { ($0 as? UIWindowScene)?.windows.first(where: \.isKeyWindow) }
        .first.map(descendants) ?? []
}

private struct ToolbarModel: View {
    @State private var expanded = true
    @State private var first: UIBarButtonItem?

    private func inspect() {
        let views = windowViews
        guard let nav = views.compactMap({ $0 as? UINavigationBar }).first, let top = nav.topItem,
              let bottom = views.compactMap({ $0 as? UIToolbar }).first else { print("model missing"); return }
        func title(_ view: UIView?, in bar: UIView) -> String {
            guard let view, view.isDescendant(of: bar) else { return "detached" }
            let labels = descendants(view).compactMap { ($0 as? UILabel)?.text }
            return labels.isEmpty ? "empty" : labels.joined()
        }
        func titles(_ items: [UIBarButtonItem]?, in bar: UIView) -> String {
            (items ?? []).map { title($0.customView, in: bar) }.joined(separator: ",")
        }
        let left = titles(top.leftBarButtonItems, in: nav), right = titles(top.rightBarButtonItems, in: nav)
        let same = first == nil || top.leftBarButtonItem === first
        if first == nil { first = top.leftBarButtonItem }
        print("model", left, title(top.titleView, in: nav), right, titles(bottom.items, in: bottom),
              top.leftBarButtonItem?.isEnabled == true, same)
    }

    var body: some View {
        NavigationStack {
            VStack {
                Button("Inspect", action: inspect).accessibilityIdentifier("inspect")
                Button("Toggle") { expanded.toggle() }.accessibilityIdentifier("toggle-items")
            }.toolbar {
                ToolbarItem(placement: .topBarLeading) {
                    ForEach(0..<1) { _ in Button("L") { print("hit L") }.disabled(!expanded).accessibilityIdentifier("lead") }
                }
                ToolbarItem(placement: .principal) {
                    Group { Text("P"); Text("Q") }.font(.caption2)
                }
                ToolbarItem(placement: .topBarTrailing) {
                    Group { Button("A") { print("hit A") } }.tint(.blue).accessibilityIdentifier("inner")
                }
                ToolbarItem(placement: .topBarTrailing) {
                    ForEach(0..<(expanded ? 1 : 0)) { _ in Button("B") { print("hit B") }.accessibilityIdentifier("outer") }
                }
                ToolbarItem(placement: .bottomBar) {
                    Group { Text("X"); Text("Y") }.font(.caption2)
                }
                if #available(iOS 26.0, *) { ToolbarSpacer(.flexible, placement: .bottomBar) }
                ToolbarItem(placement: .bottomBar) {
                    ForEach(0..<(expanded ? 1 : 0)) { _ in Button("D") { print("hit D") }.accessibilityIdentifier("bottom") }
                }
            }
        }
    }
}

private struct ToolbarPress: View {
    private func observe() {
        guard let top = windowViews.compactMap({ $0 as? UINavigationBar }).first?.topItem else { return }
        for (name, item) in [("plain", top.leftBarButtonItem), ("faded", top.rightBarButtonItem)] {
            guard let button = item?.customView as? UIControl, let label = button.subviews.first else { continue }
            if name == "plain" {
                label.alpha = 0.4
                print("native symbol", button is UIButton)
            }
            // Read the actual press and release, including repeated highlight assignments during a drag.
            for (event, phase) in [(UIControl.Event.touchDown, "down"), (.touchDragInside, "move"),
                                   (.touchUpInside, "up"), (.touchUpOutside, "out")] {
                button.addAction(UIAction { [weak button, weak label] _ in
                    guard let button, let label else { return }
                    let alpha = label.alpha * button.alpha * CGFloat(button.layer.opacity)
                    print("press", name, phase, button.isHighlighted, Int((100 * alpha).rounded()))
                }, for: event)
            }
        }
        print("observing")
    }

    var body: some View {
        NavigationStack {
            Button("Observe", action: observe).accessibilityIdentifier("observe").toolbar {
                ToolbarItem(placement: .topBarLeading) {
                    Button { print("hit plain") } label: { Image(systemName: "star.fill") }
                        .accessibilityLabel("Star").accessibilityIdentifier("plain")
                }
                ToolbarItem(placement: .topBarTrailing) {
                    Button { print("hit faded") } label: { Image(systemName: "heart.fill").opacity(0.6) }
                        .accessibilityLabel("Heart").accessibilityIdentifier("faded")
                }
            }
        }
    }
}

private struct LayerPair: Layout {
    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
        CGSize(width: 72, height: 26)
    }
    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {
        for (i, tile) in subviews.enumerated() {
            tile.place(at: CGPoint(x: bounds.minX + 28 * CGFloat(i), y: bounds.minY),
                       anchor: .topLeading, proposal: ProposedViewSize(width: 44, height: 26))
        }
    }
}

private struct StackOrder: View {
    @State private var flipped = false
    var body: some View {
        VStack(spacing: 16) {
            HStack(spacing: -30) {
                Button { flipped = true } label: { Color.red.frame(width: 70, height: 44) }
                    .buttonStyle(.plain).accessibilityLabel("Red card").accessibilityIdentifier("h-red")
                    .zIndex(flipped ? -3 : 1).offset(x: 0)
                Button { flipped = false } label: { Color.blue.frame(width: 70, height: 44) }
                    .buttonStyle(.plain).accessibilityLabel("Blue card").accessibilityIdentifier("h-blue")
            }
            VStack(spacing: -24) {
                Color.red.id("v-red").frame(width: 58, height: 40)
                Color.blue.id("v-blue").frame(width: 58, height: 40).zIndex(-1).padding(0)
            }
            HStack(spacing: -22) {
                ForEach(0..<3) { i in
                    (i == 0 ? Color.red : i == 1 ? .blue : .green)
                        .id("tie-\(i)").frame(width: 50, height: 38).zIndex(i == 2 ? -1 : 1)
                }
            }
            ZStack {
                Color.red.id("z-red").frame(width: 51, height: 44).zIndex(1).scaleEffect(1)
                Color.blue.frame(width: 51, height: 44)
            }
            ZStack {
                HStack { Color.red.frame(width: 46, height: 38).zIndex(10) }
                Color.blue.id("nested").frame(width: 46, height: 38)
            }
            HStack(spacing: -12) {
                Group {
                    Color.green.id("group-green").frame(width: 40, height: 24)
                    Color.red.id("group-red").frame(width: 40, height: 24)
                }.zIndex(2)
                Color.blue.frame(width: 40, height: 24)
            }
            HStack(spacing: 16) {
                Grid(horizontalSpacing: 0) {
                    GridRow {
                        Color.red.id("cell").frame(width: 44, height: 26).zIndex(1)
                        Color.blue.frame(width: 44, height: 26).offset(x: -16)
                    }
                }
                LazyVGrid(columns: [GridItem(.fixed(44), spacing: 0), GridItem(.fixed(44))]) {
                    Color.red.id("lazy").frame(height: 26).zIndex(1)
                    Color.blue.frame(height: 26).offset(x: -16)
                }.frame(width: 88)
                LayerPair() {
                    Color.red.id("tile").zIndex(1)
                    Color.blue
                }
            }
        }
    }
}

private struct ListControls: View {
    @State private var count = 1
    @State private var on = true
    var body: some View {
        VStack(spacing: 8) {
            List {
                HStack {
                    Color.red.frame(width: 23, height: 130)
                    VStack(alignment: .leading, spacing: 22) {
                        Stepper(value: $count, in: 0...3) {
                            Color.blue.id("step-label").frame(width: 20, height: 16)
                        }.background { Color.gray.id("step-box") }
                        Toggle(isOn: $on) {
                            Color.blue.id("toggle-label").frame(width: 20, height: 22)
                        }.background { Color.gray.id("toggle-box") }
                        Text("Value \(count), \(on ? 1 : 0)").accessibilityIdentifier("summary")
                    }
                }
                VStack {
                    Toggle(isOn: .constant(false)) {
                        Color.blue.id("tall-label").frame(width: 20, height: 48)
                    }.background { Color.gray.id("tall-toggle") }
                }
            }
            Stepper(value: $count, in: 0...3) {
                Color.blue.id("outer-label").frame(width: 20, height: 16)
            }.background { Color.gray.id("outer-step") }
        }
    }
}

private struct DisabledSection: View {
    @State private var locked = true
    var body: some View {
        if UserDefaults.standard.bool(forKey: "list") {
            List { sections.disabled(false) }
        } else {
            Form { sections }
        }
    }
    @ViewBuilder var sections: some View {
        Section { Button("Edit") { locked.toggle() }.accessibilityIdentifier(locked ? "unlock" : "lock") }
        Section {
            Picker("Range", selection: Binding(get: { 0 }, set: { print("section pick", $0) })) {
                Text("Day").tag(0)
                Text("Week").tag(1)
            }.pickerStyle(.segmented).accessibilityIdentifier("period")
            LabeledContent("Length", value: "Two").onTapGesture { print("section row") }.accessibilityIdentifier("length")
        } header: {
            Text("Time").onTapGesture { print("section header") }.accessibilityIdentifier("heading")
        } footer: {
            Text("Details").onTapGesture { print("section footer") }.accessibilityIdentifier("note")
        }
        .disabled(locked)
        Section { Button("Other") { print("section other") }.accessibilityIdentifier("other") }
    }
}

/// Disable the tab view while its sidebar is open, keeping the existing rows mounted.
@available(iOS 18.0, *) struct DisabledSidebar: View {
    @State private var enabled = true
    var body: some View {
        TabView {
            Button("Disable") { enabled = false }.accessibilityIdentifier("disable-tabs").tabItem { Text("One") }
            Text("Second").tabItem { Text("Two") }
        }
        .tabViewStyle(.sidebarAdaptable)
        .environment(\.isEnabled, enabled)
    }
}

/// A section under a large title. Leave rows below the target so scrolling to it never hits the end.
@available(iOS 18.0, *) struct PinnedTitle: View {
    @State private var position = ScrollPosition(idType: Int.self)
    var body: some View {
        ScrollViewReader { proxy in
            ScrollView {
                LazyVStack(spacing: 0, pinnedViews: .sectionHeaders) {
                    Section {
                        HStack {
                            Button("Reader") { proxy.scrollTo(20, anchor: .bottom) }.accessibilityIdentifier("reader")
                            Button("Position") { position.scrollTo(id: 20, anchor: .bottom) }.accessibilityIdentifier("position")
                            Button("Near") { proxy.scrollTo(13, anchor: .bottom) }.accessibilityIdentifier("near")
                            Button("Near ID") { position.scrollTo(id: 13, anchor: .bottom) }.accessibilityIdentifier("near-id")
                        }
                        .frame(height: 36)
                        ForEach(0..<30, id: \.self) { i in
                            Text("Row \(i)").frame(height: 44).accessibilityIdentifier("row-\(i)").id(i)
                        }
                    } header: {
                        Text("Rows").frame(maxWidth: .infinity, minHeight: 32).background(.yellow).accessibilityIdentifier("pinned-header")
                    }
                }
                .scrollTargetLayout()
            }
            .scrollPosition($position)
            .navigationTitle("Rows")
        }
    }
}

/// Keep the same scroll view while moving it out from under the bar or turning off header pinning.
struct ChangingPins: View {
    @State private var moved = false
    @State private var pinned = true
    var body: some View {
        VStack(spacing: 0) {
            Color.clear.frame(height: moved ? 40 : 0)
            ScrollView {
                LazyVStack(spacing: 0, pinnedViews: pinned ? .sectionHeaders : []) {
                    Section {
                        Color.blue.frame(height: 1600).accessibilityIdentifier("body")
                    } header: {
                        HStack {
                            Button("Move") { moved = true }.accessibilityIdentifier("move")
                            Button("Unpin") { pinned = false }.accessibilityIdentifier("unpin")
                        }
                        .frame(height: 40).background { Color.yellow.id("header") }
                    }
                }
            }
        }
        .navigationTitle("Rows")
    }
}

@available(iOS 26.0, *)
private struct MixedGlass: View {
    func pane(_ id: String, _ glass: Glass) -> some View {
        Color.clear.frame(width: 56, height: 48).glassEffect(glass).accessibilityIdentifier(id)
    }
    var body: some View {
        VStack(spacing: 48) {
            HStack(spacing: 48) { pane("regular", .regular); pane("clear", .clear) }
            GlassEffectContainer(spacing: 32) {
                HStack(spacing: 44) {
                    HStack(spacing: 4) { pane("left", .regular); pane("right", .regular) }
                    pane("middle", .clear)
                    pane("last", .regular)
                }
            }
            GlassEffectContainer {
                HStack(spacing: 48) { pane("alone", .regular); pane("invisible", .clear).opacity(0) }
            }
            GlassEffectContainer {
                HStack(spacing: 48) { pane("dim", .regular).opacity(0.5); pane("faint", .clear).opacity(0.5) }
            }
        }.frame(maxWidth: .infinity, maxHeight: .infinity).background(Color.black)
    }
}

/// A headerless list. The row background marks the card bounds independently of the text metrics.
struct GroupedBar: View {
    let inline = UserDefaults.standard.bool(forKey: "inline")
    @State private var details = false

    var body: some View {
        NavigationStack {
            let rows = List {
                Text("First").listRowBackground(Color.yellow.id("first-card"))
            }
            .navigationTitle("Saved")
            .navigationBarTitleDisplayMode(inline ? .inline : .large)
            if #available(iOS 26.0, *) {
                let page = rows.navigationSubtitle("Default").navigationSubtitle(details ? "Updated" : "")
                    .toolbar {
                        ToolbarItem(placement: .topBarTrailing) {
                            Button("Info") { details.toggle() }.accessibilityIdentifier("toggle-info")
                        }
                    }
                if inline { page } else { page.searchable(text: .constant("")) }
            } else { rows }
        }
    }
}

/// The same coloured navigation bar over static content and both kinds of scrolling title.
struct BarBackground: View {
    let page = UserDefaults.standard.string(forKey: "content")
    let visibility = UserDefaults.standard.string(forKey: "visibility")
    @State private var showBackground = true

    @ViewBuilder var content: some View {
        switch page {
        case "list":
            List {
                ForEach(0..<40, id: \.self) { i in
                    Text("Row \(i)").accessibilityIdentifier("row-\(i)")
                }
            }
        case "scroll":
            ScrollView { Color.white.frame(height: 1800).accessibilityIdentifier("body") }
        case "subtitle":
            if #available(iOS 26.0, *) {
                VStack(spacing: 0) {
                    Color.white.frame(height: 24).accessibilityIdentifier("body")
                    Button("Toggle background") { showBackground.toggle() }
                        .accessibilityIdentifier(showBackground ? "hide-fill" : "show-fill")
                    Spacer()
                }
                .navigationSubtitle("Four items")
                .toolbarBackground(showBackground ? Visibility.visible : .hidden, for: .navigationBar)
            }
        default:
            VStack { Text("Page").accessibilityIdentifier("body") }
        }
    }

    var body: some View {
        NavigationStack {
            let styled = content.navigationTitle("More")
                .navigationBarTitleDisplayMode(page == "inline" ? .inline : .automatic)
                .toolbarBackground(Color.yellow, for: .navigationBar)
            switch visibility {
            case "visible": styled.toolbarBackground(.visible, for: .navigationBar)
            case "hidden": styled.toolbarBackground(.hidden, for: .navigationBar)
            default: styled
            }
        }
    }
}

/// The large title's subtitle over both kinds of scrolling content, with or without a search field under it. "Again" lays
/// the page out once more wherever it is scrolled, "Open" pushes another one.
@available(iOS 26.0, *) struct BarSubtitle: View {
    @State private var count = 0
    @State private var opened = false
    @State private var query = ""

    @ViewBuilder var content: some View {
        if UserDefaults.standard.string(forKey: "content") == "list" {
            List {
                ForEach(0..<40, id: \.self) { i in Text("Row \(i)").accessibilityIdentifier("row-\(i)") }
            }
        } else {
            ScrollView { Color.white.frame(height: 1800).accessibilityIdentifier("body") }
        }
    }

    @ViewBuilder var page: some View {
        if UserDefaults.standard.bool(forKey: "search") {
            content.searchable(text: $query, placement: .navigationBarDrawer(displayMode: .automatic))
        } else { content }
    }

    var body: some View {
        NavigationStack {
            page.navigationTitle("Home").navigationSubtitle("Laid out \(count)")
                .onAppear {
                    let sample = UILabel()
                    sample.font = .systemFont(ofSize: 11, weight: .medium)
                    sample.text = "Laid out 0"
                    print("subtitle natural width", sample.intrinsicContentSize.width)
                }
                .toolbar {
                    ToolbarItem { Button("Again") { count += 1 }.accessibilityIdentifier("again") }
                    ToolbarItem { Button("Open") { opened = true }.accessibilityIdentifier("open") }
                }
                .navigationDestination(isPresented: $opened) { Text("Detail").accessibilityIdentifier("detail") }
        }
    }
}

/// A view at the top of its safe area.
struct Top: View {
    var body: some View { Color.red.accessibilityIdentifier("top").frame(height: 100).frame(maxHeight: .infinity, alignment: .top) }
}
/// A lone tab that minimizes beside its accessory.
@available(iOS 26.0, *) struct MinimizedTab: View {
    var body: some View {
        TabView { ScrollView { Color.red.frame(height: 3000) }.tabItem { Label("One", systemImage: "circle") } }
            .tabBarMinimizeBehavior(.onScrollDown).tabViewBottomAccessory { Text("Playing").accessibilityIdentifier("accessory") }
    }
}
/// A layout with a size of its own around whatever is in it.
struct Fixed: Layout {
    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize { CGSize(width: 60, height: 60) }
    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {
        for s in subviews { s.place(at: bounds.origin, proposal: proposal) }
    }
}

/// a square picture
let photo = Image(uiImage: UIGraphicsImageRenderer(size: CGSize(width: 100, height: 100)).image { c in
    UIColor.systemBlue.setFill(); c.fill(CGRect(x: 0, y: 0, width: 100, height: 100))
    UIColor.white.setFill(); c.cgContext.fillEllipse(in: CGRect(x: 10, y: 10, width: 80, height: 80))
}).resizable()

struct Box<Content: View>: View {
    let name: String, width: CGFloat, height: CGFloat, content: Content
    init(_ name: String, _ width: CGFloat, _ height: CGFloat, @ViewBuilder content: () -> Content) {
        self.name = name; self.width = width; self.height = height; self.content = content()
    }
    var body: some View {
        content.frame(width: width, height: height).background { Color.yellow.opacity(0.3).accessibilityIdentifier("box-" + name) }
    }
}
extension Color { func id(_ id: String) -> some View { accessibilityIdentifier(id) } }

struct LayoutPage: View {
    init() {
        let star: LocalizedStringKey = "Mark \(Image(systemName: "star"))"
        let heart: LocalizedStringKey = "Mark \(Image(systemName: "heart"))"
        let same: LocalizedStringKey = "Mark \(Image(systemName: "star"))"
        precondition(star != heart && Text(star) != Text(heart), "different inline images must compare unequal")
        precondition(star == same && Text(star) == Text(same), "identical inline images must compare equal")
    }
    let long = "A fairly long piece of text that cannot fit"
    var body: some View {
        HStack(alignment: .top, spacing: 6) {
            VStack(spacing: 6) { priorities; frames }
            VStack(spacing: 6) { backgrounds; texts }
        }
    }
    @ViewBuilder var priorities: some View {
        Box("two", 180, 20) { HStack(spacing: 0) {
            Color.green.id("two-low").frame(minWidth: 50, maxWidth: .infinity)
            Color.blue.id("two-high").frame(minWidth: 20, maxWidth: .infinity).layoutPriority(1)
        } }
        Box("three", 180, 20) { HStack(spacing: 10) {
            Color.green.id("three-0").frame(minWidth: 20, maxWidth: 100)
            Color.blue.id("three-2").frame(minWidth: 20, maxWidth: 80).layoutPriority(2)
            Color.orange.id("three-1").frame(minWidth: 30, maxWidth: .infinity).layoutPriority(1)
        } }
        Box("nan", 180, 20) { HStack(spacing: 0) {
            Color.green.id("nan-a").layoutPriority(.nan)
            Color.blue.id("nan-b")
            Color.red.id("nan-c").layoutPriority(.nan)
        } }
        Box("column", 60, 60) { VStack(spacing: 0) {
            Color.green.id("column-low").frame(minHeight: 10, maxHeight: .infinity)
            Color.blue.id("column-high").layoutPriority(1)
        } }
        Box("maximum", 172, 24) { Text(long).lineLimit(1).accessibilityIdentifier("maximum-text") }
        Box("squeezed", 180, 24) { HStack(spacing: 8) {
            Text(long).lineLimit(1).layoutPriority(1).accessibilityIdentifier("squeezed-high")
            Text("Secondary text").lineLimit(1).accessibilityIdentifier("squeezed-low")
        } }
        Box("rich", 180, 24) { HStack(spacing: 8) {
            Text(long).lineLimit(1).layoutPriority(1).accessibilityIdentifier("rich-high")
            (Text("Secondary ").bold() + Text("text").foregroundColor(.red)).lineLimit(1).accessibilityIdentifier("rich-low")
        } }
        Box("short", 180, 24) { HStack(spacing: 8) {
            Text(long).lineLimit(1).layoutPriority(1).accessibilityIdentifier("short-high")
            Text("i").accessibilityIdentifier("short-low")
        } }
    }
    @ViewBuilder var frames: some View {
        Box("both", 150, 40) {
            photo.accessibilityIdentifier("both-photo").scaledToFill().frame(minWidth: 0, maxWidth: .infinity, minHeight: 0, maxHeight: .infinity)
                .background { Color.red.id("both-frame") }.clipped()
        }
        Box("banner", 150, 60) { photo.accessibilityIdentifier("banner-photo").scaledToFill().frame(maxWidth: .infinity, maxHeight: 40).clipped() }
        Box("wide", 100, 20) {
            Color.blue.id("wide-child").frame(width: 160, height: 10).frame(minWidth: 0, maxWidth: .infinity).background { Color.red.id("wide-frame") }
        }
        Box("ideal", 150, 20) { HStack(spacing: 0) {
            Color.red.id("ideal").frame(idealWidth: 70).fixedSize(horizontal: true, vertical: false)
            Color.blue.id("ideal-rest")
        } }
        Box("card", 150, 40) {
            ZStack { photo.accessibilityIdentifier("card-photo").scaledToFill(); Text("Hi").accessibilityIdentifier("card-title") }
                .frame(maxWidth: .infinity, maxHeight: 40).clipped()
        }
    }
    @ViewBuilder var backgrounds: some View {
        Box("line", 150, 30) { Color.clear.background(alignment: .bottom) { Color.red.id("line").frame(height: 4) } }
        Box("dot", 150, 30) { Color.clear.background(alignment: .topTrailing) { Color.red.id("dot").frame(width: 8, height: 8) } }
        Box("mirrored", 150, 30) {
            Color.clear.background(alignment: .topLeading) { Color.red.id("mirrored").frame(width: 8, height: 8) }.environment(\.layoutDirection, .rightToLeft)
        }
        Box("behind", 150, 30) { Color.clear.background { photo.accessibilityIdentifier("behind-photo").scaledToFill() }.clipped() }
        Box("over", 150, 30) { Color.clear.overlay { photo.accessibilityIdentifier("over-photo").scaledToFill() }.clipped() }
        Box("reader", 150, 30) { GeometryReader { _ in photo.accessibilityIdentifier("reader-photo").scaledToFill() }.clipped() }
        Box("style", 150, 30) { Text("Fill").accessibilityIdentifier("style").frame(maxWidth: .infinity, maxHeight: .infinity).background(.red) }
    }
    var rich: Text { Text(long).bold() + Text(long) }
    /// text is cut to its room, not drawn over what is around it
    @ViewBuilder var texts: some View {
        Box("cut-frame", 150, 45) {
            Text(long + long).accessibilityIdentifier("cut-frame").frame(maxWidth: .infinity, maxHeight: .infinity)
                .background { Color.red.id("flex-background") }
        }
        Box("cut-overlay", 150, 45) { Color.clear.overlay { Text(long + long).padding(2).accessibilityIdentifier("cut-overlay") } }
        Box("cut-reader", 150, 45) { GeometryReader { _ in Text(long + long).accessibilityIdentifier("cut-reader") } }
        Box("cut-stack", 150, 45) { Color.clear.overlay { VStack { Text(long + long).accessibilityIdentifier("cut-stack") } } }
        Box("cut-group", 150, 45) { Color.clear.overlay { ForEach(0..<1) { _ in Text(long + long).accessibilityIdentifier("cut-group") } } }
        Box("cut-rich", 150, 45) { Color.clear.overlay { rich.accessibilityIdentifier("cut-rich") } }
        // modifiers with a height of their own are not cut
        Box("padded", 150, 20) { Color.clear.overlay { Text("Hi").accessibilityIdentifier("padded").padding(10) } }
        Box("minimum", 150, 30) { Color.clear.overlay { Text("Hi").frame(minHeight: 44).background { Color.red.id("minimum") } } }
        Box("fixed", 150, 30) { Color.clear.overlay { Fixed { Text("Hi") }.background { Color.red.id("fixed") } } }
        Box("tall", 150, 45) { Color.clear.overlay { Text(long).accessibilityIdentifier("tall").fixedSize(horizontal: false, vertical: true) } }
    }
}

private struct ListButtonInk: View {
    @State private var count = 0
    private var dot: some View { Image(systemName: "circle.fill").font(.title2) }

    var body: some View {
        VStack {
            List {
                HStack {
                    Text("Count \(count)")
                    Spacer()
                    Button { count += 1 } label: { Image(systemName: "star.fill").font(.title) }
                        .tint(.orange).accessibilityLabel("Increment").accessibilityIdentifier("increment")
                }
                HStack(spacing: 18) {
                    Button {} label: { dot.frame(width: 30, height: 30) }.accessibilityIdentifier("wrapped")
                    Button {} label: { dot.foregroundStyle(.tint) }.accessibilityIdentifier("tint")
                    Button {} label: { dot.foregroundStyle(.red) }.accessibilityIdentifier("paint")
                    Button {} label: { dot }.buttonStyle(.plain).accessibilityIdentifier("plain")
                    Button {} label: { dot }.buttonStyle(.borderless).accessibilityIdentifier("borderless")
                    Button { count -= 1 } label: { dot }.disabled(true).accessibilityIdentifier("locked")
                }
                HStack {
                    Button {} label: { dot }.accessibilityIdentifier("inherited")
                    Button {} label: { dot.foregroundColor(.blue) }.accessibilityIdentifier("override")
                }.foregroundStyle(.red)
                Button("Confirm") { count += 2 }.accessibilityIdentifier("confirm")
                Button("Remove", role: .destructive) {}.accessibilityIdentifier("remove")
                Label { Text("Archive") } icon: { dot.accessibilityIdentifier("label-icon") }
            }.listStyle(.plain)
            Button {} label: { dot }.accessibilityIdentifier("outside")
        }.tint(.blue)
    }
}

private struct ForegroundPage: View {
    @State private var showing = false
    var body: some View {
        VStack(spacing: 24) {
            HStack(spacing: 20) {
                Image(systemName: "circle.fill").foregroundStyle(.red).accessibilityIdentifier("paint")
                Image(systemName: "circle.fill").foregroundColor(.red).accessibilityIdentifier("color")
                Image(systemName: "circle.fill").foregroundStyle(.tint).accessibilityIdentifier("tinted")
                Image(systemName: "circle.fill")
                    .foregroundStyle(showing ? AnyShapeStyle(.tint) : AnyShapeStyle(.red))
                    .accessibilityIdentifier("reused")
                Button {} label: { Image(systemName: "circle.fill").font(.title) }
                    .buttonStyle(.bordered).accessibilityIdentifier("control")
            }.font(.title).tint(.red)
            Button("Show") { showing = true }.accessibilityIdentifier("show")
            if #available(iOS 26.0, *) {
                VStack(spacing: 16) {
                    HStack(spacing: 16) {
                        Button("Paint") {}.accessibilityIdentifier("inherited")
                        Button("Paint") {}.disabled(true).accessibilityIdentifier("disabled")
                    }.foregroundStyle(.red)
                    Button("Tint") {}.accessibilityIdentifier("fallback")
                    Button("Remove", role: .destructive) {}.accessibilityIdentifier("destructive")
                }.buttonStyle(.glass).tint(.blue)
            }
            Spacer()
        }
        .padding()
        .sheet(isPresented: $showing) {
            Text("Details").accessibilityIdentifier("details").presentationDetents([.height(180)])
        }
    }
}

private struct MaterialLineProbe: View {
    @State private var reduce = false

    private func card(_ key: String, _ material: Material, _ paint: Color) -> some View {
        VStack(spacing: 12) {
            Image(systemName: "circle.fill").font(.system(size: 28))
                .foregroundStyle(.secondary).accessibilityIdentifier(key + "-ink")
            Divider().accessibilityIdentifier(key + "-rule")
        }
        .frame(width: 172).padding(16)
        .background(material, in: RoundedRectangle(cornerRadius: 10))
        .padding(12).background(paint)
    }

    var body: some View {
        VStack(spacing: 12) {
            card("thin", .thin, Color(red: 0.76, green: 0.29, blue: 0.19))
            card("regular", .regular, Color(red: 0.21, green: 0.6, blue: 0.82))
            card("thick", .thick, Color(red: 0.38, green: 0.64, blue: 0.14))
            Button(reduce ? "Resume" : "Reduce") { reduce.toggle() }
                .accessibilityIdentifier("options")
        }
        .environment(\.accessibilityReduceTransparency, reduce)
    }
}

private struct MaterialInkProbe: View {
    @State private var semantic = true
    private let custom = Color(uiColor: UIColor { traits in
        traits.userInterfaceStyle == .dark
            ? UIColor(red: 235 / 255, green: 235 / 255, blue: 245 / 255, alpha: 0.6)
            : UIColor(red: 60 / 255, green: 60 / 255, blue: 67 / 255, alpha: 0.6)
    })
    var body: some View {
        VStack(spacing: 24) {
            HStack(spacing: 0) {
                Image(systemName: "circle.fill").foregroundStyle(semantic ? Color.secondary : custom)
                    .frame(width: 70, height: 76)
                Image(systemName: "circle.fill").foregroundStyle(custom)
                    .frame(width: 70, height: 76)
                Text("H").foregroundStyle(semantic ? Color.secondary : custom)
                    .frame(width: 70, height: 76)
            }
            .font(.system(size: 36, weight: .bold))
            .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 12))
            .accessibilityIdentifier("panel")
            Button(semantic ? "Paint" : "Restore") { semantic.toggle() }
                .accessibilityIdentifier("swap")
        }
        .padding(24).background(Color(red: 0.2, green: 0.75, blue: 0.38))
    }
}

private struct SurfaceProbe: View {
    @State private var enabled = false
    @State private var count = 0

    var body: some View {
        VStack(spacing: 20) {
            HStack(spacing: 30) {
                Button { count += 1 } label: { Image(systemName: "circle.fill") }
                    .accessibilityIdentifier("automatic-icon")
                Button {} label: { Image(systemName: "circle.fill").foregroundStyle(.red) }
                    .accessibilityIdentifier("painted-icon")
            }.font(.system(size: 34)).tint(.orange).disabled(!enabled)
            Button(enabled ? "Lock" : "Enable") { enabled.toggle() }.accessibilityIdentifier("permission")
            Text("Hits \(count)").accessibilityIdentifier("hits")
        }
        .padding(12)
        .background(Color(uiColor: .systemBackground))
    }
}

/// One dynamic colour painted by shapes, backgrounds, paths and UIKit, in and out of scrolling content.
private struct SolidFills: View {
    static let source = UIColor { t in
        t.userInterfaceStyle == .dark
            ? UIColor(red: 205 / 255, green: 246 / 255, blue: 0, alpha: 1)
            : UIColor(red: 0, green: 187 / 255, blue: 155 / 255, alpha: 1)
    }
    struct Outline: Shape { func path(in rect: CGRect) -> Path { Path(rect) } }
    struct Native: UIViewRepresentable {
        func makeUIView(context: Context) -> UIView { let v = UIView(); v.backgroundColor = SolidFills.source; return v }
        func updateUIView(_ v: UIView, context: Context) {}
    }
    struct Row: View {
        let id: String
        var body: some View {
            let ink = Color(uiColor: SolidFills.source)
            let side: CGFloat = 26
            HStack(spacing: 0) {
                HStack(spacing: 0) {
                    Rectangle().fill(ink).frame(width: side)
                    Circle().fill(ink).frame(width: side)
                    Color.clear.background(ink, in: RoundedRectangle(cornerRadius: 6)).frame(width: side)
                    ink.frame(width: side)
                    Color.clear.background(ink).frame(width: side)
                    Outline().fill(ink).frame(width: side)
                }
                HStack(spacing: 0) {
                    Native().frame(width: side)
                    LinearGradient(colors: [ink, ink], startPoint: .top, endPoint: .bottom).frame(width: side)
                    Image(systemName: "square.fill").resizable().foregroundStyle(ink).frame(width: side)
                    // The same paint cancels itself, and halves over black.
                    ZStack { Native(); Rectangle().fill(ink).blendMode(.difference) }.compositingGroup().frame(width: side)
                    ZStack { Color.black; Rectangle().fill(ink).opacity(0.5) }.frame(width: side)
                }
            }.frame(width: 11 * side, height: side).accessibilityIdentifier(id)
        }
    }
    @State private var scrolls = false
    @State private var exported = "none"

    /// An exported image holds the colour the app asked for.
    @MainActor private func export() {
        let ink = Color(uiColor: Self.source)
        let content = ScrollView { Rectangle().fill(ink).frame(width: 8, height: 8) }.frame(width: 8, height: 8)
        guard let image = ImageRenderer(content: content).cgImage else { return }
        var p = [UInt8](repeating: 0, count: 4)
        CGContext(data: &p, width: 1, height: 1, bitsPerComponent: 8, bytesPerRow: 4, space: CGColorSpace(name: CGColorSpace.sRGB)!,
                  bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)?.draw(image, in: CGRect(x: -4, y: -4, width: 8, height: 8))
        exported = "\(p[0]) \(p[1]) \(p[2])"
    }

    var body: some View {
        VStack(spacing: 6) {
            Row(id: "flat")
            ScrollView { Row(id: "vertical") }.frame(width: 286, height: 26)
            ScrollView(.horizontal) { Row(id: "horizontal") }.frame(width: 286, height: 26)
            if scrolls { ScrollView { Row(id: "moved") }.frame(width: 286, height: 26) } else { Row(id: "moved") }
            List { Section { Row(id: "row").listRowInsets(EdgeInsets()) } header: { Row(id: "header") } }.frame(height: 160)
            HStack {
                Button("Move") { scrolls.toggle() }.accessibilityIdentifier("move")
                Button("Export") { export() }.accessibilityIdentifier("export")
            }
            Text("Exported " + exported)
        }
    }
}

struct ColorOpacity: View {
    var body: some View {
        HStack(spacing: 0) {
            Color.secondary.frame(width: 40, height: 40)
            Color.clear.frame(width: 40, height: 40).background(Color.secondary.opacity(0.25), in: RoundedRectangle(cornerRadius: 8))
            Color.clear.frame(width: 40, height: 40).background(.secondary.opacity(0.25), in: Circle())
            Circle().fill(.foreground.opacity(0.5)).frame(width: 40, height: 40)
                .foregroundStyle(Color(white: 0.5, opacity: 0.5))
            Color.clear.opacity(0.5).frame(width: 40, height: 40)
        }
        .background(Color(uiColor: .systemBackground))
        .accessibilityIdentifier("color-opacity")
        .onAppear {
            // Resolve the same colour in both environments without changing the device's appearance.
            let source = UIColor { traits in
                traits.userInterfaceStyle == .dark ? UIColor(white: 1, alpha: 0.8) : UIColor(white: 0, alpha: 0.4)
            }
            let faded = Color(uiColor: source).opacity(0.5).opacity(0.5)
            var env = EnvironmentValues()
            env.colorScheme = .light
            let light = faded.resolve(in: env)
            env.colorScheme = .dark
            let dark = faded.resolve(in: env)
            print("faded \(light.red) \(light.opacity) \(dark.red) \(dark.opacity)")
        }
    }
}

struct ColorSpaces: View {
    var body: some View {
        Canvas { context, _ in
            context.fill(Path(CGRect(x: 0, y: 0, width: 40, height: 40)), with: .color(.displayP3, red: 0.8, green: 0.3, blue: 0.6))
            context.fill(Path(CGRect(x: 40, y: 0, width: 40, height: 40)), with: .color(.sRGBLinear, white: 0.25))
        }
        .frame(width: 80, height: 40).accessibilityIdentifier("color-spaces")
        .onAppear {
            func report(_ name: String, _ c: Color.Resolved) {
                print("components \(name) \(c.red) \(c.green) \(c.blue) \(c.opacity)")
            }
            var env = EnvironmentValues()
            let wide = Color(.displayP3, red: 0.85, green: 0.45, blue: 0.15, opacity: 0.375)
            for dark in [false, true] {
                env.colorScheme = dark ? .dark : .light
                report(dark ? "dark" : "light", wide.resolve(in: env))
            }
            var direct = Color.Resolved(colorSpace: .displayP3, red: 1, green: 0, blue: 0, opacity: 0.75)
            report("direct", direct)
            print("components decoded \(direct.linearRed) \(direct.linearGreen) \(direct.linearBlue) \(direct.opacity)")
            direct.linearRed = -0.25; direct.linearGreen = 0.15; direct.linearBlue = 0.9
            report("encoded", direct)
            report("resolvedLinear", Color.Resolved(colorSpace: .sRGBLinear, red: -0.25, green: 0.15, blue: 0.9, opacity: 0.75))
            report("linear", Color(.sRGBLinear, red: -0.25, green: 0.15, blue: 0.9, opacity: 0.75).resolve(in: env))
            report("neutral", Color(.displayP3, white: 0.4, opacity: 0.5).resolve(in: env))
            report("srgb", Color(.sRGB, red: 0.85, green: 0.45, blue: 0.15, opacity: 0.375).resolve(in: env))
        }
    }
}

/// Guides declared inside padding, a wider frame and a shorter frame.
struct WrappedGuides: View {
    var body: some View {
        VStack(spacing: 30) {
            VStack(alignment: .leading, spacing: 0) {
                Color.red.id("guide-x").frame(width: 6, height: 6)
                Color.blue.id("inner-x").frame(width: 32, height: 12)
                    .alignmentGuide(.leading) { $0[.trailing] }
                    .padding(.leading, 12).padding(.trailing, 8)
                    .frame(width: 100)
                Color.green.id("outer-x").frame(width: 22, height: 12)
                    .alignmentGuide(.leading) { _ in -9 }
                    .padding(.leading, 4)
                    .alignmentGuide(.leading) { $0[.trailing] }
            }
            HStack(alignment: .top, spacing: 0) {
                Color.red.id("guide-y").frame(width: 6, height: 6)
                Color.blue.id("inner-y").frame(width: 12, height: 48)
                    .alignmentGuide(.top) { $0[VerticalAlignment.center] }
                    .padding(.top, 6)
                    .frame(height: 32, alignment: .bottom)
            }
        }
    }
}

struct FractionalFitting: View {
    private let sample = "Quiet trails"
    private func advance(at size: CGFloat) -> CGFloat {
        let label = UILabel()
        label.font = .systemFont(ofSize: size)
        label.text = sample
        return label.sizeThatFits(.zero).width
    }
    var body: some View {
        VStack(spacing: 12) {
            Text(sample).font(.system(size: 19.5)).accessibilityIdentifier("half-size")
            Text(sample).font(.system(size: 39)).minimumScaleFactor(0.31)
                .accessibilityIdentifier("half-fit").frame(width: advance(at: 19.5))
            Text(sample).font(.system(size: 26.75)).accessibilityIdentifier("fraction-size")
            Text(sample).font(.system(size: 40)).minimumScaleFactor(0.51)
                .accessibilityIdentifier("fraction-fit").frame(width: advance(at: 27))
            Text(sample).font(.system(size: 40)).minimumScaleFactor(0.51)
                .accessibilityIdentifier("next-fit").frame(width: advance(at: 27.25))
            Text(sample).font(.system(size: 27.25)).accessibilityIdentifier("next-size")
            HStack(alignment: .firstTextBaseline) {
                Text("Aa").font(.system(size: 18.125)).accessibilityIdentifier("fraction-floor")
                Text("Café 👋🏽 trails").font(.system(size: 50)).minimumScaleFactor(0.3625)
                    .truncationMode(.head).accessibilityIdentifier("head-floor").frame(width: 75)
            }
        }
        .lineLimit(1)
    }
}

struct FittedLines: View {
    let word = "MMMMMMMMMM"
    var body: some View {
        VStack(spacing: 12) {
            Text(word).accessibilityIdentifier("original")
            Text(word).minimumScaleFactor(0.4).accessibilityIdentifier("wide").frame(width: 300)
            HStack(spacing: 0) {
                Text(word).minimumScaleFactor(0.4).accessibilityIdentifier("fitted").layoutPriority(1)
                Color.blue.id("remainder").frame(minWidth: 12, maxWidth: .infinity).frame(height: 8)
            }.frame(width: 132)
            Text(word).minimumScaleFactor(0.4).truncationMode(.middle)
                .accessibilityIdentifier("fits-middle").frame(width: 120)
            ForEach(0..<2) { i in
                HStack(alignment: i == 0 ? .firstTextBaseline : .lastTextBaseline) {
                    Text("MM").font(.system(size: 20)).accessibilityIdentifier("reference-\(i)")
                    Text(word).minimumScaleFactor(0.625).truncationMode(.head)
                        .accessibilityIdentifier("floor-\(i)").frame(width: 60)
                }
            }
            Text("WWWWWWWWiiiiiiiiiiiiii").font(.system(size: 20)).truncationMode(.middle)
                .accessibilityIdentifier("uneven").frame(width: 120)
        }
        .font(.system(size: 32))
        .lineLimit(1)
    }
}

struct FieldSizes: View {
    var body: some View {
        VStack(spacing: 8) {
            TextField("Name", text: .constant("")).accessibilityIdentifier("name")
                .padding(12).background { Color.blue.id("padded") }
            HStack {
                Text("$")
                TextField("Amount", text: .constant("125")).accessibilityIdentifier("amount")
            }.font(.largeTitle.bold()).background { Color.green.id("amount-row") }
            TextField("Total", text: .constant("125")).font(.largeTitle.bold()).accessibilityIdentifier("total")
                .padding(12).background { Color.blue.id("padded-total") }
            TextField("Notes", text: .constant("")).textFieldStyle(.plain).dynamicTypeSize(.accessibility1)
                .accessibilityIdentifier("larger")
            TextField("Rounded", text: .constant("")).textFieldStyle(.roundedBorder).accessibilityIdentifier("rounded")
            SecureField("Password", text: .constant("")).accessibilityIdentifier("secure")
            TextField("Lines", text: .constant(""), axis: .vertical).lineLimit(2...4).accessibilityIdentifier("lines")
            TextField("Custom", text: .constant("")).font(.custom("Arial", fixedSize: 17)).accessibilityIdentifier("custom")
        }
    }
}

struct FontWidths: View {
    let word = "Hilltop 96"
    var body: some View {
        VStack {
            Text(word).accessibilityIdentifier("ordinary")
            Text(word).fontWidth(.compressed).accessibilityIdentifier("compressed")
            Text(word).font(.system(size: 22).width(.expanded)).accessibilityIdentifier("expanded")
            VStack {
                Text(word).accessibilityIdentifier("inherited")
                Text(word).fontWidth(.expanded).fontWidth(nil).accessibilityIdentifier("unset")
                Text(word).fontWidth(.standard).accessibilityIdentifier("reset")
                Text(word).fontWidth(.expanded).accessibilityIdentifier("override")
            }.fontWidth(.condensed)
            VStack {
                Text(word).font(.body).accessibilityIdentifier("body")
                Text(word).font(.body.width(.condensed)).accessibilityIdentifier("body-width")
            }.dynamicTypeSize(.xxLarge)
            // Adding another Text must retain the modifier on the group of two.
            ((Text("Hill") + Text("top 96")).fontWidth(.compressed) + Text(word))
                .accessibilityIdentifier("group")
            Text(word).font(.custom("Arial", fixedSize: 22)).accessibilityIdentifier("named")
            Text(word).font(.custom("Arial", fixedSize: 22)).fontWidth(.expanded).accessibilityIdentifier("named-width")
        }.font(.system(size: 22))
    }
}

struct TrackedWord: View {
    let word = String(repeating: "W", count: 21)
    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            Text(word).tracking(2).accessibilityIdentifier("whole-word")
            Text(word).tracking(2).lineLimit(2).accessibilityIdentifier("two-lines")
            Text(word).tracking(2).lineLimit(1).accessibilityIdentifier("one-line")
        }
        .font(.system(size: 18, design: .monospaced))
        .frame(width: 90)
    }
}

private struct RepresentedSymbol: UIViewRepresentable {
    let symbol: UIImage
    var mode: UIView.ContentMode = .center
    var insets = UIEdgeInsets(top: 4, left: -2, bottom: -1, right: 3)
    var identifier = "represented"
    func makeUIView(context: Context) -> UIImageView { UIImageView() }
    func updateUIView(_ view: UIImageView, context: Context) {
        view.contentMode = mode
        view.image = symbol.withAlignmentRectInsets(insets)
        view.accessibilityIdentifier = identifier
    }
}

private struct ImageLayout: View {
    let symbol = UIImage(systemName: "star.fill", withConfiguration: UIImage.SymbolConfiguration(pointSize: 21))!
    let bitmap = UIGraphicsImageRenderer(size: CGSize(width: 36, height: 18)).image { c in
        UIColor.blue.setFill(); c.fill(CGRect(x: 0, y: 0, width: 36, height: 18))
    }.withBaselineOffset(fromBottom: 5)

    init() {
        // The font and scale configure UIKit once. SwiftUI should keep its
        // pixel-aligned result, even if the bearings sum just over a pixel.
        for (pt, scale, uiScale) in [(CGFloat(18), Image.Scale.medium, UIImage.SymbolScale.medium),
                                    (21, .small, .small), (29, .large, .large), (40, .medium, .medium)] {
            let icon = Image(systemName: "circle").imageScale(scale).font(.system(size: pt))
            let s = UIHostingController(rootView: icon).sizeThatFits(in: CGSize(width: 140, height: 120))
            let config = UIImage.SymbolConfiguration(pointSize: pt, weight: .regular, scale: uiScale)
            let expected = UIImage(systemName: "circle", withConfiguration: config)!.size
            precondition(abs(s.width - expected.width) < 0.01 && abs(s.height - expected.height) < 0.01)
        }

        // This chevron stands exactly on its bottom edge. Its SwiftUI and
        // UIKit forms must align without increasing the height of the pair.
        let config = UIImage.SymbolConfiguration(pointSize: 22, weight: .regular, scale: .medium)
        let ui = UIImage(systemName: "chevron.down", withConfiguration: config)!
        precondition(ui.baselineOffsetFromBottom == 0)
        let chevron = Image(systemName: "chevron.down")
        let pair = HStack(alignment: .firstTextBaseline) {
            Image(uiImage: ui)
            chevron.font(.system(size: 22))
        }
        let height = UIHostingController(rootView: pair).sizeThatFits(in: .zero).height
        precondition(abs(height - ui.size.height) < 0.01)

        // At 3× the 72 × 44 px image has 56 × 32 px of artwork, excluding
        // the font bearings. A zero baseline must preserve that distinction.
        let fit = chevron.resizable().scaledToFit().font(.system(size: 22))
        let fitted = UIHostingController(rootView: fit).sizeThatFits(in: CGSize(width: 70, height: 70))
        precondition(abs(fitted.height - 40) < 0.01)
    }
    var body: some View {
        VStack(spacing: 20) {
            HStack(alignment: .firstTextBaseline) {
                Box("represented", 72, 48) { RepresentedSymbol(symbol: symbol).font(.system(size: 72)).imageScale(.large) }
                Image(uiImage: symbol).accessibilityIdentifier("paired")
            }
            HStack(alignment: .lastTextBaseline) {
                Image(uiImage: bitmap).accessibilityIdentifier("fixed").scaledToFit().frame(width: 60, height: 40)
                Image(uiImage: bitmap).resizable().accessibilityIdentifier("resized").scaledToFit().frame(width: 90, height: 36)
                Color.black.id("rule").frame(width: 8, height: 1).alignmentGuide(.lastTextBaseline) { _ in 0 }
            }
            Box("fill", 80, 60) { Image(uiImage: bitmap).resizable().accessibilityIdentifier("fill").scaledToFill() }
            Box("ratio", 80, 60) { Image(uiImage: bitmap).resizable().accessibilityIdentifier("ratio").aspectRatio(1, contentMode: .fit) }
            Box("ink", 100, 48) { Image(systemName: "circle.fill").resizable().foregroundStyle(.black).scaledToFit() }
            Box("stretch", 100, 48) { Image(systemName: "circle.fill").resizable().foregroundStyle(.black) }
        }
    }
}

struct Baselines: View {
    var body: some View {
        VStack(spacing: 10) {
            ForEach(0..<2) { i in
                HStack(alignment: i == 0 ? .firstTextBaseline : .lastTextBaseline) {
                    Text("Left").accessibilityIdentifier("left-\(i)")
                    Text("A string with lots of text that cannot fit")
                        .accessibilityIdentifier("right-\(i)").frame(width: 90, height: 21)
                }
            }
            HStack(alignment: .firstTextBaseline) {
                Text("Left").accessibilityIdentifier("left-2")
                VStack { Text("Right").accessibilityIdentifier("right-2") }.padding(.top, 24)
            }
            (Text("Plain ") + Text("WWWWW").font(.system(size: 17, design: .monospaced)).italic() + Text(" END").foregroundColor(.red))
                .accessibilityIdentifier("mixed")
        }
    }
}

/// A picture that fills the screen behind a title: it keeps its shape, and the title stays in the middle.
struct Cover: View {
    var body: some View {
        ZStack {
            photo.accessibilityIdentifier("photo").scaledToFill().ignoresSafeArea()
            Text("Centre").accessibilityIdentifier("title")
        }
    }
}

// MARK: - The number of measurements

@MainActor var measured = 0
struct Counted: Layout {
    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
        MainActor.assumeIsolated { measured += 1 }
        return CGSize(width: min(max(proposal.width ?? 5, 2), 40), height: 10)
    }
    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {}
}
struct CostPage: View {
    func cost(_ n: Int, _ priority: @escaping (Int) -> Double) -> Int {
        measured = 0
        _ = UIHostingController(rootView: HStack(spacing: 0) { ForEach(0..<n, id: \.self) { i in Counted {}.layoutPriority(priority(i)) } })
            .sizeThatFits(in: CGSize(width: 300, height: 40))
        return measured
    }
    var body: some View {
        Color.clear.onAppear { print("cost \(cost(10) { _ in 0 }) \(cost(10) { Double($0) }) \(cost(40) { Double($0) })") }
    }
}

// MARK: - Touches

struct Outline: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View { configuration.label.opacity(configuration.isPressed ? 0.5 : 1) }
}
struct Filled: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View { configuration.label.background(.yellow, in: Capsule()) }
}
struct ClearView: UIViewRepresentable {
    func makeUIView(context: Context) -> UIView { UIView() }
    func updateUIView(_ v: UIView, context: Context) {}
}
struct TouchPage: View {
    /// two texts (ids NAME-l, NAME-r) with a gap between them
    func row(_ name: String) -> some View {
        HStack { Text("Left").accessibilityIdentifier(name + "-l"); Spacer(); Text("Right").accessibilityIdentifier(name + "-r") }
            .frame(width: 300, height: 26)
    }
    func hit(_ name: String) { print("hit \(name)") }
    var body: some View {
        VStack(spacing: 4) {
            Group {
                row("tap").onTapGesture { hit("tap") }
                row("gesture").gesture(TapGesture().onEnded { hit("gesture") })
                Button { hit("plain") } label: { row("plain") }.buttonStyle(.plain)
                Button { hit("custom") } label: { row("custom") }.buttonStyle(Outline())
            }
            Group {
                row("shape").contentShape(Rectangle()).onTapGesture { hit("shape") }
                row("color").background(.gray.opacity(0.2)).onTapGesture { hit("color") }
                row("gradient").background(LinearGradient(colors: [.red, .blue], startPoint: .top, endPoint: .bottom)).onTapGesture { hit("gradient") }
                row("material").background(.regularMaterial, in: RoundedRectangle(cornerRadius: 8)).gesture(TapGesture().onEnded { hit("material") })
                row("view").background { Color.mint }.onTapGesture { hit("view") }
                row("platform").background { ClearView() }.onTapGesture { hit("platform") }
                row("faint").background { Color.black }.opacity(0.001).onTapGesture { hit("faint") }
                Button { hit("filled") } label: { row("filled") }.buttonStyle(Filled())
                Button { hit("shaped") } label: { row("shaped").contentShape(Rectangle()) }.buttonStyle(.plain)
                Button { hit("default") } label: { row("default") }
                Button { hit("borderless") } label: { row("borderless") }.buttonStyle(.borderless)
                Button { hit("bordered") } label: { row("bordered") }.buttonStyle(.bordered)
            }
            Group {
                // the button inside takes its own touches, the text beside it the outer gesture's
                HStack { Text("Outer").accessibilityIdentifier("nested-l"); Spacer(); Button("Inner") { hit("inner") }.accessibilityIdentifier("nested-r") }
                    .frame(width: 300, height: 26).onTapGesture { hit("outer") }
                row("invisible").background { Color.black }.opacity(0).onTapGesture { hit("invisible") }
                Button { hit("off") } label: { row("off") }.buttonStyle(.plain).disabled(true)
                HStack(spacing: 20) {
                    Circle().fill(.blue).frame(width: 60, height: 60).accessibilityIdentifier("circle").onTapGesture { hit("circle") }
                    Circle().stroke(.blue, lineWidth: 6).frame(width: 60, height: 60).accessibilityIdentifier("ring").onTapGesture { hit("ring") }
                    Color.clear.frame(width: 60, height: 60).accessibilityIdentifier("clear").onTapGesture { hit("clear") }
                    photo.frame(width: 60, height: 60).accessibilityIdentifier("photo").onTapGesture { hit("photo") }
                }
            }
        }
    }
}

/// The bitmap arrives in updateUIView, after the initial view is created.
private struct PhotoProbe: UIViewRepresentable {
    enum SizeRule { case natural, relaxed, hug, explicit }
    let rule: SizeRule
    let identifier: String

    func makeUIView(context: Context) -> UIImageView {
        let view = UIImageView()
        view.contentMode = .scaleAspectFill
        view.clipsToBounds = true
        return view
    }
    func updateUIView(_ view: UIImageView, context: Context) {
        view.accessibilityIdentifier = identifier
        if rule == .relaxed { view.setContentCompressionResistancePriority(.defaultLow, for: .horizontal) }
        if rule == .hug { view.setContentHuggingPriority(.required, for: .vertical) }
        view.image = UIGraphicsImageRenderer(size: CGSize(width: 120, height: 64)).image { c in
            UIColor.red.setFill()
            c.fill(CGRect(x: 0, y: 0, width: 120, height: 64))
            UIColor.green.setFill()
            c.fill(CGRect(x: 36, y: 0, width: 48, height: 64))
        }
    }
    func sizeThatFits(_ proposal: ProposedViewSize, uiView: UIImageView, context: Context) -> CGSize? {
        guard rule == .explicit, let image = uiView.image else { return nil }
        return CGSize(width: image.size.width / 3, height: image.size.height / 2)
    }
}

private struct SolidPane: UIViewRepresentable {
    let name: String
    func makeUIView(context: Context) -> UIView {
        let view = UIView()
        view.backgroundColor = .red
        return view
    }
    func updateUIView(_ view: UIView, context: Context) {
        view.accessibilityIdentifier = name
    }
}

private struct SymbolCards: View {
    var body: some View {
        let scale = UIScreen.main.scale
        let height = 46 + 2 / scale
        VStack(spacing: 0) {
            ForEach(0..<10, id: \.self) { i in
                HStack(spacing: 0) {
                    ZStack {
                        Color.blue.frame(width: 96, height: height).accessibilityIdentifier("card-\(i)")
                        Image(systemName: "paperplane").font(.system(size: 14))
                            .frame(width: 75 / scale, height: CGFloat(75 + 2 * (i % 3)) / scale)
                            .border(Color.red, width: 1 / scale)
                            .background(SolidPane(name: "frame-\(i)"))
                    }
                    ZStack {
                        Color.blue.frame(width: 96, height: height)
                        Image(systemName: "cloud.fill").font(.system(size: CGFloat(12 + i)))
                            .padding(4).background(SolidPane(name: "pad-\(i)"))
                    }
                    ZStack {
                        Color.blue.frame(width: 96, height: height)
                        HStack(alignment: .firstTextBaseline, spacing: 2) {
                            Text("Ag").font(.system(size: 10))
                            Image(systemName: "bolt.circle").font(.system(size: CGFloat(16 + i)))
                        }.background(SolidPane(name: "line-\(i)"))
                    }
                }
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
    }
}

private struct HostedPixels: View {
    var body: some View {
        let pixel = 1 / UIScreen.main.scale
        // Half of each odd-pixel dimension. A change in position by a whole
        // number of points should leave both sizes and the painted edges intact.
        let width = 197 * pixel / 2, height = 109 * pixel / 2
        ZStack(alignment: .topLeading) {
            SolidPane(name: "pane-top").frame(width: width, height: height)
                .padding(.top, 51)
            SolidPane(name: "pane-inset").frame(width: width, height: height)
                .padding(.leading, 72).padding(.top, 147)
            SolidPane(name: "pane-smaller")
                .frame(width: width - pixel / 100, height: height - pixel / 100)
                .padding(.leading, 10).padding(.top, 205)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
    }
}

/// Edges on, or a few bits short of, half a pixel. Every block has a hosted view beside a rounded shape of the same size.
private struct PixelTies: View {
    @ViewBuilder private func pair(_ name: String, _ height: CGFloat) -> some View {
        SolidPane(name: name).frame(width: 40, height: height)
        RoundedRectangle(cornerRadius: 4).fill(.red).frame(width: 40, height: height)
    }
    /// A block of its own column, which starts at `top` in the scrolled content.
    private func column<C: View>(_ top: CGFloat, @ViewBuilder _ content: () -> C) -> some View {
        VStack(alignment: .leading, spacing: 0) {
            Color.clear.frame(width: 80, height: top)
            HStack(spacing: 0) { content() }
        }
    }
    var body: some View {
        let scale = UIScreen.main.scale
        let short = 610.5 / scale
        ScrollView {
            HStack(alignment: .top, spacing: 10) {
                column(301.5 / scale) { pair("tie", 188 / scale) }
                column(short - 3 * short.ulp) { pair("short", 228 / scale) }
                column(1495 / scale) {
                    pair("centred", 61 / scale)
                    Color.clear.frame(width: 1, height: 84 / scale)
                }
            }
        }
    }
}

private struct RepresentedCentres: View {
    let symbol = UIImage(systemName: "circle")!
    var body: some View {
        let pixel = 1 / UIScreen.main.scale
        let bearings = UIEdgeInsets(top: -5 * pixel, left: 0, bottom: -5 * pixel, right: 0)
        VStack(spacing: 0) {
            ForEach(0..<10, id: \.self) { row in
                RepresentedSymbol(symbol: symbol, mode: .scaleAspectFit, insets: bearings,
                                  identifier: "centred-\(row)")
                    .frame(width: 34, height: 34)
                    .frame(width: 48, height: row < 5 ? 41 : 41 + pixel)
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
    }
}

private struct RepresentedSizes: View {
    let symbol = UIImage(systemName: "star", withConfiguration: UIImage.SymbolConfiguration(pointSize: 25))!
    init() {
        // A hosting controller uses the ideal alignment size on unbounded axes.
        // Replacing the root must update the reused image view before the next query.
        let host = UIHostingController(rootView: RepresentedSymbol(symbol: symbol, insets: .zero))
        let ideal = host.sizeThatFits(in: CGSize(width: CGFloat.infinity, height: CGFloat.infinity))
        precondition(abs(ideal.width - symbol.size.width) < 0.01 && abs(ideal.height - symbol.size.height) < 0.01)
        host.rootView = RepresentedSymbol(symbol: symbol, insets: UIEdgeInsets(top: -4, left: 2, bottom: -2, right: 1))
        let constrained = host.sizeThatFits(in: CGSize(width: 8, height: CGFloat.infinity))
        precondition(abs(constrained.width - (ideal.width - 3)) < 0.01)
        precondition(abs(constrained.height - (ideal.height + 6)) < 0.01)
    }
    var body: some View {
        VStack(spacing: 24) {
            Color.clear.frame(width: 60, height: 32)
                .background(PhotoProbe(rule: .natural, identifier: "photo-natural"))
                .clipped().accessibilityIdentifier("photo-mask")
            PhotoProbe(rule: .relaxed, identifier: "photo-relaxed").frame(width: 60, height: 32)
            PhotoProbe(rule: .hug, identifier: "photo-hug").frame(width: 160, height: 88)
            PhotoProbe(rule: .explicit, identifier: "photo-explicit").frame(width: 60, height: 24)
            HStack(spacing: 36) {
                Image(uiImage: symbol).accessibilityIdentifier("intrinsic-symbol")
                RepresentedSymbol(symbol: symbol, mode: .scaleAspectFit,
                                  insets: UIEdgeInsets(top: 4, left: -4, bottom: 2, right: 0))
                    .frame(width: 8, height: 8)
            }
        }
    }
}

private struct TriggerStyle: PrimitiveButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        Button(action: configuration.trigger) {
            configuration.label.foregroundStyle(Color.red)
        }.buttonStyle(.plain)
    }
}

private struct NavDestinationLive: View {
    @State private var followed: Set<Int> = []
    @State private var note = "v0"
    @State private var hideFirst = false
    let items = [(0, "Pottery"), (1, "Printmaking"), (2, "Weaving")]

    var body: some View {
        NavigationStack {
            List {
                Section("Inline") {
                    ForEach(items, id: \.0) { id, title in
                        if !(id == 0 && hideFirst) {
                            let isFollowed = followed.contains(id)
                            NavigationLink {
                                VStack(spacing: 12) {
                                    Text(title).font(.title2.bold()).accessibilityIdentifier("nav-inline-title")
                                    Button(isFollowed ? "Following" : "Follow class") {
                                        if followed.contains(id) { followed.remove(id) }
                                        else { followed.insert(id) }
                                    }
                                    .buttonStyle(.bordered)
                                    .accessibilityIdentifier("nav-inline-follow")
                                    Button("Hide source") { hideFirst = true }
                                        .accessibilityIdentifier("nav-inline-hide")
                                }
                                .navigationTitle(isFollowed ? "Saved: \(title)" : title)
                            } label: {
                                HStack {
                                    Text(title)
                                    Spacer()
                                    Text(isFollowed ? "ON" : "OFF").accessibilityIdentifier("nav-row-state-\(id)")
                                }
                            }
                            .accessibilityIdentifier("nav-inline-row-\(id)")
                        }
                    }
                }
                Section("Stateful") {
                    ForEach(items, id: \.0) { id, title in
                        let isFollowed = followed.contains(id)
                        NavigationLink {
                            NavDestinationChild(
                                id: id,
                                title: title,
                                isFollowed: isFollowed,
                                note: note,
                                onToggleFollow: {
                                    if followed.contains(id) { followed.remove(id) }
                                    else { followed.insert(id) }
                                },
                                onBumpNote: { note = note == "v0" ? "v1" : "v2" }
                            )
                        } label: {
                            Text("Child \(title)")
                        }
                        .accessibilityIdentifier("nav-child-row-\(id)")
                    }
                }
            }
            .navigationTitle("Classes")
        }
    }
}

private struct NavDestinationChild: View {
    let id: Int
    let title: String
    let isFollowed: Bool
    let note: String
    let onToggleFollow: () -> Void
    let onBumpNote: () -> Void

    @State private var local = 0
    @State private var appears = 0
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        VStack(spacing: 12) {
            Text(title).accessibilityIdentifier("nav-child-title")
            Text("Local \(local)").accessibilityIdentifier("nav-child-local")
            Text("Appears \(appears)").accessibilityIdentifier("nav-child-appears")
            Text("Note \(note)").accessibilityIdentifier("nav-child-note")
            Button(isFollowed ? "Following" : "Follow class") { onToggleFollow() }
                .buttonStyle(.bordered)
                .accessibilityIdentifier("nav-child-follow")
            Button("Inc local") { local += 1 }
                .accessibilityIdentifier("nav-child-inc")
            NavigationLink {
                NavDestinationLeaf(
                    isFollowed: isFollowed,
                    note: note,
                    parentLocal: local,
                    onToggleFollow: onToggleFollow,
                    onBumpNote: onBumpNote,
                    onBumpParentLocal: { local += 10 }
                )
            } label: {
                Text("Open leaf")
            }
            .accessibilityIdentifier("nav-child-push-leaf")
            Button("Dismiss child") { dismiss() }
                .accessibilityIdentifier("nav-child-dismiss")
        }
        .navigationTitle(isFollowed ? "Saved \(title)" : title)
        .onAppear { appears += 1 }
    }
}

private struct NavDestinationLeaf: View {
    let isFollowed: Bool
    let note: String
    let parentLocal: Int
    let onToggleFollow: () -> Void
    let onBumpNote: () -> Void
    let onBumpParentLocal: () -> Void

    @State private var leaf = 0
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        VStack(spacing: 12) {
            Text("ParentLocal \(parentLocal)").accessibilityIdentifier("nav-leaf-parent-local")
            Text("Leaf \(leaf)").accessibilityIdentifier("nav-leaf-local")
            Text("Note \(note)").accessibilityIdentifier("nav-leaf-note")
            Button(isFollowed ? "Following" : "Follow class") { onToggleFollow() }
                .accessibilityIdentifier("nav-leaf-follow")
            Button("Bump parent") { onBumpParentLocal() }
                .accessibilityIdentifier("nav-leaf-bump-parent")
            Button("Bump leaf") { leaf += 1 }
                .accessibilityIdentifier("nav-leaf-bump-leaf")
            Button("Bump note") { onBumpNote() }
                .accessibilityIdentifier("nav-leaf-bump-note")
            Button("Dismiss leaf") { dismiss() }
                .accessibilityIdentifier("nav-leaf-dismiss")
        }
        .navigationTitle("Leaf")
    }
}

// Both recognizers must survive when the system edge pan wins first.
private struct WaitingDrag: UIViewRepresentable {
    final class Waiting: UIGestureRecognizer {
        var held = Set<UITouch>()
        override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent) {
            if !held.isEmpty { print("stale gesture") }
            held.formUnion(touches)
        }
        override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent) {
            print("yielded", touches == held, touches.count)
            // A recognizer that has not begun may still be Possible.
        }
        override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent) {
            print("received end", touches == held)
            state = .failed
        }
        override func reset() { held.removeAll() }
    }
    func makeUIView(context: Context) -> UIView {
        let view = UIView()
        view.backgroundColor = .systemBlue
        view.addGestureRecognizer(Waiting(target: nil, action: nil))
        return view
    }
    func updateUIView(_ view: UIView, context: Context) {}
}

private struct SwipeCompetition: View {
    var body: some View {
        NavigationStack {
            NavigationLink("Track") {
                WaitingDrag()
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .contentShape(Rectangle())
                    .gesture(DragGesture(minimumDistance: 24).onEnded { _ in print("drag finished") })
                    .accessibilityIdentifier("track-drag")
            }.accessibilityIdentifier("open-drag")
        }
    }
}

private struct DeclinedPop: View {
    let byItem: Bool
    @State private var shown = false
    var body: some View {
        NavigationStack {
            let button = Button("Open") { shown = true }.accessibilityIdentifier("present-detail")
            if byItem {
                button.navigationDestination(item: Binding<Int?>(
                    get: { shown ? 7 : nil }, set: { print("asked item", $0 == nil) }
                )) { _ in Color.green.accessibilityElement().accessibilityIdentifier("kept-detail") }
            } else {
                button.navigationDestination(isPresented: Binding(
                    get: { shown }, set: { print("asked flag", !$0) }
                )) { Color.green.accessibilityElement().accessibilityIdentifier("kept-detail") }
            }
        }
    }
}

private struct FromToolbar: View {
    @State private var top = false
    @State private var bodySheet = false
    var panel: some View {
        VStack {
            Button { } label: { Image(systemName: "star.fill").font(.title) }
                .disabled(true).accessibilityIdentifier("panel-star")
            Button("Close") { top = false; bodySheet = false }.accessibilityIdentifier("panel-close")
        }
    }
    var body: some View {
        NavigationStack {
            Button("Below") { bodySheet = true }.accessibilityIdentifier("body-open")
                .sheet(isPresented: $bodySheet) { panel }
                .toolbar {
                    ToolbarItem(placement: .topBarTrailing) {
                        Button("Above") { top = true }.accessibilityIdentifier("bar-open")
                            .sheet(isPresented: $top) { panel }
                    }
                }
        }
    }
}

private struct RampBoundary: View {
    func ramp(_ alpha: Double, _ end: Double, _ name: String) -> some View {
        let low = Color(red: 0.02, green: 0.02, blue: 0.02, opacity: alpha)
        let high = Color(red: end, green: end, blue: end)
        return LinearGradient(colors: [low, high], startPoint: .leading, endPoint: .trailing)
            .frame(width: 263, height: 34).accessibilityIdentifier(name)
    }
    func hard(_ alpha: Double, _ name: String) -> some View {
        let low = Color(red: 0.1, green: 0.1, blue: 0.1, opacity: alpha)
        return LinearGradient(stops: [
            .init(color: .black, location: 0), .init(color: low, location: 0.5),
            .init(color: .white, location: 0.5), .init(color: .white, location: 1)
        ], startPoint: .leading, endPoint: .trailing)
        .frame(width: 263, height: 34).accessibilityIdentifier(name)
    }
    var body: some View {
        VStack {
            ramp(1, 1, "opaque-tone")
            ramp(0.99999, 1, "almost-opaque")
            ramp(1, 1.00001, "almost-white")
            hard(1, "sharp")
            hard(0.99999, "almost-sharp")
            LinearGradient(colors: [.green, .blue], startPoint: .leading, endPoint: .trailing)
                .frame(width: 288, height: 21).accessibilityIdentifier("opaque-green")
            LinearGradient(colors: [.green.opacity(0.999999), .blue], startPoint: .leading, endPoint: .trailing)
                .frame(width: 288, height: 21).accessibilityIdentifier("fading-green")
            LinearGradient(colors: [.green, .blue], startPoint: .leading, endPoint: .trailing)
                .frame(width: 288, height: 21).accessibilityIdentifier("fading-blue").opacity(0.999999)
            LinearGradient(colors: [.green, .blue], startPoint: .leading,
                           endPoint: UnitPoint(x: (64 - 0.00001) / 288, y: 0.5))
                .frame(width: 288, height: 21).accessibilityIdentifier("short-axis")
            LinearGradient(colors: [.green, .blue], startPoint: .leading,
                           endPoint: UnitPoint(x: (64 + 0.00001) / 288, y: 0.5))
                .frame(width: 288, height: 21).accessibilityIdentifier("long-axis")
        }.background(Color.white)
    }
}

// Exercise inherited defaults and explicit item overrides independently, including
// the values which are also supplied automatically by a glass bar.
private struct PresentedStyleReadout: View {
    @Environment(\.imageScale) private var scale
    @Environment(\.dynamicTypeSize) private var type
    @Environment(\.dismiss) private var dismiss
    var body: some View {
        VStack {
            Label("Visible at default", systemImage: "sun.max.fill")
            Button("Return") { dismiss() }.accessibilityIdentifier("style-close")
        }
        .onAppear {
            print("sheet-style", scale == .small, scale == .large, type == .xxLarge, type == .large)
        }
    }
}

private struct ExplicitBarStyle: View {
    let explicit: Bool
    @State private var opened = false
    var body: some View {
        NavigationStack {
            Text("Host")
                .toolbar {
                    ToolbarItem(placement: .topBarTrailing) {
                        let action = Button("Show") { opened = true }.accessibilityIdentifier("style-open")
                            .sheet(isPresented: $opened) { PresentedStyleReadout() }
                        if explicit {
                            action.imageScale(.large).dynamicTypeSize(.large).labelStyle(.iconOnly)
                        } else {
                            action
                        }
                    }
                }
        }
        .imageScale(.small)
        .dynamicTypeSize(.xxLarge)
    }
}
