"""SwiftUI containers (HelloContainers): list styles (inset grouped, plain, grouped, inset, sidebar) with row / section
modifiers (listRowBackground, listRowInsets, listRowSeparator / Tint, headerProminence, Section(isExpanded:)),
listRowSpacing / listSectionSpacing / scrollContentBackground, List multiple selection in edit mode, lazy stacks and
grids with pinned section headers and footers, scroll indicators and bounce behaviour, named coordinate spaces."""
import re

import pytest
from isimtest import grep, ios_major, screen_frames


def parent_frame(dump, ident):
    """(x, y, w, h) of the view right above the first view with this id (the row content around a label)."""
    line = grep(dump, rf"id={re.escape(ident)}\b", before=1).splitlines()[0]
    return tuple(float(v) for v in re.search(r"\((-?[0-9.]+) (-?[0-9.]+); ([0-9.]+) x ([0-9.]+)\)", line).groups())


def subtree(dump, ident, up=2):
    """The dump lines of the view `up` levels above the view with this id, and everything inside it."""
    lines = dump.splitlines()
    i = next(k for k, line in enumerate(lines) if f"id={ident}" in line)
    depth = lambda line: len(line) - len(line.lstrip())
    for _ in range(up):
        d = depth(lines[i])
        i = next(k for k in range(i, -1, -1) if depth(lines[k]) < d)
    d, out = depth(lines[i]), [lines[i]]
    for line in lines[i + 1:]:
        if depth(line) <= d:
            break
        out.append(line)
    return "\n".join(out)


def scroll_offset(dump, ident):
    """The vertical (or horizontal) content offset of the scroll view with this id (or right inside it)."""
    m = re.search(rf"id={re.escape(ident)}( text=offset ([-0-9.]+)|\n\s+\S+ \([^)]*\) text=offset ([-0-9.]+))", dump)
    return float(m.group(2) or m.group(3))


def frame_of_window(dump):
    return views(dump, "UIWindow")[0]


def frame(dump, ident):
    """(x, y, w, h) of the first view with this id."""
    m = re.search(rf"\((-?[0-9.]+) (-?[0-9.]+); ([0-9.]+) x ([0-9.]+)\).* id={re.escape(ident)}\b", dump)
    return tuple(float(v) for v in m.groups()) if m else None


def views(dump, cls):
    """(x, y, w, h) of the views of a class (in dump order)."""
    return [tuple(float(v) for v in m.groups()) for m in
            re.finditer(rf"\b{cls} \((-?[0-9.]+) (-?[0-9.]+); ([0-9.]+) x ([0-9.]+)\)", dump)]


def near(c, rgb, tol=24):
    return all(abs(a - b) <= tol for a, b in zip(c[:3], rgb))


WHITE, GROUPED_BG, SECONDARY_BG, YELLOW = (255, 255, 255), (242, 242, 247), (242, 242, 247), (255, 204, 0)


