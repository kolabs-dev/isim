"""iOS 26 SwiftUI additions (HelloSwiftUI -bars… and HelloOSVersions swiftui, under iOS 26): safeAreaBar (out of the
home indicator's area, the scroll-edge fade behind it), ConcentricRectangle (concentric with a container shape),
sliderThumbVisibility(.hidden) (UIKit's thumbless slider: a drag anywhere moves it), labelIconToTitleSpacing,
searchToolbarBehavior(.minimize), DefaultToolbarItem(kind: .search), tab bar symbol alignment, and
tabViewSearchActivation(.searchTabSelection)."""
from isimtest import parse_views, screen_frames, visible

BLUE = (0, 136, 255)


def bars(launch, page):
    return launch("HelloSwiftUI", args=[page], os_version="26", device="iphone17")


def _children_of(views, ident):
    """Direct and descendant views inside the first view with accessibilityIdentifier `ident`."""
    for i, v in enumerate(views):
        if v.id == ident:
            out = []
            for child in views[i + 1:]:
                if child.depth <= v.depth:
                    break
                out.append(child)
            return out
    return []


def test_safe_area_bar(launch):
    app = bars(launch, "-bars")
    tree = app.wait_view(r"id=total-bar")
    assert "id=safe-area-bar-fade" in tree
    f = app.wait_until(
        lambda: frames if (frames := screen_frames(app.view_dump()))["total-bar"][1]
        + frames["total-bar"][3] <= 874 - 34 + 0.5 else None,
        what="the bar above the home indicator",
    )
    assert f["safe-area-bar-fade"][2] == 402, "the bar (and its fade) spans the screen"
    assert f["safe-area-bar-fade"][1] + f["safe-area-bar-fade"][3] >= 873.5, "the fade reaches the screen edge"
    assert app.quit() == 0


def test_shapes_slider_label(launch):
    app = bars(launch, "-bars-shapes")
    tree = app.wait_view(r"id=level")
    f = screen_frames(tree)
    x, y, _, _ = f["concentric"]
    bx, by = x + 10, y + 10               # the blue ConcentricRectangle, 10 pt inside a 30 pt container: 20 pt corners
    img = app.wait_shot_still()
    px = lambda dx, dy: img.getpixel((int(bx + dx), int(by + dy)))[:3]       # noqa: E731
    assert px(4, 4) != BLUE and px(100, 4) == BLUE and px(16, 16) == BLUE, (px(4, 4), px(100, 4), px(16, 16))
    # labelIconToTitleSpacing(24): the title 24 pt after the icon (8 pt by default)
    wide = _children_of(parse_views(tree), "wide-label")
    icon = next(v for v in wide if v.cls.endswith("ImageView") and v.x == 0)
    title = next(v for v in wide if v.cls == "UILabel" and v.y == 0)
    assert abs(title.x - icon.w - 24) < 0.01, (icon, title)
    # sliderThumbVisibility(.hidden): no thumb to grab, a drag anywhere on the track moves the value
    sx, sy, sw, sh = f["level"]
    app.drag(sx + sw * 0.8, sy + sh / 2, sx + sw * 0.95, sy + sh / 2, 0.3)
    app.wait_log(r"^level 0\.[5-9]")
    assert app.quit() == 0


def search_twice(app, button):
    """The button starts a search, and another one after Cancel."""
    for text in ("Ch", "Ap"):
        app.wait_tap_id(button)
        app.wait_view(r'id=search-field text="" \(editing\)')
        app.type(text)
        app.wait_log(rf"^query {text}$")
        app.tap_id("search-cancel")
        app.wait_view(r"id=search-field .*\(editing\)", gone=True)
        app.wait_view(visible(button))


def test_search_minimize(launch):
    app = bars(launch, "-bars-search")
    tree = app.wait_view(visible("search-minimized"))
    assert 'id=search-field text="" placeholder' in tree and "hidden id=search-field" in tree, "minimized: the field hides"
    x, y, w, h = screen_frames(tree)["search-minimized"]                    # a round button where DefaultToolbarItem has it
    assert w == h == 44 and x + w > 380 and y > 780, f"in the bottom bar: {(x, y, w, h)}"
    assert "id=toolbar-search" not in tree, "one search button"
    search_twice(app, "search-minimized")
    assert not visible("search-field")(app.view_dump())
    assert app.quit() == 0


def test_toolbar_search_button(launch):
    """Where the field is not at the bottom, DefaultToolbarItem(kind: .search) is a button of its own that starts a search."""
    app = launch("HelloSwiftUI", args=["-bars-search"], os_version="26", device="ipadpro11")
    app.wait_view(visible("toolbar-search"))
    search_twice(app, "toolbar-search")
    assert app.quit() == 0


def test_tab_symbols(launch):
    """Tab bar symbols stand on one line above their titles, including those without a measured iOS box (book)."""
    app = launch("HelloOSVersions", args=["swiftui"], os_version="26", device="iphone17")
    tree = app.wait_view(r"id=tab-Library")
    views = parse_views(tree)
    centers = []
    for tab in ("tab-Home", "tab-Library"):
        icon = next(v for v in _children_of(views, tab) if v.cls == "UIImageView")
        centers.append(icon.y + icon.h / 2)
    assert all(17 < y < 23 for y in centers) and abs(centers[0] - centers[1]) < 2, centers
    assert app.quit() == 0


def test_tab_search_activation(launch):
    app = bars(launch, "-bars-tabs")
    app.wait_tap_id("tab-Search")
    app.wait_view(r"id=tab-search-field .*\(editing\)")                      # focused on selection
    assert app.quit() == 0
