"""UIKit presentation (HelloTransitions): full screen / over full screen / flip presentations and their appearance
callbacks, a sheet with custom + medium + large detents (grabber, animateChanges, drag between detents, swipe to
dismiss), a popover (delegate .none) and an adapted one, a custom transition with a custom UIPresentationController and
an interactive (cancelled, then finished) dismissal, UIPageViewController, a collapsed UISplitViewController, alert text
fields, the share sheet (Copy to UIPasteboard, custom UIActivity) and UIContentUnavailableConfiguration; on iPad
(regular width) sheets are centered cards, popovers stay popovers and the split view shows columns.
Port of tests/ui/transitions.sh."""
import plistlib
import re
import shutil

import pytest

from isimtest import APPS, ios_major, screen_frames, visible, visible_ids

pytestmark = pytest.mark.os_matrix


def skip17(ios):
    if ios[0] == "17":
        pytest.skip("not part of the iOS 17 matrix")


def test_iphone(launch, ios, device_data):
    skip17(ios)
    app = launch("HelloTransitions")
    app.wait_log(r"^menu appeared")
    app.wait_tap_id("demo-full")
    app.wait_log(r"Full appeared, presenting true")
    app.wait_tap_id("close-Full")
    app.wait_log(r"dismissed Full")
    assert "menu will disappear" in app.between(r"^menu appeared", r"dismissed Full") and \
        "menu appeared" in app.between(r"Full disappeared", r"dismissed Full"), \
        "full screen: the presenter disappears and comes back"
    app.wait_tap_id("demo-dissolve")
    app.wait_log(r"Dissolve appeared")
    app.wait_tap_id("close-Dissolve")
    app.wait_log(r"dismissed Dissolve")
    assert "menu will disappear" not in app.between(r"dismissed Full", r"dismissed Dissolve"), \
        "over full screen + cross dissolve keeps the presenter"
    app.wait_tap_id("demo-flip")
    app.wait_log(r"Flip appeared, presenting true")
    app.wait_tap_id("close-Flip")
    app.wait_log(r"dismissed Flip")                                      # flip horizontal presents and dismisses

    app.wait_tap_id("demo-sheet")
    glass = ios_major(ios) >= 26
    frames = screen_frames(app.wait_view(r"id=isim-sheet-grabber\b"))
    if glass:
        # The floating sheet scales its full-width layout. The tree gives the frame before scaling.
        assert frames["sheet-content"] == pytest.approx((0, 405.35, 402, 470), abs=0.1)
        assert frames["isim-sheet-grabber"] == pytest.approx((172.19, 420.33, 57.61, 4), abs=0.1)
    else:
        assert frames["sheet-content"] == (0, 437, 402, 437)
        assert frames["isim-sheet-grabber"] == (183, 442, 36, 5)
    app.sleep(0.8)                                                       # the sheet has slid up (no event marks it)
    app.wait_tap_id("sheet-expand")
    app.wait_log(r"expanded to com\.apple\.UIKit\.large")
    large = "62; 402 x 812" if glass else "72; 402 x 802"
    app.wait_view(rf"UIView \(0 {large}\) id=sheet-content")        # animateChanges selects the large detent
    app.sleep(0.5)
    app.drag(200, 80, 200, 440, 1.2)
    app.wait_log(r"sheet detent com\.apple\.UIKit\.medium")              # dragging moves between detents
    app.sleep(0.5)
    app.drag(200, 470, 200, 870, 0.2)
    app.wait_log(r"swiped away SheetContentViewController")              # swipe down dismisses the sheet

    app.wait_tap_id("demo-popover")
    app.wait_log(r"isim: popover shown, arrow up")
    app.wait_log(r"Pop appeared")
    app.wait_view(r"__IsimPopoverView \([0-9.]+ 2[0-9][0-9]; 260 x 213\) id=isim-popover")   # anchored with an arrow
    app.tap(200, 800)
    app.wait_log(r"popover dismissed by tapping outside")
    app.wait_tap_id("demo-popsheet")
    app.wait_log(r"popover adapted to a sheet")
    app.wait_tap_id("close-Adapted")
    app.wait_log(r"dismissed Adapted")                                   # the popover adapts to a sheet on iPhone

    app.wait_tap_id("demo-custom")
    app.wait_log(r"custom presented, frame 437 437")
    app.wait_view(r"id=custom-dimming\b")                                # custom presentation controller + animator
    app.sleep(0.3)
    app.drag(200, 500, 200, 560, 0.5)
    app.wait_log(r"custom dismissal cancelled")
    app.sleep(0.5)
    app.drag(200, 500, 200, 800, 0.6)
    app.wait_log(r"custom dismissal finished")
    app.wait_log(r"custom dismissed")                                    # interactive dismissal: cancel, then finish

    app.wait_tap_id("demo-pages")
    app.wait_view(visible("pages-last"))
    app.sleep(0.5)                                                       # the push has ended
    app.drag(300, 600, 60, 600, 0.4)
    app.wait_log(r"will turn to Page 2")
    app.wait_log(r"page turn completed true, now Page 2")                # UIPageViewController swipe
    app.wait_tap_id("pages-last")
    app.wait_log(r"jumped to Page 3")                                    # setViewControllers animated
    app.wait_tap_id("nav-back")

    app.wait_tap_id("demo-split")
    app.wait_log(r"split collapsed true, stack 1")
    app.wait_log(r"split view controller found true")                    # UISplitViewController collapses on iPhone
    app.wait_tap_id("item-2")
    app.wait_log(r"isim: split view shows detail Detail 2")
    app.wait_view(r"id=label-Detail 2")                                  # showDetailViewController pushes the detail
    app.wait_tap_id("nav-back")
    app.wait_tap_id("split-done")
    app.wait_log(r"split closed")

    app.wait_tap_id("demo-alert")
    app.wait_tap_id("alert-OK")                                             # disabled until something is typed
    app.sleep(0.3)
    app.type("Kevin")
    app.sleep(0.3)
    app.tap_id("alert-OK")
    app.wait_log(r"hello Kevin")                                         # alert text field (OK enabled by typing)

    app.wait_tap_id("demo-share")
    app.wait_tap_id("share-Copy")
    app.wait_log(r'share finished: com\.apple\.UIKit\.activity\.CopyToPasteboard completed true, pasteboard '
                 r'\["Hello isim"\] https://example\.com/isim changeCount>0 true')   # Copy fills UIPasteboard
    assert "Hello isim" in (device_data / "pasteboard.txt").read_text(), "the pasteboard is shared through device data"
    app.wait_view(visible("share-Copy"), gone=True)
    app.wait_tap_id("demo-share")
    app.wait_tap_id("share-Shout")
    app.wait_log(r"SHOUT: HELLO ISIM")
    app.wait_log(r"share finished: dev\.isim\.shout completed true")     # custom UIActivity

    app.wait_view(visible("share-Shout"), gone=True)
    app.wait_tap_id("demo-unavailable")
    app.wait_log(r"inbox is empty")
    app.wait_view(r"id=content-unavailable text=No Mail \| New messages appear here\.")   # content unavailable
    app.wait_tap_id("unavailable-Load")
    app.wait_log(r"isim: content unavailable: Loading")
    app.wait_log(r"inbox shows 2 items")
    app.wait_view(r"id=inbox-label text=Welcome, Hello")                 # loading configuration, then content
    assert app.count(r"hello") == 1, "alert: one greeting"
    assert app.quit() == 0


