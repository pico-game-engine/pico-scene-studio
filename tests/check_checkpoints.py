"""Exercise release identity and checkpoint review on disposable Honeybound builds."""
import json
import os
import signal
from pathlib import Path
import subprocess
import sys
import time
import tempfile
import zipfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "examples"))
from play_examples import Studio


def inspector(s, args, folder):
    def control(name):
        for _ in range(20):
            for item in s.call("ui.list")["controls"]:
                if item.get("name") == name:
                    return item
            time.sleep(.05)
        raise AssertionError(name)

    def invoke(name, **fields):
        s.call("ui.invoke", id=control(name)["id"], **fields)
        time.sleep(.12)

    def press(name):
        s.call("ui.key", id=control(name)["id"], key="Space")
        time.sleep(.08)

    commands = s.call("studio.commands")["commands"]
    command = next(c for c in commands if c["commandId"] == "build.build-output")
    s.call("studio.command", id=command["id"])
    press("CheckpointReview")
    for field, key in (("Package", "previousPackage"), ("Source", "checkpoint")):
        invoke("Checkpoint" + field, text=args[key])
    invoke("CheckpointDestination", text="ui.flow.sav")
    press("CheckpointPreview")
    assert control("CheckpointWrite")["enabled"]
    s.call("studio.panels", panel="tools", open=False)
    s.call("studio.panels", panel="tools", open=True)
    assert control("CheckpointWrite")["enabled"]
    original = (folder / args["checkpoint"]).read_bytes()
    (folder / args["checkpoint"]).write_bytes(original+b" ")
    invoke("CheckpointWrite")
    assert not control("CheckpointWrite")["enabled"] and not (folder/"ui.flow.sav").exists()
    (folder / args["checkpoint"]).write_bytes(original)
    invoke("CheckpointPreview")
    invoke("CheckpointWrite")
    assert (folder / "ui.flow.sav").read_bytes() == (folder / args["destination"]).read_bytes()
    invoke("CheckpointCancel")
    press("CheckpointReview")
    assert not control("CheckpointSource").get("text") and not control("CheckpointWrite")["enabled"]
    press("CheckpointCancel")


