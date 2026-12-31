"""Exercise host.c internals against the runtime objects from the build."""
import os
import subprocess
from pathlib import Path

import pytest

from isimtest import ROOT


@pytest.fixture(scope="module")
def renderer(tmp_path_factory):
    with pytest.MonkeyPatch.context() as mp:
        mp.syspath_prepend(str(ROOT))
        from buildlib.graph import Ctx, host_flags, host_sources

    ctx = Ctx(str(ROOT))
    flags, libs = host_flags()
    cc = [ctx.cc, "-O1", "-std=gnu11", "-Iruntime", *flags]
    objects = [ROOT / "out/obj/host" / (Path(src).name + ".o") for src in host_sources(ctx)
               if src not in ("runtime/host.c", "runtime/loader.c")]
    # Each driver includes host.c and supplies main. Keep the rest of the loader.
    loader = tmp_path_factory.mktemp("renderer") / "loader.o"
    subprocess.run([*cc, "-Dmain=loader_main", "-c", "runtime/loader.c", "-o", loader], cwd=ROOT, check=True)
    return cc, [loader, *objects, *libs]


@pytest.mark.slow
@pytest.mark.parametrize("name", ["blur", "clip", "composite", "glass", "redraw", "symbols", "text"])
def test_renderer(renderer, name, tmp_path, device_data):
    cc, link = renderer
    exe = tmp_path / "bin" / name
    exe.parent.mkdir()
    if name == "symbols":
        # The driver answers for the operator that host_image.c asks for.
        image = tmp_path / "host_image.o"
        subprocess.run([*cc, "-Dcairo_get_operator=symbols_get_operator", "-c", "runtime/host_image.c", "-o", image], cwd=ROOT, check=True)
        link = [image if Path(o).name == "host_image.c.o" else o for o in link]
        assert image in link
    subprocess.run([*cc, f"tests/host/renderer/{name}.c", *link, "-o", exe], cwd=ROOT, check=True)
    fonts = ROOT / "out/share/fonts"
    env = {k: v for k, v in os.environ.items() if not k.startswith("ISIM_")}
    env.update(TMPDIR=str(tmp_path), ISIM_DATA=str(device_data), TEST_FONT_DIR=str(fonts), ISIM_OS_VERSION="26.0")
    if name == "text":
        # Verify both font discovery relative to the executable and the fallback.
        subprocess.run([exe], env=dict(env, EXPECT_UI_FACES="0"), check=True)
        (tmp_path / "share").mkdir()
        (tmp_path / "share/fonts").symlink_to(fonts)
        env["EXPECT_UI_FACES"] = "1"
    subprocess.run([exe], env=env, check=True)
    if name in ("clip", "composite", "glass"):
        # Early iOS 27 shades the inner rim. Sweep each style once.
        subprocess.run([exe], env=dict(env, ISIM_OS_VERSION="27.0"), check=True)
    if name == "glass":
        # The rim returns to the iOS 26 profile at 27.3.1. Check both sides of that boundary.
        for version in ("27.3.0", "27.3.1"):
            subprocess.run([exe, "--rim-only"], env=dict(env, ISIM_OS_VERSION=version), check=True)
