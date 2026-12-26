"""SwiftUI's layout negotiation and touches (tests/swiftui-layout): layoutPriority reserves the lower priorities' minima; a frame
with a minimum and a maximum takes what it is offered, whatever its content; backgrounds, overlays and frames keep the size
of what is in them (a scaledToFill picture is not squashed), aligned, but cut text to its room; gestures, plain buttons and
an app's button styles take touches where there is content, not in its gaps."""
import re
from itertools import takewhile

import pytest
from isimtest import count_px, ios_major, parse_views, screen_frames


def relative(frames, ident, box):
    (x, y, w, h), (bx, by, _, _) = frames[ident], frames[f"box-{box}"]
    return tuple(round(v, 1) for v in (x - bx, y - by, w, h))


def about(got, want, tolerance=0.6):
    return all(w is None or abs(g - w) <= tolerance for g, w in zip(got, want))


def test_wide_gradient(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "wide-gradient"])
    app.wait_view(r"id=wide-gradient")
    app.wait_still()
    frames = screen_frames(app.view_dump())
    x, y, w, h = frames["wide-gradient"]
    shot = app.wait_shot_still()
    assert app.quit() == 0

    # Red is still below zero a fifth of the way down. Halfway in Oklab it reaches 0.558.
    assert count_px(shot, (x + w / 2, y + h / 5, 4, 4), lambda c: c[0] < 5 and c[1] > 250) >= 12
    # At 27% red has risen steeply to 39. A coarse straight segment gives only 24.
    assert count_px(shot, (x + w / 2, y + 0.27 * h, 4, 1), lambda c: abs(c[0] - 39) < 7) == 4
    assert count_px(shot, (x + w / 2, y + h / 2, 4, 4), lambda c: abs(c[0] - 142) < 8) >= 12

    # Over black the red contribution never reaches one byte level. Blue rises linearly.
    x, y, w, h = frames["alpha-gradient"]
    assert count_px(shot, (x + w / 2, y + h / 16, 4, 2), lambda c: c[0] < 3 and abs(c[2] - 16) < 4) == 8


def test_layout(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "layout"])
    app.wait_view(r"id=box-two")
    app.wait_still()
    tree = app.view_dump()
    frames = screen_frames(tree)
    shot = app.wait_shot_still()
    assert app.quit() == 0

    for ident, box, want in [
        # a higher priority leaves the others their minimum
        ("two-low", "two", (0, 0, 50, 20)), ("two-high", "two", (50, 0, 130, 20)),
        ("three-0", "three", (0, 0, 20, 20)), ("three-2", "three", (30, 0, 80, 20)), ("three-1", "three", (120, 0, 60, 20)),
        ("nan-a", "nan", (0, 0, 60, 20)), ("nan-b", "nan", (60, 0, 60, 20)), ("nan-c", "nan", (120, 0, 60, 20)),
        ("column-low", "column", (0, 0, 60, 10)), ("column-high", "column", (0, 10, 60, 50)),
        # a frame with both limits, its content overflowing it in the middle
        ("both-frame", "both", (0, 0, 150, 40)), ("both-photo", "both", (0, -55, 150, 150)),
        ("banner-photo", "banner", (0, -45, 150, 150)), ("card-photo", "card", (0, -55, 150, 150)),
        ("wide-frame", "wide", (0, 5, 100, 10)), ("wide-child", "wide", (-30, 5, 160, 10)),
        ("ideal", "ideal", (0, 0, 70, 20)), ("ideal-rest", "ideal", (70, 0, 80, 20)),
        # backgrounds and overlays: their own size, aligned
        ("line", "line", (0, 26, 150, 4)), ("dot", "dot", (142, 0, 8, 8)), ("mirrored", "mirrored", (142, 0, 8, 8)),
        ("behind-photo", "behind", (0, -60, 150, 150)), ("over-photo", "over", (0, -60, 150, 150)),
        ("reader-photo", "reader", (0, 0, 150, 150)),
        # modifiers and layouts around a text keep their own height in a smaller room
        ("flex-background", "cut-frame", (0, 0, 150, 45)),
        ("minimum", "minimum", (None, -7, None, 44)), ("fixed", "fixed", (45, -15, 60, 60)),
    ]:
        got = relative(frames, ident, box)
        assert about(got, want), f"{ident}: {got}, expected {want}"

    title = relative(frames, "card-title", "card")
    assert about((title[0] + title[2] / 2, title[1] + title[3] / 2), (75, 20)), f"the title in the middle of the card: {title}"
    # A lower-priority label gets the space left after a full-width
    # measurement of its sibling, even if an ellipsis would not fit.
    maximum = relative(frames, "maximum-text", "maximum")[2]
    for case in ("squeezed", "rich"):
        high, low = relative(frames, f"{case}-high", case), relative(frames, f"{case}-low", case)
        assert abs(high[2] - maximum) <= 0.6, f"{case}: higher priority has first choice: {high} vs {maximum}"
        assert abs(low[2] - (172 - maximum)) <= 0.6, f"{case}: remaining space: {low}"
        assert low[0] + low[2] <= 180.6 and high[0] + high[2] <= low[0] - 7, f"{case}: they stay apart, in the row: {high} {low}"
    assert relative(frames, "short-low", "short")[2] < 8, "shorter text than an ellipsis keeps its own width"
    for case in ("cut-frame", "cut-overlay", "cut-reader", "cut-stack", "cut-group", "cut-rich"):
        x, y, w, h = relative(frames, case, case)
        assert y >= -0.5 and y + h <= 45.5, f"{case}: text is cut to its room: {(x, y, w, h)}"
    for case in ("cut-reader", "cut-stack", "cut-group", "cut-rich"):
        x, y, w, h = frames[case]
        assert count_px(shot, (x, y + 24, w, 18), lambda c: max(c[:3]) < 90) > 50, f"{case}: both lines there is room for are drawn"
    views = parse_views(tree)
    start = next(i for i, v in enumerate(views) if v.id == "cut-rich")
    lines = list(takewhile(lambda v: v.depth > views[start].depth, views[start + 1:]))
    assert lines and all(v.y >= -0.5 and v.y + v.h <= views[start].h + 0.5 for v in lines), f"nor are its styled words drawn outside: {lines}"
    _, y, _, h = relative(frames, "padded", "padded")
    assert h > 18 and abs(y + h / 2 - 10) <= 1, f"padding does not eat into the line of text: {(y, h)}"
    assert relative(frames, "tall", "tall")[3] > 45.5, "but not text of a fixed size"


