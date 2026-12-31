"""SwiftUI list rows and scroll views (HelloSwiftUIScrolling): deleteDisabled / moveDisabled rows in edit mode,
selectionDisabled in List(selection:), ScrollPosition (id, edge, y; reported after a user scroll), onScrollPhaseChange,
scrollIndicatorsFlash(trigger:), defaultScrollAnchor (initial offset, size changes, alignment), scrollClipDisabled,
and searchable with tokens (suggested tokens, searchCompletion with a token, Delete removes the last token) and
searchFocused."""
import re

import pytest
from isimtest import parse_views, screen_frames, visible


def test_row_flags(launch):
    app = launch("HelloSwiftUIScrolling")
    app.wait_view(r"text=Edit$")
    app.tap_text("Edit")
    tree = app.wait_view(visible("row-move-0"))
    assert "id=row-delete-2" not in tree and "id=row-move-2" not in tree, "Locked: no delete or move control"
    assert "id=row-delete-3" in tree and "id=row-move-3" in tree
    app.send("swipeid row-move-3 0 -150 0.8")
    app.wait_log(r"^order Cherry,Apple,Banana,Locked")                  # move indices still count the locked row


@pytest.mark.os_matrix
def test_selection_disabled(launch):
    app = launch("HelloSwiftUIScrolling", env={"PAGE": "select"})
    tree = app.wait_view(visible("pick-Red"))
    _, _, width, _ = screen_frames(tree)["pick-Red"]
    dividers = [v.w for v in parse_views(tree) if v.cls == "UIView" and not v.hidden and 0 < v.h <= 1]
    assert dividers[0] == pytest.approx(width - 8, abs=0.5), "four points inside each end of Red"
    app.wait_tap_id("pick-Red")
    app.wait_log(r"^picked Red")
    app.wait_tap_id("pick-Green")                                       # selectionDisabled: tapping does nothing
    app.wait_tap_id("pick-Blue")
    app.wait_log(r"^picked Blue")
    assert "picked Green" not in app.log


@pytest.mark.os_matrix
def test_bookmark_during_flick(launch):
    app = launch("HelloSwiftUIScrolling", env={"PAGE": "reader"})
    x, y, width, height = screen_frames(app.wait_view(visible("page-strip")))["page-strip"]
    assert y > 0, "ignoring the keyboard must preserve the top safe area"
    # At rest, the button centres the red bookmark. Horizontal offsets aren't in the view dump.
    app.tap_text("Go to bookmark")
    img = app.wait_shot_still()
    row = int(y + 16)
    red = [x for x in range(img.width) if img.getpixel((x, row))[0] > 200]
    assert len(red) == 100 and abs(red[0] + 50 - img.width / 2) <= 1, red

    # During deceleration the strip keeps moving past page 7. The distance depends on the flick.
    app.drag(x + width - 60, y + height / 2, x + 80, y + height / 2).tap_text("Go to bookmark")
    app.wait_log(r"^jump to page 7$", count=2)
    app.wait_shot(lambda im: im.getpixel((im.width // 2, row))[2] > 200, "blue page past the bookmark")
    app.tap_text("Remove bookmark")
    app.wait_view(r"text=Bookmarked on page 7")
    app.tap_text("Remove page 7")
    app.wait_view(r"text=Go to bookmark", gone=True)


def test_scroll_position_and_phases(launch):
    app = launch("HelloSwiftUIScrolling", env={"PAGE": "scroll"})
    app.wait_view(r"id=scroller")
    app.wait_tap_id("to-20")
    app.wait_log(r"^offset 1000$")                                      # scrollTo(id:): row 20 (50 pt rows) at the top
    app.send("swipeid scroller 0 -200 0.3")
    app.wait_log(r"^phase decelerating -> idle")
    log = app.log
    assert re.search(r"phase idle -> interacting\n(.*\n)*phase interacting -> decelerating velocity\n(.*\n)*phase decelerating -> idle", log), log
    app.wait_log(r"^position id 2\d edge none user true")               # the user scroll is reported with the top row
    app.wait_tap_id("to-top")
    app.wait_log(r"^position id none edge top user false")
    app.wait_log(r"^offset 0$")
    app.wait_tap_id("to-bottom")
    app.wait_log(r"^offset \d{4}$")
    app.wait_tap_id("to-y")
    app.wait_log(r"^offset 300$")
    app.wait_tap_id("flash")
    app.wait_log(r"flashed scroll indicators")                          # scrollIndicatorsFlash(trigger:)


def test_default_anchor_and_clipping(launch):
    app = launch("HelloSwiftUIScrolling", env={"PAGE": "anchor"})
    tree = app.wait_view(r"id=centred")
    app.wait_log(r"^from bottom 0$")                                    # defaultScrollAnchor(.bottom): starts at the end
    assert re.search(r"_SUIScrollView \(0 0; 402 x 200\) text=offset 600,", tree), tree
    app.wait_tap_id("add")
    app.wait_log(r"^from bottom 0$", count=2)                           # ... and stays there as content grows
    # .defaultScrollAnchor(.bottom, for: .initialOffset) only (issue #921): it starts at the bottom, but three new
    # rows (60 pt) leave the offset where it was, as on iOS
    app.wait_log(r"^initial-only from bottom 0$")
    app.wait_tap_id("grow")
    app.wait_log(r"^initial-only from bottom 60$")
    f = screen_frames(tree)
    sx, sy, sw, sh = f["small"]
    cx, cy, cw, ch = f["centred"]
    assert abs((cx + cw / 2) - (sx + sw / 2)) < 1 and abs((cy + ch / 2) - (sy + sh / 2)) < 1, (f["small"], f["centred"])
    # scrollClipDisabled: the content offset 40 pt up draws above the scroll view (which starts 50 pt into the frame)
    ux, uy, _, _ = f["unclipped"]
    app.wait_shot(lambda img: img.getpixel((int(ux + 30), int(uy + 30)))[:3] == (255, 149, 0))


def test_search_tokens_and_focus(launch):
    app = launch("HelloSwiftUIScrolling", env={"PAGE": "search"})
    app.wait_tap_id("search-field")
    app.wait_log(r"^search focused true")                               # searchFocused: the field's focus
    app.wait_tap_id("search-token-suggestion-0")                        # suggested tokens while the text is empty
    app.wait_log(r"^tokens Red$")
    app.send("type gr")
    app.wait_tap_id("complete-Green")                                   # searchCompletion(_ token:)
    app.wait_log(r"^tokens Red,Green$")
    app.wait_log(r"^text ''$")
    app.send("key backspace")                                           # Delete at the start removes the last token
    app.wait_log(r"^tokens Red$", count=2)
    app.wait_tap_id("toggle-focus")                                     # the binding moves the keyboard away ...
    app.wait_log(r"^search focused false")
    app.wait_view(r'id=search-field text="" placeholder')
    app.wait_tap_id("toggle-focus")                                     # ... and back
    app.wait_log(r"^search focused true", count=2)
    app.wait_view(r'id=search-field text="" \(editing\)')
