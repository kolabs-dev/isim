"""UIBezierPath's rounded rects: UIKitPathsTest.app checks that the corners of bezierPathWithRoundedRect:cornerRadius: ease
into their edges as far as there is room, where Core Graphics' own are arcs, and that a layer's shadow radius
is the sigma of its blur."""
from isimtest import need_apps, selftest


def test_uikit_paths(device_data):
    need_apps("UIKitPathsTest")
    selftest("UIKitPathsTest", data=device_data)
