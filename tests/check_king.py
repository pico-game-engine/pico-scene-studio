"""Drive the adventure by button presses, then replay them through Studio MCP."""
from contextlib import contextmanager
from pathlib import Path
import base64
import struct
import zlib
import json
import os
import subprocess
import sys
import tempfile
import shutil
import time
import zipfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "scene"))
import king

rooms = [json.loads(p.read_text())["adventure"]
         for p in sorted((root / "examples/King/scenes").glob("*.picoscene"))]
assert [r.pop("id") for r in rooms] == list(range(8))
story = {k: rooms[0].pop(k) for k in ("intro", "hints", "endings")}
story["rooms"] = rooms
records = story["rooms"] + [story["intro"], story["hints"]] + story["endings"]
from king_route import Route, names

# All printable characters accepted by the dialogue editor must have a
# complete sprite. Preserve every word, including a full-width custom cue.
assert len(king._ROWS) == 95 and king.text_width("ill") < king.text_width("WWW")
for index, width in enumerate(king._ADVANCES):
    pixels = king.glyph(index)
    assert len(pixels) == width * king.LINE_HEIGHT
    assert set(pixels) == ({0, 1, 2} if index else {0})
scripts = [story["intro"]] + story["endings"] + [
    rule[3] for room in story["rooms"] for spot in room["spots"] for rule in spot["rules"]]
scripts += [line for room in story["rooms"] for row in room["look"] for line in row[3:]]
for script in scripts + ["W"*108]:
    for page in script.split("|"):
        assert page.isascii() and len(page) <= 108
        words = page.split(": ", 1)[-1]
        lines = king.dialogue_lines(words)
        assert "".join(lines).replace(" ", "") == words.replace(" ", "")
        assert all(0 < king.text_width(line) <= 308 for line in lines)
        assert len(lines)*king.LINE_HEIGHT <= 236


def check_looking():
    g = king.Game(records.__getitem__, "")
    g.key(king.OK)
    g.key(king.CANCEL)
    for index, room in enumerate(story["rooms"]):
        g.move(index)
        g.key(11)
        g.key(king.UP)
        assert g.menu[g.cursor] == "Leave" and not g.motion()["focus"]
        g.key(king.DOWN)
        assert {spot["name"] for spot in room["spots"]} <= set(g.menu)
        assert any(len(row) > 4 for row in room["look"])
        for i, row in enumerate(room["look"]):
            x, y, name = row[:3]
            assert g.menu[g.cursor] == name and g.motion()["focus"] == [x, y]
            assert 14 <= x <= 298 and 14 <= y <= 218
            for words in row[3:]:
                g.key(king.OK)
                assert g.pages == words.split("|")
                while g.pages:
                    g.motion()
                    g.key(king.OK)
                assert g.cursor == i and g.mode == "map"
                assert not g.flags and g.room == index and g.x == 42
            g.key(king.RIGHT)
        g.key(king.CANCEL)
        assert not g.menu and not g.motion()["focus"]
    g.move(0, 160)
    g.flags = ["asleep"]
    g.key(king.OK)
    assert g.menu == ["Listen", "Look around", "Leave"]
    g.key(king.DOWN)
    g.key(king.OK)
    assert g.mode == "map"
    g.key(king.OK)
    g.key(king.CANCEL)
    assert g.mode == "map" and g.flags == ["asleep"]


def tool(toolname="adventure.king", reject=False, invalid_argument=None, **args):
    params = dict(name=toolname, arguments=args)
    print(json.dumps(dict(id=1, jsonrpc="2.0", method="tools/call", params=params)), file=server.stdin, flush=True)
    response = json.loads(server.stdout.readline())
    if invalid_argument:
        assert response["error"] == dict(code=-32602, message="Invalid argument "+invalid_argument)
        return
    reply = response["result"]
    assert reply["isError"] == reject, str(reply)[:500]
    if reject:
        return
    return reply['structuredContent']


def check_sprite_sources(work):
    # Two synthetic one-pixel frames with distinct colors and delays.
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag+data))
    apng = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 6, 0, 0, 0))
    apng += chunk(b"acTL", struct.pack(">II", 2, 0))
    gif = b"GIF89a" + bytes.fromhex("01000100800000ff000000ff00")
    for n, delay in enumerate((12, 24)):
        gif += bytes.fromhex("21f90400")+bytes([delay])+bytes.fromhex("0000002c0000000001000100000202")
        gif += bytes([68+n*8, 1, 0])
        apng += chunk(b"fcTL", struct.pack(">IIIIIHHBB", n, 1, 1, 0, 0, delay, 100, 0, 0))
        data = zlib.compress(bytes([0, 255*(1-n), 255*n, 0, 255]))
        apng += chunk(b"fdAT", struct.pack(">I", 2)+data) if n else chunk(b"IDAT", data)
    for data in (apng+chunk(b"IEND", b""), gif+b";"):
        src = dict(animation=base64.b64encode(data).decode())
        both = tool("sprite.compose", source=src)
        assert both["holds"] == [1, 2], both["holds"]
        second = tool("sprite.compose", source=dict(src, first=1, last=1))
        assert second["holds"] == [2] and second["png"] != both["png"]
        tool("sprite.compose", reject=True, source=dict(src, first=0, last=2))
    changes = [dict(action="addLayer", name="Glint"),
               dict(action="line", x=1, y=1, x2=5, y2=1, color="#ffff00", through=2, hold=3),
               dict(action="shift", region=[1, 1, 5, 1], dx=0, dy=1, through=1)]
    made = tool("sprite.compose", source=dict(width=8, height=8, count=3), edits=changes)
    doc = made["document"]
    cells = doc["layers"][1]["cells"]
    assert cells[0] == cells[1] != cells[2] and doc["holds"] == [3]*3
    for bad in [dict(action="clear", region=[1,1,8,8]), dict(action="clear", through=3),
                dict(action="selectLayer", layer=2), dict(action="moveLayer", to=-1)]:
        tool("sprite.compose", reject=True, source=dict(document=doc), edits=[bad])
    save = dict(path="Torch.picosprite", source=dict(document=doc))
    path = Path(work)/save["path"]
    tool("sprite.compose", preview=True, **save)
    assert not path.exists()
    tool("sprite.compose", confirm=True, **save)
    assert json.loads(path.read_text()) == doc
    tool("sprite.compose", reject=True, confirm=True, **save)
    return doc


