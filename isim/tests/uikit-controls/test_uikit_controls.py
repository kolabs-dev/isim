"""Offscreen UIKit controls (UIKitControlsTest.app): a label's properties set after its attributed text, the sides
a button's image and title and a progress view's bar are on in either layout direction, a segmented control's
sizes, per-segment state and momentary taps, a disabled stepper sign, a presenter's tint after sheet dismissal and a
large title and its subtitle view inside the bar while it collapses (iOS 26 on)."""
import pytest
from isimtest import need_apps, selftest


@pytest.mark.os_matrix
def test_uikit_controls(device_data, ios):
    need_apps("UIKitControlsTest")
    selftest("UIKitControlsTest", data=device_data, os_version=ios[0],
             env={"ISIM_DEVICE": ios[1] or "iphone16pro"})


def test_controls_at_2x(device_data):
    need_apps("UIKitControlsTest")
    selftest("UIKitControlsTest", data=device_data, os_version="27", env={"ISIM_DEVICE": "iphonese"})