@pytest.mark.os_matrix
def test_baselines(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "baselines"])
    app.wait_view(r"id=mixed")
    app.wait_still()
    frames = screen_frames(app.view_dump())
    shot = app.wait_shot_still()
    assert app.quit() == 0
    # One visible line in the same font, even when cut by a frame or nested in a padded stack.
    for i in range(3):
        left, right = frames[f"left-{i}"], frames[f"right-{i}"]
        assert abs(left[1] - right[1]) < 1, f"row {i}: {left} vs {right}"
    # The red suffix follows the italic word, without overlapping it.
    x, y, w, h = frames["mixed"]
    assert count_px(shot, (x + w - 21, y, 21, h), lambda c: c[0] > 180 and max(c[1:]) < 100) > 15


@pytest.mark.parametrize("button", ["move", "unpin"])
def test_reused_scroll_view_updates_pins(launch, button):
    app = launch("SwiftUILayoutTest", args=["-page", "changing-pins"], device="iphone15", os_version="26")
    app.wait_tap_id(button)
    before = screen_frames(app.wait_still())
    app.drag(200, 600, 200, 350, 0.4, hold=0.3)
    after = screen_frames(app.wait_still())
    assert after["body"][1] < before["body"][1] - 150
    if button == "move":
        assert after["header"][1] == pytest.approx(before["header"][1], abs=0.5), "the title is outside the scroll view"
    else:
        assert after["header"][1] + after["header"][3] == pytest.approx(after["body"][1], abs=0.5), "the unpinned header scrolls with its section"


def test_nested_toggle_height(launch):
    """The toggle takes its label's height from the inner scroll view, even when the switch is taller."""
    app = launch("SwiftUILayoutTest", args=["-page", "nested-toggle"], device="iphone15", os_version="26")
    app.wait_view(r"id=toggle")
    frames = screen_frames(app.wait_still())
    assert app.quit() == 0
    assert frames["label"][3] == pytest.approx(20, abs=0.5)
    assert frames["toggle"][3] == pytest.approx(20, abs=0.5)


