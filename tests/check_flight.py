"""Exercise the same Royal Apiary flight draft in Qt, graph tools and the SD player."""
from copy import deepcopy
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import zipfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "examples"))
from play_examples import Studio


def verify(s, work):
    path = "Honeybound/scenes/Royal Apiary.picoscene"
    s.call("project.create", path="Honeybound", example="honeybound")
    s.call("scene.open", path=path)

    def controls():
        return s.call("ui.list")["controls"]

    def control(name):
        for _ in range(12):
            for item in controls():
                if item["name"] == name:
                    return item
            time.sleep(.04)
        raise AssertionError(name)

    def invoke(name, **args):
        s.call("ui.invoke", id=control(name)["id"], **args)
        time.sleep(.10)

    def press(name, key="Space"):
        s.call("ui.key", id=control(name)["id"], key=key)
        time.sleep(.12)

    def nodes():
        return s.call("graph.list")["nodes"]

    def reject(tool, **args):
        try:
            s.edit(tool, **args)
        except RuntimeError as err:
            assert tool+" failed" in str(err)
        else:
            raise AssertionError(args)

    original = nodes()
    # The same action can be edited in Properties and through structured MCP.
    shot = next(n for n in original if n["op"] == "projectile")
    assert shot["projectile"] == dict(actor="BeeQueen", speed=4, pattern="spread",
                                      damage=12, intervalMs=0, warningMs=650, sprite=0)
    target = dict(index=shot["index"])
    for patch in ({"damage":101}, {"pattern":"laser"}, {"intervalMs":15}, {"sprite":256}):
        reject("graph.update_node", **target, projectile=patch)
    high = s.edit("graph.update_node", **target, projectile={"sprite":255}, preview=True)
    assert high["nodes"][shot["index"]]["projectile"]["sprite"] == 255
    preview = s.edit("graph.update_node", **target, projectile={"damage":15}, preview=True)
    assert nodes() == original
    s.edit("graph.update_node", **target, projectile={"damage":15})
    assert nodes() == preview["nodes"]
    s.edit("studio.undo")
    assert nodes() == original

    def graph_button(label):
        button = next(c for c in controls() if c.get("text") == label and c["enabled"])
        s.call("ui.key", id=button["id"], key="Space")
        time.sleep(.15)

    s.call("graph.open_editor", **target, direction="only")
    invoke("Shotdamage", number=15)
    graph_button("Revert")
    assert nodes() == original
    s.call("graph.open_editor", **target, direction="only")
    invoke("Shotdamage", number=15)
    graph_button("Apply")
    assert nodes() == preview["nodes"]
    s.edit("studio.undo")
    assert nodes() == original

    buzz = next(n for n in original if n.get("flight", {}).get("durationMs") == 520)
    assert buzz["editor"] == "Edit flight…"
    target = dict(nodeId=buzz["nodeId"])

    def sample(ms, **fields):
        return s.call("graph.list", flightPreview=dict(**target, ms=ms, **fields))["flightPreview"]

    frame = sample(0)
    assert [p["name"] for p in frame["phases"]] == ["Start", "Buzz", "Plunge", "Clear", "Return", "Wings"]
    assert sample(260)["offsetY"] == -1.5
    assert sample(520)["offsetY"] == -3 and sample(580)["phase"] == "Plunge"
    # When Plunge interrupts a slower Buzz halfway through, its starting
    # position must follow the actual interpolation, not the old destination.
    interrupted = s.edit("graph.update_node", **target, flight={"durationMs": 1160},
                         preview=True, flightPreview=dict(**target, ms=580))["flightPreview"]
    assert interrupted["phase"] == "Plunge"
    assert (interrupted["fromX"], interrupted["fromY"]) == (-.5, -1.5)
    assert sample(1190)["phase"] == "Clear"
    assert sample(1670)["phase"] == "Return"
    assert not any(a["active"] for a in sample(0)["areas"])
    for wing, x in (("LeftWing", 3), ("RightWing", 6)):
        area, = [a for a in sample(1670, wing=wing)["areas"] if a["active"]]
        assert area["name"] == wing and area["x"] == x
    for ms, region, dodge in ((940, "ground", "Jump"), (6020, "air", "Stay low")):
        strike, = [a for a in sample(ms)["attacks"] if a["hitNow"]]
        assert strike["region"] == region and strike["dodge"] == dodge and strike["damage"] == 18
        assert strike["area"]["y"] == (8 if region == "ground" else 0)
        assert not any(a["hitNow"] for a in sample(ms-1)["attacks"])
    sting = next(n for n in original if n["op"] == "after" and n["value"].startswith("Sting="))
    retimed = s.edit("graph.update_node", index=sting["index"], delayMs=1020,
                     preview=True, flightPreview=dict(**target, ms=1020))
    assert retimed["flightPreview"]["attacks"][0]["hitNow"]
    assert retimed["nodes"][sting["index"]]["delayMs"] == 1020
    reject("graph.update_node", index=sting["index"], delayMs=0)
    for bad in ({"offsetY": -7}, {"durationMs": 0}, {"x": 1.5}, {"speed": 10}, {}):
        reject("graph.update_node", **target, flight=bad)
    reject("graph.update_node", **target, flight={"offsetY": -2}, value=buzz["value"])
    reject("graph.update_node", **target, flight={"offsetY": -2}, flightPreview=dict(**target, ms=-1))
    changed = deepcopy(original)
    changed[buzz["index"]]["flight"]["offsetY"] = -2
    update = dict(**target, flight={"offsetY": -2}, flightPreview=dict(**target, ms=520))
    preview = s.edit("graph.update_node", preview=True, **update)
    assert preview["flightPreview"]["offsetY"] == -2
    expected = preview["nodes"]
    assert s.edit("graph.apply", nodes=changed, preview=True)["nodes"] == expected
    # Original clients edit value after graph.list and leave derived fields
    # untouched. Preserve both the raw and structured routes.
    invalid = deepcopy(changed)
    invalid[buzz["index"]]["flight"]["offsetX"] = 30
    reject("graph.apply", nodes=invalid)
    legacy = deepcopy(original)
    legacy[buzz["index"]]["value"] = expected[buzz["index"]]["value"]
    assert s.edit("graph.apply", nodes=legacy, preview=True)["nodes"] == expected
    legacy = deepcopy(original)
    legacy[sting["index"]]["value"] = "Sting=1020"
    assert s.edit("graph.apply", nodes=legacy, preview=True)["nodes"] == retimed["nodes"]
    assert nodes() == original

    # Start on a previously unselected wing and open the shared tool from Tile Map.
    b = control("TileBoard")
    size = min((b["width"]-24)//11, (b["height"]-48)//10)
    s.call("ui.pointer", id=b["id"], x=(b["width"]-11*size)//2+3*size+size//2,
           y=(b["height"]+16-10*size)//2+6*size+size//2, shift=True, right=True)
    invoke("CompositeFlight")
    invoke("FlightPhase", row=1)
    invoke("FlightY", number=-2)
    invoke("Strike/Sting")
    invoke("Strike/Gust")
    invoke("FlightPhase", row=4)
    invoke("FlightWing", row=2)
    press("FlightY", "Escape")
    assert nodes() == original
    press("CompositeX", "Escape")

    def open_buzz():
        s.call("graph.open_editor", **target)
        control("FlightApply")
        time.sleep(.12)

    open_buzz()
    m = control("FlightMap")
    size = min((m["width"]-12)//11, (m["height"]-12)//10)
    x = m["width"]//2 - size//2
    y = m["height"]//2 - size
    s.call("ui.pointer", id=m["id"], x=x, y=y, endX=x, endY=y+size)
    assert nodes() == original
    s.call("studio.panels", panel="tools", open=False)
    s.call("studio.panels", panel="tools", open=True)
    press("FlightApply")
    assert nodes() == expected
    s.edit("studio.undo")
    assert nodes() == original
    # The hollow handle is the preceding phase's endpoint. Change it and the
    # timer together, then verify both changes are a single undo step.
    open_buzz()
    m = control("FlightMap")
    size = min((m["width"]-12)//11, (m["height"]-12)//10)
    x = m["width"]//2 - 3*size//2
    y = m["height"]//2 + 2*size
    s.call("ui.pointer", id=m["id"], x=x, y=y, endX=x+size, endY=y)
    invoke("FlightDelay", number=1800)
    press("FlightApply")
    edit = nodes()
    start = frame["phases"][0]["index"]
    assert edit[start]["flight"]["offsetX"] == 0
    assert next(n for n in edit if n["op"] == "after" and n["value"].startswith("Buzz="))["delayMs"] == 1800
    s.edit("studio.undo")
    assert nodes() == original
    open_buzz()
    invoke("FlightY", number=-1)
    s.edit("graph.update_node", **update)
    invoke("FlightApply")
    assert nodes() == expected
    invoke("FlightCancel")
    s.edit("studio.undo")
    assert nodes() == original
    s.edit("graph.apply", nodes=changed)
    assert nodes() == expected
    s.edit("scene.save", overwrite=True)
    s.call("project.archive", path="saved.zip")
    args = dict(path="saved.zip", destination="restored")
    preview = s.call("project.archive", **args)
    result = s.call("project.archive", **args, confirm=True, digest=preview["digest"])
    s.call("project.open", path=result["project"])
    s.call("scene.open", path="restored/scenes/Royal Apiary.picoscene")
    assert nodes() == expected
    s.call("play.start")
    assert len(s.call("play.inspect")["actors"]) == 2
    s.call("studio.capture", path="first.png", target="game")
    assert (work/"first.png").stat().st_size > 500
    s.call("play.stop")
    pico = Path(sys.argv[2]).resolve()
    sim = Path(sys.argv[3]).resolve() if sys.argv[3] else pico/"builds/MicroPython/desktop/micropython"
    if sim.is_file() and (pico/"src/MicroPython").is_dir():
        s.call("build.package", path="trial.zip")
        with zipfile.ZipFile(work/"trial.zip") as package:
            package.extractall(work/"trial")
        subprocess.run([sim, "-X", "heapsize=1m", HERE/"honeybound_sim.py", pico, "Game_Honeybound", "flight"],
                       cwd=work/"trial", check=True, timeout=60)

        subprocess.run([sim, "-X", "heapsize=768k", HERE/"honeybound_sim.py", pico, "Game_Honeybound", "pollen"],
                       cwd=work/"trial", check=True, timeout=60)

    # Rules-only scenes must be usable before any layout has been saved.
    s.call("scene.open", path="restored/scenes/main.picoscene")
    source = work/path
    data = json.loads(source.read_text())
    data.pop("nodeLayout")
    source.write_text(json.dumps(data))
    s.call("project.open", path="Honeybound/Honeybound.picoproject")
    s.call("scene.open", path=path)
    climb = next(n for n in nodes() if n.get("flight", {}).get("durationMs") == 520)
    i = climb["index"]
    s.edit("graph.update_node", index=i, flight={"offsetY": -3})
    assert nodes()[i]["flight"]["offsetY"] == -3
    s.edit("studio.undo")
    assert nodes()[i]["flight"]["offsetY"] == -2
    print("Flight preview, drag, active wings, damage, editor, MCP, archive and rules-only edits passed")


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