@pytest.mark.os_matrix
@pytest.mark.parametrize("style", ["automatic", "plain", "grouped", "inset", "sidebar"])
def test_list_styles(launch, style, ios):
    app = launch("HelloContainers", env={"LIST_STYLE": style})
    app.wait_view(r"id=big")
    app.wait_still()
    dump = app.view_dump()
    shot = app.screenshot(f"list-{style}")
    assert app.quit() == 0, "exits cleanly"

    apple, carrot = frame(dump, "apple"), parent_frame(dump, "carrot")
    cards = views(dump, "UIView")
    rows = views(dump, r"_TtC7SwiftUI11_SUIListRow")
    glass = ios_major(ios) >= 26
    # Phone sidebars use grouped cards from iOS 26 onwards.
    sidebar = style == "sidebar" and not glass
    height = 52 if glass else 44
    card = next(c for c in cards if c[3] == 4 * height and c[1] > 0)
    margin, inset = (16 if glass else 20), 20
    if style in ("plain", "grouped"):
        margin, inset = 0, (16 if glass else 20)
    elif sidebar:
        margin, inset = 10, 12
    W = frame_of_window(dump)[2]
    assert card[0] == margin and card[2] == W - 2 * margin, f"{style}: rows inset {margin} pt from the edges"
    assert apple[0] == inset, "row content inset"
    # listRowInsets: Carrot's content 50 pt from the row's leading edge, 20 pt above and below (a 61 pt row)
    assert carrot[0] == 50 and carrot[1] == 20, "listRowInsets"
    assert any(r[3] == 61 for r in rows), "listRowInsets: a taller row"
    # listRowBackground: Banana's row is yellow across the row
    bx = int(margin + 300)
    yellow_rows = [y for y in range(100, 600, 2) if near(shot.getpixel((bx, y)), YELLOW)]
    assert len(yellow_rows) >= 18, f"{style}: listRowBackground ({len(yellow_rows)} px)"
    # backgrounds: plain / inset lists on the system background, the others on the grouped background
    bg = shot.getpixel((5, 800))
    if style in ("plain", "inset"):
        assert near(bg, WHITE, 6), f"{style}: list background {bg}"
    else:
        assert near(bg, GROUPED_BG, 6), f"{style}: grouped background {bg}"
    # separators (in the Fruits card): none in sidebars; Cherry's top one hidden (listRowSeparator); Date's tinted red
    card_lines = subtree(dump, "apple", up=2)
    seps = [v[1] for v in views(card_lines, "UIView") if v[3] <= 1]
    if sidebar:
        assert not seps, f"sidebar: no separators {seps}"
    else:
        thickness = 1 if glass else 1 / 3
        edges = (1, 3, 4) if style in ("plain", "inset") else (1, 3)
        expect = [height * edge - thickness for edge in edges]
        assert [round(y, 1) for y in seps] == [round(y, 1) for y in expect], \
            f"{style}: separators between rows, none above Cherry (listRowSeparator(.hidden, edges: .top)): {seps}"
        reds = [y for y in range(100, 700) if (lambda c: c[0] > 200 and c[0] - c[1] > 25 and c[0] - c[2] > 25)(shot.getpixel((300, y)))]
        assert reds, f"{style}: listRowSeparatorTint(.red)"
    if not glass and style in ("automatic", "grouped"):
        assert "text=FRUITS" in dump, f"{style}: uppercase header"
    else:
        assert "text=Fruits" in dump, f"{style}: header as written"
    assert re.search(r"UILabel \([0-9.]+ [0-9.]+; [0-9.]+ x 2[4-6]\) text=Prominent", dump), "headerProminence(.increased): title3"


@pytest.mark.os_matrix
def test_section_expansion(launch):
    app = launch("HelloContainers", env={"LIST_STYLE": "sidebar"})
    app.wait_view(r"id=extra-3")
    app.wait_still()
    app.screenshot("sidebar")
    app.tap_id("list-header-2")
    app.wait_log(r"^more hidden")
    collapsed = app.wait_view(r"id=extra-1", gone=True)
    app.tap_id("list-header-2")
    app.wait_log(r"^more shown")
    expanded = app.wait_view(r"id=extra-1")
    assert app.quit() == 0, "exits cleanly"
    assert "id=big" in collapsed and "id=extra-1" not in collapsed, "Section(isExpanded:) collapses"
    assert "id=extra-3" in expanded, "and expands again"


@pytest.mark.parametrize("style", ["plain", "inset"])
def test_list_header_pins(launch, style):
    # The accessibility text size makes the list long enough to scroll on this phone.
    app = launch("HelloContainers", device="iphonese", os_version="18.0",
                 env={"LIST_STYLE": style, "ISIM_CONTENT_SIZE": "UICTContentSizeCategoryAccessibilityL"})
    app.wait_view(r"id=big")
    top = screen_frames(app.wait_still())
    app.drag(200, 300, 200, 230, 0.4, hold=0.3)
    moved = screen_frames(app.wait_still())
    assert moved["apple"][1] < top["apple"][1] - 30, "the rows scrolled"
    assert moved["list-header-0"][1] == pytest.approx(top["list-header-0"][1], abs=0.5), "the header stayed pinned"


def test_spacing(launch):
    app = launch("HelloContainers", env={"PAGE": "spacing"})
    app.wait_view(r"id=three")
    app.wait_still()
    dump = app.view_dump()
    shot = app.screenshot("spacing")
    assert app.quit() == 0, "exits cleanly"
    cards = [c for c in views(dump, "UIView") if c[3] == 44]
    assert [c[1] for c in cards] == [18, 72, 166], f"listRowSpacing 10 and listSectionSpacing 50: {cards}"
    assert near(shot.getpixel((8, 600)), (0, 199, 190), 40), "scrollContentBackground(.hidden): the mint background shows"
    assert near(shot.getpixel((100, 62 + 18 + 60)), (255, 255, 255), 8), "rows keep their card"