def check_strips(data, index, motion):
    """Run the device compositor on the exported records with a host GS8 buffer."""
    import io
    from types import SimpleNamespace
    class Buffer:
        def __init__(self, pixels, w, h, kind=0):
            self.pixels, self.w = pixels, w

        def pixel(self, x, y, ink):
            self.pixels[y*self.w+x] = ink

        def blit(self, src, x, y, key, palette=None):
            for i, pixel in enumerate(src.pixels):
                v, u = divmod(i, src.w)
                if palette:
                    pixel = palette.pixels[pixel]
                if pixel != key and 0 <= x+u < 320 and 0 <= y+v < 16:
                    self.pixel(x+u, y+v, pixel)

    env = {}
    exec((root/"scene/king.py").read_text(), env)
    device = (root/"scene/king_device.py").read_text()
    exec(device[device.index("def adv_record"):device.index("def adv_icon")] +
         device[device.index("def adv_speech"):device.index("def adv_reward")], env)
    raw = bytearray(5120)
    screen = bytearray(320*240)
    def draw(at, size, pixels):
        pos = at[1]*320
        screen[pos:pos+len(pixels)] = pixels
    env.update(gc=SimpleNamespace(mem_free=lambda: 80000, collect=lambda: None),
               framebuf=SimpleNamespace(FrameBuffer=Buffer, GS8=0), Vector=lambda x,y:(x,y),
               adv_origin=0, adv_file=io.BytesIO(data), adv_index=index,
               adv_canvas=Buffer(raw,320,16), adv_buffer=raw, adv_letters={},
               adv_palette=Buffer(bytearray([227,0,255]),3,1))
    info = env["adv_record"](35)[0]
    game = env["Game"](env["adv_story"], "", info)
    env["adv_game"] = game
    env["adv_scene"](0)
    assert [row[0] for row in env["adv_layers"]] == [17, 0, 16]
    assert env["adv_mask"](-4, 8) == 1
    game.key(king.OK)
    game.key(king.OK)
    assert game.motion()["speech"] == motion["speech"]
    env["adv_world"](SimpleNamespace(image_bytearray=draw), game.view(), game.motion(True), 32767)
    assert screen[196*320+42] == 224  # red flame in front of the white player
    assert screen[190*320+42] == 255 and screen[0] == 3
    assert env["adv_letters"][ord("A")-32].pixels == env["glyph"](ord("A")-32)
    assert 255 in screen[:159*320]

    # Two equal-sized animations must never overwrite one another's current
    # frame. Count cache hits, eviction and the low-memory fallback separately.
    texture = env["adv_texture"]
    # Portraits must use the existing strip, including after a fragmented
    # heap can no longer provide a contiguous 3,600-byte allocation.
    env["adv_file"] = io.BytesIO(b"p"*3600 + b"x")
    pixels = env["adv_pixels"](3600)
    assert pixels.obj is raw and bytes(pixels)==b"p"*3600
    try:
        env["adv_pixels"](1024)
    except ValueError:
        pass
    else:
        raise AssertionError("Truncated icons must not show stale strip pixels")
    env["adv_file"] = io.BytesIO(bytes(range(48)))
    pool, other = [], []
    pinned = texture(other, 0, 2, 2)
    for offset in range(0, 32, 4):
        texture(pool, offset, 2, 2)
    first = texture(pool, 0, 2, 2)
    assert env["adv_file"].tell() == 32 and first.pixels == bytes(range(4))
    texture(pool, 32, 2, 2)
    assert len(pool) == 8 and [entry[0] for entry in pool] == [32, 28, 24, 20, 16, 12, 8, 4]
    env["gc"].mem_free = lambda: 1024
    assert texture(pool, 36, 2, 2, True).pixels == bytes([37, 36, 39, 38])
    assert texture(pool, 36, 2, 2).pixels == bytes(range(36, 40))
    assert pinned.pixels == bytes(range(4))
    # Walking keeps recently used poses. A long background loop retains
    # its original pinned-frame policy instead.
    poses = []
    for offset in (0,4,0,8):
        env["gc"].mem_free = lambda: 80000 if len(poses)<2 else 1024
        texture(poses, offset, 2, 2, poses=True)
    assert [entry[0] for entry in poses] == [8,0]
    # A low frame-end reading should avoid scanning the heap per texture.
    # With headroom again, a fresh check must still veto unsafe growth.
    scans = []
    env["gc"].mem_free = lambda: scans.append(True) or 1024
    env["adv_cache_room"] = False
    texture(poses, 12, 2, 2, poses=True)
    assert not scans and len(poses) == 2
    env["adv_cache_room"] = True
    texture(poses, 16, 2, 2, poses=True)
    assert scans == [True] and len(poses) == 2
    loop = [None]*11
    loop[0] = 16
    loop[3], loop[4], loop[9], loop[10] = 2, 2, other, 8
    long_clip = loop.copy()
    long_clip[9], long_clip[10] = other.copy(), 9
    wide = loop.copy()
    wide[3], wide[4], wide[9] = 64, 75, other.copy()
    hidden = loop.copy()
    hidden[9] = []
    env["adv_layers"] = [long_clip, wide, hidden, loop]
    env["gc"].mem_free = lambda: 80000
    env["adv_reserve"]()
    assert len(other) == 8 and other[-1][0] is None
    assert len(long_clip[9]) == len(wide[9]) == 1 and not hidden[9]
    env["gc"].mem_free = lambda: 1024
    for offset in range(0, 32, 4):
        assert texture(other, offset, 2, 2).pixels == bytes(range(offset, offset+4))
    env["adv_file"].seek(0)
    for offset in range(0, 32, 4):
        texture(other, offset, 2, 2)
    assert env["adv_file"].tell() == 0
    other = [other[-1]]
    pinned = other[0][2]

    # Simulate a fragmented heap even when the reported free total is high.
    env["gc"].mem_free = lambda: 80000
    env["adv_base"] = [b"cached scenery"]
    def fragmented(size):
        if env["adv_base"]:
            raise MemoryError
        return bytearray(size)
    env["bytearray"] = fragmented
    assert texture(other, 40, 2, 2) is pinned
    assert pinned.pixels == bytes(range(40, 44))
    assert env["adv_base"] and len(other) == 1
    assert texture([], 44, 2, 2).pixels == bytes(range(44, 48))
    assert not env["adv_base"]
    env["gc"].mem_free = lambda: 1024  # force reuse of the only cached pose
    env["adv_file"] = io.BytesIO(b"abc")
    for load in (lambda: env["adv_asset"](0,4), lambda: texture(other, 0, 2, 2)):
        try:
            load()
        except ValueError:
            pass
        else:
            raise AssertionError("Truncated adventure image accepted")
    assert not other  # overwritten frame cannot be a cache hit on retry
    env["adv_file"] = io.BytesIO(b"abcd")
    assert texture(other, 0, 2, 2).pixels == b"abcd"
    def exhausted(size):
        raise MemoryError
    env["bytearray"] = exhausted
    try:
        texture([], 0, 2, 2)
    except MemoryError:
        pass
    else:
        raise AssertionError("A required texture must fail once no cached strips remain")


def replay_package(work, filename, checkpoints):
    """Compare the exported room records with desktop Play at the same ticks."""
    import io
    tool("build.package", path=filename)
    if os.getenv("STUDIO_MOTION_CAPTURE"):
        output = Path(os.environ["STUDIO_MOTION_CAPTURE"])
        output.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(Path(work)/filename, output/filename)
    with zipfile.ZipFile(Path(work)/filename) as z:
        data = z.read(next(n for n in z.namelist() if n.endswith(".dat")))
    env = dict(json=json,adv_file=io.BytesIO(data), adv_index=json.loads(data.split(b"\n", 1)[0]), adv_origin=0)
    device = (root/"scene/king_device.py").read_text()
    exec(device[device.index("def adv_record"):device.index("def adv_asset")], env)
    info, env["adv_rooms"], env["adv_stages"] = env["adv_record"](35)
    game = king.Game(env["adv_story"], "", info)
    game.title, game.menu = False, []
    game.move(info.get("start",0))
    keys = []
    for steps in checkpoints:
        for key in steps:
            game.key(king.TICK if key == "tick" else names.index(key))
        keys.extend(steps)
        actual = tool(operation="play", fromRoom=True, keys=keys)
        expected = dict(view=game.view(), flags=game.flags, motion=game.motion())
        metadata = {"front", "points", "states", "events", "busy", "reactions", "spell"}
        assert metadata <= expected["motion"].keys()
        assert game.motion(True) == {k:v for k,v in expected["motion"].items() if k not in metadata}
        assert {k:actual[k] for k in expected} == json.loads(json.dumps(expected)), (filename, len(keys), actual, expected)
        yield actual


def check_cinema():
    current = tool(operation="cinematics")
    opening, reward = current["sequences"]
    links = current["bindings"]
    assert current["tickMs"] == 120 and [b["spot"] for b in links] == [0, 4]
    assert all(b["sequence"] == reward["id"] for b in links)
    for frame in [0, 8, 9, 16, 9]:
        cut = tool(operation="cinematics", sequenceId=opening["id"], atMs=frame*120)
        actual = tool(operation="play", keys=["enter"]*8+["tick"]*frame)
        shot = cut["motion"]["shot"]
        assert shot == actual["motion"]["shot"] and cut["previewPng"]
        if frame == 9:
            assert shot["swap"] == 9 and shot["flash"] and shot["stars"]
            assert shot["sound"] == "chime" and shot["event"] == "swap"
    tool(operation="cinematics", sequenceId=opening["id"], atMs="100", invalid_argument="atMs")
    for ms in (-120, 25, opening["duration"]):
        tool(operation="cinematics", sequenceId=opening["id"], atMs=ms, reject=True)
    args = dict(operation="editCinematics", sequences=[opening, reward], bindings=links)
    for bad in [dict(sequences=[opening, opening]), dict(sequences=[dict(opening, cues=[]), reward]),
                dict(sequences=[opening, dict(reward, duration=125)]), dict(bindings=links*2),
                dict(bindings=[dict(links[0], sequence=opening["id"])]),
                dict(sequences=[opening, dict(reward, cues=reward["cues"]*2)]),
                dict(sequences=[opening, dict(reward, cues=[dict(reward["cues"][0], actor=99)])])]:
        tool(preview=True, reject=True, **dict(args, **bad))
    args.update(sequences=[opening, dict(reward, name="A small victory")], bindings=links[1:])
    assert not tool(preview=True, **args)["applied"]
    assert tool(operation="cinematics")["bindings"] == links
    change = dict(args, confirm=True, revision=current["revision"])
    assert tool(**change)["applied"]
    tool(reject=True, **change)
    assert tool(operation="cinematics")["bindings"] == links[1:]
    tool("studio.undo", revision=tool("studio.status")["revision"])
    assert tool(operation="cinematics")["sequences"] == [opening, reward]
    assert tool(operation="cinematics")["bindings"] == links

    def pickup():
        g = king.Game(records.__getitem__, "")
        for key in [king.OK]*8 + [king.RIGHT, king.CANCEL] + [king.LEFT]*15 + [king.OK,king.DOWN]+[king.OK]*3:
            g.key(key)
        assert not g.intro and g.shot["id"] == "pocket" and g.items() == ["Wax"]
        return g

    history = None
    for keys in [[king.TICK]*16, [king.OK], [king.TICK]*5+[king.CANCEL]]:
        g = pickup()
        for key in keys:
            g.key(key)
        assert not (g.film or g.shot or g.active or g.menu or g.loot or g.pages)
        assert g.items() == ["Wax"] and g.flags == ["wax", "Wax"]
        if history is None:
            history = g.history
        assert history == g.history and history[-1][3] == "Mine. Provisionally."
        g.key(king.OK)
        assert g.menu and "Take some wax" not in g.menu
    g = pickup()
    g.key(king.RIGHT)
    assert not g.film and g.walking and g.items() == ["Wax"]
    g = pickup()
    g.move(1)
    g.key(king.BAG)
    assert g.menu and not g.shot and not g.film and g.items() == ["Wax"]


