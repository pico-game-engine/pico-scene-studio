"""Rebuild from public Studio commands. Pass the binary and optionally a new output directory."""
from contextlib import contextmanager
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scene"))
import king
from king_route import Route


@contextmanager
def studio(work):
    home = work / "profile"
    home.mkdir(exist_ok=True)
    tools = Path.home() / "pico/micropython/mpy-cross/build"
    env = dict(os.environ, HOME=str(home), XDG_CONFIG_HOME=str(home), XDG_DATA_HOME=str(home),
               XDG_CACHE_HOME=str(home), QT_QPA_PLATFORM="offscreen",
               PATH=os.environ["PATH"] + os.pathsep + str(tools))
    with subprocess.Popen([sys.argv[1], "--mcp", str(work)], text=True, env=env,
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as server:
        serial = 0

        def rpc(method, **params):
            nonlocal serial
            serial += 1
            print(json.dumps(dict(id=serial, jsonrpc="2.0", method=method, params=params)),
                  file=server.stdin, flush=True)
            response = json.loads(server.stdout.readline())
            assert "result" in response, response
            return response["result"]

        def call(tool="adventure.king", reject=False, **args):
            reply = rpc("tools/call", name=tool, arguments=args)
            assert reply["isError"] == reject, (tool, args.get("operation"), reply["content"][0]["text"][:350])
            if not reject:
                return reply["structuredContent"]

        rpc("initialize", protocolVersion="2025-11-25", capabilities={}, clientInfo={"name":"creator","version":"1"})
        try:
            call.process = server
            yield call
        finally:
            server.stdin.close()
            try:
                server.wait(timeout=3)
            except subprocess.TimeoutExpired:
                server.kill()


def game_data(package):
    with zipfile.ZipFile(package) as archive:
        data = archive.read(next(name for name in archive.namelist() if name.endswith(".dat")))
    # Story configuration, font settings and save identity are project specific.
    # All room records and all painted stages up to this directory must match.
    offsets = json.loads(data.split(b"\n", 1)[0])
    return data[:offsets[35]]


def rebuild(work, call):
    def edit(tool="adventure.king", **args):
        return call(tool, revision=call("studio.status")["revision"], **args)

    def apply(operation, **args):
        return edit(operation=operation, confirm=True, **args)

    # Read the reference in its own project. Never copy a manifest, scene,
    # node layout, asset ID or executable into the destination.
    call("project.create", path="Reference", example="king")
    reference = call("project.inspect")
    story = call(operation="story")["story"]
    # Record the visible opening expressions as editable, per-page choices.
    moods = ["neutral", "shock", "angry", "worried", "happy"]
    story["faces"] = []
    for page in range(1, 19):
        state = call(operation="play", keys=["enter"]*page)["motion"]["reactions"]
        story["faces"].append([moods[state[k]] for k in ("0", "7", "8")])
    font = call(operation="font")["font"]
    cinema = call(operation="cinematics")
    dialogue = call(operation="inspect")["dialogue"]
    rooms, graphs = [], []
    for path in reference["rooms"]:
        edit("project.open_level", room=path)
        rooms.append(call(operation="inspect")["room"])
        graphs.append(call("graph.list")["nodes"])
    expected = None
    if shutil.which("mpy-cross") or (Path.home()/"pico/micropython/mpy-cross/build/mpy-cross").exists():
        call("build.package", path="reference.zip")
        expected = game_data(work/"reference.zip")
    # Prove story authoring is independent of the court format.
    call("project.create", path="Gate", preset="adventure")
    plain = dict(classic=False, intro="Welcome", first="flag_open", second="flag_locked",
                 endings=["Open", "Locked", "Other"], hints=[["","Try it.","Turn it."]])
    apply("editStory", story=plain)
    assert not call("build.check")["images"]
    assert call(operation="play", keys=["enter","enter","h"])["view"][5] == "Try it."
    assert "openingActors" not in call(operation="cinematics")
    for flag, text in zip(["flag_open ", "flag_locked ", ""], plain["endings"]):
        room = call(operation="inspect")["room"]
        room["spots"] = [dict(name="Gate",x=42,rules=[["Check","",flag+"end","Listen."]])]
        apply("editRoom", room=room)
        assert call(operation="play", keys=["enter"]*5)["view"][5] == text
    edit("scene.save", overwrite=True)
    kit = "Reference/assets/graphics"
    call("project.create", path="KingRebuilt", preset="adventure")
    assert not call(operation="story")["story"] and not call("build.check")["images"]
    assert call(operation="play", keys=[])["view"][4:6] == ["", ""]
    edit("project.settings", settings={"title":"A Slightly Dead King", "preview332":True}, overwrite=True)
    start = call("project.inspect")["openingRoom"]
    edit("project.organize", operation="rename", room=start, name=rooms[0]["name"], confirm=True)
    paths = [start]
    for room in rooms[1:]:
        edit("project.create_level", name=room["name"])
        assert call(operation="inspect")["room"]["spots"] == []
        paths.append(call("project.inspect")["currentRoom"])
    edit("project.open_level", room=start)
    assert len(call(operation="story")["artwork"]) == 76
    call(operation="editStory", story=story, path="Reference", preview=True, reject=True)
    call(operation="editStory", story=story, preview=True, reject=True)
    call(operation="editStory", story=dict(story, faces=[]), path=kit, preview=True, reject=True)
    call(operation="editStory", story=dict(story, first="@99"), path=kit, preview=True, reject=True)
    call(operation="editStory", story=story, path=kit, preview=True)
    assert not list((work / "KingRebuilt").rglob("*.png"))
    assert not call(operation="story")["story"]
    apply("editStory", story=story, path=kit)
    edit("studio.undo")
    assert not call(operation="story")["story"]
    edit("studio.redo")
    apply("removeStory")
    assert not call(operation="story")["story"]
    edit("studio.undo")
    assert call(operation="story")["story"] == story
    apply("editFont", font=font)

    for i, (src, graph) in enumerate(zip(rooms, graphs)):
        if i:
            edit("project.open_level", room=paths[i])
        apply("background", path=kit+"/room%d.png" % i)
        room = call(operation="inspect")["room"]
        assert room["id"] == i
        room["name"] = src["name"]
        room["cast"] = [list(actor) for actor in src["cast"]]
        room["look"] = [list(entry) for entry in src["look"]]
        # Place the hotspots and their named interactions. Build every
        # condition, item transfer, exit and ending on the public graph.
        for spot in src["spots"]:
            actions = []
            for label, _, _, speech, *metadata in spot["rules"]:
                action = [label, "", "", speech]
                if metadata:
                    action.append({k:v for k,v in metadata[0].items() if k != "cinematic"})
                actions.append(action)
            room["spots"].append(dict(name=spot["name"], x=spot["x"], rules=actions))
        apply("editRoom", room=room)
        revision = call("studio.status")["revision"]
        for node in graph:
            if node["field"] == 0:
                anchor = node["index"]
            elif node["field"] in (1, 2):
                result = call("graph.add_step", index=anchor, op=node["op"], value=node["value"],
                              revision=revision)
                revision = result["revision"]
        if not i:
            apply("editCinematics", sequences=cinema["sequences"], bindings=cinema["bindings"])
        assert call("graph.list")["nodes"] == graph, src["name"]
        actual = call(operation="inspect")["room"]
        for key in src:
            assert actual[key] == src[key], (src["name"], key)
        edit("scene.save", overwrite=True)
        print(src["name"], len(graph), "nodes", flush=True)
    assert call(operation="inspect")["dialogue"] == dialogue
    call("project.archive", path="KingRebuilt-Project.zip")
    print(sum(map(len, graphs)), "nodes,", len(dialogue), "dialogue entries")
    return rooms, story, dialogue, expected


def verify(work, call, rooms, story, dialogue, expected):
    project, = work.rglob("*.picoproject")
    call("project.open", path=str(project.relative_to(work)))
    info = call("project.inspect")
    assert info["adventure"] == "adventure" and not info["unreachable"]
    assert call("build.check")["images"] == 84
    assert call(operation="inspect")["dialogue"] == dialogue
    assert call(operation="story")["story"] == story
    assert call(operation="font")["ownerId"] == 0
    for page, row in enumerate(story["faces"], 1):
        state = call(operation="play", keys=["enter"]*page)["motion"]["reactions"]
        assert [["neutral", "shock", "angry", "worried", "happy"][state[k]] for k in ("0","7","8")] == row
    assert call(operation="play", keys=["enter"]*8+["tick"]*9)["motion"]["spell"] == 9
    call(operation="removeStory", preview=True, reject=True)  # spell still bound
    # Confirm save and load after walking away.
    before = ["enter","esc"] + ["left"]*15 + ["enter","down","enter","enter","enter"]
    saved = call(operation="play", keys=before)
    assert "Wax" in saved["flags"]
    after = call(operation="play", keys=before+["s","up","enter","enter","right","l","up","enter"])
    assert after["view"][:3] == saved["view"][:3] and after["flags"] == saved["flags"], after
    assert "No usable save" in call(operation="play", keys=["down","enter"])["view"][5]
    records = rooms+[story["intro"],story["hints"]]+story["endings"]
    for ending in ("human","bones","bird"):
        route = Route(king.Game(records.__getitem__, ""))
        keys = route.play(ending)
        t = time.monotonic()
        result = call(operation="play", keys=keys)
        assert result["flags"] == route.game.flags and result["view"] == list(route.game.view()), ending
        assert result["motion"]["card"][0] == {"human":9,"bones":10,"bird":11}[ending]
        finish = call(operation="play", keys=keys+["enter"]*(len(route.game.pages)-1))
        assert finish["view"][5] == story["credits"].split(": ",1)[1]
        print(ending, len(keys), "inputs, scripted MCP replay %.2fs" % (time.monotonic()-t))
        (work/(ending+".json")).write_text(json.dumps(route.path))
    if expected is not None:
        assert call("build.package", path="KingRebuilt-PicoCalc.zip")["compiled"]
        actual = game_data(work/"KingRebuilt-PicoCalc.zip")
        assert expected == actual, (len(expected), len(actual))
        print(len(actual), "identical bytes of story records and rendered artwork")
    else:
        print("Package skipped, mpy-cross unavailable")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as source, tempfile.TemporaryDirectory() as clean:
        source, clean = Path(source), Path(clean)
        with studio(source) as call:
            reference = rebuild(source, call)
        archive = source/"KingRebuilt-Project.zip"
        with zipfile.ZipFile(archive) as z:
            assert z.testzip() is None
            assert len([n for n in z.namelist() if n.endswith(".png")]) == 84
            assert len([n for n in z.namelist() if n.endswith(".picoscene")]) == 8
            z.extractall(clean)
        with studio(clean) as call:
            verify(clean, call, *reference)
        if len(sys.argv)>2:
            out = Path(sys.argv[2])
            out.mkdir()
            for file in [archive, *clean.glob("*.zip"), *clean.glob("*.json")]:
                shutil.copyfile(file, out/file.name)