@pytest.mark.os_matrix
def test_multiple_selection(launch):
    app = launch("HelloContainers", env={"PAGE": "selection"})
    app.wait_view(r"id=pick-Date")
    app.wait_view(r"text=Edit")
    app.tap_text("Edit")
    app.wait_view(r"id=row-select-1")
    app.tap_id("pick-Banana")
    app.wait_log(r"^selected 1$")
    app.tap_id("row-select-3")
    app.wait_log(r"^selected 1,3$")
    app.wait_still()
    dump = app.view_dump()
    app.screenshot("selection")
    app.tap_id("pick-Banana")
    app.wait_log(r"^selected 3$")
    assert app.quit() == 0, "exits cleanly"
    assert "id=selected text=selected 1,3" in dump, "List(selection: Set) selects several rows in edit mode"
    assert frame(dump, "pick-Banana")[0] == 58, "rows make room for the selection circles"


def test_pinned_lazy_vstack(launch):
    app = launch("HelloContainers", env={"PAGE": "pinned"})
    app.wait_view(r"id=footer-2")
    app.wait_still()
    top = app.view_dump()
    app.drag(200, 650, 200, 225, 0.5, hold=0.3)  # reach section 1 without relying on release velocity
    app.wait_still()
    dump = app.view_dump()
    app.screenshot("pinned")
    assert app.quit() == 0, "exits cleanly"
    offset = scroll_offset(dump, "pinned-scroll")
    h0, h1, f1, f0 = frame(dump, "header-0"), frame(dump, "header-1"), frame(dump, "footer-1"), frame(dump, "footer-0")
    assert frame(top, "header-0")[1] == 0 and frame(top, "header-1")[1] == 406, "headers at their places before scrolling"
    # section 0: header 0..30, rows 30..382, footer 382..406; section 1 starts at 406
    assert 406 < offset < 406 + 352, f"scrolled into section 1 ({offset})"
    assert h1[1] == offset, "the header of the section under the top edge sticks to it"
    assert h0[1] == 376, "the previous header is pushed away by the next section"
    assert f0[1] == 382 and f1[1] == 788, "footers stay where they are when their place is visible"
    # the last visible footer: section 2's footer sits at the bottom edge while section 2 is under it
    f2 = frame(dump, "footer-2")
    vis_bottom = offset + float(re.search(r"\(0 [0-9.]+; 402 x ([0-9.]+)\) id=pinned-scroll", dump).group(1))
    # The dump prints six significant figures, so the offset and the footer can round differently.
    assert f2[1] == pytest.approx(min(1194, vis_bottom - 24), abs=0.01), f"footer pinned to the bottom edge ({f2}, bottom {vis_bottom})"
    assert grep(dump, r"id=header-1").strip(), "header drawn"


def test_pinned_grid_and_hstack(launch):
    app = launch("HelloContainers", env={"PAGE": "grid"})
    app.wait_view(r"id=cell-1-11")
    app.wait_still()
    grid0 = app.view_dump()
    app.send("swipeid grid-scroll 0 -250 0.8")
    app.wait_still()
    grid = app.view_dump()
    app.screenshot("grid")
    assert app.quit() == 0, "exits cleanly"
    # LazyVGrid: header spanning the columns, then 3 columns (flexible, flexible, fixed 60 aligned leading), 12 pt rows
    h = frame(grid0, "grid-header-0")
    assert h[0] == 0 and h[2] == 402 - 32, "section header spans the grid"
    c0, c1, c2, c3 = (frame(grid0, f"cell-0-{i}") for i in range(4))
    assert c0[1] == c1[1] == c2[1] and c3[1] == c0[1] + 40 + 12, "rows of three, 12 pt apart"
    assert abs((c3[0] + c3[2] / 2) - (c0[0] + c0[2] / 2)) <= 0.5 and c0[0] + c0[2] / 2 == 147 / 2, \
        "flexible columns share the width; cells centred in them"
    assert c2[0] == 402 - 32 - 60, "the fixed column, leading-aligned at the trailing edge"
    offset = scroll_offset(grid, "grid-scroll")
    assert frame(grid, "grid-header-0")[1] == offset, "LazyVGrid(pinnedViews: .sectionHeaders) pins the header"

    app = launch("HelloContainers", env={"PAGE": "hstack"})
    app.wait_view(r"id=h-2-4")
    app.wait_still()
    app.send("swipeid hstack-scroll -500 0 0.8")
    app.wait_still()
    hs = app.view_dump()
    assert app.quit() == 0, "exits cleanly"
    # section 1 spans x 440..880 (header 40 + 5 items of 80); a horizontal swipe of 500 pins its header
    h1, h0 = frame(hs, "hheader-1"), frame(hs, "hheader-0")
    assert h0[0] == 400 - 40 or h0[0] < h1[0], "LazyHStack: the earlier header is pushed away"
    assert h1[0] > 440, f"LazyHStack(pinnedViews:) pins the header at the leading edge ({h1})"