def exercise(s, folder, pico, sim):
    def reject(tool, **args):
        reply = s.rpc("tools/call", name=tool, arguments=dict(
            revision=s.call("studio.status")["revision"], **args))
        assert reply["isError"], reply

    def simulator(archive, mode, slot=None):
        stage = folder / mode
        stage.mkdir()
        with zipfile.ZipFile(folder / archive) as package:
            package.extractall(stage)
        path = stage / "picoware/apps/games/Game_Honeybound.flow.sav"
        if slot is not None:
            path.write_bytes(slot)
        subprocess.run([sim, "-X", "heapsize=1m", HERE / "honeybound_sim.py",
                        pico, "Game_Honeybound", mode], cwd=stage, check=True, timeout=30)
        if slot is not None:
            assert path.read_bytes() == slot
        return path.read_bytes()

    s.call("project.create", path="Honeybound", example="honeybound")
    manifest = folder / "Honeybound/Honeybound.picoproject"
    original = manifest.read_bytes()
    assert json.loads(original)["game"]["appId"] == "Game_Honeybound"
    for bad in ["Bad", "Game_", "Game_../x", "Game_bad name", "Game_x\n", "Game_"+"x"*193]:
        reject("project.settings", settings={"appId": bad}, overwrite=True)
    s.edit("project.settings", settings={"appId": "Game_Alternate"}, preview=True)
    assert manifest.read_bytes() == original
    preview = s.call("build.package", path="early.zip", preview=True)
    assert not preview["written"] and not (folder/"early.zip").exists()
    assert preview["savePath"] == "/sd/picoware/apps/games/Game_Honeybound.flow.sav"
    for release in (s.call("build.package", path="early.zip"),
                    s.call("build.package", path="release 2027.zip"), s.edit("build.install")):
        for field in ("appId", "dataPath", "sdPath", "savePath", "digest", "checkpointSchema"):
            assert release[field] == preview[field], field
    with zipfile.ZipFile(folder/"early.zip") as a, zipfile.ZipFile(folder/"release 2027.zip") as b:
        assert set(a.namelist()) == set(b.namelist())
        assert all(a.read(name) == b.read(name) for name in a.namelist())
        assert json.loads(a.read("GameFlow.json"))["id"] == preview["checkpointSchema"]["id"]
    source = folder / "first.flow.sav"
    target = folder / "copy.flow.sav"
    game = preview["checkpointSchema"]
    slot = [game["id"], "n2", "scenes/main.picoscene", [], {}, [], {}, {}, ""]
    before = simulator("early.zip", "seed") if sim.is_file() else json.dumps(slot).encode()
    assert json.loads(before) == slot
    source.write_bytes(before)
    args = dict(checkpoint=source.name, previousPackage="early.zip", destination=target.name)

    def review(**patch):
        return s.edit("build.checkpoint", **dict(args, **patch))

    def change(graph):
        s.edit("flow.save", graph=graph, overwrite=True)

    same = review()
    assert same["status"] == "compatible" and not same["canWrite"]
    assert len(same["checkpoints"]) == 6 and all(x["status"] == "compatible" for x in same["checkpoints"])
    assert not target.exists()
    graph = s.call("flow.inspect")["graph"]
    graph["n5"]["checkpoint"] = False
    change(graph)
    plan = review(preview=True)
    assert plan["status"] == "reviewable" and plan["canWrite"]
    assert not target.exists() and source.read_bytes() == before
    assert s.edit("build.checkpoint", checkpoint=source.name)["status"] == "unknown"
    with zipfile.ZipFile(folder/"legacy.zip", "w") as archive:
        archive.writestr("README.txt", "No manifest")
    assert review(previousPackage="legacy.zip")["status"] == "unknown"
    reject("build.checkpoint", **args, confirm=True)
    reject("build.checkpoint", **dict(args, destination="../outside.flow.sav"))
    confirm = dict(confirm=True, reviewDigest=plan["reviewDigest"])
    reject("build.checkpoint", **args, **confirm, preview=True)
    source.write_bytes(before+b" ")
    reject("build.checkpoint", **args, **confirm)
    source.write_bytes(before)
    target.write_bytes(b"another slot")
    reject("build.checkpoint", **args, **confirm)
    assert target.read_bytes() == b"another slot"
    target.unlink()
    # Interrupt the temporary write after eight bytes in the isolated editor.
    # Restore the soft limit before any other operation, even on failure.
    if sys.platform == "linux":
        import resource
        pid = s.process.pid
        limit = resource.prlimit(pid, resource.RLIMIT_FSIZE)
        try:
            resource.prlimit(pid, resource.RLIMIT_FSIZE, (8, limit[1]))
            reject("build.checkpoint", **args, **confirm)
        finally:
            resource.prlimit(pid, resource.RLIMIT_FSIZE, limit)
        assert not list(folder.glob("copy.flow.sav*")) and source.read_bytes() == before
    s.call("build.package", path="updated.zip")
    assert review(**confirm)["written"]
    assert source.read_bytes() == before
    slot[0] = plan["schema"]["id"]
    assert json.loads(target.read_bytes()) == slot
    inspector(s, args, folder)
    if sim.is_file():
        simulator("early.zip", "compatible", before)
        simulator("updated.zip", "migrated", target.read_bytes())
        simulator("updated.zip", "rejected", before)
        slot[6] = {"Lost": 1}
        simulator("updated.zip", "invalid-item", json.dumps(slot).encode())
    target.unlink()
    graph["n12"]["to"][0] = graph["n2"]["to"][0]
    level = graph.pop("n2")
    change(graph)
    assert review()["status"] == "incompatible"
    reject("build.checkpoint", **args, **confirm)
    assert not target.exists() and source.read_bytes() == before

    graph["n12"]["to"][0] = "n2"
    graph["n2"] = level
    level["carry"] = "item:Key,flag:ready,counter:gold,quest:watch"
    change(graph)
    old = s.call("build.package", path="items.zip")
    carried = [old["checkpointSchema"]["id"], "n2", "scenes/main.picoscene", [],
               {"gold": 3, "$watch": 1}, ["ready"], {"Key": 2}, {"watch": "Wait"}, "watch"]
    source.write_text(json.dumps(carried))
    before = source.read_bytes()
    level["carry"] = "item:Other"
    change(graph)
    result = review(previousPackage="items.zip")
    assert result["status"] == "incompatible" and "item:Key" in str(result["changes"])
    assert "counter:gold" in str(result["changes"]) and "flag:ready" in str(result["changes"])
    assert not target.exists() and source.read_bytes() == before
    source.write_bytes(b"not json")
    assert review()["status"] == "unknown"
    s.edit("project.settings", settings={"appId": "Game_Custom"}, overwrite=True)
    assert s.edit("build.install")["appId"] == "Game_Custom"
    renamed = manifest.with_name("Renamed.picoproject")
    manifest.rename(renamed)
    s.call("project.open", path=str(renamed))
    assert s.call("build.package", preview=True)["app"] == "Game_Custom"
    legacy = json.loads(renamed.read_bytes())
    del legacy["game"]["appId"]
    renamed.write_text(json.dumps(legacy))
    snapshot = renamed.read_bytes()
    s.call("project.open", path=str(renamed))
    assert s.call("build.package", preview=True)["app"] == "Game_Renamed"
    assert renamed.read_bytes() == snapshot
    print("Stable Games identity, checkpoint review, interruption and preservation passed")


if __name__ == "__main__":
    pico = Path(sys.argv[2]).resolve()
    sim = Path(sys.argv[3]).resolve() if len(sys.argv)>3 and sys.argv[3] else pico/"builds/MicroPython/desktop/micropython"
    with tempfile.TemporaryDirectory() as work:
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_SCALE_FACTOR="1.25", XDG_CONFIG_HOME=work, XDG_DATA_HOME=work)
        # Observe a partial write error instead of terminating the process on SIGXFSZ.
        if sys.platform == "linux":
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        with subprocess.Popen([sys.argv[1], "--mcp-ui", work], env=env, stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, text=True, restore_signals=False) as proc:
            try:
                exercise(Studio(proc), Path(work), pico, sim)
            finally:
                proc.stdin.close()
