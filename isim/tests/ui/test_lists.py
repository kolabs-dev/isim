"""SwiftUI lists and navigation (HelloLists): leading/trailing swipe actions, swipe to delete, contextMenu, row badge,
EditButton + delete buttons + reordering (onDelete / onMove), .searchable (+ Cancel), .refreshable (pull to refresh),
navigationDestination(isPresented:) with \\.isPresented and dismiss, NavigationSplitView with List(selection:) on
iPhone, sheet detents (medium -> large by dragging, drag down to dismiss), toolbar(.hidden) for the navigation bar and
the tab bar. Port of tests/ui/lists.sh."""
import re

import pytest
from isimtest import ios_major, screen_frames, visible


def after(text, pattern, n):
    lines = text.splitlines()
    for i, line in enumerate(lines):
        if re.search(pattern, line):
            return "\n".join(lines[i:i + n + 1])
    return ""


def test_rows(launch):
    app = launch("HelloLists")
    first = app.wait_view(r"id=fruit-Apple\b")
    assert re.search(r"UILabel \(3[0-9.]+ 11\.5; [0-9.]+ x 21\) text=3$", first, re.M), "row badge"
    app.send("swipeid fruit-Apple 120 0 0.4")
    app.wait_view(r"text=Pin$")
    app.tap_text("Pin")
    app.wait_log(r"^pin Apple")                                          # leading swipe action
    app.wait_view(visible("fruit-Date"))
    app.send("swipeid fruit-Date -150 0 0.4")
    app.wait_view(r"text=Delete$")
    app.tap_text("Delete")
    app.wait_log(r"^deleted Date")                                       # trailing swipe: Delete (onDelete)
    app.send("holdid fruit-Cherry 0.9")
    app.wait_tap_id("menu-Copy")
    app.wait_log(r"^copy Cherry")                                        # contextMenu on long press
    app.wait_view(visible("menu-Copy"), gone=True)
    app.wait_view(r"text=Edit$")
    app.tap_text("Edit")
    tree = app.wait_view(r"id=edit-state text=editing")
    assert "id=row-delete-0" in tree and "id=row-move-0" in tree, "EditButton: edit mode + controls"
    app.wait_tap_id("row-delete-1")
    app.wait_view(r"text=Delete$")
    app.tap_text("Delete")
    app.wait_log(r"^deleted Banana")                                     # edit mode delete button
    app.wait_view(visible("row-move-0"))
    app.send("swipeid row-move-0 0 50 0.8")
    app.wait_log(r"^order Cherry,Apple")                                 # onMove reorders with the handle
    app.tap_text("Done")
    app.wait_view(r"id=edit-state text=not editing")                     # Done leaves edit mode
    assert app.quit() == 0


def test_refresh_search_destinations(launch):
    app = launch("HelloLists")
    app.wait_view(visible("fruit-Apple"))
    app.drag(200, 450, 200, 750, 0.6)
    app.wait_log(r"^refreshed 1")
    app.wait_view(r"id=refresh-count text=refreshed 1")                  # refreshable: pull to refresh
    app.wait_tap_id("search-field")
    app.type("Ch")
    app.wait_log(r"^query Ch")
    searched = app.wait_view(r'text="Ch"')
    assert "id=fruit-Cherry" in searched and "id=fruit-Apple" not in searched, "searchable: typing filters"
    app.tap_id("search-cancel")
    app.wait_log(r"^query $")                                            # searchable: Cancel clears
    app.wait_view(r"text=Show detail$")
    app.tap_text("Show detail")
    tree = app.wait_view(r"id=detail text=Detail page")                  # navigationDestination(isPresented:)
    assert "id=presented text=presented" in tree, "\\.isPresented in the destination"
    app.wait_tap_id("close-detail")
    tree = app.wait_view(visible("close-detail"), gone=True)
    app.wait_until(lambda: (lambda t: "text=Show detail" in t and "id=detail text" not in t)(app.view_dump()),
                   what="dismiss pops the destination")
    app.tap_text("Open item")
    app.wait_view(r"id=item-page text=Item Kiwi")
    app.wait_log(r"^picked Kiwi")                                        # navigationDestination(item:)
    app.wait_tap_id("isim-nav-back")
    app.wait_log(r"^picked nil")                                         # back clears it
    assert app.quit() == 0


def test_split_view_on_iphone(launch):
    app = launch("HelloLists")
    app.wait_tap_id("tab-Split")
    app.wait_view(r"text=Lemon$")
    app.tap_text("Lemon")
    app.wait_log(r"^selection 2")
    app.wait_view(r"id=split-detail text=Selected Lemon")                # NavigationSplitView: select -> detail
    assert app.quit() == 0


@pytest.mark.os_matrix
def test_sheet_detents_and_hidden_bars(launch, ios):
    app = launch("HelloLists", animations=False)
    app.wait_tap_id("tab-More")
    app.wait_tap_id("open-sheet")
    glass = ios_major(ios) >= 26
    width, height, top = (393, 852, 59) if ios[1] == "iphone15" else (402, 874, 62)
    tree = app.wait_view(r"id=detent-name text=medium")
    # Model frames, before applying the same floating transform as UIKit's page sheet.
    medium = (0, 405.35, 402, 470) if glass else (0, height / 2, width, height / 2)
    assert screen_frames(tree)["sheet-card"] == pytest.approx(medium, abs=.1)
    grab = 447 if glass else medium[1] + 10
    app.drag(200, grab, 200, grab - 300, 0.6)
    tree = app.wait_view(r"id=detent-name text=large")                   # drag to .large updates the selection
    large = (0, 62, 402, 812) if glass else (0, top + 10, width, height - top - 10)
    assert screen_frames(tree)["sheet-card"] == large
    app.drag(200, large[1] + (20 if glass else 10), 200, 760, 0.6)
    app.wait_log(r"^sheet dismissed")                                    # drag down dismisses the sheet
    app.wait_view(r"text=Full screen page$")
    app.tap_text("Full screen page")
    app.wait_view(visible("barless"))
    # The navigation bar's frame starts below the status region, as in UIKit.
    hidden = f"_SUINavBar (0 {top}; {width} x {54 if glass else 44}) hidden"
    app.wait_until(lambda: (lambda t: t if re.search(r"_SUITabBar \(.*\) hidden id=isim-tabbar", t) and
                                   hidden in after(t, "id=barless", 30) else None)(app.view_dump()),
                          what="toolbar(.hidden) for the nav bar and the tab bar")
    assert app.quit() == 0