def test_scroll_indicators_and_bounce(launch):
    app = launch("HelloContainers", env={"PAGE": "scroll"})
    app.wait_view(r"id=bounce-always")
    app.wait_still()
    dump = app.view_dump()
    app.send("swipeid bounce-based 0 80 0.6")
    app.send("swipeid bounce-always 0 80 0.6")
    app.wait_log(r"^always bounced")
    app.wait_still()
    assert app.quit() == 0, "exits cleanly"
    assert re.search(r"id=indicators-hidden\n\s+_TtC7SwiftUI14_SUIScrollView .*, indicators hidden$", dump, re.M), \
        "scrollIndicators(.hidden)"
    assert re.search(r"id=indicators-shown\n\s+_TtC7SwiftUI14_SUIScrollView .*inset bottom 0$", dump, re.M), \
        "indicators shown by default"
    assert "based on size bounced" not in app.log, "scrollBounceBehavior(.basedOnSize): short content does not bounce"


@pytest.mark.os_matrix
def test_custom_containers(launch, ios):
    if ios_major(ios) < 18:
        pytest.skip("custom containers (Group(subviews:), ForEach(sections:), container values) are iOS 18")
    app = launch("HelloContainers", env={"PAGE": "subviews"})
    app.wait_view(r"id=section-count-2")
    app.wait_still()
    dump = app.view_dump()
    shot = app.screenshot("subviews")
    app.tap_id("toggle")
    app.wait_log(r"^transaction origin button, animated false")
    app.tap_id("animate")
    app.wait_log(r"^transaction origin unknown, animated true")
    assert app.quit() == 0, "exits cleanly"
    log = app.log

    assert "id=card-count text=4 cards" in dump, "Group(subviews:): a ForEach's views are subviews of their own"
    for ident in ("alpha", "beta", "gamma", "delta"):
        assert f"id={ident}" in dump, f"ForEach(subviews): {ident}"
    big = [f for f in re.findall(r"UILabel \([0-9.]+ [0-9.]+; [0-9.]+ x ([0-9.]+)\) id=alpha", dump)]
    assert big == ["21", "42"] or big == ["21", "41"], f"a subview placed again under .font(.largeTitle) resolves there ({big})"
    assert "text=2 in plain section" in dump and "text=1 in red section" in dump and "text=1 in plain section" in dump, \
        "ForEach(sections:): sections, their content and container values; loose views form a section"
    assert "id=greeting text=Hello, world" in dump and "id=greeting text=Hi, world" in dump, "@Entry in EnvironmentValues"
    assert re.search(r"^transaction origin button", log, re.M), "@Entry in Transaction: withTransaction(\\.origin, ...) reaches .transaction"
    reds = sum(1 for y in range(60, 400) if (lambda c: c[0] > 230 and 140 < c[1] < 200 and 140 < c[2] < 200)(shot.getpixel((10 + 16, y))))
    assert reds >= 20, f"containerValue(\\.cardTint, .red): Beta's card is red ({reds} px)"
    if ios_major(ios) >= 26:
        assert re.search(r"^ring data 0.25 4.0$", log, re.M) and re.search(r"^ring set 0.5 8.0 ring$", log, re.M), \
            "@Animatable: animatableData from the stored vars, not the @AnimatableIgnored one"


