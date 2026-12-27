"""Drive the adventure by button presses, then replay them through Studio MCP."""
from pathlib import Path
import json
import os
import subprocess
import sys
import tempfile
import shutil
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


def tool(name="adventure.king", reject=False, **args):
    params = dict(name=name, arguments=args)
    print(json.dumps(dict(id=1, jsonrpc="2.0", method="tools/call", params=params)), file=server.stdin, flush=True)
    reply = json.loads(server.stdout.readline())['result']
    assert reply["isError"] == reject, str(reply)[:500]
    if reject:
        return
    return reply['structuredContent']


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
        tool("project.create", path="next", starter="room")
        assert tool(operation="inspect")["dialogue"] == entries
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