def check_debug(work):
    """Diagnose the unreachable wax action, repair it and step the real transfer."""
    def edit(name, **args):
        return tool(name, revision=tool("studio.status")["revision"], **args)

    def debug(action="inspect", **args):
        return edit("adventure.king", operation="debug", action=action, **args)

    project = Path(tool("project.create", path="Debug", example="king")["project"])
    source = project.parent/"scenes"/"01 Throne Room.picoscene"
    before = source.read_bytes(), project.read_bytes()
    # The MCP test process has an isolated XDG_DATA_HOME under work.
    slot = Path(work)/"Pico Scene Studio"/("king-"+json.loads(before[1])["assetProject"].strip("{}")+".sav")
    slot.parent.mkdir(parents=True,exist_ok=True)
    slot.write_bytes(b"untouched test save")
    graph = tool("graph.list")["nodes"]
    condition = next(n["index"] for n in graph if n["op"] == "missing" and n["value"] == "wax")
    assert {"wax", "Wax"} <= set(debug()["choices"])
    assert debug("start", index=condition, seed=["wax"], preview=True)["valid"]
    debug("start", seed=["not_an_item"], reject=True)
    debug("start", seed=["Wax", "Wax"], reject=True)
    debug("configure", breakpoint=len(graph), reject=True)
    assert not debug()["active"]
    edit("graph.update_node", index=condition, op="has", value="wax")
    broken = tool("studio.status")["revision"]
    debug("configure", breakpoint=condition, overlay=False)
    r = debug("start")
    assert r["areas"] and not r["overlay"] and r["ranges"][0]["active"]
    assert r["actors"][0]["name"] == "Pip" and not r["items"]
    r = debug("input", key="enter")
    event = r["events"][-1]
    assert r["paused"] and event["index"]==condition and not event["passed"]
    assert event["expected"] and not event["actual"] and event["name"]=="wax"
    debug("input", key="enter", reject=True)
    debug("input", key="s", reject=True)
    assert "Take some wax" not in debug("resume")["view"][6]
    assert debug("start", index=condition, seed=["wax"])["events"][-1]["passed"]
    assert tool("studio.status")["revision"] == broken
    edit("graph.update_node", index=condition, op="missing", value="wax")
    assert not debug()["active"]
    tool("adventure.king",operation="debug",action="start",revision=broken,reject=True)
    r = debug("start", index=condition)
    assert r["paused"] and r["events"][-1]["passed"] and not r["flags"]
    r = debug("step")
    assert r["events"][-1]["field"] == 3 and "Drips" in r["view"][5]
    debug("configure", breakpoint=condition+2, overlay=True)
    debug("resume")
    debug("input",key="enter")
    r = debug("input",key="enter")
    assert r["suspended"] and not r["flags"] and not r["items"]
    r = debug("step")
    assert r["suspended"] and r["flags"] == ["wax"] and not r["items"]
    r = debug("resume")
    assert r["items"] == ["Wax"] and r["overlay"]
    assert tool("play.inspect")["debug"]["items"] == ["Wax"]
    debug("pause")
    assert debug()["paused"]
    assert not debug("stop")["active"]
    assert not debug("start")["items"]
    debug("input",key="s",reject=True)
    tool("play.stop")
    assert before == (source.read_bytes(),project.read_bytes())
    assert slot.read_bytes() == b"untouched test save"
    # Undo still belongs to the project, even after a debug session.
    edit("studio.undo")
    assert tool("graph.list")["nodes"][condition]["op"] == "has"
    edit("studio.undo")
    assert tool("graph.list")["nodes"] == graph
    # A one-shot stop on a delayed item transfer must outlive the dialogue.
    assert "Drips" in debug("start", index=condition+3)["view"][5]
    debug("input",key="enter")
    r = debug("input",key="enter")
    assert r["suspended"] and r["events"][-1]["effect"] == "Wax"
    debug("stop")
    # Standard play commands use the displayed (one-based) badge number.
    assert edit("play.breakpoint",row=condition+1)["breakpoint"] == condition+1
    assert tool("play.start",mode="debug")["debug"]["active"]
    assert tool("play.input",key="Return")["debug"]["suspended"]
    assert tool("play.breakpoint",operation="inspect")["events"][-1]["index"] == condition
    tool("play.breakpoint",operation="resume")
    assert tool("play.pause")["debug"]["paused"]
    assert not tool("play.start")["debug"]["paused"]
    tool("play.stop")
    assert not tool("play.breakpoint",operation="clear")["breakpoint"]
    # The next room owns a fresh session and must never inherit the old marker.
    debug("start",index=condition)
    edit("project.open_level",room="scenes/02 Courtyard.picoscene")
    assert not debug()["active"] and debug()["breakpoint"] == -1
    assert debug("start",seed=["Wax"])["room"] == 1
    debug("stop")


def check_mixed(work):
    """Use actual Play Game input for the same route as mixed_sim.py."""
    def edit(command, **args):
        return tool(command, revision=tool("studio.status")["revision"], **args)

    project = tool("project.create", path="Mixed", example="moonvault")["project"]
    flow = tool("flow.inspect")
    graph = flow["graph"]
    assert {v["engine"] for v in flow["levels"].values()} == {"room", "tiles", "adventure"}
    assert "item:Key" in flow["levels"]["scenes/Lumen.picoscene"]["progress"]
    assert "flag:flag_open" in flow["levels"]["scenes/Dungeon.picoscene"]["progress"]
    for node, change in [("n1",dict(resume=0)), ("n1",dict(resume=4)), ("n1",dict(checkpoint=True)),
                         ("n2",dict(carry="item:Unknown")), ("n2",dict(carry="flag:end")),
                         ("n3",dict(checkpoint="yes")), ("n4",dict(resume=1))]:
        tool("flow.check", graph=dict(graph, **{node:dict(graph[node],**change)}), reject=True)
    for port in (0, 1):
        preview = edit("flow.edit", graph=graph, operation="removeButton", id="n1", port=port)["graph"]
        assert preview["n1"].get("resume") == (1 if port == 0 else None)
    assert tool("flow.inspect")["graph"] == graph
    assert tool("build.check")["rooms"] == 3
    tool("build.package", path="mixed.zip")
    with zipfile.ZipFile(Path(work)/"mixed.zip") as archive:
        assert archive.testzip() is None
        assert all(text in archive.read("README.txt") for text in
                   (b"Left and Right walk", b"Left and Right to turn", b"tile levels"))

    def check(engine, bag, flags, status=None):
        for _ in range(60):
            game = tool("play.inspect")["game"]
            if game.get("engine") == engine:
                break
            time.sleep(.02)
        assert game.get("engine") == engine, str(game)[:240]
        if status:
            assert game["checkpoint"] == status, game["checkpoint"]
        assert game["state"]["bag"] == bag and sorted(game["state"]["flags"]) == sorted(flags)
        return game["state"]

    def key(*keys):
        for k in keys:
            tool("play.input", key=k)
    def enter(n):
        key(*(["Return"]*n))
    def restart():
        tool("play.stop")
        tool("project.open", path=str(project))
        edit("play.project")
        key("Down", "Return")

    edit("play.project")
    enter(1)
    check("adventure", {}, [], "Saved")
    enter(3)
    check("adventure", {"Key":1}, ["Key"])
    enter(3)
    for lap in range(2):
        check("room", {"Key":1}, [], "Saved")
        if not lap:
            restart()
            check("room", {"Key":1}, [], "Resumed")
        key("E")
        check("room", {}, ["flag_open"])
        enter(1)
        check("tiles", {}, ["flag_open"], "Saved")
        if not lap:
            restart()
            check("tiles", {}, ["flag_open"], "Resumed")
        for c in "RRRLDDLLDDRRDDLLDDRRRRRRRRRU":
            key(dict(U="Up",D="Down",L="Left",R="Right")[c])
        check("tiles", {}, ["flag_open","flag_lit"])
        enter(1)
        check("adventure", {}, ["flag_lit"], "Saved")
        if not lap:
            restart()
            check("adventure", {}, ["flag_lit"], "Resumed")
        enter(2)
        assert "moon is back on" in check("adventure", {}, ["flag_lit"])["view"][5]
        if not lap:
            enter(2)
            key("Down","Return")
            enter(1)
    tool("play.stop")
    # The slot belongs to a copy and survives layout changes only.
    moved = dict(graph, n4=dict(graph["n4"], x=800))
    edit("flow.save", graph=moved, overwrite=True)
    edit("play.project")
    key("Down", "Return")
    check("adventure", {}, ["flag_lit"], "Resumed")
    tool("play.stop")
    edit("play.project")
    enter(1)
    check("adventure", {}, [], "Saved")
    tool("play.stop")

    # A tile opening must still include the dungeon renderer and map.
    paired = dict(start=dict(kind="start", to=["n4"]),
                  n4=dict(graph["n4"], to=["n3",""]), n3=graph["n3"])
    edit("flow.save",graph=paired,overwrite=True)
    assert tool("build.check")["rooms"] == 2
    tool("build.package",path="tile-first.zip")
    edit("flow.save",graph=graph,overwrite=True)


