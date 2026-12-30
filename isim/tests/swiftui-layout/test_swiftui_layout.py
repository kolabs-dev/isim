"""SwiftUI's layout negotiation and touches (tests/swiftui-layout): layoutPriority reserves the lower priorities' minima; a frame
with a minimum and a maximum takes what it is offered, whatever its content; backgrounds, overlays and frames keep the size
of what is in them (a scaledToFill picture is not squashed), aligned, but cut text to its room; gestures, plain buttons and
an app's button styles take touches where there is content, not in its gaps."""
import re
from itertools import takewhile

import pytest
from isimtest import count_px, ios_major, parse_views, rgb, screen_frames


def relative(frames, ident, box):
    (x, y, w, h), (bx, by, _, _) = frames[ident], frames[f"box-{box}"]
    return tuple(round(v, 1) for v in (x - bx, y - by, w, h))


def about(got, want, tolerance=0.6):
    return all(w is None or abs(g - w) <= tolerance for g, w in zip(got, want))


@pytest.mark.os_matrix
def test_representable_measure_reentry(launch):
    """A query from updateUIView must not start a second update of the same view."""
    app = launch("SwiftUILayoutTest", args=["-page", "measure-reentry"])
    app.wait_log(r"^measure updates 1 width 37$")
    assert app.quit() == 0


@pytest.mark.parametrize("device", ["iphone15", "iphonese"])
def test_sheet_material_changes(launch, device):
    """Follow the current detent and background, even when only the background changes."""
    app = launch("SwiftUILayoutTest", args=["-page", "sheet-surface"], device=device, os_version="27", animations=False)
    app.wait_tap_id("open")
    app.wait_view("id=surface text=Material")
    small = screen_frames(app.wait_still())["sheet-card"]
    app.wait_tap_id("background")
    app.wait_view("id=surface text=Solid")
    assert screen_frames(app.wait_still())["sheet-card"] == small
    app.wait_tap_id("background")
    app.wait_view("id=surface text=Material")
    app.wait_tap_id("size")
    app.wait_view("id=surface text=Solid")
    assert screen_frames(app.wait_still())["sheet-card"][3] > small[3]
    app.wait_tap_id("size")
    app.wait_view("id=surface text=Material")
    assert screen_frames(app.wait_still())["sheet-card"] == small
    app.send("swipeid sheet-grabber 0 290 0.3")
    app.wait_view("id=sheet-card", gone=True)
    assert app.quit() == 0


def test_sheet_lip(launch):
    """The two black stripes are identical. Only the one near the side picks up the white page beside it."""
    app = launch("SwiftUILayoutTest", args=["-page", "sheet-surface"], device="iphone15", os_version="27", animations=False)
    app.wait_tap_id("open")
    app.wait_view("id=surface text=Material")
    y = round(screen_frames(app.wait_still())["sheet-grabber"][1]) + 55
    shot = app.wait_shot_still()
    edge, middle, white = (rgb(shot, x, y)[0] for x in (16, 80, 114))
    assert middle + 15 < edge < white - 15
    # An attached sheet fills the lower corners of the window.
    app.wait_tap_id("size")
    app.wait_view("id=surface text=Solid")
    bottom = round(screen_frames(app.wait_still())["isim-presentation"][3]) - 5
    assert min(rgb(app.wait_shot_still(), 2, bottom)) > 245
    assert app.quit() == 0


def test_sheet_reduced_transparency(launch):
    """An opaque fallback must not inherit the material or reveal the page behind it."""
    app = launch("SwiftUILayoutTest", args=["-page", "sheet-surface"], device="iphone15", os_version="27",
                 animations=False, env={"ISIM_REDUCE_TRANSPARENCY": "1"})
    app.wait_tap_id("open")
    app.wait_view("id=surface text=Solid")
    y = round(screen_frames(app.wait_still())["sheet-grabber"][1]) + 55
    assert min(rgb(app.wait_shot_still(), 80, y)) > 245
    assert app.quit() == 0


def test_sheet_disabled_scroll(launch):
    """A tap in a sheet with room to expand must leave a disabled scroll view disabled."""
    app = launch("SwiftUILayoutTest", args=["-page", "sheet-delegate"], device="iphone15", os_version="27", animations=False)
    app.wait_tap_id("open")
    app.wait_tap_id("scroll-locked")
    assert "id=scroll-locked" in app.wait_still()
    assert app.quit() == 0


def test_sheet_removed_modifiers(launch):
    """Changing the sheet body can remove its detents, background and dismissal lock."""
    app = launch("SwiftUILayoutTest", args=["-page", "sheet-delegate"], device="iphone15", os_version="27", animations=False)
    app.wait_tap_id("open")
    app.wait_tap_id("reset")
    app.wait_view("id=default-sheet")
    assert screen_frames(app.wait_still())["sheet-card"] == (0, 59, 393, 793)
    r, g, b = rgb(app.wait_shot_still(), 100, 180)
    assert max(r, g, b) - min(r, g, b) < 10
    app.tap(180, 30)
    app.wait_view("id=default-sheet", gone=True)
    assert app.quit() == 0


def test_sheet_replaced_delegate(launch):
    """The sheet keeps its SwiftUI background after UIKit changes the delegate and detent."""
    app = launch("SwiftUILayoutTest", args=["-page", "sheet-delegate"], device="iphone15", os_version="27", animations=False)
    app.wait_tap_id("open")
    app.wait_view("id=replace")
    before = screen_frames(app.wait_still())["sheet-card"]
    app.tap_id("replace")
    app.wait_view(lambda tree: screen_frames(tree).get("sheet-card", (0,) * 4)[3] > before[3],
                  what="the replacement delegate allows the sheet to grow")
    r, g, b = rgb(app.wait_shot_still(), 100, 180)
    assert r > 200 and max(g, b) < 100
    assert app.quit() == 0


def test_resized_symbol_touches(launch):
    """Transparent image bearings must not take the tap in the surrounding padding."""
    app = launch("SwiftUILayoutTest", args=["-page", "symbol-touch"], device="iphone15", os_version="27")
    app.wait_view("id=icon")
    x, y, w, h = screen_frames(app.wait_still())["icon"]
    app.tap(x - 10, y + h / 2)
    app.wait_log(r"^hit gap$")
    app.tap(x + w / 2, y + h / 2)
    app.wait_log(r"^hit icon$")
    assert app.quit() == 0


@pytest.mark.parametrize("device", ["iphone15", "iphonese"])
def test_represented_sizes(launch, device):
    """The containing frame can clip an intrinsic view, and priorities apply independently."""
    app = launch("SwiftUILayoutTest", args=["-page", "represented-sizes"], os_version="27", device=device)
    app.wait_view("id=photo-explicit")
    f = screen_frames(app.wait_still())
    shot = app.wait_shot_still()
    assert app.quit() == 0
    for name, w, h in (("natural", 120, 64), ("relaxed", 60, 64), ("hug", 160, 64), ("explicit", 40, 32)):
        frame = f["photo-" + name]
        assert about(frame, (None, None, w, h)), (name, frame)
    # Compression resistance applies to the alignment rect. Adding the bearings
    # back at placement must recover the original image on both axes.
    assert about(f["represented"][2:], f["intrinsic-symbol"][2:])
    # Only the centre of the unscaled image is visible inside the clipped box.
    x, y, w, h = f["photo-mask"]
    natural = f["photo-natural"]
    assert about(natural, (x - 30, y - 16, 120, 64)), (natural, f["photo-mask"])
    assert count_px(shot, (x + 9, y + 8, 42, 16), lambda c: c[1] > 245 and c[0] < 10) >= 40 * 16
    assert count_px(shot, (x - 10, y + 8, 8, 16), lambda c: c[0] > 245 and c[1] < 10) == 0


