"""TabView and bars across iOS versions (HelloTabs). Port of tests/ui/tabs.sh and tabs_check.py.
- iOS 18 (the test device): TabSection tabs flattened into the tab bar, no bottom accessory.
- iOS 27 on iPhone 17: the bottom accessory above the floating tab bar, minimizing on scroll (accessory inline), tap to
  expand, merging glass in GlassEffectContainer and glassEffectUnion, glassEffectID morphing, interactive glass, backgroundExtensionEffect under the status bar,
  toolbar overflow by visibilityPriority with a pinned trailing item and ToolbarOverflowMenu, bottom bar minimization,
  the hard scroll edge.
- iOS 26 on iPad: .sidebarAdaptable: the sidebar with the sections; choosing a tab there."""
import re
from itertools import takewhile

import pytest

from isimtest import count_px, parse_views, rgb, screen_frames, visible


def screen_frame(dump, ident):
    return screen_frames(dump)[ident]


def test_ios18_tab_sections(launch):
    app = launch("HelloTabs")
    tree = app.wait_view(r"id=tab-Glass\b")
    assert all(f"id=tab-{t}" in tree for t in ("Home", "Bars", "Glass")), "iOS 18: TabSection tabs in the tab bar"
    assert "id=isim-tab-accessory" not in tree, "iOS 18: no bottom accessory"
    app.tap_id("tab-Glass")
    app.wait_log(r"^tab 2")
    assert app.quit() == 0