def check_motion(work):
    def edit(command="adventure.king", **args):
        return tool(command, revision=tool("studio.status")["revision"], **args)

    project = tool("project.create", path="Motion", example="king")["project"]
    m = dict(actors={"0":dict(speed=5), "14":dict(speed=14)},
             routes={"1":dict(name="Wick",points=[[36,210],[24,214]])})
    for invalid in [dict(actors={"0":dict(speed=25)}), dict(actors={"8":{}}), dict(areas=[[0,0,1,1]]),
                    dict(routes={"2":dict(name="Lost",points=[])}), dict(actors={"0":dict(states=dict(idle="Gone"))})]:
        tool(operation="editMotion",motion=invalid,preview=True,reject=True)
    assert tool(operation="editMotion",motion=m,preview=True)["motion"] == m
    assert not tool(operation="motion")["motion"]
    edit(operation="editMotion",motion=m,confirm=True)
    edit("studio.undo")
    assert not tool(operation="motion")["motion"]
    edit("studio.redo")
    for cue in [dict(actor=0,state="walk",route=3),dict(actor=14,state="exit",when="3"),
                dict(actor=0,state="exit"),dict(actor=14,state="lost")]:
        edit("graph.add_step",op="motion",index=2,cue=cue,preview=True,reject=True)
    for cue in [dict(actor=0,state="walk",route=1,when="before"),
                dict(actor=0,state="shock",when="2"),dict(actor=14,state="exit")]:
        edit("graph.add_step",op="motion",index=2,cue=cue)
    # A room exit cannot play a local reward. Detach this one use first.
    edit("graph.add_step",op="go",value="1",index=2,reject=True)
    cuts = tool(operation="cinematics")
    edit(operation="editCinematics", sequences=cuts["sequences"], confirm=True,
         bindings=[b for b in cuts["bindings"] if b["spot"] != 0])
    edit("graph.add_step",op="go",value="1",index=2)
    steps = [n for n in tool("graph.list")["nodes"] if n["op"]=="motion"]
    assert "Wick" in steps[0]["display"] and "Dr Mortis" in steps[2]["display"]
    edit("graph.update_node",index=steps[1]["index"],cue=dict(steps[1]["cue"],ticks=5))
    edit(operation="editMotion",motion={},preview=True,reject=True)
    edit("scene.save",overwrite=True)
    tool("project.open",path=str(project))
    assert tool(operation="motion")["motion"] == m
    tick = ["tick"]
    checks = [["enter","down","enter"], tick+["right","enter"], tick*4, ["enter"], ["enter"]+tick*5,
              ["enter"], ["enter","i"]+tick*7, tick*5, tick*4]
    begin, walk, talk, shock, line, pickup, leave, edge, end = replay_package(work,"motion.zip",checks)
    assert begin["motion"]["states"]["0"] == "walk" and 0 in begin["motion"]["mirrored"]
    assert walk["view"][1:3] == [37,210] and not walk["flags"]
    assert talk["view"][1:3] == [24,214] and talk["view"][4] == "Pip" and not talk["flags"]
    assert shock["motion"]["reactions"]["0"] == king.SHOCK and line["view"][4] == "King"
    assert pickup["motion"]["states"]["0"] == "pickup" and pickup["flags"].count("Wax")==1
    assert leave["motion"]["states"]["14"] == "exit" and edge["motion"]["offsets"]["14"] == -70
    assert edge["view"][0] == 0 and end["view"][0] == 1 and end["flags"].count("Wax")==1
    assert pickup["motion"]["loot"] == [0] and not edge["motion"]["loot"] and not end["motion"]["loot"]
    edit("graph.add_step", op="motion",index=2,cue=dict(actor=0,state="pickup",when="before",ticks=4))
    before = ["enter","down","enter"]+tick*5
    assert tool(operation="play",fromRoom=True,keys=before)["flags"] == []
    before += tick*4
    reach = tool(operation="play",fromRoom=True,keys=before)
    assert reach["flags"] == ["Wax"] and reach["view"][4] == "Pip"
    after = tool(operation="play",fromRoom=True,keys=before+["enter"]+tick*5+["enter"])
    assert after["flags"].count("Wax")==1 and after["motion"]["states"]["14"]=="exit"
    edit("studio.undo")


def check_dialogue(work, edit):
    def lines():
        return [n for n in tool("graph.list")["nodes"] if n["op"] == "say"]

    original = lines()
    talk = next(n for n in original if n["dialogue"].get("id") == "talk")
    field = talk["dialogue"]
    page = field["pages"][0]
    preview = tool(operation="dialogue", page=page, search="talk_line")
    assert len(preview["lines"]) == 1 and preview["lines"][0]["speaker"] == 8
    assert preview["previewPng"] and preview["pose"] >= 0
    keys = ["right"]*35 + ["enter"]*2
    play = tool(operation="play", keys=keys, search="Lumen")
    assert play["motion"]["speech"] == preview["speech"] and play["motion"]["face"] == 8
    assert play["history"] == [[0, 8, "Lumen", page["text"], "talk_line"]]
    assert not tool(operation="play", keys=keys, search="No such line")["history"]
    for bad in [dict(speaker=12), dict(color="purple"), dict(expression="missing")]:
        tool(operation="dialogue",page=dict(page,**bad),reject=True)
        edit("graph.update_node",index=talk["index"],dialogue=dict(field,pages=[dict(page,**bad)]),reject=True)
    edit("graph.update_node",index=talk["index"],dialogue=dict(field,parent="age"),reject=True)
    edit("graph.remove",indices=[talk["index"]-2],reject=True)
    reply = dict(label="Surprise", once=True, pages=[dict(text="A cake?",speaker=8,key="cake")])
    args = dict(index=talk["index"],op="reply",dialogue=reply)
    edit("graph.add_step", preview=True, **args)
    assert lines() == original
    edit("graph.add_step", **args)
    child = next(n for n in lines() if n["dialogue"].get("label")=="Surprise")
    assert child["dialogue"]["parent"] == "talk"
    assert "Surprise" in tool(operation="play",keys=keys+["enter"])["view"][6]
    edit("graph.remove",indices=[child["index"]-1])
    assert lines()==original
    edit("studio.undo")
    assert len(lines())==len(original)+1
    edit("studio.undo")
    edit("graph.update_node",index=talk["index"],dialogue=dict(field,pages=[
        dict(page, text="Different words"), dict(text="Really?",speaker=0,expression="shock")]))
    assert tool(operation="play",keys=keys+["enter"])["view"][4:6] == ["Player","Really?"]
    assert tool(operation="dialogue",search="Different words")["lines"][0]["key"]=="talk_line"
    edit("studio.undo")
    assert lines()==original
    # Compare Play and the actual SD room records, including failed inventory use.
    ok = ["enter"]
    take = ok+["down"]+ok*2
    checks = [keys+ok*3, ok*3, ["esc"]+["left"]*26+take, take[:-1],
              ok+["right"]*16+["i","enter"], ok+["left"]*25+take[:-1]+["tick"]*22+ok+["tick"]*6+ok+["tick"]*21,
              ["right"]*4+take[:-1]+["tick"]*14+ok+["i","enter","down","enter","enter"],
              ["i","enter","enter"], ["right"]*10+ok*3,
              ["esc","i","enter","enter"], ["right"]*13+ok*2+["right"]*35+ok*2]
    age, again, wick, empty, failed, wax, taper, lit, fallback, gift, returned = replay_package(work,"birthday.zip",checks)
    assert "seen_0_age" in age["flags"] and "How old are you?" not in again["view"][6]
    assert "Wick" in wick["flags"] and "already took" in empty["view"][5]
    assert "needs wax" in failed["view"][5] and "Wax" in wax["flags"]
    assert "Taper" in taper["flags"] and "Wax" not in taper["flags"] and "Wick" not in taper["flags"]
    assert "Lit_taper" in lit["flags"] and fallback["view"][6] == ["Is this bright enough?","Leave"]
    assert "flag_done" in gift["flags"] and "Lit_taper" not in gift["flags"]
    assert "Best birthday" in returned["view"][5]