def test_centered_row_edges(launch):
    """At 3x the two edges of a centered child can round in opposite directions."""
    app = launch("SwiftUILayoutTest", args=["-page", "row-centers"], device="iphone15", os_version="26")
    app.wait_view(r"id=small")
    frames = screen_frames(app.wait_still())
    assert app.quit() == 0
    for row, child, top, bottom in [("tall", "short", 11, 156), ("large", "small", 6, 74)]:
        _, y, _, h = frames[child]
        offset = y - frames[row][1]
        assert (3 * offset, 3 * (offset + h)) == pytest.approx((top, bottom), abs=0.01)


def test_paging_in_both_axes(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "pages-both"], device="iphone15", os_version="26")
    app.wait_view(r"id=pages")
    app.wait_still()
    app.drag(330, 400, 50, 400, 0.4, hold=0.3)
    app.wait_still()
    offsets = re.findall(r"^page-x ([-0-9.]+)$", app.log, re.M)
    assert offsets and float(offsets[-1]) == pytest.approx(393, abs=0.5), "the horizontal drag settled one screen over"


@pytest.mark.parametrize("page, top", [("pinned-title", 59 + 54), ("pinned-drawer", 59 + 54 + 52)])
def test_pinned_header_under_large_title(launch, page, top):
    app = launch("SwiftUILayoutTest", args=["-page", page], device="iphone15", os_version="26")
    app.wait_view(r"id=pinned-header")
    before = screen_frames(app.wait_still())
    app.drag(200, 600, 200, 350, 0.4, hold=0.3)
    after = screen_frames(app.wait_still())
    assert before["pinned-header"][1] > top + 40, "the large title starts above the header"
    assert after["row-8"][1] < before["row-8"][1] - 150, "the rows scrolled past the title"
    assert after["pinned-header"][1] == pytest.approx(top, abs=0.5), "the header clears the bar and any fixed drawer"


@pytest.mark.parametrize("button, row", [("reader", 20), ("position", 20), ("near", 13), ("near-id", 13)])
def test_bottom_anchor_under_large_title(launch, button, row):
    app = launch("SwiftUILayoutTest", args=["-page", "pinned-title"], device="iphone15", os_version="26")
    app.wait_view(f"id=row-{row}")
    before = screen_frames(app.wait_still())
    edge = 852 - 34
    _, y, _, h = before[f"row-{row}"]
    if row == 13:
        assert 0 < y + h - edge < before["pinned-header"][1] - (59 + 54), "only part of the title needs to scroll away"
    app.tap_id(button)
    _, y, _, h = screen_frames(app.wait_still())[f"row-{row}"]
    assert y + h == pytest.approx(edge, abs=0.5), "the target ends at the safe edge"


def test_header_below_search_drawer(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "list-drawer"], device="iphone17", os_version="26")
    app.wait_view(r"id=fruit-header")
    frames = screen_frames(app.wait_still())
    _, y, _, h = frames["search-field"]
    assert frames["fruit-header"][1] >= y + h, "the first section clears the search field under the inline title"


def test_priorities_cost(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "cost"])
    same, ten, forty = (int(v) for v in app.wait_log(r"^cost (\d+) (\d+) (\d+)$").groups())
    assert app.quit() == 0
    assert same > 0 and ten == same and forty == 4 * ten, f"distinct priorities need no further measurements: {same} {ten} {forty}"


@pytest.mark.parametrize("page", ["cover", "cover-stack", "cover-tab", "cover-background"])
def test_picture_behind_the_screen(launch, page):
    app = launch("SwiftUILayoutTest", args=["-page", page], device="iphone15", os_version="26")
    app.wait_view(r"id=photo")
    app.wait_still()
    frames = screen_frames(app.view_dump())
    assert app.quit() == 0
    x, y, w, h = frames["photo"]
    assert abs(w - h) < 1, f"the picture keeps its shape: {frames['photo']}"
    assert x <= 0 and x + w >= 393 and y <= 0.5 and y + h >= 851.5, f"it covers the screen: {frames['photo']}"
    if page != "cover-tab":
        # SwiftUI centres the square in the safe area first, then expands it
        # vertically while retaining the horizontal origin of that square.
        assert abs(x - (393 - (852 - 59 - 34)) / 2) < 1, frames["photo"]
    tx, _, tw, _ = frames["title"]
    assert abs(tx + tw / 2 - 196.5) < 1, f"the title stays in the middle: {frames['title']}"


