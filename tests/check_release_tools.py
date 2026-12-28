"""Exercise the same adventure launchers and export commands as the packaged editor."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
from unittest.mock import patch

from check_integrity import editor


def expect_error(message, command, *args, **kwargs):
    try:
        command(*args, **kwargs)
    except RuntimeError as err:
        assert message in str(err), err
    else:
        raise AssertionError((message, args))


def launch(work):
    with editor(work) as studio:
        call = studio.call
        call("project.create", path="Hôtel du Roi", example="king")
        for from_room in (False, True):
            assert "view" in call("adventure.king", operation="play", fromRoom=from_room, keys=["enter"])
        assert call("adventure.king", operation="font")["font"]
        first = call("adventure.king", operation="cinematics")["sequences"][0]
        assert call("adventure.king", operation="cinematics", sequenceId=first["id"], atMs=120)["previewPng"]
        for _ in range(2):
            assert studio.edit("adventure.king", operation="debug", action="start")["active"]
            assert list(work.glob("studio-python-*/player.py"))
            assert not studio.edit("adventure.king", operation="debug", action="stop")["active"]
            assert not list(work.glob("studio-python-*"))
        checked = call("build.check")
        assert checked["compiled"] and "Player .mpy" in call("build.output")["report"]
        built = call("build.package", path="Adventure.zip")
        assert built["compiled"] and checked["moduleBytes"] == built["moduleBytes"]
        saved = (work/"Adventure.zip").read_bytes()
        expect_error("ZIP", call, "build.package", path="Adventure.zip")
        assert (work/"Adventure.zip").read_bytes() == saved


def unavailable(work, broken):
    tools = work/"tools"
    tools.mkdir()
    if broken:
        for name in ("python3", "python", "mpy-cross"):
            tool = tools/name
            tool.write_text("#!/bin/sh\necho 'test tool failure' >&2\nexit 1\n")
            tool.chmod(0o700)
    with patch.dict(os.environ, PATH=str(tools), HOME=str(work), TMPDIR=str(work)):
        subprocess.run([sys.argv[1], "--check-install"], check=True, timeout=20)
        with editor(work) as studio:
            call = studio.call
            call("project.create", path="Blank", preset="adventure")
            manifest = next(work.rglob("*.picoproject"))
            original = manifest.read_bytes()
            for op in ("play", "font"):
                expect_error("Python 3", call, "adventure.king", operation=op)
            expect_error("mpy-cross", call, "build.check")
            assert "mpy-cross" in call("build.output")["report"]
            expect_error("mpy-cross", call, "build.package", path="Missing.zip")
            assert not (work/"Missing.zip").exists() and manifest.read_bytes() == original
            assert not list(work.glob("studio-python-*"))
            call("project.create", path="Mixed", preset="tiles")
            if broken:
                expect_error("mpy-cross", call, "build.package", path="Fallback.zip")
                assert not (work/"Fallback.zip").exists()
            else:
                assert not call("build.package", path="Fallback.zip")["compiled"]


if __name__ == "__main__":
    if not shutil.which("mpy-cross"):
        sys.exit("Install mpy-cross on PATH for the release checks.")
    with tempfile.TemporaryDirectory(prefix="Studio Prüffall ") as folder:
        with patch.dict(os.environ, TMPDIR=folder, TMP=folder, TEMP=folder, QT_QPA_PLATFORM="offscreen"):
            launch(Path(folder))
    # Windows needs Qt DLLs on PATH. macOS also searches Homebrew outside PATH.
    # The AppImage launcher itself needs shell utilities.
    if sys.platform.startswith("linux") and "--packaged" not in sys.argv:
        for broken in (False, True):
            with tempfile.TemporaryDirectory() as folder:
                unavailable(Path(folder), broken)
    print("Adventure playback, font, scrubbing, debug restart, cleanup and package checks passed")
