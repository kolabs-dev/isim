"""Opt-in guest build, tested with SDL 3.4.22. Pass an unmodified source tree in SDL3_SOURCE_DIR.
Only the UIKit video and input paths are exercised. SDL is compiled for the simulator, independently
of the Linux SDL library used by the host runtime.
"""
import os
import plistlib
import subprocess
from pathlib import Path

import pytest

from isimtest import App, ISIM

HERE = Path(__file__).parent


def test_sdl3(tmp_path):
    if not os.environ.get("SDL3_SOURCE_DIR"):
        pytest.skip("set SDL3_SOURCE_DIR to an SDL 3.4.22 source tree")
    root = Path(os.environ["SDL3_SOURCE_DIR"]).resolve()
    src = root / "src"
    dirs = """. atomic audio audio/dummy camera camera/dummy core cpuinfo dialog dialog/dummy events
              filesystem filesystem/dummy gpu haptic haptic/dummy hidapi io io/generic joystick joystick/dummy
              libm loadso/dlopen locale locale/dummy main misc misc/dummy power process process/dummy render
              render/software sensor sensor/dummy stdlib storage storage/generic thread thread/generic time
              timer timer/unix tray tray/dummy video video/dummy video/yuv2rgb""".split()
    sources = [f for d in dirs for f in sorted((src / d).glob("*.c"))]
    sources += sorted(src.glob("main/ios/*.m")) + sorted(src.glob("video/uikit/*.m"))
    bundle = tmp_path / "Touch.app"
    bundle.mkdir()
    scene = {"UISceneDelegateClassName": "SDLUIKitSceneDelegate", "UISceneConfigurationName": "SDLSceneConfiguration"}
    info = {"CFBundleExecutable": "Touch", "CFBundleIdentifier": "dev.isim.tests.touch", "CFBundlePackageType": "APPL",
            "UIDeviceFamily": [1, 2], "UIApplicationSceneManifest": {
                "UISceneConfigurations": {"UIWindowSceneSessionRoleApplication": [scene]}}}
    (bundle / "Info.plist").write_bytes(plistlib.dumps(info))
    subprocess.run([ISIM, "cc", "-I", HERE, "-I", root / "include", "-I", src, "-I", root / "include/build_config",
                    *sources, HERE / "main.m", "-Wl,-dead_strip", "-framework", "Foundation", "-framework", "UIKit",
                    "-framework", "CoreGraphics", "-framework", "GameController", "-framework", "QuartzCore",
                    "-framework", "Metal", "-o", bundle / "Touch"], check=True, cwd=tmp_path)
    for device, width, height in [("iphone15", 393, 852), ("ipadpro13", 1032, 1376)]:
        with App(bundle, device=device) as app:
            app.wait_log(rf"SDL 3\d+ uikit {width}x{height}")
            app.wait_shot(lambda im: im.getpixel((120, 222)) == (0, 0, 255))
            app.tap(120, 222)
            for event in ("down", "up"):
                match = app.wait_log(rf"finger {event} ([0-9.]+) ([0-9.]+)")
                assert abs(float(match[1]) * width - 120) < 0.1
                assert abs(float(match[2]) * height - 222) < 0.1
            app.wait_shot(lambda im: im.getpixel((120, 222)) == (255, 128, 0))
            assert app.quit() == 0