def test_ios27_bars(launch):
    app = launch("HelloTabs", os_version="27", device="iphone17")
    t0 = app.wait_view(r"id=isim-background-extension\b")
    home = app.screenshot("home")
    f0 = screen_frames(t0)
    acc, bar = f0.get("isim-tab-accessory"), f0.get("isim-tabbar")
    assert acc and bar and acc[1] + acc[3] <= bar[1] - 7 and "text=Now Playing" in t0, \
        f"bottom accessory above the floating tab bar: {acc} {bar}"
    p = rgb(home, home.width * 0.75, 57)                               # beside the Dynamic Island, above the safe area
    assert p[0] > 90 and p[2] > 90 and p[1] < 160, \
        f"backgroundExtensionEffect fills the status bar area with the mirrored hero: {p}"

    app.send("swipeid home-8 0 -200 0.4")
    t1 = app.wait_view(r"hidden id=tab-Bars\b")
    a1 = screen_frames(t1).get("isim-tab-accessory")
    assert a1 and a1[0] > 80 and "text=Inline" in t1, f"scrolling down minimizes the tab bar (accessory inline): {a1}"
    app.tap_id("tab-Home")
    app.wait_until(lambda: (lambda t: "id=tab-Bars" in t and "hidden id=tab-Bars" not in t)(app.view_dump()),
                   what="tapping the minimized tab expands the bar")

    app.tap_id("tab-Glass")

    def unions():
        u = re.findall(r"\((-?[\d.]+) (-?[\d.]+); ([\d.]+) x ([\d.]+)\) id=isim-glass-union", app.view_dump())
        return len(u) == 2 and u
    u = app.wait_until(unions, what="two glass unions")
    widths = sorted(float(x[2]) for x in u)
    assert abs(widths[0] - 110) < 1 and abs(widths[1] - 180) < 1, \
        f"GlassEffectContainer merges near shapes; glassEffectUnion merges a pair: {u}"

    t = app.view_dump()
    a, tap = screen_frame(t, "g-morph-a"), screen_frame(t, "g-interactive")
    y = a[1] + a[3] / 2
    shot = app.screenshot("glass")
    bg = rgb(shot, 395, y)

    # The first pair starts to pull together at 20 pt. With 10 pt left
    # between the circles, the neck is narrow and the background still
    # shows through 12 pt above the line between their centres.
    left, right = (screen_frame(t, f"g-near-{i}") for i in (1, 2))
    gap_x = (left[0] + left[2] + right[0]) / 2
    gap_y = left[1] + left[3] / 2 - 12
    gap = rgb(shot, gap_x, gap_y)
    assert sum(abs(p - q) for p, q in zip(gap, bg)) < 20, f"narrow glass neck: {gap} over {bg}"

    def extent(img):                                                  # the right end of the glass along the row
        xs = [x for x in range(int(a[0]), 400) if sum(abs(p - q) for p, q in zip(rgb(img, x, y), bg)) > 40]
        return max(xs) if xs else 0
    start, end = a[0] + a[2], a[0] + a[2] + 40 + 50                   # the pencil's right edge; the note's
    assert abs(extent(shot) - start) <= 3, f"one glass shape before expanding: {extent(shot)} {start}"
    app.tap_id("g-expand")                                            # withAnimation(.linear(duration: 2.5))
    app.shot_during(lambda im: start + 12 < extent(im) < end - 12, lambda im: extent(im) >= end - 3,
                    what="glassEffectID: the note's glass grows out of the pencil's")
    app.wait_shot(lambda im: abs(extent(im) - end) <= 3, what="the note's glass at its place")
    app.tap_id("g-expand")
    app.shot_during(lambda im: start + 12 < extent(im) < end - 12, lambda im: extent(im) <= start + 3,
                    what="glassEffectID: removed, the note's glass shrinks back into the pencil's")
    app.wait_shot(lambda im: abs(extent(im) - start) <= 3, what="one glass shape again")

    edge = (tap[0] + tap[2] + 1.5, tap[1] + tap[3] / 2)              # just outside the interactive glass
    idle = rgb(app.screenshot(), *edge)
    app.send("holdid g-interactive 1")                                # the sample renders itself mid-press
    held = tuple(int(c) for c in app.wait_log(r"^glass held edge (\d+) (\d+) (\d+)$").groups())
    assert sum(held) > sum(idle) + 40, f"interactive glass grows and brightens while touched: {held} {idle}"
    app.wait_shot(lambda im: abs(sum(rgb(im, *edge)) - sum(idle)) <= 12, what="released, the glass settles back")

    app.tap_id("tab-Bars")
    t4 = app.wait_view(r"id=toolbar-overflow\b")
    f4 = screen_frames(t4)
    star, ov, pin = f4.get("tb-star"), f4.get("toolbar-overflow"), f4.get("tb-pinned")
    assert star and ov and pin and "id=tb-heart" not in t4 and "id=tb-bell" not in t4, \
        f"visibilityPriority: the low item overflows, the high one stays: {star} {ov} {pin}"
    assert star[0] < ov[0] < pin[0], f"pinned trailing item at the edge, the overflow button before it: {star} {ov} {pin}"
    bb = f4.get("bb-compose")
    assert bb, "bottom bar item"
    box = (round(bb[0]), round(bb[1]), int(bb[2]), int(bb[3]))
    # The glass toolbar uses the primary label colour, independent of the accent.
    def label_pixels(img):
        return count_px(img, box, lambda c: max(c) < 90)

    assert label_pixels(app.screenshot("bars")) > 40, "the bottom bar shows before scrolling"
    # With the tab bar hidden, the 49 pt toolbar sits above the iPhone's 34 pt home inset.
    x, y, w, h = bb
    assert abs(y + h / 2 - (home.height - 34 - 49 / 2)) < 1, f"Compose above the home indicator: {bb}"
    app.tap(x + w / 2, y + h + 7)                                    # on the glass below the label
    app.wait_log(r"^bars: compose$")

    app.tap_id("toolbar-overflow")
    t5 = app.wait_view(r"id=menu-Extra\b")
    assert "id=menu-Heart" in t5, "overflow menu lists the hidden items and ToolbarOverflowMenu content"
    app.tap_id("menu-Extra")
    app.wait_log(r"bars: extra")                                      # overflow menu items run
    app.wait_view(visible("bar-8"))
    app.send("swipeid bar-8 0 -200 0.4")
    app.wait_until(lambda: label_pixels(app.screenshot("barsmin")) == 0,
                   what="toolbarMinimizationBehavior: the bottom bar slides away on scroll down")
    t6 = app.wait_view(r"_SUINavBar .*alpha<1")                       # the navigation bar fades on scroll down
    hair = [l for l in t6.splitlines() if re.search(r"UIView \(0 [\d.]+; \d+ x 0\.5\)", l) and "Nav" not in l]
    assert any("hidden" not in h for h in hair), f"scrollEdgeEffectStyle(.hard): an opaque edge with a divider: {hair[:3]}"
    assert app.has(r"AsyncImage loaded"), "AsyncImage(request:) loads with the asyncImageURLSession session"
    assert app.quit() == 0


def test_ipad_sidebar(launch):
    app = launch("HelloTabs", os_version="26", device="ipadpro11")
    app.wait_tap_id("isim-tab-sidebar-toggle")
    tree = app.wait_view(r"id=sidebar-Glass\b")
    assert "id=isim-tab-sidebar" in tree and "text=Main" in tree and "text=More" in tree, \
        "iPad sidebarAdaptable: the sidebar lists the sections and tabs"
    app.wait_tap_id("sidebar-Glass")
    app.wait_log(r"^tab 2")                                          # choosing a tab in the sidebar
    # tabViewCustomization: Edit hides a tab (check circle) and moves one within its section (handle)
    app.tap_id("sidebar-Home")
    app.wait_log(r"^tab 0")
    app.tap_id("sidebar-edit")
    app.wait_tap_id("sidebar-check-Glass")
    app.wait_log(r"^customization main - glass hidden$")
    app.wait_view(r"id=sidebar-check-Glass")                          # still listed (unchecked) while editing
    t = app.view_dump()
    x, y, w, h = screen_frame(t, "sidebar-handle-Bars")
    app.drag(x + w / 2, y + h / 2, x + w / 2, y + h / 2 - 46, 0.4)   # Bars above Home
    app.wait_log(r"^isim: tab order main: bars,home$")
    app.wait_log(r"^customization main bars,home glass hidden$")
    app.tap_id("sidebar-edit")                                       # Done
    t = app.wait_view(lambda d: "id=sidebar-edit" in d and "id=sidebar-check-" not in d, what="done editing")
    assert "id=sidebar-Glass" not in t, "a hidden tab leaves the sidebar"
    f = screen_frames(t)
    assert f["sidebar-Bars"][1] < f["sidebar-Home"][1], "the new order in the sidebar"
    app.tap_id("isim-tab-sidebar-toggle")                            # the tab bar: the same order, without Glass
    t = app.wait_view(lambda d: "id=tab-Bars" in d and "hidden id=isim-tabbar" not in d, what="tab bar back")
    f = screen_frames(t)
    assert "id=tab-Glass" not in t and f["tab-Bars"][0] < f["tab-Home"][0], "the tab bar follows the customization"
    assert app.quit() == 0


