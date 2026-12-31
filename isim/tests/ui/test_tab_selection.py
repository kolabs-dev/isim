"""The floating tab bar keeps the original press through the lift and commits only on release."""
from isimtest import parse_views, screen_frames, visible


def test_uikit_two_tabs(launch):
    app = launch("HelloNavigation", device="iphone15", os_version="27.3.1")
    frames = screen_frames(app.wait_view(r"id=tab-Inbox\b"))
    a, b = frames["tab-Library"], frames["tab-Inbox"]
    assert a[2:] == b[2:] == (86, 54), (a, b)
    assert abs(a[0] + a[2] - b[0]) < .01 and abs(b[0] - 196.5) < .2
    assert abs(b[0] * 3 - round(b[0] * 3)) < .01, "centre the compact bar on pixels"
    app.tap_id("tab-Inbox")
    app.wait_log(r"inbox appeared")
    assert app.quit() == 0


def test_swiftui_form_accessibility(launch):
    app = launch("HelloForms", device="iphone15", os_version="27.3.1")
    app.wait_view(r"id=notif text=on")
    nav = app.wait_for(type="navigationBar", id="Settings")
    assert (nav.x, nav.y, nav.w, nav.h) == (0, 59, 393, 106)
    tabs = app.wait_for(type="tabBar", id="isim-tabbar")
    assert (tabs.x, tabs.y, tabs.w, tabs.h) == (0, 769, 393, 83)
    # The cell is a container. XCUITest, VoiceOver and tapid must reach the same switch.
    switch = app.wait_for(id="notif")
    assert switch.type == "switch" and switch.label == "Notifications" and switch.value == "1"
    assert "h" in switch.flags
    app.send("voiceover on").send("voiceover focus notif")
    app.wait_log(r'VoiceOver: "Notifications, Switch button, On"')
    app.send("voiceover off")
    app.wait_log("VoiceOver off")
    app.tap_id("notif")
    app.wait_view(r"id=notif text=off")
    assert app.wait_for(id="notif").value == "0"
    assert app.quit() == 0


def test_swiftui_three_tabs(launch):
    app = launch("HelloLists", device="iphone15", os_version="27.3.1")
    frames = screen_frames(app.wait_view(r"id=tab-More\b"))
    # iPhone 15: the glass is 274 pt across, with the outer buttons inset by 8 pt.
    for name, centre in [("Fruits", 110.5), ("Split", 196.5), ("More", 282.5)]:
        x, y, w, h = frames["tab-" + name]
        assert abs(x + w / 2 - centre) < 0.5 and abs(w - 86) < 0.5, (name, x, w)
    app.tap(282.5, y + h / 2)
    app.wait_view(visible("open-sheet"))
    assert app.quit() == 0


def test_swiftui_tab_lift(launch):
    app = launch("HelloForms", device="iphone15", os_version="26", env={"ISIM_DUMP_ACCESSIBILITY": "1"})
    frames = screen_frames(app.wait_view(r"id=tab-Pages\b"))
    x, y, w, h = frames["tab-Pages"]
    mid = y + h / 2
    # One point inside Settings. The lift expands the bar and moves the boundary past the finger.
    app.send(f"drag {x - 1} {mid} {x + w / 2} {mid} 0.3 0 0.4")
    app.wait_log(r"^tab pages$")
    tree = app.wait_view('id=tab-Pages ax="Pages, Selected, Button"')
    assert 'id=tab-Settings ax="Settings, Button"' in tree

    app.send("voiceover on").send("voiceover focus tab-Inbox")
    app.wait_log(r'VoiceOver: "Inbox, 3, Button"')
    app.send("voiceover activate")
    app.wait_log(r"^tab inbox$")
    app.wait_view('id=tab-Inbox ax="Inbox, 3, Selected, Button"')
    assert app.quit() == 0


def test_uikit_tab_slide(launch):
    app = launch("HelloUITabs", device="iphone15", os_version="26", env={"ISIM_DUMP_ACCESSIBILITY": "1"})
    frames = screen_frames(app.wait_view(r"id=tab-Library\b"))
    x, y, w, h = frames["tab-Home"]
    start, mid = x + w / 2, y + h / 2
    edge = frames["tab-Library"][0]
    app.drag(start, mid, edge + 2, mid - h, 0.3)                    # off the bar cancels
    assert 'id=tab-Home ax="Home, Selected, Button"' in app.view_dump()
    assert app.count("refused inbox") == 0
    app.drag(start, mid, edge - 2, mid, 0.08)                      # fast, just inside Inbox
    app.wait_log(r"refused inbox")
    app.wait_view('id=tab-Home ax="Home, Selected, Button"')
    app.drag(start, mid, edge + 2, mid, 0.3, hold=0.2)            # just inside Library
    app.wait_log(r"selected library \(previous home, parent nil\)")
    app.wait_view('id=tab-Library ax="Library, Selected, Button"')
    assert app.count("refused inbox") == 1
    assert app.count(r"selected library ") == 1
    assert app.quit() == 0