@pytest.mark.parametrize("device,scale", [("iphone15", 3), ("iphonese", 2)])
def test_hosted_row(launch, device, scale):
    """A represented view in a row occupies the same pixels as its SwiftUI neighbour."""
    app = launch("SwiftUILayoutTest", args=["-page", "hosted-row"], os_version="27", device=device,
                 env={"ISIM_SHOT_SCALE": str(scale)})
    app.wait_view("id=row-solid")
    frames = screen_frames(app.wait_still())
    shot = app.wait_shot_still()
    assert app.quit() == 0
    x, y, w, h = [round(v * scale) for v in frames["row-solid"]]
    def red_rows(center):
        return [j for j in range(y - 5, y + h + 5)
                if (lambda r, g, b: r > 220 and g < 100 and b < 100)(*shot.getpixel((center, j))[:3])]
    hosted = red_rows(x + w // 2)
    neighbour = red_rows(x + w // 2 - 50 * scale)
    assert hosted == neighbour and len(hosted) >= 60, (hosted, neighbour, frames["row-solid"])


@pytest.mark.parametrize("device,scale", [("iphone15", 3), ("iphonese", 2)])
def test_symbol_cards(launch, device, scale):
    """An odd-sized symbol and its painted background share the centred box."""
    app = launch("SwiftUILayoutTest", args=["-page", "symbol-cards"], os_version="27", device=device,
                 env={"ISIM_SHOT_SCALE": str(scale)})
    app.wait_view("id=line-9")
    frames = screen_frames(app.wait_still())
    shot = app.wait_shot_still()
    assert app.quit() == 0
    for row in range(10):
        left, top, width, height = [round(v * scale) for v in frames[f"card-{row}"]]
        for col, style in enumerate(("frame", "pad", "line")):
            x, y, w, h = [round(v * scale) for v in frames[f"{style}-{row}"]]
            if col == 0:
                assert (w, h) == (75, 75 + 2 * (row % 3))
            assert x == left + col * width + (width - w + 1) // 2, (style, row, x, w)
            assert y == top + (height - h + 1) // 2, (style, row, y, h)
            for j, inside in ((y - 1, False), (y, True), (y + h - 1, True), (y + h, False)):
                r, g, b = shot.getpixel((x + 1, j))[:3]
                assert (r > 220 and max(g, b) < 100) == inside, (style, row, j, r, g, b)


@pytest.mark.parametrize("device,scale", [("iphone15", 3), ("iphonese", 2)])
def test_hosted_pixels(launch, device, scale):
    """A hosted view's last pixel tracks its bounds across integral translations."""
    app = launch("SwiftUILayoutTest", args=["-page", "hosted-pixels"], os_version="27", device=device,
                 env={"ISIM_SHOT_SCALE": str(scale)})
    app.wait_view("id=pane-inset")
    frames = screen_frames(app.wait_still())
    shot = app.wait_shot_still()
    assert app.quit() == 0
    for name, width, height in (("pane-top", 99, 55), ("pane-inset", 99, 55), ("pane-smaller", 98, 54)):
        x, y, w, h = [round(v * scale) for v in frames[name]]
        assert (w, h) == (width, height), (name, frames[name])
        for dx, dy, expected in ((w-1, h-1, True), (w, h-1, False), (w-1, h, False)):
            r, g, b = shot.getpixel((x + dx, y + dy))[:3]
            assert (r > 240 and max(g, b) < 20) == expected, (name, dx, dy, (r, g, b))


@pytest.mark.parametrize("device,scale", [("iphone15", 3), ("iphonese", 2)])
def test_glass_snap(launch, device, scale):
    """Rounding the centred pane's size at zero adds a pixel of width and loses one of height at both 3x and 2x."""
    app = launch("SwiftUILayoutTest", args=["-page", "glass-snap"], device=device, os_version="27",
                 env={"ISIM_SHOT_SCALE": str(scale)})
    tree = app.wait_view("id=glass-host")
    shot = app.wait_shot_still()
    assert app.quit() == 0
    frames = screen_frames(tree)
    x, y, w, h = frames["glass-host"]
    assert (w, h) == (81, 41)
    pane, = (v for v in parse_views(tree) if v.cls.endswith("_SUIGlassView"))
    assert (pane.x, pane.y, pane.w, pane.h) == (0, 0, w, h)
    assert frames["glass-fill"] == frames["glass-host"]
    x, y, w, h = [round(v * scale) for v in (x, y, w, h)]
    for dx, dy, inside in ((w-1, h//2, True), (w, h//2, False), (w//2, h-1, True), (w//2, h, False)):
        r, g, b = shot.getpixel((x + dx, y + dy))[:3]
        assert (r > 220 and max(g, b) < 100) == inside, (dx, dy, r, g, b)


@pytest.mark.parametrize("device,scale", [("iphone15", 3), ("iphonese", 2)])
def test_pixel_ties(launch, device, scale):
    """An edge on half a pixel goes down, one short of it goes up, and neither changes a whole-pixel size."""
    app = launch("SwiftUILayoutTest", args=["-page", "pixel-ties"], os_version="27", device=device,
                 env={"ISIM_SHOT_SCALE": str(scale)})
    app.wait_view("id=centred")
    frames = screen_frames(app.wait_still())
    shot = app.wait_shot_still()
    assert app.quit() == 0
    # The content starts on a whole pixel, so the three origins are known relative to each other.
    tops = {name: round(frames[name][1] * scale) for name in ("tie", "short", "centred")}
    start = tops["short"] - 610
    assert tops == {"short": start + 610, "tie": start + 302, "centred": start + 1507}, tops
    for name, height in (("tie", 188), ("short", 228), ("centred", 61)):
        x, y, w, h = [round(v * scale) for v in frames[name]]
        assert (w, h) == (40 * scale, height), (name, frames[name])
        for centre in (x + w // 2, x + w + w // 2):         # the hosted view, then the shape beside it
            red = [j for j in range(max(0, y - 4), min(shot.height, y + h + 4))
                   if (lambda r, g, b: r > 220 and max(g, b) < 100)(*shot.getpixel((centre, j))[:3])]
            visible = min(shot.height, y + h) - y
            assert red == list(range(y, y + visible)), (name, centre - x, red[:1], red[-1:], (y, h))


@pytest.mark.parametrize("device,scale", [("iphone15", 3), ("iphonese", 2)])
def test_represented_centres(launch, device, scale):
    """A represented symbol retains both bearings on odd and even enclosing rows."""
    app = launch("SwiftUILayoutTest", args=["-page", "represented-centres"], os_version="27", device=device)
    app.wait_view("id=centred-9")
    frames = screen_frames(app.wait_still())
    assert app.quit() == 0
    for row in range(10):
        x, y, w, h = frames[f"centred-{row}"]
        assert about((w, h), (34, 34 - 10 / scale), tolerance=0.01), (row, frames[f"centred-{row}"])


@pytest.mark.os_matrix
def test_swiftui_foreground(launch, ios):
    """A foreground color can match the control tint and still behave differently under a sheet."""
    app = launch("SwiftUILayoutTest", args=["-page", "foreground"], animations=False)
    app.wait_view("id=show")
    frames = screen_frames(app.wait_still())
    before = app.wait_shot_still()

    def red(shot, name, threshold=100):
        return count_px(shot, frames[name], lambda c: c[0] > max(c[1:]) + threshold)

    for name in ("paint", "color", "tinted", "reused", "control"):
        assert red(before, name) > 80, name
    if ios_major(ios) < 26:  # Older sheets transform the presenter and leave its tints alone.
        assert app.quit() == 0
        return
    assert red(before, "inherited") > 15
    assert red(before, "disabled") == 0 and red(before, "disabled", 25) > 15
    assert red(before, "destructive") > 15
    assert count_px(before, frames["fallback"], lambda c: c[2] > c[0] + 120) > 15

    app.tap_id("show")
    app.wait_view("id=details")
    app.wait_still()
    dimmed = app.wait_shot_still()
    assert app.quit() == 0
    for name in ("paint", "color"):
        assert red(dimmed, name) > 80, name
    for name in ("tinted", "reused", "control"):
        assert red(dimmed, name) == 0, name


@pytest.mark.os_matrix
def test_color_opacity(launch):
    """Color and ShapeStyle opacity multiply the alpha resolved for the current traits."""
    app = launch("SwiftUILayoutTest", args=["-page", "color-opacity"])
    values = app.wait_log(r"^faded (.+)$").group(1)
    assert tuple(map(float, values.split())) == pytest.approx((0, .1, 1, .2))
    app.wait_view("id=color-opacity")
    x, y, w, h = screen_frames(app.wait_still())["color-opacity"]

    def samples(shot):
        return [rgb(shot, x + (i + .5) * w / 5, y + h / 2) for i in range(5)]

    def check(shot, background):
        full, color, style, inherited, clear = samples(shot)
        assert clear == (background,) * 3
        assert abs(full[0] - background) > 100
        quarter = tuple(.25 * v + .75 * background for v in full)
        assert color == pytest.approx(quarter, abs=2)
        assert style == pytest.approx(quarter, abs=2)
        assert inherited == pytest.approx((.25 * 127.5 + .75 * background,) * 3, abs=2)

    check(app.wait_shot_still(), 255)
    app.send("appearance dark")
    dark = app.wait_shot(lambda shot: samples(shot)[-1] == (0, 0, 0), "dark background")
    check(dark, 0)
    app.send("contrast on")
    dark_red = samples(dark)[0][0]
    check(app.wait_shot(lambda shot: samples(shot)[0][0] > dark_red + 10, "higher label alpha"), 0)
    assert app.quit() == 0


@pytest.mark.parametrize("device", ["iphone15", "iphonese"])
def test_solid_fills(launch, device):
    """A solid colour is the one asked for, however it is painted and whether or not it scrolls."""
    app = launch("SwiftUILayoutTest", args=["-page", "solid-fills"], device=device, os_version="27", animations=False)
    rows = ("flat", "vertical", "horizontal", "moved", "row", "header")
    app.wait_view(lambda dump: all(re.search(rf"id={r}\b", dump) for r in rows))

    def check(shot, source):
        frames = screen_frames(app.view_dump())
        for row in rows:
            x, y, w, h = frames[row]
            *solid, cancelled, half = [rgb(shot, x + (i + .5) * w / 11, y + h / 2) for i in range(11)]
            assert solid == [source] * 9, (row, solid)
            assert cancelled == (0, 0, 0), (row, cancelled)
            assert max(abs(v - s / 2) for v, s in zip(half, source)) <= .5, (row, half)

    light, dark = (0, 187, 155), (205, 246, 0)
    check(app.wait_shot_still(), light)
    app.send("appearance dark")
    check(app.wait_shot_still(), dark)
    app.wait_tap_id("move")
    check(app.wait_shot_still(), dark)
    app.send("appearance light")
    check(app.wait_shot_still(), light)
    app.wait_tap_id("export")
    app.wait_view(r"text=Exported 0 187 155")
    assert app.quit() == 0


@pytest.mark.parametrize("device", ["iphone15", "iphonese"])
def test_automatic_template_tint(launch, device):
    """A disabled template uses a neutral label colour. Explicit paint stays chromatic."""
    app = launch("SwiftUILayoutTest", args=["-page", "display-fill"], device=device, os_version="27", animations=False)
    app.wait_view(r"id=automatic-icon")
    frames = screen_frames(app.wait_still())

    def icon(shot, key="automatic-icon"):
        x, y, w, h = frames[key]
        return rgb(shot, x + w / 2, y + h / 2)

    def neutral(shot, target):
        return max(abs(v - t) for v, t in zip(icon(shot), target)) <= 2

    light = app.wait_shot_still()
    assert neutral(light, (197, 197, 199)), icon(light)
    r, g, b = icon(light, "painted-icon")
    assert r > g + 25 and r > b + 25
    app.send("appearance dark")
    app.wait_shot(lambda shot: neutral(shot, (70, 70, 73)), "dark disabled ink")
    app.send("contrast on")
    app.wait_shot(lambda shot: neutral(shot, (129, 129, 135)), "contrast disabled ink")
    app.send("contrast off")
    app.tap_id("automatic-icon")
    assert "text=Hits 0" in app.wait_still()
    app.wait_tap_id("permission")
    app.wait_view(r"text=Lock")
    enabled = app.wait_shot_still()
    r, g, b = icon(enabled)
    assert r > 240 and g > 110 and b < 80, (r, g, b)
    app.wait_tap_id("automatic-icon")
    app.wait_view(r"text=Hits 1")
    app.wait_tap_id("permission")
    app.wait_view(r"text=Enable")
    assert neutral(app.wait_shot_still(), (70, 70, 73))
    assert app.quit() == 0


@pytest.mark.parametrize("device", ["iphone15", "iphonese"])
def test_secondary_material_ink(launch, device):
    """A secondary foreground adopts the material hue, unlike a literal RGBA copy."""
    app = launch("SwiftUILayoutTest", args=["-page", "material-ink"], device=device, os_version="27", animations=False)
    x, y, w, h = screen_frames(app.wait_view(r"id=panel"))["panel"]

    def ink(shot, i):
        return rgb(shot, x + w * (i + .5) / 3, y + h / 2)

    def distance(a, b):
        return max(abs(s - t) for s, t in zip(a, b))

    for mode in ("light", "dark"):
        app.send("appearance " + mode)
        shot = app.wait_shot(lambda im: (rgb(im, x + w / 2, y + 8)[1] < 160) == (mode == "dark"), "panel appearance")
        vibrant, literal = ink(shot, 0), ink(shot, 1)
        assert vibrant[1] - vibrant[0] > 2 * (literal[1] - literal[0]), (mode, vibrant, literal)
        assert min(distance(rgb(shot, x + w * 5 / 6 + i, y + h / 2 + j), vibrant)
                   for i in range(-15, 16) for j in range(-10, 11)) <= 2
        # Increased contrast keeps the ordinary accessibility colour.
        app.send("contrast on")
        high = app.wait_shot_still()
        bg = rgb(high, x + w / 2, y + 8)
        high_ink = ink(high, 0)
        remaining = .3 if mode == "dark" else .2
        assert abs((high_ink[1] - high_ink[0]) - remaining * (bg[1] - bg[0])) <= 2, (bg, high_ink)
        app.send("contrast off")
        app.wait_shot(lambda im: distance(ink(im, 0), vibrant) <= 1, "normal contrast")
        app.wait_tap_id("swap")
        app.wait_view(r"text=Restore")
        plain = app.wait_shot_still()
        assert distance(ink(plain, 0), literal) <= 1
        assert distance(ink(plain, 1), literal) <= 1
        app.wait_tap_id("swap")
        app.wait_view(r"text=Paint")
        assert distance(ink(app.wait_shot_still(), 0), vibrant) <= 1
    assert app.quit() == 0


@pytest.mark.parametrize("device,scale", [("iphone15", 3), ("iphonese", 2)])
def test_material_dividers(launch, device, scale):
    """Preserve a material's hue at a hairline and remove the effect on reuse."""
    # A divider is a single device pixel. A one-pixel-per-point snapshot
    # can omit it entirely depending on the phase of the downsampling.
    app = launch("SwiftUILayoutTest", args=["-page", "material-lines"], device=device, os_version="27",
                 animations=False, env={"ISIM_SHOT_SCALE": str(scale)})
    frames = screen_frames(app.wait_view(r"id=thick-rule"))

    def samples(shot, key):
        x, y, w, h = frames[key + "-rule"]
        assert abs(h * scale - 1) < 0.02, (device, key, h)
        bg = rgb(shot, (x + w / 2) * scale, (y - 5) * scale)
        line = rgb(shot, (x + w / 2) * scale, (y + h / 2) * scale)
        x, y, w, h = frames[key + "-ink"]
        return bg, line, rgb(shot, (x + w / 2) * scale, (y + h / 2) * scale)

    for mode in ("light", "dark"):
        app.send("appearance " + mode)
        bright = app.wait_shot(lambda im: (samples(im, "regular")[0][1] < 150) == (mode == "dark"), "material appearance")
        app.wait_tap_id("options")
        app.wait_view(r"text=Resume")
        reduced = app.wait_shot_still()
        for key, sign in (("thin", 1), ("regular", -1)):
            bg, rule, ink = samples(bright, key)
            bg2, rule2, ink2 = samples(reduced, key)

            def chroma(c):
                return sign * (c[0] - c[2])

            assert chroma(rule) > chroma(bg) + 2, (mode, key, bg, rule)
            assert chroma(rule2) < chroma(bg2), (mode, key, bg2, rule2)
            assert chroma(ink) > chroma(ink2) + 5, (mode, key, ink, ink2)
        assert samples(bright, "thick") == samples(reduced, "thick")
        app.wait_tap_id("options")
        app.wait_view(r"text=Reduce")
        restored = app.wait_shot_still()
        for key in ("thin", "regular", "thick"):
            assert samples(restored, key) == samples(bright, key)
    assert app.quit() == 0


def test_color_spaces(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "color-spaces"])
    app.wait_log(r"^components srgb ")
    app.wait_view(r"id=color-spaces")
    x, y, w, h = screen_frames(app.wait_still())["color-spaces"]
    shot = app.wait_shot_still()
    assert app.quit() == 0
    components = {name: tuple(map(float, values.split())) for name, values in
                  re.findall(r"^components (\w+) (.+)$", app.log, re.MULTILINE)}

    # Display P3 -> XYZ D65 -> extended sRGB, retaining signed values across the transfer curve.
    for name in ("light", "dark"):
        assert components[name] == pytest.approx((.91100272, .42187076, -.06548814, .375), abs=1e-6)
    assert components["direct"] == pytest.approx((1.09306636, -.22674197, -.15013458, .75), abs=1e-6)
    assert components["decoded"] == pytest.approx((1.22494018, -.04205695, -.01963755, .75), abs=1e-6)
    for name in ("encoded", "resolvedLinear", "linear"):
        assert components[name] == pytest.approx((-.53709873, .42358287, .95468717, .75), abs=1e-6)
    assert components["neutral"] == pytest.approx((.4, .4, .4, .5))
    assert components["srgb"] == pytest.approx((.85, .45, .15, .375))

    # GraphicsContext.Shading.color forwards both RGB and white colour spaces.
    for offset, target in [(0.25, (221, 64, 156)), (0.75, (137, 137, 137))]:
        assert count_px(shot, (x + w * offset, y + h / 2, 4, 4),
                        lambda c: all(abs(a - b) <= 2 for a, b in zip(c, target))) == 16


def test_padded_ramp(launch):
    """Padded samples repeat the outermost texel, including when the ramp is reversed."""
    app = launch("SwiftUILayoutTest", args=["-page", "padded-ramp"], device="iphone15", os_version="27")
    frames = screen_frames(app.wait_view(r"id=radial-ramp"))
    shot = app.wait_shot_still()
    assert app.quit() == 0

    def swatch(key, offset):
        x, y, w, h = frames[key]
        return rgb(shot, x + offset, y + h / 2)

    for pos in (8, 28, 45, 267, 280):
        assert swatch("forward-ramp", pos) == swatch("reversed-ramp", 288 - pos)
    assert swatch("forward-ramp", 8) == swatch("forward-ramp", 45)
    # Nominal blue at the warm end is 0.05 * 255 = 12.75. The nearest
    # sample centre is a little inside the ramp and includes a tint of teal.
    assert about(swatch("forward-ramp", 280), (239, 235, 16), 1)
    assert about(swatch("radial-ramp", 8), (239, 235, 17), 1)
    assert about(swatch("radial-ramp", 144), (43, 64, 214), 1)


def test_sharp_ramp(launch):
    """An opaque perceptual edge spans one sample interval. Device jumps stay hard."""
    app = launch("SwiftUILayoutTest", args=["-page", "sharp-ramp"], os_version="27", device="iphone15")
    frames = screen_frames(app.wait_view(r"id=hard"))
    shot = app.wait_shot_still()
    assert app.quit() == 0
    for key in ("sampled", "hard"):
        x, y, w, h = frames[key]
        center = int(y + h / 2)
        stripe = [rgb(shot, x + w / 2, center + i) for i in range(-3, 4)]
        assert stripe[0][2] < 100 and stripe[-1][0] < 100
        mixed = sum(r > 100 and b > 100 for r, _, b in stripe)
        assert (1 <= mixed <= 2) if key == "sampled" else mixed == 0


def test_dark_ramp(launch):
    """A black endpoint changes the falloff on either side of the perceptual midpoint."""
    app = launch("SwiftUILayoutTest", args=["-page", "dark-ramp"])
    app.wait_view("id=to-black")
    frames = screen_frames(app.wait_still())
    shot = app.wait_shot_still()
    assert app.quit() == 0

    def color(name, t):
        x, y, w, h = frames[name]
        return rgb(shot, x + w / 2, y + t * h)

    # At half distance from black, linear intensity is 1/8. At quarter
    # distance it is 1/8 * (1/2)^2.2, before sRGB encoding.
    for t, intensity in ((.25, 45), (.5, 99), (.75, 181)):
        assert color("from-black", t) == pytest.approx((intensity,) * 3, abs=3)
        r, g, b = color("to-black", 1 - t)
        assert r == pytest.approx(intensity, abs=3) and 0 < g < r and b <= 1
        assert color("device-fade", 1 - t) == pytest.approx((255 * t,) * 3, abs=3)


def test_gradient_limit_at_black(launch):
    """A sub-byte perturbation of black must approach the one-ray fade continuously."""
    app = launch("SwiftUILayoutTest", args=["-page", "black-limit"], device="iphone15", os_version="27")
    app.wait_view("id=mint-plum")
    frames = screen_frames(app.wait_still())
    shot = app.wait_shot_still()
    assert app.quit() == 0

    def sample(name, t):
        x, y, w, h = frames[name]
        return rgb(shot, x + w / 2, y + h * t)

    for t in (.0625, .125, .2, .25, .375, .5, .75, .875):
        expected = sample("black-red", t)
        assert sample("dim-red", t) == pytest.approx(expected, abs=2)
        assert sample("red-dim", 1 - t) == pytest.approx(expected, abs=2)
    assert sample("black-red", .2) == pytest.approx((35, 0, 0), abs=2)
    # Test a saturated pair whose weakest component approaches black
    # between regular samples. Both directions should remain continuous.
    for t in (.42, .44, .45, .46, .48):
        assert sample("plum-mint", t) == pytest.approx(sample("mint-plum", 1 - t), abs=3)


def test_perceptual_tone_ramp(launch):
    """The two half ramps meet at the perceptual midpoint. Device-space stays linear in code values."""
    app = launch("SwiftUILayoutTest", args=["-page", "tone-ramp"], device="iphone15", os_version="27")
    app.wait_view("id=saturated-return")
    frames = screen_frames(app.wait_still())
    shot = app.wait_shot_still()
    assert app.quit() == 0

    def level(name, t):
        x, y, w, h = frames[name]
        return rgb(shot, x + w / 2, y + h * t)

    # For neutral endpoints Oklab lightness is the cube root of linear light.
    # Interpolating to and from that midpoint in gamma 2.2 gives the following codes.
    for t, target in ((.125, 27), (.25, 50), (.5, 94), (.75, 152), (.875, 180)):
        value = level("neutral-curve", t)
        assert max(value) - min(value) <= 1
        assert value == pytest.approx((target,) * 3, abs=2)
        assert level("neutral-device", t) == pytest.approx(((.015 + .8 * t) * 255,) * 3, abs=2)
        assert level("saturated-curve", t) == pytest.approx(level("saturated-return", 1 - t), abs=2)
    assert level("saturated-curve", .5) == pytest.approx((144, 80, 171), abs=2)
    values = [level("neutral-curve", t / 100)[0] for t in range(101)]
    assert values == sorted(values)
    # Opposing colors can squeeze red out of gamut in a gamma fit.
    # Check the unclipped Oklab quarter point as well as the midpoint.
    assert level("opposing-colors", .25) == pytest.approx((40, 118, 232), abs=3)
    assert level("opposing-colors", .50) == pytest.approx((111, 171, 200), abs=3)


def test_wide_mesh_background(launch):
    """Display P3 red through a transparent mesh clips before premultiplication."""
    app = launch("SwiftUILayoutTest", args=["-page", "wide-mesh"], os_version="18")
    app.wait_view("id=wide-mesh")
    x, y, w, h = screen_frames(app.wait_still())["wide-mesh"]
    shot = app.wait_shot_still()
    assert app.quit() == 0
    assert rgb(shot, x + w / 2, y + h / 2) == pytest.approx((127, 0, 0), abs=1)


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


@pytest.mark.parametrize("rtl", [False, True])
def test_wrapped_alignment_guides(launch, rtl):
    args = ["-page", "wrapped-guides"] + (["-AppleTextDirection", "YES"] if rtl else [])
    app = launch("SwiftUILayoutTest", args=args)
    app.wait_view(r"id=inner-y")
    frames = screen_frames(app.wait_still())
    assert app.quit() == 0

    # The marker's leading edge meets the trailing edges of both children.
    # The last declaration wins, even when another guide lies under padding.
    x, _, w, _ = frames["guide-x"]
    for name in ("inner-x", "outer-x"):
        child, _, width, _ = frames[name]
        assert (x + w if rtl else x) == pytest.approx(child if rtl else child + width, abs=0.5)

    # The child overflows above its frame. Its center still supplies the guide.
    _, y, _, height = frames["inner-y"]
    assert frames["guide-y"][1] == pytest.approx(y + height / 2, abs=0.5)


@pytest.mark.parametrize("device", ["iphone15", "iphonese"])
def test_fractional_fitting(launch, device):
    app = launch("SwiftUILayoutTest", args=["-page", "fractional-fitting"], os_version="27",
                 device=device, env={"ISIM_DUMP_ACCESSIBILITY": "1"})
    app.wait_view(r"id=head-floor")
    tree = app.wait_still()
    shot = app.wait_shot_still()
    assert app.quit() == 0
    frames = screen_frames(tree)
    views = {v.id: v for v in parse_views(tree) if v.id}

    # A fitted face and an explicit face must draw at the same line height,
    # with no truncation. At 40 pt, 67% and 68% straddle the 27 pt proposal.
    for key in ("half", "fraction", "next"):
        x, y, w, h = frames[key + "-fit"]
        assert (w, h) == pytest.approx(frames[key + "-size"][2:], abs=.01)
        assert views[key + "-fit"].text == views[key + "-size"].text == "Quiet trails"
        assert count_px(shot, (x + w - 10, y, 10, h), lambda c: max(c[:3]) < 128) > 5
    assert frames["next-fit"][2] > frames["fraction-fit"][2]
    # An exact non-quarter-point minimum survives truncation and aligns
    # by the same baseline as an unscaled reference. Keep the full AX text.
    assert frames["head-floor"][1] == pytest.approx(frames["fraction-floor"][1], abs=.5)
    assert frames["head-floor"][3] == pytest.approx(frames["fraction-floor"][3], abs=.01)
    v = views["head-floor"]
    assert v.text.startswith("…") and v.text.endswith("trails") and 'ax="Café 👋🏽 trails"' in v.line


def test_single_line_fitting(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "fitted-lines"], os_version="26",
                 env={"ISIM_DUMP_ACCESSIBILITY": "1"})
    app.wait_view(r"id=uneven")
    tree = app.wait_still()
    shot = app.wait_shot_still()
    assert app.quit() == 0
    frames = screen_frames(tree)
    views = {v.id: v for v in parse_views(tree) if v.id}

    # The original face fits the wide offer. In the stack the sibling keeps
    # its minimum and the line uses nearly all the rest, at its new height.
    assert frames["wide"][2:] == pytest.approx(frames["original"][2:], abs=0.5)
    x, y, w, h = frames["fitted"]
    assert 117 <= w <= 120 and 16 <= h <= 18
    assert frames["remainder"][2] == pytest.approx(132 - w, abs=0.5)
    assert count_px(shot, (x + w - 12, y, 12, h), lambda c: max(c[:3]) < 100) > 10
    assert frames["fits-middle"][2:] == pytest.approx((w, h), abs=0.5)
    assert views["fits-middle"].text == "MMMMMMMMMM"

    # At the minimum scale, truncate at the requested end. Both guides
    # must agree with a line explicitly set in the same 20 pt font.
    for i in range(2):
        floor = views[f"floor-{i}"]
        assert floor.text == "…MM" and 'ax="MMMMMMMMMM"' in floor.line
        assert frames[f"floor-{i}"][1] == pytest.approx(frames[f"reference-{i}"][1], abs=0.5)
        assert floor.h == pytest.approx(views[f"reference-{i}"].h, abs=0.5)
        assert floor.w < 55
    left, right = views["uneven"].text.split("…")
    assert left == "WW" and len(right) > 2 * len(left) and set(right) == {"i"}


@pytest.mark.os_matrix
@pytest.mark.parametrize("device", ["iphone15", "iphonese"])
def test_field_sizes(launch, ios, device):
    app = launch("SwiftUILayoutTest", args=["-page", "field-sizes"], device=device)
    app.wait_view(r"id=custom")
    f = screen_frames(app.wait_still())
    assert app.quit() == 0
    glass = ios_major(ios) >= 26
    assert f["name"][3] == (22 if glass else 21)
    assert f["padded"][3] == f["name"][3] + 24
    assert f["larger"][3] > f["name"][3]
    if glass:
        row, field = (42 + 2/3, 42 + 1/3) if device == "iphone15" else (43, 42.5)
        assert f["amount-row"][3] == pytest.approx(row, abs=.01)
        assert f["amount"][3] == pytest.approx(field, abs=.01)
        assert f["amount"][1] == pytest.approx(f["amount-row"][1], abs=.01)
        # Removing padding can leave the allotted height a fraction of a pixel
        # below the same line box. The hosted view still uses its own height.
        assert f["padded-total"][3] == pytest.approx(row + 24, abs=.01)
        assert f["total"][3] == pytest.approx(field, abs=.01)
    else:
        # The classic field keeps its 41 pt line, the adjacent Text
        # contributes one extra point to the height of this HStack.
        assert f["amount"][3] == 41
        assert f["amount-row"][3] == 42
    assert f["rounded"][3] == 35
    assert f["secure"][3] == f["custom"][3] == 21
    assert f["lines"][3] == 42


def test_font_widths(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "font-widths"], os_version="26")
    app.wait_view(r"id=named-width")
    frames = screen_frames(app.wait_still())
    assert app.quit() == 0
    widths = {key: frame[2] for key, frame in frames.items()}
    assert widths["compressed"] < widths["inherited"] < widths["ordinary"] < widths["expanded"]
    assert widths["inherited"] == pytest.approx(widths["unset"], abs=.5)
    assert widths["body-width"] < widths["body"]
    assert frames["body-width"][3] == pytest.approx(frames["body"][3], abs=.5)
    assert widths["ordinary"] == pytest.approx(widths["reset"], abs=.5)
    assert widths["expanded"] == pytest.approx(widths["override"], abs=.5)
    assert widths["named"] == pytest.approx(widths["named-width"], abs=.5)
    assert widths["group"] == pytest.approx(widths["compressed"] + widths["ordinary"], abs=2)
    for key in ("compressed", "inherited", "expanded"):
        assert frames[key][3] == pytest.approx(frames["ordinary"][3], abs=.5)


def test_tracked_word_wraps_and_truncates(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "tracked-word"], os_version="26")
    app.wait_view(r"id=one-line")
    tree = app.wait_still()
    shot = app.wait_shot_still()
    assert app.quit() == 0
    views = parse_views(tree)
    frames = screen_frames(tree)
    for ident, limit in [("whole-word", None), ("two-lines", 2), ("one-line", 1)]:
        start = next(i for i, v in enumerate(views) if v.id == ident)
        lines = list(takewhile(lambda v: v.depth > views[start].depth, views[start + 1:]))
        assert (len(lines) == limit if limit else len(lines) >= 3), (ident, lines)
        # The last label receives the rest of the word for its ellipsis. A soft
        # wrap must not insert a space between the visible and hidden portions.
        assert "".join(v.text for v in lines) == "W" * 21, (ident, lines)
        x, y, w, h = frames[ident]
        assert w <= 90.5 and all(v.x + v.w <= w + 1.5 for v in lines), (ident, lines)
        for v in lines:
            assert count_px(shot, (x, y + v.y, w, v.h), lambda c: max(c) < 100) > 5, (ident, v)
        assert count_px(shot, (x + w + 2, y, 30, h), lambda c: max(c) < 100) == 0, ident


def test_mixed_glass(launch):
    """A clear sibling changes neither regular glass nor the bridge between two regular panes."""
    app = launch("SwiftUILayoutTest", args=["-page", "mixed-glass"], device="iphone15", os_version="27",
                 animations=False)
    frames = screen_frames(app.wait_view("id=faint"))
    shot = app.wait_shot_still()
    assert app.quit() == 0

    def centre(key):
        x, y, w, h = frames[key]
        return rgb(shot, x + w / 2, y + h / 2)[0]

    regular, clear = centre("regular"), centre("clear")
    assert regular > clear + 20
    for key in ("alone", "left", "right", "last"):
        assert centre(key) == pytest.approx(regular, abs=5), key
    assert centre("middle") == pytest.approx(clear, abs=5)
    x, y, w, h = frames["left"]
    assert rgb(shot, (x + w + frames["right"][0]) / 2, y + h / 2)[0] > clear + 10
    assert 0 < centre("faint") < centre("dim") < regular


@pytest.mark.os_matrix
def test_glass_button_insets(launch, ios):
    if ios_major(ios) < 26:
        pytest.skip("Glass button styles require iOS 26")
    app = launch("SwiftUILayoutTest", args=["-page", "glass-buttons"])
    app.wait_view("id=share-label")
    frames = screen_frames(app.wait_still())
    assert app.quit() == 0

    # Insets apply to the whole label, even when a symbol extends above its title.
    for name, horizontal, vertical in [("regular", 12, 7), ("large", 20, 15), ("share", 20, 15)]:
        x, y, w, h = frames[name]
        lx, ly, lw, lh = frames[name + "-label"]
        insets = lx - x, ly - y, x + w - lx - lw, y + h - ly - lh
        assert insets == pytest.approx((horizontal, vertical, horizontal, vertical), abs=0.5), name


def test_symbol_rows(launch):
    """Fractional symbol heights must not lose a pixel on each successive list row."""
    app = launch("SwiftUILayoutTest", args=["-page", "symbol-rows"], device="iphone15", os_version="27")
    app.wait_view(r"id=row-40")
    frames = screen_frames(app.wait_still())
    assert app.quit() == 0
    for size, pixels in ((19, 80), (28, 117), (40, 167)):
        assert frames[f"row-{size}"][3] == pytest.approx(pixels / 3, abs=.01)


def test_represented_symbol_rtl(launch):
    """The alignment box moves to the right, but UIKit's left and right insets stay physical."""
    app = launch("SwiftUILayoutTest", args=["-page", "images", "-AppleTextDirection", "YES"],
                 device="iphone15", os_version="26")
    app.wait_view("id=box-represented")
    frames = screen_frames(app.wait_still())
    assert app.quit() == 0
    assert frames["box-represented"][0] > frames["paired"][0]
    # left -2, right +3 on a 72 pt alignment rect, the same as in LTR.
    assert about(relative(frames, "represented", "represented"), (2, -4, 73, 51))


@pytest.mark.parametrize("app_rtl", [False, True])
def test_resized_symbol_direction(launch, app_rtl):
    """The tip of a resizable chevron follows its local direction only for semantic names."""
    args = ["-page", "symbol-direction"] + (["-AppleTextDirection", "YES"] if app_rtl else [])
    app = launch("SwiftUILayoutTest", args=args, device="iphone15", os_version="27")
    app.wait_view("id=right-rtl")
    frames = screen_frames(app.wait_still())
    shot = app.wait_shot_still()
    assert app.quit() == 0
    for name in ("forward-ltr", "forward-rtl", "right-rtl"):
        x, y, w, h = frames[name]
        left, right = [
            count_px(shot, (x + i * w / 2, y + h / 2 - 2, w / 2, 4), lambda c: c[0] > max(c[1:]) + 100)
            for i in range(2)
        ]
        assert (left > right if name == "forward-rtl" else right > left), (name, left, right)


def test_image_layout(launch):
    app = launch("SwiftUILayoutTest", args=["-page", "images"], device="iphone15", os_version="26")
    app.wait_view(r"id=box-stretch")
    frames = screen_frames(app.wait_still())
    shot = app.wait_shot_still()
    assert app.quit() == 0

    # The frame of the actual image view extends from its alignment rectangle.
    assert about(relative(frames, "represented", "represented"), (2, -4, 73, 51))
    # The same configured symbol has the same baseline on either side.
    _, y, _, h = frames["represented"]
    _, paired_y, _, paired_h = frames["paired"]
    assert abs(y + h / 2 - paired_y - paired_h / 2) <= 0.6
    assert about(relative(frames, "fill", "fill"), (-20, 0, 120, 60))
    assert about(relative(frames, "ratio", "ratio"), (10, 0, 60, 60))
    # A fixed image declines the aspect proposal. A resized bitmap scales its
    # baseline offset with the image, even inside a frame.
    for name, scale in [("fixed", 1), ("resized", 2)]:
        _, y, w, h = frames[name]
        assert about((w, h), (36 * scale, 18 * scale))
        assert abs(y + h - 5 * scale - frames["rule"][1]) <= 0.6

    # The symbol artwork reaches the edges without magnifying the font margins.
    # The aspect modifier keeps a circle round. An unconstrained image stretches.
    for name, width in [("ink", 48), ("stretch", 100)]:
        x, y, w, h = frames[f"box-{name}"]
        center = x + w / 2
        for side in (-1, 1):
            edge = center + side * (width / 2 - 2)
            assert count_px(shot, (round(edge), round(y + h / 2) - 2, 1, 4), lambda c: max(c) < 90) >= 3
        if width < w:
            assert count_px(shot, (x + 1, y, 12, h), lambda c: max(c) < 90) == 0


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


@pytest.mark.os_matrix
@pytest.mark.parametrize("container", ["form", "list"])
def test_disabled_section(launch, ios, container):
    """A section keeps its header, two rows, separator and footer while its controls and gestures are disabled."""
    args = ["-page", "disabled-section"] + (["-list", "YES"] if container == "list" else [])
    app = launch("SwiftUILayoutTest", args=args)
    app.wait_view(r"id=unlock")
    glass = ios_major(ios) >= 26

    def check_layout():
        tree = app.wait_still()
        views = parse_views(tree)
        rows = [v for v in views if v.cls.endswith("_SUIListRow")]
        assert len(rows) == 4
        assert [v.y for v in rows] == pytest.approx([0, 0, 61 if glass else 54, 0], abs=0.35)
        assert rows[2].h == pytest.approx(52 if glass else 44, abs=0.35)
        assert any(v.cls == "UIView" and 0 < v.h <= 1 and v.w > 200 and abs(v.y + v.h - rows[2].y) < 0.1
                   for v in views), "separator below the picker"
        frames = screen_frames(tree)
        for name in ("heading", "length", "note", "other"):
            assert frames[name][0] == pytest.approx(frames["period"][0], abs=0.5)
        return [frames[name] for name in ("heading", "period", "length", "note", "other")]

    def tap_parts(layout):
        app.tap_id("heading")
        x, y, w, h = layout[1]
        app.tap(x + 0.75 * w, y + h / 2)
        app.tap_id("length")
        app.tap_id("note")

    before = check_layout()
    tap_parts(before)
    app.tap_id("other")
    app.wait_log(r"^section other$")
    app.tap_id("unlock")
    app.wait_view(r"id=lock")
    after = check_layout()
    assert after == before
    tap_parts(after)
    app.wait_log(r"^section footer$")
    assert app.quit() == 0
    assert re.findall(r"^section (.+)$", app.log, re.M) == ["other", "header", "pick 1", "row", "footer"]


@pytest.mark.parametrize("device", ["iphone15", "iphonese"])
def test_stack_order(launch, device):
    """zIndex controls the paint and tap order of overlapping siblings, without moving them."""
    app = launch("SwiftUILayoutTest", args=["-page", "stack-order"], device=device, os_version="27", animations=False)
    app.wait_view(r"id=nested")
    before = screen_frames(app.wait_still())

    def sample(name, dx, dy):
        x, y, _, _ = before[name]
        return x + dx, y + dy

    def red(image, point):
        r, g, b = rgb(image, *point)
        return r > 190 and max(g, b) < 110

    def blue(image, point):
        r, _, b = rgb(image, *point)
        return b > 190 and r < 110

    assert abs(before["h-blue"][0] - before["h-red"][0] - 40) < .1
    assert abs(before["v-blue"][1] - before["v-red"][1] - 16) < .1
    p = sample("h-red", 52, 22)
    shot = app.wait_shot_still()
    assert red(shot, p)
    assert red(shot, sample("v-red", 25, 28))
    assert blue(shot, sample("tie-0", 39, 19))  # same depth, later item wins
    assert blue(shot, sample("tie-1", 39, 19))  # negative depth behind both
    assert red(shot, sample("z-red", 25, 22))
    assert blue(shot, sample("nested", 23, 19))  # inner zIndex stays in its stack
    assert abs(before["group-red"][0] - before["group-green"][0] - 28) < .1
    for name in ("group-red", "cell", "lazy", "tile"):
        assert red(shot, sample(name, 34, 12)), name
    app.wait_for(id="h-red", label="Red card")
    app.wait_for(id="h-blue", label="Blue card")
    app.tap(*p)
    app.wait_shot(lambda image: blue(image, p), "tap moved red behind blue")
    assert screen_frames(app.wait_still()) == before
    app.tap(*p)
    app.wait_shot(lambda image: red(image, p), "tap moved blue behind red")
    app.wait_tap_id("h-red")
    app.wait_shot(lambda image: blue(image, p), "identifier tap reached the same button")
    assert app.quit() == 0


@pytest.mark.parametrize("device,scale", [("iphone15", 3), ("iphonese", 2)])
def test_grouped_row_backing(launch, device, scale):
    """Rows paint inside their own snapped bounds. The gap exposes the list, even after a press."""
    app = launch("SwiftUILayoutTest", args=["-page", "row-backing"], device=device, os_version="27",
                 animations=False, env={"ISIM_SHOT_SCALE": str(scale)})
    app.wait_view("id=back-5")
    frames = screen_frames(app.wait_still())
    boxes = [[round(a * scale) for a in frames[f"back-{i}"]] for i in range(6)]
    gaps = [(y + h, second[1]) for (_, y, _, h), second in zip(boxes, boxes[1:]) if y + h < second[1]]
    assert gaps, boxes
    x, y, w, h = boxes[0]
    def check():
        shot = app.wait_shot_still()
        column = x + w - 50 * scale
        def pixel(x, y):
            return shot.getpixel((x, y))[:3]
        list_colour = pixel(x // 2, y + h // 2)
        cell_colour = pixel(column, y + h // 2)
        assert list_colour != cell_colour
        for start, end in gaps:
            assert pixel(column, start - 1) == cell_colour == pixel(column, end)
            assert all(pixel(column, j) == list_colour for j in range(start, end)), (boxes, list_colour, cell_colour)
    check()
    app.tap((x + w / 2) / scale, (y + h / 2) / scale)
    app.wait_log(r"^row pressed 0$")
    check()
    assert app.quit() == 0


@pytest.mark.parametrize("device", ["iphone15", "iphonese"])
def test_nested_list_controls(launch, device):
    """Stacked labelled controls in a list use label height, retaining their native controls."""
    app = launch("SwiftUILayoutTest", args=["-page", "list-controls"], device=device, os_version="27", animations=False)
    app.wait_view("id=summary")
    tree = app.wait_still()
    frames = screen_frames(tree)
    for label, box in [("step-label", "step-box"), ("toggle-label", "toggle-box"), ("tall-label", "tall-toggle")]:
        assert frames[label][1::2] == frames[box][1::2], (label, frames)
    assert frames["outer-step"][3] == 32
    assert sorted(v.h for v in parse_views(tree) if v.cls.endswith("_SUIStepper")) == [32, 32]
    assert sorted(v.h for v in parse_views(tree) if v.cls.endswith("_SUISwitch")) == [28, 28]
    x, y, w, h = frames["step-box"]
    app.tap(x + w - 20, y + h / 2)
    app.wait_view("id=summary text=Value 2, 1")
    x, y, w, h = frames["toggle-box"]
    app.tap(x + w - 20, y + h / 2)
    app.wait_view("id=summary text=Value 2, 0")
    assert app.quit() == 0


def test_nested_toggle_height(launch):
    """The toggle takes its label's height from the inner scroll view, even when the switch is taller."""
    app = launch("SwiftUILayoutTest", args=["-page", "nested-toggle"], device="iphone15", os_version="26")
    app.wait_view(r"id=toggle")
    frames = screen_frames(app.wait_still())
    assert app.quit() == 0
    assert frames["label"][3] == pytest.approx(20, abs=0.5)
    assert frames["toggle"][3] == pytest.approx(20, abs=0.5)


@pytest.mark.os_matrix
def test_navigation_link_label_width(launch, ios):
    """A disclosure indicator takes space from the trailing end of a flexible label."""
    app = launch("SwiftUILayoutTest", args=["-page", "link-width"])
    app.wait_view(r"id=hidden-label")
    frames = screen_frames(app.wait_still())
    assert app.quit() == 0
    leading, _, width, _ = frames["ordinary-row"]
    disclosure = 22 if ios_major(ios) >= 26 else 20
    for label, reserved in [("link-label", disclosure), ("hidden-label", 0)]:
        x, _, w, _ = frames[label]
        assert (x, w) == pytest.approx((leading, width - reserved), abs=0.01), label


@pytest.mark.os_matrix
def test_lazy_grid_height(launch, ios):
    """Only the outer grid accounts for a fractional final point, even with a partial last row."""
    app = launch("SwiftUILayoutTest", args=["-page", "grid-height"], device="iphone15")
    app.wait_view("id=cell-3-4")
    frames = screen_frames(app.wait_still())
    assert app.quit() == 0
    for rows, pixels in [(2, 114 if ios_major(ios) >= 26 else 113), (3, 177)]:
        _, y, w, h = frames[f"grid-{rows}"]
        assert w == 100
        assert 3 * h == pytest.approx(pixels, abs=.01)
        for i in range(2 * rows - 1):
            _, top, _, height = frames[f"cell-{rows}-{i}"]
            assert 3 * (top - y) == pytest.approx((i // 2) * 64, abs=.01)
            assert 3 * height == pytest.approx(49, abs=.01)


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


@pytest.mark.os_matrix
@pytest.mark.parametrize("device, safe_top, width", [("iphonese", 20, 375), ("iphone15plus", 59, 430)])
def test_grouped_inline_bar(launch, ios, device, safe_top, width):
    """An inline bar leaves a section gap above the first card without moving the single-line title up."""
    app = launch("SwiftUILayoutTest", args=["-page", "bar-grouped", "-inline", "YES"], device=device)
    app.wait_view(r"id=first-card")
    tree = app.wait_still()
    assert app.quit() == 0
    glass = ios_major(ios) >= 26
    margin = 16 if glass and width < 414 else 20
    top = safe_top + (54 + 35 if glass else 44 + 18)
    assert about(screen_frames(tree)["first-card"], (margin, top, width - 2 * margin, None))
    views = parse_views(tree)
    bar = next(v for v in views if v.cls.endswith("_SUINavBar") and not v.hidden)
    title = next(v for v in views if v.text == "Saved" and not v.hidden)
    assert bar.y == safe_top and title.depth == bar.depth + 1
    assert bar.y + title.y + title.h / 2 == pytest.approx(safe_top + 22, abs=0.5)


@pytest.mark.parametrize("device, version, safe_top", [("iphonese", "26", 20), ("iphone15", "27", 59)])
def test_grouped_empty_subtitle(launch, device, version, safe_top):
    """An empty subtitle overrides the inner one without leaving a gap, including after a state change."""
    app = launch("SwiftUILayoutTest", args=["-page", "bar-grouped"], device=device, os_version=version)
    app.wait_view(r"id=first-card")
    before = screen_frames(app.wait_still())
    assert "isim-nav-subtitle" not in before
    assert before["first-card"][1] == pytest.approx(safe_top + 54 + 52, abs=0.5)
    app.tap_id("toggle-info")
    app.wait_view(r"id=isim-nav-subtitle text=Updated")
    shown = screen_frames(app.wait_still())
    assert shown["first-card"][1] - before["first-card"][1] == pytest.approx(19 + 1/3, abs=0.5)
    assert shown["search-field"] == before["search-field"]
    app.tap_id("toggle-info")
    app.wait_view(r"id=isim-nav-subtitle", gone=True)
    after = screen_frames(app.wait_still())
    assert after["first-card"] == before["first-card"] and after["search-field"] == before["search-field"]
    assert app.quit() == 0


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
    # The subtitle label fits its ink within the 361-point band. Measure
    # an independent label in the active font profile at the same weight.
    width = float(app.wait_log(r"^subtitle natural width ([0-9.]+)$").group(1))
    assert 0 < width < 361
    assert subtitle == pytest.approx((16, 158, width, 13 + 1/3), abs=0.01), "one place, whatever scrolls"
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
@pytest.mark.parametrize("device", ["iphone15", "iphonese"])
def test_toolbar_model(launch, device):
    """The item model points to the mounted content, including transparent and empty groups."""
    app = launch("SwiftUILayoutTest", args=["-page", "toolbar-model"], device=device, animations=False)
    app.wait_view("id=outer")
    for i, expanded in enumerate((True, False, True), start=1):
        if i > 1:
            app.tap_id("toggle-items")
            app.wait_view("id=outer", gone=not expanded)
        app.tap_id("inspect")
        model = app.wait_log(r"^model (.*)$", count=i).group(1)
        assert model == ("L PQ B,A XY,D true true" if expanded else "L PQ A XY false true")
        ids = [el.id for el in app.snapshot()]
        for name in ("lead", "inner", "outer", "bottom"):
            assert ids.count(name) == int(expanded or name in ("lead", "inner")), (name, ids)
    for name in ("lead", "inner", "outer", "bottom"):
        app.tap_id(name)
    app.wait_log(r"^hit D$")
    assert app.quit() == 0
    assert re.findall(r"^hit (.)$", app.log, re.M) == list("LABD")


@pytest.mark.os_matrix
@pytest.mark.parametrize("device,scale", [("iphone15", 3), ("iphonese", 2)])
def test_toolbar_highlight(launch, ios, device, scale):
    """Press multiplies the existing opacity. Repeated moves and releasing outside must preserve it."""
    app = launch("SwiftUILayoutTest", args=["-page", "toolbar-press"], device=device,
                 env={"ISIM_SHOT_SCALE": str(scale)})
    app.wait_tap_id("observe")
    app.wait_log(r"^observing$")
    assert app.wait_log(r"^native symbol (\w+)$").group(1) == ("true" if ios_major(ios) >= 26 else "false")
    frames = screen_frames(app.wait_still())
    before = app.wait_shot_still()
    levels = {"plain": 40, "faded": 60}
    for name in levels:
        x, y, w, h = frames[name]
        x, y = x + w / 2, y + h / 2
        app.drag(x, y, x + 1, y, 0.15)
        app.wait_log(rf"^press {name} up ")
        app.drag(x, y, x, y + 140, 0.15)
        app.wait_log(rf"^press {name} out ")
    after = app.wait_shot_still()
    assert app.quit() == 0
    for name, normal in levels.items():
        events = re.findall(rf"^press {name} (\w+) (\w+) (\d+)$", app.log, re.M)
        assert [phase for phase, _, _ in events if phase != "move"] == ["down", "up", "down", "out"]
        assert any(phase == "move" for phase, _, _ in events)
        for phase, highlighted, alpha in events:
            held = phase in ("down", "move")
            expected = ("true", normal // 4) if held else ("false", normal)
            assert (highlighted, int(alpha)) == expected, (name, phase, events)
        x, y, w, h = frames[name]
        box = tuple(round(v * scale) for v in (x, y, x + w, y + h))
        assert before.crop(box).tobytes() == after.crop(box).tobytes(), name
    assert re.findall(r"^hit (\w+)$", app.log, re.M) == ["plain", "faded"]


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


def test_mixed_spacing(launch):
    """The space between styled runs keeps its own kerning."""
    app = launch("SwiftUILayoutTest", args=["-page", "mixed-spacing"], device="iphone15", os_version="27")
    frames = screen_frames(app.wait_view("id=wide-gap"))
    shot = app.wait_shot_still()
    assert app.quit() == 0

    def red_start(key):
        x, y, w, h = frames[key]
        return next(i for i in range(int(w)) if any(
            (c := rgb(shot, x + i, y + j))[0] > 200 and max(c[1:3]) < 100 for j in range(int(h))))

    assert red_start("wide-gap") - red_start("plain-gap") == pytest.approx(8, abs=1)


def test_circle_frame(launch):
    """A circle occupies the inscribed square, including fills, clips and standalone or grouped glass."""
    app = launch("SwiftUILayoutTest", args=["-page", "circle-frame"], device="iphone15", os_version="27")
    frames = screen_frames(app.wait_view(r"id=capsule"))
    shot = app.wait_shot_still()
    assert app.quit() == 0
    for key in ("back", "fill", "clip", "capsule", "tall", "glass", "glass-pill", "erased", "grouped"):
        x, y, w, h = frames[key]
        assert sorted([w, h]) == [24, 96]
        def red(x, y):
            r, g, _ = rgb(shot, x, y)
            return r > 200 and g < 100

        assert red(x + w / 2, y + h / 2)
        assert red(x + w / 4, y + h / 2 if w > h else y + h / 4) == (key in ("capsule", "glass-pill"))


@pytest.mark.parametrize("device", ["iphone15", "iphonese"])
def test_list_button_ink(launch, device):
    """Automatic row icons inherit foreground. Explicit paint, tint and button styles remain independent."""
    app = launch("SwiftUILayoutTest", args=["-page", "list-button-ink"], device=device, os_version="27",
                 animations=False)
    app.wait_view("id=increment")
    frames = screen_frames(app.wait_still())

    def check(shot, dark):
        def ink(c):
            return min(c) > 220 if dark else max(c) < 35

        for key in ("increment", "wrapped", "plain"):
            assert count_px(shot, frames[key], ink) > 40, key
        for key in ("tint", "borderless", "override", "label-icon", "confirm", "outside"):
            assert count_px(shot, frames[key], lambda c: c[2] > 180 and c[0] < 80) > 12, key
        for key in ("paint", "inherited", "remove"):
            assert count_px(shot, frames[key], lambda c: c[0] > 180 and c[1] < 100) > 12, key

    check(app.wait_shot_still(), False)
    assert app.wait_for(id="increment", type="button", label="^Increment$").enabled
    assert not app.wait_for(id="locked", type="button").enabled
    app.tap_id("locked")
    assert "text=Count 0" in app.wait_still()
    app.tap_id("increment")
    app.wait_view("text=Count 1")
    app.send("appearance dark")
    check(app.wait_shot_still(), True)
    assert app.wait_for(id="increment", type="button", label="^Increment$").enabled
    x, y, w, h = frames["increment"]
    app.tap(x + w / 2, y + h / 2)
    app.wait_view("text=Count 2")
    x, y, w, h = frames["confirm"]
    app.tap(x + w + 30, y + h / 2)
    app.wait_view("text=Count 4")
    assert app.quit() == 0


def test_list_button_styles(launch):
    """Only automatic buttons use the list row's colour and full-width hit area."""
    app = launch("SwiftUILayoutTest", args=["-page", "styled-list"], device="iphone15", os_version="27")
    frames = screen_frames(app.wait_view(r"id=custom"))
    shot = app.wait_shot_still()
    assert count_px(shot, frames["plain"], lambda c: max(c) < 85) > 4
    for key in ("auto", "borderless"):
        assert count_px(shot, frames[key], lambda c: c[2] > 180 and c[0] < 100) > 4
    assert count_px(shot, frames["bordered"], lambda c: c[2] > 180 and c[0] < 100) > 100
    assert count_px(shot, frames["custom"], lambda c: c[0] > 180 and c[1] < 100) > 4
    x, y, w, h = frames["plain"]
    app.tap(340, y + h / 2)
    app.tap(340, frames["auto"][1] + frames["auto"][3] / 2)
    app.wait_log(r"^hit automatic$")
    assert "hit plain" not in app.log
    for key in ("plain", "borderless", "bordered", "custom"):
        x, y, w, h = frames[key]
        app.tap(x + w / 2, y + h / 2)
        app.wait_log(f"^hit {key}$")
    assert app.quit() == 0


@pytest.mark.parametrize("device", ["iphone15", "iphonese"])
def test_navigation_destination_live_state(launch, device):
    """A pushed NavigationLink destination refreshes from parent state and preserves swipe/pop behavior."""
    app = launch("SwiftUILayoutTest", args=["-page", "nav-destination-live"], device=device, os_version="27", animations=False)
    app.wait_tap_id("nav-inline-row-1")
    app.wait_view(r"id=nav-inline-title text=Printmaking")
    app.wait_view(r"text=Follow class")
    app.wait_tap_id("nav-inline-follow")
    tree = app.wait_view(r"text=Following")
    assert "text=Saved: Printmaking" in tree
    app.wait_tap_id("nav-inline-follow")
    app.wait_view(r"text=Follow class")
    app.wait_tap_id("nav-inline-follow")
    app.wait_view(r"text=Following")
    # Cancelled edge swipe keeps the pushed destination interactive and live.
    app.drag(2, 340, 50, 340, 0.25)
    app.wait_still()
    app.wait_tap_id("nav-inline-follow")
    app.wait_view(r"text=Follow class")
    # Completed edge swipe pops back to root.
    app.drag(2, 340, 320, 340, 0.4)
    app.wait_view(r"id=nav-inline-title", gone=True)
    # Removing the source row while its destination is pushed keeps the level alive until popped.
    app.wait_tap_id("nav-inline-row-0")
    app.wait_view(r"id=nav-inline-title text=Pottery")
    app.wait_tap_id("nav-inline-hide")
    app.wait_still()
    assert "id=nav-inline-title text=Pottery" in app.view_dump()
    app.wait_tap_id("isim-nav-back")
    app.wait_view(r"id=nav-inline-title", gone=True)
    assert app.quit() == 0


@pytest.mark.parametrize("device", ["iphone15", "iphonese"])
def test_navigation_destination_nested_and_reuse(launch, device):
    """Parent updates keep child-local state and identity, cascade to nested pushes, and reset on pop/reuse."""
    app = launch("SwiftUILayoutTest", args=["-page", "nav-destination-live"], device=device, os_version="27", animations=False)
    app.wait_tap_id("nav-child-row-0")
    app.wait_view(r"id=nav-child-title text=Pottery")
    app.wait_view(r"id=nav-child-local text=Local 0")
    app.wait_view(r"id=nav-child-appears text=Appears 1")
    app.wait_tap_id("nav-child-inc")
    app.wait_view(r"id=nav-child-local text=Local 1")
    app.wait_tap_id("nav-child-inc")
    app.wait_view(r"id=nav-child-local text=Local 2")
    # Live parent update preserves child-local state and view identity.
    app.wait_tap_id("nav-child-follow")
    tree = app.wait_view(r"text=Following")
    assert "id=nav-child-local text=Local 2" in tree
    assert "id=nav-child-appears text=Appears 1" in tree
    # Nested push observes live updates from both root and intermediate levels while keeping leaf state.
    app.wait_tap_id("nav-child-push-leaf")
    app.wait_view(r"id=nav-leaf-parent-local text=ParentLocal 2")
    app.wait_tap_id("nav-leaf-bump-leaf")
    app.wait_view(r"id=nav-leaf-local text=Leaf 1")
    app.wait_tap_id("nav-leaf-bump-parent")
    app.wait_view(r"id=nav-leaf-parent-local text=ParentLocal 12")
    app.wait_tap_id("nav-leaf-follow")
    app.wait_view(r"text=Follow class")
    app.wait_tap_id("nav-leaf-bump-note")
    tree = app.wait_view(r"id=nav-leaf-note text=Note v1")
    assert "id=nav-leaf-local text=Leaf 1" in tree
    # Dismissing leaf returns to child with updated parent/child state and preserved identity.
    app.wait_tap_id("nav-leaf-dismiss")
    app.wait_view(r"id=nav-leaf-local", gone=True)
    tree = app.wait_view(r"id=nav-child-local text=Local 12")
    assert "id=nav-child-appears text=Appears 1" in tree
    assert "id=nav-child-note text=Note v1" in tree
    app.wait_tap_id("nav-child-follow")
    app.wait_view(r"text=Following")
    app.wait_tap_id("nav-child-dismiss")
    app.wait_view(r"id=nav-child-title", gone=True)
    # Reused destination on a different row starts with fresh child-local state and its own parent state.
    app.wait_tap_id("nav-child-row-2")
    tree = app.wait_view(r"id=nav-child-title text=Weaving")
    assert "id=nav-child-local text=Local 0" in tree
    assert "id=nav-child-appears text=Appears 1" in tree
    assert "text=Follow class" in tree
    app.wait_tap_id("isim-nav-back")
    app.wait_view(r"id=nav-child-title", gone=True)
    # Returning to the first row resets child-local state while reflecting updated parent state.
    app.wait_tap_id("nav-child-row-0")
    tree = app.wait_view(r"id=nav-child-title text=Pottery")
    assert "id=nav-child-local text=Local 0" in tree
    assert "id=nav-child-appears text=Appears 1" in tree
    assert "text=Following" in tree
    app.wait_tap_id("isim-nav-back")
    app.wait_view(r"id=nav-child-title", gone=True)
    assert app.quit() == 0


@pytest.mark.parametrize("device", ["iphone15", "iphonese"])
def test_swipe_competition(launch, device):
    """The edge swipe cancels a waiting custom recognizer, including when the pop is abandoned."""
    app = launch("SwiftUILayoutTest", args=["-page", "swipe-competition"], device=device,
                 os_version="27", animations=True)
    app.wait_tap_id("open-drag")
    app.wait_view("id=track-drag")
    app.wait_still()
    for i in range(2):
        app.drag(120, 310, 230, 310, 0.4)
        app.wait_log(r"^drag finished$", count=i + 1)
        app.wait_log(r"^received end true$", count=i + 1)
        app.drag(3, 310, 56 if i == 0 else 320, 310, 0.65, hold=0.35)
        app.wait_log(r"^yielded true 1$", count=i + 1)
        if i == 0:
            app.wait_shot_still()
    app.wait_view("id=track-drag", gone=True)
    assert app.quit() == 0
    assert app.count(r"^drag finished$") == 2
    assert app.count(r"^yielded") == 2
    assert not app.count(r"^stale gesture")


@pytest.mark.parametrize("method", ["flag", "item"])
def test_swipe_declined_pop(launch, method):
    """The binding refuses two dismissal requests. Each time the detail should fill the screen again."""
    app = launch("SwiftUILayoutTest", args=["-page", "decline-" + method], device="iphone15",
                 os_version="27", animations=True)
    app.wait_tap_id("present-detail")
    app.wait_view("id=kept-detail")
    app.wait_still()
    def strip(img):
        return img.crop((10, img.height // 2, img.width - 10, img.height // 2 + 4)).tobytes()
    full = strip(app.wait_shot_still())
    for n in (1, 2):
        app.drag(3, 400, 305, 400, 0.4)
        app.wait_log(rf"^asked {method} true$", count=n)
        app.wait_shot(lambda img: strip(img) == full, what="detail fills screen again")
        assert strip(app.wait_shot_still()) == full
    assert app.quit() == 0
    assert app.count(r"^asked ") == 2


def test_toolbar_presented_content(launch):
    """An ordinary disabled symbol in a sheet looks the same for both presentation sources."""
    app = launch("SwiftUILayoutTest", args=["-page", "from-toolbar"], device="iphone15",
                 os_version="27", animations=False)
    samples = []
    for ident in ("body-open", "bar-open"):
        app.wait_tap_id(ident)
        app.wait_view("id=panel-star")
        x, y, w, h = screen_frames(app.wait_still())["panel-star"]
        img = app.wait_shot_still()
        scale = img.width / 393
        sample = img.crop(tuple(round(k * scale) for k in (x, y, x + w, y + h)))
        assert sample.getcolors(maxcolors=2) is None  # at least three colours in the symbol
        samples.append(sample.tobytes())
        app.tap_id("panel-close")
        app.wait_view("id=panel-star", gone=True)
    assert app.quit() == 0
    assert samples[0] == samples[1]


@pytest.mark.parametrize("scale", [1, 2, 3])
def test_gradient_boundary(launch, scale):
    """A nearly opaque stop and a small colour excursion should not switch interpolation curves."""
    app = launch("SwiftUILayoutTest", args=["-page", "color-boundary"], device="iphone15", os_version="27",
                 env={"ISIM_SHOT_SCALE": str(scale)})
    app.wait_view("id=almost-sharp")
    frames = screen_frames(app.wait_still())
    shot = app.wait_shot_still()
    assert app.quit() == 0

    def row(name):
        x, y, w, h = frames[name]
        return [rgb(shot, round(x * scale) + i, round((y + h / 2) * scale))
                for i in range(2, round(w * scale) - 2)]

    for pair in (("opaque-tone", "almost-opaque"), ("opaque-tone", "almost-white"), ("sharp", "almost-sharp")):
        a, b = map(row, pair)
        assert len(a) == len(b) and len(a) > 240 and a[-1][0] - a[0][0] > 200
        peak = max(abs(u - v) for x, y in zip(a, b) for u, v in zip(x, y))
        assert peak <= 2, (pair, peak)

    # A short axis, the opacity of a single stop and the opacity of
    # the entire ramp should all approach the same saturated curve.
    for pair in (("opaque-green", "fading-green"), ("opaque-green", "fading-blue"), ("short-axis", "long-axis")):
        a, b = map(row, pair)
        assert len(a) == len(b) and len(set(a)) > 30 and len(set(b)) > 30
        peak = max(abs(u - v) for x, y in zip(a, b) for u, v in zip(x, y))
        assert peak <= 2, (pair, peak)


@pytest.mark.parametrize("explicit", [False, True])
def test_toolbar_sheet_style(launch, explicit):
    """A presentation keeps modifiers intentionally provided by the app, including bar-sized overrides."""
    page = "explicit-style" if explicit else "inherited-style"
    app = launch("SwiftUILayoutTest", args=["-page", page], device="iphone15", os_version="27", animations=False)
    for index in range(2):
        app.wait_tap_id("style-open")
        dump = app.wait_view("id=style-close")
        expected = "false true false true" if explicit else "true false true false"
        app.wait_log(r"^sheet-style " + expected, count=index + 1)
        assert ("text=Visible at default" in dump) != explicit
        app.tap_id("style-close")
        app.wait_view("id=style-close", gone=True)
    assert app.quit() == 0