def check_art(work):
    def edit(command="adventure.king", **args):
        return tool(command, revision=tool("studio.status")["revision"], **args)

    def apply(**args):
        return edit(confirm=True, **args)

    def save():
        edit("scene.save", overwrite=True)

    example = tool("project.create", path="Moon", example="candlelight")["project"]
    assert json.loads(Path(example).read_text())["assetProject"] != json.loads(
        (root/"examples/Candlelight/Candlelight.picoproject").read_text())["assetProject"]
    check_dialogue(work,edit)
    assert len(tool(operation="sprite",kind="shared")["sprites"][0]["uses"]) == 3
    assert tool(operation="play",keys=["right"]*25)["motion"]["front"] == [18]
    assert tool(operation="play",keys=["enter","enter"])["motion"]["speech"] == tool(operation="font")["speech"]
    tick = ["tick"]
    checks = [["enter","down","enter"]+tick, tick*21, ["enter"], tick*6+["enter"],
              tick*7, tick*14, ["enter","down","enter"], tick*14]
    walk, speak, react, take, exit, gone, enter, back = replay_package(work,"moon.zip",checks)
    assert walk["motion"]["poses"][0] == 2 and speak["motion"]["poses"][0] == 14
    assert react["motion"]["poses"][0] == 30 and take["motion"]["poses"][0] == 10
    assert exit["motion"]["poses"][8] == 5 and gone["motion"]["poses"][8] == -1
    assert enter["motion"]["offsets"]["8"] > 100 and back["motion"]["states"]["8"] == "talk"
    assert back["flags"] == ["Wax"]
    profile = tool(operation="motion")["motion"]
    profile["actors"]["0"]["states"]["salute"]="Reach"
    apply(operation="editMotion",motion=profile)
    edit("graph.add_step",index=0,op="motion",cue=dict(actor=0,state="salute",when="before"))
    state=tool(operation="play",keys=["enter","enter"])
    assert state["motion"]["poses"][0] == 10
    del profile["actors"]["0"]["states"]["salute"]
    tool(operation="editMotion",motion=profile,preview=True,reject=True)
    edit("studio.undo")
    edit("studio.undo")
    assert tool(operation="play",keys=["right"]*14+["up"]*16)["view"][2] == 172
    assert tool(operation="play",keys=["up"]*16)["view"][2] == 191
    assert tool(operation="play",keys=["left"])["motion"]["mirrored"] == [0]
    edit("project.create_level",name="Fly",duplicate=True)
    assert tool(operation="motion")["motion"] == profile
    assert tool(operation="play",fromRoom=True,keys=["enter","down","enter"])["motion"]["states"]["0"] == "walk"
    project = tool("project.create", path="Light", preset="adventure")["project"]
    base = tool(operation="font", text="A ~")
    assert len(base["seed"]) == 95 and base["packageBytes"] == 0
    font = dict(base["font"], style="shadow", spacing=1, baseline=6, weight=1,
                glyphs={"A":dict(width=4, rows=[15]*9), "~":dict(width=3, rows=[2,7,2]+[0]*6)})
    tool(operation="editFont", font=dict(font, weight=3), preview=True, reject=True)
    tool(operation="editFont", font=dict(font, glyphs={"#":dict(width=1, rows=[2]*9)}), preview=True, reject=True)
    preview = tool(operation="editFont", font=font, text="A ~", preview=True)
    assert preview["previewPng"] != base["previewPng"] and preview["cacheBytes"] > base["cacheBytes"]
    assert not tool(operation="font")["owner"]
    apply(operation="editFont", font=font)
    edit("studio.undo")
    assert not tool(operation="font")["owner"]
    edit("studio.redo")
    assert tool(operation="font", text="A ♥")["missing"] == "♥"
    paint = dict(operation="editSprite", kind="background", edits=[
        dict(action="fill",x=0,y=0,color="blue"), dict(action="addLayer",name="Wall"),
        dict(action="line",x=5,y=77,x2=70,y2=77,color="green")])
    tool(preview=True, **paint)
    assert "backdrop" not in tool(operation="inspect")["room"]
    painted = apply(**paint)
    apply(operation="editSprite",kind="player",edits=[dict(action="fill",x=1,y=1,color="white")])
    fire = dict(clip="Burn", pivot=[4,8], points={"Wick":[4,0]}, event="Glow")
    edits = [dict(action="mark", frame=1, through=2, mark=fire),
             dict(action="fill", x=1,y=1, frame=1,through=2,color="red"),
             dict(action="pencil", x=1,y=1, frame=2,color="yellow")]
    source = dict(name="Candle", width=8, height=8, count=3)
    tool("sprite.compose",source=source,edits=[dict(action="mark",mark={"pivot":[10,0]})],reject=True)
    moved = tool("sprite.compose",source=source,edits=edits+[dict(action="reverse")])
    assert moved["marks"] == [fire,fire,{}]
    def shared(action, **args):
        return apply(operation="editSprite",kind="shared",action=action,**args)
    clip = shared("publish",source=source,edits=edits)["clip"]
    for x in [42,92,122]:
        shared("placeShared",clip=clip,x=x,y=200)
    shared("detach",index=2)
    shared("editShared",clip=clip,edits=[dict(action="pencil",frame=1,x=0,y=0,color="green")])
    cells = [tool(operation="sprite",kind="props",index=i,frame=1)["png"] for i in range(3)]
    assert cells[0] == cells[1] != cells[2]
    room = tool(operation="inspect")["room"]
    room["props"].pop()
    del room["clips"]["props:2"]
    room["props"][0].append(dict(front=True,clip="Burn"))
    room["props"][1].append(dict(scroll=50,drift=2,clip="Burn"))
    room["spots"] = [dict(name="Light", x=42, rules=[["Look","","","Player: A ~"]])]
    apply(operation="editRoom",room=room)
    save()
    edit("project.create_level",name="Loft",kind="adventure")
    assert "backdrop" not in tool(operation="inspect")["room"]
    assert not tool(operation="font")["editable"]
    tool(operation="removeFont",preview=True,reject=True)
    edit("project.open_level",room="scenes/Start.picoscene")
    font["glyphs"]["A"]["rows"][3]=0
    apply(operation="editFont",font=font)
    save()
    tool("project.open",path=project)
    edit("project.open_level",room="scenes/Loft.picoscene")
    assert tool(operation="font")["font"] == font
    edit("project.open_level",room="scenes/Start.picoscene")
    assert tool(operation="sprite",kind="background")["document"] == painted["document"]
    state = tool(operation="play",keys=["right","tick"])
    motion = state["motion"]
    assert motion["front"] == [16] and motion["events"] == [[16,"Glow"],[17,"Glow"]]
    assert motion["points"]["16"]["Wick"] == [42,192]
    assert motion["offsets"]["17"] == 2-(state["view"][1]-42)//2
    talk = tool(operation="play",keys=["enter","enter"])["motion"]
    assert talk["speech"] == tool(operation="font")["speech"] and talk["speech"][3] == ["A ~"]
    tool("build.package",path="light.zip")
    with zipfile.ZipFile(Path(work)/"light.zip") as archive:
        data = archive.read(next(n for n in archive.namelist() if n.endswith(".dat")))
    offsets = json.loads(data.split(b"\n",1)[0])
    assert json.loads(data[offsets[35]:])[0]["lettering"] == font
    check_strips(data, offsets, talk)
    apply(operation="removeFont")
    assert tool(operation="font")["packageBytes"] == 0
    save()