def test_page_swipe_direction(launch):
    app = launch("HelloForms", device="iphone15", os_version="26")
    app.wait_tap_id("tab-Pages")
    app.wait_log(r"^tab pages$")

    def page_frames(tree):
        return [v.x for v in parse_views(tree) if v.cls.endswith("_PassthroughView")]

    original = page_frames(app.wait_still())
    app.drag(300, 600, 130, 230, 0.4, hold=0.2)                  # vertical, even with > 1/4 width drift
    app.drag(100, 400, 300, 400, 0.3)                            # before the first page
    assert original and page_frames(app.wait_still()) == original, "a cancelled drag restores adjacent pages too"
    assert not app.has(r"^page [0-9]+$")
    app.drag(300, 400, 100, 400, 0.3, hold=0.2)                  # slow release after a horizontal drag
    app.wait_log(r"^page 1$")
    assert app.quit() == 0


def test_rtl_page_release(launch):
    app = launch("HelloForms", device="iphonese", os_version="26", args=["-AppleTextDirection", "YES"],
                 env={"ISIM_REDUCE_MOTION": "1"})
    app.wait_view(visible("tab-Pages"))
    pages = next(e for e in app.snapshot() if e.id == "tab-Pages")
    assert "h" in pages.flags
    pages.tap()
    app.wait_log(r"^tab pages$")

    def positions():
        return [(v.x, v.w) for v in parse_views(app.wait_still()) if v.cls.endswith("_PassthroughView")]

    original = positions()
    assert any(w > 0 and x == -w for x, w in original), "the second page starts to the left in RTL"
    app.drag(300, 300, 80, 300, 0.4, hold=0.2)                  # before the first page
    assert positions() == original and not app.has(r"^page [0-9]+$")
    app.drag(80, 300, 300, 300, 0.4, hold=0.2)                  # advance rightward
    app.wait_log(r"^page 1$")
    app.wait_until(lambda: any(e.type == "pageIndicator" and e.value == "page 2 of 3" for e in app.snapshot()),
                   what="the accessible page number follows the RTL swipe")
    assert app.quit() == 0


def test_page_swipe_rejected_by_binding(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "fixed-page"], device="iphone15", os_version="26")
    app.wait_view(r"UIPageControl")

    def positions():
        return [v.x for v in parse_views(app.wait_still()) if v.cls.endswith("_PassthroughView")]

    original = positions()
    assert len(original) >= 2
    app.drag(300, 400, 100, 400, 0.3, hold=0.2)
    app.wait_log(r"^rejected page 1$")
    assert positions() == original, "a read-only selection restores both pages after a valid swipe"
    assert app.quit() == 0


def test_swiftui_disabled_tabs(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "tab-disabled"], device="iphone15", os_version="26",
                 env={"ISIM_DUMP_ACCESSIBILITY": "1"})
    frames = screen_frames(app.wait_view('id=tab-Two ax="Two, Button, Dimmed"'))
    x, y, w, h = frames["tab-One"]
    right, _, width, _ = frames["tab-Two"]
    # Two short titles share a centred compact capsule, as with three.
    assert abs(w - 86) < 0.5 and abs(width - w) < 0.5
    assert abs(right - (x + w)) < 0.5 and abs(right - 196.5) < 0.5
    mid, end = y + h / 2, right + width / 2
    app.tap(end, mid)
    app.drag(x + w / 2, mid, end, mid, 0.3)
    assert 'id=tab-One ax="One, Selected, Button, Dimmed"' in app.wait_still()
    assert app.quit() == 0


def test_swiftui_disabled_sidebar(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "tab-sidebar"], device="ipadpro11", os_version="26",
                 env={"ISIM_DUMP_ACCESSIBILITY": "1"})
    app.wait_tap_id("isim-tab-sidebar-toggle")
    app.wait_view(r"id=sidebar-Two\b")
    app.tap_id("disable-tabs")
    selected = 'id=tab-One ax="One, Selected, Button, Dimmed"'
    app.wait_view(selected)
    app.tap_id("sidebar-Two")
    assert selected in app.wait_still()
    assert app.quit() == 0
