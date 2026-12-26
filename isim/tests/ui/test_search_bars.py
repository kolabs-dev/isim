"""Search bar placements (HelloSearchBars, UINavigationItem.preferredSearchBarPlacement). iPhone under iOS 26:
.integrated puts the field in the navigation controller's toolbar at searchBarPlacementBarButtonItem (between Compose
and Add), activating it lifts the field above the keyboard, Cancel puts it back; .integratedButton is a toolbar search
button. iPad: a field in the navigation bar row, trailing (.integrated / .inline) or centred (.integratedCentered).
Before iOS 26, .inline is stacked on iPhone and in the bar row on iPad."""
import pytest
from isimtest import count_px, screen_frames


def major(ios):
    return int(str(ios[0] or "18").split(".")[0])


def ipad_os(ios):
    osv = ios[0]
    return "17.5" if osv and str(osv).split(".")[0] == "17" else osv     # the iPad Pro 11-inch (M4) needs iOS 17.5


@pytest.mark.os_matrix
def test_search_in_toolbar_iphone(launch, ios):
    if major(ios) < 26:
        app = launch("HelloSearchBars", args=["inline"])
        app.wait_log(r"^hsb placement preferred 1 effective 2$")       # inline is stacked on iPhone before iOS 26
        f = screen_frames(app.wait_view(r"id=search-field"))
        nav, bar = f["nav-bar"], f["search-bar"]
        assert bar[1] >= 100 and bar[1] + bar[3] <= nav[1] + nav[3] + 1, f"stacked below the title: {bar} {nav}"
        assert app.quit() == 0
        return

    app = launch("HelloSearchBars", args=["integrated"])
    app.wait_log(r"^hsb toolbar integration true external false$")
    app.wait_log(r"^hsb placement preferred 1 effective 1$")
    t = app.wait_view(r"id=search-field")
    app.wait_still()
    app.screenshot("toolbar")
    f = screen_frames(t)
    compose, field, add, nav = f["compose"], f["search-bar"], f["add"], f["nav-bar"]
    assert compose[0] + compose[2] < field[0] and field[0] + field[2] < add[0] and abs(field[1] - compose[1]) < 1, \
        f"the field takes the placement item's slot among the toolbar items: {compose} {field} {add}"
    assert field[1] > 700 and field[3] == 44, f"the field is in the bottom toolbar: {field}"
    assert nav[1] > 0 and nav[3] < 60, f"no stacked search band under the title: {nav}"

    app.tap_id("search-field")
    app.wait_log(r"isim: search controller active")
    app.wait_log(r"isim: keyboard shown")
    app.send("type ap")
    app.wait_log(r'^hsb search "ap" 3 results active true$')
    app.wait_still()
    app.screenshot("active")
    f = screen_frames(app.view_dump())
    bottom = f["search-bottom"]
    assert bottom[1] < 600, f"the active field rides above the keyboard: {bottom}"
    app.tap_id("search-cancel")
    app.wait_log(r"isim: search controller inactive")
    app.wait_still()
    f = screen_frames(app.view_dump())
    assert abs(f["search-bar"][1] - field[1]) < 1, f"back in the toolbar after Cancel: {f['search-bar']}"
    assert app.quit() == 0

    app = launch("HelloSearchBars", args=["button"])
    app.wait_log(r"^hsb placement preferred 3 effective 3$")
    f = screen_frames(app.wait_view(r"id=search-button"))
    assert f["search-button"][1] > 700 and "search-bar" not in f, f"integratedButton: a search button in the toolbar: {f.get('search-button')}"
    app.tap_id("search-button")
    app.wait_log(r"isim: search controller active")
    app.send("type ch")
    app.wait_log(r'^hsb search "ch" 2 results active true$')
    assert app.quit() == 0


@pytest.mark.parametrize("device, keyboard", [("iphonese", "0"), ("iphone15", "1")])
def test_last_row_above_active_search(launch, device, keyboard):
    """The last row clears the field both at the bottom and above the software keyboard."""
    app = launch("HelloSearchBars", args=["integrated"], device=device, os_version="26",
                 env={"ISIM_SOFTWARE_KEYBOARD": keyboard})
    app.wait_tap_id("search-field")
    app.wait_view(r"id=search-bottom")
    if keyboard == "1":
        app.wait_log(r"isim: keyboard shown")
    field = screen_frames(app.wait_still())["search-field"]
    app.drag(180, int(field[1]) - 30, 180, 150)
    f = screen_frames(app.wait_still())
    last, field = f["fruit-Strawberry"], f["search-field"]
    assert last[1] + last[3] == pytest.approx(field[1], abs=1), f"the last result scrolls to the field: {last} {field}"
    assert app.quit() == 0