def test_sheet_rotation(launch, ios, tmp_path):
    skip17(ios)
    # Allow rotation in a scratch copy of the portrait-only sample.
    source = APPS / "HelloTransitions.app"
    if not source.is_dir():
        pytest.skip("HelloTransitions.app is not built")
    bundle = shutil.copytree(source, tmp_path / source.name)
    plist = bundle / "Info.plist"
    info = plistlib.loads(plist.read_bytes())
    info["UISupportedInterfaceOrientations"] = ["UIInterfaceOrientationPortrait", "UIInterfaceOrientationLandscapeRight"]
    plist.write_bytes(plistlib.dumps(info))
    app = launch(bundle, animations=False)
    app.wait_tap_id("demo-sheet")
    portrait = screen_frames(app.wait_view(visible("isim-sheet-grabber")))
    width, height = portrait["isim-presentation"][2:]

    def rotate(orientation, expected_width):
        app.send(f"rotate {orientation}")
        tree = app.wait_view(lambda d: screen_frames(d)["sheet-content"][2] == expected_width,
                             what=f"the sheet spanning the {orientation} window")
        assert {"isim-sheet-grabber", "sheet-expand"} <= visible_ids(tree)
        return screen_frames(tree)

    landscape = rotate("landscapeleft", height)
    assert 0 < landscape["isim-sheet-grabber"][1] < width
    _, y, _, h = landscape["sheet-expand"]
    assert 0 < y < y + h <= width, "the Expand button stays on screen"
    restored = rotate("portrait", width)
    assert restored["sheet-content"] == pytest.approx(portrait["sheet-content"])
    assert restored["isim-sheet-grabber"] == pytest.approx(portrait["isim-sheet-grabber"])


def test_ipad(launch, ios):
    skip17(ios)
    app = launch("HelloTransitions", device="ipad")
    app.wait_tap_id("demo-sheet")
    app.wait_view(r"UIView \(58 48; 704 x 1084\) id=sheet-content")      # the page sheet is a centered card
    app.sleep(0.4)
    app.drag(400, 70, 400, 700, 0.3)
    app.wait_log(r"swiped away SheetContentViewController")              # swipe down dismisses the card
    app.wait_tap_id("demo-popsheet")
    app.wait_log(r"isim: popover shown, arrow up")
    app.sleep(0.4)
    app.tap(700, 1100)
    app.wait_log(r"Adapted disappeared")                                 # the popover is not adapted
    app.wait_tap_id("demo-split")
    app.wait_log(r"split collapsed false, stack 1")
    app.wait_tap_id("item-3")
    app.wait_log(r"Detail 3 appeared")
    assert re.search(r"UINavigationController|id=label-Detail 3", app.log + app.view_dump()), \
        "split view shows columns side by side"
    assert "adapted to a sheet" not in app.log
    assert app.quit() == 0
