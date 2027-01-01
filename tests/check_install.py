"""Run Studio's on-device installer against an isolated SD card and upload."""
import contextlib
import hashlib
import io
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
from unittest.mock import patch


def run(script, card, upload, **inputs):
    # Redirect both mount points, retaining the relative paths chosen by the installer.
    code = script.replace('"/sd/', '"' + card.as_posix() + '/').replace(
        '"/remote/', '"' + upload.as_posix() + '/')
    board = SimpleNamespace(BOARD_ID=1, BOARD_PICOCALC_PICO_2W=1)
    storage = SimpleNamespace(Storage=lambda: SimpleNamespace(mount_vfs=lambda: True))
    modules = {"picoware.system.boards": board, "picoware.system.storage": storage}
    with patch.dict(sys.modules, modules), patch("os.sync", create=True), patch.object(
            sys, "implementation", SimpleNamespace(_mpy=6, **vars(sys.implementation))):
        exec(code, inputs)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def check(root):
    script = (Path(__file__).resolve().parents[1] / "scene/install_app.py").read_text()
    card = root / "sd"
    card.mkdir()
    data = b"game" * 2048
    upload = root / "game.bin"
    upload.write_bytes(data)
    old = card / "picoware/apps/Game_Test.py"
    game = old.parent / "games" / old.name
    backup = old.with_suffix(".py.studio-previous")

    assets = b"rooms" * 2048
    sidecar = game.with_suffix(".dat")
    (root / "data.bin").write_bytes(assets)

    def identity(ext, player, records):
        return digest((ext+digest(player)+(digest(records) if records else "")).encode())

    def install(approved="", legacy="", ext=".py"):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            run(script, card, root, APP_NAME="Game_Test", EXPECTED=identity(ext,data,assets),
                MODULE_HASH=digest(data), DATA_HASH=digest(assets), EXT=ext,
                APPROVED=approved, LEGACY_APPROVED=legacy)
        return output.getvalue().strip().splitlines()[-1]

    success = "STUDIO_VERIFIED " + identity(".py",data,assets)
    # First install lost power after publishing the data, before the module.
    game.parent.mkdir(parents=True)
    sidecar.write_bytes(assets)
    staged = game.with_suffix(".py.studio-new")
    staged.write_bytes(b"partial")
    assert install().startswith("STUDIO_CONFLICT ") and sidecar.read_bytes() == assets
    staged.write_bytes(data)
    assert install() == success and game.read_bytes() == data and not old.exists()
    assert install() == success
    game.write_bytes(b"existing")
    old.write_bytes(b"legacy")
    previous, existing = digest(b"legacy"), identity(".py",b"existing",assets)
    assert install() == "STUDIO_LEGACY " + previous
    assert install(legacy=previous) == "STUDIO_CONFLICT " + existing
    assert game.read_bytes() == b"existing" and old.read_bytes() == b"legacy"
    old.write_bytes(b"changed")
    assert install(existing, previous).startswith("STUDIO_ERROR ")
    old.write_bytes(b"legacy")
    upload.write_bytes(b"bad transfer")
    assert install(existing, previous).startswith("STUDIO_ERROR ")
    assert old.read_bytes() == b"legacy" and game.read_bytes() == b"existing"
    upload.write_bytes(data)
    save = game.with_suffix(".sav")
    save.write_bytes(b"checkpoint")
    sidecar.write_bytes(b"prior data")
    existing = identity(".py", b"existing", b"prior data")
    from os import rename

    def fail_legacy(source, target):
        if source == str(old):
            raise OSError("legacy rename failed")
        rename(source, target)

    with patch("os.rename", fail_legacy):
        assert "legacy rename failed" in install(existing, previous)
    assert old.read_bytes() == b"legacy" and not backup.exists()
    assert game.read_bytes() == b"existing" and sidecar.read_bytes() == b"prior data"
    assert not list(game.parent.glob("*.studio-*"))

    def fail_write(path, mode):
        if str(path).endswith(".dat.studio-new"):
            raise OSError(28, "No space left")
        return io.open(path, mode)

    with patch("builtins.open", fail_write):
        assert "No space left" in install(existing, previous)
    assert game.read_bytes() == b"existing" and sidecar.read_bytes() == b"prior data"
    assert not list(game.parent.glob("*.studio-*"))
    assert install(existing, previous) == success
    assert save.read_bytes() == b"checkpoint"
    assert backup.read_bytes() == b"legacy" and not old.exists()
    assert game.read_bytes() == data and install() == success
    assert sidecar.read_bytes() == assets
    sidecar.write_bytes(b"changed")
    changed = identity(".py",data,b"changed")
    assert install() == "STUDIO_CONFLICT " + changed
    assert install(approved=existing).startswith("STUDIO_ERROR ")
    assert sidecar.read_bytes() == b"changed"
    (root/"data.bin").write_bytes(b"bad")
    assert install(approved=changed).startswith("STUDIO_ERROR ")
    assert sidecar.read_bytes() == b"changed" and game.read_bytes() == data
    (root/"data.bin").write_bytes(assets)

    # A failed final rename must restore both original files.
    def fail_commit(source, target):
        if source.endswith(".mpy.studio-new"):
            raise OSError("SD failure")
        rename(source, target)
    with patch("os.rename", fail_commit):
        assert install(approved=changed,ext=".mpy").startswith("STUDIO_ERROR ")
    assert sidecar.read_bytes() == b"changed" and game.read_bytes() == data
    def interrupted(source, target):
        if source.endswith(".mpy.studio-new"):
            raise KeyboardInterrupt
        rename(source, target)
    with patch("os.rename", interrupted):
        try:
            install(approved=changed, ext=".mpy")
        except KeyboardInterrupt:
            pass
        else:
            raise AssertionError("Interrupted upload reported success")
    assert sidecar.read_bytes() == b"changed" and game.read_bytes() == data
    assert not list(game.parent.glob("*.studio-*"))
    assert save.read_bytes() == b"checkpoint"
    sidecar.unlink()
    original = identity(".py",data,None)
    assert install(ext=".mpy") == "STUDIO_CONFLICT " + original
    assert install(approved=original, ext=".mpy") == "STUDIO_VERIFIED " + identity(".mpy",data,assets)
    assert not game.exists() and game.with_suffix(".mpy").read_bytes() == data and sidecar.read_bytes() == assets
    assert not list(game.parent.glob("*.studio-*"))
    # Device Play must reject a stale data file or a competing source module.
    play = (Path(__file__).resolve().parents[1] / "scene/device_play.py").read_text()
    verify = play[play.index("def verify("):play.index("def capture(")].replace('"/sd/', '"'+card.as_posix()+'/')
    env = dict(APP="Game_Test", EXT=".mpy", MODULE_HASH=digest(data), DATA_HASH=digest(assets),
               sys=sys, hashlib=hashlib)
    exec(verify, env)
    vm = SimpleNamespace(storage=SimpleNamespace(exists=lambda p:(card / p).exists()))
    env["verify"](vm)
    for path in (game, sidecar):
        path.write_bytes(b"stale")
        try:
            env["verify"](vm)
        except ValueError:
            pass
        else:
            raise AssertionError(path)
        path.unlink()
    sidecar.write_bytes(assets)

    # Interrupted replacement, after promoting only the data.
    module = game.with_suffix(".mpy")
    module.rename(str(module)+".studio-old")
    sidecar.rename(str(sidecar)+".studio-old")
    sidecar.write_bytes(b"interrupted")
    assert install(ext=".mpy") == "STUDIO_VERIFIED " + identity(".mpy",data,assets)
    assert module.read_bytes()==data and sidecar.read_bytes()==assets
    old.write_bytes(b"another")
    assert install().startswith("STUDIO_ERROR ")
    assert backup.read_bytes() == b"legacy" and old.read_bytes() == b"another"