@pytest.mark.os_matrix
def test_search_in_bar_row_ipad(launch, ios):
    glass = major(ios) >= 26
    app = launch("HelloSearchBars", device="ipadpro11", os_version=ipad_os(ios), args=["integrated" if glass else "inline"])
    app.wait_log(r"^hsb placement preferred 1 effective 1$")
    f = screen_frames(app.wait_view(r"id=search-field"))
    nav, bar = f["nav-bar"], f["search-bar"]
    W = nav[2]
    assert abs(bar[0] + bar[2] - (W - 20)) < 1 and bar[1] + bar[3] <= nav[1] + nav[3], \
        f"the field at the trailing end of the bar row: {bar} {nav}"
    app.tap_id("search-field")
    app.wait_log(r"isim: search controller active")
    app.send("type pe")
    app.wait_log(r'^hsb search "pe" 3 results active true$')
    assert abs(screen_frames(app.view_dump())["search-bar"][1] - bar[1]) < 1, "the active field stays in the bar row"
    assert app.quit() == 0
    if not glass:
        return
    app = launch("HelloSearchBars", device="ipadpro11", os_version=ipad_os(ios), args=["centered"])
    app.wait_log(r"^hsb placement preferred 4 effective 4$")
    f = screen_frames(app.wait_view(r"id=search-field"))
    bar = f["search-bar"]
    assert abs(bar[0] + bar[2] / 2 - W / 2) < 2, f"integratedCentered: the field in the middle of the bar row: {bar}"
    assert app.quit() == 0


@pytest.mark.os_matrix
def test_stacked_field_collapses(launch, ios):
    """Scrolling takes the height of a field below the title, which stays where it is; a drag never leaves half of it."""
    app = launch("HelloSearchBars", device="iphonese", args=["stacked"])
    app.wait_view(r"id=search-field")
    f = screen_frames(app.wait_still())
    nav, field = f["nav-bar"], f["search-field"]
    band = nav[1] + nav[3] - 52
    assert band <= field[1] <= band + 2 and field[3] == 36, f"in the 52 points at the end of the bar: {field} {nav}"

    # Each wheel step is one pan with an exact translation and no release velocity.
    # Read the layout at release even when the snap finishes before the next dump.
    for step, offset in enumerate((18, 40), start=1):
        app.send(f"scroll 200 500 0 -{offset} 0 wheel")
        release = app.wait_log(r"^hsb release nav ([\d.]+) field ([\d.]+) ([\d.]+)$", count=step)
        height, y, h = map(float, release.groups())
        assert height == nav[3] - offset
        # Only padding remains after the first 36 points have scrolled away.
        assert (y, h) == pytest.approx((field[1], max(0, field[3] - offset)), abs=0.01)
        settled = screen_frames(app.wait_still())
        if offset < 26:
            assert settled["nav-bar"] == nav and settled["search-field"] == field, settled
        else:
            assert settled["nav-bar"][3] == nav[3] - 52, settled
    assert app.quit() == 0


@pytest.mark.parametrize("rtl", [False, True])
def test_right_to_left(launch, rtl):
    """In a right-to-left app Cancel is on the left of the field, and the magnifier, the text and the clear button swap sides."""
    dark = lambda c: max(c[:3]) < 190                                    # noqa: E731
    app = launch("HelloSearchBars", args=["stacked"] + (["-AppleTextDirection", "YES"] if rtl else []),
                 os_version="26", device="iphone17")
    app.wait_view(r"id=search-field")
    app.tap_id("search-field")
    app.wait_log(r"isim: search controller active")
    app.wait_log(r"isim: keyboard shown")
    f = screen_frames(app.wait_still())
    field, cancel = f["search-field"], f["search-cancel"]
    assert (cancel[0] < field[0]) == rtl, f"Cancel is on the trailing side: {field} {cancel}"
    x, y, w, h = field
    shot = app.wait_shot_still()
    sides = [count_px(shot, (a, y + 8, 40, h - 16), dark) for a in (x, x + w - 40)]          # the magnifier
    leading, trailing = (sides[1], sides[0]) if rtl else (sides[0], sides[1])
    assert leading > 20 > trailing, f"the magnifier is at the leading end (rtl={rtl}): {sides}"
    app.type("ap")
    app.wait_log(r'^hsb search "ap" 3 results active true$')
    clears = app.count(r'^hsb search "" ')
    app.tap(x + 24 if rtl else x + w - 24, y + h / 2)                                         # the clear button
    app.wait_log(r'^hsb search "" ', count=clears + 1)
    app.wait_view(r'id=search-field text="" \(editing\)')
    assert app.quit() == 0
