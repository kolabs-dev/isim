"""SwiftUI controls and tabs (HelloForms): TabView tab bar + badge + page swipe, Toggle, Stepper, Slider (drag
inside a List), Picker menu / segmented / inline / navigationLink, toolbar Menu with a Picker, and @AppStorage values
surviving a relaunch. Port of tests/ui/forms.sh."""
import re

import pytest
from isimtest import ios_major, parse_views, screen_frames

VOLUME = r"text=Volume (8[0-9]|9[0-9])%"


@pytest.mark.os_matrix
def test_forms(launch, ios):
    if ios[0] == "17":
        pytest.skip("not run under iOS 17 (as in the shell suite)")
    app = launch("HelloForms")
    app.wait_view(r"text=Vanilla")
    app.screenshot("form")
    app.tap_text("Vanilla")
    app.wait_tap_id("menu-Chocolate")
    app.wait_log(r"flavor chocolate")                                  # Picker (menu) pops up and selects
    app.wait_view(r"id=isim-menu", gone=True)
    # Use the controls' frames because grouped row heights vary by OS version.
    frames = screen_frames(app.view_dump())
    x, y, w, h = frames["copies"]
    app.tap(x + w - 23, y + h / 2)
    app.wait_log(r"count 3")                                           # Stepper increments a bound value
    app.tap_id("notif")
    app.wait_log(r"notifications false")                               # Toggle bound to @AppStorage
    x, y, w, h = frames["size-picker"]
    app.tap(x + 5 * w / 6, y + h / 2)
    app.wait_log(r"size large")                                        # Picker (segmented)
    x, y, w, h = frames["volume-slider"]
    app.drag(x + w / 2, y + h / 2, x + w * 0.8, y + h / 2, 0.3)
    app.wait_view(VOLUME, what="Slider drags inside a List")
    if ios_major(ios) >= 26:  # taller rows put Miles behind the floating tabs
        app.drag(180, 550, 180, 400, 0.4)
        app.wait_still()
    app.tap_text("Miles")
    app.wait_log(r"unit mi")                                           # Picker (inline rows)
    app.tap_text("Theme")
    app.wait_view(r"text=Dark")
    app.wait_still()                                                   # the picker page is pushed
    app.tap_text("Dark")
    app.wait_log(r"theme Dark")                                        # Picker (navigationLink page)
    app.wait_still()
    app.tap_id("more")
    app.wait_view(r"id=menu-Small", what="toolbar Menu: button + picker section")
    app.tap_id("menu-Reset")
    app.wait_log(r"menu: reset")
    app.wait_log(r"count 0")
    app.tap_id("tab-Pages")
    app.wait_log(r"tab pages")
    app.wait_still()
    app.drag(350, 400, 50, 400, 0.25)
    app.wait_log(r"page 1")                                            # page TabView swipes
    app.screenshot("pages")
    app.tap_id("tab-Inbox")
    app.wait_log(r"tab inbox")
    app.wait_view(r"text=Inbox is empty")                              # TabView switches tabs, shows badge
    assert app.quit() == 0, "exits cleanly"

    app = launch("HelloForms")                                         # same device data
    app.wait_view(lambda d: "text=Chocolate" in d and re.search(VOLUME, d),
                  what="@AppStorage persists across launches")
    assert app.quit() == 0, "exits cleanly"


@pytest.mark.parametrize("version, device, scale", [("26", "iphone17", 3), ("27", "iphonese", 2)])
def test_glass_list_on_pixels(launch, version, device, scale):
    """Rows of a grouped list are whole pixels high and follow each other without gaps or overlaps, also in sections that
    start on half a pixel; a stepper is 93 points wide (94 before iOS 26)."""
    app = launch("HelloForms", os_version=version, device=device)
    tree = app.wait_view(r"text=Vanilla")
    assert app.quit() == 0
    views = parse_views(tree)
    rows = [v for v in views if v.cls.endswith("_SUIListRow")]
    assert len(rows) > 4
    for r in rows:
        assert abs(r.h * scale - round(r.h * scale)) < 0.01 and r.h >= 52, (r.y, r.h)
    for r, nxt in zip(rows, rows[1:]):
        assert nxt.y == 0 or abs(nxt.y - r.y - r.h) < 0.35, (r.y, r.h, nxt.y)      # (0: a new card)
    assert any(v.cls.endswith("_SUIStepper") and v.w == 93 for v in views)