@pytest.mark.parametrize("page", ["tall", "tall-pushed"])
def test_content_taller_than_the_screen(launch, page):
    app = launch("SwiftUILayoutTest", args=["-page", page], device="iphone15", os_version="26")
    app.wait_view(r"id=tall-child")
    app.wait_still()
    x, y, w, h = screen_frames(app.view_dump())["tall-child"]
    assert app.quit() == 0
    assert abs(y + h / 2 - (59 + 852 - 34) / 2) < 1 and abs(h - 1000) < 1, f"it is centered on the safe area: {(x, y, w, h)}"


def test_text_longer_than_the_screen(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "tall-text"], device="iphone15", os_version="26")
    app.wait_view(r"id=tall-text")
    app.wait_still()
    x, y, w, h = screen_frames(app.view_dump())["tall-text"]
    assert app.quit() == 0
    # Body at the default type size: the first line and 33 more at 22 pt intervals.
    assert abs(h - (20.3 + 33 * 22)) < 1, f"only whole lines fit: {(x, y, w, h)}"
    assert abs(y + h / 2 - (59 + 852 - 34) / 2) < 1, "centered in the safe area"


@pytest.mark.parametrize("page, top", [("bar-none", 59), ("bar-keyboard", 59), ("bar-bottom", 59), ("bar-item", 59 + 54)])
def test_empty_navigation_bar(launch, page, top):
    app = launch("SwiftUILayoutTest", args=["-page", page], device="iphone15", os_version="26")
    app.wait_view(r"id=top")
    app.wait_still()
    y = screen_frames(app.view_dump())["top"][1]
    assert app.quit() == 0
    assert abs(y - top) < 1, f"room for a navigation bar only with something in it: {y}, expected {top}"


def check_bar_background(shot, bottom, visible):
    # iPhone 15 on iOS 27.3.1. Check a clear strip beside the title, including the join at y=113.
    def yellow(c):
        r, g, b = c
        return r > 220 and g > 170 and b < 70

    if visible:
        # Leave the last row for the separator on a collapsed bar.
        height = bottom - 59 - (bottom == 113)
        assert count_px(shot, (280, 59, 12, height), yellow) == 12 * height, "fill through the title"
    else:
        assert count_px(shot, (280, 59, 12, bottom - 59), yellow) == 0, "no coloured strip at the top"
    assert count_px(shot, (280, bottom, 12, 60), yellow) == 0, "fill stops before the content"
    title = (16, 113, 130, 52) if bottom > 113 else (145, 59, 103, 54)
    assert count_px(shot, title, lambda c: max(c) < 100) > 40, "the title remains visible over the fill"


@pytest.mark.parametrize("page, visibility", [
    ("static", "automatic"), ("static", "visible"), ("inline", "automatic"), ("inline", "visible"),
    ("scroll", "automatic"), ("scroll", "visible"), ("scroll", "hidden"), ("list", "visible"),
])
def test_navigation_bar_background(launch, page, visibility):
    args = ["-page", "bar-background", "-content", page, "-visibility", visibility]
    app = launch("SwiftUILayoutTest", args=args, device="iphone15", os_version="27.3.1")
    marker = "row-8" if page == "list" else "body"
    app.wait_view(f"id={marker}")
    before = screen_frames(app.wait_still())[marker]
    check_bar_background(app.wait_shot_still(), 113 if page == "inline" else 165, visibility == "visible")
    if page in ("scroll", "list"):
        app.drag(200, 600, 200, 350, 0.4, hold=0.3)
        after = screen_frames(app.wait_still())[marker]
        assert after[1] < before[1] - 150, "the content scrolled past the large title"
        check_bar_background(app.wait_shot_still(), 113, visibility != "hidden")
        if visibility == "automatic":
            app.drag(200, 200, 200, 650, 0.4, hold=0.3)
            assert screen_frames(app.wait_still())[marker][1] == pytest.approx(before[1], abs=0.5)
            check_bar_background(app.wait_shot_still(), 165, False)
    assert app.quit() == 0


