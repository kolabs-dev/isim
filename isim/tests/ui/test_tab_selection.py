"""The floating tab bar keeps the original press through the lift and commits only on release."""
from isimtest import parse_views, screen_frames, visible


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
