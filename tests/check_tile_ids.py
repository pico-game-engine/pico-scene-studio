"""Verify byte art layers across the editor, saved project, package and PicoCalc player."""
import base64
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "examples"))
from play_examples import Studio


def verify(s, work):
    s.call("project.create", path="NeonHarbor", example="neonHarbor")
    saved = s.call("tiles.inspect")["map"]
    assert sorted(i for row in saved["layer0"] for i in row) == list(range(256))
    assert len(set(saved["art"][6:])) == 255
    assert s.edit("tiles.edit", brush={"pick": [15, 15]})["brush"]["slot"] == 255
    s.call("play.start")
    s.call("studio.capture", path="harbor.png", target="game")
    s.call("play.stop")
    assert (work / "harbor.png").stat().st_size > 1000
    s.call("build.package", path="harbor.zip")
    with zipfile.ZipFile(work / "harbor.zip") as archive:
        archive.extractall(work / "sd")
    data = (work / "sd/picoware/apps/games/Game_NeonHarbor.dat").read_bytes()
    record = json.loads(data.split(b"#@map ")[1])
    assert record["tileBytes"] and len(record["art"]) == 261
    assert len(record["layer0"]) == len(saved["layer0"])
    for row, expected in zip(record["layer0"], saved["layer0"]):
        assert base64.b64decode(row) == bytes(expected)
    for offset, art in zip(record["art"], saved["art"]):
        assert data[offset:offset+72] == b"#@tile " + art.encode() + b"\n"
    pico = Path(sys.argv[2]).resolve()
    sim = Path(sys.argv[3]).resolve() if sys.argv[3] else pico / "builds/MicroPython/desktop/micropython"
    if sim.is_file() and (pico / "src/MicroPython").is_dir():
        subprocess.run([sim, "-X", "heapsize=768k", HERE / "tile_ids_sim.py", pico],
                       cwd=work / "sd", check=True, timeout=60)

    s.call("project.create", path="Sparse", preset="tiles")
    initial = s.call("tiles.inspect")["map"]
    art = saved["art"][-1]
    assign = dict(slot=255, pixels=art)
    assert not s.edit("tiles.edit", assign=assign, preview=True)["requiresReview"]
    assert s.call("tiles.inspect")["map"] == initial
    assert s.edit("tiles.edit", assign=assign)["brush"]["slot"] == 255
    s.edit("studio.undo")
    assert s.call("tiles.inspect")["map"] == initial
    for invalid in [-1, 256, 2.5, True, "256"]:
        args = dict(strokes=[dict(layer="Foreground", mark=invalid, x=1, y=2)])
        try:
            s.edit("tiles.edit", **args)
        except RuntimeError as err:
            assert "255" in str(err)
        else:
            raise AssertionError(invalid)
    assert s.call("tiles.inspect")["map"] == initial
    ids = [1, 8, 9, 46, 127, 128, 254, 255]
    change = dict(sprites=[dict(frame=264, pixels=art)],
                  strokes=[dict(layer=layer, x=x, y=y, mark=i) for x, i in enumerate(ids)
                           for y, layer in enumerate(["Background", "Foreground"])])
    preview = s.edit("tiles.edit", preview=True, **change)["map"]
    assert s.call("tiles.inspect")["map"] == initial
    assert s.edit("tiles.edit", **change)["map"] == preview
    assert preview["layer0"][0][:8] == preview["layer1"][1][:8] == ids
    s.edit("scene.save", overwrite=True)
    s.call("project.open", path="Sparse/Sparse.picoproject")
    assert s.call("tiles.inspect")["map"] == preview
    assert s.call("tiles.inspect", library=True)["mapTiles"][-1]["cells"] == 2
    s.edit("tiles.edit", strokes=[dict(layer="Foreground", mark=0, x=7, y=1)])
    assert s.call("tiles.inspect")["map"]["layer1"][1][7] == 0
    s.edit("studio.undo")
    assert s.call("tiles.inspect")["map"] == preview


with tempfile.TemporaryDirectory() as work:
    env = dict(os.environ, HOME=work, XDG_CONFIG_HOME=work, XDG_DATA_HOME=work, QT_QPA_PLATFORM="offscreen")
    with subprocess.Popen([sys.argv[1], "--mcp-ui", work], env=env, text=True,
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process:
        try:
            verify(Studio(process), Path(work))
        finally:
            process.stdin.close()
