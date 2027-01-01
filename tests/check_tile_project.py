"""Cross-level movement links and atomic actor edits, driven through Qt and MCP."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "examples"))
from play_examples import Studio

SHARE = "project.share_rules"
ACTOR = "tiles.actor"


def verify(s, work):
    s.call("project.create", path="Honeybound", example="honeybound")

    def info():
        return s.edit(SHARE, operation="inspect")

    def reject(tool, **args):
        try:
            s.edit(tool, **args)
        except RuntimeError as err:
            assert tool + " failed" in str(err)
            return str(err)
        raise AssertionError(args)

    def commit(tool=SHARE, **args):
        preview = s.edit(tool, preview=True, **args)
        return s.edit(tool, digest=preview["digest"], confirm=True, **args)

    def files():
        return {p: p.read_bytes() for p in (work/"Honeybound").rglob("*.pico*")
                if p.suffix in (".picoproject", ".picoscene") and ".studio" not in p.parts}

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
        time.sleep(.07)

    def key(name, key):
        s.call("ui.key", id=control(name)["id"], key=key)
        time.sleep(.12)

    def command(name):
        action = next(c for c in s.call("studio.commands")["commands"] if c["commandId"] == name)
        s.call("studio.command", id=action["id"])
        time.sleep(.18)

    def jumps():
        return {l["title"]: next(n["value"] for n in l["nodes"] if n["op"] == "jump")
                for l in info()["levels"]}

    def saved_jump():
        return next(n["value"] for n in s.call("graph.list")["nodes"] if n["op"] == "jump")

    # Cover saved graphs and one rules-only level in a single transaction.
    path = work/"Honeybound/scenes/Cinder Crown.picoscene"
    raw = json.loads(path.read_text())
    raw.pop("nodeLayout")
    path.write_text(json.dumps(raw))
    old = files()
    node = next(n for n in s.call("graph.list")["nodes"] if n["op"] == "jump")
    assert node["editor"] == "Share movement…"
    s.call("graph.open_editor", index=node["index"])
    invoke("MovementName", text="Single jump")
    invoke("ProjectPreview")
    invoke("ProjectApply")
    use, = next(iter(info()["groups"].values()))["uses"]
    assert use["room"] == "scenes/main.picoscene" and use["nodeId"] == node["nodeId"]
    s.edit("studio.undo")
    assert files() == old
    levels = info()["levels"]
    assert len(levels) == 6 and set(jumps().values()) == {"14"}
    command("project.share-scene-rules")
    invoke("MovementName", text="Trail jump")
    for i, level in enumerate(levels):
        name = "MovementTarget"+str(i)
        if level["title"] == "Clover Hollow":
            invoke(name, row=next(j for j, t in enumerate(control(name)["items"]) if "jump 14" in t))
            invoke("MovementMatch")
        if level["title"] == "Royal Apiary":
            invoke("MovementLocal"+str(i))
    s.call("studio.panels", panel="tools", open=False)
    assert control("TileBoard")["enabled"]
    command("project.share-scene-rules")
    assert control("MovementName")["text"] == "Trail jump"
    invoke("ProjectPreview")
    assert files() == old
    key("ProjectApply", "Space")
    gid, group = next(iter(info()["groups"].items()))
    assert group["name"] == "Trail jump" and len(group["uses"]) == 6
    boss, = [u for u in group["uses"] if "override" in u]
    assert "Royal Apiary" in boss["room"]
    base = files()
    assert "nodeLayout" in json.loads(path.read_text())
    command("project.share-scene-rules")
    invoke("MovementValue", text="15")
    invoke("ProjectPreview")
    invoke("MovementValue", text="17")
    assert not control("ProjectApply")["enabled"]
    assert files() == base
    invoke("ProjectCancel")
    update = dict(operation="update", groupId=gid, value="15")
    reject(SHARE, **dict(update, value="101"), preview=True)
    plan = s.edit(SHARE, **update, preview=True)
    assert len(plan["changes"]) == 6 and boss["room"] not in plan["files"]
    reject(SHARE, **dict(update, value="16"), digest=plan["digest"], confirm=True)
    path.write_bytes(base[path]+b" ")
    reject(SHARE, **update, digest=plan["digest"], confirm=True)
    path.write_bytes(base[path])
    assert files() == base
    command("project.share-scene-rules")
    invoke("MovementValue", text="15")
    invoke("ProjectPreview")
    invoke("ProjectApply")
    after = files()
    assert len([p for p in base if base[p] != after[p]]) == 6  # five scenes and manifest
    assert saved_jump() == "15"
    assert jumps() == {l["title"]: "14" if l["title"] == "Royal Apiary" else "15" for l in levels}
    path.write_bytes(after[path]+b" ")
    reject("studio.undo")
    assert path.read_bytes() == after[path]+b" "
    path.write_bytes(after[path])
    command("edit.undo")
    assert files() == base and saved_jump() == "14"
    s.edit("studio.redo")
    assert files() == after
    command("edit.undo-history")
    invoke("SceneHistory", row=1)
    assert files() == base
    invoke("SceneHistory", row=2)
    assert files() == after
    target = dict(groupId=gid, room=boss["room"], nodeId=boss["nodeId"])
    commit(operation="reset", **target)
    assert jumps()["Royal Apiary"] == "15"
    commit(operation="override", value="14", **target)
    assert jumps()["Royal Apiary"] == "14"
    reject(SHARE, operation="remove", groupId=gid, preview=True)
    commit(operation="unlink", **target)
    assert len(info()["groups"][gid]["uses"]) == 5
    commit(operation="link", groupId=gid, uses=[dict(room=boss["room"], nodeId=boss["nodeId"], local=True)])
    assert jumps()["Royal Apiary"] == "14"

    base = files()
    change = dict(room="scenes/main.picoscene", operation="update", actor=dict(name="Bumble1", damage=6))
    second = dict(room="scenes/Cinder Crown.picoscene", operation="update", actor=dict(name="Ember1", damage=6))
    invalid = dict(second, actor=dict(name="Missing", damage=6))
    assert "Missing" in reject(ACTOR, operation="batch", batch=[change, invalid], preview=True)
    reject(ACTOR, operation="batch", batch=[change, change], preview=True)
    assert files() == base

    def batch():
        command("gameplay.actors")
        assert controls()[0]["class"] == "QMenu"
        key("", "Up")  # Project tools follow the established actor actions.
        key("", "Return")
        invoke("BatchDamage", number=6)
        invoke("BatchAdd")
        invoke("BatchLevel", row=next(i for i, l in enumerate(levels) if l["title"] == "Cinder Crown"))
        invoke("BatchAdd")
        assert len(control("BatchQueue")["items"]) == 2

    batch()
    invoke("BatchRemove")
    assert len(control("BatchQueue")["items"]) == 1
    key("BatchPace", "Escape")
    assert files() == base
    batch()
    invoke("ProjectPreview")
    key("ProjectApply", "Space")
    changed = files()
    assert sum(base[p] != changed[p] for p in base) == 2
    assert s.call("tiles.inspect")["actors"][0]["damage"] == 6
    s.edit("studio.undo")
    assert files() == base
    # The reviewed rows and saved level snapshot are both bound to the operation.
    snapshot = info()["snapshot"]
    req = dict(operation="batch", batch=[change, second], snapshot=snapshot)
    actor_plan = s.edit(ACTOR, preview=True, **req)
    path.write_bytes(base[path]+b" ")
    reject(ACTOR, preview=True, **req)
    reject(ACTOR, confirm=True, digest=actor_plan["digest"], **req)
    path.write_bytes(base[path])
    assert files() == base
    commit(ACTOR, operation="batch", batch=[change, second])
    assert files() == changed
    s.call("project.archive", path="linked.zip")
    args = dict(path="linked.zip", destination="restored")
    preview = s.call("project.archive", **args)
    result = s.call("project.archive", **args, confirm=True, digest=preview["digest"])
    s.call("project.open", path=result["project"])
    assert info()["groups"][gid]["uses"] and jumps()["Royal Apiary"] == "14"
    assert saved_jump() == "15"
    s.call("play.start")
    s.call("studio.capture", path="first.png", target="game")
    assert (work/"first.png").stat().st_size > 500
    s.call("play.stop")
    commit(**dict(update, value="16"))
    assert saved_jump() == "16" and jumps()["Royal Apiary"] == "14"
    assert files() == changed

    # A project preset and an ordinary copy have the same callback names.
    # Only the third, explicitly linked occurrence should change.
    s.call("project.create", path="callbacks", example="tiles")
    nodes = []
    for event, op, value in [("start", "after", "Launch=100"), ("timer:Launch", "emit", "Spring"),
                             ("signal:Spring", "jump", "12")]:
        i = len(nodes)
        trigger, _, arg = event.partition(":")
        nodes.extend([dict(type="trigger", op=trigger, value=arg, x=0, y=i*80),
                      dict(type="action", op=op, value=value, input=i, x=222, y=i*80)])
    s.edit("graph.apply", nodes=nodes)
    s.edit("scene.save", overwrite=True)
    preset = s.edit("graph.save_group", name="Spring action", indices=[1], confirm=True)["key"]
    s.edit("graph.insert_preset", key=preset)
    s.edit("scene.save", overwrite=True)
    commit(operation="insert", name="Shared spring", preset=preset, parameter=5,
           uses=[dict(room="scenes/main.picoscene")])
    gid, group = next(iter(info()["groups"].items()))
    commit(operation="update", groupId=gid, value="17")
    rules = s.call("graph.list")["rules"]
    assert len(rules) == 9
    for i, tail in enumerate(["", "_2", "_3"]):
        start, timer, signal = rules[i*3:i*3+3]
        assert start[4] == "Launch"+tail+"=100" and timer[0] == "timer:Launch"+tail
        assert timer[4] == "Spring"+tail and signal[0] == "signal:Spring"+tail
        assert signal[4] == ("17" if i == 2 else "12")
    commit(operation="unlink", groupId=gid, **group["uses"][0])
    commit(operation="remove", groupId=gid)
    assert not info()["groups"] and s.call("graph.list")["rules"] == rules
    level = info()["levels"][0]
    add = dict(room=level["room"], operation="add", actor=dict(name="Scout", x=2, y=1))
    commit(ACTOR, operation="batch", batch=[add])
    assert info()["levels"][0]["actors"][-1]["name"] == "Scout"
    commit(ACTOR, operation="batch", batch=[dict(room=level["room"], operation="remove", actor=dict(name="Scout"))])
    assert info()["levels"][0]["actors"] == level["actors"]
    print("Linked movement, actor batches, file history, archive, callbacks and Play passed")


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
            try:
                process.wait(timeout=4)
            except subprocess.TimeoutExpired:
                process.terminate()
                raise
