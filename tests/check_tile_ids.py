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
    # Cover all byte values, including the empty cell, in a generated map.
    s.call("project.create", path="ByteTiles", preset="tiles")
    strokes = [dict(layer="Gameplay", x=7, y=12, mark="P")]
    for x, y in [(11, 14), (2, 14), (3, 8), (1, 2), (8, 5), (14, 1), (13, 10)]:
        strokes.append(dict(layer="Gameplay", x=x, y=y, mark="*"))
    sprites = [dict(frame=i, pixels=str(i+1)*64) for i in range(4)]
    for i in range(1, 256):
        x, y = (0, 0) if i == 12*16+7 else (i % 16, i // 16)
        strokes.append(dict(layer="Background", x=x, y=y, mark=i))
        pixels = "".join(str(1 + ((i >> bit) & 1)) for bit in range(8)) * 8
        sprites.append(dict(frame=9+i, pixels=pixels))
    s.edit("tiles.edit", width=16, height=16, strokes=strokes, sprites=sprites,
           sound=False, goal="collectAll", objective="", confirmCrop=True)
    s.edit("scene.save", overwrite=True)
    saved = s.call("tiles.inspect")["map"]
    assert sorted(i for row in saved["layer0"] for i in row) == list(range(256))
    assert len(set(saved["art"][6:])) == 255
    assert s.edit("tiles.edit", brush={"pick": [15, 15]})["brush"]["slot"] == 255
    s.call("play.start")
    s.call("studio.capture", path="tiles.png", target="game")
    s.call("play.stop")
    assert (work / "tiles.png").stat().st_size > 1000
    s.call("build.package", path="tiles.zip")
    with zipfile.ZipFile(work / "tiles.zip") as archive:
        archive.extractall(work / "sd")
    data = (work / "sd/picoware/apps/games/Game_ByteTiles.dat").read_bytes()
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

    # Exercise the platform renderer on a temporary copy with extended art.
    s.call("project.create", path="Honeybound", example="honeybound")
    graph = s.call("graph.list")["nodes"]
    start = next(n["index"] for n in graph if n["op"] == "start")
    effect = dict(index=start, op="parallax", value="42,22")
    for value in ("101,0", "50,49", "-1,1", "40", "40,2,1"):
        try:
            s.edit("graph.add_step", index=start, op="parallax", value=value)
        except RuntimeError as err:
            assert "rain" in str(err)
        else:
            raise AssertionError(value)
    s.edit("graph.add_step", preview=True, **effect)
    assert graph == s.call("graph.list")["nodes"]
    s.edit("graph.add_step", **effect)
    action = next(n for n in s.call("graph.list")["nodes"] if n["op"] == "parallax")
    s.edit("graph.update_node", index=action["index"], value="100,0")
    s.edit("studio.undo")
    assert action in s.call("graph.list")["nodes"]
    s.edit("tiles.edit", sprites=[dict(frame=264, pixels=art)],
           strokes=[dict(layer="Background", x=1, y=1, mark=255)])
    s.edit("scene.save", overwrite=True)
    s.call("build.package", path="platform.zip")
    with zipfile.ZipFile(work / "platform.zip") as archive:
        archive.extractall(work / "platform")
    data = (work / "platform/picoware/apps/games/Game_Honeybound.dat").read_bytes()
    assert 0 < data.index(b"#@tile ") < data.index(b"#@img ")
    if sim.is_file() and (pico / "src/MicroPython").is_dir():
        subprocess.run([sim, "-X", "heapsize=768k", HERE / "honeybound_sim.py",
                        pico, "Game_Honeybound", "parallax"],
                       cwd=work / "platform", check=True, timeout=60)


with tempfile.TemporaryDirectory() as work:
    env = dict(os.environ, HOME=work, XDG_CONFIG_HOME=work, XDG_DATA_HOME=work, QT_QPA_PLATFORM="offscreen")
    with subprocess.Popen([sys.argv[1], "--mcp-ui", work], env=env, text=True,
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process:
        try:
            verify(Studio(process), Path(work))
        finally:
            process.stdin.close()
