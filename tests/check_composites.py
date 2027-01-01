"""Run composite editing against the actual Qt board and MCP in a throwaway copy."""
import json
import os
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "examples"))
from play_examples import Studio


def verify(s, work):
    path = "Honeybound/scenes/Royal Apiary.picoscene"
    s.call("project.create", path="Honeybound", example="honeybound")
    s.call("scene.open", path=path)

    def state():
        return s.call("tiles.inspect")["map"]

    def actor(op, preview=False, **request):
        return s.edit("tiles.actor", operation=op, actor=request, preview=preview)

    def reject(op, **request):
        before = state()
        try:
            actor(op, **request)
        except RuntimeError as error:
            assert "tiles.actor failed" in str(error)
        else:
            raise AssertionError((op, request))
        assert before == state()

    def control(name):
        for _ in range(10):
            for item in s.call("ui.list")["controls"]:
                if item["name"] == name:
                    return item
            time.sleep(.05)
        raise AssertionError(name)

    def point(col, row, drag=0):
        board = control("TileBoard")
        w, h = board["width"], board["height"]
        cell = min((w-24)//11, (h-48)//10)
        x = (w-11*cell)//2 + cell*col + cell//2
        y = (h-10*cell+16)//2 + cell*row + cell//2
        gesture = dict(endX=x+cell*drag, endY=y) if drag else dict(shift=True, right=True)
        s.call("ui.pointer", id=board["id"], x=x, y=y, **gesture)
        time.sleep(.12)

    def nodes():
        return {n["nodeId"]: n["value"] for n in s.call("graph.list")["nodes"]}

    original, graph = state(), nodes()
    assert sorted(a["name"] for a in original["actors"]) == ["BeeQueen", "HiveGuard"]
    assert not original["uses"]["HoneyPot"]["actor"]
    assert len(original["sources"]["BeeQueen"]["parts"]) == 4
    assert len(original["sources"]["HoneyPot"]["parts"]) == 9
    s.call("project.archive", path="saved.zip")
    args = dict(path="saved.zip", destination="restored")
    preview = s.call("project.archive", **args)
    result = s.call("project.archive", **args, confirm=True, digest=preview["digest"])
    s.call("project.open", path=result["project"])
    s.call("scene.open", path="restored/scenes/Royal Apiary.picoscene")
    assert state() == original and nodes() == graph
    s.call("play.start")
    assert sorted(a["name"] for a in s.call("play.inspect")["actors"]) == ["BeeQueen", "HiveGuard"]
    s.call("studio.capture", path="first.png", target="game")
    assert (work / "first.png").stat().st_size > 500
    s.call("play.stop")
    s.call("project.open", path="Honeybound/Honeybound.picoproject")
    s.call("scene.open", path=path)
    # Removing the last column would crop the pot without touching either actor.
    commands = s.call("studio.commands")["commands"]
    settings = next(c for c in commands if c["commandId"] == "gameplay.game-and-sprites")
    s.call("studio.command", id=settings["id"])
    s.call("ui.invoke", id=control("TileColumns")["id"], number=10)
    def click(text):
        button = next(c for c in s.call("ui.list")["controls"]
                      if c["class"] == "QPushButton" and c.get("text") == text)
        s.call("ui.invoke", id=button["id"])
        time.sleep(.1)
    click("OK")
    control("TileCropIssue")
    click("Cancel")
    try:
        s.edit("tiles.edit", width=10, confirmCrop=True)
    except RuntimeError as error:
        assert "sprite parts" in str(error)
    else:
        raise AssertionError("cropped scenery")
    assert state() == original
    reject("remove", name="BeeQueen")
    reject("move", name="BeeQueen", x=3, y=6)  # The plunge would leave the map.
    reject("deleteSource", name="HoneyPot")
    reject("group", name="Guard", members=["HiveGuard"])
    reject("layout", name="HoneyPot", parts=[])
    reject("layout", name="HoneyPot", areas=[dict(name="Spot", x=1, y=0, w=0, h=2)])
    reject("move", name="HoneyPot", x=-2147483648, y=0)
    reject("place", name="Copy", source="HoneyPot", x=10, y=8)
    targets = original["sources"]["BeeQueen"]["areas"]
    assert [a["name"] for a in targets] == ["LeftWing", "RightWing", "Body"]
    changed = [dict(targets[0], h=2), *targets[1:]]
    actor("layout", name="BeeQueen", areas=changed)
    assert "3,6,1,2" in nodes().values() and "3,6,1,1" not in nodes().values()
    s.edit("studio.undo")
    assert state() == original and nodes() == graph
    expected = actor("move", True, name="BeeQueen", x=5, y=6)
    assert state() == original and nodes() == graph
    assert "7 zone rules" in expected["review"][-1]
    point(3, 6, drag=1)
    assert state() == expected["map"]
    moved = nodes()
    assert graph.keys() == moved.keys()
    for node, value in graph.items():
        new = {"3,6,1,1": "4,6,1,1", "6,6,1,1": "7,6,1,1", "4,6,2,2": "5,6,2,2"}
        assert moved[node] == new.get(value, value.replace("3,6,4,2,", "4,6,4,2,"))
    s.edit("studio.undo")
    assert state() == original and nodes() == graph
    point(6, 6)
    control("Composite/BeeQueen/")
    s.call("ui.invoke", id=control("CompositeX")["id"], number=5)
    s.call("studio.panels", panel="tools", open=False)
    s.call("studio.panels", panel="tools", open=True)
    s.call("ui.key", id=control("CompositeApply")["id"], key="Space")
    time.sleep(.15)
    assert state() == expected["map"] and nodes() == moved
    s.edit("scene.save", overwrite=True)
    s.call("scene.open", path="Honeybound/scenes/main.picoscene")
    s.call("scene.open", path=path)
    assert state() == expected["map"] and nodes() == moved
    point(9, 7)
    control("Composite/HoneyPot/")
    s.call("ui.invoke", id=control("CompositeX")["id"], number=7)
    actor("move", name="HoneyPot", x=6, y=3)
    s.call("ui.invoke", id=control("CompositeApply")["id"])
    assert state()["uses"]["HoneyPot"]["x"] == 6  # stale draft
    s.call("ui.key", id=control("CompositeX")["id"], key="Escape")
    time.sleep(.12)
    duplicate = actor("place", name="Other", source="HoneyPot", x=1, y=2)["map"]
    assert len(duplicate["actors"]) == 2 and len(duplicate["uses"]) == 3
    parts = list(reversed(duplicate["sources"]["HoneyPot"]["parts"]))
    parts[0]["x"] = 1
    actor("layout", name="Other", parts=parts)
    assert state()["sources"]["HoneyPot"]["parts"] == parts
    actor("removeUse", name="Other")
    assert "HoneyPot" in state()["sources"] and "Other" not in state()["uses"]
    s.edit("studio.undo")
    assert "Other" in state()["uses"]
    s.edit("studio.undo")
    s.edit("studio.undo")
    s.edit("studio.undo")
    assert state() == expected["map"]
    # Recreate the legacy layout, persist it and verify explicit conversion.
    actor("move", name="BeeQueen", x=4, y=6)
    for name in ("HoneyPot", "BeeQueen"):
        actor("ungroup", name=name)
        actor("deleteSource", name=name)
    legacy = state()
    assert len(legacy["actors"]) == 14 and "sources" not in legacy
    s.edit("scene.save", overwrite=True)
    s.call("scene.open", path="Honeybound/scenes/main.picoscene")
    s.call("scene.open", path=path)
    assert state() == legacy
    request = dict(name="Queen", members=[a["name"] for a in legacy["actors"] if a["name"].startswith("Queen")])
    preview = actor("group", True, **request)
    assert state() == legacy and len(preview["actors"]) == 11
    assert actor("group", **request)["map"] == preview["map"]
    s.edit("studio.undo")
    assert state() == legacy
    # Also open the exact pre-conversion scene against its original shared assets.
    fixture = Path(__file__).parent / "fixtures/honeybound/Royal Apiary.picoscene"
    shipped = Path(__file__).resolve().parents[1] / "examples/Honeybound"
    shutil.copytree(shipped, work/"Legacy")
    copy = work/"Legacy/scenes"/fixture.name
    shutil.copyfile(fixture, copy)
    s.call("project.open", path="Legacy/Honeybound.picoproject")
    s.call("scene.open", path="Legacy/scenes/"+fixture.name)
    before = state()
    assert before["actors"] == json.loads(fixture.read_text())["tiles"]["actors"]
    request["members"] = [a["name"] for a in before["actors"] if a["name"].startswith("Queen")]
    expected = actor("group", True, **request)
    point(4, 6)
    s.call("ui.invoke", id=control("ActorGroup")["id"])
    s.call("ui.invoke", id=control("CompositeName")["id"], text="Queen")
    for child in request["members"][1:]:
        s.call("ui.invoke", id=control("Part_"+child)["id"])
    assert state() == before and copy.read_bytes() == fixture.read_bytes()
    s.call("ui.invoke", id=control("CompositeApply")["id"])
    time.sleep(.12)
    assert state() == expected["map"]
    s.edit("studio.undo")
    assert state() == before and copy.read_bytes() == fixture.read_bytes()
    print("Composite preview, drag, graph, draft, Undo, reopen and legacy conversion passed")


with tempfile.TemporaryDirectory() as work:
    settings = Path(work) / "PicoGameEngine"
    settings.mkdir()
    (settings / "SceneStudio.conf").write_text("[canvas]\nsize=@Size(870 620)\n")
    env = dict(os.environ, HOME=work, XDG_CONFIG_HOME=work, XDG_DATA_HOME=work,
               APPDATA=work, LOCALAPPDATA=work, QT_QPA_PLATFORM="offscreen", QT_SCALE_FACTOR="1.25")
    with subprocess.Popen([sys.argv[1], "--mcp-ui", work], env=env, text=True,
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process:
        try:
            verify(Studio(process),Path(work))
        finally:
            process.stdin.close()
