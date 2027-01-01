"""Check terrain edits with the actual board, MCP, archive and exported game."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "examples"))
from play_examples import Studio


def verify(s, work):
    s.call("project.create", path="Honeybound", example="honeybound")

    def state():
        return s.call("tiles.inspect")["map"]

    def nodes():
        return {n["nodeId"]: n["value"] for n in s.call("graph.list")["nodes"]}

    def pit(operation, x, y=9, preview=False, **fields):
        return s.edit("tiles.edit", pit=dict(operation=operation, x=x, y=y, **fields), preview=preview)

    def control(name):
        for _ in range(15):
            for item in s.call("ui.list")["controls"]:
                if item["name"] == name:
                    return item
            time.sleep(.05)
        raise AssertionError(name)

    def point(col, row, end=None, **args):
        board = control("TileBoard")
        w, h = board["width"], board["height"]
        columns = len(state()["rows"][0])
        cell = min((w-24)//columns, (h-48)//10)
        x = (w-columns*cell)//2 + col*cell + cell//2
        y = (h+16)//2 + (row-5)*cell + cell//2
        if end is not None:
            args.update(endX=x+(end-col)*cell, endY=y)
        s.call("ui.pointer", id=board["id"], x=x, y=y, **args)
        time.sleep(.12)

    def press(name, key="Space"):
        s.call("ui.key", id=control(name)["id"], key=key)
        time.sleep(.12)

    s.call("scene.open", path="Honeybound/scenes/Cinder Crown.picoscene")
    cinder = state()
    # Decorative flames sit on solid tiles. Tower sections must meet the base
    # or the next section, including where a pit interrupted the scenery.
    scenery = cinder["layer0"]
    assert any("5" in row for row in scenery)
    for y, row in enumerate(scenery):
        for x, tile in enumerate(row):
            if tile == "5":
                assert cinder["layer2"][y+1][x] == "#" and cinder["rows"][y][x] != "P", (x, y)
            elif tile in "23":
                assert scenery[y+1][x] in "31", (x, y)
    s.call("scene.open", path="Honeybound/scenes/main.picoscene")

    initial = s.call("tiles.inspect")
    original, graph = initial["map"], nodes()
    assert len(original["rows"][0]) == 90
    assert sum(row.count("6") for row in original["layer0"]) == 1
    wide = s.edit("tiles.edit", width=192, preview=True)["map"]
    assert len(wide["rows"][0]) == 192 and state() == original
    try:
        s.edit("tiles.edit", width=193)
    except RuntimeError as err:
        assert "3–192" in str(err)
    else:
        raise AssertionError("Oversize map accepted")
    settings = next(c for c in s.call("studio.commands")["commands"] if c["commandId"] == "gameplay.game-and-sprites")
    for action in ("Cancel", "OK"):
        s.call("studio.command", id=settings["id"])
        s.call("ui.invoke", id=control("TileColumns")["id"], number=192)
        s.call("studio.panels", panel="tools", open=False)
        s.call("studio.panels", panel="tools", open=True)
        button = next(c for c in s.call("ui.list")["controls"]
                      if c["class"] == "QPushButton" and c.get("text") == action)
        s.call("ui.invoke", id=button["id"])
        assert state() == (wide if action == "OK" else original)
    s.edit("studio.undo")
    assert state() == original
    assert s.edit("tiles.edit", width=192)["map"] == wide
    s.edit("studio.undo")
    assert state() == original
    assert initial["groundPatrols"] == [dict(name="Bumble1", left=8, right=13, y=8)]
    assert not initial["pits"][0]["ownsRule"]
    expected = pit("move", 15, toX=12, toY=9, preview=True)
    assert expected["groundPatrols"][0]["right"] == 11
    for target in (10, 11, 89, -1):
        try:
            pit("move", 14, toX=target, toY=9)
        except RuntimeError as err:
            assert "tiles.edit failed" in str(err)
        else:
            raise AssertionError(target)
    assert original == state() and graph == nodes()

    s.call("ui.invoke", id=control("TilePit")["id"])
    point(14, 9, 12)
    assert state() == expected["map"] and nodes() == graph
    s.edit("studio.undo")
    assert original == state()
    point(15, 9, shift=True, right=True)
    s.call("ui.invoke", id=control("PitX")["id"], number=12)
    s.call("studio.panels", panel="tools", open=False)
    s.call("studio.panels", panel="tools", open=True)
    press("PitApply")
    assert state() == expected["map"]
    s.edit("studio.undo")
    point(14, 9, shift=True, right=True)
    s.call("ui.invoke", id=control("PitX")["id"], number=13)
    pit("move", 14, toX=12, toY=9)
    press("PitApply")
    assert state() == expected["map"]
    press("PitX", "Escape")
    assert state() == expected["map"]
    removed = pit("erase", 12, preview=True)
    point(13, 9, right=True)
    assert state() == removed["map"] and nodes() == graph
    s.edit("studio.undo")
    s.edit("studio.undo")
    assert state() == original and graph == nodes()

    # An upper ledge needs its own trigger. Preserve IDs and unrelated nodes.
    cut = pit("paint", 6, 8, width=2, preview=True)
    command = next(c for c in s.call("studio.commands")["commands"] if c["commandId"] == "gameplay.pit")
    s.call("studio.command", id=command["id"])
    point(6, 8, 7)
    assert state() == cut["map"]
    extra = nodes()
    assert len(extra) == len(graph)+3 and graph.items() <= extra.items()
    moved = pit("move", 7, 8, toX=22, toY=7)
    assert moved["pits"][-1]["ownsRule"] and nodes().keys() == extra.keys()
    assert graph.items() <= nodes().items() and nodes() != extra
    pit("erase", 23, 7)
    assert state() == original and nodes() == graph
    s.edit("studio.undo")
    assert state() == moved["map"]
    s.edit("studio.undo")
    assert nodes() == extra
    s.edit("studio.undo")
    assert state() == original and nodes() == graph

    # Convert the old example exactly and leave its original route on disk.
    s.edit("scene.save", overwrite=True)
    fixture = HERE/"fixtures/honeybound/main.picoscene"
    shutil.copytree(HERE.parent/"examples/Honeybound", work/"Legacy")
    copy = work/"Legacy/scenes/main.picoscene"
    shutil.copyfile(fixture, copy)
    s.call("project.open", path="Legacy/Honeybound.picoproject")
    s.call("scene.open", path="Legacy/scenes/main.picoscene")
    legacy = state()
    assert legacy["actors"] == json.loads(fixture.read_text())["tiles"]["actors"]
    change = dict(operation="update", actor=dict(name="Bumble1", behavior="ground"))
    planned = s.edit("tiles.actor", preview=True, **change)
    point(11, 8, shift=True, right=True)
    s.call("ui.invoke", id=control("ActorBehavior")["id"], row=6)
    control("PatrolPreview")
    button = next(c for c in s.call("ui.list")["controls"]
                  if c["class"] == "QPushButton" and c.get("text") == "OK")
    s.call("ui.invoke", id=button["id"])
    time.sleep(.12)
    assert state() == planned["map"]
    s.edit("studio.undo")
    assert s.edit("tiles.actor", **change)["map"] == planned["map"]
    pit("adopt", 14, width=2)
    # Conversion changes patrols and pits, preserving the old example's art.
    expected = dict(legacy, pits=original["pits"][:1],
                    actors=[dict(a, pixels=old["pixels"]) for a, old in zip(original["actors"], legacy["actors"])])
    assert state() == expected and copy.read_bytes() == fixture.read_bytes()
    s.edit("studio.undo")
    s.edit("studio.undo")
    s.call("project.open", path="Honeybound/Honeybound.picoproject")
    s.call("scene.open", path="Honeybound/scenes/main.picoscene")
    s.edit("tiles.actor", operation="update", actor=dict(name="Bumble2", behavior="horizontal", x=10, y=7, pace=1))
    s.edit("tiles.actor", operation="update", actor=dict(name="Bumble1", pace=1))
    trial = pit("move", 14, toX=12, toY=9)
    s.edit("scene.save", overwrite=True)
    s.call("project.archive", path="saved.zip")
    args = dict(path="saved.zip", destination="restored")
    preview = s.call("project.archive", **args)
    result = s.call("project.archive", **args, confirm=True, digest=preview["digest"])
    s.call("project.open", path=result["project"])
    s.call("scene.open", path="restored/scenes/main.picoscene")
    assert state() == trial["map"] and nodes() == graph
    s.call("play.start")
    assert len(s.call("play.inspect")["actors"]) == len(original["actors"])
    s.call("studio.capture", path="first.png", target="game")
    assert (work/"first.png").stat().st_size > 500
    s.call("play.stop")
    print("Pit gestures, preview, Undo, shared and owned rules, legacy conversion and archive passed")
    pico = Path(sys.argv[2]).resolve()
    sim = Path(sys.argv[3]).resolve() if sys.argv[3] else pico/"builds/MicroPython/desktop/micropython"
    if sim.is_file() and (pico/"src/MicroPython").is_dir():
        s.call("build.package", path="trial.zip")
        with zipfile.ZipFile(work/"trial.zip") as package:
            package.extractall(work/"trial")
        subprocess.run([sim, "-X", "heapsize=1m", HERE/"honeybound_sim.py", pico, "Game_Honeybound", "terrain"],
                       cwd=work/"trial", check=True, timeout=45)


with tempfile.TemporaryDirectory() as work:
    settings = Path(work) / "PicoGameEngine"
    settings.mkdir()
    (settings / "SceneStudio.conf").write_text("[canvas]\nsize=@Size(870 620)\n")
    env = dict(os.environ, HOME=work, XDG_CONFIG_HOME=work, XDG_DATA_HOME=work,
               APPDATA=work, LOCALAPPDATA=work, QT_QPA_PLATFORM="offscreen", QT_SCALE_FACTOR="1.25")
    with subprocess.Popen([sys.argv[1], "--mcp-ui", work], env=env, text=True,
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process:
        try:
            verify(Studio(process), Path(work))
        finally:
            process.stdin.close()