def check_authoring(work):
    def edit(command, **args):
        return tool(command, revision=tool("studio.status")["revision"], **args)

    def save():
        edit("scene.save", overwrite=True)

    def spot(title, target):
        return {"name": title, "x": 42, "rules": [["Go", "", target, ""]]}

    # A ninth room must skip the special animation stages.
    edit("project.create_level", name="Tower", duplicate=True)
    assert tool(operation="inspect")["room"]["id"] == 8
    assert tool(operation="play", fromRoom=True, keys=[])["view"][0] == 13
    project = Path(tool("project.create", path="Harbour", starter="adventure")["project"])
    empty = tool(operation="inspect")["room"]
    assert empty["name"] == "Start" and not empty["background"]
    assert not any(empty.get(k) for k in ("cast", "props", "look", "spots", "clips", "intro"))
    assert not list(project.parent.rglob("*.png"))
    assert not json.loads(project.read_text()).get("adventure", {}).get("graphics")
    state = tool(operation="play", fromRoom=True, keys=["right", "tick"])
    assert state["motion"]["portrait"] == -1
    assert state["view"][4:] == ["", "", [], 0, False, [], False]
    for keys in ([], ["enter", "right", "tick"], ["esc", "esc"]):
        assert tool(operation="play", keys=keys)["view"][4:] == state["view"][4:]
    assert "Pip" not in str(tool(operation="play", keys=["enter", "i"])["view"])
    blank = tool(operation="sprite", kind="player")
    assert len(blank["frames"]) == 46
    assert blank["png"] == tool(operation="sprite", kind="player", frame=36)["png"]

    def packed_player(name):
        tool("build.package", path=name)
        with zipfile.ZipFile(Path(work)/name) as archive:
            data = archive.read(next(n for n in archive.namelist() if n.endswith(".dat")))
        offsets = json.loads(data.split(b"\n", 1)[0])
        assert len(set(offsets[13:17])) == 1  # no backdrop, default player, items or rewards
        assert len(set(offsets[30:36])) == 1  # no panels, portraits, marks or lens
        assert json.loads(data[offsets[17]:].split(b"\n", 1)[0])[0] == -1
        assert json.loads(data[offsets[35]:])[0]["blank"]
        return data, json.loads(data[offsets[17]:].split(b"\n", 1)[0])[1]

    assert not packed_player("blank.zip")[1]
    recipe = next(g["recipe"] for g in tool("asset.generators")["generators"] if g["kind"]=="Bottle")
    source = dict(name="Elixir", recipe=recipe, mode="still", size=24)
    prop = dict(operation="editSprite", kind="props", action="create", x=42, y=180, source=source)
    icon = tool("sprite.compose", source=source)["png"]
    assert tool(preview=True, **prop)["png"] == icon
    assert not tool(operation="inspect")["room"].get("props")
    edit("adventure.king", confirm=True, **prop)
    bottle = tool(operation="inspect")["room"]
    bottle["props"][0].append(dict(item="Elixir",hide=True))
    bottle["spots"] = [dict(name="Elixir", owner="props:0", x=42, rules=[["Pick up", "", "", ""]])]
    edit("adventure.king", operation="editRoom", room=bottle, confirm=True)
    edit("graph.add_step", index=0, op="give", value="Elixir")
    assert tool(operation="sprite", kind="props", index=0)["png"] == icon
    assert tool(operation="play", fromRoom=True, keys=["enter"]*2+["i"])["motion"]["bag"] == [0,-1]
    for _ in range(3):
        edit("studio.undo")
    assert not tool(operation="inspect")["room"].get("props")
    with zipfile.ZipFile(Path(work)/"blank.zip") as archive:
        controls = archive.read("README.txt")
        assert b"Left and Right walk" in controls and b"to turn" not in controls
    paint = dict(operation="editSprite", kind="player", pixels=[[22, 18, "#ff00ccff"]])
    proposed = tool(preview=True, **paint)
    assert proposed["png"] != blank["png"] == tool(operation="sprite", kind="player")["png"]
    edit("adventure.king", confirm=True, **paint)
    assert tool(operation="sprite", kind="player")["png"] == proposed["png"]
    data, tracks = packed_player("painted.zip")
    assert len(tracks) == 1 and tracks[0][:5] == [0, 0, 0, 44, 56]
    base, count = tracks[0][5:]
    assert count == 46 and data[base + 18*44 + 22] != 227
    assert data[base:base+44*56] == data[base+45*44*56:base+46*44*56]
    edit("studio.undo")
    assert tool(operation="sprite", kind="player")["png"] == blank["png"]
    for file, op in (("room1.png", "background"), ("item1.png", "importSprite")):
        shutil.copy(Path(__file__).resolve().parents[1]/"examples/King/assets/graphics"/file, Path(work)/file)
        preview = edit("adventure.king", operation=op, path=file, preview=True)
        path = preview.get("source") or preview["room"]["background"]
        assert not (project.parent/path).exists()
        applied = edit("adventure.king", operation=op, path=file, confirm=True)
        assert (project.parent/path).exists()
    save()
    edit("project.create_level", name="Quay", kind="adventure", preview=True)
    assert len(tool("project.inspect")["rooms"]) == 1
    edit("project.create_level", name="Quay", kind="adventure")
    quay = tool(operation="inspect")["room"]
    quay["spots"] = [spot("Return", "@0")]
    edit("adventure.king", operation="editRoom", room=quay, confirm=True)
    save()
    start = "scenes/Start.picoscene"
    edit("project.set_opening", room="scenes/Quay.picoscene", overwrite=True)
    assert tool(operation="play", keys=[])["view"][0] == 1
    edit("project.set_opening", room=start, overwrite=True)
    room = tool(operation="inspect")["room"]
    room.update(cast=[[9,119,194]], props=[[applied["source"],190,180]], spots=[spot("Gate", "@1")])
    edit("adventure.king", operation="editRoom", room=room, confirm=True)
    assert tool("project.inspect")["unreachable"] == []
    pickup = dict(room, cast=[[6, 90, 194, "Jo"], [8, 119, 194, "Jo"]],
                  props=[[applied["source"], 42, 180, {"item":"Fuse", "hide":True}]],
                  spots=[dict(name="Fuse", owner="props:0", x=42, rules=[["Pick up", "", "", "Jo #3: Hello!"]])])
    tool(operation="editRoom", room=pickup, preview=True)
    assert tool(operation="inspect")["room"] == room
    edit("adventure.king", operation="editRoom", room=pickup, confirm=True)
    assert tool(operation="inspect")["vocabulary"] == ["Fuse"]
    edit("graph.add_step", index=0, op="give", value="Unknown", preview=True, reject=True)
    edit("graph.add_step", index=0, op="give", value="Fuse")
    state = tool(operation="play", fromRoom=True, keys=["enter"]*2)
    assert state["motion"]["poses"][8] == 3 and state["motion"]["poses"][6] != 3
    # Identical labels must not redirect authored lines to the first actor.
    say = next(n for n in tool("graph.list")["nodes"] if n["op"]=="say")
    fields = dict(label="Pick up",verb="Take",pages=[dict(speaker=8,text="Hello!",key="greeting")])
    edit("graph.update_node",index=say["index"],dialogue=fields)
    structured = tool(operation="play", fromRoom=True, keys=["enter"]*2)
    assert structured["history"] == [[room["id"],8,"Jo #3","Hello!","greeting"]], structured["history"]
    assert structured["motion"]["poses"][6]!=3 and structured["motion"]["poses"][8]==3
    changed = tool(operation="inspect")["room"]
    changed["cast"][1][3]="Nova"
    edit("adventure.king",operation="editRoom",room=changed,confirm=True)
    assert tool(operation="play",fromRoom=True,keys=["enter"]*2)["view"][4:6]==["Nova","Hello!"]
    changed["cast"].pop()
    tool(operation="editRoom",room=changed,preview=True,reject=True)
    edit("studio.undo")
    edit("studio.undo")
    state = tool(operation="play", fromRoom=True, keys=["enter"]*3+["i"])
    assert state["motion"]["poses"][16] == -1 and state["motion"]["bag"] == [0,-1]
    assert state["view"][6] == ["Fuse","Leave"] and not state["view"][9]
    tool("build.package", path="fuse.zip")
    with zipfile.ZipFile(Path(work)/"fuse.zip") as archive:
        data = archive.read(next(n for n in archive.namelist() if n.endswith(".dat")))
        offsets = json.loads(data.split(b"\n", 1)[0])
        assert offsets[16]-offsets[15] == 1024
        assert len(set(data[offsets[15]:offsets[16]])) > 1
    edit("studio.undo")
    edit("studio.undo")
    assert tool(operation="inspect")["room"] == room
    # Carry a project item through a door. The second room has no local prop.
    def set_room(value):
        edit("adventure.king", operation="editRoom", room=value, confirm=True)
        save()
    pickup["spots"][0]["rules"] = [["Carry", "", "Fuse @1", ""]]
    set_room(pickup)
    edit("project.open_level", room="scenes/Quay.picoscene")
    assert tool(operation="inspect")["vocabulary"] == ["Fuse"]
    edit("graph.update_node", index=0, op="use", value="Fuse")
    edit("graph.add_step", index=0, op="take", value="Fuse")
    save()
    edit("project.open_level", room=start)
    assert tool(operation="play", keys=["enter"]*2+["i"])["motion"]["bag"] == [0,-1]
    used = tool(operation="play", keys=["enter"]*2+["i","enter"])
    assert used["view"][0] == 0 and not used["flags"]
    tool(operation="editRoom", room=room, preview=True, reject=True)
    edit("project.open_level", room="scenes/Quay.picoscene")
    set_room(quay)
    edit("project.open_level", room=start)
    set_room(room)
    document = check_sprite_sources(work)
    def shared(action, **args):
        return edit("adventure.king", operation="editSprite", kind="shared",
                    action=action, confirm=True, **args)

    created = shared("publish", source=dict(document=document))
    clip = created["clip"]
    save()
    edit("project.open_level", room="scenes/Quay.picoscene")
    assert not tool(operation="sprite", kind="shared")["sprites"][0]["editable"]
    shared("placeShared", clip=clip)
    save()
    edit("project.open_level", room=start)
    assert len(tool(operation="sprite", kind="shared", clip=clip)["uses"]) == 1
    tool(operation="editSprite", kind="shared", action="removeShared", clip=clip, preview=True, reject=True)
    updated = shared("editShared", clip=clip, edits=[dict(action="flipY", through=2)])
    assert updated["png"] != created["png"]
    edit("studio.undo")
    assert tool(operation="sprite", kind="shared", clip=clip)["png"] == created["png"]
    edit("studio.redo")
    save()
    edit("project.open_level", room="scenes/Quay.picoscene")
    def placed():
        return tool(operation="sprite", kind="props", index=0)
    assert placed()["png"] == updated["png"]
    tool(operation="editSprite", kind="shared", action="detach", index=0, preview=True)
    assert placed()["shared"] == clip
    shared("detach", index=0)
    assert "shared" not in placed() and placed()["png"] == updated["png"]
    save()
    edit("project.open_level", room=start)
    shared("removeShared", clip=clip)
    assert not tool(operation="sprite", kind="shared")["sprites"]
    save()
    player = tool(operation="sprite", kind="player")
    assert len(player["frames"]) == 46
    assert "Talk" in tool(operation="sprite", kind="cast", index=0)["frames"]
    assert "crate" in tool("asset.list")["assets"]
    turn = tool("sprite.compose", source={"asset": "crate", "mode": "turntable", "size": 32, "count": 8})
    assert len(turn["frames"]) == 8 and turn["width"] == 32
    tool("sprite.compose", source={"asset": "missing"}, reject=True)
    tool("sprite.compose", source={"sheet": turn["sheet"], "width": 33}, reject=True)
    tool("sprite.compose", source={}, edits=[{"action": "remove"}], reject=True)
    tool("sprite.compose", source={}, edits=[{"frame": 1, "hold": 2}], reject=True)
    edits = [{"action": "line", "x": 1, "y": 2, "x2": 14, "y2": 2, "color": "#ee0099", "hold": 3},
             {"action": "duplicate"}, {"action": "flipX", "hold": 2}, {"action": "moveFrame", "to": 2}]
    painted = tool("sprite.compose", source={"sheet": turn["sheet"]}, edits=edits)
    assert painted["holds"][:3] == [3, 1, 2] and painted["frame"] == 2
    new = dict(operation="editSprite", kind="props", action="create", x=75, y=140,
               source={"name": "Beacon", "sheet": painted["sheet"]})
    tool(preview=True, reject=True, **dict(new, source={}))
    proposed = tool(preview=True, **new)
    assert proposed["index"] == 1 and proposed["holds"] == painted["holds"]
    assert len(tool(operation="inspect")["room"]["props"]) == 1
    edit("adventure.king", confirm=True, **new)
    assert tool(operation="sprite", kind="props", index=1, frame=2)["png"] == painted["png"]
    for elapsed, frame in [(2, 0), (3, 1), (4, 2), (5, 2), (6, 3)]:
        state = tool(operation="play", fromRoom=True, keys=["tick"]*elapsed)
        assert state["motion"]["poses"][16] == frame, state["motion"]["poses"]
    tool(operation="editSprite", kind="props", index=1, preview=True, reject=True,
         edits=[{"frame": n, "action": "clear"} for n in range(9)])
    edit("studio.undo")
    assert len(tool(operation="inspect")["room"]["props"]) == 1
    edit("studio.redo")
    save()
    edit("project.open_level", room="scenes/Quay.picoscene")
    edit("project.open_level", room=start)
    reopened = tool(operation="sprite", kind="props", index=1, frame=2)
    assert reopened["png"] == painted["png"] and reopened["holds"] == painted["holds"]
    room = tool(operation="inspect")["room"]
    room["props"].pop()
    del room["clips"]["props:1"]
    edit("adventure.king", operation="editRoom", room=room, confirm=True)
    prop = dict(kind="props", index=0)
    original = tool(operation="sprite", **prop)
    change = dict(operation="editSprite", action="duplicate", ticks=2, pixels=[[0,0,"#ff00ccee"]], **prop)
    preview = tool(preview=True, **change)
    assert len(preview["frames"]) == 2 and preview["png"] != original["png"]
    assert tool(operation="sprite", **prop)["png"] == original["png"]
    tool(operation="editSprite", kind="cast", index=0, action="remove", preview=True, reject=True)
    tool(operation="editSprite", pixels=[[999,0,"red"]], preview=True, reject=True, **prop)
    edit("adventure.king", confirm=True, **change)
    assert tool(operation="sprite", frame=1, **prop)["png"] == preview["png"]
    edit("studio.undo")
    assert len(tool(operation="sprite", **prop)["frames"]) == 1
    edit("adventure.king", confirm=True, **change)
    room=tool(operation="inspect")["room"]
    room["walk"]=[160,220,42,170]
    edit("adventure.king", operation="editRoom", room=room, confirm=True)
    state=tool(operation="play", fromRoom=True, keys=["tick","tick","up","up","up"])
    assert state["view"][2]==160 and state["motion"]["poses"][16]==1, state
    assert tool(operation="play", fromRoom=True, keys=["enter"])["view"][0] == 1
    assert tool(operation="play", fromRoom=True, keys=["enter"]*2)["view"][0] == 0
    save()
    edit("project.remove_level", room="scenes/Quay.picoscene", preview=True, reject=True)
    assert tool("graph.list")["nodes"][2]["display"] == "Quay"
    found = tool("graph.list", project=True, search="Return")
    assert not found["errors"] and {row["room"] for row in found["results"]} == {"scenes/Quay.picoscene"}
    result = found["results"][0]
    edit("project.open_level", room=result["room"])
    assert result in tool("graph.list", project=True, search="Return")["results"]
    for preview_selection in (True, False):
        assert tool("graph.open_editor", index=result["index"], direction="only", preview=preview_selection)["indices"] == [result["index"]]
    edit("project.open_level", room=start)
    tool("studio.panels", nodeGrid=3, reject=True)
    assert tool("studio.panels", nodeGrid=24)["nodeGrid"] == 24
    assert tool("graph.list", project=True, search="Gate Quay")["results"][0]["index"] == 2
    tool("graph.list", project=True, search="  ", reject=True)
    assert tool("graph.open_editor", index=1, direction="downstream")["indices"] == [1,2]
    assert tool("graph.open_editor", index=1, direction="upstream", preview=True)["indices"] == [0,1]
    snap = edit("graph.update_node",index=0,x=29,y=-24,indices=[1],grid=20,preview=True)["nodes"]
    assert (snap[0]["x"],snap[0]["y"],snap[1]["x"]) == (20,-20,235)
    assert tool("graph.list")["nodes"][0]["x"] == 0
    assert tool("graph.list", search="gate Quay")["matches"] == [0,1,2]
    assert tool("graph.list", search="#3")["matches"] == [2]
    assert tool("graph.list", search="never-matches")["matches"] == []
    edit("graph.open_editor", index=3, reject=True)
    edit("graph.open_editor", index=1, editCode=True, reject=True)
    edit("graph.add_step", index=0, op="end", value="", preview=True, reject=True)
    edit("graph.update_node", index=2, op="go", value="23", reject=True)
    edit("graph.update_node", index=2, op="end", value="")
    edit("graph.add_step", index=0, op="has", value="flag_access", preview=True)
    assert len(tool("graph.list")["nodes"]) == 3
    edit("graph.add_step", index=0, op="give", value="flag_access")
    edit("graph.remove", indices=[2])
    edit("studio.undo")
    assert tool("graph.list")["nodes"][2]["value"] == "flag_access"
    edit("graph.update_node", index=1, value="Pip: The gates are open.")
    edit("graph.update_node", index=2, x=490, y=120)
    edit("graph.update_node", index=2, input=0, reject=True)
    edit("graph.add_step", index=0, op="give", value="Coin")
    edit("graph.update_node", index=3, input=1)
    assert tool("graph.list")["nodes"][2]["value"]=="Coin"
    edit("studio.undo")
    edit("studio.undo")
    save()
    tool("project.open", path=str(project))
    assert tool(operation="inspect")["room"]["props"] == room["props"]
    assert tool("graph.list")["nodes"][2]["y"]==120
    assert tool(operation="sprite", frame=1, **prop)["png"] == preview["png"]
    restarted = tool(operation="play", keys=["enter"]*3)["view"]
    assert restarted[0] == 0 and not restarted[-1] and not restarted[6]
    edit("project.create_level", kind="adventure", name="Loft")
    assert tool(operation="inspect")["room"]["id"] == 2
    edit("project.open_level", room=start)
    edit("project.remove_level", room="scenes/Quay.picoscene", confirm=True)
    assert "scenes/Quay.picoscene" not in tool("project.inspect")["rooms"]
    edit("project.open_level", room="scenes/Loft.picoscene")
    assert tool(operation="play", fromRoom=True, keys=[])["view"][0] == 2
    edit("project.open_level", room=start)
    for kind in ("tiles", "room"):
        edit("project.create_level", name=kind, kind=kind)
        graph = {
            "start": dict(kind="start", x=0, y=0, to=["n1"]),
            "n1": dict(kind="level", x=240, y=0, scene=start, to=["n2", ""]),
            "n2": dict(kind="level", x=490, y=0, scene=f"scenes/{kind}.picoscene", to=["n1", ""]),
        }
        edit("flow.save", graph=graph, overwrite=True)
        edit("project.open_level", room=start)
        tool("build.package", path=kind+".zip")
        with zipfile.ZipFile(Path(work)/(kind+".zip")) as archive:
            readme = archive.read("README.txt")
            assert b"Left and Right walk" in readme
            assert (b"Left and Right to turn" in readme) == (kind == "room")
        edit("play.project")
        assert tool("play.inspect")["game"]["adventure"]
        for _ in range(3):
            tool("play.input", key="Return")
        for _ in range(30):
            if tool("play.inspect")["game"]["screen"] == "n2":
                break
            time.sleep(.02)
        else:
            raise AssertionError("Adventure completion did not advance Game Flow")
        tool("play.stop")


