"""Run the Studio examples through local MCP. All edits and builds use temporary copies."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time


class Studio:
    def __init__(self, process):
        self.process = process
        self.serial = 0
        self.rpc("initialize", protocolVersion="2025-11-25", capabilities={},
                 clientInfo={"name": "example-player", "version": "1"})
        self.send({"method": "notifications/initialized"})
        self.tools = {tool["name"] for tool in self.rpc("tools/list")["tools"]}

    def send(self, message):
        self.process.stdin.write(json.dumps(dict(message, jsonrpc="2.0")) + "\n")
        self.process.stdin.flush()

    def rpc(self, method, **params):
        self.serial += 1
        self.send(dict(id=self.serial, method=method, params=params))
        for line in self.process.stdout:
            reply = json.loads(line)
            if reply.get("id") == self.serial:
                if "error" in reply:
                    raise RuntimeError(reply["error"])
                return reply["result"]
        raise RuntimeError("Studio exited while running " + method)

    def call(self, tool, **args):
        reply = self.rpc("tools/call", name=tool, arguments=args)
        if reply["isError"]:
            raise RuntimeError(tool + " failed. " + reply["content"][0]["text"])
        return reply["structuredContent"]

    def edit(self, tool, **args):
        return self.call(tool, revision=self.call("studio.status")["revision"], **args)


# Each route starts at the title screen for a tile game, or at spawn for a 3D room.
ROUTES = {
    "Beat the Clock": (["Right"] * 3, "Split"),
    "Cloud Run": (["Up"], "Spring"),
    "Gem Audio": (["Right"] * 3, "Crystal"),
    "Gem Patrol": (["Right"] * 2, "Bump"),
    "Gem Rewards": (["Right"] * 3, "Coin"),
    "Gem Signals": (["Right"] * 4, "Ready"),
    "Market Day": (["Right", "Return"], "Sale"),
    "Round Trip": (["E"], "Whistle"),
    "Shield Practice": (["E", "E"], "Strike"),
    "Sky Ferry": (["E"], "Flash"),
    "Switchyard": (["E"], "Dispatch"),
    "Timed Gate": (["E"], "GateTicks"),
    "Twin Locks": (["E", "E"], "Unlock"),
}


def source_music(studio, title, rules):
    if title == "Gem Audio":
        song = studio.call("midi.read", path="Audio/Firefly.mid")["song"]
        lane = studio.call("midi.lane", song=song, track=0, channel=0, controller=11)
        assert lane["points"] == [[125*i, value] for i, value in enumerate(
            [12, 26, 39, 53, 66, 80, 93, 107, 120])]
        effect = studio.call("midi.read", path="Audio/Crystal.mid")["song"]
        clip = studio.call("midi.convert", song=effect, name="Crystal", stepMs=60)["clip"]
        assert ["pickup", "always", "", "sound", clip] in rules
        name, step = "Firefly", 125
    elif title == "Cloud Run" and "tracker.read" in studio.tools:
        song = studio.call("tracker.read", path="Audio/Skyline.xm")["song"]
        name, step = "Skyline", 120
    else:
        return
    melody = studio.call("midi.convert", song=song, name=name, stepMs=step, track=0)["clip"]
    assert ["start", "always", "", "music", melody] in rules, melody
    node=next(n for n in studio.call("graph.list")["nodes"] if n["op"]=="music" and n["value"]==melody)
    saved=studio.call("audio.music.edit",nodeId=node["nodeId"])
    assert saved["source"]["song"]==song and saved["clip"]==melody
    preview=studio.edit("audio.music.add",clip=melody,source=saved["source"],replace=True,preview=True)
    assert preview["replaced"] and preview["nodeId"]==node["nodeId"]
    studio.call("midi.render", song=song, chip="dmg", path=name+".wav")


def try_shared_edit(studio, nodes):
    # The two enemies share one FX input. Preview first, then edit and undo.
    bumps = [n for n in nodes if n["value"].startswith("Bump|")]
    assert len(bumps) == 2 and bumps[0]["sharedValue"] == bumps[1]["sharedValue"] != ""
    change = dict(nodeId=bumps[0]["nodeId"], stepMs=80)
    preview = studio.edit("graph.update_node", preview=True, **change)
    assert sum(n["value"].startswith("Bump|80|") for n in preview["nodes"]) == 2
    assert studio.call("graph.list")["nodes"] == nodes
    studio.edit("graph.update_node", **change)
    assert studio.call("graph.list")["nodes"] == preview["nodes"]
    studio.edit("studio.undo")
    assert studio.call("graph.list")["nodes"] == nodes


def play(studio, path):
    title = path.stem
    data = json.loads(path.read_text(encoding="utf-8"))
    if "assetProject" in data:
        # Project graphs can reference other assets, including clips and animations.
        assets = {}
        for file in path.parent.parent.rglob("*.picoasset"):
            record = json.loads(file.read_text(encoding="utf-8"))
            assets[record["assetId"]] = record["data"]

        def resolve(value):
            if isinstance(value, dict):
                if "$asset" in value:
                    return resolve(assets[value["$asset"]])
                return {k: resolve(v) for k, v in value.items()}
            if isinstance(value, list):
                return [resolve(v) for v in value]
            return value

        data = resolve(data)
        title = path.parent.parent.name
    graph = studio.call("graph.list")
    rows = data.get("tiles", data).get("rules", [])
    checked = studio.call("graph.check")
    assert checked["rules"] == graph["rules"] == rows
    if "nodeLayout" in data:
        assert [node["nodeId"] for node in graph["nodes"]] == [row[10] for row in data["nodeLayout"]]
    if title == "Locked Chest":
        hint = next(b for b in studio.call("graph.presets")["behaviors"] if b["name"] == "Contact hint")
        target = next(o["objectId"] for o in data["objects"] if o["asset"] == "wooden-table")
        studio.edit("object.behavior", id=target, preset=hint["key"], preview=True)
        assert studio.call("graph.list")["nodes"] == graph["nodes"]
        studio.edit("object.behavior", id=target, preset=hint["key"], confirm=True)
        contact = studio.edit("object.behavior", id=target)["assembly"]
        assert contact["event"] == {} and contact["rules"][0][0] == "contact:" + target
        studio.edit("studio.undo")
        assert studio.call("graph.list")["nodes"] == graph["nodes"]
    if title == "Gem Patrol":
        try_shared_edit(studio, graph["nodes"])
    source_music(studio, title, rows)
    if title == "Exit Run":
        goal = studio.call("tiles.inspect")
        assert goal["goal"] == "rules" and goal["gems"] == 0
    state = studio.call("play.start")
    try:
        if title == "NeonHarbor":
            assert state["tile"]["mode"] == "playing"
            assert len(set(data["tiles"]["art"][6:])) == 255
            for key in ["Right"] * 4 + ["Down"] * 2:
                state = studio.call("play.input", key=key)
            tile = state["tile"]
            assert (tile["x"], tile["y"], tile["score"]) == (11, 14, 1)
            assert [a["x"] for a in state["actors"]] == [9, 13]
            print("Neon Harbor         255 tiles, two moving craft and one signal ring")
            return
        if "tiles" in data:
            state = studio.call("play.input", key="Return")
        sequences = {"Star Courier": "Scout", "Boot Tax": "BootTax", "Sun Key": "Sunrise"}
        if title in sequences:
            sequence = sequences[title]
            assert any(n.get("sequence", {}).get("name") == sequence for n in graph["nodes"])
            state = studio.call("play.input", key="Return")
            counts = state["state"]["counters"]
            assert counts["completed"] == 1 and counts[sequence + "Skipped"] == 1
            assert not counts.get(sequence + "Sounds")
            if title == "Star Courier":
                for _ in range(19):
                    state = studio.call("play.input", key="Right")
                assert "Finished" in state["report"]
            else:
                studio.call("play.input", key="Up", mode="press")
                time.sleep(2.5)
                studio.call("play.input", key="Up", mode="release")
                state = studio.call("play.input", key="E")
                if title == "Boot Tax":
                    assert "crate #3  interact" in state["report"]
                else:
                    assert state["state"]["bag"] == {"Sun key": 1} and "wooden-door" in state["report"]
            assert state["state"]["counters"]["completed"] == 1
            print(title, "cutscene skip, control and goal passed")
            return
        if title == "Exit Run":
            for key in ["Right"] * 9:
                state = studio.call("play.input", key=key)
            assert "Find the gold key" in state["report"] and "Playing" in state["report"]
            for key in ["Left"] * 7 + ["Down", "Down", "Up", "Up"] + ["Right"] * 7:
                state = studio.call("play.input", key=key)
            assert "Finished" in state["report"] and "Gate unlocked" in state["report"]
            print("Exit Run            Locked gate, key and gem-free victory")
            return
        if title == "Gate Patrol":
            state = studio.call("play.input", key="Right")
            assert state["actors"][0]["y"]==2
            for key in ["Down"]+["Right"]*8:
                state = studio.call("play.input", key=key)
            assert state["state"]["bag"]=={"Pass":1} and state["actors"][0]["waypoint"]==1
            assert "Gate unlocked" in studio.call("play.input", key="Up")["report"]
            print("Gate Patrol         Detour, contact and return")
            return
        if title == "Guard Duty":
            for remaining in [[1,2],[0,2],[0,1],[0,0]]:
                state = studio.call("play.input", key="E")["state"]
                assert sorted(e["hp"] for e in state["enemies"].values())==remaining
            assert state["bag"]=={"Coin":2} and state["counters"]["defeats"]==2
            print("Guard Duty          Two guards, two drops")
            return
        if title == "Target Practice":
            for i in range(3):
                if i:
                    time.sleep(.21)
                state = studio.call("play.input", key="Space")["state"]
            assert state["arena"]["ammo"]==2 and state["arena"]["rivals"]["Ace"]==0
            assert state["counters"]==dict(aceHits=2,aceOut=1,hits=2,defeats=1,shots=2,reloads=1)
            print("Target Practice     Named hits, defeat and reload")
            return
        if path.parent.parent.name=="Key Delivery":
            state = studio.call("play.input", key="E")["state"]
            if path.stem=="main":
                assert state["tracked"]=="delivery" and state["bag"]=={"Key":1}
            else:
                assert not state["bag"]
            return
        if title == "Village":
            # The generated village uses interactions and streaming, without
            # a soundtrack. Verify its first pickup instead of expecting audio.
            assert len(data["objects"]) == 13 and not state["state"]["bag"]
            state = studio.call("play.input", key="E")
            assert state["state"]["bag"] == {"Pass": 1}
            print("Village             Streamed scenery and pass pickup")
            return
        keys, cue = ROUTES.get(title, ([], None))
        if title == "Locked Chest":
            locked = studio.call("play.input", key="E")
            assert locked["effect"].startswith("Step|") and locked["traceRow"] == 3
            studio.call("play.input", key="Up", mode="press")
            time.sleep(.4)
            studio.call("play.input", key="Up", mode="release")
            keys, cue = ["E"], "Crystal"
        for key in keys:
            state = studio.call("play.input", key=key)
        clips = [state.get(k, "").split("|")[0] for k in ("music", "effect")]
        print(f'{title:<19} {len(rows):2} rules    ' + " + ".join(filter(bool, clips)))
        assert any(clips) and (not cue or cue in clips), (title, state.get("report"))
        if title == "Locked Chest":
            assert state["traceRow"] == 5 and any("timeline" in step for step in state["trace"])
            assert any(key.endswith(".step") for key in state["state"]["timers"])
        if title == "Gem Rewards":
            assert state["state"]["counters"]["rewards"] == 1
        if title == "Gem Patrol":
            assert state["state"]["hp"] == 80
    finally:
        studio.call("play.stop")


def tour(studio, folder):
    if "tracker.read" not in studio.tools:
        print("Skipping the XM import because this build lacks tracker support.")
    for scene in sorted(folder.glob("*.picoscene")):
        studio.call("scene.open", path=scene.name)
        play(studio, scene)
        build = studio.call("build.check")
        assert build["bytes"] > 0
    for project in sorted(folder.glob("*/*.picoproject")):
        studio.call("project.open", path=project.relative_to(folder).as_posix())
        if project.stem=="PicoTennis":
            studio.edit("play.project")
            try:
                assert studio.call("play.inspect")["game"]["kind"]=="splash"
                for kind in ("menu","fade","level"):
                    studio.call("play.input",key="Return")
                    time.sleep(.08)
                    game=studio.call("play.inspect")["game"]
                    assert game["kind"]==kind, game["kind"]
                assert game["state"]["counters"]["Ready"]==1
                studio.call("play.input",key="Return")
                time.sleep(.08)
                assert studio.call("play.inspect")["game"]["state"]["counters"]["Ready"]==0
                print("PicoTennis          Splash, menu, court and serve")
            finally:
                studio.call("play.stop")
        if project.stem=="Key Delivery":
            studio.edit("play.project")
            try:
                def enter(kind, room=None):
                    studio.call("play.input", key="Return")
                    for _ in range(40):
                        game=studio.call("play.inspect")["game"]
                        if game["kind"]==kind and (room is None or game.get("room")==room):
                            return game
                        time.sleep(.025)
                    raise AssertionError(game)
                studio.call("play.input", key="E")
                game=enter("level","scenes/grove.picoscene")
                state=game["state"]
                assert game["lastBranch"]["passed"] and state["flags"]==["ready"]
                assert state["bag"]=={"Key":1} and state["counters"]["gold"]==3
                assert len(state["objectives"])==2 and state["tracked"]=="delivery"
                state=studio.call("play.input", key="E")["game"]["state"]
                assert state["bag"]["Medal"]==1 and state["tracked"]=="watch"
                enter("over")
                reset=enter("level","scenes/main.picoscene")["state"]
                assert not reset["bag"] and reset["counters"]["$delivery"]==1
                print("Key Delivery        Stage branch, carry, quest handoff and reset")
            finally:
                studio.call("play.stop")
        if project.stem=="Locked Chest":
            studio.edit("play.project")
            try:
                studio.call("play.input", key="Return")
                time.sleep(.45)
                studio.call("play.input", key="Up", mode="press")
                time.sleep(.4)
                studio.call("play.input", key="Up", mode="release")
                studio.call("play.input", key="E")
                time.sleep(1.7)
                studio.call("play.input", key="Return")
                for attempt in range(20):
                    result=studio.call("play.inspect")["game"]
                    if result["kind"]=="over":
                        break
                    time.sleep(.05)
                assert result["lastBranch"]["passed"] and result["title"]=="Treasure collected", result
            finally:
                studio.call("play.stop")
        scenes = sorted((project.parent / "scenes").glob("*.picoscene"))
        build = studio.call("build.check")
        assert set(build["includedRooms"]) == {p.relative_to(project.parent).as_posix() for p in scenes}
        if project.stem == "MidnightRun":
            assert len(scenes) == 9
            studio.edit("play.project")
            try:
                assert studio.call("play.inspect")["game"]["kind"] == "menu"
                for key, kind in [("Return", "splash"), ("I", "level")]:
                    studio.call("play.input", key=key)
                    time.sleep(.1)
                    game = studio.call("play.inspect")["game"]
                    assert game["kind"] == kind, game["kind"]
                assert game["checkpoint"] == "Saved" and game["room"] == "scenes/main.picoscene"
                print("Midnight Run        Menu, briefing and Signal Heights checkpoint")
            finally:
                studio.call("play.stop")
            continue
        if project.stem == "KingRebuilt":
            assert len(scenes) == 8 and build["images"] == 84
            story = studio.call("adventure.king", operation="story")["story"]
            assert len(story["faces"]) == 18 and len(story["endings"]) == 3
            swap = studio.call("adventure.king", operation="play", keys=["enter"]*8+["tick"]*9)
            assert swap["motion"]["spell"] == 9
            print("King Rebuilt        Opening spell, three endings and eight playable rooms")
        if project.stem == "MoonVault":
            # Starting the dungeon alone skips the key supplied by Lumen.
            studio.edit("play.project")
            try:
                for keys, engine in [(("Return",)*7, "room"), (("E", "Return"), "tiles")]:
                    for key in keys:
                        studio.call("play.input", key=key)
                    for _ in range(40):
                        game = studio.call("play.inspect")["game"]
                        if game.get("engine") == engine:
                            break
                        time.sleep(.025)
                    assert game.get("engine") == engine and game["checkpoint"] == "Saved"
                    if engine == "room":
                        assert game["state"]["bag"] == {"Key": 1}
                    else:
                        assert not game["state"]["bag"] and "flag_open" in game["state"]["flags"]
                print("Moon Vault          Borrow a key, open the dungeon and enter the maze")
            finally:
                studio.call("play.stop")
            continue
        for scene in scenes:
            room = scene.relative_to(project.parent).as_posix()
            if studio.call("project.inspect")["currentRoom"] != room:
                studio.edit("project.open_level", room=room)
            if project.stem == "Candlelight":
                if scene.stem == "Landing":
                    back = studio.call("adventure.king", operation="play", fromRoom=True, keys=["enter"])
                    assert back["view"][0] == 0 and back["view"][1] == 42
                    continue
                walk = studio.call("adventure.king", operation="play", fromRoom=True, keys=["right"]*25)
                assert walk["view"][1] == 167 and walk["motion"]["front"] == [18]
                assert walk["motion"]["points"]["18"]["Wick"] == [167,188]
                talk = studio.call("adventure.king", operation="play", keys=["enter","enter"])
                assert talk["motion"]["speech"][3] == ["Three candles and a moon. ~"]
                print("Candlelight         Walk behind a linked flame and speak with a custom symbol")
            elif project.stem in ("King", "KingRebuilt"):
                view = studio.call("adventure.king", operation="play", fromRoom=True, keys=[])["view"]
                if project.stem == "King":
                    assert view[0] == int(scene.stem[:2])-1
                else:
                    room = studio.call("adventure.king", operation="inspect")["room"]
                    assert view[0] == room["id"]
                    assert room["name"] == ("Throne Room" if scene.stem == "Start" else scene.stem)
            else:
                play(studio, scene)
    for prefab in sorted(folder.glob("*.picoprefab")):
        studio.edit("scene.new")
        preview = studio.edit("prefab.insert", path=prefab.name, preview=True)
        result = studio.edit("prefab.insert", path=prefab.name)
        assert len(preview["inserted"]) == len(result["objects"]) == 2
        build = studio.call("build.check")
        assert build["bytes"] > 0
        assert any(n["value"].startswith("Dispatch|") for n in studio.call("graph.list")["nodes"])
        studio.edit("studio.undo")
        assert not studio.call("scene.objects")["objects"]
        print(prefab.stem, "inserted, built and undone")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("studio", type=Path, help="Path to the pico-scene-studio executable")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        folder = Path(work) / "samples"
        shutil.copytree(Path(__file__).parent, folder,
                        ignore=shutil.ignore_patterns("*.py", "__pycache__", "*.sav"))
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen", HOME=work,
                   XDG_DATA_HOME=work, XDG_CONFIG_HOME=work, APPDATA=work, LOCALAPPDATA=work)
        with subprocess.Popen([str(args.studio.resolve()), "--mcp", str(folder)], env=env,
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding="utf-8") as process:
            try:
                tour(Studio(process), folder)
            except BaseException:
                # A failed edit could otherwise leave a save prompt blocking this private instance.
                process.kill()
                raise
            finally:
                process.stdin.close()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    raise
            if process.returncode:
                raise RuntimeError("Studio did not exit cleanly.")


if __name__ == "__main__":
    main()