@pytest.mark.parametrize("device, scale", [("iphone15", 3), ("iphonese", 2)])
def test_floating_tab_badge(launch, device, scale):
    """A fractional button origin must not leave the circular count badge on half-pixels."""
    app = launch("HelloForms", os_version="26", device=device)
    tree = app.wait_view(visible("tab-Inbox"))
    views = parse_views(tree)
    tab = next(i for i, v in enumerate(views) if v.id == "tab-Inbox")
    children = list(takewhile(lambda v: v.depth > views[tab].depth, views[tab + 1:]))
    badge = next(v for v in children if v.cls == "UILabel" and v.text == "3")
    icon = next(v for v in children if v.cls == "UIImageView")
    x, y, w, _ = screen_frames(tree)["tab-Inbox"]
    assert abs(badge.w - badge.h) < 0.01 and 18 <= badge.h <= 19, badge
    # Wide images move the badge out, leaving five points of overlap with the icon.
    left = max(w / 2 + 8 + 1 / 3, icon.x + icon.w - 5)
    assert abs(badge.x - left) <= 0.51 / scale and badge.y == 2, (icon, badge)
    for edge in (x + badge.x, y + badge.y, badge.w, badge.h):
        assert abs(edge * scale - round(edge * scale)) < 0.01, (edge, scale)
    assert app.quit() == 0


@pytest.mark.parametrize("version, device", [("26", "iphone17"), ("27", "iphonese")])
def test_ios26_search_tab(launch, version, device):
    """iOS 26: selecting the search tab turns the floating tab bar into a circle with the tab to go back to and the search
    tab's .searchable field; typing filters, the field rides above the keyboard; the circle goes back."""
    app = launch("HelloTabs", os_version=version, device=device)
    app.wait_tap_id("tab-Search")
    t = app.wait_view(visible("tab-search-field"))
    f = screen_frames(t)
    home, field = f["tab-Home"], f["tab-search-field"]
    assert "id=search-tab" in t and home[0] < field[0], "the back circle (Home) leading, the search field after it"
    assert "UISearchBar" not in t and "id=search-field" not in t, "the field is in the tab bar, not under the title"
    bx, by, bw, bh = field
    assert bx == home[0] + home[2] + 12 and by == home[1] and bh == home[3], (home, field)
    assert bx + bw == f["isim-tabbar"][2] - home[0], "the field reaches the trailing edge of its glass"
    app.tap(bx + 22, by + bh / 2)                                 # the magnifier belongs to the field
    app.wait_view(r"id=tab-search-field .*\(editing\)")
    app.type("ap")
    app.wait_log(r"^query ap$")
    app.wait_view(lambda d: "id=fruit-Apple" in d and "id=fruit-Apricot" in d and "id=fruit-Banana" not in d, what="filtered")
    app.screenshot("search-tab")
    # The keyboard now covers the empty part of the field. On a phone without
    # a home indicator its white space bar can occupy the exact centre.
    box = (bx + bw / 2 - 40, by + 4, 80, bh - 8)
    app.wait_shot(lambda im: count_px(im, box, lambda c: max(c) < 235) > 100, what="the bar above the keyboard")
    app.tap_id("tab-Home")
    app.wait_log(r"^tab 0$")
    app.wait_view(r"id=tab-search-field .*\(editing\)", gone=True)
    assert app.quit() == 0, "exits cleanly"


def test_ios27_prominent_tab(launch):
    """TabRole.prominent (iOS 27): apart at the trailing end on a tinted glass circle, its icon white."""
    app = launch("HelloTabs", os_version="27", device="iphone17", env={"PROMINENT": "1"})
    t = app.wait_view(r"id=tab-New\b")
    shot = app.screenshot("prominent-tab")
    x, y, w, h = screen_frames(t)["tab-New"]
    c = shot.getpixel((int(x + 6), int(y + h / 2)))[:3]
    assert c[2] > 180 and c[0] < 120, f"the circle is tinted (blue) {c}"
    app.tap_id("tab-New")
    app.wait_view(r"id=new-tab")
    assert app.quit() == 0, "exits cleanly"
