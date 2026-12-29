"""Opt-in guest build, tested with SDL 3.4.22. Pass an unmodified source tree in SDL3_SOURCE_DIR.
Build SDL's Xcode project for the simulator and exercise UIKit input and OpenGL ES presentation.
"""
import os
import plistlib
import re
import subprocess
from pathlib import Path

import pytest

from isimtest import App, ISIM, run_app

HERE = Path(__file__).parent


def test_sdl3(tmp_path, monkeypatch):
    if not os.environ.get("SDL3_SOURCE_DIR"):
        pytest.skip("set SDL3_SOURCE_DIR to an SDL 3.4.22 source tree")
    root = Path(os.environ["SDL3_SOURCE_DIR"]).resolve()
    project = root / "Xcode/SDL/SDL.xcodeproj"
    bundle = tmp_path / "Touch.app"
    bundle.mkdir()
    scene = {"UISceneDelegateClassName": "SDLUIKitSceneDelegate", "UISceneConfigurationName": "SDLSceneConfiguration"}
    info = {"CFBundleExecutable": "Touch", "CFBundleIdentifier": "dev.isim.tests.touch", "CFBundlePackageType": "APPL",
            "UIDeviceFamily": [1, 2], "UIApplicationSceneManifest": {
                "UISceneConfigurations": {"UIWindowSceneSessionRoleApplication": [scene]}}}
    (bundle / "Info.plist").write_bytes(plistlib.dumps(info))
    frameworks = bundle / "Frameworks"
    subprocess.run([ISIM, "build", "-project", project, "-target", "SDL3", "-configuration", "Release",
                    "-o", tmp_path / "build"], check=True, cwd=tmp_path)
    frameworks.mkdir()
    (tmp_path / "build/SDL3.framework").rename(frameworks / "SDL3.framework")
    cc = [ISIM, "cc", "-I", root / "include", "-F", frameworks, "-framework", "SDL3",
          "-Wl,-rpath,@executable_path/Frameworks"]
    subprocess.run([*cc, HERE / "main.m", "-o", bundle / "Touch"], check=True, cwd=tmp_path)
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

    # Exercise SDL's own Core Audio tests, including their worker threads and callback run loops.
    tests = [*sorted(root.glob("src/test/*.c")), *sorted(root.glob("test/testautomation*.c"))]
    subprocess.run([*cc, "-I", root / "src", "-I", root / "include/build_config", "-I", root / "test",
                    *tests, "-o", bundle / "TestAutomation"], check=True, cwd=tmp_path)
    info["CFBundleExecutable"] = "TestAutomation"
    (bundle / "Info.plist").write_bytes(plistlib.dumps(info))
    monkeypatch.delenv("SDL_AUDIO_DRIVER", raising=False)
    run = run_app(str(bundle.with_suffix("")), script="quit", data=tmp_path / "device",
                  args=["--filter", "Audio", "--seed", "ABCD1234"])
    assert run.returncode == 0 and "got: coreaudio" in run.output, run.output[-2000:]
    assert re.search(r"Run Summary: Total=[1-9]\d* Passed=[1-9]\d* Failed=0 ", run.output), run.output[-2000:]
