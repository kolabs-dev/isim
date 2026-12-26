"""Where a UIKit navigation bar is: its frame starts below the status bar, its background reaches up behind it
(HelloScrollAndLists, HelloNavigation), a standalone bar paints its own frame only, a drag never leaves the large title
halfway, and touches on the status area never reach the content that scrolled under it."""
import pytest
from isimtest import near, rgb


def bar_of(app):
    return app.find(type="navigationBar")


def is_orange(c):
    return c[0] > 220 and 100 < c[1] < 180 and c[2] < 60


def is_purple(c):
    return c[2] > 150 and c[1] < 120


@pytest.mark.os_matrix
def test_background_behind_the_status_bar(launch, ios):
    app = launch("HelloScrollAndLists")
    app.wait_view(r"id=paging")
    app.wait_still()
    bar = app.wait_for(id="nav-bar")
    assert bar.x == 0 and bar.y >= 20 and 44 <= bar.h <= 54, f"the bar row alone, below the status bar: {bar}"
    shot = app.screenshot("orange")
    points = [(100, 4), (6, bar.y - 2), (6, bar.y + 2), (6, bar.y + bar.h - 4)]      # (x 6 at the top is the display's round corner)
    for x, y in points:
        assert is_orange(rgb(shot, x, y)), f"one background from the screen's top to the bar's bottom, {y}: {rgb(shot, x, y)}"
    assert not is_orange(rgb(shot, 6, bar.y + bar.h + 3)), "and nothing below"

    app.wait_tap_id("bars")
    app.wait_view(r"id=standalone")
    app.wait_still()
    shot = app.screenshot("purple")
    for x, y in points:
        assert is_purple(rgb(shot, x, y)), f"the pushed item's appearance, {y}: {rgb(shot, x, y)}"
    own = app.wait_for(id="standalone")
    assert (own.y, own.h) == (300, 44), f"a standalone bar keeps the frame it was given: {own}"
    page = rgb(shot, 6, 270)
    assert near(rgb(shot, 6, own.y - 3), page, 2) and near(rgb(shot, 6, own.y + own.h + 3), page, 2), "and paints nothing around it"
    assert app.quit() == 0


@pytest.mark.os_matrix
def test_collapse_and_touches(launch, ios):
    app = launch("HelloNavigation")
    app.wait_for(id="book-3")
    app.wait_still()
    full = app.wait_for(type="navigationBar")
    # The pan starts at the first sample beyond 10 pt. Allow for that threshold and
    # sample spacing so the two releases land either side of the 26 pt midpoint.
    app.drag(200, 600, 200, 577, 0.3, hold=0.3)
    app.wait_still()
    assert (bar := bar_of(app)) and bar.h == full.h, f"the large title is whole again: {bar} vs {full}"
    app.drag(200, 600, 200, 551, 0.3, hold=0.3)
    row = app.wait_until(lambda: b if (b := bar_of(app)) and b.h == full.h - 52 else None,
                         what="the large title collapses")
    assert full.y == row.y >= 20, f"only the bottom edge moves: {full} {row}"
    app.drag(200, 600, 200, 300, 0.4, hold=0.3)
    app.wait_still()
    app.tap(60, 10)                                                      # a row is under here now
    app.wait_until(lambda: (b := bar_of(app)) and b.h == full.h, what="a status bar tap scrolls to the top")
    assert not app.has(r"detail \d+ appears"), "the row under the status bar was not tapped"
    app.wait_for(id="book-3").tap()
    app.wait_log("detail 3 appears")
    assert app.quit() == 0
