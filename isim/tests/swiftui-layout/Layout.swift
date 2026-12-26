// SwiftUI layout and touches for test_swiftui_layout.py. "-page NAME" picks the page. In "layout" each case stands in a
// box (id box-CASE), its views have ids of their own; in "touch" the views print what was tapped.
import SwiftUI

@main struct SwiftUILayoutTestApp: App {
    var body: some Scene {
        WindowGroup {
            switch UserDefaults.standard.string(forKey: "page") ?? "layout" {
            case "touch": TouchPage()
            case "cost": CostPage()
            case "baselines": Baselines()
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
            case "bar-background": BarBackground()
            case "bar-subtitle":
                if #available(iOS 26.0, *) { BarSubtitle() }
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