def test_navigation_bar_subtitle_background(launch):
    args = ["-page", "bar-background", "-content", "subtitle"]
    app = launch("SwiftUILayoutTest", args=args, device="iphone15", os_version="27.3.1")
    for action, visible in [(None, True), ("hide-fill", False), ("show-fill", True)]:
        if action:
            app.wait_tap_id(action)
        app.wait_view("id=hide-fill" if visible else "id=show-fill")
        frames = screen_frames(app.wait_still())
        _, y, _, h = frames["isim-nav-subtitle"]
        top = frames["body"][1]
        assert y + h <= top and top == pytest.approx(165 + 19 + 1/3, abs=0.5), "room for the subtitle"
        shot = app.wait_shot_still()
        check_bar_background(shot, round(top), visible)
        assert count_px(shot, (16, 163, 100, 13), lambda c: c[0] < 200) > 20, "subtitle ink"
    assert app.quit() == 0


@pytest.mark.parametrize("content, search", [("list", False), ("scroll", False), ("list", True), ("scroll", True)])
def test_large_title_subtitle(launch, content, search):
    """The subtitle is placed the same over a list and other content, leaves with its title and comes back where it was."""
    args = ["-page", "bar-subtitle", "-content", content, "-search", "YES" if search else "NO"]
    app = launch("SwiftUILayoutTest", args=args, device="iphone15", os_version="27.3.1")
    marker = "row-6" if content == "list" else "body"

    def ink(shot, box):
        """What stands out from the background, which can fade from one row to the next."""
        x, y, w, h = map(int, box)
        return sum(max(abs(a - b) for a, b in zip(shot.getpixel((i, j))[:3], shot.getpixel((x, j))[:3])) > 8
                   for j in range(y, y + h) for i in range(x, x + w))

    # (x 4 is left of the title, x 145 of the inline title)
    large, row = (4, 115, 141, 69), (4, 66, 141, 38)

    def expanded(count):
        app.wait_view(rf"id=isim-nav-subtitle text=Laid out {count}$")
        views = {v.id: v for v in parse_views(app.wait_still())}
        assert "alpha<1" not in views["isim-nav-subtitle"].line and "alpha<1" in views["isim-nav-inline-subtitle"].line
        shot = app.wait_shot_still()
        assert ink(shot, (4, 158, 141, 13)) > 60 and ink(shot, row) == 0, "one subtitle, under the large title"
        return ink(shot, large), screen_frames(app.view_dump())[marker]

    def collapsed(count):
        app.wait_view(rf"id=isim-nav-inline-subtitle text=Laid out {count}$")
        app.wait_view(r"alpha<1 id=isim-nav-subtitle")
        app.wait_still()
        shot = app.wait_shot_still()
        assert ink(shot, row) == 0, "nothing of the large title or its subtitle beside the inline one"
        assert ink(shot, (145, 83, 103, 16)) > 20, "the inline subtitle"

    app.wait_view(rf"id={marker}")
    subtitle = screen_frames(app.wait_still())["isim-nav-subtitle"]
    assert subtitle == pytest.approx((16, 158, 361, 13 + 1/3), abs=0.01), "one place, whatever scrolls"
    rest = expanded(0)
    app.drag(185, 530, 185, 440 - 52 * search, 0.8, hold=0.3)
    collapsed(0)
    app.tap_id("again")                                          # laid out while the large title is away
    collapsed(1)
    app.tap_id("open")
    app.wait_view(r"id=detail")
    app.wait_still()
    app.tap_id("isim-nav-back")
    app.wait_view(r"id=detail", gone=True)
    collapsed(1)
    app.drag(185, 300, 185, 600, 0.8, hold=0.3)
    back = expanded(1)
    assert back[1] == pytest.approx(rest[1], abs=0.5) and abs(back[0] - rest[0]) < 40, "back where it was"
    if search:
        app.wait_tap_id("search-field")
        app.wait_view(r"id=search-field .*\(editing\)")
        app.type("Ro")
        app.tap_id("search-cancel")
        app.wait_view(r"id=search-field .*\(editing\)", gone=True)
        assert expanded(1) == back, "and after a search"
    assert app.quit() == 0


@pytest.mark.os_matrix
@pytest.mark.parametrize("rtl", [False, True])
def test_bottom_bar_touches(launch, ios, rtl):
    args = ["-page", "bar-touches"] + (["-AppleTextDirection", "YES"] if rtl else [])
    app = launch("SwiftUILayoutTest", args=args)
    app.wait_view(r"id=bar-done")
    f = screen_frames(app.wait_still())
    assert (f["bar-off"][0] > f["bar-go"][0]) == rtl
    for item in ("off", "rename", "info", "go"):
        x, y, w, h = f["bar-" + item]
        app.tap(x + w / 2, y + h + 6)      # below the item, inside the shared glass on iOS 26+
    x, y, w, h = f["bar-done"]
    app.tap(x + 2, y + 2)                  # rejected by the circular content shape
    app.tap(x + w / 2, y + h / 2)
    app.wait_log(r"^bar done$")
    assert app.quit() == 0
    glass = ios_major(ios) >= 26
    assert re.findall(r"^bar (\w+)$", app.log, re.M) == (["rename", "go", "done"] if glass else ["done"])