def test_safe_area_insets(launch):
    app = launch("HelloContainers", env={"PAGE": "insets"})
    app.wait_view(r"id=margins-scroll")
    app.wait_still()
    top = app.view_dump()
    app.send("swipeid inset-scroll 0 -600 0.3")
    app.wait_still()
    dump = app.view_dump()
    # a slow drag shows the indicator of the scroll view with indicator margins
    stack_y = views(top, r"_TtC7SwiftUI16_PassthroughView")[0][1]          # the page's VStack, centred in the window
    base = frame(top, "margins-scroll")[1] + stack_y
    app.send("swipeid margins-scroll 0 -40 1.2")
    grey = lambda c: c[0] < 200 and abs(c[0] - c[1]) < 6 and abs(c[1] - c[2]) < 6
    shot = app.wait_shot(lambda im: any(grey(im.getpixel((402 - 5, int(y)))) for y in range(int(base), int(base + 120))),
                         what="the scroll indicator")
    assert app.quit() == 0, "exits cleanly"
    scroll = grep(dump, r"id=inset-scroll", after=2)
    assert "(0 0; 402 x 300) text=offset 550, content 402 x 800, inset bottom 50" in scroll, \
        "safeAreaInset: the scroll view extends beneath the bar, its content inset by it (the last item scrolls above it)"
    assert frame(dump, "bottom-bar")[1:] == (250, 402, 50), "the inset view at the bottom edge"
    assert re.search(r"_SUIListScroll \(0 0; 402 x 200\) text=offset -30,", top), "safeAreaPadding(.top, 30) on a List: a content inset"
    assert frame(top, "padded-text")[2] == 140, "safeAreaPadding on other content pads it"
    ys = [y for y in range(int(base), int(base + 120)) if grey(shot.getpixel((402 - 5, y)))]
    assert ys and ys[0] >= base + 20 + 3 and ys[-1] <= base + 120 - 20 - 3, \
        f"contentMargins(.vertical, 20, for: .scrollIndicators): the indicator stays 20 pt from the ends ({ys[0]}-{ys[-1]}, frame {base})"


def test_container_relative_frame(launch):
    app = launch("HelloContainers", env={"PAGE": "crf"})
    dump = app.wait_view(r"id=half")
    assert app.quit() == 0, "exits cleanly"
    # the navigation stack's content area: 402 x (874 - 62 status - 44 bar - 34 home indicator) = 402 x 734
    assert frame(dump, "half")[2:] == (201, 367), "containerRelativeFrame measures against the navigation stack's content"


def window_rect(dump, ident):
    """The window frame of the view with this id: its own frame plus its ancestors' origins."""
    lines = dump.splitlines()
    i = next(k for k, line in enumerate(lines) if re.search(rf" id={re.escape(ident)}\b", line))
    num = lambda line: [float(v) for v in re.search(r"\((-?[0-9.]+) (-?[0-9.]+); ([0-9.]+) x ([0-9.]+)\)", line).groups()]
    x, y, w, h = num(lines[i])
    depth = len(lines[i]) - len(lines[i].lstrip())
    for line in reversed(lines[:i]):
        d = len(line) - len(line.lstrip())
        if d < depth:
            depth = d
            px, py, _, _ = num(line)
            x += px; y += py
    return x, y, w, h


@pytest.mark.os_matrix
def test_reorder_containers(launch, ios):
    """iOS 27: reorderable() items in reorderContainer stacks and grids: a long press lifts an item, the others make room
    while it is dragged, the drop calls move with the difference; collections (reorderable(collectionID:))."""
    if ios_major(ios) < 27:
        pytest.skip("reordering containers are iOS 27")
    app = launch("HelloContainers", env={"PAGE": "reorder"})
    dump = app.wait_view(r"id=item-R2")
    app.wait_still()
    c = lambda ident: (lambda r: (r[0] + r[2] / 2, r[1] + r[3] / 2))(window_rect(dump, ident))
    # the stack: A dropped on D's upper half goes before D, while dragging B and C move up
    (ax, ay), (_, by), (dx, dy) = c("row-A"), c("row-B"), c("row-D")
    app.send(f"longdrag {ax} {ay} {dx} {dy - 8} 0.6 0.8")
    app.wait_log(r"^isim: reorder lift A")
    app.wait_log(r"^rows BCAD$")
    # the grid: 6 dropped on 1's leading half goes first
    (sx, sy), (tx, ty) = c("tile-6"), c("tile-1")
    app.send(f"longdrag {sx} {sy} {tx - 15} {ty} 0.6 0.8")
    app.wait_log(r"^tiles 6,1,2,3,4,5$")
    # between collections: L1 onto R2's lower half goes to the end of the right collection
    (lx, ly), (rx, ry) = c("item-L1"), c("item-R2")
    app.send(f"longdrag {lx} {ly} {rx} {ry + 12} 0.6 0.8")
    app.wait_log(r"^left L2 right R1,R2,L1$")
    app.wait_still()
    after = app.view_dump()
    app.screenshot("reorder")
    assert app.quit() == 0, "exits cleanly"
    order = sorted(("A", "B", "C", "D"), key=lambda k: window_rect(after, f"row-{k}")[1])
    assert order == ["B", "C", "A", "D"], f"the rows are laid out in the new order ({order})"
    first = min((f"{k}" for k in range(1, 7)), key=lambda k: (window_rect(after, f"tile-{k}")[1], window_rect(after, f"tile-{k}")[0]))
    assert first == "6", f"the moved tile takes the first slot ({first} is first)"
