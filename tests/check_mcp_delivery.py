"""Build two games through standard MCP. Optionally keep new ZIPs for simulator checks."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile

sys.dont_write_bytecode = True
examples = Path(__file__).resolve().parents[1] / "examples"
sys.path.insert(0, str(examples))
from play_examples import Studio


def reject(call, tool, **args):
    try:
        call(tool, **args)
    except RuntimeError as err:
        assert str(err).startswith(tool + " failed."), err
        return
    raise AssertionError((tool, args))


def wait_for(studio, predicate):
    deadline = time.monotonic() + 4
    while time.monotonic() < deadline:
        state = studio.call("play.inspect")
        assert not state["debug"]["lastError"], state
        if predicate(state):
            return state
        time.sleep(.01)
    raise AssertionError(state)


def debug(s):
    s.call("project.create", path="debug", example="tiles")
    steps = [("trigger", "start", ""), ("condition", "always", ""),
             ("action", "add", "count=1"), ("action", "add", "count=2")]
    s.edit("graph.apply", nodes=[dict(type=t, op=o, value=v, input=min(i-1, 1), x=222*i, y=100)
                                 for i, (t, o, v) in enumerate(steps)])
    original = s.call("graph.list")["nodes"]
    assert s.call("graph.open_editor", index=2, direction="upstream", preview=True)["indices"] == [0,1,2]
    assert s.call("graph.open_editor", index=1, direction="downstream")["indices"] == [1,2,3]
    assert s.call("graph.list", project=True, search="count=2")["results"][0]["index"] == 3
    reject(s.call, "graph.open_editor", index=1, direction="both")
    reject(s.call, "studio.panels", nodeGrid=0)
    grid = s.call("studio.panels", nodeGrid=24, snapNodes=True)
    assert grid["nodeGrid"] == 24 and grid["snapNodes"]
    move = dict(index=1, indices=[2,3], x=251, y=130, grid=24)
    reject(s.edit,"graph.update_node", **dict(move, grid=-1))
    reject(s.edit,"graph.update_node", **dict(move, indices=[2,8]))
    planned = s.edit("graph.update_node", preview=True, **move)["nodes"]
    assert planned[1]["x"] == 240 and planned[1]["y"] == 120
    assert planned[3]["x"] == 684 and planned[0] == original[0]
    assert s.call("graph.list")["nodes"] == original
    s.edit("graph.update_node", **move)
    assert s.call("graph.list")["nodes"] == planned
    s.edit("studio.undo")
    assert s.call("graph.list")["nodes"] == original
    s.call("studio.panels", snapNodes=False)
    reject(s.edit, "play.breakpoint", row=3)
    reject(s.call, "play.breakpoint", operation="resume")
    assert s.edit("play.breakpoint", row=1, preview=True)["breakpoint"] == 0
    assert s.edit("play.breakpoint", row=1)["breakpoint"] == 1
    assert s.call("play.start")["queued"]
    idle = lambda r: not r["debug"]["pending"] and not r["debug"]["paused"]
    wait_for(s, idle)
    assert s.call("play.input", key="Return")["queued"]
    wait_for(s, lambda r: r["debug"]["paused"] and r["debug"]["row"] == 1)
    reject(s.call, "play.stop")
    reject(s.edit, "studio.undo")
    assert s.call("play.set_counter", name="count", value=5)["state"]["counters"]["count"] == 5
    s.call("play.breakpoint", operation="step")
    second = wait_for(s, lambda r: r["debug"]["paused"] and r["debug"]["row"] == 2)
    assert second["state"]["counters"]["count"] == 6
    s.call("play.breakpoint", operation="resume")
    assert wait_for(s, idle)["state"]["counters"]["count"] == 8
    s.call("play.stop")
    assert s.call("play.start")["queued"]
    wait_for(s, idle)
    assert s.call("play.input", key="Return")["queued"]
    wait_for(s, lambda r: r["debug"]["paused"])
    s.call("play.breakpoint", operation="clear")
    assert wait_for(s, idle)["debug"]["breakpoint"] == 0
    s.call("play.stop")
    s.edit("scene.save", overwrite=True)


def clips(s):
    song = s.call("midi.read", path="Firefly.mid")["song"]
    music = s.call("midi.convert", song=song, name="Firefly", stepMs=125)["clip"]
    phrase = s.call("midi.convert", song=song, name="Spark", startMs=1000, stepMs=125)["clip"]
    # Keep only the three rising notes from the supplied file.
    fx = ",".join(phrase.split(",")[:3])
    for family, trigger, clip in [("music", "start", music), ("fx", "pickup", fx)]:
        add, edit = "audio." + family + ".add", "audio." + family + ".edit"
        original = "Draft|" + clip.split("|", 1)[1]
        before = s.call("graph.list")["nodes"]
        s.edit(add, trigger=trigger, clip=original, preview=True)
        assert s.call("graph.list")["nodes"] == before
        s.edit(add, trigger=trigger, clip=original)
        nodes = s.call("graph.list")["nodes"]
        assert len(nodes)-1 in s.call("graph.list", search="Draft")["matches"]
        target = nodes[-1]["nodeId"]
        reject(s.edit, edit, nodeId=nodes[0]["nodeId"], clip=clip)
        reject(s.edit, edit, nodeId=target, clip="invalid")
        if family == "fx":
            reject(s.edit, edit, nodeId=nodes[2]["nodeId"], clip=clip)
        s.edit(edit, nodeId=target, clip=clip, preview=True)
        assert s.call("graph.list")["nodes"] == nodes
        revision = s.call("studio.status")["revision"]
        s.edit(edit, nodeId=target, clip=clip)
        reject(s.call, edit, revision=revision, nodeId=target, clip=original)
        s.edit("studio.undo")
        assert s.call("graph.list")["nodes"] == nodes
        s.edit("studio.redo")
        assert s.call("graph.list")["nodes"][-1]["value"] == clip
    return music, fx


def capture(s, folder, name):
    s.call("studio.capture", path=name, target="game")
    assert (folder / name).read_bytes().startswith(b"\x89PNG\r\n\x1a\n")
    reject(s.call, "studio.capture", path=name, target="game")


def deliver(s, folder, name, play):
    assert s.call("graph.check")["valid"]
    graph = s.call("graph.list")
    trace = play("first")
    s.edit("scene.save", overwrite=True)
    s.call("project.open", path=f"{name}/{name}.picoproject")
    reopened = s.call("graph.list")
    for key in ("nodes", "rules"):
        assert reopened[key] == graph[key], key
    assert play("reopened") == trace
    assert s.call("build.check")["bytes"] > 0
    archive = folder / (name + ".zip")
    result = s.call("build.package", path=archive.name)
    assert result["bytes"] == archive.stat().st_size
    preview = s.edit("build.install")
    assert result["digest"] == preview["digest"] and not preview["installed"]
    with zipfile.ZipFile(archive) as package:
        assert package.testzip() is None
        base = f"picoware/apps/games/Game_{name}"
        ext = ".mpy" if result["compiled"] else ".py"
        assert set(package.namelist()) == {base+ext, base+".dat", "README.txt"}
        assert result["dataBytes"] == len(package.read(base+".dat")) > 0
        assert result["moduleBytes"] == len(package.read(base+ext)) > 0
        assert result["bytes"] == archive.stat().st_size
        for suffix, key in ((ext, "moduleDigest"), (".dat", "dataDigest")):
            digest = hashlib.sha256(package.read(base+suffix)).hexdigest()
            assert result[key] == preview[key] == digest
        identity = ext + result["moduleDigest"] + result["dataDigest"]
        assert hashlib.sha256(identity.encode()).hexdigest() == result["digest"]
        assert b"#@start " not in package.read(base+ext)
        if result["compiled"]:
            assert package.read(base+ext).startswith(b"M\x06")
    if len(sys.argv) > 2:
        with (Path(sys.argv[2]) / archive.name).open("xb") as out:
            out.write(archive.read_bytes())


def tiles(s, folder):
    s.call("project.create", path="tiles", example="tiles")
    s.edit("tiles.edit", sound=False)
    music, fx = clips(s)
    finish = [("trigger", "pickup", ""), ("condition", "score", "4"), ("action", "stopMusic", "")]
    start = len(s.call("graph.list")["nodes"])
    s.edit("graph.append", nodes=[dict(type=t, op=o, value=v, input=start+i-1 if i else -1, x=i*222, y=555)
                                  for i, (t, o, v) in enumerate(finish)])

    def play(label):
        s.call("play.start")
        state = s.call("play.input", key="Return")
        assert state["music"] == music and state["musicSerial"] == 1 and not state["musicOnce"]
        capture(s, folder, "tiles-" + label + ".png")
        count = 0
        keys = dict(R="Right", L="Left", D="Down", U="Up")
        for direction in "RRRRDDRRLLDDDDRLLLLLUUUR":
            state = s.call("play.input", key=keys[direction])
            if state["effectSerial"] != count:
                count += 1
                assert state["effect"] == fx and state["effectSerial"] == count
            assert state["tile"]["score"] == count
            if count < 4:
                assert state["musicSerial"] == 1 and state["music"] == music
        assert count == 4 and not state["music"] and state["tile"]["mode"] == "finished"
        assert not state["tile"]["failed"]
        restart = s.call("play.input", key="Return")
        assert restart["music"] == music and restart["musicSerial"] == 1 and not restart["effectSerial"]
        s.call("play.stop")
        return state["trace"]

    deliver(s, folder, "tiles", play)
    return fx


def door(s, folder, fx):
    s.call("project.create", path="keydoor", example="keydoor")
    props = {o["event"]["id"]: o["objectId"] for o in s.call("scene.inspect")["document"]["objects"] if "event" in o}
    s.edit("object.update", id=props["key"], properties=dict(x=.15, z=0))
    for outcome in ("denied", "success"):
        s.edit("graph.add_step", objectId=props["door"], outcome=outcome, op="sound", value=fx)

    def play(label):
        s.call("play.start")
        denied = s.call("play.input", key="E")
        assert denied["effect"] == fx and denied["effectSerial"] == 1 and not denied["state"]["bag"]
        assert "denied:" in denied["trace"][0]
        capture(s, folder, "door-" + label + ".png")
        s.call("play.input", key="Up", mode="press")
        wait_for(s, lambda r: r["state"]["bag"].get("Brass Key") == 1)
        s.call("play.input", key="Up", mode="release")
        success = s.call("play.input", key="E")
        assert "scenes/second.picoscene" in success["report"], success
        assert success["effect"] == fx and success["effectSerial"] == 2
        assert any("success:" in event for event in success["trace"])
        s.call("play.stop")
        return success["trace"]

    deliver(s, folder, "keydoor", play)


with tempfile.TemporaryDirectory() as work:
    folder = Path(work)
    shutil.copy(examples / "Audio/Firefly.mid", folder)
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", HOME=work, XDG_DATA_HOME=work,
               XDG_CONFIG_HOME=work, APPDATA=work, LOCALAPPDATA=work)
    with subprocess.Popen([sys.argv[1], "--mcp", work], text=True, stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, env=env) as proc:
        try:
            client = Studio(proc)
            reject(client.call, "studio.capture", path="idle.png", target="game")
            debug(client)
            door(client, folder, tiles(client, folder))
        finally:
            proc.stdin.close()
            try:
                proc.wait(timeout=2)
            except subprocess.TimeoutExpired:
                proc.terminate()
        assert proc.returncode == 0, proc.returncode