def check_room_lifecycle():
    import io
    from types import SimpleNamespace
    from unittest.mock import patch
    # Flow entry must not load the default room on its way to the target.
    reads = []
    def read(index):
        reads.append(index)
        return records[index]
    g = king.Game(read, "", {"ids":[0,1]}, room=1)
    assert reads == [1] and not g.title and not g.menu
    before = g.view()
    try:
        g.move(2)
    except ValueError:
        pass
    else:
        raise AssertionError("Removed destination accepted")
    assert g.view()==before and reads==[1]

    with tempfile.TemporaryDirectory() as work:
        slot = str(Path(work)/"king.sav")
        # All ten actor slots occupied. Reload with an inventory change queued.
        room = dict(rooms[0], cast=[[i,25*i-100,215] for i in range(6,16)],
                    walk=[191,234,42,215], motion={"routes":{"1":{"points":[[180,215]]}}})
        g = king.Game(lambda index:room, slot, room=0)
        g.flags = ["Wax"]
        g.checkpoint(False)
        previous = Path(slot).read_bytes()
        with patch("os.rename",side_effect=OSError(5)):
            g.checkpoint(False)
        assert "couldn't write" in g.pages[0] and Path(slot).read_bytes()==previous
        Path(slot).rename(slot+".bak")
        g.pages, g.flags, g.queue = [], [], [(0,"walk","1",0),"Coin"]
        g.advance()
        g.key(king.TICK)
        assert g.x>42 and g.active
        g.checkpoint(True)
        for _ in range(40):
            g.key(king.TICK)
        assert (g.x,g.y)==(42,215) and g.items()==["Wax"] and not g.path and not g.queue
        g.queue = [(0,"walk","1",0),"Coin"]
        g.director["routes"]["1"]["points"] = [[42,100]]
        g.advance()
        for _ in range(40):
            g.key(king.TICK)
        assert "can't get there" in g.pages[0] and g.items()==["Wax"] and not g.path

    device = (root/"scene/king_device.py").read_text()
    # Force pressure at a frame boundary. A large live room must not trigger
    # a collection on every subsequent draw, even when nothing can be freed.
    calls = []
    free = iter((40000, 720, 6000, 5900, 30000, 7000, 28000))
    paint = dict(adv_collect_at=8192, adv_draw=lambda draw: calls.append("draw"),
                 gc=SimpleNamespace(mem_free=lambda: next(free), collect=lambda: calls.append("collect")))
    exec(device[device.index("def adv_paint"):device.index("def adv_draw")], paint)
    for can_grow in (True, False, False, False, False):
        paint["adv_paint"](None)
        assert paint["adv_cache_room"] == can_grow
    assert calls == ["draw", "draw", "collect", "draw", "draw", "draw", "collect"]
    assert paint["adv_collect_at"] == 8192

    env = dict(__file__="broken.py", json=json, adv_file=None)
    exec("import gc\n"+device[device.index("def adv_start"):],env)
    vm = SimpleNamespace(draw=SimpleNamespace(size=SimpleNamespace(x=320,y=320)))
    for _ in range(3):
        file = io.BytesIO(b"{")
        with patch("builtins.open",return_value=file):
            try:
                env["adv_start"](vm)
            except ValueError:
                pass
            else:
                raise AssertionError("Bad header accepted")
        assert file.closed and env["adv_file"] is env["adv_game"] is env["adv_buffer"] is None
        env["adv_stop"](vm)


