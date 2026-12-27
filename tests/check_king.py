"""Drive the adventure by button presses, then replay them through Studio MCP."""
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
names = 'up down right left enter esc i h s l idle m'.split()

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


def press(key, times=1):
    for _ in range(times):
        path.append(key)
        game.key(key)


def advance():
    while game.pages:
        press(king.OK)


def walk(spot):
    assert not game.menu and not game.pages
    target = next(s for s in game.place["spots"] if s["name"] == spot)
    delta = target["x"] - game.x
    press(king.RIGHT if delta > 0 else king.LEFT, round(abs(delta)/5))
    assert game.target() == target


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


def choose(action):
    assert action in game.menu, (action, game.menu, game.view(), game.flags)
    press(king.RIGHT if game.mode == "bag" else king.DOWN, game.menu.index(action))
    press(king.OK)


def do(spot, action=None):
    walk(spot)
    if action and action.startswith('*'):
        press(king.BAG)
        choose(action[1:])
    else:
        press(king.OK)
        if action:
            choose(action)
    advance()


def play(final):
    press(king.OK)
    assert game.intro
    advance()
    press(king.HINT)
    first = game.pages[0]
    advance()
    press(king.HINT)
    assert game.pages[0] != first
    advance()
    do("Candles", "Take some wax")
    do("Golden griffin", "Pull its beak")
    do("Wizard's tower")
    do("Writing desk", "Read the handover")
    do("Writing desk", "Take an ink bottle")
    do("Writing desk", "Search the drawers")
    do("Enchanted mirror", "*Holiday ticket")
    do("Three green bottles", "Test the middle bottle")
    do("Throne Room")
    do("King Reginald", "*Sleeping draught")
    do("Dr Mortis", "Examine the patient")
    do("Courtyard")
    for _ in range(4):
        do("Barrel", "Examine")
    do("Sir Render", "*Coin")
    do("Keith", "Bow")
    do("Keith", "Kiss the royal foot")
    do("Death Office")
    do("Bell", "Ring twice")
    do("Nigel", "*Death certificate")
    do("Courtyard")
    do("Kitchen")
    do("Sausages", "Take a link")
    do("Chopping block", "*Wax")
    do("Bernard", "*Lozenge")
    do("Courtyard")
    do("Royal garden")
    do("Royal dog", "*Sausage")
    do("Onions", "Pull up an onion")
    do("Onions", "Try the gold bulb")
    do("Courtyard")
    do("Throne Room")
    do("King Reginald", "*Hand")
    do("Courtyard")
    do("Sir Render", "*Warrant")
    do("Sword in the stone", "Pull the sword")
    do("Sword in the stone", "Take the stone")
    do("Roped crate", "*Sword and stone")
    do("Courtyard")
    do("Kitchen")
    do("Chopping block", "*Empty kit")
    do("Courtyard")
    do("Throne Room")
    do("King Reginald", "*Restoration kit")
    do("King Reginald", "Show evidence against the wizard")
    assert game.room == 7
    walk("Keith" if final == "bird" else "King Reginald")
    press(king.BAG)
    choose(dict(bird="Gold feather", bones="Trousers", human="Restoration kit")[final])
    while not game.title:
        assert game.pages
        press(king.OK)
    assert final in game.flags and "trial" in game.flags
    assert "complaints" in game.pages[-2]
    return [names[k] for k in path]


def tool(toolname="adventure.king", reject=False, **args):
    params = dict(name=toolname, arguments=args)
    print(json.dumps(dict(id=1, jsonrpc="2.0", method="tools/call", params=params)), file=server.stdin, flush=True)
    reply = json.loads(server.stdout.readline())['result']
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


check_looking()
with tempfile.TemporaryDirectory() as work:
    slot = str(Path(work) / 'king.sav')
    with subprocess.Popen([sys.argv[1], '--mcp', work], text=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          env=dict(os.environ, QT_QPA_PLATFORM='offscreen', XDG_CONFIG_HOME=work,
                                   XDG_DATA_HOME=work)) as server:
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
            path = []
            keys = play(ending)
            replay = tool(operation="play", keys=keys)
            assert replay['flags'] == game.flags and replay['view'] == list(game.view())
            assert replay["motion"]["card"][0] == {"human": 9, "bones": 10, "bird": 11}[ending]
            print(ending, len(keys), "presses", game.view()[5])
            if len(sys.argv)>2:
                (Path(sys.argv[2]) / (ending+".json")).write_text(json.dumps(path))
            advance()
            assert game.mode == 'title'
        created = tool("project.create", path="My King", starter="king")
        project = Path(created["project"])
        info = tool("project.inspect")
        assert info["adventure"] == "king" and len(info["rooms"]) == 8
        assert any(i["kind"] == "adventure" and i["name"] == "Glass castle" for i in info["explorer"]["items"])
        assert tool("build.check")["images"] == 84
        tool("project.asset", reject=True, revision=info["revision"], operation="removeSource",
             source="assets/graphics/room0.png", preview=True)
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
        tool("project.create", path="next", starter="room")
        assert tool(operation="inspect")["dialogue"] == entries
        tool("project.create_level", name="Talk", kind="adventure", revision=tool("studio.status")["revision"])
        assert tool(operation="inspect")["room"]["name"] == "Talk"
        assert tool(operation="play", fromRoom=True, keys=[])["view"][4:6] == ["", ""]
        assert tool(operation="play", fromRoom=True, keys=["i"])["view"][5] == "Inventory is empty."
        server.stdin.close()
    press(king.OK)
    press(king.CANCEL)
    do("Candles", "Take some wax")
    assert game.motion()["loot"] == [0]
    press(king.TICK, 2)
    assert game.motion()["poses"][0] in (11, 19)
    press(king.BAG)
    assert game.motion()["bag"] == [0, 22]
    press(king.CANCEL)
    press(king.SAVE)
    press(king.OK)
    assert not Path(slot).exists()
    press(king.SAVE)
    press(king.UP)
    press(king.OK)
    advance()
    saved = game.view()
    game = king.Game(records.__getitem__, slot)
    choose("Continue")
    assert game.view()[:3] == saved[:3] and "Wax" in game.items() and not game.menu
    print("Save, cancel and continue passed")
    game.flags = list(king._ITEMS)
    press(king.BAG)
    assert game.motion()["bag"] == list(range(23))
    press(king.DOWN, 2)
    assert game.cursor == 12
    press(king.LEFT, 13)
    assert game.menu[game.cursor] == "Leave"
    press(king.OK)
    assert not game.menu and game.flags == list(king._ITEMS)