def interrupted_route():
    # Simulate a disconnect after an in-memory write and before a checkpoint.
    source = (Path(__file__).resolve().parents[1] / "scene/route_player.py").read_text()
    env = {}
    exec(source, env)
    env["time"] = SimpleNamespace(ticks_ms=lambda: 23, ticks_add=lambda a,b: a+b)
    game = SimpleNamespace()
    persistent = {"slot": ["untouched"]}
    game.ticks_ms, game._read_save, game._write_save = original = (
        env["time"].ticks_ms, persistent.__getitem__, persistent.__setitem__)
    def start(vm):
        try:
            game._read_save("slot")
            raise AssertionError("Used persistent progress")
        except OSError:
            pass
        game._write_save("slot", ["temporary"])
        return True

    def disconnect(vm, event):
        assert game._read_save("slot") == ["temporary"] and game.ticks_ms() == 10075
        raise OSError("disconnected")

    stopped = []
    game.start, game.run, game.stop = start, disconnect, stopped.append
    try:
        env["replay_route"](True, game, bytes([5,75,1,1]))
        raise AssertionError("Accepted an incomplete run")
    except OSError as error:
        assert str(error) == "disconnected"
    assert stopped == [True] and persistent == {"slot": ["untouched"]}
    assert (game.ticks_ms, game._read_save, game._write_save) == original


def route_profile():
    source = (Path(__file__).resolve().parents[1] / "scene/route_profile.py").read_text()
    elapsed = iter(range(0, 1000, 10))
    blocks = []
    env = dict(json=json, time=SimpleNamespace(ticks_us=lambda: next(elapsed), ticks_diff=lambda a,b:a-b),
               gc=SimpleNamespace(mem_free=lambda: 40000, collect=lambda: None),
               print=lambda tag, data: blocks.append(json.loads(data)))
    exec(source, env)
    profile = env["RouteProfile"]()
    game = SimpleNamespace()
    for key in ("_input", "_rules", "_read_frame", "_paint_platform", "_paint_flight",
                "_draw_hud", "_tile_swap", "_tile_collect", "_read_tone", "collect"):
        setattr(game, key, lambda: None)
    def draw():
        game._read_frame()
        game.collect()
        raise OSError("disconnected")
    game._draw = draw
    before = vars(game).copy()
    try:
        profile.attach(game)
        game._draw()
    except OSError as error:
        assert str(error) == "disconnected"
    finally:
        profile.detach(game)
    assert vars(game) == before and not profile.originals
    for i in range(50):
        profile.tick(i, i == 49)
    assert [b["first"] for b in blocks] == [0, 24, 48]
    assert [len(b["us"]) for b in blocks] == [24, 24, 2]
    assert blocks[0]["costs"] == [0, 0, 10, 30, 0, 0, 0, 0, 10, 0]
    assert blocks[0]["collections"] == blocks[0]["misses"] == 1
    assert blocks[0]["maxGcUs"] == 10 and "freeBytes" not in blocks[0]
    assert blocks[-1]["freeBytes"] == 40000 and blocks[-1]["probeGcUs"] == 10
    assert not any(blocks[-1]["costs"]) and not blocks[-1]["misses"]


if __name__ == "__main__":
    interrupted_route()
    route_profile()
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
