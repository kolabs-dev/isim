"""SwiftUI .searchable in a NavigationStack. On an iPhone with iOS 26 the field stands on glass at the bottom of the
screen, rides on the keyboard while searching (with its close button on the trailing side in LTR and RTL), and clears
in place when its clear button is tapped while not editing (HelloNavStack). In tabs, and before iOS 26, it is under
the large title: it goes first when the content scrolls, and a drag never leaves it or the title halfway (HelloLists)."""
import re

import pytest
from isimtest import screen_frames, visible


def _open_search(launch, rtl=False):
    app = launch("HelloNavStack", args=["-AppleTextDirection", "YES"] if rtl else [],
                 os_version="26", device="iphone17")
    app.wait_tap_id("push-search")
    app.wait_view(r"id=result-Banana")
    return app, app.wait_still()


@pytest.mark.parametrize("rtl", [False, True])
def test_field_at_the_bottom(launch, rtl):
    app, tree = _open_search(launch, rtl=rtl)
    rest = (28, 874 - 28 - 48, 402 - 56, 48)
    assert screen_frames(tree)["search-field"] == rest, "alone at the bottom"
    assert re.search(r"_SUIListScroll .*inset bottom 86", tree), "the list ends above it"

    app.tap_id("search-field")
    app.wait_log(r"isim: keyboard shown")
    app.wait_view(r'id=search-field text="" \(editing\)')
    f = screen_frames(app.wait_still())
    x, y, w, h = f["search-field"]
    close = f["search-cancel"]
    assert h == 44 and y < 600, f"on the keyboard: {(x, y, w, h)}"
    if rtl:
        assert close == (16, y, 44, 44) and x == close[0] + close[2] + 8 and x + w == 402 - 16, \
            f"the close button is on the left: {(x, y, w, h)} {close}"
    else:
        assert x == 16 and close == (x + w + 8, y, 44, 44), \
            f"on the keyboard, a close button beside it: {(x, y, w, h)} {close}"

    app.tap_id("search-cancel")
    app.wait_view(r"id=result-Banana")
    app.wait_until(lambda: screen_frames(app.view_dump())["search-field"] == rest, what="back at the bottom")
    assert app.quit() == 0


@pytest.mark.parametrize("rtl", [False, True])
def test_clear_while_not_editing(launch, rtl):
    """Search puts the keyboard away, and the field goes back to the bottom with its text. Tapping its clear button
    empties it once, and the field rides back up on the keyboard."""
    app, _ = _open_search(launch, rtl=rtl)
    app.tap_id("search-field")
    app.wait_log(r"isim: keyboard shown")
    app.wait_still()
    app.type("ap")
    app.wait_log(r"^search text ap$")
    app.send("key return")
    app.wait_until(lambda: "(editing)" not in app.view_dump(), what="Search ends editing")
    x, y, w, h = screen_frames(app.wait_still())["search-field"]
    assert y > 700, f"the keyboard is away, and the field is at the bottom: {(x, y, w, h)}"

    clears = app.count(r"^search text $")
    shown = app.count(r"isim: keyboard shown")
    app.tap(x + 24 if rtl else x + w - 24, y + h / 2)
    app.wait_view(r'id=search-field text="" \(editing\)')
    app.wait_log(r"^search text $", count=clears + 1)
    app.wait_log(r"isim: keyboard shown", count=shown + 1)
    app.wait_until(lambda: screen_frames(app.view_dump())["search-field"][1] < 600,
                   what="it is edited again, on the keyboard")
    assert app.quit() == 0
    assert app.count(r"^search text $") == clears + 1, "clear sends a single text change"


def test_pull_to_search_in_a_tab(launch):
    """The iOS 27 drawer starts collapsed. A short pull reveals it without refreshing the list."""
    app = launch("HelloLists", os_version="27.3.1", device="iphone15")
    app.wait_view(visible("fruit-Apple"))
    tree = app.wait_still()
    assert not visible("search-field")(tree)
    apple = screen_frames(tree)["fruit-Apple"][1]
    assert apple == pytest.approx(221, abs=1), "the first section starts directly below the title"
    app.drag(200, 400, 200, 452, 0.4, hold=0.3)
    opened = app.wait_still()
    assert visible("search-field")(opened)
    assert screen_frames(opened)["fruit-Apple"][1] == pytest.approx(apple + 52, abs=0.5)
    app.tap_id("search-field")
    app.type("Ch")
    app.wait_log(r"^query Ch$")
    filtered = app.wait_still()
    assert visible("fruit-Cherry")(filtered) and not visible("fruit-Apple")(filtered)
    app.wait_tap_id("search-cancel")
    app.wait_view(visible("fruit-Apple"))
    app.wait_still()
    app.drag(200, 400, 200, 348, 0.4, hold=0.3)
    closed = app.wait_still()
    assert not visible("search-field")(closed)
    assert screen_frames(closed)["fruit-Apple"][1] == pytest.approx(apple, abs=0.5)
    assert app.quit() == 0
    assert not app.count(r"^refreshed ")


def test_field_under_the_title_goes_first(launch):
    app = launch("HelloLists", os_version="26", device="iphonese")       # (short enough for the list to scroll)
    app.wait_view(r"id=fruit-Apple")
    tree = app.wait_still()

    def offset(dump):
        return float(re.search(r"_SUIListScroll .*text=offset (-?[0-9.]+)", dump)[1])

    def drag(dy):
        app.drag(200, 400, 200, 400 + dy, 0.4, hold=0.3)
        return app.wait_still()

    top, field = offset(tree), screen_frames(tree)["search-field"]
    assert field[3] == 36
    tree = drag(-25)
    assert offset(tree) == top and screen_frames(tree)["search-field"] == field, "a short drag springs back"
    tree = drag(-55)
    assert offset(tree) == top + 52 and re.search(r"_SUISearchBar .* hidden", tree), "the field is gone, the title is not"
    tree = drag(-60)
    assert offset(tree) == top + 104, "then the title"
    assert app.quit() == 0