check_room_lifecycle()
check_looking()

@contextmanager
def stop_on_failure(process):
    # A failed assertion can leave a dirty test room. Avoid waiting for a
    # save prompt when the offscreen MCP process sees its input pipe close.
    try:
        yield
    except BaseException:
        process.kill()
        raise


with tempfile.TemporaryDirectory() as work:
    slot = str(Path(work) / 'king.sav')
    with subprocess.Popen([sys.argv[1], '--mcp', work], text=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          env=dict(os.environ, QT_QPA_PLATFORM='offscreen', XDG_CONFIG_HOME=work,
                                   XDG_DATA_HOME=work)) as server, stop_on_failure(server):
        print(json.dumps(dict(id=0, jsonrpc="2.0", method="initialize", params=dict(protocolVersion="2025-11-25", capabilities={}, clientInfo={"name":"king","version":"1"}))), file=server.stdin, flush=True)
        assert "result" in json.loads(server.stdout.readline())
        entries = tool(operation="inspect")["dialogue"]
        assert entries[113]["location"] == "Ending 3"
        glass = next(e for e in entries if e["location"] == "Throne Room / Look / Glass castle")
        route = ["enter", "esc", "m"] + ["down"]*7
        assert tool(operation="play", keys=route)["motion"]["focus"] == [159, 39]
        edit = dict(id=glass["id"], text="Pip: The cleaner lives here.")
        assert not tool(operation="preview", **edit)["applied"]
        tool(operation="apply", confirm=True, **edit)
        assert tool(operation="play", keys=route+["enter"])["view"][5] == "The cleaner lives here."
        tool(operation="undo", confirm=True)
        assert "sun" in tool(operation="play", keys=route+["enter"])["view"][5]
        wizard = tool(operation="play", keys=["enter"])["motion"]
        assert wizard["speech"][0] == 246 and wizard["poses"][8] == 3
        pip = tool(operation="play", keys=["enter", "enter", "tick"])["motion"]
        assert pip["speech"][0] == 100 and pip["poses"][0] == 15
        assert pip["speech"][1] + len(pip["speech"][3])*king.LINE_HEIGHT <= king.head_top(6, 169)
        royal = tool(operation="play", keys=["enter"]*9)["motion"]["speech"]
        assert royal[3] == ["I appear to have", "misplaced my skin."]
        magic = tool(operation="play", keys=["enter"]*8+["tick"]*9)
        assert magic["view"][0] == 12 and magic["motion"]["spell"] == 9
        assert magic["motion"]["reactions"]["8"] == king.SHOCK
        assert not magic["motion"]["speech"]
        after = tool(operation="play", keys=["enter"]*8+["tick"]*king.SPELL_FRAMES)
        assert after["view"][0] == 9 and after["motion"]["spell"] == -1
        assert after["motion"]["speech"][3] == ["..."]
        assert after["motion"]["portrait"] != magic["motion"]["portrait"]
        furious = tool(operation="play", keys=["enter"]*10)["motion"]
        assert furious["reactions"]["8"] == king.ANGRY
        assert furious["reactions"]["0"] == king.WORRIED
        assert tool(operation="play", keys=["enter"]*8+["esc"])["view"][0] == 0
        leaving = tool(operation="play", keys=["enter"]*15+["tick"]*3)
        assert leaving["motion"]["offsets"]["8"] > 0
        assert leaving["motion"]["poses"][8] in range(5, 9)
        for ending in ("human", "bones", "bird"):
            game = king.Game(records.__getitem__, slot)
            route = Route(game)
            keys = route.play(ending)
            replay = tool(operation="play", keys=keys)
            assert replay['flags'] == game.flags and replay['view'] == list(game.view())
            assert replay["motion"]["card"][0] == {"human": 9, "bones": 10, "bird": 11}[ending]
            print(ending, len(keys), "presses", game.view()[5])
            if len(sys.argv)>2:
                (Path(sys.argv[2]) / (ending+".json")).write_text(json.dumps(route.path))
            route.advance()
            assert game.mode == 'title'
        created = tool("project.create", path="My King", starter="king")
        project = Path(created["project"])
        info = tool("project.inspect")
        assert info["adventure"] == "king" and len(info["rooms"]) == 8
        assert any(i["kind"] == "adventure" and i["name"] == "Glass castle" for i in info["explorer"]["items"])
        assert tool("build.check")["images"] == 84
        tool("project.asset", reject=True, revision=info["revision"], operation="removeSource",
             source="assets/graphics/room0.png", preview=True)
        check_cinema()
        active = tool(operation="inspect")
        room = active["room"]
        assert room["id"] == 0 and active["dialogue"] == entries
        rule = room["spots"][0]["rules"][0]
        rule[3] = "Pip: One wick short of a chandelier."
        rule[2] = "@8"
        edit = dict(operation="editRoom", room=room, revision=active["revision"])
        tool(reject=True, confirm=True, **edit)
        rule[2] = "Wax"
        assert not tool(preview=True, **edit)["applied"]
        assert tool(operation="inspect")["dialogue"] == entries
        tool(reject=True, **edit)
        changed = tool(confirm=True, **edit)
        tool(reject=True, confirm=True, **edit)
        tool("project.open_level", reject=True, room=info["rooms"][1], revision=changed["revision"])
        assert tool(operation="play", fromRoom=True, keys=["enter"]*2)["view"][5] == rule[3][5:]
        assert "Wax" in tool(operation="play", fromRoom=True, keys=["enter"]*3)["flags"]
        undone = tool("studio.undo", revision=changed["revision"])
        assert tool(operation="inspect")["dialogue"] == entries
        redone = tool("studio.redo", revision=undone["revision"])
        saved = tool("scene.save", revision=redone["revision"], overwrite=True)
        tool("project.open_level", room=info["rooms"][1], revision=saved["revision"])
        assert tool(operation="play", fromRoom=True, keys=[])["view"][0] == 1
        tool("project.open", path=str(project))
        assert tool(operation="inspect")["room"] == room
        tool("project.archive", path="sources.zip")
        with zipfile.ZipFile(Path(work)/"sources.zip") as archive:
            assert len([n for n in archive.namelist() if n.endswith(".png")]) == 84
            assert len([n for n in archive.namelist() if n.endswith(".picoscene")]) == 8
        graphics = project.parent/"assets/graphics"
        image = graphics/"room0.png"
        original = image.read_bytes()
        image.write_bytes((graphics/"item0.png").read_bytes())
        tool("build.check", reject=True)
        image.write_bytes((graphics/"room1.png").read_bytes())
        if shutil.which("mpy-cross") or (Path.home()/"pico/micropython/mpy-cross/build/mpy-cross").exists():
            assert tool("build.package", path="game.zip")["compiled"]
            with zipfile.ZipFile(Path(work)/"game.zip") as archive:
                data = archive.read(next(n for n in archive.namelist() if n.endswith(".dat")))
                offsets = json.loads(data.split(b"\n",1)[0])
                first = json.loads(data[offsets[0]:offsets[1]])
                assert first["spots"][0]["rules"][0] == rule
                images = data[offsets[13]:offsets[14]]
                assert images[:320*240] == images[320*240:2*320*240]
        image.write_bytes(original)
        check_authoring(work)
        check_motion(work)
        check_art(work)
        check_mixed(work)
        check_debug(work)
        tool("project.create", path="next", starter="room")
        assert tool(operation="inspect")["dialogue"] == entries
        tool("project.create_level", name="Talk", kind="adventure", revision=tool("studio.status")["revision"])
        assert tool(operation="inspect")["room"]["name"] == "Talk"
        assert tool(operation="play", fromRoom=True, keys=[])["view"][4:6] == ["", ""]
        assert tool(operation="play", fromRoom=True, keys=["i"])["view"][5] == "Inventory is empty."
        server.stdin.close()
    route.press(king.OK)
    route.press(king.CANCEL)
    route.do("Candles", "Take some wax")
    assert game.motion()["loot"] == [0]
    route.press(king.TICK, 2)
    assert game.motion()["poses"][0] in (11, 19)
    route.press(king.BAG)
    assert game.motion()["bag"] == [0, 22]
    route.press(king.CANCEL)
    route.press(king.SAVE)
    route.press(king.OK)
    assert not Path(slot).exists()
    route.press(king.SAVE)
    route.press(king.UP)
    route.press(king.OK)
    route.advance()
    saved = game.view()
    game = king.Game(records.__getitem__, slot)
    route = Route(game)
    route.choose("Continue")
    assert game.view()[:3] == saved[:3] and "Wax" in game.items() and not game.menu
    print("Save, cancel and continue passed")
    game.flags = list(king._ITEMS)
    route.press(king.BAG)
    assert game.motion()["bag"] == list(range(23))
    route.press(king.DOWN, 2)
    assert game.cursor == 12
    route.press(king.LEFT, 13)
    assert game.menu[game.cursor] == "Leave"
    route.press(king.OK)
    assert not game.menu and game.flags == list(king._ITEMS)