@pytest.mark.parametrize("page, title", [("tab-short", "One"), ("tab-long", "Recommendations")])
def test_single_tab(launch, page, title):
    app = launch("SwiftUILayoutTest", args=["-page", page], device="iphone15", os_version="26")
    app.wait_view(f"id=tab-{title}")
    app.wait_still()
    x, _, w, _ = screen_frames(app.view_dump())[f"tab-{title}"]
    assert app.quit() == 0
    assert abs(x + w / 2 - 196.5) < 1, f"in the middle: {(x, w)}"
    # The button sits 4 pt inside each end of the capsule. Title width varies with the font.
    if page == "tab-short":
        assert abs(w - 94) < 1
    else:
        assert 120 < w < 150


def test_single_tab_minimized(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "tab-minimized"], device="iphone15", os_version="26")
    app.wait_view(r"id=accessory")
    app.wait_still()
    before = screen_frames(app.view_dump())
    ax, _, aw, _ = before["isim-tab-accessory"]
    x, _, w, _ = before["accessory"]
    assert abs(before["tab-One"][2] + 8 - aw) < 1
    assert abs(x + w / 2 - (ax + aw / 2)) < 1, "a short accessory is centered in its capsule"
    app.drag(200, 600, 200, 300, 0.3)
    app.wait_until(lambda: screen_frames(app.view_dump())["tab-One"][2] < 60, what="the bar to minimize")
    app.wait_still()
    frames = screen_frames(app.view_dump())
    assert app.quit() == 0
    x, _, w, _ = frames["tab-One"]
    assert abs(x - 25) < 1, f"at the leading edge: {(x, w)}"
    assert x + w <= frames["isim-tab-accessory"][0], f"beside its accessory: {(x, w)} {frames['isim-tab-accessory']}"


def test_touches(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "touch"])
    app.wait_view(r"id=tap-l")
    frames = screen_frames(app.wait_still())

    def check_tap(label, x, y, hits):
        # A dump follows touch-up in the event queue. Wait for it in the same
        # output stream as the hits so a miss also has a definite end.
        marker = r"\bid=tap-l\b"
        count = app.count(marker)
        start = len(app.log)
        app.tap(x, y)
        app.send("dump")
        app.wait_log(marker, count=count + 1)
        got = re.findall(r"^hit (\w+)$", app.log[start:], re.M)
        assert got == list(hits), f"{label} at ({x:g}, {y:g}): {got}, expected {list(hits)}"

    def tap(ident, dx, dy, *hits):
        x, y, w, h = frames[ident]
        check_tap(ident, x + w * dx, y + h * dy, hits)

    def gap(name, *hits):
        (x, y, w, h), (x2, _, _, _) = frames[f"{name}-l"], frames[f"{name}-r"]
        check_tap(f"{name} gap", (x + w + x2) / 2, y + h / 2, hits)

    for name in ("tap", "gesture", "plain", "custom"):          # only where the texts are
        gap(name)
        tap(f"{name}-l", 0.5, 0.5, name)
        tap(f"{name}-r", 0.5, 0.5, name)
    for name in ("shape", "color", "gradient", "material", "view", "platform", "faint", "filled", "shaped", "default", "borderless", "bordered"):
        gap(name, name)
        tap(f"{name}-l", 0.5, 0.5, name)
    gap("nested")
    tap("nested-l", 0.5, 0.5, "outer")
    tap("nested-r", 0.5, 0.5, "inner")
    tap("off-l", 0.5, 0.5)
    tap("invisible-l", 0.5, 0.5)
    tap("circle", 0.06, 0.06)
    tap("circle", 0.5, 0.5, "circle")
    tap("circle", 0.2, 0.2, "circle")
    tap("ring", 0.5, 0.5)
    tap("ring", 0.5, 0.0, "ring")
    tap("clear", 0.5, 0.5)
    tap("photo", 0.05, 0.05, "photo")
    assert app.quit() == 0
